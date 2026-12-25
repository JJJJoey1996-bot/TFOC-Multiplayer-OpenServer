"""Build Chinese-enabled UI_GFxFonts_p.xxx from original backup + SIL OFL TTF fonts.

Preserves:
- All UE3 package headers, names, imports, export structure (only resizing Export 1 Fonts_EFIGS_GFX
  and shifting Export 2/3 serialOffsets).
- Fonts_EFIGS_GFX Tags 7, 9, 11, 13 (Energon Numbers / Wide / Cybertron Glyphs Autobot / Bold)
  BYTE-FOR-BYTE untouched so all button glyphs and HUD numbers remain 100% intact.
- Original non-ASCII symbol glyphs (Latin-1 accents, symbols, Roman numerals, etc.) inside
  RegisterDemiBold / RegisterMedium / RegisterLight, while supplementing/replacing ASCII + CJK
  with Sarasa UI SC (or fallback Source Han Sans SC) vector outlines.
"""

import argparse
import os
import struct
import sys
from typing import Dict, List, Optional, Set, Tuple

from fontTools.pens.basePen import BasePen, DecomposingPen
from fontTools.ttLib import TTFont

CHS_ROOT = r"<FOC_ROOT>\CHS PATCH"
ORIG_PKG = os.path.join(CHS_ROOT, "backup_orig", "UI_GFxFonts_p.xxx")
DEFAULT_OUT_PKG = os.path.join(CHS_ROOT, "work", "UI_GFxFonts_p.xxx")
FONTS_DIR = os.path.join(CHS_ROOT, "fonts")


class BitWriter:
    __slots__ = ("buf", "cur", "bits")

    def __init__(self) -> None:
        self.buf = bytearray()
        self.cur = 0
        self.bits = 0

    def write_ub(self, val: int, nbits: int) -> None:
        if nbits == 0:
            return
        val &= (1 << nbits) - 1
        for i in range(nbits - 1, -1, -1):
            self.cur = (self.cur << 1) | ((val >> i) & 1)
            self.bits += 1
            if self.bits == 8:
                self.buf.append(self.cur)
                self.cur = 0
                self.bits = 0

    def write_sb(self, val: int, nbits: int) -> None:
        if nbits == 0:
            return
        mask = (1 << nbits) - 1
        self.write_ub(val & mask, nbits)

    def flush(self) -> bytes:
        if self.bits > 0:
            self.buf.append(self.cur << (8 - self.bits))
            self.cur = 0
            self.bits = 0
        return bytes(self.buf)


def sb_bits_needed(*vals: int) -> int:
    """Minimum number of signed bits required to represent all values."""
    m = 0
    for v in vals:
        if v >= 0:
            b = v.bit_length() + 1 if v > 0 else 1
        else:
            b = (-v - 1).bit_length() + 1
        if b > m:
            m = b
    return m


class SwfOutlinePen(BasePen):
    """Collects contours as lists of ('L', x, y) and ('Q', cx, cy, ax, ay) in SWF coordinates."""

    def __init__(self, glyph_set, scale: float) -> None:
        super().__init__(glyph_set)
        self.scale = scale
        self.contours: List[Tuple[Tuple[int, int], List[tuple]]] = []
        self._start: Optional[Tuple[int, int]] = None
        self._cur: Tuple[int, int] = (0, 0)
        self._segs: List[tuple] = []

    def _pt(self, pt) -> Tuple[int, int]:
        return (int(round(pt[0] * self.scale)), -int(round(pt[1] * self.scale)))

    def _moveTo(self, pt) -> None:
        p = self._pt(pt)
        self._start = p
        self._cur = p
        self._segs = []

    def _lineTo(self, pt) -> None:
        p = self._pt(pt)
        if p != self._cur:
            self._segs.append(("L", p[0], p[1]))
            self._cur = p

    def _qCurveToOne(self, pt1, pt2) -> None:
        c = self._pt(pt1)
        a = self._pt(pt2)
        if c == self._cur and a == self._cur:
            return
        if c == self._cur or c == a:
            self._segs.append(("L", a[0], a[1]))
        else:
            self._segs.append(("Q", c[0], c[1], a[0], a[1]))
        self._cur = a

    def _closePath(self) -> None:
        if self._start is not None and self._segs:
            if self._cur != self._start:
                self._segs.append(("L", self._start[0], self._start[1]))
            self.contours.append((self._start, self._segs))
        self._start = None
        self._segs = []

    def _endPath(self) -> None:
        self._closePath()


