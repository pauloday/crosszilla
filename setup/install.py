#!/usr/bin/env python3
"""Build Crossguide and everything for its SD card.

    python3 setup/install.py --push            # and put it in the library's git repository
    python3 setup/install.py --copy /media/me/CARD
    python3 setup/install.py --zip

It works in three steps: it builds the firmware, prepares the card's files in build/sdcard, and then pushes, copies or
zips them. The options can be combined; without one it stops after the second step.

crossguide.ini, which the first run makes, has the address of the library and the folders to look in for wiki archives
(.pwa, or .zim to convert) and maps (.osm.pbf to build, or a finished folder with "base" in it). What was made from a
file is kept until that file changes. docs/library.md explains the library.
"""

import argparse
import configparser
import importlib.util
import os
import re
import shutil
import subprocess
import sys
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BUILD = ROOT / "build"
CARD = BUILD / "sdcard"
MADE = BUILD / "made"
FIRMWARE = ROOT / ".pio/build/metalio_eink4_plus/firmware.bin"

GITHUB_FILE_LIMIT = 100 * 1024**2  # a larger file needs Git LFS
LFS_FILE_LIMIT = 2 * 1024**3
FAT_FILE_LIMIT = 4 * 1024**3 - 1

FIRST_CONFIG = """\
[library]
# The git repository on GitHub with the files of your SD card. Empty: no library.
git = {git}
# A GitHub access key, for a private repository. It is only copied to the card, never pushed or zipped.
key = {key}

[input]
# Folders with wiki archives (.pwa, .zim) and maps (.osm.pbf, or finished map folders).
wiki = input/wiki
maps = input/maps
"""


def say(text):
    print(text, flush=True)


def run(*command, cwd=ROOT):
    command = [str(part) for part in command]
    try:
        code = subprocess.run(command, cwd=cwd).returncode
    except FileNotFoundError:
        sys.exit(f"{command[0]} is not installed.")
    if code:
        sys.exit(f"This failed: {' '.join(command)}")


def git(*arguments):
    """Runs git in the card folder and returns what it prints."""
    result = subprocess.run(["git", *map(str, arguments)], cwd=CARD, stdout=subprocess.PIPE)
    if result.returncode:
        sys.exit(f"This failed in {CARD}: git {' '.join(map(str, arguments))}")
    return result.stdout.decode("utf-8", "surrogateescape")


def read_config(path):
    if not path.exists():
        address = key = ""
        if sys.stdin.isatty():
            address = input("Address of your library's git repository on GitHub (Enter for none): ").strip()
            if address:
                key = input("Access key for the reader, if the repository is private (Enter for none): ").strip()
        path.touch(mode=0o600)
        path.write_text(FIRST_CONFIG.format(git=address, key=key), encoding="utf-8")
        say(f"Wrote {path}")
    config = configparser.ConfigParser(interpolation=None)
    config.read(path, encoding="utf-8")
    return config


def on_card(path):
    """Whether a file belongs on the card. The reader has the same rule (belongsOnCard in src/network/CardSync.cpp)."""
    return all(not re.search(r'^[. ]|[. ]$|[\x00-\x1f\\:*?"<>|]', name) for name in path.split("/"))


def card_files():
    for folder, folders, names in os.walk(CARD):
        folders[:] = sorted(name for name in folders if on_card(name))
        for name in sorted(names):
            file = Path(folder, name)
            if on_card(name) and not file.is_symlink():
                yield file


# --- 1. the firmware ---

def build_firmware():
    if not importlib.util.find_spec("platformio"):
        sys.exit("PlatformIO is not installed: python3 -m pip install -r requirements.txt")
    run(sys.executable, "-m", "platformio", "run", "-e", "metalio_eink4_plus")


# --- 2. the card's files ---

def same(source, target):
    """FAT keeps times to two seconds."""
    if not target.is_file():
        return False
    a, b = source.stat(), target.stat()
    return a.st_size == b.st_size and abs(a.st_mtime - b.st_mtime) <= 2


def place(source, target):
    """Puts a file in the card folder, as a link where the disk can do that, so that maps are not stored twice."""
    if same(source, target):
        return
    target.parent.mkdir(parents=True, exist_ok=True)
    target.unlink(missing_ok=True)
    try:
        os.link(source, target)
    except OSError:
        shutil.copy2(source, target)


