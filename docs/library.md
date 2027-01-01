# Library

The library is a private git repository on GitHub with the files of the SD card, in the same folders as on the card. `setup/install.py` fills it, and **Files > Check for updates** (the round arrows) on the reader fetches what changed.

## Set it up

1. Make an empty private repository on GitHub.
2. Make an access key for the reader: a [fine-grained personal access token](https://github.com/settings/personal-access-tokens/new) for only this repository, with the permission Contents: Read-only.
3. On a computer with the [build requirements](../README.md#build), run the script with the card in the computer. The first run asks for the address and the key and writes them to `crossguide.ini`, which git ignores.

```bash
python3 setup/install.py --push --copy /path/to/card
```

4. On the reader, install the firmware with Tools > System > SD card firmware update, then `firmware.bin`.

## The script

It works in three steps:

1. **Firmware:** builds it with PlatformIO.
2. **Card files:** updates `build/sdcard`, a checkout of the library, and adds the firmware, the maps and the wiki archives.
3. **Hand over:** `--push` commits the files and pushes them, `--copy` copies new and changed files to a card or folder, `--zip` writes `build/crossguide-card.zip`. The options can be combined.

It looks for these files in the folders that `crossguide.ini` names under `[input]`:

| Folder | File | Result |
| --- | --- | --- |
| `input/wiki` | `.pwa` | Copied to `/pocketwiki` |
| `input/wiki` | `.zim`, from [Kiwix](https://library.kiwix.org) | Converted, without pictures. The archive is held in memory, so start with a small one |
| `input/maps` | `.osm.pbf`, for example from [Geofabrik](https://download.geofabrik.de) | Built into a map. The extract is held in memory, so use a city or a small region |
| `input/maps` | A folder with `base` in it | Copied to `/maps` as a finished map |

The conversions need `python3 -m pip install -r setup/requirements.txt`. A result is kept until its input file changes. Where two maps meet, one replaces the other's shared tiles, so merge neighbouring extracts first (`osmium merge`).

Add books to `build/sdcard` and use `--push`, or push to the library in any other way. To remove a file, delete it there too: the script does not delete the results of removed input files.

## On the reader

Check for updates compares the repository's file list with the list of its last update. It then:

- fetches new and changed files. No history and no git data are stored on the card.
- deletes files that left the repository. Files that never came from it stay.
- installs the [build of `main`](#firmware-builds) if the reader runs any other build. The library's `firmware.bin` is only copied to the card.

A stopped update goes on where it was. A replaced book loses its reading position. A file you deleted on the reader comes back only when it changes in the library.

| File on the card | Contents |
| --- | --- |
| `/crossguide.ini` | The library's address: `git =` under `[library]`. It is part of the library |
| `/.crosspoint/library_key.txt` | The access key. Only `--copy` writes it; it is never pushed or zipped |
| `/.crosspoint/library.txt` | The files the card has from the library |

The key is stored as plain text, and the firmware does not check the certificate of the servers it connects to. That is why the key should only be able to read this one repository.

## Limits

- The reader can only update from github.com.
- Files over 100 MB need [Git LFS](https://git-lfs.com) on the computer; the script then uses it by itself. GitHub's free plan includes [10 GB of storage and 10 GB of downloads a month](https://docs.github.com/en/billing/concepts/product-billing/git-lfs). Files over 2 GB are left out of the push, but `--copy` still copies them.
- GitHub answers 5,000 requests an hour, and each file is one request. A large map has more tiles than that, so put it on the card with `--copy` the first time.
- Every version of a file stays in the repository's history on GitHub, so do not push a new version of a large map often.
- Hidden files and names that FAT32 cannot hold (with `: * ? " < > |` or a backslash) are skipped.

## Firmware builds

Every commit to `main` is built on GitHub, which then replaces `firmware.bin` in the [Main build](https://github.com/pauloday/crosszilla/releases/tag/main-build) release. The reader compares that file with the build it runs and installs it if they differ, whatever the version. Firmware that you built yourself is therefore replaced by the next check for updates. If a build fails, the file of the last good one stays.
