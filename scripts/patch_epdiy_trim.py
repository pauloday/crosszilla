"""Take the waveform trimmer's 17 KB work array out of internal RAM (E-Ink 4 Plus).

EPDiy's my_waveform_trim() keeps `static trimmed_seq_t seqs[16][16]` in .bss for good, though it only runs twice, at
boot. Wi-Fi needs that internal RAM to start. The build compiles a copy in which the array comes from PSRAM and is
freed on return, or from internal RAM for that moment when PSRAM is refused. The SDK's own file is not changed: drop this
script once the SDK carries the same change.
"""

from pathlib import Path

Import("env")  # noqa: F821

EDITS = [
    ("#include <string.h>\n", "#include <esp_heap_caps.h>\n#include <string.h>\n"),
    (
        "    static trimmed_seq_t seqs[16][16];\n",
        "    trimmed_seq_t(*seqs)[16] = heap_caps_calloc_prefer(16, sizeof(*seqs), 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT,\n"
        "                                                       MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);\n"
        "    if (seqs == NULL) {\n        return 0;\n    }\n",
    ),
    (
        "    if (phases > src->phases) {\n        return 0;\n",
        "    if (phases > src->phases) {\n        heap_caps_free(seqs);\n        return 0;\n",
    ),
    ("    return phases;\n}", "    heap_caps_free(seqs);\n    return phases;\n}"),
]


def patch_trim(env, node):
    upstream = Path(node.srcnode().get_abspath()).resolve()
    source = upstream.read_text(encoding="utf-8")
    for before, after in EDITS:
        if source.count(before) != 1:
            raise RuntimeError(f"patch_epdiy_trim.py: review the patch, {upstream} has changed")
        source = source.replace(before, after)
    # The copy is compiled from the build folder: name its header by full path.
    source = source.replace('#include "my_waveform_trim.h"', f'#include "{upstream.with_suffix(".h").as_posix()}"')
    target = Path(env.subst("$BUILD_DIR")) / "patched/my_waveform_trim.c"
    if not target.is_file() or target.read_text(encoding="utf-8") != source:
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text(source, encoding="utf-8")
        print(f"Patched EPDiy waveform trimmer: {target}")
    return env.File(str(target))


env.AddBuildMiddleware(patch_trim, "*my_waveform_trim.c")  # noqa: F821