def fetch_library(address):
    """Makes the card folder a checkout of the library, or brings it up to date. Returns the branch."""
    head = git("ls-remote", "--symref", address, "HEAD")
    found = re.search(r"^ref: refs/heads/(\S+)\tHEAD", head, re.M)
    if not (CARD / ".git").exists():
        branch = found[1] if found else "main"
        git("init", "-q", "-b", branch)
        git("config", "core.autocrlf", "false")
        git("remote", "add", "origin", address)
        if found:
            if shutil.which("git-lfs"):
                git("lfs", "install", "--local")
            git("fetch", "-q", "--depth", "1", "origin", f"{branch}:refs/remotes/origin/{branch}")
            git("reset", "-q", f"origin/{branch}")
            git("checkout-index", "-a", "-q")  # files that are there already stay
        return branch
    if git("config", "remote.origin.url").strip() != address:
        sys.exit(f"{CARD} belongs to another library. Move it away and run this again.")
    branch = git("symbolic-ref", "--short", "HEAD").strip()
    if found:
        git("pull", "-q", "--ff-only", "origin", branch)
    return branch


def make(source, target, build):
    """Runs build(temporary path), unless `target` was made from this very file."""
    stamp = target.with_name(target.name + ".from")
    state = f"{source.stat().st_size} {source.stat().st_mtime_ns}"
    if target.exists() and stamp.exists() and stamp.read_text() == state:
        return
    for module in ("osmium", "shapely", "libzim", "pocketwiki"):
        if not importlib.util.find_spec(module):
            sys.exit(f"{source.name} has to be converted first, which needs more packages:\n"
                     "python3 -m pip install -r setup/requirements.txt")
    say(f"Converting {source.name}")
    part = target.with_name("part-" + target.name)
    target.parent.mkdir(parents=True, exist_ok=True)
    for old in (part, target):
        if old.is_dir():
            shutil.rmtree(old)
        else:
            old.unlink(missing_ok=True)
    build(part)
    part.rename(target)
    stamp.write_text(state)


def prepare_wiki(folder):
    for source in sorted(folder.rglob("*")):
        if source.suffix == ".pwa":
            place(source, CARD / "pocketwiki" / source.name)
        elif source.suffix == ".zim":
            target = MADE / "wiki" / (source.stem + ".pwa")
            name = source.stem.replace("_", " ").encode()[:24].decode("utf-8", "ignore")
            make(source, target, lambda part: run(
                sys.executable, ROOT / "setup/convert_zim.py", source, part, "--name", name))
            place(target, CARD / "pocketwiki" / target.name)


def prepare_maps(folder):
    finished = [base.parent for base in sorted(folder.rglob("base")) if base.is_dir()]
    for source in sorted(folder.rglob("*.osm.pbf")):
        name = source.name.removesuffix(".osm.pbf").removesuffix("-latest")
        target = MADE / "maps" / name
        make(source, target, lambda part: run(
            sys.executable, ROOT / "setup/build_map_tiles.py", source, part, "--name", name.replace("-", " ").title()))
        finished.append(target)
    for source in finished:
        for part in ("areas", "base", "points"):
            for file in sorted((source / part).rglob("*")):
                if file.is_file() and on_card(file.name):
                    place(file, CARD / "maps" / file.relative_to(source))


def prepare_card(config):
    CARD.mkdir(parents=True, exist_ok=True)
    address = config.get("library", "git", fallback="").strip()
    branch = fetch_library(address) if address else None
    for kind, prepare in (("wiki", prepare_wiki), ("maps", prepare_maps)):
        folder = config.get("input", kind, fallback="").strip()
        if folder and (ROOT / folder).is_dir():
            prepare(ROOT / folder)
    if not same(FIRMWARE, CARD / "firmware.bin"):
        shutil.copy2(FIRMWARE, CARD / "firmware.bin")
    # Without the key and the folders: this file is pushed and zipped.
    (CARD / "crossguide.ini").write_text(f"[library]\ngit = {address}\n", encoding="utf-8", newline="\n")
    for file in card_files():
        if file.stat().st_size > FAT_FILE_LIMIT:
            sys.exit(f"{file} is over 4 GB, which an SD card in the FAT32 format cannot hold.")
    say(f"The card's files are in {CARD}")
    return address, branch


# --- 3. push, copy, zip ---

