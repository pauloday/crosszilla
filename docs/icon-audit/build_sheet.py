#!/usr/bin/env python3
"""Build the one-sheet icon audit from decoded firmware masks + source SVGs."""
import io, json, os, re
import numpy as np
from PIL import Image, ImageDraw, ImageFont
import resvg_py

OUT = "/workspace/icon-audit"
ICONS = os.environ.get("AUDIT_ICONS", "/workspace/github__pauloday__crosszilla/assets/ui/icons")
FONT = "/workspace/github__pauloday__crosszilla/lib/EpdFont/builtinFonts/source/NotoSans/NotoSans-Regular.ttf"
FONTB = "/workspace/github__pauloday__crosszilla/lib/EpdFont/builtinFonts/source/NotoSans/NotoSans-Bold.ttf"

f_small = ImageFont.truetype(FONT, 11)
f_label = ImageFont.truetype(FONT, 12)
f_section = ImageFont.truetype(FONTB, 20)
f_title = ImageFont.truetype(FONTB, 28)

C_BG = (255, 255, 255)
C_GUIDE = (225, 225, 225)
C_TEXT = (30, 30, 30)
C_DIM = (120, 120, 120)
C_DUP = (200, 30, 30)      # red: identical bitmap + tone
C_TONE = (230, 160, 30)    # amber: same bitmap, different tone layer
C_SIZE = (240, 110, 0)     # orange: size outlier
C_OFF = (30, 90, 200)      # blue: off-centre
C_NOSRC = (150, 60, 180)   # purple: no source SVG
C_DEAD = (200, 30, 30)     # red text: source with no shipped mask

# ---- findings (from analysis) ----
DUP_IDENTICAL = {  # symbol -> what it duplicates (same bitmap AND tone)
    "ui/icon_k_bookOpen": "icon_k_book", "ui/icon_k_folderOpen": "icon_k_folder",
    "ui/icon_k_here": "icon_k_forward", "ui/icon_k_wifiSignal100": "icon_k_wifi (IoU 0.999)",
}
DUP_TONE = {  # same bitmap, different tone layer (design pattern)
    "ui/icon_k_fileBook": "icon_k_book", "ui/icon_k_fileFolder": "icon_k_folder",
    "ui/icon_k_fileFont": "icon_k_type", "ui/icon_k_fileImage": "icon_k_image",
    "ui/icon_k_advanced": "icon_k_wrench", "ui/icon_k_childTertiary": "icon_k_child",
    "cc/icon_cc_landscape": "icon_k_landscape", "cc/icon_cc_portrait": "icon_k_portrait",
}
SIZE_OUTLIERS = {
    "ui/icon_k_recordings": "97.9% wide - peers 75-85%",
    "cc/icon_cc_sun": "95.8% vs moon 83.3%",
    "ui/icon_k_wifi": "93.8% wide", "ui/icon_k_wifiSignal100": "93.8% wide",
    "ui/icon_k_back": "35.4% wide (chevron 48%, arrows 73%)",
    "ui/icon_k_forward": "35.4% wide", "ui/icon_k_here": "35.4% wide",
    "ui/icon_k_chevronRight": "47.9% wide",
    "ui/icon_k_play": "50%x66.7% (next/prev 67%x63%)",
    "ui/icon_k_pause": "50%x66.7%",
    "ui/icon_k_x": "66.7% vs clear 83.3%",
    "ui/icon_k_clear": "83.3% vs x 66.7%",
    "cc/icon_cc_pageTurner": "54%x94%",
    "cc/icon_cc_plus": "75% bare vs add 83% filled",
}
OFF_CENTRE = {
    "ui/icon_k_child": "(+0.75,-2.25) design px", "ui/icon_k_childTertiary": "(+0.75,-2.25) design px",
    "status/icon_bolt": "(-1,0) design px", "ui/icon_k_music": "(-0.75,0)",
    "ui/icon_k_podcast": "(0,+0.75)", "ui/icon_k_sleep": "(-0.5,0)",
    "ui/icon_k_backspace": "(-0.5,0)", "ui/icon_k_lock": "(0,-0.5)", "ui/icon_k_trash": "(0,-0.5)",
    "empty/icon_empty_music": "(-3,-0.25) of 96px canvas", "empty/icon_empty_lock": "(0,-2) of 96px canvas",
}
NO_SOURCE = {}

