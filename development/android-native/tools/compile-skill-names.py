"""Rasterize the fixed NABLA skill names with the cabinet's Windows font path."""

import ctypes as ct
import re
import struct
from contextlib import ExitStack

import numpy as np
import pefile
from PIL import Image


def glyphs(font_data, face, size, characters):
    # 18060f830 / 18060f4c0. Use Unicode GDI entry points for the decoded CP932
    # characters so the export machine's ANSI code page need not be Japanese.
    gdi = ct.windll.gdi32
    for create in (gdi.AddFontMemResourceEx, gdi.CreateCompatibleDC, gdi.CreateFontW,
                   gdi.CreateDIBSection, gdi.CreatePen, gdi.SelectObject, gdi.GetStockObject):
        create.restype = ct.c_void_p
    with ExitStack() as cleanup:
        resource = ct.c_void_p(gdi.AddFontMemResourceEx(font_data, len(font_data), None, ct.byref(ct.c_uint())))
        if not resource:
            raise ValueError("Cannot load the supplied graphics/font/0004")
        cleanup.callback(gdi.RemoveFontMemResourceEx, resource)
        dc = ct.c_void_p(gdi.CreateCompatibleDC(None))
        cleanup.callback(gdi.DeleteDC, dc)
        # The cabinet draws both passes at 4x when [ol:1] is present.
        font = ct.c_void_p(gdi.CreateFontW(size * 4, 0, 1, 0, 400, 0, 0, 0, 128, 7, 0, 2, 0, face))
        cleanup.callback(gdi.DeleteObject, font)
        cleanup.callback(gdi.SelectObject, dc, ct.c_void_p(gdi.SelectObject(dc, font)))
        selected = ct.create_unicode_buffer(64)
        gdi.GetTextFaceW(dc, len(selected), selected)
        if selected.value != face:
            raise ValueError(f"Expected {face}, got {selected.value}")
        metrics = (ct.c_int * 16)()
        gdi.GetTextMetricsW(dc, metrics)
        ascent = metrics[1]
        side = (size + 4) * 4
        header = struct.pack("<IiiHH6I", 40, side, -side, 1, 32, 0, 0, 0, 0, 0, 0)
        bits = ct.POINTER(ct.c_ubyte)()
        dib = ct.c_void_p(gdi.CreateDIBSection(dc, header, 0, ct.byref(bits), None, 0))
        if not dib:
            raise ct.WinError()
        cleanup.callback(gdi.DeleteObject, dib)
        cleanup.callback(gdi.SelectObject, dc, ct.c_void_p(gdi.SelectObject(dc, dib)))
        pixels = np.ctypeslib.as_array(bits, (side, side, 4))
        pen = ct.c_void_p(gdi.CreatePen(0, 4, 0xffffff))
        cleanup.callback(gdi.DeleteObject, pen)
        cleanup.callback(gdi.SelectObject, dc, ct.c_void_p(gdi.SelectObject(dc, pen)))
        gdi.SelectObject(dc, ct.c_void_p(gdi.GetStockObject(0)))
        gdi.SetBkMode(dc, 1)
        gdi.SetStretchBltMode(dc, 4)
        transform = (ct.c_int * 4)(65536, 0, 0, 65536)
        result = {}
        for char in characters:
            gm = (ct.c_int * 5)()
            if gdi.GetGlyphOutlineW(dc, ord(char), 6, gm, 0, None, transform) == -1:
                raise ValueError(f"Missing {face} glyph for {char!r}")
            w, h, left, top, advance = gm
            masks = []
            for stroke in (0, 1):
                pixels.fill(0)
                margin = stroke * 4
                for paint in (gdi.StrokePath, gdi.FillPath) if stroke else (gdi.FillPath,):
                    gdi.BeginPath(dc)
                    gdi.TextOutW(dc, margin - left, top - ascent + margin, char, 1)
                    gdi.EndPath(dc)
                    paint(dc)
                width, height = w + 4 + 2 * margin, h + 4 + 2 * margin
                gdi.SetBrushOrgEx(dc, 0, 0, None)
                gdi.StretchBlt(dc, 0, 0, width // 4, height // 4, dc, 0, 0, width, height, 0xcc0020)
                gdi.GdiFlush()
                # 18060f9e0 rounds the black box up, while bearings and advances round to nearest.
                masks.append(pixels[:(h + 3) // 4 + 2 * stroke, :(w + 3) // 4 + 2 * stroke, 2].copy())
            result[char] = ((advance + 2) // 4, (left + 2) // 4, (top + 2) // 4, masks)
        return ascent // 4, result


def export(graphics, output):
    # 2026101300 soundvoltex.dll, skill level and name tables at 180135500.
    with pefile.PE(str(graphics.parents[1] / "modules/soundvoltex.dll"), fast_load=True) as pe:
        def string(rva):
            return pe.get_string_at_rva(rva).decode("cp932")

        face = string(0x8e9530)
        size = int(re.fullmatch(r"\[sz:(\d+)\]", string(0x8ee928))[1])
        names = [string(rva) for rva in (0x8eeb64, 0x8eeb3c, 0x8eeb44, 0x8eeb7c, 0x8eeb84, 0x8eeb6c,
                                         0x8eeb74, 0x8eeba4, 0x8eebac, 0x8eeb8c, 0x8eeb98, 0x8eebbc,
                                         0x8eebc8, 0x8eebb4)]
        styles = []
        for rva in (0x8ee930, 0x8ee8e8, 0x8ee9a0, 0x8ee9e0):
            style = re.fullmatch(r"\[ol:1\]\[olc:(\w{8})\]\[c:([\da-fA-F:]+)\]", string(rva))
            colors = [bytes.fromhex(code) for code in (style[1], *style[2].split(":"))]
            styles.append(np.array([[r, g, b, a] for a, r, g, b in colors], dtype=np.float32))
    ascent, letters = glyphs((graphics / "font/0004").read_bytes(), face, size, set("".join(names)))
    # skill_panel_shape95 is 160x42. Leave one transparent pixel between adjacent slot edges.
    atlas = Image.new("RGBA", (162 * len(styles), 44 * len(names)))
    for row, name in enumerate(names):
        for column, (outline, top, bottom, upper, lower) in enumerate(styles):
            slot = Image.new("RGBA", (160, 42))
            # 1800d336e and 180617c45 center the advances and ascent at (80, 21 - 3).
            baseline = 18 + ascent - ascent // 2
            start = 80 - sum(letters[c][0] for c in name) // 2
            for stroke in (1, 0):
                x = start
                for char in name:
                    advance, left, bearing, masks = letters[char]
                    mask = masks[stroke]
                    if mask.size:
                        rgba = np.empty((*mask.shape, 4), dtype=np.float32)
                        if stroke:
                            rgba[:] = outline
                        else:
                            # 180617883 / 18061638b split each glyph into two quads.
                            # [c:] gives top, bottom, upper midpoint, lower midpoint.
                            t = (np.arange(mask.shape[0])[:, None, None] + .5) * 2 / mask.shape[0]
                            rgba[:] = np.where(t < 1, top + t * (upper - top), lower + (t - 1) * (bottom - lower))
                        rgba[:, :, 3] *= mask / 255.
                        slot.alpha_composite(Image.fromarray(rgba.round().astype(np.uint8)),
                                             (x + left - stroke, baseline - bearing - stroke))
                    x += advance
            atlas.paste(slot, (column * 162 + 1, row * 44 + 1))
    atlas.save(output)
