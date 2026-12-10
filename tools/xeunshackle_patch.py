#!/usr/bin/env python3
"""Build and verify an auto-exiting XeUnshackle BETA v1.03 XEX2.

Takes a pinned upstream XeUnshackle BETA v1.03 BadUpdatePayload/default.xex
(never bundled here), verifies its SHA-256, header digest, retail AES blocks
and all 109 64-KiB page SHA-1 hashes, injects an auto-exit countdown helper
into XeUnshackle::Update(), and repacks a valid retail-encrypted XEX2 with
updated page hashes and header digest.

Behavior of the patched XEX2:
- All HV/kernel patches, BadStorage execution, DashLaunch loading, BadUpdate
  patch reversion, MAC backup, and CPUKey/DVDKey/1BL-dump UI remain intact.
- By default, skips the intro chain-break video so the keys/status screen
  appears immediately (pass --keep-video to preserve the video).
- Once the keys/status screen is active and DashLaunch loaded cleanly
  (bDLisLoaded != 0) and no save/dump is running (DisableButtons == 0), starts
  a countdown (default 2000 ms, measured from the Xenon 50 MHz timebase).
- Holding or pressing any gamepad button or pulling either trigger (>= 30)
  cancels auto-exit for the session so CPUKey/DVDKey/Save/Dump 1BL remain
  reachable until Back is pressed.
- When the countdown expires with no input, calls
  XLaunchNewImage(XLAUNCH_KEYWORD_DEFAULT_APP, 0) to exit to the dashboard
  and trigger DashLaunch plugin loading.
"""
from __future__ import annotations

import argparse
import hashlib
import os
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

# Pinned upstream XeUnshackle BETA v1.03 (github.com/Byrom90/XeUnshackle, tag v1.03).
UPSTREAM_NAME = "XeUnshackle BETA v1.03"
UPSTREAM_SHA256 = "4260e707785fa2b90811fd2d1a4052ed6fb2dec752d554e58c87a282a4cfab19"
UPSTREAM_SIZE = 3919872

# Public Xbox 360 retail XEX2 master AES-128 key.
def resolve_xex2_retail_key(cli_key: str | None = None) -> bytes:
    raw = (cli_key or os.environ.get("XEX2_RETAIL_KEY") or "").strip().removeprefix("0x")
    if not raw:
        raise PatchError("XEX2 retail key not set; pass --xex2-key <32-hex> or set XEX2_RETAIL_KEY")
    try:
        key = bytes.fromhex(raw)
    except ValueError as exc:
        raise PatchError(f"invalid --xex2-key hex: {exc}") from exc
    if len(key) != 16:
        raise PatchError(f"XEX2 retail key must be 16 bytes (32 hex chars), got {len(key)}")
    return key

XEX2_MAGIC = b"XEX2"
OPT_FILE_FORMAT_INFO = 0x000003FF
OPT_IMAGE_BASE = 0x00010201
ENC_NONE = 0
ENC_NORMAL = 1
COMP_BASIC = 1
COMP_NORMAL = 2
PAGE_BYTES = 0x10000
IMAGE_BASE = 0x82000000
IMAGE_SIZE = 0x006D0000
PAGE_DESC_COUNT = 109

# Verified virtual addresses in XeUnshackle BETA v1.03.
VA_UPDATE_HOOK = 0x820D1ECC          # lis r11, 0x8249 before DisableButtons check
VA_SKIP_VIDEO_INST = 0x820D280C      # li r9, 1 before bShouldPlaySuccessVid = TRUE
VA_DEFAULT_APP_STR = 0x820B10CC      # "" (XLAUNCH_KEYWORD_DEFAULT_APP)
VA_XLAUNCH_NEW_IMAGE = 0x82229530    # XLaunchNewImage(LPCSTR, DWORD)
VA_HELPER = 0x8245A3C0               # zero-padded .text cave in page 69 (SECTION_CODE)
VA_HELPER_LIMIT = 0x8245A500
VA_STATE_BASE = 0x82490000           # high base shared by XeUnshackle globals + cave
OFF_DL_LOADED = 0x0C0C               # BOOL bDLisLoaded @ 0x82490c0c
OFF_DISABLE_BUTTONS = 0x0C18         # BOOL DisableButtons @ 0x82490c18
OFF_STATE_START_TB = 0x63A0          # uint64_t start_tb @ 0x824963a0 (zero BSS cave)
OFF_STATE_CANCELLED = 0x63A8         # uint32_t cancelled @ 0x824963a8

# Xenon timebase runs at ~49.875 MHz (hardware) / 50 MHz (KeQueryPerformanceFrequency).
TICKS_PER_MS = 50_000
DEFAULT_DELAY_MS = 2000
MIN_DELAY_MS = 500
MAX_DELAY_MS = 60_000
TRIGGER_THRESHOLD = 30

# Exact upstream instruction signatures checked before patching.
EXPECTED_UPDATE_SITE = bytes.fromhex(
    "3d608249"  # 820d1ecc: lis     r11, -32183  (0x82490000)
    "816b0c18"  # 820d1ed0: lwz     r11, 3096(r11) (DisableButtons)
    "2f0b0000"  # 820d1ed4: cmpwi   cr6, r11, 0
    "409a003c"  # 820d1ed8: bne     cr6, 0x820d1f14
    "a17d0028"  # 820d1edc: lhz     r11, 40(r29)   (pGamepad->wPressedButtons)
    "556a06b5"  # 820d1ee0: rlwinm. r10, r11, 0, 26, 26 (BACK)
    "41820014"  # 820d1ee4: beq     0x820d1ef8
    "3d60820b"  # 820d1ee8: lis     r11, -32245  (0x820b0000)
    "38800000"  # 820d1eec: li      r4, 0
    "386b10cc"  # 820d1ef0: addi    r3, r11, 4300 (0x820b10cc)
    "4815763d"  # 820d1ef4: bl      0x82229530   (XLaunchNewImage)
)
EXPECTED_VIDEO_SITE = bytes.fromhex(
    "39200001"  # 820d280c: li      r9, 1
    "917f9498"  # 820d2810: stw     r11, -27496(r31)
    "915e0004"  # 820d2814: stw     r10, 4(r30)
    "386100b0"  # 820d2818: addi    r3, r1, 176
    "91280c1c"  # 820d281c: stw     r9, 3100(r8) (bShouldPlaySuccessVid)
)

