#!/usr/bin/env python3
"""Save web pages as a site (.pwa) for the card's sites folder, to read without the internet.

    python3 -m pip install -r setup/requirements.txt
    python3 setup/save_site.py https://example.org/article notes.pwa
    python3 setup/save_site.py https://example.org/blog/ blog.pwa --pages 50
    python3 setup/save_site.py saved-pages/ old-archive.warc.gz notes.pwa --name "My pages"

A source is the address of a page, a page saved by a browser (.html), a folder of them, or an archive of a site: .warc,
.warc.gz or .zim, as Kiwix and Zimit make them. Of each page only the text that someone wants to read is kept, as in a
browser's reader mode, with headings, lists and the links between the saved pages. Menus, ads, comments and pictures are
not. Pages without such a text are left out.

With --pages it follows links to other pages in the same folder of the web site, one each second, as far as the site's
robots.txt allows. The whole site is held in memory.
"""

import argparse
import gzip
import io
import sys
import time
from datetime import date
from pathlib import Path
from urllib.error import URLError
from urllib.parse import unquote, urldefrag, urljoin, urlsplit
from urllib.request import Request, urlopen
from urllib.robotparser import RobotFileParser

import trafilatura
from lxml import html as lxml_html
from pocketwiki import html_convert
from pocketwiki.archive import ArticleInput, build_archive
from pocketwiki.render import Block, TextRun

AGENT = "Mozilla/5.0 (compatible; save_site)"
PAGE_MAX = 20_000_000  # bytes
PAUSE = 1  # seconds between two pages of a site


class Converter(html_convert._Converter):
    """PocketWiki's, which loses the blank before a word that follows a link or bold text, and leaves out tables."""

    def handle_starttag(self, tag, attrs):
        if tag in ("h4", "h5", "h6"):
            tag = "h3"
        elif tag in ("blockquote", "pre", "tr", "dt", "dd"):
            tag = "p"
        elif tag in ("td", "th"):
            self._append_text(" ")
            return
        elif tag in ("table", "sup", "sub"):
            return
        # A paragraph in an item of a list goes on with the item.
        if tag == "p" and self._cur is not None and self._cur.kind == "list_item" and not self._cur.inlines:
            return
        super().handle_starttag(tag, attrs)

    def handle_endtag(self, tag):
        if tag in ("table", "sup", "sub", "td", "th"):
            return
        super().handle_endtag({"h4": "h3", "h5": "h3", "h6": "h3", "blockquote": "p", "pre": "p", "tr": "p"}.get(tag, tag))

    def handle_data(self, data):
        text = " ".join(data.split())
        if not text and self._cur is None and self._link_href is None:
            return
        before = " " if data[:1].isspace() else ""
        after = " " if text and data[-1:].isspace() else ""
        self._append_text(before + text + after)


def plain(address):
    """An address as links are compared: without the part after # and without a / at the end."""
    return urldefrag(address)[0].rstrip("/")


def decode(data, charset=None):
    for name in (charset, "utf-8"):
        try:
            return data.decode(name) if name else data.decode("utf-8")
        except (LookupError, UnicodeDecodeError):
            pass
    # As the page says itself.
    return trafilatura.utils.decode_file(data)


def fetch(address):
    request = Request(address, headers={"User-Agent": AGENT, "Accept": "text/html"})
    with urlopen(request, timeout=30) as answer:
        if answer.headers.get_content_type() not in ("text/html", "application/xhtml+xml"):
            return None
        return answer.url, decode(answer.read(PAGE_MAX), answer.headers.get_content_charset())


def from_web(start, pages):
    robots = RobotFileParser(urljoin(start, "/robots.txt"))
    try:
        with urlopen(Request(robots.url, headers={"User-Agent": AGENT}), timeout=30) as answer:
            robots.parse(answer.read(PAGE_MAX).decode("utf-8", "replace").splitlines())
    except (URLError, OSError):
        robots.parse([])
    folder = start[: start.rfind("/") + 1] if urlsplit(start).path else start + "/"
    waiting, seen, found = [start], {plain(start)}, 0
    while waiting and found < pages:
        address = waiting.pop(0)
        # The first page was asked for by name, the others are only links.
        if address != start and not robots.can_fetch(AGENT, address):
            continue
        if found:
            time.sleep(PAUSE)
        try:
            page = fetch(address)
        except (URLError, OSError, ValueError) as problem:
            if address == start:
                sys.exit(f"{address}: {problem}")
            print(f"Left out {address}: {problem}", file=sys.stderr)
            continue
        if not page:
            continue
        found += 1
        yield page
        if pages == 1:
            return
        for link in links(*page):
            if link.startswith(folder) and plain(link) not in seen:
                seen.add(plain(link))
                waiting.append(link)


def links(address, text):
    try:
        tree = lxml_html.document_fromstring(text.encode("utf-8", "replace"), parser=lxml_html.HTMLParser(encoding="utf-8"))
    except (ValueError, lxml_html.etree.ParserError):
        return []
    return [urldefrag(urljoin(address, href.strip()))[0] for href in tree.xpath("//a/@href")]


