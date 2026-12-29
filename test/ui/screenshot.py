#!/usr/bin/env python3
"""Runs the reader's screens on this computer, in the state and with the input you give, and saves pictures of them.

    python3 test/ui/screenshot.py "open settings"
    python3 test/ui/screenshot.py --set settings.screenInverted=1 "open /Alice.epub" "tap 171 300" "shot menu"
    python3 test/ui/screenshot.py --scene test/ui/scenes/reading.json

docs/screenshots.md has every step and everything a scene can set.
"""

import argparse
import calendar
import hashlib
import json
import os
import queue
import re
import shutil
import subprocess
import sys
import tempfile
import threading
import time

sys.dont_write_bytecode = True  # keep the checkout clean

import build_sim  # noqa: E402
import sample_card  # noqa: E402

SCALE = 2  # panel pixels for each design pixel
TAP_MS = 80
HOLD_MS = 800  # a long press starts at 500 ms
KEY_HOLD_MS = 1500
SWIPE_MS = 250
KEY_QUIET_MS = 600  # the reader waits up to 500 ms for a second press of a key
QUIET_MS = 250  # the screen is at rest when nothing was drawn for this long
REST_LIMIT_MS = 30_000
ANSWER_LIMIT_S = 60
LOG_LIMIT_S = 30
DIFFERENT = 2  # exit code when a picture is not as in the older list; 1 is an error
FILE_TIME = "2026-01-10 12:00"  # of the files on the card
KEYS = ("prev", "next", "home", "boot", "power")
SCENE_KEYS = {"card", "files", "flash", "settings", "state", "battery", "charging", "time", "web", "steps"}
SWIPES = {  # from and to, as parts of the screen
    "left": (0.8, 0.5, 0.2, 0.5),
    "right": (0.2, 0.5, 0.8, 0.5),
    "up": (0.5, 0.7, 0.5, 0.3),
    "down": (0.5, 0.3, 0.5, 0.7),
}


class Problem(Exception):
    pass


# The state


def load_scene(path):
    with open(path, encoding="utf-8") as file:
        scene = json.load(file)
    if not isinstance(scene, dict):
        raise Problem(f"{path}: a scene is an object")
    # Paths in a scene start from its folder.
    folder = os.path.dirname(os.path.abspath(path))
    for key in ("card", "flash"):
        if scene.get(key, "sample") != "sample":
            scene[key] = os.path.join(folder, scene[key])
    for key in ("files", "web"):
        for content in scene.get(key, {}).values():
            if isinstance(content, dict) and set(content) == {"from"}:
                content["from"] = os.path.join(folder, content["from"])
    return scene


def set_value(scene, text):
    """--set settings.fontSize=3"""
    path, equals, value = text.partition("=")
    if not equals:
        raise Problem(f"--set {text}: write key=value")
    try:
        value = json.loads(value)
    except ValueError:
        pass  # plain text needs no quotes
    *parents, last = path.split(".")
    for name in parents:
        scene = scene.setdefault(name, {})
        if not isinstance(scene, dict):
            raise Problem(f"--set {text}: {name} holds no keys")
    scene[last] = value


def put(content, path):
    """Writes a file as a scene gives it: text, JSON, or {"from": a file or folder of this computer}."""
    os.makedirs(os.path.dirname(path), exist_ok=True)
    if isinstance(content, dict) and set(content) == {"from"}:
        source = content["from"]
        if not os.path.exists(source):
            raise Problem(f"no such file: {source}")
        if os.path.isdir(source):
            shutil.copytree(source, path, dirs_exist_ok=True)
        else:
            shutil.copyfile(source, path)
        return
    with open(path, "w", encoding="utf-8") as file:
        file.write(content if isinstance(content, str) else json.dumps(content, ensure_ascii=False))


def inside(folder, path):
    full = os.path.normpath(os.path.join(folder, path.lstrip("/")))
    if not full.startswith(folder + os.sep):
        raise Problem(f"not a path on the card: {path}")
    return full


def merge(values, path):
    """Changes some keys of a JSON file on the card. The reader gives those that are missing their defaults."""
    if not values:
        return
    if not isinstance(values, dict):
        raise Problem("settings and state are objects")
    now = {}
    if os.path.exists(path):
        with open(path, encoding="utf-8") as file:
            now = json.load(file)
    put({**now, **values}, path)