# Standard Microsoft LZX position tables.
_LZX_EXTRA_BITS = [
    0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
    7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13, 14, 14,
    15, 15, 16, 16, 17, 17, 17, 17, 17, 17, 17, 17, 17, 17, 17, 17,
    17, 17, 17, 17,
]
_LZX_POSITION_BASE: list[int] = []
_base_acc = 0
for _eb in _LZX_EXTRA_BITS:
    _LZX_POSITION_BASE.append(_base_acc)
    _base_acc += 1 << _eb


class PatchError(Exception):
    """Raised when an input XEX2, patch site, or output fails validation."""


# ---------------------------------------------------------------------------
# AES-128 helpers (cryptography with OpenSSL CLI fallback)
# ---------------------------------------------------------------------------

def _aes_ecb_decrypt(key: bytes, data: bytes) -> bytes:
    try:
        from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes

        dec = Cipher(algorithms.AES(key), modes.ECB()).decryptor()
        return dec.update(data) + dec.finalize()
    except ImportError:
        proc = subprocess.run(
            ["openssl", "enc", "-aes-128-ecb", "-d", "-nopad", "-K", key.hex()],
            input=data,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            check=False,
        )
        if proc.returncode != 0:
            raise PatchError(f"openssl AES-ECB failed: {proc.stderr.decode(errors='replace')}")
        return proc.stdout


def _aes_cbc_crypt(key: bytes, data: bytes, decrypt: bool) -> bytes:
    if len(data) % 16 != 0:
        raise PatchError(f"AES-CBC payload length {len(data)} is not a multiple of 16")
    iv = bytes(16)
    try:
        from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes

        cipher = Cipher(algorithms.AES(key), modes.CBC(iv))
        ctx = cipher.decryptor() if decrypt else cipher.encryptor()
        return ctx.update(data) + ctx.finalize()
    except ImportError:
        flag = "-d" if decrypt else "-e"
        proc = subprocess.run(
            ["openssl", "enc", "-aes-128-cbc", flag, "-nopad", "-K", key.hex(), "-iv", iv.hex()],
            input=data,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            check=False,
        )
        if proc.returncode != 0:
            raise PatchError(f"openssl AES-CBC failed: {proc.stderr.decode(errors='replace')}")
        return proc.stdout


# ---------------------------------------------------------------------------
# Pure-Python Microsoft LZX decompressor (used for XEX2 normal compression)
# ---------------------------------------------------------------------------

def _build_huff_table(lengths: list[int], min_bits: int) -> tuple[list[int], int]:
    max_len = max(lengths) if lengths else 0
    if max_len == 0:
        return [0] * (1 << min_bits), min_bits
    if max_len > 16:
        raise PatchError(f"LZX Huffman code length {max_len} exceeds 16")
    bl_count = [0] * 17
    for length in lengths:
        if length:
            bl_count[length] += 1
    code = 0
    next_code = [0] * 17
    for bits in range(1, 17):
        code = (code + bl_count[bits - 1]) << 1
        next_code[bits] = code
    full_bits = max(min_bits, max_len)
    ftable = [0] * (1 << full_bits)
    for sym, length in enumerate(lengths):
        if length == 0:
            continue
        c = next_code[length]
        next_code[length] += 1
        entry = (sym << 5) | length
        shift = full_bits - length
        start = c << shift
        span = 1 << shift
        ftable[start : start + span] = [entry] * span
    return ftable, full_bits


class _LzxBitReader:
    __slots__ = ("data", "pos", "n", "buf", "bits")

    def __init__(self, data: bytes):
        self.data = data
        self.pos = 0
        self.n = len(data)
        self.buf = 0
        self.bits = 0

    def ensure(self, need: int) -> None:
        while self.bits < need:
            if self.pos + 1 < self.n:
                w = self.data[self.pos] | (self.data[self.pos + 1] << 8)
                self.pos += 2
            elif self.pos < self.n:
                w = self.data[self.pos]
                self.pos += 1
            else:
                w = 0
            self.buf = (self.buf << 16) | w
            self.bits += 16

    def read(self, n: int) -> int:
        if n == 0:
            return 0
        self.ensure(n)
        self.bits -= n
        return (self.buf >> self.bits) & ((1 << n) - 1)

    def peek(self, n: int) -> int:
        self.ensure(n)
        return (self.buf >> (self.bits - n)) & ((1 << n) - 1)

    def remove(self, n: int) -> None:
        self.bits -= n

    def align16(self) -> None:
        if self.bits > 16:
            self.pos -= 2
            self.bits -= 16
        self.buf = 0
        self.bits = 0


def _lzx_read_lengths(br: _LzxBitReader, lengths: list[int], first: int, last: int) -> None:
    pre = [br.read(4) for _ in range(20)]
    ptab, pbits = _build_huff_table(pre, 6)
    i = first
    while i < last:
        entry = ptab[br.peek(pbits)]
        sym = entry >> 5
        br.remove(entry & 31)
        if sym == 17:
            run = br.read(4) + 4
            for _ in range(run):
                lengths[i] = 0
                i += 1
        elif sym == 18:
            run = br.read(5) + 20
            for _ in range(run):
                lengths[i] = 0
                i += 1
        elif sym == 19:
            run = br.read(1) + 4
            e2 = ptab[br.peek(pbits)]
            s2 = e2 >> 5
            br.remove(e2 & 31)
            val = (lengths[i] - s2) % 17
            for _ in range(run):
                lengths[i] = val
                i += 1
        else:
            lengths[i] = (lengths[i] - sym) % 17
            i += 1


