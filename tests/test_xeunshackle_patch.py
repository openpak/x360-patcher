"""Verify XeUnshackle auto-exit PowerPC helper, behavioral simulation, and XEX2 patching."""
from __future__ import annotations

import os
import shutil
import struct
import subprocess
import sys
import unittest
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

import xeunshackle_patch as xp

MASK64 = (1 << 64) - 1
MASK32 = (1 << 32) - 1


def _s16(v: int) -> int:
    return v - 0x10000 if v & 0x8000 else v


def _s32(v: int) -> int:
    v &= MASK32
    return v - 0x100000000 if v & 0x80000000 else v


def _s64(v: int) -> int:
    v &= MASK64
    return v - (1 << 64) if v & (1 << 63) else v


class XenonPpcSimulator:
    """Minimal exact PPC64/Xenon (32-bit effective address, 64-bit GPR) interpreter."""

    def __init__(self, code: bytes, base_va: int):
        self.code = code
        self.base_va = base_va
        self.gpr = [0] * 32
        self.cr = [0] * 32  # 32 CR bits (crF*4 + {0:LT, 1:GT, 2:EQ, 3:SO})
        self.lr = 0
        self.mem: dict[int, int] = {}  # byte-addressed 32-bit EA -> byte
        self.tb_queue: list[int] = [1000]
        self.mftb_calls = 0
        self.launches: list[tuple[int, int]] = []

    def write_u8(self, ea: int, val: int) -> None:
        self.mem[ea & MASK32] = val & 0xFF

    def write_u16(self, ea: int, val: int) -> None:
        ea &= MASK32
        self.mem[ea] = (val >> 8) & 0xFF
        self.mem[(ea + 1) & MASK32] = val & 0xFF

    def write_u32(self, ea: int, val: int) -> None:
        for i in range(4):
            self.mem[(ea + i) & MASK32] = (val >> (24 - 8 * i)) & 0xFF

    def write_u64(self, ea: int, val: int) -> None:
        for i in range(8):
            self.mem[(ea + i) & MASK32] = (val >> (56 - 8 * i)) & 0xFF

    def read_u8(self, ea: int) -> int:
        return self.mem.get(ea & MASK32, 0)

    def read_u16(self, ea: int) -> int:
        return (self.read_u8(ea) << 8) | self.read_u8(ea + 1)

    def read_u32(self, ea: int) -> int:
        val = 0
        for i in range(4):
            val = (val << 8) | self.read_u8(ea + i)
        return val

    def read_u64(self, ea: int) -> int:
        val = 0
        for i in range(8):
            val = (val << 8) | self.read_u8(ea + i)
        return val

    def _set_cr_cmp(self, crf: int, a: int, b: int) -> None:
        base = crf * 4
        self.cr[base + 0] = 1 if a < b else 0
        self.cr[base + 1] = 1 if a > b else 0
        self.cr[base + 2] = 1 if a == b else 0
        self.cr[base + 3] = 0

    def _cond_ok(self, bo: int, bi: int) -> bool:
        if bo == 20:
            return True
        if bo == 12:
            return self.cr[bi] == 1
        if bo == 4:
            return self.cr[bi] == 0
        raise AssertionError(f"unsupported BO={bo}")

    def run_helper(self, this_ea: int, gamepad_ea: int, stack_ea: int = 0x70010000) -> None:
        sentinel_lr = 0x820D1ED0
        self.lr = sentinel_lr
        self.gpr[1] = stack_ea
        self.gpr[29] = gamepad_ea
        self.gpr[31] = this_ea
        # Put recognizable sentinels in callee-saved regs r14..r28, r30
        for reg in list(range(14, 29)) + [30]:
            self.gpr[reg] = 0xCAFE0000 + reg

        pc = self.base_va
        steps = 0
        while pc != sentinel_lr:
            steps += 1
            if steps > 500:
                raise AssertionError("helper exceeded 500 instructions")
            off = pc - self.base_va
            if not (0 <= off <= len(self.code) - 4):
                raise AssertionError(f"PC out of helper bounds: 0x{pc:08x}")
            word = struct.unpack_from(">I", self.code, off)[0]
            op = word >> 26
            next_pc = pc + 4

            if op == 14:  # addi / li
                rt = (word >> 21) & 31
                ra = (word >> 16) & 31
                simm = _s16(word & 0xFFFF)
                base_val = 0 if ra == 0 else self.gpr[ra]
                self.gpr[rt] = (base_val + simm) & MASK64
            elif op == 15:  # addis / lis
                rt = (word >> 21) & 31
                ra = (word >> 16) & 31
                simm = _s16(word & 0xFFFF) << 16
                base_val = 0 if ra == 0 else self.gpr[ra]
                self.gpr[rt] = (base_val + simm) & MASK64
            elif op == 24:  # ori
                rs = (word >> 21) & 31
                ra = (word >> 16) & 31
                self.gpr[ra] = (self.gpr[rs] | (word & 0xFFFF)) & MASK64
            elif op == 32:  # lwz
                rt = (word >> 21) & 31
                ra = (word >> 16) & 31
                ea = ((0 if ra == 0 else self.gpr[ra]) + _s16(word & 0xFFFF)) & MASK32
                self.gpr[rt] = self.read_u32(ea)
            elif op == 34:  # lbz
                rt = (word >> 21) & 31
                ra = (word >> 16) & 31
                ea = ((0 if ra == 0 else self.gpr[ra]) + _s16(word & 0xFFFF)) & MASK32
                self.gpr[rt] = self.read_u8(ea)
            elif op == 40:  # lhz
                rt = (word >> 21) & 31
                ra = (word >> 16) & 31
                ea = ((0 if ra == 0 else self.gpr[ra]) + _s16(word & 0xFFFF)) & MASK32
                self.gpr[rt] = self.read_u16(ea)
            elif op == 36:  # stw
                rs = (word >> 21) & 31
                ra = (word >> 16) & 31
                ea = ((0 if ra == 0 else self.gpr[ra]) + _s16(word & 0xFFFF)) & MASK32
                self.write_u32(ea, self.gpr[rs] & MASK32)
            elif op == 37:  # stwu
                rs = (word >> 21) & 31
                ra = (word >> 16) & 31
                ea = (self.gpr[ra] + _s16(word & 0xFFFF)) & MASK32
                self.write_u32(ea, self.gpr[rs] & MASK32)
                self.gpr[ra] = ea
            elif op == 58:  # ld
                rt = (word >> 21) & 31
                ra = (word >> 16) & 31
                ea = ((0 if ra == 0 else self.gpr[ra]) + _s16(word & 0xFFFC)) & MASK32
                self.gpr[rt] = self.read_u64(ea)
            elif op == 62:  # std
                rs = (word >> 21) & 31
                ra = (word >> 16) & 31
                ea = ((0 if ra == 0 else self.gpr[ra]) + _s16(word & 0xFFFC)) & MASK32
                self.write_u64(ea, self.gpr[rs])
            elif op == 10:  # cmpli
                crf = (word >> 23) & 7
                lbit = (word >> 21) & 1
                ra = (word >> 16) & 31
                uimm = word & 0xFFFF
                lhs = self.gpr[ra] if lbit else (self.gpr[ra] & MASK32)
                self._set_cr_cmp(crf, lhs, uimm)
            elif op == 11:  # cmpi
                crf = (word >> 23) & 7
                lbit = (word >> 21) & 1
                ra = (word >> 16) & 31
                simm = _s16(word & 0xFFFF)
                lhs = _s64(self.gpr[ra]) if lbit else _s32(self.gpr[ra])
                self._set_cr_cmp(crf, lhs, simm)
            elif op == 16:  # bc
                bo = (word >> 21) & 31
                bi = (word >> 16) & 31
                bd = _s16(word & 0xFFFC)
                if self._cond_ok(bo, bi):
                    next_pc = (pc + bd) & MASK32
            elif op == 18:  # b / bl
                li = word & 0x03FFFFFC
                if li & 0x02000000:
                    li -= 0x04000000
                target = (pc + li) & MASK32
                if word & 1:
                    self.lr = next_pc
                if target == xp.VA_XLAUNCH_NEW_IMAGE:
                    self.launches.append((self.gpr[3] & MASK32, self.gpr[4] & MASK32))
                    # Clobber volatile regs as ABI permits; simulate hypothetical return.
                    for r in (3, 4, 5, 6, 7, 8, 9, 10, 11, 12):
                        self.gpr[r] = 0xDEADBEEF
                    next_pc = self.lr
                else:
                    next_pc = target
            elif op == 19:  # bclr
                bo = (word >> 21) & 31
                bi = (word >> 16) & 31
                xo = (word >> 1) & 0x3FF
                assert xo == 16, f"unexpected op 19 xo={xo}"
                if self._cond_ok(bo, bi):
                    next_pc = self.lr
            elif op == 21:  # rlwinm. (rotlwi. rA, rS, 0)
                rs = (word >> 21) & 31
                ra = (word >> 16) & 31
                sh = (word >> 11) & 31
                mb = (word >> 6) & 31
                me = (word >> 1) & 31
                assert (sh, mb, me) == (0, 0, 31)
                val = self.gpr[rs] & MASK32
                self.gpr[ra] = val
                if word & 1:
                    self._set_cr_cmp(0, _s32(val), 0)
            elif op == 30:  # rldicl (clrldi rA, rS, 32)
                rs = (word >> 21) & 31
                ra = (word >> 16) & 31
                sh = ((word >> 11) & 31) | (((word >> 1) & 1) << 5)
                mb = ((word >> 6) & 31) | (((word >> 5) & 1) << 5)
                assert (sh, mb) == (0, 32)
                self.gpr[ra] = self.gpr[rs] & MASK32
            elif op == 31:
                xo = (word >> 1) & 0x3FF
                if xo == 444:  # or / or.
                    rs = (word >> 21) & 31
                    ra = (word >> 16) & 31
                    rb = (word >> 11) & 31
                    val = (self.gpr[rs] | self.gpr[rb]) & MASK64
                    self.gpr[ra] = val
                    if word & 1:
                        self._set_cr_cmp(0, _s32(val), 0)
                elif xo == 40:  # subf
                    rt = (word >> 21) & 31
                    ra = (word >> 16) & 31
                    rb = (word >> 11) & 31
                    self.gpr[rt] = (self.gpr[rb] - self.gpr[ra]) & MASK64
                elif xo == 32:  # cmpl
                    crf = (word >> 23) & 7
                    lbit = (word >> 21) & 1
                    ra = (word >> 16) & 31
                    rb = (word >> 11) & 31
                    lhs = self.gpr[ra] if lbit else (self.gpr[ra] & MASK32)
                    rhs = self.gpr[rb] if lbit else (self.gpr[rb] & MASK32)
                    self._set_cr_cmp(crf, lhs, rhs)
                elif xo == 371:  # mftb
                    rt = (word >> 21) & 31
                    self.mftb_calls += 1
                    val = self.tb_queue.pop(0) if len(self.tb_queue) > 1 else self.tb_queue[0]
                    self.gpr[rt] = val & MASK64
                elif xo == 339:  # mflr
                    rt = (word >> 21) & 31
                    self.gpr[rt] = self.lr
                elif xo == 467:  # mtlr
                    rs = (word >> 21) & 31
                    self.lr = self.gpr[rs] & MASK32
                else:
                    raise AssertionError(f"unsupported op 31 xo={xo} at 0x{pc:08x}")
            else:
                raise AssertionError(f"unsupported opcode {op} (0x{word:08x}) at 0x{pc:08x}")
            pc = next_pc

        # Every return MUST restore r11 == 0x82490000, stack pointer, and callee-saved regs.
        assert (self.gpr[11] & MASK32) == xp.VA_STATE_BASE, f"r11=0x{self.gpr[11]:x}"
        assert (self.gpr[1] & MASK32) == stack_ea, f"r1 drifted: 0x{self.gpr[1]:x}"
        assert (self.gpr[29] & MASK32) == gamepad_ea
        assert (self.gpr[31] & MASK32) == this_ea
        for reg in list(range(14, 29)) + [30]:
            assert self.gpr[reg] == 0xCAFE0000 + reg


