#!/usr/bin/env python3
"""Turn a Kiwix file (.zim) into a wiki archive (.pwa) for the card's pocketwiki folder.

    python3 -m pip install -r setup/requirements.txt
    python3 setup/convert_zim.py wikipedia_en_top.zim top.pwa --name "Top articles"

It uses PocketWiki's converter and archive writer, but reads the .zim file itself: PocketWiki 1.0 finds no articles with
the current libzim. The text and the links between articles are kept, pictures are not. The whole archive is held in
memory, so start with a small .zim file.
"""

import argparse
import posixpath
from urllib.parse import unquote, urlsplit

from libzim.reader import Archive
from pocketwiki.archive import ArticleInput, build_archive
from pocketwiki.html_convert import html_to_blocks


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("zim")
    parser.add_argument("pwa")
    parser.add_argument("--name", default="", help="the wiki's name on the reader, at most 24 bytes")
    options = parser.parse_args()

    zim = Archive(options.zim)
    pages = {}  # path -> title
    redirects = {}
    for number in range(zim.entry_count):
        entry = zim.get_entry_by_id(number)
        if entry.is_redirect:
            redirects[entry.path] = entry.get_redirect_entry().path
        elif entry.get_item().mimetype.startswith("text/html"):
            pages[entry.path] = entry.title or entry.path

    def link_from(page):
        def target(href):
            parts = urlsplit(href)
            if parts.scheme or parts.netloc or not parts.path:
                return None
            path = posixpath.normpath(posixpath.join(posixpath.dirname(page), unquote(parts.path))).lstrip("/")
            path = redirects.get(path, path)
            return path if path in pages else None
        return target

    articles = []
    for path, title in pages.items():
        html = bytes(zim.get_entry_by_path(path).get_item().content).decode("utf-8", "replace")
        blocks = html_to_blocks(html, link_from(path))
        if blocks:
            articles.append(ArticleInput(slug=path, title=title, blocks=blocks))
    if not articles:
        raise SystemExit(f"{options.zim} has no articles.")
    result = build_archive(articles, collection_name=options.name)
    with open(options.pwa, "wb") as file:
        file.write(result.data)
    print(f"{result.article_count} articles, {len(result.data) / 1e6:.1f} MB")


if __name__ == "__main__":
    main()