def prepare(scene, work):
    """Makes the card and the flash in the folder `work`. Returns the environment for the program."""
    unknown = set(scene) - SCENE_KEYS
    if unknown:
        raise Problem(f"a scene has no {', '.join(sorted(unknown))}; it can have {', '.join(sorted(SCENE_KEYS))}")
    card, flash, web = (os.path.join(work, name) for name in ("card", "flash", "web"))
    for name, target in (("card", card), ("flash", flash)):
        source = scene.get(name, "sample" if name == "card" else None)
        if source and source != "sample":
            if not os.path.isdir(source):
                raise Problem(f"no such folder: {source}")
            shutil.copytree(source, target)
        else:
            os.makedirs(target)
            if source:
                sample_card.write(target)
    for path, content in scene.get("files", {}).items():
        target = inside(card, path)
        if content is None:
            shutil.rmtree(target) if os.path.isdir(target) else os.path.exists(target) and os.remove(target)
        else:
            put(content, target)
    merge(scene.get("settings"), os.path.join(card, ".crosspoint", "settings.json"))
    merge(scene.get("state"), os.path.join(card, ".crosspoint", "state.json"))

    # Lists can be sorted by date.
    for at, _, names in os.walk(card):
        for name in names:
            os.utime(os.path.join(at, name), (seconds(FILE_TIME),) * 2)

    # A clock that someone set by hand, in UTC: without it the reader does not know the time.
    os.makedirs(os.path.join(flash, "autoclock"), exist_ok=True)
    for key, value in (("tz", b"UTC0\0"), ("hand", b"\1")):
        with open(os.path.join(flash, "autoclock", key), "wb") as file:
            file.write(value)

    os.makedirs(web)
    with open(os.path.join(web, "index"), "w", encoding="utf-8") as index:
        for number, (address, content) in enumerate(scene.get("web", {}).items()):
            put(content, os.path.join(web, str(number)))
            index.write(f"{number} {address}\n")

    environment = {name: value for name, value in os.environ.items() if not name.startswith("UISIM_")}
    return {
        **environment,
        "UISIM_CARD": card,
        "UISIM_FLASH": flash,
        "UISIM_WEB": web,
        "UISIM_BATTERY": str(scene.get("battery", 80)),
        "UISIM_USB": "1" if scene.get("charging") else "0",
        "UISIM_CLOCK": str(seconds(scene.get("time", "2026-01-15 10:08"))),
    }


def seconds(text):
    try:
        return calendar.timegm(time.strptime(text, "%Y-%m-%d %H:%M"))
    except (TypeError, ValueError):
        raise Problem(f'not a time: {text}; write "2026-01-15 10:08"') from None


# The reader


class Reader:
    def __init__(self, program, environment, work, verbose):
        self.log = []
        self.log_read = 0  # what "log" steps have seen
        self.work = work
        self.verbose = verbose
        self.answers = queue.Queue()
        self.process = subprocess.Popen(
            [program], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=environment, cwd=work
        )
        self.threads = [threading.Thread(target=task, daemon=True) for task in (self.read_answers, self.read_log)]
        for thread in self.threads:
            thread.start()

    def read_answers(self):
        for line in self.process.stdout:
            self.answers.put(line.decode().strip())
        self.answers.put(None)

    def read_log(self):
        for line in self.process.stderr:
            text = line.decode(errors="replace").rstrip()
            if self.verbose:
                print(text, file=sys.stderr)
            self.log.append(text)

    def tell(self, command):
        try:
            self.process.stdin.write(command.encode() + b"\n")
            self.process.stdin.flush()
            answer = self.answers.get(timeout=ANSWER_LIMIT_S)
        except queue.Empty:
            raise Problem(f"the reader hangs: no answer to “{command}”") from None
        except BrokenPipeError:
            answer = None
        if answer is None:
            raise Problem(f"the reader crashed (exit code {self.process.wait()})")
        status, _, rest = answer.partition(" ")
        if status != "ok":
            raise Problem(rest)
        return rest

    def rest(self, quiet=QUIET_MS):
        self.tell(f"idle {quiet} {REST_LIMIT_MS}")

    def wait_for_log(self, pattern):
        for _ in range(LOG_LIMIT_S * 10):
            while self.log_read < len(self.log):
                self.log_read += 1
                if pattern.search(self.log[self.log_read - 1]):
                    return
            self.tell("wait 100")  # the reader's time goes on only during a command
        raise Problem(f"the log has no line with “{pattern.pattern}”")

    def picture(self):
        """The screen: its width, height and gray pixels."""
        raw = os.path.join(self.work, "picture.pgm")
        self.tell(f"shot {raw}")
        with open(raw, "rb") as file:
            _, size, _, gray = file.read().split(b"\n", 3)
        return (*map(int, size.split()), gray)

    def stop(self):
        if self.process.poll() is None:
            self.process.kill()
        self.process.wait()
        for thread in self.threads:
            thread.join()


# The steps


def numbers(words, *counts):
    """The numbers of a step, as many as one of the counts."""
    if len(words) not in counts:
        raise Problem(f"needs {' or '.join(map(str, counts))} numbers")
    try:
        return [float(word) for word in words]
    except ValueError:
        raise Problem("needs numbers") from None