def lzx_decompress(data: bytes, out_size: int, window_size: int) -> bytes:
    if window_size < 0x8000 or window_size & (window_size - 1):
        raise PatchError(f"unsupported LZX window size: 0x{window_size:x}")
    window_bits = window_size.bit_length() - 1
    if window_bits == 21:
        pos_slots = 50
    elif window_bits == 20:
        pos_slots = 42
    else:
        pos_slots = window_bits * 2
    num_main = 256 + pos_slots * 8

    br = _LzxBitReader(data)
    if br.read(1):
        # Intel E8 header (unused on big-endian PowerPC XEX2 images).
        _ = (br.read(16) << 16) | br.read(16)

    main_len = [0] * num_main
    len_len = [0] * 249
    align_len = [0] * 8

    r0 = r1 = r2 = 1
    out = bytearray(out_size)
    out_pos = 0
    block_type = 0
    block_rem = 0
    main_tab = len_tab = align_tab = None
    main_bits = len_bits = align_bits = 0

    while out_pos < out_size:
        frame_end = min(out_pos + 0x8000, out_size)
        while out_pos < frame_end:
            if block_rem == 0:
                block_type = br.read(3)
                block_rem = (br.read(16) << 8) | br.read(8)
                if block_type == 2:
                    for j in range(8):
                        align_len[j] = br.read(3)
                    align_tab, align_bits = _build_huff_table(align_len, 7)
                if block_type in (1, 2):
                    _lzx_read_lengths(br, main_len, 0, 256)
                    _lzx_read_lengths(br, main_len, 256, num_main)
                    main_tab, main_bits = _build_huff_table(main_len, 12)
                    _lzx_read_lengths(br, len_len, 0, 249)
                    len_tab, len_bits = _build_huff_table(len_len, 12)
                elif block_type == 3:
                    br.align16()
                    r0, r1, r2 = struct.unpack_from("<III", data, br.pos)
                    br.pos += 12
                else:
                    raise PatchError(f"invalid LZX block type {block_type} at offset 0x{out_pos:x}")

            this_run = min(block_rem, frame_end - out_pos)
            if block_type == 3:
                out[out_pos : out_pos + this_run] = data[br.pos : br.pos + this_run]
                br.pos += this_run
                out_pos += this_run
                block_rem -= this_run
                if block_rem == 0 and (br.pos & 1):
                    br.pos += 1
            else:
                run_end = out_pos + this_run
                while out_pos < run_end:
                    e = main_tab[br.peek(main_bits)]
                    sym = e >> 5
                    br.remove(e & 31)
                    if sym < 256:
                        out[out_pos] = sym
                        out_pos += 1
                        block_rem -= 1
                    else:
                        sym -= 256
                        mlen = sym & 7
                        if mlen == 7:
                            le = len_tab[br.peek(len_bits)]
                            mlen += le >> 5
                            br.remove(le & 31)
                        mlen += 2
                        pslot = sym >> 3
                        if pslot == 0:
                            moff = r0
                        elif pslot == 1:
                            moff = r1
                            r1, r0 = r0, r1
                        elif pslot == 2:
                            moff = r2
                            r2, r0 = r0, r2
                        else:
                            extra = _LZX_EXTRA_BITS[pslot]
                            base = _LZX_POSITION_BASE[pslot]
                            if block_type == 2 and extra >= 3:
                                vbits = br.read(extra - 3) << 3
                                ae = align_tab[br.peek(align_bits)]
                                ab = ae >> 5
                                br.remove(ae & 31)
                                moff = base + vbits + ab - 2
                            else:
                                moff = base + br.read(extra) - 2
                            r2, r1, r0 = r1, r0, moff
                        src = out_pos - moff
                        if src < 0:
                            raise PatchError(f"LZX match underflow at 0x{out_pos:x} (moff={moff})")
                        if moff >= mlen:
                            out[out_pos : out_pos + mlen] = out[src : src + mlen]
                        else:
                            for k in range(mlen):
                                out[out_pos + k] = out[src + k]
                        out_pos += mlen
                        block_rem -= mlen
        if out_pos < out_size and block_type != 3:
            if br.bits > 16:
                br.pos -= 2
                br.bits -= 16
            if 0 < br.bits < 16:
                br.buf = 0
                br.bits = 0
    return bytes(out)


# ---------------------------------------------------------------------------
# PowerPC64 / Xenon instruction encoders
# ---------------------------------------------------------------------------

def ppc_addi(rt: int, ra: int, simm: int) -> int:
    return (14 << 26) | (rt << 21) | (ra << 16) | (simm & 0xFFFF)


def ppc_addis(rt: int, ra: int, simm: int) -> int:
    return (15 << 26) | (rt << 21) | (ra << 16) | (simm & 0xFFFF)


def ppc_li(rt: int, simm: int) -> int:
    return ppc_addi(rt, 0, simm)


def ppc_lis(rt: int, simm: int) -> int:
    return ppc_addis(rt, 0, simm)


def ppc_ori(ra: int, rs: int, uimm: int) -> int:
    return (24 << 26) | (rs << 21) | (ra << 16) | (uimm & 0xFFFF)


def ppc_lwz(rt: int, ra: int, disp: int) -> int:
    return (32 << 26) | (rt << 21) | (ra << 16) | (disp & 0xFFFF)


def ppc_lbz(rt: int, ra: int, disp: int) -> int:
    return (34 << 26) | (rt << 21) | (ra << 16) | (disp & 0xFFFF)


def ppc_stw(rs: int, ra: int, disp: int) -> int:
    return (36 << 26) | (rs << 21) | (ra << 16) | (disp & 0xFFFF)


def ppc_stwu(rs: int, ra: int, disp: int) -> int:
    return (37 << 26) | (rs << 21) | (ra << 16) | (disp & 0xFFFF)


def ppc_lhz(rt: int, ra: int, disp: int) -> int:
    return (40 << 26) | (rt << 21) | (ra << 16) | (disp & 0xFFFF)


def ppc_ld(rt: int, ra: int, ds: int) -> int:
    if ds & 3:
        raise ValueError("ld offset must be 4-byte aligned")
    return (58 << 26) | (rt << 21) | (ra << 16) | (ds & 0xFFFC)


def ppc_std(rs: int, ra: int, ds: int) -> int:
    if ds & 3:
        raise ValueError("std offset must be 4-byte aligned")
    return (62 << 26) | (rs << 21) | (ra << 16) | (ds & 0xFFFC)


def ppc_or_dot(ra: int, rs: int, rb: int) -> int:
    return (31 << 26) | (rs << 21) | (ra << 16) | (rb << 11) | (444 << 1) | 1


def ppc_subf(rt: int, ra: int, rb: int) -> int:
    return (31 << 26) | (rt << 21) | (ra << 16) | (rb << 11) | (40 << 1)


def ppc_cmpwi(cr: int, ra: int, simm: int) -> int:
    return (11 << 26) | (cr << 23) | (0 << 21) | (ra << 16) | (simm & 0xFFFF)


def ppc_cmplwi(cr: int, ra: int, uimm: int) -> int:
    return (10 << 26) | (cr << 23) | (0 << 21) | (ra << 16) | (uimm & 0xFFFF)


def ppc_cmpldi(cr: int, ra: int, uimm: int) -> int:
    return (10 << 26) | (cr << 23) | (1 << 21) | (ra << 16) | (uimm & 0xFFFF)


