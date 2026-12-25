"""Patch Startup_int.xxx (zero-shift append strategy) to fix:
1. SubtitleFont (Exp[10] + Exp[3595] Texture2D): 2048x2048 PF_DXT5 atlas (ASCII + all translated chars + common GB2312)
2. MarkerFont (Exp[9] + Exp[3594] Texture2D): 2048x2048 PF_DXT5 atlas (ASCII + all 6,763 GB2312 + all translated chars)
3. LoadScreen_GFX (Exp[3528]) & LoadScreenAlpha_GFX (Exp[3529]): rebuild embedded DefineFont3 tags with Sarasa UI SC
   and strip stale Tag 1002 bitmap glyph cache so loading screen tips render sharp Chinese with zero tofu boxes!
"""

import glob
import json
import os
import struct
import sys
import zlib
from typing import Dict, List, Set, Tuple

import numpy as np
from fontTools.ttLib import TTFont
from PIL import Image, ImageDraw, ImageFilter, ImageFont

sys.path.insert(0, os.path.dirname(__file__))
from build_gfx_fonts import (
    build_define_font3,
    build_swf_tag,
    encode_glyph_shape_from_ttfont,
    parse_define_font3,
    verify_swf,
)

CHS_ROOT = r"<FOC_ROOT>\CHS PATCH"
ORIG_STARTUP = os.path.join(CHS_ROOT, "backup_orig", "Startup_int.xxx")
OUT_STARTUP = os.path.join(CHS_ROOT, "work", "Startup_int.xxx")
FONTS_DIR = os.path.join(CHS_ROOT, "fonts")
ATLAS_CHECK_PNG = os.path.join(CHS_ROOT, "work", "screenshots", "subtitle_atlas_check.png")

CHUNK_SIZE = 1048576  # 1 MB uncompressed per chunk
BLOCK_SIZE = 131072   # 128 KB per zlib sub-block
UPK_MAGIC = 0x9E2A83C1


