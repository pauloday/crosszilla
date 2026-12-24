"""Apply the project's changes to the vendored FreeInk SDK."""

import os
import subprocess
import sys


def git_apply(sdk, patch, *options):
    sdk = os.path.realpath(sdk)
    patch = os.path.realpath(patch)
    discovered = subprocess.run(
        ["git", "rev-parse", "--show-toplevel"], cwd=sdk, capture_output=True, text=True
    )
    root = discovered.stdout.strip() if discovered.returncode == 0 else sdk
    directory = os.path.relpath(sdk, root)
    command = ["git", "apply", "--whitespace=nowarn"]
    if directory != ".":
        command.append(f"--directory={directory}")
    return subprocess.run(
        [*command, *options, patch], cwd=root, capture_output=True, text=True
    )


def patch_sdk(root):
    sdk = os.path.join(root, "freeink-sdk")
    patch = os.path.join(root, "patches", "freeink-sdk.patch")
    if not os.path.isdir(os.path.join(sdk, "libs")):
        sys.exit("ERROR: freeink-sdk is missing or incomplete")
    if git_apply(sdk, patch, "--check", "--reverse").returncode == 0:
        return
    result = git_apply(sdk, patch)
    if result.returncode != 0:
        sys.exit(
            f"ERROR: patches/freeink-sdk.patch does not apply:\n{result.stderr}\n"
            "Restore the pinned SDK sources before building again."
        )
    print("Applied patches/freeink-sdk.patch")


if "Import" in globals():
    Import("env")  # noqa: F821 (SCons-injected global)
    patch_sdk(env.subst("$PROJECT_DIR"))  # noqa: F821
elif __name__ == "__main__":
    patch_sdk(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