def ppc_cmpld(cr: int, ra: int, rb: int) -> int:
    return (31 << 26) | (cr << 23) | (1 << 21) | (ra << 16) | (rb << 11) | (32 << 1)


def ppc_rotlwi_dot(ra: int, rs: int, sh: int = 0) -> int:
    return (21 << 26) | (rs << 21) | (ra << 16) | (sh << 11) | (0 << 6) | (31 << 1) | 1


def ppc_clrldi(ra: int, rs: int, n: int = 32) -> int:
    # rldicl rA, rS, 0, n
    mb_field = ((n & 31) << 1) | (n >> 5)
    return (30 << 26) | (rs << 21) | (ra << 16) | (0 << 11) | (mb_field << 5) | 0


def ppc_mftb(rt: int) -> int:
    # mftb rT (TBR 268 = 0x10c -> lo5=12, hi5=8)
    return (31 << 26) | (rt << 21) | (12 << 16) | (8 << 11) | (371 << 1)


def ppc_mflr(rt: int) -> int:
    return (31 << 26) | (rt << 21) | (8 << 16) | (339 << 1)


def ppc_mtlr(rs: int) -> int:
    return (31 << 26) | (rs << 21) | (8 << 16) | (467 << 1)


def ppc_blr() -> int:
    return 0x4E800020


def ppc_bclr(bo: int, bi: int) -> int:
    return (19 << 26) | (bo << 21) | (bi << 16) | (16 << 1)


def ppc_bc(bo: int, bi: int, rel_bytes: int) -> int:
    if rel_bytes & 3 or not (-0x8000 <= rel_bytes <= 0x7FFC):
        raise ValueError(f"conditional branch out of range: {rel_bytes}")
    return (16 << 26) | (bo << 21) | (bi << 16) | (rel_bytes & 0xFFFC)


def ppc_bl(pc: int, target: int) -> int:
    rel = target - pc
    if rel & 3 or not (-0x02000000 <= rel <= 0x01FFFFFC):
        raise ValueError(f"branch out of range: 0x{pc:08x} -> 0x{target:08x}")
    return (18 << 26) | (rel & 0x03FFFFFC) | 1


def assemble_autoexit_helper(delay_ms: int = DEFAULT_DELAY_MS) -> bytes:
    """Assemble the Xenon PowerPC64 auto-exit check helper placed at VA_HELPER."""
    if not isinstance(delay_ms, int) or not (MIN_DELAY_MS <= delay_ms <= MAX_DELAY_MS):
        raise PatchError(f"delay_ms must be between {MIN_DELAY_MS} and {MAX_DELAY_MS}, got {delay_ms!r}")
    delay_ticks = delay_ms * TICKS_PER_MS
    if delay_ticks > 0xFFFFFFFF:
        raise PatchError(f"delay_ticks overflow for delay_ms={delay_ms}")

    words: list[int] = []
    labels: dict[str, int] = {}
    fixups: list[tuple[int, int, int, str]] = []  # (idx, bo, bi, label)

    def emit(word: int) -> None:
        words.append(word)

    def mark(name: str) -> None:
        labels[name] = len(words)

    def branch_if(bo: int, bi: int, target_label: str) -> None:
        fixups.append((len(words), bo, bi, target_label))
        words.append(0)

    # CR bit indices: LT=0, GT=1, EQ=2; BO: branch-if-true=12, branch-if-false=4.
    cr6_lt = 6 * 4 + 0
    cr6_eq = 6 * 4 + 2
    cr0_eq = 0 * 4 + 2

    # r11 = 0x82490000 (also the required return value for 0x820d1ed0).
    emit(ppc_lis(11, VA_STATE_BASE >> 16))

    # 1. If m_xmvPlayer != NULL (video playing under --keep-video), do nothing.
    emit(ppc_lwz(10, 31, 4))
    emit(ppc_cmplwi(6, 10, 0))
    emit(ppc_bclr(4, cr6_eq))  # bnelr cr6

    # 2. If DashLaunch did not load (bDLisLoaded == 0), stay on screen so error stays visible.
    emit(ppc_lwz(10, 11, OFF_DL_LOADED))
    emit(ppc_cmpwi(6, 10, 0))
    emit(ppc_bclr(12, cr6_eq))  # beqlr cr6

    # 3. If DisableButtons != 0 (busy dumping 1BL or saving console info), do nothing.
    emit(ppc_lwz(10, 11, OFF_DISABLE_BUTTONS))
    emit(ppc_cmpwi(6, 10, 0))
    emit(ppc_bclr(4, cr6_eq))  # bnelr cr6

    # 4. If auto-exit was already cancelled this session, do nothing.
    emit(ppc_lwz(10, 11, OFF_STATE_CANCELLED))
    emit(ppc_cmpwi(6, 10, 0))
    emit(ppc_bclr(4, cr6_eq))  # bnelr cr6

    # 5. Any held or pressed digital button, or either trigger >= TRIGGER_THRESHOLD, cancels auto-exit.
    emit(ppc_lhz(9, 29, 0))           # pGamepad->wButtons
    emit(ppc_lhz(10, 29, 40))         # pGamepad->wPressedButtons
    emit(ppc_or_dot(9, 9, 10))
    branch_if(4, cr0_eq, "cancel")    # bne cancel

    emit(ppc_lbz(9, 29, 2))           # pGamepad->bLeftTrigger
    emit(ppc_cmplwi(6, 9, TRIGGER_THRESHOLD))
    branch_if(4, cr6_lt, "cancel")    # bge cr6, cancel

    emit(ppc_lbz(9, 29, 3))           # pGamepad->bRightTrigger
    emit(ppc_cmplwi(6, 9, TRIGGER_THRESHOLD))
    branch_if(4, cr6_lt, "cancel")    # bge cr6, cancel

    # 6. Read 64-bit timebase with Xenon mftb carry-erratum re-read (matches XDK QPC @ 0x82229600).
    emit(ppc_mftb(9))
    emit(ppc_rotlwi_dot(10, 9, 0))
    branch_if(4, cr0_eq, "tb_ok")     # bne tb_ok
    emit(ppc_mftb(9))
    mark("tb_ok")

    # 7. Capture start_tb on the first eligible frame (non-zero sentinel).
    emit(ppc_ld(8, 11, OFF_STATE_START_TB))
    emit(ppc_cmpldi(6, 8, 0))
    branch_if(4, cr6_eq, "check_elapsed")  # bne cr6, check_elapsed

    emit(ppc_cmpldi(6, 9, 0))
    branch_if(4, cr6_eq, "store_start")    # bne cr6, store_start
    emit(ppc_li(9, 1))
    mark("store_start")
    emit(ppc_std(9, 11, OFF_STATE_START_TB))
    emit(ppc_blr())

    # 8. Compare unsigned 64-bit elapsed ticks against delay_ticks.
    mark("check_elapsed")
    emit(ppc_subf(8, 8, 9))                # r8 = r9 - r8 (elapsed)
    emit(ppc_lis(7, (delay_ticks >> 16) & 0xFFFF))
    emit(ppc_ori(7, 7, delay_ticks & 0xFFFF))
    emit(ppc_clrldi(7, 7, 32))             # zero-extend 32-bit unsigned to 64-bit
    emit(ppc_cmpld(6, 8, 7))
    emit(ppc_bclr(12, cr6_lt))             # bltlr cr6

    # 9. Countdown expired: latch cancelled=1 and launch dashboard.
    emit(ppc_li(10, 1))
    emit(ppc_stw(10, 11, OFF_STATE_CANCELLED))
    emit(ppc_mflr(12))
    emit(ppc_stw(12, 1, -8))
    emit(ppc_stwu(1, 1, -96))
    emit(ppc_lis(3, VA_DEFAULT_APP_STR >> 16))
    emit(ppc_addi(3, 3, VA_DEFAULT_APP_STR & 0xFFFF))
    emit(ppc_li(4, 0))
    bl_pc = VA_HELPER + len(words) * 4
    emit(ppc_bl(bl_pc, VA_XLAUNCH_NEW_IMAGE))
    emit(ppc_addi(1, 1, 96))
    emit(ppc_lwz(12, 1, -8))
    emit(ppc_mtlr(12))
    emit(ppc_lis(11, VA_STATE_BASE >> 16))
    emit(ppc_blr())

    # 10. Input detected: latch cancelled=1 and return to normal button handling.
    mark("cancel")
    emit(ppc_li(10, 1))
    emit(ppc_stw(10, 11, OFF_STATE_CANCELLED))
    emit(ppc_blr())

    for idx, bo, bi, target in fixups:
        rel_bytes = (labels[target] - idx) * 4
        words[idx] = ppc_bc(bo, bi, rel_bytes)

    code = b"".join(struct.pack(">I", w) for w in words)
    if VA_HELPER + len(code) > VA_HELPER_LIMIT:
        raise PatchError(f"helper ({len(code)} bytes) exceeds reserved cave")
    return code


