#!/usr/bin/env python3
"""Regenerates the artwork headers from the drawings in assets/ui/:

  src/images/ScreenArt.h                     boot, sleep and crash screen art
  src/components/icons/statusBarIcons.h      status bar icons
  src/components/icons/controlCenterIcons.h  quick settings icons
  src/components/icons/uiIcons.h             list, header and picker icons
  src/components/icons/emptyStateIcons.h     96 px icons of the empty screens
  src/components/icons/turnIcons.h           the turns of directions
  src/components/icons/buttonDeviceArt.h     Button mapping device drawing
  src/components/icons/poi_icons.h           the places on the map

Run it after changing a drawing or one of the lists below, and commit the headers
with the drawing: the firmware build does not run it.

  assets/ui/icons/*.svg    24x24 icons: Lucide's outline icons, under Lucide's names. A number at the
                           end of a name is how many degrees it is turned. Not from Lucide:
                           button-device, empty-crosspoint, cloud-dot, cloud-upload-dot, cloud-download-dot (a
                           ring at the corner of the cloud) and map-pin-fill (the filled map-pin). An icon
                           that looks off the middle of the ring around it when selected is moved with
                           a translate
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

SCREEN_ICONS = [("IconBoot", "book-open"), ("IconSleep", "moon-star"), ("IconError", "skull")]
SCREEN_TITLES = [("TitleBoot", "boot"), ("TitleShhh", "sleep"), ("TitleCrash", "crash")]
STATUS_ICONS = [
    ("icon_zap", "zap"),
]
CONTROL_ICONS = [
    ("icon_cc_minus", "minus"),
    ("icon_cc_plus", "plus"),
    ("icon_cc_smartphone", "smartphone"),
    ("icon_cc_smartphone_180", "smartphone-180"),
    ("icon_cc_smartphone_270", "smartphone-270"),
    ("icon_cc_smartphone_90", "smartphone-90"),
    ("icon_cc_contrast", "contrast"),
    ("icon_cc_ampersand", "ampersand"),
    ("icon_cc_mountain_snow", "mountain-snow"),
    ("icon_cc_flame", "flame"),
    ("icon_cc_sun", "sun"),
    ("icon_cc_headphones", "headphones"),
    ("icon_cc_toggle_left_90", "toggle-left-90"),
]
# List rows, screen headers, picker options and the keyboard.
UI_ICONS = [
    ("icon_k_trash_2", "trash-2"),
    ("icon_k_folder", "folder"),
    ("icon_k_folder_open", "folder-open"),
    ("icon_k_book_open", "book-open"),
    ("icon_k_wifi", "wifi"),
    ("icon_k_library", "library"),
    ("icon_k_router", "router"),
    ("icon_k_usb", "usb"),
    ("icon_k_bluetooth", "bluetooth"),
    ("icon_k_refresh_cw", "refresh-cw"),
    ("icon_k_search", "search"),
    ("icon_k_cloud", "cloud"),
    ("icon_k_circle_plus", "circle-plus"),
    ("icon_k_book_check", "book-check"),
    ("icon_k_arrow_left", "arrow-left"),
    ("icon_k_arrow_right", "arrow-right"),
    ("icon_k_arrow_up", "arrow-up"),
    ("icon_k_arrow_down", "arrow-down"),
    ("icon_k_menu", "menu"),
    ("icon_k_delete", "delete"),
    ("icon_k_circle_x", "circle-x"),
    ("icon_k_arrow_big_up", "arrow-big-up"),
    ("icon_k_space", "space"),
    ("icon_k_chevron_left", "chevron-left"),
    ("icon_k_chevron_right", "chevron-right"),
    ("icon_k_mic", "mic"),
    ("icon_k_smartphone_270", "smartphone-270"),
    ("icon_k_smartphone", "smartphone"),
    ("icon_k_info", "info"),
    ("icon_k_house", "house"),
    ("icon_k_list", "list"),
    ("icon_k_case_sensitive", "case-sensitive"),
    ("icon_k_tablet", "tablet"),
    ("icon_k_wrench", "wrench"),
    ("icon_k_bookmark", "bookmark"),
    ("icon_k_sticky_note", "sticky-note"),
    ("icon_k_ellipsis", "ellipsis"),
    ("icon_k_corner_down_right", "corner-down-right"),
    ("icon_k_aperture", "aperture"),
    ("icon_k_qr_code", "qr-code"),
    ("icon_k_brush_cleaning", "brush-cleaning"),
    ("icon_k_x", "x"),
    ("icon_k_wifi_high", "wifi-high"),
    ("icon_k_wifi_low", "wifi-low"),
    ("icon_k_lock", "lock"),
    ("icon_k_play", "play"),
    ("icon_k_clock", "clock"),
    ("icon_k_image", "image"),
    ("icon_k_map_pin", "map-pin"),
    ("icon_k_map_pin_fill", "map-pin-fill"),
    ("icon_k_earth", "earth"),
    ("icon_k_volume_1", "volume-1"),
    ("icon_k_monitor", "monitor"),
    ("icon_k_cloud_dot", "cloud-dot"),
    ("icon_k_cloud_upload", "cloud-upload"),
    ("icon_k_cloud_upload_dot", "cloud-upload-dot"),
    ("icon_k_cloud_download", "cloud-download"),
    ("icon_k_cloud_download_dot", "cloud-download-dot"),
    ("icon_k_mail", "mail"),
    ("icon_k_message_square", "message-square"),
    ("icon_k_send", "send"),
    ("icon_k_app_window", "app-window"),
    ("icon_k_square_pen", "square-pen"),
    ("icon_k_reply", "reply"),
    ("icon_k_square_check", "square-check"),
    ("icon_k_calculator", "calculator"),
    ("icon_k_book_a", "book-a"),
    ("icon_k_file_text", "file-text"),
    ("icon_k_layers", "layers"),
    ("icon_k_cpu", "cpu"),
    ("icon_k_map", "map"),
    ("icon_k_signpost", "signpost"),
    ("icon_k_route", "route"),
    ("icon_k_footprints", "footprints"),
    ("icon_k_bike", "bike"),
    ("icon_k_bus", "bus"),
    ("icon_k_car", "car"),
    ("icon_k_pointer", "pointer"),
    ("icon_k_plug", "plug"),
    ("icon_k_network", "network"),
    ("icon_k_file", "file"),
    ("icon_k_headphones", "headphones"),
    ("icon_k_pause", "pause"),
    ("icon_k_rotate_ccw", "rotate-ccw"),
    ("icon_k_rotate_cw", "rotate-cw"),
    ("icon_k_skip_back", "skip-back"),
    ("icon_k_skip_forward", "skip-forward"),
    ("icon_k_shuffle", "shuffle"),
    ("icon_k_repeat", "repeat"),
    ("icon_k_repeat_1", "repeat-1"),
    ("icon_k_volume_2", "volume-2"),
    ("icon_k_music", "music"),
    ("icon_k_podcast", "podcast"),
    ("icon_k_book_headphones", "book-headphones"),
    ("icon_k_voicemail", "voicemail"),
    ("icon_k_user", "user"),
    ("icon_k_download", "download"),
    ("icon_k_upload", "upload"),
    ("icon_k_check", "check"),
    ("icon_k_shopping_bag", "shopping-bag"),
    ("icon_k_disc", "disc"),
    ("icon_k_moon_star", "moon-star"),
    ("icon_k_vibrate", "vibrate"),
    ("icon_k_chevron_up", "chevron-up"),
    ("icon_k_chevron_down", "chevron-down"),
    ("icon_k_pilcrow", "pilcrow"),
    ("icon_k_list_ordered", "list-ordered"),
    ("icon_k_quote", "quote"),
    ("icon_k_percent", "percent"),
    ("icon_k_corner_down_left", "corner-down-left"),
    ("icon_k_glasses", "glasses"),
]
# Screen offset: the 96 px move icon, rendered at 2 panel px per design px.
MOVE_ICON = 192
# Empty and message screens: 96 design px icons.
EMPTY_ICONS = [
    ("icon_empty_file_clock", "file-clock"),
    ("icon_empty_book_check", "book-check"),
    ("icon_empty_book_open", "book-open"),
    ("icon_empty_file", "file"),
    # Message screens (error, result and empty states).
    ("icon_empty_card_sim", "card-sim"),
    ("icon_empty_image", "image"),
    ("icon_empty_circle_x", "circle-x"),
    ("icon_empty_wifi", "wifi"),
    ("icon_empty_wifi_off", "wifi-off"),
    ("icon_empty_lock", "lock"),
    ("icon_empty_refresh_cw", "refresh-cw"),
    ("icon_empty_cloud", "cloud"),
    ("icon_empty_list", "list"),
    ("icon_empty_wrench", "wrench"),
    ("icon_empty_crosspoint", "empty-crosspoint"),
    ("icon_empty_usb", "usb"),
    ("icon_empty_bluetooth", "bluetooth"),
    ("icon_empty_music", "music"),
    ("icon_empty_mic", "mic"),
    ("icon_empty_mail", "mail"),
    ("icon_empty_messages_square", "messages-square"),
    ("icon_empty_app_window", "app-window"),
]
# The turns of directions: 24 design px icons, packed.
TURN_ICONS = [
    ("icon_turn_start", "circle-dot"),
    ("icon_turn_straight", "arrow-up"),
    ("icon_turn_left", "corner-up-left"),
    ("icon_turn_right", "corner-up-right"),
    ("icon_turn_slight_left", "arrow-up-left"),
    ("icon_turn_slight_right", "arrow-up-right"),
    ("icon_turn_back", "undo-2-270"),
    ("icon_turn_roundabout", "rotate-ccw"),
    ("icon_turn_bus", "bus"),
    ("icon_turn_train", "train-front"),
    ("icon_turn_ferry", "ship"),
    ("icon_turn_get_off", "log-out"),
    ("icon_turn_arrive", "flag"),
    ("icon_turn_return", "undo-2"),
]
EMPTY_ICON = 192  # px; 96 design px at 2x
# Button mapping device drawing (123.387 x 205.645 design px), at 2 panel px per design px:
# (svg, C name, width, height).
BUTTON_DEVICE = ("button-device", "kButtonDeviceMask", 247, 411)

# Places on the map, in the order of MapSafetyCategory (activities/map/MapPointTypes.h).
POI_ICONS = [
    ("Water", "droplet"),
    ("Shelter", "tent"),
    ("Hut", "house"),
    ("Lodging", "bed"),
    ("Fuel", "fuel"),
    ("Hospital", "hospital"),
    ("Pharmacy", "pill"),
    ("Rescue", "life-buoy"),
    ("EmergencyPhone", "phone-call"),
    ("Transport", "bus"),
    ("Shop", "shopping-bag"),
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


def one_layer_packed(name, svg_path, size, tmp):
    """An icon of one layer as a PackedMask; the code draws it in a gray."""
    layers = [mask for mask in layer_masks(svg_path, size, size, tmp) if mask]
    if len(layers) != 1:
        sys.exit(f"error: {svg_path}: expected one layer")
    return packed(name, size, size, layers[0])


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
        text += one_layer_packed("icon_k_move", f"{icons}/move.svg", MOVE_ICON, tmp)
        write("src/components/icons/uiIcons.h", text.rstrip("\n") + "\n")

        # Empty screen icons: one layer each, at 96 design px, packed.
        text = (
            "#pragma once\n#include <cstdint>\n\n#include \"components/MaskIcon.h\"\n\n"
            "// Generated by scripts/make_screen_art.py from assets/ui. The 96 px icons of the\n"
            "// empty and message screens, bit 0 = ink. Drawn by drawPackedMask.\n\n"
        )
        for name, f in EMPTY_ICONS:
            text += one_layer_packed(name, f"{icons}/{f}.svg", EMPTY_ICON, tmp)
        write("src/components/icons/emptyStateIcons.h", text.rstrip("\n") + "\n")

        # Turns of directions: packed like those.
        text = (
            "#pragma once\n#include <cstdint>\n\n#include \"components/MaskIcon.h\"\n\n"
            "// Generated by scripts/make_screen_art.py from assets/ui. The turns of directions\n"
            "// (24x24 in the design), bit 0 = ink. Drawn by drawPackedMask.\n\n"
        )
        for name, f in TURN_ICONS:
            text += one_layer_packed(name, f"{icons}/{f}.svg", STATUS_ICON, tmp)
        write("src/components/icons/turnIcons.h", text.rstrip("\n") + "\n")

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