# source svg per symbol (from exhaustive match, name-verified)
SRC = json.load(open(f"{OUT}/svg_to_mask.json"))
SYM2SRC = {}
for svg, (iou, key) in SRC.items():
    if iou >= 0.85 and key:
        SYM2SRC.setdefault(key, svg)
SYM2SRC.update({
    "ui/icon_k_menu": "alignment-justified", "ui/icon_k_sleep": "sleep",
    "ui/icon_k_arrowMove": "arrow-move", "ui/icon_k_wifiSignal33": "wifi-signal-33",
    "ui/icon_k_wifiSignal66": "wifi-signal-66", "ui/icon_k_folder": "folder-open (folder.svg NOT shipped)",
    "ui/icon_k_folderOpen": "folder-open", "ui/icon_k_fileFolder": "folder-open",
    "ui/icon_k_book": "book", "ui/icon_k_bookOpen": "book-open",
    "ui/icon_k_fileBook": "file-book", "ui/icon_k_forward": "forward", "ui/icon_k_here": "here",
    "ui/icon_k_type": "type", "ui/icon_k_fileFont": "file-font",
    "ui/icon_k_image": "image", "ui/icon_k_fileImage": "file-image",
    "ui/icon_k_advanced": "advanced", "ui/icon_k_wrench": "wrench",
    "ui/icon_k_child": "child", "ui/icon_k_childTertiary": "child-tertiary",
    "empty/icon_empty_podcast": "empty-podcast", "empty/icon_empty_settings": "empty-settings",
    "empty/icon_empty_error": "empty-error", "empty/icon_empty_file": "empty-file",
    "empty/icon_empty_wifi_failed": "empty-wifi-failed",
})

def short(key):
    s = key.split("/", 1)[1]
    for p in ("icon_k_", "icon_cc_", "icon_empty_", "icon_poi_", "icon_"):
        if s.startswith(p):
            s = s[len(p):]
            break
    return s

def load_mask(key):
    return Image.open(f"{OUT}/masks/{key.replace('/', '_')}__union.png").convert("L")

def render_svg(name, canvas):
    svg = open(f"{ICONS}/{name}.svg").read()
    svg = re.sub(r'<rect[^>]*fill="#F5F5F5"[^>]*/>', '', svg)
    svg = re.sub(r'<rect[^>]*fill="#DCDAD5"[^>]*/>', '', svg)
    svg = re.sub(r' style="[^"]*"', '', svg)
    svg = re.sub(r'<svg([^>]*?)(width="[\d.]+")([^>]*?)(height="[\d.]+")',
                 rf'<svg\1width="{canvas}"\3height="{canvas}"', svg, count=1)
    if 'preserveAspectRatio' not in svg.split('>', 1)[0]:
        svg = svg.replace('<svg', '<svg preserveAspectRatio="none"', 1)
    png = resvg_py.svg_to_bytes(svg_string=svg, width=canvas, height=canvas, background=None)
    img = Image.open(io.BytesIO(png)).convert("RGBA")
    bg = Image.new("RGBA", img.size, (255, 255, 255, 255))
    bg.alpha_composite(img)
    return bg.convert("L")