# ---------------------------------------------------------------------------
# XEX2 parsing, verification, unpacking, and retail-encrypted repacking
# ---------------------------------------------------------------------------

def _sha1(data: bytes) -> bytes:
    return hashlib.sha1(data).digest()


def _parse_xex_header(data: bytes) -> dict:
    if len(data) < 0x2000:
        raise PatchError("XEX2 file is too short")
    magic, module_flags, pe_data_off, reserved, sec_info_off, opt_hdr_count = struct.unpack_from(
        ">4sIIIII", data, 0
    )
    if magic != XEX2_MAGIC:
        raise PatchError(f"bad XEX2 magic: {magic!r}")
    if pe_data_off > len(data) or sec_info_off + 0x184 > pe_data_off:
        raise PatchError("XEX2 header offsets out of bounds")

    opt_headers: dict[int, int] = {}
    for i in range(opt_hdr_count):
        key, val = struct.unpack_from(">II", data, 24 + i * 8)
        opt_headers[key] = val

    if OPT_FILE_FORMAT_INFO not in opt_headers:
        raise PatchError("missing XEX2 FileFormatInfo optional header")
    ffi_off = opt_headers[OPT_FILE_FORMAT_INFO]
    ffi_size, enc_type, comp_type = struct.unpack_from(">IHH", data, ffi_off)

    hdr_size, img_size = struct.unpack_from(">II", data, sec_info_off)
    load_addr = struct.unpack_from(">I", data, sec_info_off + 0x110)[0]
    image_digest = data[sec_info_off + 0x114 : sec_info_off + 0x128]
    aes_key_enc = data[sec_info_off + 0x150 : sec_info_off + 0x160]
    header_digest = data[sec_info_off + 0x164 : sec_info_off + 0x178]
    page_desc_count = struct.unpack_from(">I", data, sec_info_off + 0x180)[0]

    calc_header_digest = _sha1(data[sec_info_off + 0x17C : pe_data_off] + data[: sec_info_off + 8])
    if calc_header_digest != header_digest:
        raise PatchError("XEX2 header SHA-1 digest mismatch")

    return {
        "module_flags": module_flags,
        "pe_data_off": pe_data_off,
        "sec_info_off": sec_info_off,
        "opt_headers": opt_headers,
        "ffi_off": ffi_off,
        "ffi_size": ffi_size,
        "enc_type": enc_type,
        "comp_type": comp_type,
        "hdr_size": hdr_size,
        "img_size": img_size,
        "load_addr": load_addr,
        "image_digest": image_digest,
        "aes_key_enc": aes_key_enc,
        "header_digest": header_digest,
        "page_desc_count": page_desc_count,
    }


def _verify_page_hashes(xex_data: bytes, info: dict, pe_img: bytes) -> None:
    sec_off = info["sec_info_off"]
    pdc = info["page_desc_count"]
    expected = info["image_digest"]
    offset = 0
    for i in range(pdc):
        desc_off = sec_off + 0x184 + i * 24
        desc = xex_data[desc_off : desc_off + 24]
        val = struct.unpack_from(">I", desc, 0)[0]
        pages = val >> 4
        span = pages * PAGE_BYTES
        if offset + span > len(pe_img):
            raise PatchError(f"page descriptor {i} exceeds image size")
        calc = _sha1(pe_img[offset : offset + span] + desc)
        if calc != expected:
            raise PatchError(f"page descriptor {i} SHA-1 mismatch")
        expected = desc[4:24]
        offset += span
    if offset != len(pe_img):
        raise PatchError(f"page descriptors cover 0x{offset:x} bytes, image is 0x{len(pe_img):x}")
    if expected != bytes(20):
        raise PatchError("final page descriptor next-digest is non-zero")