# ===================== Vectorized DXT5 (BC3) Encoder =====================
def encode_dxt5_rgba(rgba: np.ndarray) -> bytes:
    """Fast vectorized DXT5 encoder for (H, W, 4) uint8 RGBA image (H, W multiples of 4)."""
    h, w, _ = rgba.shape
    assert h % 4 == 0 and w % 4 == 0
    bh, bw = h // 4, w // 4
    nblk = bh * bw

    # Reshape into (nblk, 16, 4)
    blocks = rgba.reshape(bh, 4, bw, 4, 4).transpose(0, 2, 1, 3, 4).reshape(nblk, 16, 4)
    rgb = blocks[:, :, :3].astype(np.int32)
    alpha = blocks[:, :, 3].astype(np.int32)

    out = np.zeros((nblk, 16), dtype=np.uint8)

    # --- Alpha block (8 bytes): use 8-value interpolated mode (a0 > a1) ---
    a_max = alpha.max(axis=1)  # (nblk,)
    a_min = alpha.min(axis=1)
    # If constant block (a_max == a_min), set a0=a_max, a1=0, indices=0
    const_a = (a_max == a_min)
    a0 = a_max.astype(np.uint8)
    a1 = np.where(const_a, 0, a_min).astype(np.uint8)

    out[:, 0] = a0
    out[:, 1] = a1

    # Compute 8-level palette: [a0, a1, (6*a0+1*a1)/7, ..., (1*a0+6*a1)/7]
    a0f = a0.astype(np.int32)[:, None]
    a1f = a1.astype(np.int32)[:, None]
    apal = np.stack([
        a0f[:, 0],
        a1f[:, 0],
        (6 * a0f[:, 0] + 1 * a1f[:, 0]) // 7,
        (5 * a0f[:, 0] + 2 * a1f[:, 0]) // 7,
        (4 * a0f[:, 0] + 3 * a1f[:, 0]) // 7,
        (3 * a0f[:, 0] + 4 * a1f[:, 0]) // 7,
        (2 * a0f[:, 0] + 5 * a1f[:, 0]) // 7,
        (1 * a0f[:, 0] + 6 * a1f[:, 0]) // 7,
    ], axis=1)  # (nblk, 8)
    adiff = np.abs(alpha[:, :, None] - apal[:, None, :])  # (nblk, 16, 8)
    aidx = np.argmin(adiff, axis=2).astype(np.uint64)  # (nblk, 16)
    aidx[const_a] = 0

    # Pack 16 × 3-bit indices into 48-bit little-endian integer -> 6 bytes
    shifts = (np.arange(16, dtype=np.uint64) * np.uint64(3))[None, :]
    apacked = np.bitwise_or.reduce(aidx << shifts, axis=1)
    for b in range(6):
        out[:, 2 + b] = ((apacked >> np.uint64(8 * b)) & np.uint64(0xFF)).astype(np.uint8)

    # --- Color block (8 bytes): luminance-endpoints (ideal for white glyph + black outline!) ---
    lum = rgb[:, :, 0] * 77 + rgb[:, :, 1] * 150 + rgb[:, :, 2] * 29  # (nblk, 16)
    idx_hi = np.argmax(lum, axis=1)
    idx_lo = np.argmin(lum, axis=1)
    arange_n = np.arange(nblk)
    c_hi = rgb[arange_n, idx_hi]  # (nblk, 3)
    c_lo = rgb[arange_n, idx_lo]

    def to_rgb565(c):
        r = np.clip((c[:, 0] + 4) >> 3, 0, 31)
        g = np.clip((c[:, 1] + 2) >> 2, 0, 63)
        b = np.clip((c[:, 2] + 4) >> 3, 0, 31)
        return ((r << 11) | (g << 5) | b).astype(np.uint16), np.stack(
            [(r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)], axis=1
        ).astype(np.int32)

    c0_565, c0_exp = to_rgb565(c_hi)
    c1_565, c1_exp = to_rgb565(c_lo)

    # Ensure c0_565 > c1_565 for 4-color mode (if equal, all indices=0)
    swap = c0_565 < c1_565
    if np.any(swap):
        c0_565, c1_565 = np.where(swap, c1_565, c0_565), np.where(swap, c0_565, c1_565)
        c0_exp_n = np.where(swap[:, None], c1_exp, c0_exp)
        c1_exp_n = np.where(swap[:, None], c0_exp, c1_exp)
        c0_exp, c1_exp = c0_exp_n, c1_exp_n
    eq_c = (c0_565 == c1_565)

    out[:, 8] = (c0_565 & 0xFF).astype(np.uint8)
    out[:, 9] = (c0_565 >> 8).astype(np.uint8)
    out[:, 10] = (c1_565 & 0xFF).astype(np.uint8)
    out[:, 11] = (c1_565 >> 8).astype(np.uint8)

    # 4-color palette
    cpal = np.stack([
        c0_exp,
        c1_exp,
        (2 * c0_exp + c1_exp) // 3,
        (c0_exp + 2 * c1_exp) // 3,
    ], axis=1)  # (nblk, 4, 3)

    # Squared distance to each palette color
    cdiff = rgb[:, :, None, :] - cpal[:, None, :, :]
    cdist = np.sum(cdiff * cdiff, axis=3)  # (nblk, 16, 4)
    cidx = np.argmin(cdist, axis=2).astype(np.uint32)  # (nblk, 16)
    cidx[eq_c] = 0

    cshifts = (np.arange(16, dtype=np.uint32) * np.uint32(2))[None, :]
    cpacked = np.bitwise_or.reduce(cidx << cshifts, axis=1)
    for b in range(4):
        out[:, 12 + b] = ((cpacked >> np.uint32(8 * b)) & np.uint32(0xFF)).astype(np.uint8)

    return out.tobytes()


