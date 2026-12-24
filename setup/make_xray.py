#!/usr/bin/env python3
"""Make an X-Ray file for an EPUB: its people, places, terms and a summary of each chapter.

    pip install anthropic
    python3 make_xray.py Dune.epub

The book's text is sent to Claude, on your own Claude API account. The result is saved as Dune.sdr/xray_cache.json
beside the book, in the format of KOReader's X-Ray plugin. Copy the book and the Dune.sdr folder to the reader's card.

The script notes where in the book each fact is revealed, so that the reader can hide what is still to come.
"""

import argparse
import json
import posixpath
import re
import sys
import zipfile
from html.parser import HTMLParser
from pathlib import Path
from urllib.parse import unquote
from xml.etree import ElementTree

import anthropic

MODEL = "claude-opus-5-6"
# Dollars per million tokens, for the estimate. Current prices: https://claude.com/pricing
INPUT_PRICE = 4.00
OUTPUT_PRICE = 20.00
CONTEXT_TOKENS = 1_000_000
MAX_ANSWER_TOKENS = 128_000

# About a page of text. A name opens this much early, so that it can be looked up on the page that introduces it.
PAGE_CHARACTERS = 1000

INSTRUCTIONS = """\
You make the X-Ray of a book: a reference that someone opens while reading, to recall who a person is or what a \
place or term means. The reader only sees what belongs to the part they have read, so where each fact is revealed \
matters as much as the fact.

The book is given with a marker such as [[Chapter 7: The title]] before each entry of its table of contents. Every \
"chapter" you give is the number in such a marker.

Work only from the text of this book. Do not use what you know of it from elsewhere, or of other books in its series. \
Write in the language of the book.

Entries
- characters: everyone who matters to the story or comes back after a gap, not people mentioned once in passing.
- locations: places where something happens or that the story keeps referring to.
- terms: invented words, organisations, objects and jargon that a reader may need explained. No ordinary words.
- historical_figures: real people from history who are mentioned. In non-fiction, its main people go in characters.
Leave a list empty when the book has nothing for it.

For each entry
- name: the name the book first uses for them that identifies them. If a true name or identity is revealed later, it \
is an alias, not the name.
- aliases: other names the book uses for them, exactly as written there. revealed is null for an alias that gives \
nothing away, and otherwise the place where the reader learns that it is the same person or thing.
- first_chapter: the chapter where the name first appears.
- first_role: a few words, such as "Alice's cat" or "Desert planet".
- first_description: one or two sentences with only what the passage that introduces them tells the reader. Nothing \
from later on, and no hint that there is more to come.
- later: what the reader learns afterwards that changes the picture, in the order of the book. Each one replaces the \
one before it, so its description must stand alone and sum up everything known by then, in one to three sentences. \
Leave it empty for minor entries, and don't add one for small events. status is a word or two such as "dead" or \
"missing" when it matters, otherwise empty.

A place in the book is a chapter and a quote: 5 to 12 consecutive words copied exactly from that chapter, from the \
sentence that reveals the fact, and not from an earlier sentence.

chapters: for every chapter that tells something, a summary of its events in one to three sentences. It is shown once \
the reader has finished that chapter, so it may tell how the chapter ends, but nothing from after it. Leave out title \
pages, contents, copyright pages and the like."""


def obj(**properties):
    return {"type": "object", "properties": properties, "required": list(properties), "additionalProperties": False}


def array(items):
    return {"type": "array", "items": items}


STRING = {"type": "string"}
INTEGER = {"type": "integer"}
ENTRY = obj(
    name=STRING,
    aliases=array(obj(name=STRING, revealed={"anyOf": [obj(chapter=INTEGER, quote=STRING), {"type": "null"}]})),
    first_chapter=INTEGER,
    first_role=STRING,
    first_description=STRING,
    later=array(obj(chapter=INTEGER, quote=STRING, role=STRING, status=STRING, description=STRING)),
)
SCHEMA = obj(
    characters=array(ENTRY),
    locations=array(ENTRY),
    terms=array(ENTRY),
    historical_figures=array(ENTRY),
    chapters=array(obj(chapter=INTEGER, summary=STRING)),
)