def unpack_xex2_pe(xex_data: bytes) -> tuple[dict, bytes]:
    """Verify header/block/page hashes and return (header_info, pe_image)."""
    info = _parse_xex_header(xex_data)
    enc_type = info["enc_type"]
    comp_type = info["comp_type"]
    pe_data_off = info["pe_data_off"]
    ffi_off = info["ffi_off"]
    img_size = info["img_size"]
    payload = xex_data[pe_data_off:]

    if enc_type == ENC_NORMAL:
        session_key = _aes_ecb_decrypt(xex2_key, info["aes_key_enc"])
    elif enc_type == ENC_NONE:
        session_key = None
    else:
        raise PatchError(f"unsupported XEX2 encryption type: {enc_type}")

    if comp_type == COMP_NORMAL:
        if session_key is not None:
            dec_payload = _aes_cbc_crypt(session_key, payload, decrypt=True)
        else:
            dec_payload = payload
        win_size, cur_blk_size = struct.unpack_from(">II", xex_data, ffi_off + 8)
        cur_blk_hash = xex_data[ffi_off + 16 : ffi_off + 36]
        p = 0
        chunks: list[bytes] = []
        blk_idx = 0
        while cur_blk_size:
            if p + cur_blk_size > len(dec_payload):
                raise PatchError(f"compressed block {blk_idx} exceeds payload")
            blk = dec_payload[p : p + cur_blk_size]
            if _sha1(blk) != cur_blk_hash:
                raise PatchError(f"compressed block {blk_idx} SHA-1 mismatch")
            next_blk_size = struct.unpack_from(">I", blk, 0)[0]
            next_blk_hash = blk[4:24]
            q = 24
            while True:
                if q + 2 > len(blk):
                    raise PatchError(f"truncated LZX chunk header in block {blk_idx}")
                chunk_sz = struct.unpack_from(">H", blk, q)[0]
                q += 2
                if chunk_sz == 0:
                    break
                if q + chunk_sz > len(blk):
                    raise PatchError(f"truncated LZX chunk data in block {blk_idx}")
                chunks.append(blk[q : q + chunk_sz])
                q += chunk_sz
            p += cur_blk_size
            cur_blk_size = next_blk_size
            cur_blk_hash = next_blk_hash
            blk_idx += 1
        pe_img = lzx_decompress(b"".join(chunks), img_size, win_size)
    elif comp_type == COMP_BASIC:
        nblocks = (info["ffi_size"] - 8) // 8
        out = bytearray(img_size)
        p = 0
        d = 0
        if session_key is not None:
            # In XEX2 basic compression with AES-CBC, CBC state chains across all data blocks.
            total_data = sum(
                struct.unpack_from(">I", xex_data, ffi_off + 8 + i * 8)[0] for i in range(nblocks)
            )
            if total_data > len(payload):
                raise PatchError("basic-compressed payload truncated")
            dec_stream = _aes_cbc_crypt(session_key, payload[:total_data], decrypt=True)
        else:
            dec_stream = payload
        for i in range(nblocks):
            data_sz, zero_sz = struct.unpack_from(">II", xex_data, ffi_off + 8 + i * 8)
            if d + data_sz + zero_sz > img_size:
                raise PatchError(f"basic block {i} overflows image size")
            out[d : d + data_sz] = dec_stream[p : p + data_sz]
            p += data_sz
            d += data_sz + zero_sz
        pe_img = bytes(out)
    else:
        raise PatchError(f"unsupported XEX2 compression type: {comp_type}")

    if pe_img[:4] != b"MZ\x90\x00":
        raise PatchError("unpacked image does not begin with MZ header")
    _verify_page_hashes(xex_data, info, pe_img)
    return info, pe_img


def repack_xex2_basic(orig_xex: bytes, info: dict, pe_img: bytes) -> bytes:
    """Repack a patched PE image into a retail-encrypted basic-compressed XEX2."""
    if len(pe_img) != info["img_size"]:
        raise PatchError(f"PE image size 0x{len(pe_img):x} != expected 0x{info['img_size']:x}")

    pe_data_off = info["pe_data_off"]
    sec_off = info["sec_info_off"]
    ffi_off = info["ffi_off"]
    pdc = info["page_desc_count"]

    header = bytearray(orig_xex[:pe_data_off])

    # Replace FileFormatInfo in-place: basic compression (16 bytes <= original 36 bytes), retail AES.
    old_ffi_size = info["ffi_size"]
    if old_ffi_size < 16:
        raise PatchError("FileFormatInfo slot too small for basic compression descriptor")
    header[ffi_off : ffi_off + old_ffi_size] = bytes(old_ffi_size)
    struct.pack_into(">IHHII", header, ffi_off, 16, ENC_NORMAL, COMP_BASIC, len(pe_img), 0)

    # Recompute the chained SHA-1 page descriptors (reverse order: last -> first).
    page_entries: list[tuple[int, int]] = []
    offset = 0
    for i in range(pdc):
        val = struct.unpack_from(">I", header, sec_off + 0x184 + i * 24)[0]
        span = (val >> 4) * PAGE_BYTES
        page_entries.append((val, offset, span))
        offset += span
    if offset != len(pe_img):
        raise PatchError("page descriptor coverage mismatch during repack")

    next_digest = bytes(20)
    for i in reversed(range(pdc)):
        val, off, span = page_entries[i]
        desc = struct.pack(">I", val) + next_digest
        desc_off = sec_off + 0x184 + i * 24
        header[desc_off : desc_off + 24] = desc
        next_digest = _sha1(pe_img[off : off + span] + desc)
    header[sec_off + 0x114 : sec_off + 0x128] = next_digest

    # Recompute XEX2 header SHA-1 digest.
    header_digest = _sha1(bytes(header[sec_off + 0x17C : pe_data_off]) + bytes(header[: sec_off + 8]))
    header[sec_off + 0x164 : sec_off + 0x178] = header_digest

    # Encrypt payload with the exact same retail session key (AES-128-CBC, IV = 0).
    session_key = _aes_ecb_decrypt(xex2_key, info["aes_key_enc"])
    enc_payload = _aes_cbc_crypt(session_key, pe_img, decrypt=False)
    return bytes(header) + enc_payload


# ---------------------------------------------------------------------------
# Patching and verification of XeUnshackle BETA v1.03
# ---------------------------------------------------------------------------

