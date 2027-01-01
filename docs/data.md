# SD-card data

Paths below are absolute from the microSD root. Hidden files and folders are generally excluded from library scans.

| Path | Contents |
| --- | --- |
| `/` and visible subfolders | EPUB and TXT books indexed by the library |
| `<book>.sdr/` beside a book | The book's X-Ray file: `xray_cache.json` or `xray_cache.lua` |
| `/fonts/` | TTF and OTF reading and interface fonts |
| `/music/` | Music and playlists |
| `/audiobooks/` | Audiobooks and their playback state |
| `/podcasts/` | Podcast episodes, feeds, and playback state |
| `/voice-notes/` | Recorded WAV files and adjacent transcription text |
| `/speech/` | Optional on-device dictation data |
| `/maps/areas/` | Map region descriptions |
| `/maps/base/` | Offline map tiles |
| `/maps/points/` | Searchable places and place details |
| `/directions/` | [Directions](directions.md), turn by turn |
| `/pocketwiki/` | PocketWiki `.pwa` article archives |
| `/sites/` | Saved websites, also `.pwa` archives |
| `/connections/` | Text files with the [connections](#connections) of the local internet |
| `/mail/` | The fetched mails, and those waiting to be sent |
| `/texts/` | Text messages, one file per conversation |
| `/crossguide.ini` | The address of the [library](library.md) |
| `/.crosspoint/` | Application indexes, reading state, bookmarks, and other persistent state |

The `/.crosspoint` state path and legacy macro names are retained so existing cards and source components remain compatible.

## X-Ray files

An X-Ray lists a book's people, places and terms, with a summary of each chapter. The firmware reads the files of the [X-Ray plugin for KOReader](https://github.com/ultimatejimmy/xray.koplugin); it does not make or change them. For `Dune.epub`, copy KOReader's `Dune.sdr` folder to the same folder as the book. Only the file in it named `xray_cache.lua`, the plugin's own data, or `xray_cache.json`, its [documented format](https://github.com/ultimatejimmy/xray.koplugin/blob/main/docs/EXTERNAL_DATA_FORMAT.md), is needed. With both, the newer one is used. The limit is 5 MB.

Without KOReader, `setup/make_xray.py` makes the folder from an EPUB. It sends the book's text to Claude on your own Claude API account, and shows the cost and asks first:

```sh
pip install anthropic
export ANTHROPIC_API_KEY=...   # a key from https://platform.claude.com
python3 setup/make_xray.py Dune.epub
```

Entries, names and descriptions stay hidden until the page they belong to. Chapters are matched by their number in the contents, so use the file with the same edition of the book. KOReader's page numbers do not apply here: where a file gives nothing better, what happens in a chapter shows at the end of that chapter. Links between entries, story groups and edits made in the plugin are not used.

## Maps

A map installation uses the three `/maps` subdirectories together. Region files describe the areas shown in the map menu, base files contain tiles, and point files contain places. `setup/build_map_tiles.py` builds all three from an OpenStreetMap extract, and [`setup/install.py`](library.md) runs it for you. Copy the complete `maps` directory to the card.

Personal markers are stored in `/.crosspoint/map_markers.txt`, one marker per line:

```text
latitude,longitude,name
```

Map data is © OpenStreetMap contributors and is available under ODbL. Preserve the attribution displayed by the firmware when distributing map data.

## Wiki archives

Place `.pwa` files directly in `/pocketwiki`. Multiple archives are supported. Reading positions and saved articles are stored separately under `/.crosspoint/wiki`, so replacing an archive does not intentionally erase that state.

PocketWiki archives can be produced from Wikipedia titles or Markdown by the PocketWiki companion tools, and from ZIM files by `setup/convert_zim.py`. Image support and available formatting depend on the archive producer.

## Saved websites

`setup/save_site.py` turns web pages into an archive for `/sites`, one file per website. It keeps the text of each page, like the reader mode of a browser, and links between the saved pages work.

```sh
python3 -m pip install -r setup/requirements.txt
python3 setup/save_site.py https://example.org/notes/ /path/to/card/sites/notes.pwa --pages 50
```

It takes addresses, and what other tools have archived: `.html` files, folders of them, `.warc` and `.warc.gz` files, and `.zim` files. `--pages` follows links from an address to more pages in the same folder of the website, where its `robots.txt` allows it. A page that is made by scripts in the browser has no text to save: save it as `.html` from the browser first.

## Connections

A file `/connections/<name>.ini` has a part for each connection. This one has a mail address and a server:

```ini
[Mail]
type = mail
address = paul@example.org
password = abcd efgh ijkl mnop

[Home server]
type = server
address = home.example:8080
key = 7f3k-22qa
get = texts, sites, wikis, mail
```

The name in brackets is the one on the screen, and each can be used once. `get` has one or more of `texts`, `sites`, `wikis` and `mail`. `key` can be left out. Lines that start with `#` or `;` are comments. If something is wrong, the reader shows the number of the line and uses nothing from the file. It reads all `.ini` files in the folder, and adds the connections made on the reader to the end of `device.ini`, or of another file you name there. If an address is on more than once, the first one is used.

Passwords in these files are plain text: whoever has the card can read them. Use an app password, never the one of your account; an app password can be withdrawn at the mail service if the card is lost.

Which files and connections are on, and when each last connected, is in `/.crosspoint/connections.txt`.

### What a server answers

The reader sends a GET request to the address, and the server answers with a zip file. Without `https://` in front of the address it uses plain `http`; for `https` the server needs a certificate from a public authority. With a `key`, the request has the header `Authorization: Bearer <key>`, and an answer of 401 or 403 means that the key is wrong.

The zip has these folders, each only if there is something in it:

| Folder | Files | Goes to |
| --- | --- | --- |
| `texts` | `<name>.txt`, in the [format of the texts](#texts) | `/texts` |
| `sites` | `<name>.pwa`, from `setup/save_site.py` | `/sites` |
| `pocketwiki` or `wiki` | `<name>.pwa`, from `setup/convert_zim.py` | `/pocketwiki` |
| `mail` or `emails` | `<name>.eml`, a whole mail in each | the reader's list of mails |

The folders can be inside another folder. Everything else in the zip is ignored, and so is what `get` does not ask for.

A file takes the place of the one with the same name on the card. What is not in the zip stays on the card, so a server can send only what is new. Two things are different from plain unzipping:

- Texts written on the reader that are still `me?` stay in the conversation until the new file has them, as `me` with the same time and message.
- A mail with the name of an earlier one replaces it, and stays read or bookmarked. The newest 500 mails of each server are kept, and the bookmarked ones.

The zip is on the card while it is unpacked, so there has to be room for both. It can have up to 2 GB.

## Texts

Each conversation is a UTF-8 file `/texts/<name>.txt` with a message per line. The parts of a line are separated by a tab:

```text
seconds since 1970 (UTC)	sender	message
```

The sender is `me` for a message you sent, `me?` for one written on the reader that is waiting to be sent, and empty for the person the file is named after. In a group it is the name of the person. A line break in a message is `\n`, and a backslash is `\\`.

A program that brings texts adds lines, and changes `me?` to `me` when it has sent a message. The reader shows the last 300 messages of a conversation. What has been read is in `/.crosspoint/texts.txt`.

## Mail

The mails of all addresses are in `/mail`, as plain text: whoever has the card can read them. Those of an address that you no longer use stay there; delete the folder to get rid of them, and the reader fetches the others again. The address and its password are in the [connections file](#connections). Mails waiting to be sent are in `/mail/outbox`; one the server refused is renamed to end in `.refused`.

The reader checks the certificates of mail servers. `scripts/make_mail_roots.py` lists the authorities it trusts.

## Audio and voice notes

Audio libraries use their folder names to select music, audiobook, or podcast behavior. Podcast feed lists and generated indexes remain inside `/podcasts`; music indexes and playlists remain inside `/music`.

Voice notes are written to `/voice-notes`. Each recording can have a matching `.txt` file containing its transcription. Dictation additionally requires the model data in `/speech`.

## Backup and updates

Back up the whole card before experimenting with new maps, archives, or firmware. Firmware upload does not format the card. Application indexes can be rebuilt from books and media, but reading positions, markers, saved articles, recordings, and settings should be copied as part of a backup.
