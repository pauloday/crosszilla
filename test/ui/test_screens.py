#!/usr/bin/env python3
"""Opens every screen and checks that each still looks as in the snapshot.

    python3 test/ui/test_screens.py            compare; the pictures that differ go to .cache/ui/changed/
    python3 test/ui/test_screens.py --update   the screens are right as they are now: make them the snapshot

The exit code is 0 when all are the same, 2 when some differ, and 1 when the firmware does not build or a step fails.
"""

import argparse
import os
import shutil
import subprocess
import sys

sys.dont_write_bytecode = True  # keep the checkout clean

import build_sim  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
SCENE = os.path.join(HERE, "scenes", "everything.json")
SNAPSHOT = os.path.join(HERE, "scenes", "everything.tsv")
CHANGED = os.path.join(build_sim.CACHE, "changed")


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--update", action="store_true", help="make the screens as they are now the snapshot")
    parser.add_argument("--no-build", action="store_true", help="use the program as it was built last")
    options = parser.parse_args()

    command = [sys.executable, os.path.join(HERE, "screenshot.py"), "--scene", SCENE, "--each"]
    if options.no_build:
        command.append("--no-build")
    if options.update:
        # A run that fails halfway leaves the snapshot as it was.
        os.makedirs(build_sim.CACHE, exist_ok=True)
        fresh = os.path.join(build_sim.CACHE, "snapshot.tsv")
        result = subprocess.run([*command, "--hashes", fresh]).returncode
        if result == 0:
            shutil.move(fresh, SNAPSHOT)
            print("The snapshot is up to date.")
        return result

    shutil.rmtree(CHANGED, ignore_errors=True)  # of the last run
    result = subprocess.run([*command, "--compare", SNAPSHOT, "--out", CHANGED]).returncode
    if result == 0:
        print("Passed: every screen is as in the snapshot.")
    elif result == 2:
        print(f"Failed: look at the pictures in {CHANGED}. If they are right, run this again with --update.")
    return result


if __name__ == "__main__":
    sys.exit(main())