def _update_pe_section_sizes(pe: bytearray, helper_end_va: int) -> None:
    """Bump .text and .data VirtualSize/SizeOfRawData to cover the caves cleanly."""
    lfanew = struct.unpack_from("<I", pe, 0x3C)[0]
    if pe[lfanew : lfanew + 4] != b"PE\0\0":
        raise PatchError("invalid PE signature")
    nsec = struct.unpack_from("<H", pe, lfanew + 6)[0]
    opt_sz = struct.unpack_from("<H", pe, lfanew + 20)[0]
    sec_off = lfanew + 24 + opt_sz

    text_found = False
    data_found = False
    for i in range(nsec):
        off = sec_off + i * 40
        name = bytes(pe[off : off + 8]).rstrip(b"\0")
        vsize, vaddr, rsz = struct.unpack_from("<III", pe, off + 8)
        if name == b".text":
            need = helper_end_va - (IMAGE_BASE + vaddr)
            if need > vsize:
                new_vsize = (need + 0x1F) & ~0x1F
                new_rsz = max(rsz, (new_vsize + 0x1FF) & ~0x1FF)
                struct.pack_into("<I", pe, off + 8, new_vsize)
                struct.pack_into("<I", pe, off + 16, new_rsz)
            text_found = True
        elif name == b".data":
            need = (VA_STATE_BASE + OFF_STATE_CANCELLED + 8) - (IMAGE_BASE + vaddr)
            if need > vsize:
                struct.pack_into("<I", pe, off + 8, (need + 0xF) & ~0xF)
            data_found = True
    if not (text_found and data_found):
        raise PatchError("missing .text or .data PE section")


def patch_xeunshackle_bytes(
    upstream_xex: bytes,
    delay_ms: int = DEFAULT_DELAY_MS,
    skip_video: bool = True,
) -> bytes:
    """Patch pinned upstream XeUnshackle BETA v1.03 bytes and return verified XEX2."""
    digest = hashlib.sha256(upstream_xex).hexdigest()
    if len(upstream_xex) != UPSTREAM_SIZE or digest != UPSTREAM_SHA256:
        raise PatchError(
            f"input does not match pinned {UPSTREAM_NAME} "
            f"(expected {UPSTREAM_SIZE} bytes / sha256 {UPSTREAM_SHA256}, "
            f"got {len(upstream_xex)} bytes / sha256 {digest})"
        )

    info, pe_bytes = unpack_xex2_pe(upstream_xex)
    if info["load_addr"] != IMAGE_BASE or info["img_size"] != IMAGE_SIZE or info["page_desc_count"] != PAGE_DESC_COUNT:
        raise PatchError("unexpected XeUnshackle XEX2 image geometry")

    pe = bytearray(pe_bytes)
    off_hook = VA_UPDATE_HOOK - IMAGE_BASE
    off_video = VA_SKIP_VIDEO_INST - IMAGE_BASE
    off_helper = VA_HELPER - IMAGE_BASE
    off_state = (VA_STATE_BASE + OFF_STATE_START_TB) - IMAGE_BASE

    if bytes(pe[off_hook : off_hook + len(EXPECTED_UPDATE_SITE)]) != EXPECTED_UPDATE_SITE:
        raise PatchError("XeUnshackle::Update() instruction signature mismatch")
    if bytes(pe[off_video : off_video + len(EXPECTED_VIDEO_SITE)]) != EXPECTED_VIDEO_SITE:
        raise PatchError("XeUnshackle main() video-flag signature mismatch")
    if pe[VA_DEFAULT_APP_STR - IMAGE_BASE] != 0:
        raise PatchError("XLAUNCH_KEYWORD_DEFAULT_APP string is not empty")

    helper = assemble_autoexit_helper(delay_ms=delay_ms)
    if any(pe[off_helper : off_helper + len(helper)]):
        raise PatchError(".text helper cave is not zero-initialized")
    if any(pe[off_state : off_state + 16]):
        raise PatchError(".data state cave is not zero-initialized")

    # Apply the patches cleanly.
    pe[off_helper : off_helper + len(helper)] = helper
    struct.pack_into(">I", pe, off_hook, ppc_bl(VA_UPDATE_HOOK, VA_HELPER))
    if skip_video:
        struct.pack_into(">I", pe, off_video, ppc_li(9, 0))
    _update_pe_section_sizes(pe, VA_HELPER + len(helper))

    patched_xex = repack_xex2_basic(upstream_xex, info, bytes(pe))

    # Self-verify the generated XEX2 end-to-end before returning.
    report = inspect_xeunshackle_bytes(patched_xex)
    if report["kind"] != "openpak-autoexit":
        raise PatchError("self-verification failed: output not recognized as patched")
    if report["delay_ms"] != delay_ms or report["skip_video"] != skip_video:
        raise PatchError("self-verification failed: decoded parameters mismatch")
    return patched_xex


def inspect_xeunshackle_bytes(xex_data: bytes) -> dict:
    """Inspect and cryptographically verify a stock or patched XeUnshackle v1.03 XEX2."""
    sha256 = hashlib.sha256(xex_data).hexdigest()
    info, pe = unpack_xex2_pe(xex_data)

    off_hook = VA_UPDATE_HOOK - IMAGE_BASE
    off_video = VA_SKIP_VIDEO_INST - IMAGE_BASE
    off_helper = VA_HELPER - IMAGE_BASE

    hook_word = struct.unpack_from(">I", pe, off_hook)[0]
    video_word = struct.unpack_from(">I", pe, off_video)[0]

    result = {
        "sha256": sha256,
        "bytes": len(xex_data),
        "encryption": info["enc_type"],
        "compression": info["comp_type"],
        "pages_verified": info["page_desc_count"],
        "header_digest_ok": True,
        "kind": "unknown",
        "delay_ms": None,
        "skip_video": None,
    }

    if (
        len(xex_data) == UPSTREAM_SIZE
        and sha256 == UPSTREAM_SHA256
        and bytes(pe[off_hook : off_hook + len(EXPECTED_UPDATE_SITE)]) == EXPECTED_UPDATE_SITE
        and bytes(pe[off_video : off_video + len(EXPECTED_VIDEO_SITE)]) == EXPECTED_VIDEO_SITE
    ):
        result["kind"] = "upstream-v1.03"
        result["skip_video"] = False
        return result

    expected_bl = ppc_bl(VA_UPDATE_HOOK, VA_HELPER)
    if (
        hook_word == expected_bl
        and bytes(pe[off_hook + 4 : off_hook + len(EXPECTED_UPDATE_SITE)]) == EXPECTED_UPDATE_SITE[4:]
        and bytes(pe[off_video + 4 : off_video + len(EXPECTED_VIDEO_SITE)]) == EXPECTED_VIDEO_SITE[4:]
        and video_word in (ppc_li(9, 0), ppc_li(9, 1))
    ):
        # Extract delay_ticks from the helper's lis r7 / ori r7 pair and compare exact helper bytes.
        probe_helper = assemble_autoexit_helper(DEFAULT_DELAY_MS)
        actual_helper = pe[off_helper : off_helper + len(probe_helper)]
        # Locate lis r7 / ori r7 words inside the helper.
        lis_r7_prefix = (15 << 26) | (7 << 21)
        ori_r7_prefix = (24 << 26) | (7 << 21) | (7 << 16)
        found_ticks = None
        for i in range(0, len(actual_helper) - 4, 4):
            w0, w1 = struct.unpack_from(">II", actual_helper, i)
            if (w0 & 0xFFFF0000) == lis_r7_prefix and (w1 & 0xFFFF0000) == ori_r7_prefix:
                found_ticks = ((w0 & 0xFFFF) << 16) | (w1 & 0xFFFF)
                break
        if found_ticks is not None and found_ticks % TICKS_PER_MS == 0:
            delay_ms = found_ticks // TICKS_PER_MS
            if MIN_DELAY_MS <= delay_ms <= MAX_DELAY_MS:
                expected_helper = assemble_autoexit_helper(delay_ms)
                if actual_helper == expected_helper:
                    result["kind"] = "openpak-autoexit"
                    result["delay_ms"] = delay_ms
                    result["skip_video"] = video_word == ppc_li(9, 0)
    return result