class XeUnshacklePatchTests(unittest.TestCase):
    THIS_EA = 0x70020000
    PAD_EA = 0x70021000

    def _make_sim(self, delay_ms: int = 2000, dl_loaded: int = 1) -> XenonPpcSimulator:
        code = xp.assemble_autoexit_helper(delay_ms)
        sim = XenonPpcSimulator(code, xp.VA_HELPER)
        sim.write_u32(xp.VA_STATE_BASE + xp.OFF_DL_LOADED, dl_loaded)
        sim.write_u32(xp.VA_STATE_BASE + xp.OFF_DISABLE_BUTTONS, 0)
        sim.write_u32(self.THIS_EA + 4, 0)  # m_xmvPlayer == NULL
        return sim

    def test_delay_bounds_validation(self):
        with self.assertRaises(xp.PatchError):
            xp.assemble_autoexit_helper(0)
        with self.assertRaises(xp.PatchError):
            xp.assemble_autoexit_helper(499)
        with self.assertRaises(xp.PatchError):
            xp.assemble_autoexit_helper(60001)

    def test_disassembly_matches_expected_ppc64_instructions(self):
        objdump = Path.home() / "xsdk-gcc" / "bin" / "powerpc-xsdk-elf-objdump"
        if not objdump.is_file():
            self.skipTest("powerpc-xsdk-elf-objdump not installed")
        tmp_dir = ROOT / "build" / "tmp"
        tmp_dir.mkdir(parents=True, exist_ok=True)
        bin_path = tmp_dir / "helper-disasm-test.bin"
        try:
            bin_path.write_bytes(xp.assemble_autoexit_helper(2000))
            out = subprocess.check_output(
                [
                    str(objdump),
                    "-D",
                    "-b",
                    "binary",
                    "-m",
                    "powerpc:common64",
                    "-EB",
                    f"--adjust-vma=0x{xp.VA_HELPER:08x}",
                    str(bin_path),
                ],
                text=True,
            )
            self.assertNotIn(".long", out)
            for snippet in (
                "lis     r11,-32183",
                "lwz     r10,3084(r11)",
                "lwz     r10,3096(r11)",
                "lhz     r9,0(r29)",
                "lhz     r10,40(r29)",
                "mftb    r9",
                "rotlwi. r10,r9,0",
                "clrldi  r7,r7,32",
                "cmpld   cr6,r8,r7",
                "bl      0x82229530",
            ):
                self.assertIn(snippet, out)
        finally:
            bin_path.unlink(missing_ok=True)

    def test_sim_auto_exits_after_delay(self):
        sim = self._make_sim(delay_ms=2000)
        ticks = 2000 * xp.TICKS_PER_MS

        # Frame 1: records start_tb, does not launch.
        sim.tb_queue = [12345]
        sim.run_helper(self.THIS_EA, self.PAD_EA)
        self.assertEqual(sim.launches, [])
        self.assertEqual(sim.read_u64(xp.VA_STATE_BASE + xp.OFF_STATE_START_TB), 12345)

        # Just before 2.0 s: still waiting.
        sim.tb_queue = [12345 + ticks - 1]
        sim.run_helper(self.THIS_EA, self.PAD_EA)
        self.assertEqual(sim.launches, [])

        # At 2.0 s: calls XLaunchNewImage(XLAUNCH_KEYWORD_DEFAULT_APP, 0) and latches cancelled.
        sim.tb_queue = [12345 + ticks]
        sim.run_helper(self.THIS_EA, self.PAD_EA)
        self.assertEqual(sim.launches, [(xp.VA_DEFAULT_APP_STR, 0)])
        self.assertEqual(sim.read_u32(xp.VA_STATE_BASE + xp.OFF_STATE_CANCELLED), 1)

        # Subsequent frame does not re-enter XLaunchNewImage.
        sim.tb_queue = [12345 + 2 * ticks]
        sim.run_helper(self.THIS_EA, self.PAD_EA)
        self.assertEqual(len(sim.launches), 1)

    def test_sim_held_button_or_trigger_cancels_permanently(self):
        cases = [
            ("wButtons", lambda s: s.write_u16(self.PAD_EA + 0, 0x1000)),         # A held
            ("wPressedButtons", lambda s: s.write_u16(self.PAD_EA + 40, 0x8000)), # Y pressed
            ("bLeftTrigger", lambda s: s.write_u8(self.PAD_EA + 2, 30)),
            ("bRightTrigger", lambda s: s.write_u8(self.PAD_EA + 3, 255)),
        ]
        for label, apply_input in cases:
            with self.subTest(input=label):
                sim = self._make_sim(delay_ms=2000)
                sim.tb_queue = [5000]
                sim.run_helper(self.THIS_EA, self.PAD_EA)
                apply_input(sim)
                sim.tb_queue = [5000 + 50_000_000]
                sim.run_helper(self.THIS_EA, self.PAD_EA)
                self.assertEqual(sim.read_u32(xp.VA_STATE_BASE + xp.OFF_STATE_CANCELLED), 1)
                self.assertEqual(sim.launches, [])
                # Release all inputs and advance well past 2 s: must stay cancelled!
                sim.write_u16(self.PAD_EA + 0, 0)
                sim.write_u16(self.PAD_EA + 40, 0)
                sim.write_u8(self.PAD_EA + 2, 0)
                sim.write_u8(self.PAD_EA + 3, 0)
                sim.tb_queue = [5000 + 500_000_000]
                sim.run_helper(self.THIS_EA, self.PAD_EA)
                self.assertEqual(sim.launches, [])

    def test_sim_trigger_below_threshold_does_not_cancel(self):
        sim = self._make_sim(delay_ms=2000)
        sim.write_u8(self.PAD_EA + 2, xp.TRIGGER_THRESHOLD - 1)
        sim.write_u8(self.PAD_EA + 3, xp.TRIGGER_THRESHOLD - 1)
        sim.tb_queue = [1000]
        sim.run_helper(self.THIS_EA, self.PAD_EA)
        sim.tb_queue = [1000 + 2000 * xp.TICKS_PER_MS]
        sim.run_helper(self.THIS_EA, self.PAD_EA)
        self.assertEqual(sim.launches, [(xp.VA_DEFAULT_APP_STR, 0)])

    def test_sim_stays_on_screen_when_video_or_dl_failed_or_buttons_disabled(self):
        # Video playing
        sim = self._make_sim(delay_ms=2000)
        sim.write_u32(self.THIS_EA + 4, 0x83001000)
        sim.tb_queue = [1000]
        sim.run_helper(self.THIS_EA, self.PAD_EA)
        self.assertEqual(sim.read_u64(xp.VA_STATE_BASE + xp.OFF_STATE_START_TB), 0)
        self.assertEqual(sim.launches, [])

        # DashLaunch failed to load
        sim = self._make_sim(delay_ms=2000, dl_loaded=0)
        sim.tb_queue = [1000]
        sim.run_helper(self.THIS_EA, self.PAD_EA)
        sim.tb_queue = [1000 + 500_000_000]
        sim.run_helper(self.THIS_EA, self.PAD_EA)
        self.assertEqual(sim.launches, [])

        # DisableButtons != 0 (saving/dumping in progress)
        sim = self._make_sim(delay_ms=2000)
        sim.write_u32(xp.VA_STATE_BASE + xp.OFF_DISABLE_BUTTONS, 1)
        sim.tb_queue = [1000]
        sim.run_helper(self.THIS_EA, self.PAD_EA)
        self.assertEqual(sim.read_u64(xp.VA_STATE_BASE + xp.OFF_STATE_START_TB), 0)
        self.assertEqual(sim.launches, [])

    def test_sim_mftb_erratum_zero_sentinel_wraparound_and_large_delay(self):
        # 50000 ms -> 2,500,000,000 ticks = 0x9502F900 (bit 31 set: tests clrldi zero-extend!)
        sim = self._make_sim(delay_ms=50_000)
        ticks = 50_000 * xp.TICKS_PER_MS
        self.assertGreaterEqual(ticks, 0x80000000)

        # Low 32 bits == 0 triggers Xenon erratum re-read; second read is 0 -> stored as 1.
        sim.tb_queue = [0x0000000100000000, 0]
        sim.run_helper(self.THIS_EA, self.PAD_EA)
        self.assertEqual(sim.mftb_calls, 2)
        self.assertEqual(sim.read_u64(xp.VA_STATE_BASE + xp.OFF_STATE_START_TB), 1)

        # Before 50 s: no launch.
        sim.tb_queue = [1 + ticks - 1]
        sim.run_helper(self.THIS_EA, self.PAD_EA)
        self.assertEqual(sim.launches, [])

        # At 50 s: launches cleanly.
        sim.tb_queue = [1 + ticks]
        sim.run_helper(self.THIS_EA, self.PAD_EA)
        self.assertEqual(sim.launches, [(xp.VA_DEFAULT_APP_STR, 0)])

        # 64-bit wraparound test.
        sim2 = self._make_sim(delay_ms=2000)
        start = MASK64 - 5000
        sim2.tb_queue = [start]
        sim2.run_helper(self.THIS_EA, self.PAD_EA)
        sim2.tb_queue = [(start + 2000 * xp.TICKS_PER_MS) & MASK64]
        sim2.run_helper(self.THIS_EA, self.PAD_EA)
        self.assertEqual(sim2.launches, [(xp.VA_DEFAULT_APP_STR, 0)])

    def test_rejects_unpinned_input(self):
        with self.assertRaisesRegex(xp.PatchError, "does not match pinned"):
            xp.patch_xeunshackle_bytes(b"not-xeunshackle")

    def test_real_upstream_v103_roundtrip_if_available(self):
        orig_env = os.environ.get("XEUNSHACKLE_V103_ORIG")
        zip_env = os.environ.get("XEUNSHACKLE_V103_ZIP")
        if orig_env and Path(orig_env).is_file():
            stock = Path(orig_env).read_bytes()
        elif zip_env and Path(zip_env).is_file():
            with zipfile.ZipFile(zip_env) as zf:
                stock = zf.read("XeUnshackle-BETA-v1_03/BadUpdatePayload/default.xex")
        else:
            self.skipTest("set XEUNSHACKLE_V103_ORIG or XEUNSHACKLE_V103_ZIP to run upstream roundtrip test")

        stock_info = xp.inspect_xeunshackle_bytes(stock)
        self.assertEqual(stock_info["kind"], "upstream-v1.03")
        self.assertEqual(stock_info["pages_verified"], 109)

        # Default build (2000 ms, skip video).
        patched = xp.patch_xeunshackle_bytes(stock, delay_ms=2000, skip_video=True)
        report = xp.inspect_xeunshackle_bytes(patched)
        self.assertEqual(report["kind"], "openpak-autoexit")
        self.assertEqual(report["delay_ms"], 2000)
        self.assertTrue(report["skip_video"])
        self.assertEqual(report["encryption"], xp.ENC_NORMAL)
        self.assertEqual(report["compression"], xp.COMP_BASIC)
        self.assertEqual(report["pages_verified"], 109)

        # Keep-video variant (3500 ms).
        patched_vid = xp.patch_xeunshackle_bytes(stock, delay_ms=3500, skip_video=False)
        report_vid = xp.inspect_xeunshackle_bytes(patched_vid)
        self.assertEqual(report_vid["kind"], "openpak-autoexit")
        self.assertEqual(report_vid["delay_ms"], 3500)
        self.assertFalse(report_vid["skip_video"])

        # Flipping a byte in payload must fail page SHA-1 verification.
        tampered = bytearray(patched)
        tampered[0x2000 + 0x0D1ECC] ^= 0x01
        with self.assertRaisesRegex(xp.PatchError, "page descriptor .* SHA-1 mismatch"):
            xp.inspect_xeunshackle_bytes(bytes(tampered))

        # Flipping a byte in XEX2 header must fail header SHA-1 verification.
        tampered_hdr = bytearray(patched)
        tampered_hdr[0xD24] ^= 0x01
        with self.assertRaisesRegex(xp.PatchError, "header SHA-1 digest mismatch"):
            xp.inspect_xeunshackle_bytes(bytes(tampered_hdr))


if __name__ == "__main__":
    unittest.main()