def decode_dxt5_preview(dxt_bytes: bytes, w: int, h: int, crop_w: int = 512, crop_h: int = 256) -> Image.Image:
    """Decode top-left crop of DXT5 texture to RGBA PNG for visual sanity check."""
    arr = np.zeros((crop_h, crop_w, 4), dtype=np.uint8)
    bw = w // 4
    for by in range(crop_h // 4):
        for bx in range(crop_w // 4):
            off = (by * bw + bx) * 16
            blk = dxt_bytes[off : off + 16]
            a0, a1 = blk[0], blk[1]
            abits = int.from_bytes(blk[2:8], "little")
            atab = [a0, a1]
            if a0 > a1:
                atab += [((6 - i) * a0 + (i + 1) * a1) // 7 for i in range(6)]
            else:
                atab += [((4 - i) * a0 + (i + 1) * a1) // 5 for i in range(4)] + [0, 255]
            c0, c1 = struct.unpack_from("<HH", blk, 8)
            r0, g0, b0 = ((c0 >> 11) & 31) * 255 // 31, ((c0 >> 5) & 63) * 255 // 63, (c0 & 31) * 255 // 31
            r1, g1, b1 = ((c1 >> 11) & 31) * 255 // 31, ((c1 >> 5) & 63) * 255 // 63, (c1 & 31) * 255 // 31
            ctab = [(r0, g0, b0), (r1, g1, b1), ((2 * r0 + r1) // 3, (2 * g0 + g1) // 3, (2 * b0 + b1) // 3), ((r0 + 2 * r1) // 3, (g0 + 2 * g1) // 3, (b0 + 2 * b1) // 3)]
            cbits = struct.unpack_from("<I", blk, 12)[0]
            for py in range(4):
                for px in range(4):
                    i = py * 4 + px
                    r, g, b = ctab[(cbits >> (2 * i)) & 3]
                    a = atab[(abits >> (3 * i)) & 7]
                    arr[by * 4 + py, bx * 4 + px] = (r, g, b, a)
    return Image.fromarray(arr, "RGBA")


# ===================== UPK Decompress / Recompress =====================
def load_upk_uncompressed(path: str):
    raw = open(path, "rb").read()
    flen = struct.unpack_from("<i", raw, 32)[0]
    pos = 36 + flen
    pkg_flags, name_cnt, name_off, exp_cnt, exp_off, imp_cnt, imp_off, dep_off = struct.unpack_from("<8I", raw, pos)
    pos += 32 + 4 + 16
    gen_cnt = struct.unpack_from("<I", raw, pos)[0]
    pos += 4 + gen_cnt * 12
    eng_ver, cook_ver, comp_flags, chunk_cnt = struct.unpack_from("<4I", raw, pos)
    chunk_hdr_pos = pos
    pos += 16
    chunks = [struct.unpack_from("<4I", raw, pos + i * 16) for i in range(chunk_cnt)]
    after_chunks_pos = pos + chunk_cnt * 16

    max_end = max(u_off + u_sz for u_off, u_sz, c_off, c_sz in chunks)
    buf = bytearray(max_end)
    buf[: chunks[0][0]] = raw[: chunks[0][0]]
    for u_off, u_sz, c_off, c_sz in chunks:
        cmagic, blk_sz, c_tot, u_tot = struct.unpack_from("<4I", raw, c_off)
        assert cmagic == UPK_MAGIC and u_tot == u_sz
        nblk = (u_tot + blk_sz - 1) // blk_sz
        blks = [struct.unpack_from("<2I", raw, c_off + 16 + i * 8) for i in range(nblk)]
        dp = c_off + 16 + nblk * 8
        out = bytearray()
        for bc, bu in blks:
            dec = zlib.decompress(raw[dp : dp + bc])
            assert len(dec) == bu
            out.extend(dec)
            dp += bc
        buf[u_off : u_off + u_sz] = out

    meta = {
        "name_cnt": name_cnt,
        "name_off": name_off,
        "exp_cnt": exp_cnt,
        "exp_off": exp_off,
        "imp_cnt": imp_cnt,
        "imp_off": imp_off,
        "dep_off": dep_off,
        "chunk_hdr_pos": chunk_hdr_pos,
        "first_u_off": chunks[0][0],
        "after_chunks_pos": after_chunks_pos,
        "hdr_prefix": raw[: chunk_hdr_pos + 16],
        "hdr_tail": raw[after_chunks_pos : chunks[0][2]],
    }
    return buf, meta


def save_upk_zlib(buf: bytearray, meta: dict, out_path: str) -> None:
    """Recompress buf[first_u_off:] into 1MB ZLIB chunks with 128KB sub-blocks."""
    first_u_off = meta["first_u_off"]
    hdr_prefix = bytearray(meta["hdr_prefix"])
    chunk_ranges = []
    pos = first_u_off
    while pos < len(buf):
        sz = min(CHUNK_SIZE, len(buf) - pos)
        chunk_ranges.append((pos, sz))
        pos += sz

    chunk_cnt = len(chunk_ranges)
    hdr_tail = meta["hdr_tail"]
    new_hdr_size = meta["chunk_hdr_pos"] + 16 + chunk_cnt * 16 + len(hdr_tail)
    # Write compression flags (1 = zlib) and chunk count
    struct.pack_into("<I", hdr_prefix, meta["chunk_hdr_pos"] + 8, 1)
    struct.pack_into("<I", hdr_prefix, meta["chunk_hdr_pos"] + 12, chunk_cnt)
    # Also update totalHeaderSize? Keep original 0x81.. totalHeaderSize = buf[28:32]!
    # (UE3 uses TotalHeaderSize = uncompressed header size, which did NOT change!)

    # Compress each chunk
    compressed_blobs = []
    chunk_table = bytearray()
    cur_c_off = new_hdr_size
    for u_off, u_sz in chunk_ranges:
        chunk_raw = bytes(buf[u_off : u_off + u_sz])
        nblk = (u_sz + BLOCK_SIZE - 1) // BLOCK_SIZE
        sub_hdrs = bytearray()
        sub_data = bytearray()
        for bi in range(nblk):
            s0 = bi * BLOCK_SIZE
            s1 = min(u_sz, s0 + BLOCK_SIZE)
            blk_raw = chunk_raw[s0:s1]
            blk_cmp = zlib.compress(blk_raw, 6)
            sub_hdrs.extend(struct.pack("<2I", len(blk_cmp), len(blk_raw)))
            sub_data.extend(blk_cmp)
        c_tot = len(sub_data)
        blob = struct.pack("<4I", UPK_MAGIC, BLOCK_SIZE, c_tot, u_sz) + bytes(sub_hdrs) + bytes(sub_data)
        compressed_blobs.append(blob)
        chunk_table.extend(struct.pack("<4I", u_off, u_sz, cur_c_off, len(blob)))
        cur_c_off += len(blob)

    os.makedirs(os.path.dirname(out_path), exist_ok=True)
    with open(out_path, "wb") as f:
        f.write(hdr_prefix[: meta["chunk_hdr_pos"] + 16])
        f.write(chunk_table)
        f.write(hdr_tail)
        for blob in compressed_blobs:
            f.write(blob)

    # Roundtrip verification (data from first_u_off onward must match byte-for-byte;
    # header bytes before first_u_off legitimately updated chunk_cnt!)
    verify_buf, _ = load_upk_uncompressed(out_path)
    assert bytes(verify_buf[first_u_off:]) == bytes(buf[first_u_off:]), "Startup_int.xxx ZLIB roundtrip mismatch!"
    assert len(verify_buf) == len(buf), f"Length mismatch: {len(verify_buf)} != {len(buf)}"
    print(f"[ZLIB ROUNDTRIP OK] {out_path}: {os.path.getsize(out_path):,} B ({chunk_cnt} chunks, uncomp={len(buf):,} B)")


def parse_exports(buf: bytearray, meta: dict):
    p = meta["exp_off"]
    exps = []
    for i in range(meta["exp_cnt"]):
        start_p = p
        cls_i, sup_i, out_i, on_i, on_n, arch_i, oflags, ssz, soff = struct.unpack_from("<iiiiii Q ii", buf, p)
        has_meta = buf[p + 44]
        p += 45
        if has_meta:
            ncnt = struct.unpack_from("<I", buf, p)[0]
            p += 4 + ncnt * 4 + 16 + 4
        exps.append({"idx": i + 1, "tbl_off": start_p, "ssz": ssz, "soff": soff})
    assert p == meta["dep_off"], f"Export table end mismatch: 0x{p:X} != 0x{meta['dep_off']:X}"
    return exps


def parse_names(buf: bytearray, meta: dict) -> List[str]:
    p = meta["name_off"]
    names = []
    for _ in range(meta["name_cnt"]):
        nl = struct.unpack_from("<i", buf, p)[0]
        p += 4
        names.append(buf[p : p + nl].rstrip(b"\x00").decode("latin1", "replace"))
        p += nl + 8
    return names


# ===================== Collect Characters =====================
def collect_translated_chars() -> Set[int]:
    cps = set(range(0x0020, 0x007F))
    for rng in [range(0x00A0, 0x0100), range(0x2010, 0x203B), range(0x3000, 0x3040), range(0xFF01, 0xFF60)]:
        cps.update(rng)
    cps.update(ord(c) for c in "·×÷±°′″※→←↑↓★☆■□▲△▼▽◆◇●○◎《》「」『』【】〔〕—…～￥€")
    for p in glob.glob(os.path.join(CHS_ROOT, "work", "translated_p*", "*.json")):
        d = json.load(open(p, "r", encoding="utf-8"))
        for e in d["entries"]:
            for ch in e.get("zh", ""):
                oc = ord(ch)
                if 0x20 <= oc <= 0xFFFF:
                    cps.add(oc)
    return cps


def collect_gb2312_ordered() -> List[int]:
    out = []
    # Level 1 (0xB0..0xD7) first (most frequent 3,755 hanzi!), then Level 2 (0xD8..0xF7)
    for lead in range(0xB0, 0xF8):
        for trail in range(0xA1, 0xFF):
            try:
                ch = bytes([lead, trail]).decode("gb2312")
                if len(ch) == 1:
                    out.append(ord(ch))
            except UnicodeDecodeError:
                pass
    return out


# ===================== UFont + Texture2D Atlas Builder =====================
def build_bitmap_font_and_tex(
    orig_font_bytes: bytes,
    orig_tex_bytes: bytes,
    names: List[str],
    ttf_path: str,
    cps_list: List[int],
    atlas_size: int,
    cell_w: int,
    cell_h: int,
    font_px: int,
    base_y_offset: int,
    new_tex_soff: int,
    save_preview: str = None,
    outline_radius: int = 1,
    pad_x: int = 1,
    adv_pad: int = 1,
    preview_size: Tuple[int, int] = (512, 256),
    required_cps: Set[int] = None,
) -> Tuple[bytes, bytes]:
    """Render RGBA atlas (white core + black outline halo), encode DXT5, rebuild UFont & Texture2D."""
    # Check font cmap so we only include glyphs actually present in TTF
    tt = TTFont(ttf_path)
    cmap = tt.getBestCmap()
    tt.close()

    pil_font = ImageFont.truetype(ttf_path, font_px)
    cols = atlas_size // cell_w
    rows = atlas_size // cell_h
    max_slots = cols * rows
    # Reserve first 33 slots (0..32) as control/space placeholders (matching original!)
    avail = max_slots - 33
    render_cps = []
    seen = set(range(0x21))
    for cp in cps_list:
        if cp in seen or cp < 0x21 or cp > 0xFFFF or cp not in cmap:
            continue
        seen.add(cp)
        render_cps.append(cp)
        if len(render_cps) >= avail:
            break

    if required_cps is not None:
        rendered_set = set(render_cps)
        missing_req = [cp for cp in sorted(required_cps) if 0x21 <= cp <= 0xFFFF and cp in cmap and cp not in rendered_set]
        assert not missing_req, f"Atlas too small! Missing {len(missing_req)} required glyphs: {[chr(c) for c in missing_req[:20]]}"
        print(f"  Required glyph check OK: 0 missing (covered {len(render_cps)} unique glyphs)")

    print(f"  Atlas {atlas_size}x{atlas_size} cell={cell_w}x{cell_h} px={font_px} outline={outline_radius}px: {33 + len(render_cps)}/{max_slots} glyphs")

    # Build RGB (pure white glyph core where alpha>0, black elsewhere) and A (glyph + soft outline!)
    mask_img = Image.new("L", (atlas_size, atlas_size), 0)
    mdraw = ImageDraw.Draw(mask_img)

    # Space advance
    sp_adv = max(4, int(round(pil_font.getlength(" "))))
    chars_entries: List[Tuple[int, int, int, int, int, int]] = []
    remap_pairs: List[Tuple[int, int]] = []

    for cp in range(32):
        chars_entries.append((0, 0, 0, cell_h, 0, 0))
        remap_pairs.append((cp, cp))
    # Space (index 32)
    chars_entries.append((1, 0, sp_adv, cell_h, 0, 0))
    remap_pairs.append((0x20, 32))

    # Render glyphs starting at slot 33 (leaving pad_x border for outline)
    slot = 33
    for cp in render_cps:
        ch = chr(cp)
        cx = (slot % cols) * cell_w
        cy = (slot // cols) * cell_h
        try:
            adv = max(2, int(round(pil_font.getlength(ch))))
        except Exception:
            adv = font_px
        mdraw.text((cx + pad_x, cy + base_y_offset), ch, fill=255, font=pil_font)
        chars_entries.append((cx, cy, min(cell_w, adv + adv_pad), cell_h, 0, 0))
        remap_pairs.append((cp, slot))
        slot += 1

    # Create black outline via MaxFilter(2*outline_radius + 1) around glyph mask!
    outline_mask = mask_img.filter(ImageFilter.MaxFilter(2 * outline_radius + 1))
    core_arr = np.array(mask_img, dtype=np.uint8)
    out_arr = np.array(outline_mask, dtype=np.uint8)
    rgba = np.zeros((atlas_size, atlas_size, 4), dtype=np.uint8)
    # RGB = core luminance (white glyph inside, black outline outside)
    rgba[:, :, 0] = core_arr
    rgba[:, :, 1] = core_arr
    rgba[:, :, 2] = core_arr
    # Alpha = union of core and dark outline halo
    rgba[:, :, 3] = np.maximum(core_arr, (out_arr.astype(np.uint16) * 240 // 255).astype(np.uint8))

    # Encode DXT5
    dxt_bytes = encode_dxt5_rgba(rgba)
    expected_len = atlas_size * atlas_size  # DXT5 = 1 byte/pixel!
    assert len(dxt_bytes) == expected_len, f"Bad DXT5 len: {len(dxt_bytes)} != {expected_len}"

    if save_preview:
        prev = decode_dxt5_preview(dxt_bytes, atlas_size, atlas_size, preview_size[0], preview_size[1])
        bg = Image.new("RGBA", prev.size, (45, 70, 95, 255))
        comp = Image.alpha_composite(bg, prev)
        os.makedirs(os.path.dirname(save_preview), exist_ok=True)
        comp.save(save_preview)
        print(f"  Saved DXT5 preview ({preview_size[0]}x{preview_size[1]}) -> {save_preview}")

    # Rebuild Texture2D export bytes (preserve property header + update SizeX/SizeY + BulkData!)
    tex = bytearray(orig_tex_bytes[:0x9C])
    # Update SizeX & SizeY IntProperties inside tex[4:0x84]
    pos = 4
    while pos + 8 <= 0x84:
        ni, nn = struct.unpack_from("<ii", tex, pos)
        pos += 8
        nm_p = names[ni]
        if nm_p == "None":
            break
        ti, tn = struct.unpack_from("<ii", tex, pos)
        pos += 8
        tp = names[ti]
        sz, arr = struct.unpack_from("<ii", tex, pos)
        pos += 8
        if tp == "StructProperty":
            pos += 8
        if nm_p in ("SizeX", "SizeY") and tp == "IntProperty":
            struct.pack_into("<i", tex, pos, atlas_size)
        pos += sz
    # Update FByteBulkData header at 0x84
    struct.pack_into("<I", tex, 0x84, 1)                 # MipCount = 1
    struct.pack_into("<I", tex, 0x88, 0)                 # BulkFlags = 0 (inline uncompressed)
    struct.pack_into("<I", tex, 0x8C, expected_len)      # ElementCount
    struct.pack_into("<I", tex, 0x90, expected_len)      # SizeOnDisk
    struct.pack_into("<I", tex, 0x94, new_tex_soff + 0x9C)  # Absolute OffsetInFile!
    # Keep 4 bytes at 0x98 untouched (flags/id)
    tex.extend(dxt_bytes)
    tex.extend(struct.pack("<II", atlas_size, atlas_size))

    # Rebuild UFont export bytes
    # Layout: netIndex(4) + Characters prop hdr(24) + count(4) + N*21 + middle_props(Textures..None) + TMap<u16,u16>
    orig_count = struct.unpack_from("<I", orig_font_bytes, 0x1C)[0]
    mid_start = 0x20 + orig_count * 21
    # Find end of properties (None) in orig_font_bytes
    pos = mid_start
    while pos + 8 <= len(orig_font_bytes):
        ni, nn = struct.unpack_from("<ii", orig_font_bytes, pos)
        pos += 8
        if names[ni] == "None":
            mid_end = pos
            break
        ti, tn = struct.unpack_from("<ii", orig_font_bytes, pos)
        pos += 8
        tp = names[ti]
        sz, arr = struct.unpack_from("<ii", orig_font_bytes, pos)
        pos += 8
        if tp == "StructProperty":
            pos += 8
        pos += sz
    middle_props = orig_font_bytes[mid_start:mid_end]

    n_chars = len(chars_entries)
    new_font = bytearray()
    new_font.extend(orig_font_bytes[:0x10])  # netIndex(4) + "Characters"(8) + "ArrayProperty"(8)? Wait: 0x04+8+8=0x14!
    # Double check: netIndex(4) + Name(8) + Type(8) = 20 = 0x14; sz(4) + arrIdx(4) = 0x1C; count(4) = 0x20!
    new_font = bytearray(orig_font_bytes[:0x14])
    new_font.extend(struct.pack("<iii", 4 + n_chars * 21, 0, n_chars))
    for (u, v, us, vs, ti, vo) in chars_entries:
        new_font.extend(struct.pack("<IIIIBi", u, v, us, vs, ti, vo))
    new_font.extend(middle_props)
    # TMap<WORD, WORD> CharRemap (sorted ascending by codepoint)
    remap_pairs.sort(key=lambda x: x[0])
    new_font.extend(struct.pack("<I", len(remap_pairs)))
    for cp, idx in remap_pairs:
        new_font.extend(struct.pack("<HH", cp, idx))

    return bytes(new_font), bytes(tex)


# ===================== LoadScreen SWF Rebuilder =====================
def rebuild_loadscreen_gfx(orig_exp_bytes: bytes, label: str, tt_cache: dict, target_cps: Set[int]) -> bytes:
    ix = orig_exp_bytes.find(b"GFX\x08")
    assert ix == 0x94, f"Unexpected GFX offset in {label}: 0x{ix:X}"
    prefix = bytearray(orig_exp_bytes[:ix])
    old_ulen = struct.unpack_from("<I", orig_exp_bytes, ix + 4)[0]
    old_swf = orig_exp_bytes[ix : ix + old_ulen]
    suffix = orig_exp_bytes[ix + old_ulen :]

    body = old_swf[8:]
    nbits = body[0] >> 3
    rect_bytes = (5 + 4 * nbits + 7) // 8
    swf_hdr_rest = body[: rect_bytes + 4]

    new_tags = bytearray()
    tp = rect_bytes + 4
    dropped_1002 = 0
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

        if tcode == 1002:
            # Drop stale Latin-only pre-rasterized bitmap font texture cache!
            dropped_1002 += 1
            continue
        elif tcode == 75:
            info = parse_define_font3(tb)
            fid = info["fid"]
            fname_str = info["fname"].rstrip(b"\x00").decode("utf-8", "replace")
            # Map Bold/Regular/Light cleanly
            fp = tt_cache["bold"] if "Bold" in fname_str else tt_cache["reg"]
            tt, cmap, hmtx, scale, gset = fp
            gmap = dict(info["glyphs"])
            added = 0
            for cp in sorted(target_cps):
                if cp not in cmap:
                    continue
                if cp in gmap and cp > 0x7E and cp < 0x2000:
                    continue
                gname = cmap[cp]
                sh, _ = encode_glyph_shape_from_ttfont(gset, gname, scale)
                adv = int(round(hmtx[gname][0] * scale))
                if cp not in gmap:
                    added += 1
                gmap[cp] = (sh, adv)
            new_tb = build_define_font3(fid, info["lang"], info["fname"], info["asc"], info["desc"], info["lead"], gmap)
            print(f"  {label} Font id={fid} ({fname_str}): {len(info['glyphs'])} -> {len(gmap)} (+{added}) size={len(new_tb):,} B")
            new_tags.extend(build_swf_tag(75, new_tb))
        else:
            new_tags.extend(build_swf_tag(tcode, tb))
            if tcode == 0:
                break

    new_swf_len = 8 + len(swf_hdr_rest) + len(new_tags)
    new_swf = b"GFX\x08" + struct.pack("<I", new_swf_len) + swf_hdr_rest + bytes(new_tags)
    verify_swf(new_swf, f"{label} (dropped Tag1002={dropped_1002})")

    # Update RawData ArrayProperty size (ix-12) and element count (ix-4)
    # Double-check prefix offset in LoadScreen_GFX!
    old_prop_sz = struct.unpack_from("<I", prefix, ix - 12)[0]
    old_elem_cnt = struct.unpack_from("<I", prefix, ix - 4)[0]
    assert old_elem_cnt == old_ulen and old_prop_sz == old_ulen + 4, (
        f"{label} prefix mismatch: prop={old_prop_sz}, elem={old_elem_cnt}, ulen={old_ulen}"
    )
    struct.pack_into("<I", prefix, ix - 12, new_swf_len + 4)
    struct.pack_into("<I", prefix, ix - 4, new_swf_len)
    return bytes(prefix) + new_swf + suffix


def main():
    print("Loading original Startup_int.xxx...")
    buf, meta = load_upk_uncompressed(ORIG_STARTUP)
    names = parse_names(buf, meta)
    exps = parse_exports(buf, meta)
    print(f"Loaded Startup_int.xxx: uncomp={len(buf):,} B, {len(exps)} exports verified!")

    # Collect target characters
    trans_cps = collect_translated_chars()
    gb_ordered = collect_gb2312_ordered()
    # For SubtitleFont (2048x2048, 32x32 cells -> 4096 max): ASCII + all translated chars + most common GB2312!
    sub_cps = sorted(trans_cps) + gb_ordered
    # For MarkerFont (2048x2048, 24x24 cells -> 7225 max): ASCII + all translated chars + ALL 6763 GB2312!
    mrk_cps = sorted(trans_cps) + gb_ordered

    reg_ttf = os.path.join(FONTS_DIR, "SarasaUiSC-Regular.ttf")
    semi_ttf = os.path.join(FONTS_DIR, "SarasaUiSC-SemiBold.ttf")
    bold_ttf = os.path.join(FONTS_DIR, "SarasaUiSC-Bold.ttf")

    def get_export_bytes(exp_idx):
        e = exps[exp_idx - 1]
        return bytes(buf[e["soff"] : e["soff"] + e["ssz"]])

    def append_export(exp_idx, new_bytes: bytes):
        e = exps[exp_idx - 1]
        # Zero old slot for high ZLIB compression
        buf[e["soff"] : e["soff"] + e["ssz"]] = b"\x00" * e["ssz"]
        new_soff = len(buf)
        buf.extend(new_bytes)
        struct.pack_into("<ii", buf, e["tbl_off"] + 32, len(new_bytes), new_soff)
        e["ssz"] = len(new_bytes)
        e["soff"] = new_soff
        print(f"  Appended Exp[{exp_idx}] -> off=0x{new_soff:X}, sz={len(new_bytes):,} B")
        return new_soff

    # 1. LoadScreen_GFX (Exp[3528]) & LoadScreenAlpha_GFX (Exp[3529])
    print("\n--- Rebuilding LoadScreen_GFX & LoadScreenAlpha_GFX ---")
    tt_cache = {}
    for key, path in (("reg", reg_ttf), ("bold", bold_ttf)):
        tt = TTFont(path)
        tt_cache[key] = (tt, tt.getBestCmap(), tt["hmtx"].metrics, 20480.0 / tt["head"].unitsPerEm, tt.getGlyphSet())

    ls_new = rebuild_loadscreen_gfx(get_export_bytes(3528), "LoadScreen_GFX", tt_cache, trans_cps)
    append_export(3528, ls_new)
    lsa_new = rebuild_loadscreen_gfx(get_export_bytes(3529), "LoadScreenAlpha_GFX", tt_cache, trans_cps)
    append_export(3529, lsa_new)

    # 2. SubtitleFont (Exp[10]) + its Texture2D (Exp[3595]) -> 4096x4096, 64x72 cells, 54px SemiBold (3x native!)
    # Covers 100% of all 2,268 translated + ASCII chars + ~1,280 extra GB2312 Level-1 chars with crisp 2px outline.
    # TFOCFix.asi hooks UFont::GetScalingFactor & DisplaySubtitle line-step for runtime size switching (default 1.0 = 3x).
    print("\n--- Rebuilding SubtitleFont (Exp[10]) & Texture2D (Exp[3595]) ---")
    sub_tex_soff = len(buf)
    sub_font_bytes, sub_tex_bytes = build_bitmap_font_and_tex(
        get_export_bytes(10), get_export_bytes(3595), names,
        semi_ttf, sub_cps,
        atlas_size=4096, cell_w=64, cell_h=72, font_px=54, base_y_offset=2,
        new_tex_soff=sub_tex_soff,
        save_preview=ATLAS_CHECK_PNG,
        outline_radius=2, pad_x=2, adv_pad=3,
        preview_size=(1024, 512),
        required_cps=trans_cps,
    )
    actual_sub_tex_soff = append_export(3595, sub_tex_bytes)
    assert actual_sub_tex_soff == sub_tex_soff
    append_export(10, sub_font_bytes)

    # 3. MarkerFont (Exp[9]) + its Texture2D (Exp[3594]) -> 2048x2048, 24x24 cells, 17px SemiBold
    print("\n--- Rebuilding MarkerFont (Exp[9]) & Texture2D (Exp[3594]) ---")
    mrk_tex_soff = len(buf)
    mrk_font_bytes, mrk_tex_bytes = build_bitmap_font_and_tex(
        get_export_bytes(9), get_export_bytes(3594), names,
        semi_ttf, mrk_cps,
        atlas_size=2048, cell_w=24, cell_h=24, font_px=17, base_y_offset=2,
        new_tex_soff=mrk_tex_soff,
        outline_radius=1, pad_x=1, adv_pad=1,
    )
    actual_mrk_tex_soff = append_export(3594, mrk_tex_bytes)
    assert actual_mrk_tex_soff == mrk_tex_soff
    append_export(9, mrk_font_bytes)

    # 4. Recompress with ZLIB & roundtrip check
    print("\n--- Recompressing Startup_int.xxx ---")
    save_upk_zlib(buf, meta, OUT_STARTUP)


if __name__ == "__main__":
    main()