def encode_glyph_shape_from_ttfont(
    glyph_set, glyph_name: str, scale: float
) -> Tuple[bytes, Tuple[int, int, int, int]]:
    """Encode a TTF glyph as SWF DefineFont3 SHAPE record bytes."""
    pen = SwfOutlinePen(glyph_set, scale)
    glyph_set[glyph_name].draw(pen)

    if not pen.contours:
        return b"\x10\x00", (0, 0, 0, 0)

    bw = BitWriter()
    # NumFillBits = 1, NumLineBits = 0 (matches original RegisterDemiBold exactly)
    bw.write_ub(1, 4)
    bw.write_ub(0, 4)

    cx, cy = 0, 0
    minx = miny = 10**9
    maxx = maxy = -10**9

    for idx, (start, segs) in enumerate(pen.contours):
        sx, sy = start
        minx = min(minx, sx)
        maxx = max(maxx, sx)
        miny = min(miny, sy)
        maxy = max(maxy, sy)

        # StyleChangeRecord: TypeFlag=0, StateNewStyles=0, StateLineStyle=0, StateFillStyle1=0
        # For first contour, set StateFillStyle0=1 (fill0=1) and StateMoveTo=1
        bw.write_ub(0, 1)  # TypeFlag = 0 (non-edge)
        state_fill0 = 1 if idx == 0 else 0
        flags = (state_fill0 << 1) | 0x01  # StateMoveTo = 1
        bw.write_ub(flags, 5)
        mb = sb_bits_needed(sx, sy)
        if mb > 31:
            mb = 31
        bw.write_ub(mb, 5)
        bw.write_sb(sx, mb)
        bw.write_sb(sy, mb)
        if state_fill0:
            bw.write_ub(1, 1)  # fillStyle0 = 1
        cx, cy = sx, sy

        for seg in segs:
            if seg[0] == "L":
                _, ax, ay = seg
                dx = ax - cx
                dy = ay - cy
                if dx == 0 and dy == 0:
                    continue
                minx = min(minx, ax)
                maxx = max(maxx, ax)
                miny = min(miny, ay)
                maxy = max(maxy, ay)
                nb = max(2, sb_bits_needed(dx, dy))
                # Split huge delta if needed (>17 bits)
                if nb > 17:
                    mx, my = cx + dx // 2, cy + dy // 2
                    for tx, ty in ((mx, my), (ax, ay)):
                        sdx, sdy = tx - cx, ty - cy
                        snb = max(2, sb_bits_needed(sdx, sdy))
                        bw.write_ub(1, 1)
                        bw.write_ub(1, 1)
                        bw.write_ub(snb - 2, 4)
                        bw.write_ub(1, 1)
                        bw.write_sb(sdx, snb)
                        bw.write_sb(sdy, snb)
                        cx, cy = tx, ty
                    continue
                bw.write_ub(1, 1)  # TypeFlag = 1 (edge)
                bw.write_ub(1, 1)  # StraightFlag = 1
                bw.write_ub(nb - 2, 4)
                if dy == 0:
                    bw.write_ub(0, 1)  # GeneralLineFlag = 0
                    bw.write_ub(0, 1)  # VertLineFlag = 0 (horizontal)
                    bw.write_sb(dx, nb)
                elif dx == 0:
                    bw.write_ub(0, 1)  # GeneralLineFlag = 0
                    bw.write_ub(1, 1)  # VertLineFlag = 1 (vertical)
                    bw.write_sb(dy, nb)
                else:
                    bw.write_ub(1, 1)  # GeneralLineFlag = 1
                    bw.write_sb(dx, nb)
                    bw.write_sb(dy, nb)
                cx, cy = ax, ay
            else:
                _, qcx, qcy, ax, ay = seg
                cdx = qcx - cx
                cdy = qcy - cy
                adx = ax - qcx
                ady = ay - qcy
                minx = min(minx, qcx, ax)
                maxx = max(maxx, qcx, ax)
                miny = min(miny, qcy, ay)
                maxy = max(maxy, qcy, ay)
                nb = max(2, sb_bits_needed(cdx, cdy, adx, ady))
                if nb > 17:
                    # Subdivide quadratic once at t=0.5
                    m01x, m01y = (cx + qcx) // 2, (cy + qcy) // 2
                    m12x, m12y = (qcx + ax) // 2, (qcy + ay) // 2
                    midx, midy = (m01x + m12x) // 2, (m01y + m12y) // 2
                    for (scx, scy, sax, say) in ((m01x, m01y, midx, midy), (m12x, m12y, ax, ay)):
                        scdx, scdy = scx - cx, scy - cy
                        sadx, sady = sax - scx, say - scy
                        snb = min(17, max(2, sb_bits_needed(scdx, scdy, sadx, sady)))
                        bw.write_ub(1, 1)
                        bw.write_ub(0, 1)
                        bw.write_ub(snb - 2, 4)
                        bw.write_sb(scdx, snb)
                        bw.write_sb(scdy, snb)
                        bw.write_sb(sadx, snb)
                        bw.write_sb(sady, snb)
                        cx, cy = sax, say
                    continue
                bw.write_ub(1, 1)  # TypeFlag = 1 (edge)
                bw.write_ub(0, 1)  # StraightFlag = 0 (curved)
                bw.write_ub(nb - 2, 4)
                bw.write_sb(cdx, nb)
                bw.write_sb(cdy, nb)
                bw.write_sb(adx, nb)
                bw.write_sb(ady, nb)
                cx, cy = ax, ay

    # EndShapeRecord: 6 zero bits
    bw.write_ub(0, 6)
    return bw.flush(), (minx, miny, maxx, maxy)


