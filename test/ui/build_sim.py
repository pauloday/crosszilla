"""Builds the simulator for screenshot.py: the firmware's screens as a program for this computer.

The firmware's generated headers would land in src/ and lib/, so the build works on a copy of them in .cache/ui/tree and
leaves the checkout alone. Only files that changed are copied and compiled.
"""

import filecmp
import os
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
CACHE = os.path.join(ROOT, ".cache", "ui")
TREE = os.path.join(CACHE, "tree")
GENERATORS = (  # as platformio.ini runs them
    ("gen_i18n.py", "lib/I18n/translations", "lib/I18n", "--strip-unused", "--compress"),
    ("gen_mode_masks.py",),
    ("gen_mapstyle.py",),
    ("build_html.py",),
)


def files_in(folder):
    return {
        os.path.relpath(os.path.join(at, name), folder)
        for at, _, names in os.walk(folder)
        if "__pycache__" not in at
        for name in names
    }


def is_generated(path):
    name = os.path.basename(path)
    return name.endswith(".generated.h") or name in (
        "I18nKeys.h", "I18nStrings.h", "I18nStrings.cpp", "MapStyleDefaults.h", "MapModeMaskDefaults.h"
    )  # fmt: skip


def copy_tree():
    """Copies what changed. True when anything did."""
    changed = False
    for top in ("src", "lib", "scripts", "data"):
        source, copy = os.path.join(ROOT, top), os.path.join(TREE, top)
        wanted = {path for path in files_in(source) if not is_generated(path)}
        for path in files_in(copy) - wanted:
            if not is_generated(path):
                os.remove(os.path.join(copy, path))
                changed = True
        for path in wanted:
            a, b = os.path.join(source, path), os.path.join(copy, path)
            if not os.path.exists(b) or not filecmp.cmp(a, b, shallow=False):
                os.makedirs(os.path.dirname(b), exist_ok=True)
                shutil.copyfile(a, b)
                changed = True
    return changed


def generate():
    """Runs the generators. A file that comes out the same keeps its time, so that nothing is compiled for it."""
    before = {}
    for path in files_in(TREE):
        if is_generated(path):
            path = os.path.join(TREE, path)
            with open(path, "rb") as file:
                before[path] = (file.read(), os.stat(path))
    for script, *arguments in GENERATORS:
        run([sys.executable, os.path.join("scripts", script), *arguments], cwd=TREE)
    for path, (content, stat) in before.items():
        with open(path, "rb") as file:
            if file.read() == content:
                os.utime(path, ns=(stat.st_atime_ns, stat.st_mtime_ns))


def run(command, **options):
    done = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, **options)
    if done.returncode:
        # The compiler names the copy; the file to correct is in the checkout.
        sys.exit(done.stdout.replace(TREE + os.sep, "") + f"\nFailed: {' '.join(command)}")


def build():
    """Returns the path of the program."""
    if not shutil.which("cmake"):
        sys.exit("The simulator needs CMake and a C++20 compiler. See docs/screenshots.md.")
    run([sys.executable, os.path.join(ROOT, "scripts", "patch_freeink_sdk.py")])
    os.makedirs(CACHE, exist_ok=True)
    with open(os.path.join(CACHE, ".gitignore"), "w") as file:
        file.write("*\n")
    done = os.path.join(CACHE, "generated")
    if copy_tree() or not os.path.exists(done):
        if os.path.exists(done):
            os.remove(done)
        generate()
        open(done, "w").close()
    out = os.path.join(CACHE, "build")
    program = os.path.join(out, "ui_sim")
    if not os.path.exists(os.path.join(out, "CMakeCache.txt")):
        print("Building the simulator. The first time takes some minutes.", file=sys.stderr)
        tool = ["-G", "Ninja"] if shutil.which("ninja") else []
        sdk = os.path.join(ROOT, "freeink-sdk", "libs")
        run(["cmake", "-S", os.path.join(ROOT, "test", "ui", "sim"), "-B", out, *tool, "-DCMAKE_BUILD_TYPE=None",
             "-DCMAKE_CXX_FLAGS=-O1", "-DCMAKE_C_FLAGS=-O1", f"-DTREE={TREE}", f"-DSDK={sdk}"])  # fmt: skip
    run(["cmake", "--build", out, "--parallel", str(os.cpu_count() or 2)])
    return program


if __name__ == "__main__":
    print(build())
