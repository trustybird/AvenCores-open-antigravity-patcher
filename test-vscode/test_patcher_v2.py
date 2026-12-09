#!/usr/bin/env python3
"""Тесты патчера VS Code расширения (`source/patcher/vscode/patcher.py`).

Проверяются обе ветки:
  * «старый» бандл — инъекция guard'а + `isChannelChanged -> false`;
  * рефакторенный бандл (extension.js >= ~1.14.x) — in-place замены выражений.

Используются синтетические фрагменты, а не реальный `extension.js`
(проприетарный файл Google сюда не коммитится).

Запуск из корня репозитория:
    python test-vscode/test_patcher_v2.py
    python -m unittest discover -s test-vscode -v
"""
import os
import sys
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "source"))

from patcher.vscode import patcher as vp


# «Старый» бандл: маркер + прежняя строка канала.
LEGACY = (
    "function t(){outputChannel.appendLine('[INSTALL] Checking Antigravity releases...');"
    "const isChannelChanged = manifestFetched && lastInstalledUrl !== releaseBaseUrl;"
    "download();}"
)

# Рефакторенный бандл (>= ~1.14.x): те же два места, но с новыми идентификаторами.
# Тело гейта начинается как в реальном бандле (`let oc,tg;m.appendLine(xd!==void 0?`),
# чтобы срабатывал маркер «уже пропатчено».
REFACTORED = (
    "function ud(){let rh=sa&&Ud&&a&&!Mi&&!g;"
    "if(!rh&&!ji&&sa&&(Ic?Jb(Ic,ac):ma.valid===!0)){"
    "let oc,tg;m.appendLine(xd!==void 0?`x`:`y`);return ha;}"
    "return ha;}"
)


class LegacyBundleTest(unittest.TestCase):
    def _patched(self):
        out, s1 = vp._apply_part1(LEGACY)
        out, s2 = vp._apply_part2(out)
        return out, s1, s2

    def test_applies_both_parts(self):
        out, s1, s2 = self._patched()
        self.assertEqual((s1, s2), ("applied", "applied"))
        self.assertIn(vp.PART1_INJECT, out)
        self.assertIn(vp.PART2_REPLACEMENT, out)
        self.assertTrue(vp.is_already_patched(out))

    def test_idempotent(self):
        out, _, _ = self._patched()
        again, a1 = vp._apply_part1(out)
        again, a2 = vp._apply_part2(again)
        self.assertEqual((a1, a2), ("already", "already"))
        self.assertEqual(again, out)


class RefactoredBundleTest(unittest.TestCase):
    def test_v1_misses_on_new_layout(self):
        out, s1 = vp._apply_part1(REFACTORED)
        out, s2 = vp._apply_part2(out)
        self.assertEqual((s1, s2), ("not-found", "not-found"))

    def test_v2_applies_both(self):
        out, gate, channel = vp._apply_v2(REFACTORED)
        self.assertEqual((gate, channel), ("applied", "applied"))
        self.assertNotIn(vp.V2_GATE_OLD, out)
        self.assertIn(vp.V2_GATE_NEW, out)
        self.assertIn(vp.V2_CHANNEL_NEW, out)
        self.assertIn(vp.V2_GATE_DONE, out)

    def test_v2_idempotent(self):
        out, _, _ = vp._apply_v2(REFACTORED)
        again, gate, channel = vp._apply_v2(out)
        self.assertEqual((gate, channel), ("already", "already"))
        self.assertEqual(again, out)

    def test_detection(self):
        self.assertFalse(vp.is_already_patched(REFACTORED))
        out, _, _ = vp._apply_v2(REFACTORED)
        self.assertTrue(vp.is_already_patched(out))


if __name__ == "__main__":
    unittest.main()