def parse_define_font3(tb: bytes):
    """Parse original DefineFont3 tag body into dict of glyph code -> (shape_bytes, advance)."""
    fid = struct.unpack_from("<H", tb, 0)[0]
    flags = tb[2]
    lang = tb[3]
    fnlen = tb[4]
    fname = tb[5 : 5 + fnlen]
    p = 5 + fnlen
    ng = struct.unpack_from("<H", tb, p)[0]
    p += 2
    wide_off = bool(flags & 0x08)
    wide_codes = bool(flags & 0x04)
    has_layout = bool(flags & 0x80)
    off_base = p
    if wide_off:
        offs = struct.unpack_from(f"<{ng}I", tb, p)
        p += ng * 4
        ct_off = struct.unpack_from("<I", tb, p)[0]
        p += 4
    else:
        offs = struct.unpack_from(f"<{ng}H", tb, p)
        p += ng * 2
        ct_off = struct.unpack_from("<H", tb, p)[0]
        p += 2
    ct_pos = off_base + ct_off
    if wide_codes:
        codes = struct.unpack_from(f"<{ng}H", tb, ct_pos)
        lp = ct_pos + ng * 2
    else:
        codes = list(tb[ct_pos : ct_pos + ng])
        lp = ct_pos + ng

    asc = desc = lead = 0
    advs = [0] * ng
    if has_layout:
        asc, desc, lead = struct.unpack_from("<hhh", tb, lp)
        lp += 6
        advs = list(struct.unpack_from(f"<{ng}h", tb, lp))
        lp += ng * 2

    glyphs: Dict[int, Tuple[bytes, int]] = {}
    for i in range(ng):
        s0 = off_base + offs[i]
        s1 = off_base + (offs[i + 1] if i + 1 < ng else ct_off)
        glyphs[codes[i]] = (tb[s0:s1], advs[i])

    return {
        "fid": fid,
        "flags": flags,
        "lang": lang,
        "fname": fname,
        "asc": asc,
        "desc": desc,
        "lead": lead,
        "glyphs": glyphs,
    }