def panel(values):
    return " ".join(f"{value * SCALE:g}" for value in values)


def do(step, reader, shoot):
    name, _, rest = step.strip().partition(" ")
    rest = rest.strip()
    words = rest.split()
    if name == "shot":
        shoot(rest)
    elif name == "tap":
        reader.tell(f"tap {panel(numbers(words, 2))} {TAP_MS}")
        reader.rest()
    elif name == "hold":
        *place, duration = numbers(words, 2, 3) + ([HOLD_MS] if len(words) == 2 else [])
        reader.tell(f"tap {panel(place)} {duration:g}")
        reader.rest()
    elif name == "swipe":
        if rest in SWIPES:
            short, long = 342, 608
            size = (long, short) if reader.tell("turned") == "1" else (short, long)
            values = [part * size[i % 2] for i, part in enumerate(SWIPES[rest])]
            duration = SWIPE_MS
        else:
            *values, duration = numbers(words, 4, 5) + ([SWIPE_MS] if len(words) == 4 else [])
        reader.tell(f"swipe {panel(values)} {duration:g}")
        reader.rest()
    elif name in ("press", "move"):
        reader.tell(f"{name} {panel(numbers(words, 2))}")
        reader.rest(150)  # shorter than a long press
    elif name == "lift":
        reader.tell("lift")
        reader.rest()
    elif name == "key":
        if not words or words[0] not in KEYS or words[1:] not in ([], ["hold"], ["twice"]):
            raise Problem(f"needs one of {', '.join(KEYS)}, and then nothing, “hold” or “twice”")
        for _ in range(2 if words[1:] == ["twice"] else 1):
            reader.tell(f"key {words[0]} {KEY_HOLD_MS if words[1:] == ['hold'] else TAP_MS}")
        reader.rest(KEY_QUIET_MS)
    elif name == "wait":
        reader.tell(f"wait {numbers(words, 1)[0]:g}")
        reader.rest()
    elif name == "log":
        reader.wait_for_log(re.compile(rest))
        reader.rest()
    elif name == "open":
        if rest.startswith("/") and not os.path.isfile(inside(os.path.join(reader.work, "card"), rest)):
            raise Problem("no such file on the card")
        reader.tell(f"open {rest}")
        reader.rest()
    elif name == "time":
        reader.tell(f"clock {seconds(rest)}")
    elif name == "battery":
        reader.tell(f"battery {numbers(words, 1)[0]:g}")
    elif name == "charging":
        if rest not in ("on", "off"):
            raise Problem("needs “on” or “off”")
        reader.tell(f"usb {int(rest == 'on')}")
    else:
        raise Problem("no such step")


def read_hashes(path):
    """A list of hashes as {name: its hashes, in order}. A name can be there more than once."""
    known = {}
    with open(path, encoding="utf-8") as file:
        for number, line in enumerate(file, 1):
            found, tab, name = line.rstrip("\n").partition("\t")
            if not tab or not re.fullmatch(r"[0-9a-f]{16}", found):
                raise Problem(f"{path}, line {number}: not a hash, a tab and a name")
            known.setdefault(name, []).append(found)
    if not known:
        raise Problem(f"{path} is empty")
    return known


class Export:
    """Where the pictures go: files, or the lines of a list of hashes. With an older list, only those that differ from
    it are files."""

    def __init__(self, out, hashes, older):
        self.out = out
        self.older = read_hashes(older) if older else None  # before the new list, which can be the same file
        self.list = open(hashes, "w", encoding="utf-8") if hashes else None
        self.seen = set()
        self.files = {}  # by hash, those that differ from the older list
        self.count = self.size = self.differences = 0

    def save(self, name, picture, once=False):
        """`once`: not when the same picture was saved before. In a list it still has its line."""
        width, height, gray = picture
        found = hashlib.sha256(b"%d " % width + gray).hexdigest()[:16]
        self.count += 1
        known = found in self.seen
        self.seen.add(found)
        if self.list:
            print(found, name, sep="\t", file=self.list, flush=True)
        if self.older is not None:
            self.compare(name, found, picture)
            return
        if known and (once or self.list):
            return
        png = sample_card.png(width, height, gray)
        self.size += len(png)
        if not self.list:
            print(self.write(name, png))

    def compare(self, name, found, picture):
        left = self.older.get(name)
        before = left.pop(0) if left else None
        if before == found:
            return
        self.differences += 1
        if found not in self.files:
            self.files[found] = self.write(name, sample_card.png(*picture))
        print("changed" if before else "new", name, self.files[found], sep="\t")

    def finish(self):
        """Says which pictures of the older list did not come."""
        for name, left in (self.older or {}).items():
            for _ in left:
                self.differences += 1
                print("missing", name, sep="\t")

    def write(self, name, png):
        path = os.path.join(self.out, name + ".png")
        os.makedirs(self.out, exist_ok=True)
        with open(path, "wb") as file:
            file.write(png)
        return path