class Sheet:
    def __init__(self, width):
        self.W = width
        self.rows = []  # list of (height, draw_fn)
        self.y = 0
        self.img = None
        self.d = None

    def begin(self):
        self.img = Image.new("RGB", (self.W, 10000), C_BG)
        self.d = ImageDraw.Draw(self.img)

    def section(self, title, note=""):
        self.y += 18
        self.d.text((20, self.y), title, font=f_section, fill=C_TEXT)
        self.y += 26
        if note:
            self.d.text((20, self.y), note, font=f_small, fill=C_DIM)
            self.y += 16
        self.y += 4

    def grid(self, items, cell_w, cell_h, cols, draw_icon):
        """items: list of dicts; draw_icon(d, x, y, item) draws into cell at x,y."""
        x0 = 20
        for i, it in enumerate(items):
            cx = x0 + (i % cols) * cell_w
            cy = self.y + (i // cols) * cell_h
            draw_icon(self.d, cx, cy, it)
        nrows = (len(items) + cols - 1) // cols
        self.y += nrows * cell_h + 10

    def finish(self, path):
        self.img = self.img.crop((0, 0, self.W, self.y + 20))
        self.img.save(path)
        print(f"saved {path} {self.img.size}")

def icon_cell(d, x, y, key, draw_px, cell_w=150, cell_h=150, extra_label=""):
    """Draw mask centred in cell with canvas guide, label, and finding borders."""
    m = load_mask(key)
    canvas = m.size[0]
    scale = draw_px / canvas
    disp = m.resize((draw_px, draw_px), Image.LANCZOS)
    # canvas guide
    d.rectangle([x + 8, y + 4, x + 8 + draw_px, y + 4 + draw_px], outline=C_GUIDE)
    # ink: mask L image has ink=255 -> paste as black
    ink = Image.new("RGB", (draw_px, draw_px), (255, 255, 255))
    ink.paste((20, 20, 20), (0, 0), disp)
    d._image.paste(ink, (x + 8, y + 4))
    # finding border
    color = None
    if key in DUP_IDENTICAL: color = C_DUP
    elif key in DUP_TONE: color = C_TONE
    elif key in SIZE_OUTLIERS: color = C_SIZE
    elif key in OFF_CENTRE: color = C_OFF
    elif key in NO_SOURCE: color = C_NOSRC
    if color:
        d.rectangle([x + 5, y + 1, x + 11 + draw_px, y + 7 + draw_px], outline=color, width=2)
    # labels
    d.text((x + 8, y + 10 + draw_px), short(key), font=f_label, fill=C_TEXT)
    src = SYM2SRC.get(key)
    line2 = ""
    if key in DUP_IDENTICAL: line2 = "= " + DUP_IDENTICAL[key]
    elif key in DUP_TONE: line2 = "same shape as " + DUP_TONE[key]
    elif key in SIZE_OUTLIERS: line2 = SIZE_OUTLIERS[key]
    elif key in OFF_CENTRE: line2 = "off-centre " + OFF_CENTRE[key]
    elif key in NO_SOURCE: line2 = "NO SOURCE SVG"
    elif src and src != short(key).replace("_", "-"): line2 = f"src: {src}"
    if line2:
        col = color if color else C_DIM
        d.text((x + 8, y + 24 + draw_px), line2[:26], font=f_small, fill=col)
    if extra_label:
        d.text((x + 8, y + 36 + draw_px), extra_label, font=f_small, fill=C_DIM)

def main():
    metrics = {r["key"]: r for r in json.load(open(f"{OUT}/mask_metrics.json"))}
    sh = Sheet(1620)
    sh.begin()
    d = sh.d
    d.text((20, 10), "Crosszilla icon audit - all icons shipped in the firmware (decoded from the generated headers)",
           font=f_title, fill=C_TEXT)
    d.text((20, 44), "Grey square = full icon canvas. Border colours:", font=f_label, fill=C_TEXT)
    legends = [(C_DUP, "identical bitmap+tone as another icon (duplicate)"),
               (C_TONE, "same bitmap, different grey tone layer"),
               (C_SIZE, "size outlier vs peers"),
               (C_OFF, "off-centre artwork"),
               (C_NOSRC, "shipped mask with no source SVG")]
    lx, ly = 20, 66
    for col, txt in legends:
        w = 20 + d.textlength(txt, font=f_small) + 24
        if lx + w > sh.W - 20:  # wrap to a second legend row instead of overflowing
            lx = 20
            ly += 20
        d.rectangle([lx, ly, lx + 14, ly + 14], outline=col, width=2)
        d.text((lx + 20, ly), txt, font=f_small, fill=C_TEXT)
        lx += w
    sh.y = ly + 26  # advance the cursor below the legend so section 1 cannot overprint it

    # Section 1: UI icons
    ui = sorted(k for k in metrics if k.startswith("ui/"))
    sh.section(f"1. UI icons (uiIcons.h) - {len(ui)} symbols, 24 design px, shown 1:1 at 96px mask resolution",
               "Drawn in list rows, headers, pickers, reader toolbar, keyboard, nav strip")
    def draw_ui(d, x, y, key):
        icon_cell(d, x, y, key, 96)
    sh.grid(ui, 150, 150, 10, draw_ui)

    # Section 2: control center + status bar
    cc = sorted(k for k in metrics if k.startswith("cc/") or k.startswith("status/"))
    sh.section(f"2. Control centre + status bar (controlCenterIcons.h, statusBarIcons.h) - {len(cc)} symbols, 24 design px",
               "icon_cc_moon has no references in app code (only icon_cc_sun is drawn)")
    sh.grid(cc, 150, 150, 10, draw_ui)

    # Section 3: empty states
    em = sorted(k for k in metrics if k.startswith("empty/"))
    sh.section(f"3. Empty-state screens (emptyStateIcons.h) - {len(em)} symbols, 96 design px, shown at half scale",
               "Most reuse the regular icon shape in tertiary grey; unique artwork: crosspoint, sd-card, unread, wifi-failed")
    sh.grid(em, 150, 150, 10, draw_ui)

    # Section 4: POI
    poi = sorted(k for k in metrics if k.startswith("poi/"))
    sh.section(f"4. Map POI badges (poi_icons.h) - {len(poi)} symbols, 40 panel px, shown at 2x",
               "White glyph knocked out of a filled black circle - the only reverse-polarity icons in the app")
    def draw_poi(d, x, y, key):
        icon_cell(d, x, y, key, 80)
    sh.grid(poi, 150, 150, 10, draw_poi)

    # Section 5: Lucide list + keyboard icons
    lst = sorted(k for k in metrics if k.startswith("list/") or k.startswith("kbd"))
    sh.section(f"5. Lucide-sourced icons (listIcons.h, keyboardIcons*.h) - {len(lst)} bitmaps, from the SDK, not from assets/ui/icons",
               "24px shown at 3x, 32px at 3x, keyboard delete 28/42px at 3x. No references found in app code (SDK-side consumers not visible: submodule not initialised)")
    def draw_list(d, x, y, key):
        canvas = metrics[key]["w"]
        icon_cell(d, x, y, key, canvas * 3, cell_h=170)
    sh.grid(lst, 150, 170, 10, draw_list)

    # Section 6: source SVGs with no shipped mask
    dead = ["bluetooth", "bluetooth-off", "chevron-left", "empty-plugins", "folder", "restart", "settings-library", "settings-wifi", "transfer", "wifi-33", "wifi-off"]
    sh.section("6. Source SVGs referenced by no generator table (unused assets)",
               "11 of 146 SVGs are mapped to no symbol. error.svg is NOT unused: it feeds the crash screen art (ScreenArt.h). folder.svg is unmapped; icon_k_folder intentionally uses folder-closed.svg")
    def draw_dead(d, x, y, name):
        img = render_svg(name, 96)
        d.rectangle([x + 8, y + 4, x + 104, y + 100], outline=C_GUIDE)
        d._image.paste(Image.merge("RGB", (img, img, img)), (x + 8, y + 4))
        d.rectangle([x + 5, y + 1, x + 107, y + 103], outline=C_DEAD, width=2)
        d.text((x + 8, y + 108), name, font=f_label, fill=C_TEXT)
        d.text((x + 8, y + 122), "unreferenced", font=f_small, fill=C_DEAD)
    sh.grid(dead, 150, 150, 10, draw_dead)

    # Section 7: duplicate/near-duplicate source files
    dupes = ["book.svg = book-open.svg (identical files) -> icon_k_book = icon_k_bookOpen",
             "forward.svg = here.svg (identical files) -> icon_k_forward = icon_k_here",
             "folder-open.svg = folder-closed.svg (identical files) -> icon_k_folder = icon_k_folderOpen",
             "wifi-100.svg ~= wifi-signal-100.svg (6 px) -> icon_k_wifi ~= icon_k_wifiSignal100",
             "wifi-33.svg ~= wifi-signal-33.svg; wifi-off.svg ~= empty-wifi-failed.svg; settings-library.svg ~= library.svg",
             "tone variants (same shape, grey layer - deliberate):",
             "  type/file-font, image/file-image, wrench/advanced/empty-settings, child/child-tertiary, cloud/empty-cloud",
             "  music/empty-music, microphone/empty-podcast, refresh/empty-sync, usb/empty-usb, lock/empty-lock",
             "  list/empty-list, clear/empty-error, finished/empty-finished, file-other/empty-file, book/empty-book"]
    sh.section("7. Duplicate source files (same artwork, multiple files)",
               "Tone variants (regular icon vs grey empty-state icon) are a deliberate pattern and not listed here")
    y = sh.y
    for i, t in enumerate(dupes):
        d.text((30, y + i * 18), "- " + t, font=f_label, fill=C_TEXT)
    sh.y += len(dupes) * 18 + 10

    sh.finish(f"{OUT}/icon_audit_sheet.png")

if __name__ == "__main__":
    main()
