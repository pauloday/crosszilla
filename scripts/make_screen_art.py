#!/usr/bin/env python3
"""Regenerates the artwork headers from the drawings in assets/ui/:

  src/images/ScreenArt.h                     boot, sleep and crash screen art
  src/components/icons/statusBarIcons.h      status bar icons
  src/components/icons/controlCenterIcons.h  quick settings icons
  src/components/icons/uiIcons.h             list, header and picker icons
  src/components/icons/emptyStateIcons.h     96 px icons of the empty screens
  src/components/icons/buttonDeviceArt.h     Button mapping device drawing
  src/components/icons/poi_icons.h           the places on the map

Run it after changing a drawing or one of the lists below, and commit the headers
with the drawing: the firmware build does not run it.

  assets/ui/icons/*.svg    24x24 icons, most of them Lucide outline icons under the names used here
  assets/ui/titles/*.png   title blocks at 2x (556 px wide); only the title rows
                           are used, the subtitle is UI text

Needs rsvg-convert (librsvg) and ImageMagick. Usage:
  python3 scripts/make_screen_art.py

Fills and strokes in an icon are ink (#20201f or black), gray (#a09e9b), dark gray
(#5c5b59) or white, which cuts a hole in what is below it. Any other color is left out.

Masks are 1 bit, row-major, MSB first, natural orientation, 0 = ink. The large ones
(empty screens, the move icon, the device drawing) are stored as raw deflate, see
PackedMask in components/MaskIcon.h. Screen art sizes are physical pixels (1.5x UI
scale: every size is a multiple of 3, so it maps to whole logical units).
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SCREEN_ICON = 192  # px; the 24 px component at 8x
STATUS_ICON = 96  # px; 24 design px at 4x, twice the panel size: the halved mask gives the edges their grays
TITLE_ROWS = 105  # 2x px kept from the top of a title block

SCREEN_ICONS = [("IconBoot", "book"), ("IconSleep", "sleep"), ("IconError", "error")]
SCREEN_TITLES = [("TitleBoot", "boot"), ("TitleShhh", "sleep"), ("TitleCrash", "crash")]
STATUS_ICONS = [
    ("icon_bolt", "bolt"),
]
CONTROL_ICONS = [
    ("icon_cc_minus", "minus"),
    ("icon_cc_plus", "plus"),
    ("icon_cc_moon", "moon"),
    ("icon_cc_portrait", "orientation-portrait"),
    ("icon_cc_portraitInverted", "orientation-portrait-inverted"),
    ("icon_cc_landscape", "orientation-landscape"),
    ("icon_cc_landscapeInverted", "orientation-landscape-inverted"),
    ("icon_cc_inverted", "inverted"),
    ("icon_cc_and", "and"),
    ("icon_cc_icicle", "icicle"),
    ("icon_cc_flame", "flame"),
    ("icon_cc_sun", "sun"),
    ("icon_cc_headphones", "headphones"),
    ("icon_cc_pageTurner", "page-turner"),
]
# List rows, screen headers, picker options and the keyboard.
UI_ICONS = [
    ("icon_k_trash", "trash"),
    ("icon_k_chevronRight", "chevron-right"),
    ("icon_k_folder", "folder-closed"),
    ("icon_k_folderOpen", "folder-open"),
    ("icon_k_book", "book"),
    ("icon_k_wifi", "wifi-100"),
    ("icon_k_library", "library"),
    ("icon_k_hotspot", "hotspot"),
    ("icon_k_usb", "usb"),
    ("icon_k_bluetooth", "bluetooth"),
    ("icon_k_refresh", "refresh"),
    ("icon_k_search", "search"),
    ("icon_k_cloud", "cloud"),
    ("icon_k_add", "add"),
    ("icon_k_finished", "finished"),
    ("icon_k_arrowLeft", "arrow-left"),
    ("icon_k_arrowRight", "arrow-right"),
    ("icon_k_arrowUp", "arrow-up"),
    ("icon_k_arrowDown", "arrow-down"),
    ("icon_k_menu", "alignment-justified"),
    ("icon_k_backspace", "backspace"),
    ("icon_k_clear", "clear"),
    ("icon_k_shift", "shift-active"),
    ("icon_k_space", "space"),
    ("icon_k_cursor_left", "cursor-left"),
    ("icon_k_cursor_right", "cursor-right"),
    ("icon_k_microphone", "microphone"),
    ("icon_k_landscape", "orientation-landscape"),
    ("icon_k_portrait", "orientation-portrait"),
    ("icon_k_info", "info"),
    ("icon_k_home", "home"),
    ("icon_k_list", "list"),
    ("icon_k_type", "type"),
    ("icon_k_device", "device"),
    ("icon_k_advanced", "advanced"),
    ("icon_k_bookmarks", "bookmarks"),
    ("icon_k_clippings", "clippings"),
    ("icon_k_more", "more"),
    ("icon_k_forward", "forward"),
    ("icon_k_child", "child"),
    ("icon_k_childTertiary", "child-tertiary"),
    ("icon_k_screenshot", "screenshot"),
    ("icon_k_qr", "qr"),
    ("icon_k_clearCache", "clear-cache"),
    ("icon_k_x", "x"),
    ("icon_k_wifiSignal100", "wifi-signal-100"),
    ("icon_k_wifiSignal66", "wifi-signal-66"),
    ("icon_k_wifiSignal33", "wifi-signal-33"),
    ("icon_k_lock", "lock"),
    ("icon_k_play", "play"),
    ("icon_k_time", "time"),
    ("icon_k_image", "image"),
    ("icon_k_map", "map"),
    ("icon_k_globe", "globe"),
    ("icon_k_speaker", "speaker"),
    ("icon_k_bookOpen", "book-open"),
    ("icon_k_wiki", "wiki"),
    ("icon_k_checked", "checked"),
    ("icon_k_calculator", "calculator"),
    ("icon_k_dictionary", "dictionary"),
    ("icon_k_article", "article"),
    ("icon_k_sources", "sources"),
    ("icon_k_wrench", "wrench"),
    ("icon_k_chip", "chip"),
    ("icon_k_here", "here"),
    ("icon_k_back", "back"),
    ("icon_k_areas", "areas"),
    ("icon_k_settingsDisplay", "settings-display"),
    ("icon_k_settingsControls", "settings-controls"),
    ("icon_k_plug", "plug"),
    ("icon_k_fileFolder", "file-folder"),
    ("icon_k_fileBook", "file-book"),
    ("icon_k_fileImage", "file-image"),
    ("icon_k_fileFont", "file-font"),
    ("icon_k_fileOther", "file-other"),
    ("icon_k_headphones", "headphones"),
    ("icon_k_pause", "pause"),
    ("icon_k_jumpBack", "jump-back"),
    ("icon_k_jumpForward", "jump-forward"),
    ("icon_k_previous", "previous"),
    ("icon_k_next", "next"),
    ("icon_k_shuffle", "shuffle"),
    ("icon_k_repeat", "repeat"),
    ("icon_k_repeatOne", "repeat-one"),
    ("icon_k_volumeHigh", "volume-high"),
    ("icon_k_music", "music"),
    ("icon_k_podcast", "podcast"),
    ("icon_k_audiobook", "audiobook"),
    ("icon_k_recordings", "recordings"),
    ("icon_k_artist", "artist"),
    ("icon_k_download", "download"),
    ("icon_k_album", "album"),
    ("icon_k_sleep", "sleep"),
    ("icon_k_vibrate", "vibrate"),
    ("icon_k_chevronUp", "chevron-up"),
    ("icon_k_chevronDown", "chevron-down"),
]
# Screen offset: the 96 px move icon, rendered at 2 panel px per design px.
MOVE_ICON = 192
# Empty Library screens: 96 design px icons, in the tertiary gray.
EMPTY_ICONS = [
    ("icon_empty_unread", "empty-unread"),
    ("icon_empty_finished", "empty-finished"),
    ("icon_empty_book", "empty-book"),
    ("icon_empty_file", "empty-file"),
    # Message screens (error, result and empty states).
    ("icon_empty_sd_card", "empty-sd-card"),
    ("icon_empty_image", "empty-image"),
    ("icon_empty_error", "empty-error"),
    ("icon_empty_wifi", "empty-wifi"),
    ("icon_empty_wifi_failed", "empty-wifi-failed"),
    ("icon_empty_lock", "empty-lock"),
    ("icon_empty_sync", "empty-sync"),
    ("icon_empty_cloud", "empty-cloud"),
    ("icon_empty_list", "empty-list"),
    ("icon_empty_settings", "empty-settings"),
    ("icon_empty_crosspoint", "empty-crosspoint"),
    ("icon_empty_usb", "empty-usb"),
    ("icon_empty_bluetooth", "empty-bluetooth"),
    ("icon_empty_music", "empty-music"),
    ("icon_empty_podcast", "empty-podcast"),
]
EMPTY_ICON = 192  # px; 96 design px at 2x
# Button mapping device drawing (123.387 x 205.645 design px), at 2 panel px per design px:
# (svg, C name, width, height).
BUTTON_DEVICE = ("button-device", "kButtonDeviceMask", 247, 411)

# Places on the map, in the order of MapSafetyCategory (activities/map/MapPointTypes.h).
POI_ICONS = [
    ("Water", "water"),
    ("Shelter", "shelter"),
    ("Hut", "hut"),
    ("Lodging", "lodging"),
    ("Fuel", "fuel"),
    ("Hospital", "hospital"),
    ("Pharmacy", "pharmacy"),
    ("Rescue", "rescue"),
    ("EmergencyPhone", "emergency-phone"),
    ("Transport", "transport"),
    ("Shop", "shop"),
]
POI_ICON = 40  # panel px: a white sign in a black circle


MAGICK = shutil.which("magick") or shutil.which("convert") or "magick"  # ImageMagick 7 or 6


def run(*args):
    return subprocess.run(args, check=True, capture_output=True)


def to_mask(args):
    """Runs ImageMagick and returns (width, height, 1-bit rows with 0 = black)."""
    pbm = run(MAGICK, *args, "-colorspace", "Gray", "-threshold", "50%", "pbm:-").stdout
    # P4: header, then rows of bytes with 1 = black.
    m = re.match(rb"P4\s+(\d+)\s+(\d+)\s", pbm)
    return int(m.group(1)), int(m.group(2)), bytes(b ^ 0xFF for b in pbm[m.end():])


def rasterize(svg_text, w, h, tmp):
    svg = os.path.join(tmp, "icon.svg")
    with open(svg, "w") as f:
        f.write(svg_text)
    png = os.path.join(tmp, "icon.png")
    with open(png, "wb") as f:
        f.write(run("rsvg-convert", "-w", str(w), "-h", str(h), svg).stdout)
    return to_mask([png, "-background", "white", "-alpha", "remove"])


LAYER_COLORS = {"mask": {"#20201f", "#000", "#000000", "black"}, "gray": {"#a09e9b", "#92908d"}, "dark": {"#5c5b59"}}
BACKDROP = {"#f5f5f5", "#dcdad5"}  # the canvas around an icon in a Figma export
WHITE = {"#fff", "#ffffff", "white"}


def read_svg(path):
    """An icon without Figma's clip paths and styles, which only repeat
    its frame and colors, and with the default fill written out."""
    with open(path) as f:
        src = f.read()
    src = re.sub(r"<clipPath\b.*?</clipPath>\n?", "", src, flags=re.S)
    src = re.sub(r'\sclip-path="[^"]*"', "", src)
    src = re.sub(r'\sstyle="[^"]*"', "", src)
    root = re.search(r"<svg\b[^>]*>", src).group(0)
    if not re.search(r"\sfill=", root):
        src = src.replace(root, root[:-1] + ' fill="#000">', 1)
    return src


def layer_masks(path, w, h, tmp, layers=tuple(LAYER_COLORS)):
    """The mask of each color layer of an icon, None where it has nothing to draw."""
    src = read_svg(path)
    known = set().union(WHITE, BACKDROP, {"none"}, *LAYER_COLORS.values())
    masks = []
    for layer in layers:

        def recolor(m):
            color = m.group(2).lower()
            if color not in known:
                print(f"warning: {os.path.basename(path)}: leaving out {m.group(1)} {color}", file=sys.stderr)
                known.add(color)
            new = "#000" if color in LAYER_COLORS[layer] else "#fff" if color in WHITE else "none"
            return f' {m.group(1)}="{new}"'

        data = rasterize(re.sub(r'\s(fill|stroke)="([^"]*)"', recolor, src), w, h, tmp)[2]
        masks.append(None if all(b == 0xFF for b in data) else data)
    if not any(masks):
        sys.exit(f"error: {path} renders empty")
    return masks


def icon_mask(path, w, h, tmp):
    return w, h, layer_masks(path, w, h, tmp, ("mask",))[0]


def mask_arts(items, icons, tmp):
    """Emits per icon one array per non-empty layer: `<name>_mask` (ink), `<name>_gray` and
    `<name>_dark`, then `<name>`, a MaskArt {ink, gray, dark}."""
    text = ""
    for name, f in items:
        names = []
        for layer, data in zip(LAYER_COLORS, layer_masks(f"{icons}/{f}.svg", STATUS_ICON, STATUS_ICON, tmp)):
            if data:
                text += array(f"{name}_{layer}", data)
            names.append(f"{name}_{layer}" if data else "nullptr")
        text += f"static constexpr MaskArt {name} = {{{', '.join(names)}}};\n\n"
    return text


def title_mask(path):
    base = ["(", path, "-background", "white", "-alpha", "remove", "-crop", f"556x{TITLE_ROWS}+0+0", "+repage", ")"]
    trim = run(MAGICK, *base, "-colorspace", "Gray", "-threshold", "50%", "-trim", "-format", "%w", "info:").stdout
    w = int(trim) + 6
    w += (-w) % 3
    return to_mask(base + ["-gravity", "center", "-background", "white", "-extent", f"{w}x{TITLE_ROWS}"])


def array(name, data):
    s = f"static const uint8_t {name}[] = {{\n"
    for i in range(0, len(data), 16):
        s += "    " + ", ".join(f"0x{b:02X}" for b in data[i : i + 16]) + ",\n"
    return s + "};\n\n"


def packed(name, w, h, data):
    """`name`, a PackedMask (components/MaskIcon.h): the 1-bit mask as raw deflate. For large art."""
    packer = zlib.compressobj(9, zlib.DEFLATED, -15, 9)
    deflated = packer.compress(data) + packer.flush()
    return (
        array(f"{name}_deflated", deflated)
        + f"static constexpr PackedMask {name} = {{{name}_deflated, sizeof({name}_deflated), {w}, {h}}};\n\n"
    )


def gray_packed(name, svg_path, size, tmp):
    """An icon drawn in the gray only, as a PackedMask."""
    ink, gray, dark = layer_masks(svg_path, size, size, tmp)
    if ink or dark or not gray:
        sys.exit(f"error: {svg_path}: expected only the gray layer")
    return packed(name, size, size, gray)


def write(path, text):
    with open(os.path.join(ROOT, path), "w") as f:
        f.write(text)


def main():
    src = os.path.join(ROOT, "assets/ui")
    icons = os.path.join(src, "icons")
    with tempfile.TemporaryDirectory() as tmp:
        # Screen art: 0 = ink.
        arrays, dims = "", ""
        items = [(n, icon_mask(f"{icons}/{f}.svg", SCREEN_ICON, SCREEN_ICON, tmp)) for n, f in SCREEN_ICONS]
        items += [(n, title_mask(f"{src}/titles/{f}.png")) for n, f in SCREEN_TITLES]
        for name, (w, h, data) in items:
            arrays += f"// {name}: {w}x{h}\n" + array(name, data)
            dims += f"constexpr int {name}W = {w};\nconstexpr int {name}H = {h};\n"
        write(
            "src/images/ScreenArt.h",
            "#pragma once\n#include <cstdint>\n\n// Generated by scripts/make_screen_art.py from assets/ui. 1-bit masks,\n"
            "// 0 = ink, physical pixels (see the script header).\n\n" + arrays + dims,
        )

        # Status bar icons.
        text = (
            "#pragma once\n#include <cstdint>\n\n#include \"components/MaskIcon.h\"\n\n"
            "// Generated by scripts/make_screen_art.py from assets/ui. Status bar\n"
            "// icons (24x24 in the design) as 1-bit masks in natural orientation: bit 0 = ink.\n"
            "// `<name>_mask` is the primary layer, `<name>_gray` and `<name>_dark` the secondary\n"
            "// grays (only where the icon has them); `<name>` groups them for drawMaskArt.\n"
            f"constexpr int STATUS_ICON_SRC = {STATUS_ICON};\n\n"
        )
        text += mask_arts(STATUS_ICONS, icons, tmp)
        write("src/components/icons/statusBarIcons.h", text.rstrip("\n") + "\n")

        # Quick settings icons: same format as the status bar icons.
        text = (
            "#pragma once\n#include <cstdint>\n\n#include \"components/MaskIcon.h\"\n\n"
            "// Generated by scripts/make_screen_art.py from assets/ui. Frontlight\n"
            "// panel icons (24x24 in the design) as 1-bit masks in natural orientation: bit 0 = ink.\n"
            "// Drawn by drawMaskArt; same format and size as statusBarIcons.h.\n"
            f"constexpr int CC_ICON_SRC = {STATUS_ICON};\n\n"
        )
        text += mask_arts(CONTROL_ICONS, icons, tmp)
        write("src/components/icons/controlCenterIcons.h", text.rstrip("\n") + "\n")

        # List, header and picker icons: same format as the status bar icons.
        text = (
            "#pragma once\n#include <cstdint>\n\n#include \"components/MaskIcon.h\"\n\n"
            "// Generated by scripts/make_screen_art.py from assets/ui. List row, screen\n"
            "// header and picker icons (24x24 in the design) as 1-bit masks in natural\n"
            "// orientation: bit 0 = ink. Drawn by drawMaskArt.\n"
            f"constexpr int UI_ICON_SRC = {STATUS_ICON};\n\n"
        )
        text += mask_arts(UI_ICONS, icons, tmp)
        text += "// Screen offset: the 96 px move icon. Drawn by drawPackedMask.\n"
        text += gray_packed("icon_k_arrowMove", f"{icons}/arrow-move.svg", MOVE_ICON, tmp)
        write("src/components/icons/uiIcons.h", text.rstrip("\n") + "\n")

        # Empty screen icons: one gray layer each, at 96 design px, packed.
        text = (
            "#pragma once\n#include <cstdint>\n\n#include \"components/MaskIcon.h\"\n\n"
            "// Generated by scripts/make_screen_art.py from assets/ui. The 96 px icons of the\n"
            "// empty and message screens, bit 0 = ink. Drawn by drawPackedMask.\n\n"
        )
        for name, f in EMPTY_ICONS:
            text += gray_packed(name, f"{icons}/{f}.svg", EMPTY_ICON, tmp)
        write("src/components/icons/emptyStateIcons.h", text.rstrip("\n") + "\n")

        # Button mapping device drawing.
        name, cname, w, h = BUTTON_DEVICE
        text = (
            "#pragma once\n#include <cstdint>\n\n#include \"components/MaskIcon.h\"\n\n"
            "// Generated by scripts/make_screen_art.py from assets/ui. The Button mapping\n"
            "// device drawings, bit 0 = ink. Drawn by drawPackedMask.\n\n"
        )
        text += packed(cname, *icon_mask(f"{icons}/{name}.svg", w, h, tmp))
        write("src/components/icons/buttonDeviceArt.h", text.rstrip("\n") + "\n")

        # Places on the map: bit 0 = black. The white of the sign is part of the drawing.
        text = (
            "#pragma once\n\n#include <Icon.h>\n\n#include <cstdint>\n\n"
            "// Generated by scripts/make_screen_art.py from assets/ui. The places on the map, one\n"
            "// per MapSafetyCategory, bit 0 = black. Drawn by MapPointMarks.cpp.\n\n"
        )
        table = ""
        for category, f in POI_ICONS:
            with open(f"{icons}/poi-{f}.svg") as svg:
                w, h, data = rasterize(svg.read(), POI_ICON, POI_ICON, tmp)
            name = "icon_poi_" + f.replace("-", "_")
            text += array(f"{name}_bits", data)
            text += f"static const freeink::Icon {name} = {{{w}, {h}, {h // 2}, {name}_bits}};\n\n"
            table += f"    &{name},".ljust(32) + f"// {category}\n"
        text += (
            "// Indexed by MapSafetyCategory.\n"
            "static const freeink::Icon* const kPoiIconByCategory[] = {\n"
            f"    nullptr,                    // Unknown\n{table}}};\n"
        )
        write("src/components/icons/poi_icons.h", text)


if __name__ == "__main__":
    main()
