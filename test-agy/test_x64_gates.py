from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "source"))

from patcher.agy import patcher as agy
from patcher.utils.atomic import apply_patches_to_data


HELPER = bytes.fromhex(
    "48 85 c0 0f 84 bb 01 00 00 80 78 08 00"
    " 0f 1f 40 00 0f 85 ad 01 00 00 48 8b 48 50"
)
CALLER = bytes.fromhex(
    "48 85 c0 0f 85 62 03 00 00 48 85 c9 0f 84 c7 01 00 00"
    " 80 79 08 00 0f 85 bd 01 00 00 48 89 c8 e8 fa 6b fa ff"
)
CASES = (
    (agy.CLI_GATE_X64_PADDED, HELPER, 9),
    (agy.CLI_GATE_X64_RCX, CALLER, 18),
)


def pending_patches(data):
    return [
        (offset, gate)
        for state, offsets, gate in agy.CLI_GATE.resolve_all(data)
        if state == "unpatched"
        for offset in offsets
    ]


class X64GateTests(unittest.TestCase):
    def test_real_fragments_patch_only_the_flag_check(self):
        for gate, fragment, offset in CASES:
            with self.subTest(gate=gate.desc):
                original = b"prefix" + fragment + b"suffix"
                write_offset = 6 + offset
                self.assertEqual(gate.find(original), ("unpatched", [write_offset]))
                patched = bytes(apply_patches_to_data(
                    bytearray(original), [(write_offset, gate)]))
                self.assertEqual(len(patched), len(original))
                self.assertEqual(patched[:write_offset], original[:write_offset])
                self.assertEqual(patched[write_offset:write_offset + 4], gate.fix)
                self.assertEqual(patched[write_offset + 4:], original[write_offset + 4:])
                self.assertEqual(gate.find(patched), ("patched", [write_offset]))
                self.assertEqual(pending_patches(patched), [])

    def test_combined_patch_and_restore_status(self):
        original = HELPER + b"\xcc" * 16 + CALLER
        patches = pending_patches(original)
        self.assertEqual([offset for offset, _ in patches], [9, len(HELPER) + 16 + 18])
        patched = apply_patches_to_data(bytearray(original), patches)
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "agy"
            for data, status in ((original, "unpatched"), (patched, "patched"),
                                 (original, "unpatched")):
                path.write_bytes(data)
                self.assertEqual(agy.get_status(str(path))[0], status)
            self.assertEqual(path.read_bytes(), original)

    def test_one_patched_site_does_not_hide_the_other(self):
        original = HELPER + b"\xcc" * 16 + CALLER
        patches = pending_patches(original)
        for patched_index in (0, 1):
            with self.subTest(patched_index=patched_index):
                partial = apply_patches_to_data(bytearray(original), [patches[patched_index]])
                remaining = pending_patches(partial)
                self.assertEqual(remaining, [patches[1 - patched_index]])
                with tempfile.TemporaryDirectory() as tmp:
                    path = Path(tmp) / "agy"
                    path.write_bytes(partial)
                    self.assertEqual(agy.get_status(str(path))[0], "unpatched")
                    complete = apply_patches_to_data(partial, remaining)
                    path.write_bytes(complete)
                    self.assertEqual(agy.get_status(str(path))[0], "patched")

    def test_newline_bytes_in_branch_displacements(self):
        for gate, fragment, offset in CASES:
            fields = (5, 19) if gate is agy.CLI_GATE_X64_PADDED else (5, 14, 24)
            for field in fields:
                with self.subTest(gate=gate.desc, field=field):
                    data = bytearray(fragment)
                    data[field:field + 4] = b"\x0a" * 4
                    self.assertEqual(gate.find(data), ("unpatched", [offset]))
                    patched = apply_patches_to_data(data, [(offset, gate)])
                    self.assertEqual(gate.find(patched), ("patched", [offset]))

    def test_rejects_wrong_register_padding_and_tail(self):
        mutations = (
            (agy.CLI_GATE_X64_PADDED, HELPER, 10, 0x79),
            (agy.CLI_GATE_X64_PADDED, HELPER, 15, 0x44),
            (agy.CLI_GATE_X64_PADDED, HELPER, 26, 0x58),
            (agy.CLI_GATE_X64_RCX, CALLER, 19, 0x78),
            (agy.CLI_GATE_X64_RCX, CALLER, 31, 0xe9),
            (agy.CLI_GATE_X64_RCX, CALLER, 4, 0x84),
        )
        for gate, fragment, position, value in mutations:
            with self.subTest(gate=gate.desc, position=position):
                data = bytearray(fragment)
                data[position] = value
                with self.assertRaises(LookupError):
                    gate.find(data)

    def test_forms_are_distinct(self):
        for gate, fragment in ((agy.CLI_GATE_X64_PADDED, CALLER),
                               (agy.CLI_GATE_X64_RCX, HELPER)):
            with self.subTest(gate=gate.desc):
                with self.assertRaises(LookupError):
                    gate.find(fragment)


if __name__ == "__main__":
    unittest.main()