class PageText(HTMLParser):
    """The text of one file of the book, and where in it each link target is."""

    BREAKS = {"p", "div", "br", "li", "tr", "blockquote", "section", "h1", "h2", "h3", "h4", "h5", "h6", "hr", "dt", "dd"}
    HIDDEN = {"head", "script", "style"}

    def __init__(self, html):
        super().__init__(convert_charrefs=True)
        self.parts, self.length, self.anchors, self.hidden = [], 0, {}, 0
        # As in XHTML, <title/> and the like are whole elements. HTMLParser would wait for their end.
        self.feed(re.sub(r"<(title|script|style)\b([^<>]*)/>", r"<\1\2></\1>", html))
        self.close()
        self.text = "".join(self.parts)

    def add(self, text):
        self.parts.append(text)
        self.length += len(text)

    def handle_starttag(self, tag, attrs):
        if tag in self.HIDDEN:
            self.hidden += 1
        if tag in self.BREAKS:
            self.add("\n")
        for key, value in attrs:
            if value and (key == "id" or (key == "name" and tag == "a")):
                self.anchors.setdefault(value, self.length)

    def handle_startendtag(self, tag, attrs):
        self.handle_starttag(tag, attrs)
        if tag in self.HIDDEN:
            self.hidden -= 1

    def handle_endtag(self, tag):
        if tag in self.HIDDEN and self.hidden:
            self.hidden -= 1
        if tag in self.BREAKS:
            self.add("\n")

    def handle_data(self, data):
        if not self.hidden:
            self.add(re.sub(r"\s+", " ", data))


class Contents(HTMLParser):
    """The table of contents as (title, link), flattened. Chapter numbers are places in this list, so it takes the
    same entries as the reader does: those with both a title and a link."""

    def __init__(self, markup, is_nav):
        super().__init__(convert_charrefs=True)
        self.is_nav = is_nav
        self.entries, self.title, self.link = [], "", ""
        self.in_toc, self.in_title = not is_nav, False
        self.feed(markup)
        self.close()

    def handle_starttag(self, tag, attrs):
        attrs = dict(attrs)
        if self.is_nav:
            if tag == "nav" and "toc" in (attrs.get("epub:type"), attrs.get("type")):
                self.in_toc = True
            elif tag == "a" and self.in_toc:
                self.title, self.link, self.in_title = "", attrs.get("href") or "", True
        elif tag == "navpoint":
            self.title = self.link = ""
        elif tag == "text":
            self.in_title = True
        elif tag == "content":
            self.link = attrs.get("src") or ""
            self.add_entry()

    def handle_endtag(self, tag):
        if self.is_nav and tag == "nav":
            self.in_toc = False
        elif self.is_nav and tag == "a" and self.in_title:
            self.in_title = False
            self.add_entry()
        elif tag == "text":
            self.in_title = False

    def handle_data(self, data):
        if self.in_title and self.in_toc:
            self.title += data

    def add_entry(self):
        if self.title and self.link:
            self.entries.append((" ".join(self.title.split()), self.link))
        self.title = self.link = ""


