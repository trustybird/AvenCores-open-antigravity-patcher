#!/usr/bin/env python3
"""Регрессионные тесты гейтов Antigravity CLI 1.6.x.

Синтетические фрагменты сняты с официальных бинарей 1.6.1 (macOS arm64/x64);
байты — только машинный код, без исходников Google. Тест проверяет, что новый
consumer-plan гейт распознаётся отдельно от основного и что патч проходит
цикл unpatched -> patched без изменения длины файла.

Запуск из корня репозитория:
    python test-agy/test_161_gates.py
    python -m unittest discover -s test-agy -v
"""
import os
import sys
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "source"))

from patcher.agy import patcher as agy
from patcher.utils.atomic import apply_patches_to_data


# agy 1.6.1 mac_arm64, checkConsumerPlanEligibility @ file offset 0x3586314:
#   cbnz x1,err ; cbz x0,eligible ; ldrb w3,[x0,#8] ; tbnz w3,#0,eligible
#   ldr x26,[sp,#0x170] ; ldr x0,[x26] ; blr x0
ARM64_W3_SITE = bytes.fromhex(
    "811000b5a00f00b403204039630f0037fabb40f9400340f900003fd6"
)

# agy 1.6.1 mac_x64, checkConsumerPlanEligibility @ file offset 0x3e1a680:
#   test rax,rax ; jne ; test rcx,rcx ; je ; cmp byte[rcx+8],0 ; jne
#   mov rdx,[rsp+0x170]
X64_RCX_PLAN_SITE = bytes.fromhex(
    "4885c00f85fc0200004885c90f84eb020000807908000f85e1020000"
    "488b942470010000"
)

# agy 1.6.1 mac_x64, handleAuthResult.func1 @ file offset 0x3e30962:
# тот же пролог, но после jne идёт mov rax,rcx ; call IneligibilityFromResult.
X64_RCX_CALLER_SITE = bytes.fromhex(
    "4885c00f85720300004885c90f84d0010000807908000f85c6010000"
    "4889c8e89a47f9ff"
)


class PlanGateTests(unittest.TestCase):
    def test_arm64_w3_unpatched_and_patched(self):
        gate = agy.CLI_GATE_ARM64_W3
        self.assertEqual(gate.find(ARM64_W3_SITE), ("unpatched", [8]))
        patched = apply_patches_to_data(bytearray(ARM64_W3_SITE), [(8, gate)])
        self.assertEqual(len(patched), len(ARM64_W3_SITE))
        self.assertEqual(gate.find(patched), ("patched", [8]))
        self.assertEqual(bytes(patched[8:12]), gate.fix)

    def test_arm64_w3_is_not_the_w2_screen_gate(self):
        with self.assertRaises(LookupError):
            agy.CLI_GATE_ARM64_W2.find(ARM64_W3_SITE)

    def test_x64_plan_unpatched_and_patched(self):
        gate = agy.CLI_GATE_X64_RCX_PLAN
        self.assertEqual(gate.find(X64_RCX_PLAN_SITE), ("unpatched", [18]))
        patched = apply_patches_to_data(bytearray(X64_RCX_PLAN_SITE), [(18, gate)])
        self.assertEqual(len(patched), len(X64_RCX_PLAN_SITE))
        self.assertEqual(gate.find(patched), ("patched", [18]))
        self.assertEqual(bytes(patched[18:22]), gate.fix)

    def test_x64_plan_and_caller_gates_do_not_cross_match(self):
        with self.assertRaises(LookupError):
            agy.CLI_GATE_X64_RCX.find(X64_RCX_PLAN_SITE)
        with self.assertRaises(LookupError):
            agy.CLI_GATE_X64_RCX_PLAN.find(X64_RCX_CALLER_SITE)

    def test_all_161_gates_patch_together(self):
        """Смешанный набор из реальных фрагментов проходит полный цикл."""
        blob = (
            ARM64_W3_SITE + b"\xcc" * 8
            + X64_RCX_PLAN_SITE + b"\xcc" * 8
            + X64_RCX_CALLER_SITE
        )
        matches = agy.CLI_GATE.resolve_all(blob)
        states = {m[0] for m in matches}
        self.assertEqual(states, {"unpatched"})
        patches = [
            (off, gate)
            for kind, offsets, gate in matches if kind == "unpatched"
            for off in offsets
        ]
        self.assertEqual(len(patches), 3)
        patched = apply_patches_to_data(bytearray(blob), patches)
        self.assertEqual(len(patched), len(blob))
        states = {m[0] for m in agy.CLI_GATE.resolve_all(patched)}
        self.assertEqual(states, {"patched"})


if __name__ == "__main__":
    unittest.main(verbosity=2)
