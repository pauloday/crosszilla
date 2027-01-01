"""Makes the sample card of screenshot.py: a book, and a little of whatever else the reader opens."""

import json
import math
import os
import shutil
import struct
import wave
import zipfile
import zlib

BOOK = "/Alice.epub"

# Lewis Carroll, Alice's Adventures in Wonderland (1865), in the public domain.
CHAPTERS = (
    ("Down the rabbit-hole", (
        "Alice was beginning to get very tired of sitting by her sister on the bank, and of having nothing to do: once or "
        "twice she had peeped into the book her sister was reading, but it had no pictures or conversations in it, “and "
        "what is the use of a book,” thought Alice “without pictures or conversations?”",
        "So she was considering in her own mind (as well as she could, for the hot day made her feel very sleepy and "
        "stupid), whether the pleasure of making a daisy-chain"
        '<a epub:type="noteref" href="#note1">1</a>'
        " would be worth the trouble of getting up and picking the daisies, when "
        "suddenly a White Rabbit with pink eyes ran close by her."
        '<a epub:type="noteref" href="#note2">2</a>',
        "There was nothing so <i>very</i> remarkable in that; nor did Alice think it so <i>very</i> much out of the way to "
        "hear the Rabbit say to itself, “Oh dear! Oh dear! I shall be late!” (when she thought it over afterwards, it "
        "occurred to her that she ought to have wondered at this, but at the time it all seemed quite natural); but when "
        "the Rabbit actually <i>took a watch out of its waistcoat-pocket</i>, and looked at it, and then hurried on, Alice "
        "started to her feet, for it flashed across her mind that she had never before seen a rabbit with either a "
        "waistcoat-pocket, or a watch to take out of it, and burning with curiosity, she ran across the field after it, and "
        "fortunately was just in time to see it pop down a large rabbit-hole under the hedge.",
        "In another moment down went Alice after it, never once considering how in the world she was to get out again.",
        "The rabbit-hole went straight on like a tunnel for some way, and then dipped suddenly down, so suddenly that Alice "
        "had not a moment to think about stopping herself before she found herself falling down a very deep well.",
        "Either the well was very deep, or she fell very slowly, for she had plenty of time as she went down to look about "
        "her and to wonder what was going to happen next.",
    )),
    ("The pool of tears", (
        "“Curiouser and curiouser!” cried Alice (she was so much surprised, that for the moment she quite forgot how to "
        "speak good English); “now I’m opening out like the largest telescope that ever was! Good-bye, feet!”",
        "Just then her head struck against the roof of the hall: in fact she was now more than nine feet high, and she at "
        "once took up the little golden key and hurried off to the garden door.",
    )),
    ("A caucus-race and a long tale", (
        "They were indeed a queer-looking party that assembled on the bank—the birds with draggled feathers, the animals "
        "with their fur clinging close to them, and all dripping wet, cross, and uncomfortable.",
        "The first question of course was, how to get dry again: they had a consultation about this, and after a few minutes "
        "it seemed quite natural to Alice to find herself talking familiarly with them, as if she had known them all her "
        "life.",
    )),
)  # fmt: skip


NOTES = (
    '<aside epub:type="footnote" id="note1"><p>1. Daisies tied into a string.</p></aside>'
    '<aside epub:type="footnote" id="note2"><p>2. A white rabbit has pink eyes.</p></aside>'
)

# The X-Ray of the book, as docs/data.md describes it.
XRAY = {
    "schema_version": "1.0",
    "characters": [
        {"name": "Alice", "role": "Main character", "description": "A curious girl.", "chapter_index": 1},
        {"name": "White Rabbit", "role": "Guide", "description": "Is late, and has a watch.", "chapter_index": 1},
    ],
    "locations": [{"name": "Rabbit-hole", "category": "Way in", "description": "Under the hedge.", "chapter_index": 1}],
    "terms": [{"name": "Caucus-race", "category": "Game", "description": "Dries the wet.", "chapter_index": 3}],
    "timeline": [{"chapter": "Down the rabbit-hole", "event": "Alice follows the rabbit.", "chapter_index": 1}],
}
WORDS = {"alice": "A girl’s name.", "bank": "The land beside a river.", "rabbit": "A small animal with long ears."}


def png(width, height, gray):
    """A grayscale PNG file."""

    def part(name, data):
        return struct.pack(">I", len(data)) + name + data + struct.pack(">I", zlib.crc32(name + data))

    lines = b"".join(b"\0" + gray[y * width : (y + 1) * width] for y in range(height))
    head = struct.pack(">IIBBBBB", width, height, 8, 0, 0, 0, 0)
    return b"\x89PNG\r\n\x1a\n" + part(b"IHDR", head) + part(b"IDAT", zlib.compress(lines)) + part(b"IEND", b"")


def cover():
    """The rabbit-hole: rings that get darker."""
    width, height = 300, 450
    return png(width, height, bytes(
        min(240, int(math.hypot(x - width / 2, (y - height / 2) * 0.8) / 18) * 24)
        for y in range(height) for x in range(width)
    ))  # fmt: skip


def bmp(width, height, gray):
    """A grayscale BMP file."""
    line = (width + 3) // 4 * 4
    lines = b"".join(gray[y * width : (y + 1) * width].ljust(line, b"\0") for y in reversed(range(height)))
    colors = b"".join(bytes((i, i, i, 0)) for i in range(256))
    start = 54 + len(colors)
    return (
        struct.pack("<2sIII", b"BM", start + len(lines), 0, start)
        + struct.pack("<IiiHHIIiiII", 40, width, height, 1, 8, 0, len(lines), 2835, 2835, 256, 0)
        + colors
        + lines
    )


