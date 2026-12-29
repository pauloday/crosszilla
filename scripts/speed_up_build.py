"""
PlatformIO pre: script: make repeat builds faster without changing what is compiled.

1. PlatformIO sets up a library again for every path that leads to it in the
   dependency graph, thousands of times in this project. The first time does
   all the work, so later ones return at once.
2. SCons keeps the list of headers each source file includes and scans only the
   files that changed. After the build directory was wiped, which PlatformIO
   does when a source file is added or removed or platformio.ini changes, every
   file is scanned again, in case a new header hides another one.
3. `build_cache_dir` in platformio.ini brings the compiled files back after a
   wipe. The linked firmware is large and new in every build, so it stays out,
   and files that no build used for two weeks are deleted.
"""

from pathlib import Path
import time

from SCons.Script import SetOption, Touch

Import("env")  # noqa: F821

MAX_AGE_SECONDS = 14 * 24 * 60 * 60


def set_up_libraries_once():
    # PlatformIO loads this module under a private name, so reach it through a method that it adds.
    module = env.ConfigureProjectLibBuilder.method.__globals__  # noqa: F821
    library, project = module["LibBuilderBase"], module["ProjectAsLibBuilder"]
    set_up = library.build

    def build(self):
        if self.is_built and not isinstance(self, project):
            return []
        return set_up(self)

    library.build = build


def remember_includes():
    SetOption("implicit_cache", 1)
    scanned = "$BUILD_DIR/includes_scanned"
    if not Path(env.subst(scanned)).exists():  # noqa: F821
        SetOption("implicit_deps_changed", 1)
    # Not on firmware.elf: the order of its hooks differs after a wipe, which would link it twice.
    env.AddPostAction("checkprogsize", Touch(scanned))  # noqa: F821


def trim_cache():
    env.NoCache([f"$BUILD_DIR/firmware.{kind}" for kind in ("elf", "bin")])  # noqa: F821
    oldest = time.time() - MAX_AGE_SECONDS
    for path in Path(env.subst("$BUILD_CACHE_DIR")).glob("*/*"):  # noqa: F821
        if path.stat().st_mtime < oldest:
            path.unlink()


set_up_libraries_once()
remember_includes()
if env.subst("$BUILD_CACHE_DIR"):  # noqa: F821
    trim_cache()
