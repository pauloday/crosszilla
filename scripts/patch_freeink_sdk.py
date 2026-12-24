"""Apply the project's changes to the freeink-sdk submodule (patches/freeink-sdk.patch).

Runs before every build. Run it by hand to patch the SDK without building:
python3 scripts/patch_freeink_sdk.py
"""

import os
import subprocess
import sys


def git_apply(sdk, patch, *options):
    return subprocess.run(
        ["git", "apply", "--whitespace=nowarn", *options, patch], cwd=sdk, capture_output=True, text=True
    )


def patch_sdk(root):
    sdk = os.path.join(root, "freeink-sdk")
    patch = os.path.join(root, "patches", "freeink-sdk.patch")
    for library in ("libs/display/epdiy/src", "libs/assets/Icons/lucide/icons"):
        if not os.path.isdir(os.path.join(sdk, library)):
            sys.exit("ERROR: freeink-sdk is missing or incomplete. Run: git submodule update --init --recursive")
    if git_apply(sdk, patch, "--check", "--reverse").returncode == 0:
        return
    result = git_apply(sdk, patch)
    if result.returncode != 0:
        sys.exit(
            f"ERROR: patches/freeink-sdk.patch does not apply:\n{result.stderr}\n"
            "If freeink-sdk still has an older version of the patch, see docs/submodules.md."
        )
    print("Applied patches/freeink-sdk.patch")


if "Import" in globals():
    Import("env")  # noqa: F821 (SCons-injected global)
    patch_sdk(env.subst("$PROJECT_DIR"))  # noqa: F821
elif __name__ == "__main__":
    patch_sdk(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