def push(branch):
    leave_out = []
    for file in card_files():
        size, name = file.stat().st_size, file.relative_to(CARD).as_posix()
        if size > LFS_FILE_LIMIT:
            leave_out.append(name)
            say(f"Not pushed, GitHub takes no file over 2 GB: {name} (--copy puts it on the card)")
        elif size > GITHUB_FILE_LIMIT:
            if not shutil.which("git-lfs"):
                sys.exit(f"{name} is over 100 MB. GitHub takes it only with Git LFS: https://git-lfs.com")
            git("lfs", "install", "--local")
            git("lfs", "track", "--filename", name)
    escaped = ["/" + re.sub(r"([*?\[\]\\#! ])", r"\\\1", name) for name in leave_out]
    (CARD / ".git/info/exclude").write_text("".join(line + "\n" for line in escaped), encoding="utf-8")
    git("add", "-A")
    if git("status", "--porcelain"):
        git("commit", "-q", "-m", "Update the card")
    git("push", "-q", "origin", f"HEAD:refs/heads/{branch}")
    git("update-ref", f"refs/remotes/origin/{branch}", "HEAD")
    say("Pushed. On the reader: Tools > Check for updates.")


def repository_name(address):
    found = re.search(r"github\.com[/:]([^/\s]+/[^/\s]+?)(\.git)?/*$", address)
    return found[1] if found else None


def write_list(target, repository, branch):
    """Tells the reader which files of the library it has, so that it fetches only later changes. Files that an
    earlier copy or update put there and that have left the library are deleted, as the reader does it."""
    git("update-index", "-q", "--refresh")
    if git("status", "--porcelain") or git("rev-parse", "HEAD") != git("rev-parse", f"origin/{branch}"):
        say("These files are not all in the library yet. Until you use --push, an update on the reader brings back "
            "the library's own version of a changed file.")
        return
    listed = {}
    for line in git("ls-tree", "-r", "-l", "-z", "HEAD").split("\0"):
        if line:
            fields, path = line.split("\t", 1)
            mode, _, sha, size = fields.split()
            if mode in ("100644", "100755") and on_card(path):
                listed[path] = f"{sha} {size} {path}\n"
    file = target / ".crosspoint/library.txt"
    if file.exists():
        header, *lines = file.read_text(encoding="utf-8").splitlines()
        if header.split(" ")[0] == repository:
            for path in (line.split(" ", 2)[2] for line in lines):
                if path not in listed and on_card(path):
                    (target / path).unlink(missing_ok=True)
    order = sorted(listed, key=lambda path: path.encode("utf-8", "surrogateescape"))
    text = f"{repository} {git('rev-parse', 'HEAD').strip()}\n" + "".join(listed[path] for path in order)
    file.write_text(text, encoding="utf-8", errors="surrogateescape", newline="\n")


def copy(target, address, key, branch):
    if not target.is_dir():
        sys.exit(f"{target} is not a folder.")
    count = 0
    for file in card_files():
        to = target / file.relative_to(CARD)
        if not same(file, to):
            to.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(file, to)
            shutil.copystat(file, to)
            count += 1
    repository = repository_name(address)
    if repository:
        (target / ".crosspoint").mkdir(exist_ok=True)
        if key:
            (target / ".crosspoint/library_key.txt").write_text(key + "\n", encoding="utf-8")
        write_list(target, repository, branch)
    elif address:
        say("The reader can only update from a library on github.com.")
    say(f"Copied {count} new or changed files to {target}. To install the firmware on the reader: Tools > System > "
        "SD card firmware update, then firmware.bin.")


def make_zip():
    target = BUILD / "crossguide-card.zip"
    part = target.with_name("part-" + target.name)
    with zipfile.ZipFile(part, "w", zipfile.ZIP_DEFLATED, strict_timestamps=False) as archive:
        for file in card_files():
            archive.write(file, file.relative_to(CARD).as_posix())
    part.replace(target)
    say(f"Wrote {target}. Unzip it at the top of an SD card.")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--config", type=Path, default=ROOT / "crossguide.ini", help="default: crossguide.ini")
    parser.add_argument("--push", action="store_true", help="commit the card's files to the library and push them")
    parser.add_argument("--copy", type=Path, metavar="FOLDER", help="copy new and changed files to an SD card")
    parser.add_argument("--zip", action="store_true", help="write build/crossguide-card.zip")
    options = parser.parse_args()
    config = read_config(options.config)
    if options.push and not config.get("library", "git", fallback="").strip():
        sys.exit(f"--push needs the library's address in {options.config}")

    build_firmware()
    address, branch = prepare_card(config)
    if options.push:
        push(branch)
    if options.copy:
        copy(options.copy, address, config.get("library", "key", fallback="").strip(), branch)
    if options.zip:
        make_zip()


if __name__ == "__main__":
    main()