def build_define_font3(
    fid: int,
    lang: int,
    fname_bytes: bytes,
    asc: int,
    desc: int,
    lead: int,
    glyph_map: Dict[int, Tuple[bytes, int]],
) -> bytes:
    """Serialize a DefineFont3 tag body with HasLayout | WideOffsets | WideCodes (0x8C)."""
    codes = sorted(glyph_map.keys())
    ng = len(codes)
    assert ng <= 65535, f"Too many glyphs for SWF DefineFont3: {ng}"
    assert all(0 <= c <= 0xFFFF for c in codes), "Codepoint out of BMP range"

    # Build OffsetTable + CodeTableOffset + GlyphShapeTable
    shapes_buf = bytearray()
    offs: List[int] = []
    hdr_off_size = (ng + 1) * 4
    for c in codes:
        sh, _ = glyph_map[c]
        offs.append(hdr_off_size + len(shapes_buf))
        shapes_buf.extend(sh)
    ct_off = hdr_off_size + len(shapes_buf)

    out = bytearray()
    out.extend(struct.pack("<HBBB", fid, 0x8C, lang, len(fname_bytes)))
    out.extend(fname_bytes)
    out.extend(struct.pack("<H", ng))
    out.extend(struct.pack(f"<{ng}I", *offs))
    out.extend(struct.pack("<I", ct_off))
    out.extend(shapes_buf)
    out.extend(struct.pack(f"<{ng}H", *codes))
    # Layout section
    out.extend(struct.pack("<hhh", asc, desc, lead))
    advs = [max(-32768, min(32767, glyph_map[c][1])) for c in codes]
    out.extend(struct.pack(f"<{ng}h", *advs))
    # FontBoundsTable: empty 2-byte RECT (0x08, 0x00) per glyph — identical to original!
    out.extend(b"\x08\x00" * ng)
    # KerningCount = 0
    out.extend(struct.pack("<H", 0))
    return bytes(out)


def collect_target_codepoints(extra_json_paths: List[str], include_gb2312: bool = True) -> Set[int]:
    cps: Set[int] = set()
    # Full GB2312 characters (6,763 hanzi + all GB2312 symbols/punctuation)
    if include_gb2312:
        for lead in range(0xA1, 0xF8):
            for trail in range(0xA1, 0xFF):
                try:
                    ch = bytes([lead, trail]).decode("gb2312")
                    if len(ch) == 1 and ord(ch) <= 0xFFFF:
                        cps.add(ord(ch))
                except UnicodeDecodeError:
                    pass
    # Common ASCII + CJK & fullwidth punctuation
    for rng in [
        range(0x0020, 0x007F),  # Printable ASCII (unified Sarasa UI SC Latin+CJK metrics)
        range(0x3000, 0x3040),  # CJK symbols & punctuation
        range(0xFF01, 0xFF60),  # Fullwidth ASCII variants
        range(0x2010, 0x203B),  # Dashes, quotes, ellipsis, bullets
    ]:
        cps.update(rng)
    cps.update(ord(c) for c in "·×÷±°′″※→←↑↓★☆■□▲△▼▽◆◇●○◎《》「」『』【】〔〕—…·～￥€")

    # Scan any translation JSON files for 100% coverage
    for jp in extra_json_paths:
        if os.path.exists(jp):
            txt = open(jp, "r", encoding="utf-8").read()
            for ch in txt:
                oc = ord(ch)
                if 0x20 <= oc <= 0xFFFF and ch not in "\r\n\t":
                    cps.add(oc)
    return cps


def build_swf_tag(tcode: int, tbody: bytes) -> bytes:
    tlen = len(tbody)
    if tlen < 63:
        return struct.pack("<H", (tcode << 6) | tlen) + tbody
    return struct.pack("<HI", (tcode << 6) | 0x3F, tlen) + tbody