def write_atomic(target: Path, data: bytes) -> None:
    target.parent.mkdir(parents=True, exist_ok=True)
    fd, name = tempfile.mkstemp(prefix=target.name + ".", dir=target.parent)
    tmp = Path(name)
    try:
        with os.fdopen(fd, "wb") as stream:
            stream.write(data)
            stream.flush()
            os.fsync(stream.fileno())
        os.replace(tmp, target)
    finally:
        if tmp.exists():
            tmp.unlink()


def _cmd_build(args: argparse.Namespace) -> int:
    src: Path = args.input
    if src.is_symlink() or not src.is_file():
        raise PatchError(f"input is not a regular file: {src}")
    patched = patch_xeunshackle_bytes(
        src.read_bytes(),
        delay_ms=args.delay_ms,
        skip_video=not args.keep_video,
        retail_key=resolve_xex2_retail_key(args.xex2_key),
    )
    write_atomic(args.out, patched)
    digest = hashlib.sha256(patched).hexdigest()
    print(
        f"built {args.out} ({len(patched)} bytes, sha256 {digest}, "
        f"delay_ms={args.delay_ms}, skip_video={not args.keep_video})"
    )
    return 0


def _cmd_verify(args: argparse.Namespace) -> int:
    path: Path = args.xex
    if path.is_symlink() or not path.is_file():
        raise PatchError(f"target is not a regular file: {path}")
    report = inspect_xeunshackle_bytes(path.read_bytes(), retail_key=resolve_xex2_retail_key(args.xex2_key))
    if report["kind"] != "openpak-autoexit":
        raise PatchError(f"expected openpak-autoexit XEX2, got kind={report['kind']!r}")
    if args.expect_delay_ms is not None and report["delay_ms"] != args.expect_delay_ms:
        raise PatchError(f"delay_ms is {report['delay_ms']}, expected {args.expect_delay_ms}")
    if args.expect_skip_video is not None and report["skip_video"] != args.expect_skip_video:
        raise PatchError(f"skip_video is {report['skip_video']}, expected {args.expect_skip_video}")
    print(
        f"verified {path}: kind={report['kind']} delay_ms={report['delay_ms']} "
        f"skip_video={report['skip_video']} pages={report['pages_verified']} "
        f"sha256={report['sha256']}"
    )
    return 0


def _cmd_inspect(args: argparse.Namespace) -> int:
    path: Path = args.xex
    if path.is_symlink() or not path.is_file():
        raise PatchError(f"target is not a regular file: {path}")
    report = inspect_xeunshackle_bytes(path.read_bytes(), retail_key=resolve_xex2_retail_key(args.xex2_key))
    for key in ("kind", "bytes", "sha256", "encryption", "compression", "pages_verified", "delay_ms", "skip_video"):
        print(f"{key}: {report[key]}")
    return 0


def make_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(prog="xeunshackle_patch.py", description=__doc__.splitlines()[0])
    sub = parser.add_subparsers(dest="command", required=True)

    build = sub.add_parser("build", help="patch pinned XeUnshackle v1.03 default.xex to auto-exit")
    build.add_argument("--in", dest="input", required=True, type=Path, help="pinned upstream default.xex")
    build.add_argument("--out", required=True, type=Path, help="output patched XEX2 path")
    build.add_argument("--delay-ms", type=int, default=DEFAULT_DELAY_MS, help="auto-exit delay in ms (default: 2000)")
    build.add_argument("--keep-video", action="store_true", help="keep the chain-break intro video")
    build.add_argument("--xex2-key", help="16-byte XEX2 retail key hex (or set XEX2_RETAIL_KEY)")
    build.set_defaults(func=_cmd_build)

    verify = sub.add_parser("verify", help="verify a patched auto-exit XeUnshackle XEX2")
    verify.add_argument("xex", type=Path)
    verify.add_argument("--expect-delay-ms", type=int)
    verify.add_argument("--expect-skip-video", action=argparse.BooleanOptionalAction, default=None)
    verify.add_argument("--xex2-key", help="16-byte XEX2 retail key hex (or set XEX2_RETAIL_KEY)")
    verify.set_defaults(func=_cmd_verify)

    inspect = sub.add_parser("inspect", help="inspect and verify any stock or patched XeUnshackle v1.03 XEX2")
    inspect.add_argument("xex", type=Path)
    inspect.add_argument("--xex2-key", help="16-byte XEX2 retail key hex (or set XEX2_RETAIL_KEY)")
    inspect.set_defaults(func=_cmd_inspect)
    return parser


def main(argv=None) -> int:
    args = make_parser().parse_args(argv)
    try:
        return args.func(args)
    except PatchError as exc:
        print(f"xeunshackle_patch: error: {exc}", file=sys.stderr)
        return 2
    except OSError as exc:
        print(f"xeunshackle_patch: error: {exc}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
