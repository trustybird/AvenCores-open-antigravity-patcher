"""Регрессионные тесты сигнатур agy-гейтов.

Запуск: python -m unittest test_agy_gates
Бинарь agy не нужен — сигнатуры проверяются на синтетических прологах,
снятых с реальных сборок.
"""

import unittest

from patcher.agy.patcher import (
    CLI_GATE,
    CLI_GATE_X64,
    CLI_GATE_X64_RCX,
)
from patcher.utils.atomic import apply_patches_to_data


# agy 1.5.22 windows/amd64, handleAuthResult.func1 @ foff 0x02e42cc0.
# Хвост за jne взят из реального билда: mov rax,rcx ; nop ; call Ineligibility...
PROLOGUE_1522 = bytes.fromhex(
    "4885c0" "0f8554030000" "4885c9" "0f841e020000"
    "80790800" "0f8514020000" "4889c8" "90" "e81bdf fbff".replace(" ", "")
)

# Классический пролог: test rax,rax ; je ; cmp byte[rax+8],0 ; jne.
PROLOGUE_LEGACY = bytes.fromhex(
    "4885c0" "0f844e010000" "80780800" "0f8544010000"
)


def patch_all(data, gate):
    patches = []
    for kind, offsets, g in gate.resolve_all(data):
        if kind == "unpatched":
            patches.extend((off, g) for off in offsets)
    return apply_patches_to_data(bytearray(data), patches)


class TestX64RcxGate(unittest.TestCase):
    def test_finds_unpatched_at_flag_check(self):
        kind, offsets = CLI_GATE_X64_RCX.find(PROLOGUE_1522)
        self.assertEqual(kind, "unpatched")
        self.assertEqual(offsets, [18])
        self.assertEqual(PROLOGUE_1522[18:22], b"\x80\x79\x08\x00")

    def test_fix_keeps_length_and_flips_branch(self):
        out = patch_all(PROLOGUE_1522, CLI_GATE_X64_RCX)
        self.assertEqual(len(out), len(PROLOGUE_1522))
        # cmp byte[rcx+8],0 -> test rcx,rcx ; nop  => ZF=0, jne всегда taken.
        self.assertEqual(out[18:22], b"\x48\x85\xc9\x90")
        self.assertEqual(out[:18], PROLOGUE_1522[:18])
        self.assertEqual(out[22:], PROLOGUE_1522[22:])

    def test_reports_patched_after_fix(self):
        out = patch_all(PROLOGUE_1522, CLI_GATE_X64_RCX)
        kind, offsets = CLI_GATE_X64_RCX.find(bytes(out))
        self.assertEqual(kind, "patched")
        self.assertEqual(offsets, [18])

    def test_idempotent(self):
        once = patch_all(PROLOGUE_1522, CLI_GATE_X64_RCX)
        twice = patch_all(bytes(once), CLI_GATE_X64_RCX)
        self.assertEqual(once, twice)

    def test_does_not_match_legacy_prologue(self):
        with self.assertRaises(LookupError):
            CLI_GATE_X64_RCX.find(PROLOGUE_LEGACY)


class TestLegacyX64Gate(unittest.TestCase):
    def test_legacy_still_detected(self):
        kind, offsets = CLI_GATE_X64.find(PROLOGUE_LEGACY)
        self.assertEqual(kind, "unpatched")
        self.assertEqual(offsets, [9])

    def test_legacy_fix(self):
        out = patch_all(PROLOGUE_LEGACY, CLI_GATE_X64)
        self.assertEqual(out[9:13], b"\x48\x85\xc0\x90")
        self.assertEqual(CLI_GATE_X64.find(bytes(out))[0], "patched")

    def test_does_not_match_1522_prologue(self):
        with self.assertRaises(LookupError):
            CLI_GATE_X64.find(PROLOGUE_1522)


class TestMultiGate(unittest.TestCase):
    def test_resolves_1522(self):
        matches = CLI_GATE.resolve_all(PROLOGUE_1522)
        self.assertEqual([g.desc for _, _, g in matches],
                         ["eligibility screen off (x64, rcx)"])

    def test_resolves_legacy(self):
        matches = CLI_GATE.resolve_all(PROLOGUE_LEGACY)
        self.assertEqual([g.desc for _, _, g in matches],
                         ["eligibility screen off (x64)"])

    def test_unknown_build_raises(self):
        with self.assertRaises(LookupError):
            CLI_GATE.resolve_all(b"\x90" * 64)


if __name__ == "__main__":
    unittest.main()