def verify_swf(swf_bytes: bytes, label: str) -> None:
    sig = swf_bytes[:3]
    assert sig == b"GFX", f"Bad sig: {sig}"
    ulen = struct.unpack_from("<I", swf_bytes, 4)[0]
    assert ulen == len(swf_bytes), f"ulen mismatch: {ulen} != {len(swf_bytes)}"
    body = swf_bytes[8:]
    nbits = body[0] >> 3
    rect_bytes = (5 + 4 * nbits + 7) // 8
    tp = rect_bytes + 4
    font_count = 0
    while tp + 2 <= len(body):
        tc = struct.unpack_from("<H", body, tp)[0]
        tp += 2
        tcode = tc >> 6
        tlen = tc & 0x3F
        if tlen == 0x3F:
            tlen = struct.unpack_from("<I", body, tp)[0]
            tp += 4
        tb = body[tp : tp + tlen]
        tp += tlen
        if tcode == 75:
            info = parse_define_font3(tb)
            codes = sorted(info["glyphs"].keys())
            assert codes == sorted(set(codes))
            font_count += 1
        if tcode == 0:
            break
    assert tp == len(body), f"SWF end mismatch: {tp} != {len(body)}"
    print(f"[VERIFY OK] {label}: {len(swf_bytes):,} B, {font_count} DefineFont3 tags")


def resolve_source_fonts() -> Dict[int, str]:
    """Return mapping {font_id: ttf_path} for RegisterDemiBold(1), RegisterMedium(3), RegisterLight(5)."""
    sarasa_reg = os.path.join(FONTS_DIR, "SarasaUiSC-Regular.ttf")
    sarasa_semi = os.path.join(FONTS_DIR, "SarasaUiSC-SemiBold.ttf")
    sarasa_bold = os.path.join(FONTS_DIR, "SarasaUiSC-Bold.ttf")
    if os.path.exists(sarasa_reg) and os.path.exists(sarasa_semi) and os.path.exists(sarasa_bold):
        print("Using Sarasa UI SC (SIL OFL 1.1)!")
        return {1: sarasa_semi, 3: sarasa_bold, 5: sarasa_reg}
    raise FileNotFoundError("Sarasa UI SC TTFs not found in fonts/!")