def file_name(number, step):
    return f"{number:04} " + re.sub(r"[^\w .-]+", " ", step).strip()[:60]


def run(scene, name, export, work, program, verbose, each):
    """Takes the steps. Returns the folder with the card and the flash that the reader leaves."""
    steps = scene.get("steps", [])
    if not each and not any(step.split()[:1] == ["shot"] for step in steps):
        steps = [*steps, "shot"]

    def begin(number):
        folder = os.path.join(work, str(number))
        os.makedirs(folder)
        reader = Reader(program, prepare(scene, folder), folder, verbose)
        reader.rest()
        return reader

    def shoot(given):
        given = given or name
        if not re.fullmatch(r"[\w][\w .-]*", given):
            raise Problem("the name of a picture has letters, digits, spaces, dots and dashes")
        export.save(given, reader.picture())

    step = "start"
    reader = None
    try:
        reader = begin(0)
        if each:
            export.save(file_name(0, step), reader.picture(), once=True)
        for number, step in enumerate(steps, 1):
            if step == "reset":
                reader.stop()
                shutil.rmtree(reader.work)
                reader = begin(number)
            else:
                do(step, reader, shoot)
            if each and step.split()[0] != "shot":
                export.save(file_name(number, step), reader.picture(), once=True)
        reader.tell("quit")
        return reader.work
    except (Problem, re.error) as problem:
        log = ""
        if reader:
            reader.stop()  # and read the rest of its log
            log = "" if verbose else "\n".join(["", "The end of the log:", *reader.log[-15:]])
        raise Problem(f"{step}: {problem}{log}") from None
    finally:
        if reader:
            reader.stop()


def main():
    parser = argparse.ArgumentParser(
        description=__doc__.split("\n\n")[0], epilog="docs/screenshots.md has the steps and the keys of a scene."
    )
    parser.add_argument("steps", nargs="*", metavar="STEP", help='such as "open map", "tap 171 300" or "shot name"')
    parser.add_argument("--scene", metavar="FILE", help="a JSON file with the state and steps; STEPs come after its own")
    parser.add_argument("--card", metavar="FOLDER", help="use a copy of this folder as the card, not the sample")
    parser.add_argument("--set", action="append", default=[], metavar="KEY=VALUE", help="such as settings.fontSize=3")
    parser.add_argument("--out", metavar="FOLDER", default=os.path.join(build_sim.CACHE, "shots"),
                        help="where the pictures go (default: .cache/ui/shots)")  # fmt: skip
    parser.add_argument("--each", action="store_true", help="a picture after every step, if it is a new one")
    parser.add_argument("--hashes", metavar="FILE", help="write a list with the hash of each picture, and no pictures")
    parser.add_argument("--compare", metavar="FILE",
                        help="compare with an older list of hashes, and save only the pictures that differ from it")  # fmt: skip
    parser.add_argument("--keep", metavar="FOLDER", help="save the card and flash as the steps left them; a new folder")
    parser.add_argument("--no-build", action="store_true", help="use the program as it was built last")
    parser.add_argument("--verbose", action="store_true", help="show the log of the reader")
    options = parser.parse_intermixed_args()
    try:
        scene = load_scene(options.scene) if options.scene else {}
        if options.card:
            scene["card"] = options.card
        for text in options.set:
            set_value(scene, text)
        scene["steps"] = [*scene.get("steps", []), *options.steps]
        if options.keep and os.path.exists(options.keep):
            raise Problem(f"{options.keep} is there already")
        program = os.path.join(build_sim.CACHE, "build", "ui_sim")
        if not options.no_build:
            program = build_sim.build()
        elif not os.path.exists(program):
            raise Problem("nothing is built yet")
        began = time.monotonic()
        name = os.path.splitext(os.path.basename(options.scene))[0] if options.scene else "screen"
        with tempfile.TemporaryDirectory(prefix="ui-") as work:
            export = Export(options.out, options.hashes, options.compare)
            left = run(scene, name, export, work, program, options.verbose, options.each)
            if options.keep:
                for part in ("card", "flash"):
                    shutil.copytree(os.path.join(left, part), os.path.join(options.keep, part))
            export.finish()
            took = f"in {time.monotonic() - began:.0f} s"
            if options.compare:
                print(f"{export.count} pictures compared, {export.differences} differences, {took}")
            elif options.each or options.hashes:
                print(f"{export.count} pictures, {len(export.seen)} of them different, {export.size / 1e6:.1f} MB "
                      f"as PNG, {took}")  # fmt: skip
            if export.differences:
                sys.exit(DIFFERENT)
    except (Problem, OSError, ValueError) as problem:
        sys.exit(f"Error: {problem}")


if __name__ == "__main__":
    main()