def page(title, body):
    return (
        '<?xml version="1.0" encoding="utf-8"?>\n<html xmlns="http://www.w3.org/1999/xhtml" '
        f'xmlns:epub="http://www.idpf.org/2007/ops"><head><title>{title}</title></head><body>{body}</body></html>'
    )


def write_book(path):
    names = [f"chapter{i + 1}.xhtml" for i in range(len(CHAPTERS))]
    items = "".join(f'<item id="c{i}" href="{n}" media-type="application/xhtml+xml"/>' for i, n in enumerate(names))
    spine = "".join(f'<itemref idref="c{i}"/>' for i in range(len(names)))
    links = "".join(f'<li><a href="{n}">{title}</a></li>' for n, (title, _) in zip(names, CHAPTERS))
    files = {
        "META-INF/container.xml": '<?xml version="1.0"?><container version="1.0" xmlns="urn:oasis:names:tc:opendocument:'
        'xmlns:container"><rootfiles><rootfile full-path="book.opf" media-type="application/oebps-package+xml"/>'
        "</rootfiles></container>",
        "book.opf": '<?xml version="1.0" encoding="utf-8"?><package xmlns="http://www.idpf.org/2007/opf" version="3.0" '
        'unique-identifier="id"><metadata xmlns:dc="http://purl.org/dc/elements/1.1/"><dc:identifier id="id">sample-alice'
        "</dc:identifier><dc:title>Alice’s Adventures in Wonderland</dc:title><dc:creator>Lewis Carroll</dc:creator>"
        '<dc:language>en</dc:language><meta name="cover" content="cover"/></metadata><manifest>'
        '<item id="cover" href="cover.png" media-type="image/png" properties="cover-image"/>'
        '<item id="nav" href="nav.xhtml" media-type="application/xhtml+xml" properties="nav"/>'
        f"{items}</manifest><spine>{spine}</spine></package>",
        "nav.xhtml": page("Contents", f'<nav epub:type="toc"><ol>{links}</ol></nav>'),
        "cover.png": cover(),
    }
    for name, (title, paragraphs) in zip(names, CHAPTERS):
        files[name] = page(title, f"<h1>{title}</h1>" + "".join(f"<p>{text}</p>" for text in paragraphs) + NOTES)
    with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as book:
        book.writestr("mimetype", "application/epub+zip", zipfile.ZIP_STORED)
        for name, content in files.items():
            book.writestr(name, content)


def write_sound(path, seconds):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with wave.open(path, "wb") as sound:
        sound.setparams((1, 2, 16000, 0, "NONE", ""))
        half = seconds * 8000
        sound.writeframes(b"".join(
            struct.pack("<h", int(6000 * math.sin(i * (440 if i < half else 660) * math.tau / 16000)))
            for i in range(2 * half)
        ))  # fmt: skip


def write_dictionary(folder):
    """A dictionary in the StarDict format."""
    os.makedirs(folder)
    index, text = b"", b""
    for word, meaning in sorted(WORDS.items()):
        entry = meaning.encode()
        index += word.encode() + b"\0" + struct.pack(">II", len(text), len(entry))
        text += entry
    about = (
        "StarDict's dict ifo file\nversion=2.4.2\nbookname=Small dictionary\n"
        f"wordcount={len(WORDS)}\nidxfilesize={len(index)}\nsametypesequence=m\n"
    )
    for ending, content in (("ifo", about.encode()), ("idx", index), ("dict", text)):
        with open(os.path.join(folder, f"small.{ending}"), "wb") as file:
            file.write(content)


def write(card):
    # A map of an invented town and a wiki of three articles.
    shutil.copytree(os.path.join(os.path.dirname(os.path.abspath(__file__)), "sample", "card"), card, dirs_exist_ok=True)
    write_book(card + BOOK)
    os.makedirs(os.path.join(card, "Alice.sdr"))
    with open(os.path.join(card, "Alice.sdr", "xray_cache.json"), "w", encoding="utf-8") as file:
        json.dump(XRAY, file, ensure_ascii=False)
    write_dictionary(os.path.join(card, "dictionaries", "small"))
    with open(os.path.join(card, "Picture.bmp"), "wb") as file:
        file.write(bmp(320, 480, bytes((x + y) * 255 // 798 for y in range(480) for x in range(320))))
    # Enough files for a list of several pages.
    os.makedirs(os.path.join(card, "Letters"))
    for letter in "ABCDEFGHIJKLMNOPQRSTUVWXYZ":
        with open(os.path.join(card, "Letters", f"{letter} letter.txt"), "w", encoding="utf-8") as file:
            file.write(f"The letter {letter}.\n")
    with open(os.path.join(card, "Packing list.txt"), "w", encoding="utf-8") as file:
        file.write("Tent\nStove\nMap\nWarm socks\nA good book\n")
    write_sound(os.path.join(card, "music", "Two notes.wav"), 10)
    write_sound(os.path.join(card, "audiobooks", "Short story", "1.wav"), 10)
    write_sound(os.path.join(card, "audiobooks", "Short story", "2.wav"), 10)
    write_sound(os.path.join(card, "voice-notes", "2026-01-14 09-30.wav"), 4)
    with open(os.path.join(card, "voice-notes", "2026-01-14 09-30.txt"), "w", encoding="utf-8") as file:
        file.write("Buy tea.\n")
