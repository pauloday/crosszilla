# Vendored module pins

The first standalone build uses source copies rather than nested Git metadata. These copies are temporary: once the new repository is set up and compiling, the following directories can be converted back into submodules at the exact revisions below.

| Directory | Upstream | Branch | Revision |
| --- | --- | --- | --- |
| `freeink-sdk/` | https://github.com/maxvoltar/freeink-sdk.git | `kaft` | `005af4c54e79e4405c73ea0aa2574da30baf5224` |
| `freeink-sdk/libs/display/epdiy/` | https://github.com/Free-Ink/epdiy.git | `esp32s31` | `76d3793abf81f0bf9a7c1818495cd76d7679314f` |
| `freeink-sdk/libs/assets/Icons/lucide/` | https://github.com/lucide-icons/lucide | — | `c81680e066f45b640743ca78ae36cdedda3f0318` |

Only the required SDK modules and EPDiy sources are currently vendored. Unused SDK examples, documentation trees, and tools are not part of the standalone source closure. The Lucide copy retains its license and the 35 SVGs referenced by the icon manifests; unrelated packages, workflows, and documentation are omitted.

After conversion, check out these revisions and run `git submodule update --init --recursive`. Keep `patches/freeink-sdk.patch` and `scripts/patch_freeink_sdk.py`: the build applies the project's SDK changes after checkout and skips them when they are already present. To write the patch again after an SDK edit, reverse the old patch in a copy of `freeink-sdk/` (`git apply -R`), commit that copy, put the edited files over it and save `git diff`. Then check that it applies forward to the copy and in reverse to `freeink-sdk/`. PlatformIO libraries pinned in `platformio.ini` remain normal package dependencies rather than submodules.