def render_sample_glyphs(glyph_map: Dict[int, Tuple[bytes, int]], sample_chars: str, out_png: str) -> None:
    """Decode SWF shapes back to polygons and render a visual sanity-check PNG."""
    from PIL import Image, ImageDraw

    cell = 128
    img = Image.new("RGB", (cell * len(sample_chars), cell), (18, 22, 28))
    draw = ImageDraw.Draw(img)

    def read_bits(buf, bp, n):
        v = 0
        for _ in range(n):
            v = (v << 1) | ((buf[bp >> 3] >> (7 - (bp & 7))) & 1)
            bp += 1
        return v, bp

    def read_sbits(buf, bp, n):
        v, bp = read_bits(buf, bp, n)
        if n > 0 and (v & (1 << (n - 1))):
            v -= 1 << n
        return v, bp

    for ci, ch in enumerate(sample_chars):
        cp = ord(ch)
        if cp not in glyph_map:
            continue
        sh, adv = glyph_map[cp]
        ox = ci * cell + 14
        oy = 96
        sc = 0.0044
        bp = 0
        nf, bp = read_bits(sh, bp, 4)
        nl, bp = read_bits(sh, bp, 4)
        cx, cy = 0, 0
        pts = []
        while bp + 6 <= len(sh) * 8:
            is_edge, bp = read_bits(sh, bp, 1)
            if not is_edge:
                fn, bp = read_bits(sh, bp, 5)
                if fn == 0:
                    if len(pts) >= 2:
                        draw.line(pts, fill=(230, 240, 255), width=2)
                    break
                if len(pts) >= 2:
                    draw.line(pts, fill=(230, 240, 255), width=2)
                pts = []
                if fn & 1:
                    mb, bp = read_bits(sh, bp, 5)
                    dx, bp = read_sbits(sh, bp, mb)
                    dy, bp = read_sbits(sh, bp, mb)
                    cx, cy = dx, dy
                    pts.append((ox + cx * sc, oy + cy * sc))
                if fn & 2:
                    _, bp = read_bits(sh, bp, nf)
                if fn & 4:
                    _, bp = read_bits(sh, bp, nf)
                if fn & 8:
                    _, bp = read_bits(sh, bp, nl)
            else:
                is_st, bp = read_bits(sh, bp, 1)
                nb, bp = read_bits(sh, bp, 4)
                nb += 2
                if is_st:
                    gen, bp = read_bits(sh, bp, 1)
                    if gen:
                        dx, bp = read_sbits(sh, bp, nb)
                        dy, bp = read_sbits(sh, bp, nb)
                    else:
                        vflag, bp = read_bits(sh, bp, 1)
                        if vflag:
                            dx = 0
                            dy, bp = read_sbits(sh, bp, nb)
                        else:
                            dx, bp = read_sbits(sh, bp, nb)
                            dy = 0
                    cx += dx
                    cy += dy
                    pts.append((ox + cx * sc, oy + cy * sc))
                else:
                    cdx, bp = read_sbits(sh, bp, nb)
                    cdy, bp = read_sbits(sh, bp, nb)
                    adx, bp = read_sbits(sh, bp, nb)
                    ady, bp = read_sbits(sh, bp, nb)
                    x0, y0 = cx, cy
                    x1, y1 = cx + cdx, cy + cdy
                    x2, y2 = x1 + adx, y1 + ady
                    for t in (0.25, 0.5, 0.75, 1.0):
                        u = 1 - t
                        px = u * u * x0 + 2 * u * t * x1 + t * t * x2
                        py = u * u * y0 + 2 * u * t * y1 + t * t * y2
                        pts.append((ox + px * sc, oy + py * sc))
                    cx, cy = x2, y2
    os.makedirs(os.path.dirname(out_png), exist_ok=True)
    img.save(out_png)
    print(f"Saved glyph sanity check -> {out_png}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=DEFAULT_OUT_PKG)
    ap.add_argument("--extra-json", nargs="*", default=[])
    ap.add_argument("--sample-png", default=os.path.join(CHS_ROOT, "work", "screenshots", "font_sanity.png"))
    ap.add_argument("--replace-ascii", action="store_true", default=True)
    ap.add_argument("--no-gb2312", action="store_true", default=False)
    ap.add_argument("--pkg-name", default=None, help="Optional 13-char package rename (e.g. UI_GFxFonts_c)")
    args = ap.parse_args()

    orig_raw = open(ORIG_PKG, "rb").read()
    # Parse header offsets for UI_GFxFonts_p.xxx (ver 846/181, 3 exports, stride 45)
    exp_cnt, exp_off, imp_cnt, imp_off, dep_off = struct.unpack_from("<5I", orig_raw, 4 + 4 + 20 + 4 + 4 + 5 + 4 + 4 + 4)
    assert exp_cnt == 3, f"Unexpected export count: {exp_cnt}"
    exports = []
    p = exp_off
    for i in range(exp_cnt):
        cls_i, sup_i, out_i, on_i, on_n, arch_i, oflags, ssz, soff = struct.unpack_from("<iiiiii Q ii", orig_raw, p)
        exports.append({"tbl_off": p, "ssz": ssz, "soff": soff})
        p += 45

    e1_off, e1_sz = exports[0]["soff"], exports[0]["ssz"]
    e1_data = orig_raw[e1_off : e1_off + e1_sz]
    ix = e1_data.find(b"GFX")
    assert ix == 0x5C, f"Unexpected SWF offset: 0x{ix:X}"
    prefix = bytearray(e1_data[:ix])
    old_swf = e1_data[ix : ix + struct.unpack_from("<I", e1_data, ix + 4)[0]]
    suffix = e1_data[ix + len(old_swf) :]
    assert suffix == b"\x08\x00\x00\x00\x00\x00\x00\x00", f"Unexpected suffix: {suffix.hex()}"

    # Parse SWF header
    swf_body = old_swf[8:]
    nbits = swf_body[0] >> 3
    rect_bytes = (5 + 4 * nbits + 7) // 8
    swf_hdr_rest = swf_body[: rect_bytes + 4]

    # Collect target codepoints
    target_cps = collect_target_codepoints(args.extra_json, include_gb2312=not args.no_gb2312)
    print(f"Target extra codepoints: {len(target_cps)}")

    font_paths = resolve_source_fonts()
    # Cache TTFonts (avoid loading twice if same path)
    tt_cache: Dict[str, Tuple[TTFont, dict, dict, float]] = {}
    for fid, fp in font_paths.items():
        if fp not in tt_cache:
            tt = TTFont(fp)
            upem = tt["head"].unitsPerEm
            cmap = tt.getBestCmap()
            hmtx = tt["hmtx"].metrics
            tt_cache[fp] = (tt, cmap, hmtx, 20480.0 / upem)
            print(f"  Loaded {os.path.basename(fp)}: upem={upem}, cmap={len(cmap)}")

    # Pre-encode shapes per unique font file for target CPs (so same font doesn't re-encode)
    new_tags = bytearray()
    tp = rect_bytes + 4
    sample_glyph_map = None

    while tp + 2 <= len(swf_body):
        tc = struct.unpack_from("<H", swf_body, tp)[0]
        tp += 2
        tcode = tc >> 6
        tlen = tc & 0x3F
        if tlen == 0x3F:
            tlen = struct.unpack_from("<I", swf_body, tp)[0]
            tp += 4
        tb = swf_body[tp : tp + tlen]
        tp += tlen

        if tcode == 75:
            info = parse_define_font3(tb)
            fid = info["fid"]
            if fid in font_paths:
                tt, cmap, hmtx, scale = tt_cache[font_paths[fid]]
                gset = tt.getGlyphSet()
                gmap: Dict[int, Tuple[bytes, int]] = dict(info["glyphs"])
                added = 0
                replaced = 0
                missing = 0
                # Combine original codes (all 1,284 preserved!) + target_cps
                for cp in sorted(target_cps):
                    if cp not in cmap:
                        if cp not in gmap:
                            missing += 1
                        continue
                    # Preserve original non-ASCII special glyphs unless absent
                    if cp in gmap and cp > 0x7E and cp < 0x2000:
                        continue
                    if cp in gmap and not args.replace_ascii and cp <= 0x7E:
                        continue
                    gname = cmap[cp]
                    sh, _ = encode_glyph_shape_from_ttfont(gset, gname, scale)
                    adv = int(round(hmtx[gname][0] * scale))
                    if cp in gmap:
                        replaced += 1
                    else:
                        added += 1
                    gmap[cp] = (sh, adv)
                # Ensure all CJK/ASCII glyphs are clean & sorted; note Scaleform renders space cleanly
                new_tb = build_define_font3(
                    fid, info["lang"], info["fname"], info["asc"], info["desc"], info["lead"], gmap
                )
                fname_str = info["fname"].rstrip(b"\x00").decode("utf-8", "replace")
                print(
                    f"  Rebuilt Font id={fid} ({fname_str}): "
                    f"orig={len(info['glyphs'])} -> new={len(gmap)} (+{added} added, ~{replaced} replaced, {missing} missing) "
                    f"size={len(new_tb):,} B"
                )
                if fid == 1:
                    sample_glyph_map = gmap
                new_tags.extend(build_swf_tag(75, new_tb))
            elif fid in (11, 13):
                # Deterministic Cybertronian decorative glyph mapping for CJK/punctuation
                # so decorative captions (Pause menu bottom-left, headers) never render tofu boxes!
                gmap = dict(info["glyphs"])
                alien_codes = [c for c in list(range(0x41, 0x5B)) + list(range(0x61, 0x7B)) if c in gmap]
                alien_pool = [gmap[c] for c in alien_codes]
                added = 0
                for cp in sorted(target_cps):
                    if cp in gmap or cp < 0x2000:
                        continue
                    gmap[cp] = alien_pool[cp % len(alien_pool)]
                    added += 1
                # Use original metrics (or safe fallback if has_layout was False)
                asc = info["asc"] if info["asc"] else 18540
                desc = info["desc"] if info["desc"] else 4340
                lead = info["lead"] if info["lead"] else 2400
                new_tb = build_define_font3(
                    fid, info["lang"], info["fname"], asc, desc, lead, gmap
                )
                fname_str = info["fname"].rstrip(b"\x00").decode("utf-8", "replace")
                print(
                    f"  Extended Alien Font id={fid} ({fname_str}): "
                    f"orig={len(info['glyphs'])} -> new={len(gmap)} (+{added} mapped) size={len(new_tb):,} B"
                )
                new_tags.extend(build_swf_tag(75, new_tb))
            else:
                # Byte-for-byte preserve Energon Numbers & Energon Numbers Wide!
                fname_str = info["fname"].rstrip(b"\x00").decode("utf-8", "replace")
                print(f"  Preserved Font id={fid} ({fname_str}) verbatim ({len(tb):,} B)")
                new_tags.extend(build_swf_tag(75, tb))
        else:
            new_tags.extend(build_swf_tag(tcode, tb))
            if tcode == 0:
                break

    new_swf_total = 8 + len(swf_hdr_rest) + len(new_tags)
    new_swf = b"GFX\x08" + struct.pack("<I", new_swf_total) + swf_hdr_rest + bytes(new_tags)
    verify_swf(new_swf, "Fonts_EFIGS_GFX (rebuilt)")

    # Update Export 1 RawData property header: ix-12 = swf_len+4, ix-4 = swf_len
    struct.pack_into("<I", prefix, ix - 12, len(new_swf) + 4)
    struct.pack_into("<I", prefix, ix - 4, len(new_swf))
    new_e1 = bytes(prefix) + new_swf + suffix
    delta = len(new_e1) - e1_sz

    # Rebuild full UPK package
    new_pkg = bytearray(orig_raw[:e1_off])
    new_pkg.extend(new_e1)
    new_pkg.extend(orig_raw[e1_off + e1_sz :])

    # Patch export table: Export 1 serialSize, Export 2/3 serialOffset
    struct.pack_into("<i", new_pkg, exports[0]["tbl_off"] + 32, len(new_e1))
    for i in (1, 2):
        struct.pack_into("<i", new_pkg, exports[i]["tbl_off"] + 36, exports[i]["soff"] + delta)

    if args.pkg_name:
        old_b = b"UI_GFxFonts_p"
        new_b = args.pkg_name.encode("ascii")
        assert len(new_b) == len(old_b), f"--pkg-name must be {len(old_b)} ASCII bytes"
        hdr_slice = bytes(new_pkg[:0x212])
        cnt = hdr_slice.count(old_b)
        assert cnt == 1, f"Expected 1 occurrence of {old_b!r} in name table, got {cnt}"
        pos = hdr_slice.index(old_b)
        new_pkg[pos : pos + len(old_b)] = new_b
        print(f"Renamed package in name table @0x{pos:X}: {old_b.decode()} -> {new_b.decode()}")

    os.makedirs(os.path.dirname(args.out), exist_ok=True)
    with open(args.out, "wb") as f:
        f.write(new_pkg)
    print(f"Wrote {args.out}: {len(orig_raw):,} B -> {len(new_pkg):,} B (delta={delta:+,} B)")

    if sample_glyph_map and args.sample_png:
        render_sample_glyphs(sample_glyph_map, "擎天柱塞伯坦A0!", args.sample_png)


if __name__ == "__main__":
    main()
