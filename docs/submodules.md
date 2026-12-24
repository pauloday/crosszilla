# Submodules

`freeink-sdk/` is a Git submodule, with two submodules of its own. Get all three before the first build and after a pull that moves a pin:

```bash
git submodule update --init --recursive
```

| Directory | Upstream | Revision |
| --- | --- | --- |
| `freeink-sdk/` | https://github.com/Free-Ink/freeink-sdk.git | `c434977703076359ea68332ccaae2c52156214f1` |
| `freeink-sdk/libs/display/epdiy/` | https://github.com/Free-Ink/epdiy.git | `76d3793abf81f0bf9a7c1818495cd76d7679314f` |
| `freeink-sdk/libs/assets/Icons/lucide/` | https://github.com/lucide-icons/lucide | `c81680e066f45b640743ca78ae36cdedda3f0318` |

PlatformIO libraries pinned in `platformio.ini` are package dependencies, not submodules.

## The project's SDK changes

The project's changes to the SDK and EPDiy are in `patches/freeink-sdk.patch`. Every build runs `scripts/patch_freeink_sdk.py`, which applies the patch unless it is already there. The submodule therefore always looks modified after a build; `.gitmodules` hides that from `git status`.

To change the SDK, edit the files in `freeink-sdk/` and write the patch again before you commit:

```bash
{ git -C freeink-sdk diff --ignore-submodules
  git -C freeink-sdk/libs/display/epdiy diff --src-prefix=a/libs/display/epdiy/ --dst-prefix=b/libs/display/epdiy/
} > patches/freeink-sdk.patch
```

New files need `git add -N` in their submodule first.

When a pull brings a new version of the patch, the build stops because the old one is still applied. If you have no SDK edits of your own to keep, remove it and build again:

```bash
git -C freeink-sdk checkout -- .
git -C freeink-sdk/libs/display/epdiy checkout -- .
git submodule sync --recursive
git submodule update --init --recursive
```