class Book:
    """An EPUB's text, cut into the entries of its table of contents."""

    def __init__(self, path):
        with zipfile.ZipFile(path) as self.zip:
            container = ElementTree.fromstring(self.zip.read("META-INF/container.xml"))
            package_path = container.find(".//{*}rootfile").get("full-path")
            package = ElementTree.fromstring(self.zip.read(package_path))
            self.title = (package.findtext(".//{*}metadata/{*}title") or path.stem).strip()
            self.author = (package.findtext(".//{*}metadata/{*}creator") or "").strip()

            manifest = {item.get("id"): item for item in package.iterfind(".//{*}manifest/{*}item")}
            spine = [
                self.resolve(package_path, manifest[ref.get("idref")].get("href"))[0]
                for ref in package.iterfind(".//{*}spine/{*}itemref")
                if ref.get("idref") in manifest
            ]
            if "META-INF/encryption.xml" in self.zip.namelist():
                locked = unquote(self.read("META-INF/encryption.xml"))
                if any(f'"{file}"' in locked for file in spine):
                    sys.exit("This book is copy protected, so its text can't be read.")

            entries = self.contents(manifest.values(), package_path)
            self.cut(spine, entries)

    def read(self, name):
        return self.zip.read(name).decode("utf-8-sig", errors="replace")

    @staticmethod
    def resolve(base, link):
        file, _, anchor = link.partition("#")
        return posixpath.normpath(posixpath.join(posixpath.dirname(base), unquote(file))), unquote(anchor)

    def contents(self, manifest, package_path):
        nav = next((i for i in manifest if "nav" in (i.get("properties") or "").split()), None)
        ncx = next((i for i in manifest if i.get("media-type") == "application/x-dtbncx+xml"), None)
        for item, is_nav in ((nav, True), (ncx, False)):
            if item is None:
                continue
            path = self.resolve(package_path, item.get("href"))[0]
            if path in self.zip.namelist():
                found = Contents(self.read(path), is_nav).entries
                return [(title, *self.resolve(path, link)) for title, link in found]
        return []

    def cut(self, spine, entries):
        if not entries:
            sys.exit("This book has no table of contents. The reader needs one to hide what is still to come.")
        text, starts, pages = "", {}, {}
        for file in spine:
            if file in starts or file not in self.zip.namelist():
                continue
            pages[file] = PageText(self.read(file))
            starts[file] = len(text)
            text += pages[file].text + "\n"

        self.titles = [title for title, _, _ in entries]
        places = sorted(
            (starts[file] + pages[file].anchors.get(anchor, 0), number)
            for number, (_, file, anchor) in enumerate(entries, 1)
            if file in starts
        )
        if not places:
            sys.exit("The table of contents doesn't lead to any of the book's text.")
        places[0] = (0, places[0][1])  # the reader counts what comes before the first entry as part of it
        ends = [start for start, _ in places[1:]] + [len(text)]
        self.chapters = {number: text[start:end] for (start, number), end in zip(places, ends) if text[start:end].strip()}

    def marked(self):
        """The text to send, with a marker before each chapter."""
        return "\n".join(
            f"[[Chapter {number}: {self.titles[number - 1]}]]\n" + re.sub(r"\s*\n\s*", "\n", text).strip() + "\n"
            for number, text in self.chapters.items()
        )

    def first_mention(self, names, chapter):
        """Where the first of these names appears, from this chapter on. Without a match, the chapter's end."""
        pattern = re.compile("|".join(r"(?<!\w)" + loose(name) + r"(?!\w)" for name in names if name.strip()))
        for number, text in self.chapters.items():
            match = pattern.search(text) if number >= chapter and pattern.pattern else None
            if match:
                return gate(number, max(0, match.start() - PAGE_CHARACTERS) / len(text))
        return gate(chapter, 1)

    def quoted(self, chapter, quote):
        """Where this quote is in the chapter. Without a match, the chapter's end: late, but it spoils nothing."""
        text = self.chapters.get(chapter, "")
        words = re.findall(r"\w+", quote)  # whatever the punctuation between them
        match = re.search(r"\b" + r"[\W_]+".join(words) + r"\b", text, re.IGNORECASE) if words else None
        return gate(chapter, match.end() / len(text) if match else 1)


def loose(text):
    """A pattern for this text with any spacing and either kind of quotation mark."""
    words = (re.escape(word) for word in text.split())
    return re.sub("['‘’]", "['‘’]", re.sub('["“”]', '["“”]', r"\s+".join(words)))


def gate(chapter, share):
    return {"chapter_index": chapter, "chapter_pct": round(share, 4)}


def order(place):
    return place["chapter_index"], place["chapter_pct"]


def convert_entry(book, entry, role_key):
    known = [entry["name"]] + [alias["name"] for alias in entry["aliases"] if not alias["revealed"]]
    first = book.first_mention(known, entry["first_chapter"])
    states = [{**first, "role": entry["first_role"], "description": entry["first_description"]}]
    for later in entry["later"]:
        place = book.quoted(later["chapter"], later["quote"])
        state = {**place, "role": later["role"], "status": later["status"], "description": later["description"]}
        states.append({key: value for key, value in state.items() if value != ""})
    states.sort(key=order)
    return {
        "name": entry["name"],
        "aliases": [alias["name"] for alias in entry["aliases"]],
        "alias_visible_from": {
            alias["name"].lower(): book.quoted(alias["revealed"]["chapter"], alias["revealed"]["quote"])
            for alias in entry["aliases"]
            if alias["revealed"]
        },
        role_key: entry["first_role"],
        "description": entry["first_description"],
        "visible_from": first,
        "states": states,
    }


def convert(book, answer):
    """Claude's answer in the plugin's format: https://github.com/ultimatejimmy/xray.koplugin/blob/main/docs/EXTERNAL_DATA_FORMAT.md"""
    # A chapter number that isn't in the book can't be placed, so what it belongs to is left out.
    dropped = 0
    result = {"schema_version": "1.0", "book_title": book.title, "author": book.author}
    kinds = {"characters": "role", "locations": "category", "terms": "category", "historical_figures": "role"}
    for kind, role_key in kinds.items():
        result[kind] = []
        for entry in answer[kind]:
            later = [state for state in entry["later"] if state["chapter"] in book.chapters]
            aliases = [a for a in entry["aliases"] if not a["revealed"] or a["revealed"]["chapter"] in book.chapters]
            dropped += len(entry["later"]) - len(later) + len(entry["aliases"]) - len(aliases)
            if entry["first_chapter"] in book.chapters:
                result[kind].append(convert_entry(book, {**entry, "later": later, "aliases": aliases}, role_key))
            else:
                dropped += 1
    summaries = [c for c in answer["chapters"] if c["chapter"] in book.chapters]
    dropped += len(answer["chapters"]) - len(summaries)
    result["timeline"] = [
        {"chapter": book.titles[c["chapter"] - 1], "chapter_index": c["chapter"], "event": c["summary"]}
        for c in sorted(summaries, key=lambda c: c["chapter"])
    ]
    if dropped:
        print(f"Left out because their chapter isn't in the book: {dropped}")
    return result


