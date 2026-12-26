# SPDX-License-Identifier: LicenseRef-MITNC-1.1
# Copyright (c) 2026 MiaoGua
# Rights-Reserved: TDM reserved under EU 2019/790 Art. 4(3), subject to LICENSE.MITNC
"""VC6-style packaging for reconstructed inline assembly."""
import shutil
import tempfile
import unittest
from pathlib import Path

import asm_layout
import check
from verify_vtable import parse_coff


class InlineMethodTests(unittest.TestCase):
    def test_requires_the_named_procedure_end(self):
        text = "?other@@ endp\n"
        with self.assertRaises(ValueError):
            asm_layout.end_padded(text, "?one@@")
        with self.assertRaises(ValueError):
            asm_layout.end_padded(text * 2, "?other@@")

    @unittest.skipUnless(shutil.which("wine") and (check.ROOT / "toolchain/vc6sp3/BIN/ML.EXE").is_file(),
                         "Wine or the VC6 assembler is not installed")
    def test_assembler_derives_inline_padding_from_procedure_size(self):
        with tempfile.TemporaryDirectory() as tmp:
            for name in ("cell", "convert"):
                src = check.ROOT / f"src/ra2asm/{name}.asm"
                path, log = check.assemble_source(src, Path(tmp) / f"{name}.obj")
                self.assertIsNotNone(path, log)
                raw, sections, _, _ = parse_coff(path)
                sec = next(s for s in sections.values() if s["name"] == ".text")
                body = raw[sec["raw_ptr"]:sec["raw_ptr"] + sec["raw_size"]]
                path, log = asm_layout.assemble(src, path)
                self.assertIsNotNone(path, log)
                raw, sections, _, _ = parse_coff(path)
                sec = next(s for s in sections.values() if s["name"] == ".text")
                self.assertEqual(raw[sec["raw_ptr"]:sec["raw_ptr"] + sec["raw_size"]],
                                 body + b"\x90" * (-len(body) % 16))
