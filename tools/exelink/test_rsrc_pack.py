# SPDX-License-Identifier: LicenseRef-MITNC-1.1
# Copyright (c) 2026 MiaoGua
# Rights-Reserved: TDM reserved under EU 2019/790 Art. 4(3), subject to LICENSE.MITNC
import shutil
import struct
import subprocess
import tempfile
import unittest
from pathlib import Path

import compare_image
import hybrid
import link
import link_diag
import paths
import rsrc_pack
from verify_vtable import VerifyError


class FamilyTests(unittest.TestCase):
    def test_icon_images_follow_group_order(self):
        prefix = struct.pack("<BBBBHH", 16, 16, 4, 0, 1, 2)
        group = struct.pack("<HHH", 0, 1, 2) + b"".join(prefix + struct.pack("<IH", n, i)
                                                        for n, i in [(1, 8), (3, 4)])
        ico = rsrc_pack.family_file(group, {4: b"abc", 8: b"z"})
        self.assertEqual(struct.unpack_from("<II", ico, 14), (1, 38))
        self.assertEqual(struct.unpack_from("<II", ico, 30), (3, 39))
        self.assertEqual(ico[38:], b"zabc")

    def test_cursor_mask_height_and_hotspot(self):
        group = struct.pack("<HHH4HIH", 0, 2, 1, 32, 48, 1, 1, 7, 9)
        image = struct.pack("<HH", 1, 12) + b"abc"
        cur = rsrc_pack.family_file(group, {9: image}, cursor=True)
        self.assertEqual(struct.unpack_from("<BBBBHHII", cur, 6), (32, 24, 0, 0, 1, 12, 3, 22))
        self.assertEqual(cur[22:], b"abc")

    def test_inconsistent_group_size_rejected(self):
        group = struct.pack("<HHH4HIH", 0, 2, 1, 32, 48, 1, 1, 4, 9)
        with self.assertRaises(VerifyError):
            rsrc_pack.family_file(group, {9: b"x" * 5}, cursor=True)


class TemplateTests(unittest.TestCase):
    @staticmethod
    def section(typ):
        directory = bytearray()
        for ident, target in [(typ, 24), (7, 48), (1033, 72)]:
            directory += struct.pack("<IIHHHHII", 0, 0, 0, 0, 0, 1,
                                     ident, target | (0x80000000 if target != 72 else 0))
        return bytes(directory) + struct.pack("<4I", 0x1000 + 88, 3, 0, 0) + b"abc"

    @staticmethod
    def record(typ, ident, lang, data):
        return (struct.pack("<II4HIHHII", len(data), 32, 65535, typ, 65535, ident, 0, 0, lang, 0, 0) +
                data + bytes(-len(data) % 4))

    def test_directory_tree_and_group_records_are_compiled_but_image_leaves_are_art(self):
        for typ in rsrc_pack.RESOURCE_TYPES:
            with self.subTest(typ=typ):
                leaves, ranges = rsrc_pack.resource_tree(self.section(typ), 0x1000)
                self.assertEqual(leaves, {(typ, 7, 1033): (88, 3)})
                origin = "art" if typ in (1, 3) else "project"
                self.assertEqual([(off, n, owner) for off, n, owner, _ in ranges],
                                 [(0, 24, "project"), (24, 24, "project"), (48, 24, "project"),
                                  (72, 16, "project"), (88, 3, origin)])

    def test_verify_records_checks_every_resource_key_and_payload(self):
        data = self.section(5)
        leaves, _ = rsrc_pack.resource_tree(data, 0x1000)
        null = self.record(0, 0, 0, b"")
        record = self.record(5, 7, 1033, b"abc")
        rsrc_pack.verify_records(null + record, data, leaves)
        for invalid in (null, null + record + record, null + self.record(5, 7, 1033, b"abd"),
                        null + self.record(5, 7, 1040, b"abc")):
            with self.subTest(invalid=invalid), self.assertRaises(VerifyError):
                rsrc_pack.verify_records(invalid, data, leaves)

    def test_credit_only_bounded_zero_padding_of_compiled_leaves(self):
        for typ, tail, expected in [(5, bytes(5), [5]), (4, bytes(5), [5]), (16, bytes(5), [5]),
                                    (3, bytes(5), [5]), (1, bytes(5), [5]), (5, bytes(4), []), (5, bytes(13), []),
                                    (5, b"abcd0", [])]:
            with self.subTest(typ=typ, tail=tail):
                _, ranges = rsrc_pack.resource_tree(self.section(typ) + tail, 0x1000)
                self.assertEqual([size for _, size, origin, name in ranges
                                  if origin == "project" and name.endswith("alignment")], expected)

    def test_rejects_output_outside_ignored_build(self):
        with self.assertRaises(ValueError):
            rsrc_pack.build(None, paths.ROOT / "src")