def from_warc(path):
    from warcio.archiveiterator import ArchiveIterator

    with open(path, "rb") as file:
        for record in ArchiveIterator(file):
            if record.rec_type != "response" or not record.http_headers or record.http_headers.get_statuscode() != "200":
                continue
            kind, _, rest = (record.http_headers.get_header("Content-Type") or "").partition(";")
            if kind.strip().lower() not in ("text/html", "application/xhtml+xml"):
                continue
            charset = rest.partition("charset=")[2].strip(' "\'') or None
            text = decode(record.content_stream().read(PAGE_MAX), charset)
            yield record.rec_headers.get_header("WARC-Target-URI").strip("<>"), text


def from_zim(path):
    from libzim.reader import Archive

    zim = Archive(str(path))
    for number in range(zim.entry_count):
        entry = zim.get_entry_by_id(number)
        if not entry.is_redirect and entry.get_item().mimetype.startswith("text/html"):
            yield "zim:///" + entry.path, decode(bytes(entry.get_item().content))


def from_file(path):
    data = path.read_bytes()
    if data[:2] == b"\x1f\x8b":
        data = gzip.GzipFile(fileobj=io.BytesIO(data)).read(PAGE_MAX)
    yield path.resolve().as_uri(), decode(data)


def pages_of(source, pages):
    if source.startswith(("http://", "https://")):
        yield from from_web(source, pages)
        return
    path = Path(source)
    if path.is_dir():
        for file in sorted(path.rglob("*")):
            if file.suffix.lower() in (".html", ".htm", ".xhtml", ".warc", ".zim") or file.name.endswith(".warc.gz"):
                yield from pages_of(str(file), pages)
    elif not path.exists():
        sys.exit(f"No such file: {source}")
    elif path.name.endswith((".warc", ".warc.gz")):
        yield from from_warc(path)
    elif path.suffix == ".zim":
        yield from from_zim(path)
    else:
        yield from from_file(path)


def text_of(blocks):
    return "".join(run.text for block in blocks for run in block.inlines).strip()


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("source", nargs="+")
    parser.add_argument("pwa")
    parser.add_argument("--name", default="", help="the site's name on the reader, at most 24 bytes; its host without it")
    parser.add_argument("--pages", type=int, default=1, help="how many pages to save from an address, 1 without it")
    options = parser.parse_args()
    if not options.pwa.endswith(".pwa"):
        parser.error("the last name is the file to write, and ends with .pwa")

    found = {}
    for source in options.source:
        for address, text in pages_of(source, options.pages):
            found.setdefault(plain(address), (address, text))

    today = date.today()
    saved = f"Saved {today.day} {today:%B %Y}"
    articles, titles, hosts = [], {}, []
    for key, (address, text) in found.items():
        try:
            body = trafilatura.extract(text, url=address, output_format="html", include_links=True,
                                       include_formatting=True, include_comments=False)
            about = trafilatura.extract_metadata(text, default_url=address)
        except (ValueError, lxml_html.etree.LxmlError) as problem:
            print(f"Left out {address}: {problem}", file=sys.stderr)
            continue
        if not body:
            continue

        def target(href, base=address):
            link = plain(urljoin(base, href.strip()))
            for name in (link, unquote(link)):
                if name in found and name != plain(base):
                    return name
            return None

        converter = Converter(target)
        converter.feed(body)
        blocks = converter.finish()
        if not text_of(blocks):
            continue
        host = urlsplit(address).hostname or (about and about.hostname) or ""
        host = host.removeprefix("www.")
        title = " ".join((about and about.title or "").split()) or Path(unquote(urlsplit(address).path)).stem or host
        # The page starts with its title, where it comes from and when it was saved.
        if blocks[0].kind == "heading" and text_of(blocks[:1]) == title:
            del blocks[0]
        top = [Block(kind="heading", level=1, inlines=[TextRun(title)])]
        if host:
            top.append(Block(kind="paragraph", inlines=[TextRun(host, bold=True)]))
        top.append(Block(kind="paragraph", inlines=[TextRun(saved)]))
        # The reader finds a page by its title.
        titles[title] = titles.get(title, 0) + 1
        shown = title if titles[title] == 1 else f"{title} ({titles[title]})"
        articles.append(ArticleInput(slug=key, title=shown, blocks=top + blocks))
        hosts.append(host)
    if not articles:
        sys.exit("No page with a text to read.")

    # Links to pages that turned out to have no text become plain text.
    known = {article.slug for article in articles}
    for article in articles:
        for block in article.blocks:
            block.inlines = [TextRun(run.text) if getattr(run, "target_slug", None) not in known | {None} else run
                             for run in block.inlines]
    hosts = [host for host in hosts if host]
    name = options.name or (max(set(hosts), key=hosts.count) if hosts else Path(options.pwa).stem)
    result = build_archive(articles, collection_name=name.encode()[:24].decode("utf-8", "ignore"))
    Path(options.pwa).write_bytes(result.data)
    print(f"{result.article_count} of {len(found)} pages, {len(result.data) / 1e3:.0f} KB")


if __name__ == "__main__":
    main()