def ask(client, book, output, assume_yes):
    request = {
        "model": MODEL,
        "system": INSTRUCTIONS,
        "messages": [
            {
                "role": "user",
                "content": f"<book>\n{book.marked()}\n</book>\n\nMake the X-Ray of this book, {book.title}.",
            }
        ],
        "output_config": {"effort": "medium", "format": {"type": "json_schema", "schema": SCHEMA}},
    }
    tokens = client.messages.count_tokens(**request).input_tokens
    if tokens + MAX_ANSWER_TOKENS > CONTEXT_TOKENS:
        sys.exit(f"The book is too long to send at once: {tokens:,} tokens.")
    low = tokens * INPUT_PRICE / 1e6
    high = low + MAX_ANSWER_TOKENS * OUTPUT_PRICE / 1e6
    print(f"{book.title}: {len(book.chapters)} chapters, {tokens:,} tokens.")
    print(f"Sending it to Claude costs about ${low:.2f}, plus the answer. The total is at most ${high:.2f}.")
    if output.exists():
        print(f"This replaces {output}.")
    if not assume_yes and input("Continue? [y/N] ").strip().lower() not in ("y", "yes"):
        sys.exit("Nothing was sent.")

    print("Reading the book. This can take several minutes.")
    received = 0
    # If Claude's safety filters decline the book, another Claude model answers instead.
    with client.beta.messages.stream(
        **request, max_tokens=MAX_ANSWER_TOKENS, betas=["server-side-fallback-2026-07-01"], fallbacks="default"
    ) as stream:
        for text in stream.text_stream:
            received += len(text)
            print(f"\r{received:,} characters written", end="", flush=True)
        message = stream.get_final_message()
    print()
    usage = message.usage
    print(f"Cost: about ${(usage.input_tokens * INPUT_PRICE + usage.output_tokens * OUTPUT_PRICE) / 1e6:.2f}")
    if message.stop_reason != "end_turn":
        reasons = {
            "refusal": "Claude declined to work on this book.",
            "max_tokens": "The answer was too long and was cut off.",
            "schema_enforcement_failed": "The answer wasn't in the right form. Trying again can help.",
        }
        sys.exit(reasons.get(message.stop_reason, f"The answer stopped early: {message.stop_reason}"))
    return json.loads([block.text for block in message.content if block.type == "text"][-1])


def main():
    parser = argparse.ArgumentParser(description="Make an X-Ray file for an EPUB, using Claude.")
    parser.add_argument("book", type=Path, help="the EPUB file")
    parser.add_argument("-y", "--yes", action="store_true", help="don't ask before sending the book")
    options = parser.parse_args()

    try:
        book = Book(options.book)
    except FileNotFoundError:
        sys.exit(f"There is no file {options.book}.")
    except (zipfile.BadZipFile, KeyError, AttributeError, ElementTree.ParseError):
        sys.exit(f"{options.book} isn't an EPUB, or it is damaged.")

    client = anthropic.Anthropic()
    if not (client.api_key or client.auth_token or client.credentials):
        sys.exit("Sign in to your Claude API account first: run ant auth login, or set ANTHROPIC_API_KEY.")

    output = options.book.with_suffix(".sdr") / "xray_cache.json"
    try:
        answer = ask(client, book, output, options.yes)
    except anthropic.AuthenticationError:
        sys.exit("Claude didn't accept the sign-in. Check ANTHROPIC_API_KEY, or run: ant auth login")
    except anthropic.RateLimitError:
        sys.exit("Your Claude account is over its limit for now. Try again later.")
    except anthropic.APIStatusError as error:
        sys.exit(f"Claude returned an error: {error.message}")
    except anthropic.APIConnectionError:
        sys.exit("Claude can't be reached. Check the internet connection.")

    result = convert(book, answer)
    output.parent.mkdir(exist_ok=True)
    output.write_text(json.dumps(result, ensure_ascii=False, indent=1), encoding="utf-8")
    counts = ", ".join(f"{len(result[kind])} {kind.replace('_', ' ')}" for kind in list(result)[3:-1])
    print(f"Saved {output}: {counts}, {len(result['timeline'])} chapter summaries.")


if __name__ == "__main__":
    main()