@unittest.skipUnless(shutil.which("wine") and paths.RETAIL.is_file() and
                     all((paths.BIN / exe).is_file() for exe in ("RC.EXE", "CVTRES.EXE", "LINK.EXE")),
                     "requires Wine, the Win32 tools and the player's prepared 1.001 image")
class RetailResourceTests(unittest.TestCase):
    def test_linked_templates_and_art_at_retail_rva(self):
        retail = hybrid.Retail(paths.RETAIL)
        va, size, _, _ = retail.by_name[".rsrc"]
        with tempfile.TemporaryDirectory(dir=paths.WORK) as tmp:
            out = Path(tmp)
            obj, ranges = rsrc_pack.build(retail, out)
            pad = out / "pad.obj"
            pad.write_bytes(hybrid.write_object([(".bss", hybrid.BSS_FLAGS, None, va - hybrid.IMAGE_BASE - 4096)]))
            image = out / "resources.dll"
            wp = link_diag.wine_path
            subprocess.run(["wine", str(paths.BIN / "LINK.EXE"), "/NOLOGO", "/DLL", "/NOENTRY", "/MACHINE:IX86",
                            "/BASE:0x400000", "/FIXED", "/INCREMENTAL:NO", "/OUT:" + wp(image), wp(pad), wp(obj)],
                           cwd=out, env=link_diag.toolenv()[1], check=True)
            linked_bytes = image.read_bytes()
            pe, = struct.unpack_from("<I", linked_bytes, 0x3C)
            count, = struct.unpack_from("<H", linked_bytes, pe + 6)
            opt_size, = struct.unpack_from("<H", linked_bytes, pe + 20)
            headers = [pe + 24 + opt_size + 40 * i for i in range(count)]
            resource_flags = [struct.unpack_from("<I", linked_bytes, h + 36)[0]
                              for h in headers if linked_bytes[h:h + 8] == b".rsrc\0\0\0"]
            self.assertEqual(resource_flags, [0x40000040])
            linked = [s for s in compare_image.image_sections(linked_bytes) if s[0] == ".rsrc"]
            self.assertEqual(linked, [(".rsrc", va, size, retail.fill(va, size))])
            coff = obj.read_bytes()
            count, = struct.unpack_from("<H", coff, 2)
            sections = {coff[h:h + 8]: struct.unpack_from("<II", coff, h + 16)
                        for h in range(20, 20 + 40 * count, 40)}
            length, raw = sections[b".rsrc$02"]
            start = size - length
            self.assertEqual(coff[raw:raw + length], linked[0][3][start:])
            metadata_size = sections[b".rsrc$01"][0]
            self.assertIn((metadata_size, start - metadata_size, "project", "LINK .rsrc$02 alignment"), ranges)
            pads = [(off, n, name.split()[0]) for off, n, origin, name in ranges
                    if origin == "project" and name.endswith("CVTRES alignment")]
            self.assertTrue(all(start <= off < off + n <= size for off, n, _ in pads))
            self.assertEqual({typ: sum(n for _, n, t in pads if t == typ)
                              for typ in rsrc_pack.RESOURCE_TYPES.values()},
                             {"DIALOG": 222, "MENU": 2, "VERSIONINFO": 0, "CURSOR": 4, "ICON": 0,
                              "GROUP_ICON": 14, "GROUP_CURSOR": 4})
            pieces = link.resource_placement(retail, linked, ranges)
            counts = compare_image.origin_counts(linked, pieces)[".rsrc"]
            self.assertEqual((counts["project"], counts["art"], counts["retail"]), (92764, 5836, 0))


if __name__ == "__main__":
    unittest.main()
