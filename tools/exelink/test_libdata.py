# SPDX-License-Identifier: LicenseRef-MITNC-1.1
# Copyright (c) 2026 MiaoGua
# Rights-Reserved: TDM reserved under EU 2019/790 Art. 4(3), subject to LICENSE.MITNC
"""Archive sections need a real object, an address and verified relocation targets."""

from pathlib import Path
import struct
import unittest
from unittest.mock import patch

import coffgen
import datasource
import libdata
from test_datasource import build
from test_hybrid import DATA, FakeRetail, RDATA
from verify_vtable import parse_coff_bytes

TABLE = DATA + 0x40
LEAF = RDATA + 0x40
BSS = DATA + 0x1010
DIR32 = coffgen.REL_DIR32
FLAGS = 0xC0300040


def symbol(name, section, value=0, storage=coffgen.CLASS_EXTERNAL):
    return name, value, section, storage, None


class LibraryDataTests(unittest.TestCase):
    def setUp(self):
        self.retail = FakeRetail()
        self.regions = datasource.Regions(self.retail)

    def member(self, sections, symbols, locs=None, local=None, code=None):
        parsed = parse_coff_bytes(build(sections, symbols))
        locs = {"_table": {TABLE}} if locs is None else locs
        code = {9: 0x401010} if code is None else code
        return libdata.member_pieces("a.lib(b.obj)", parsed, local or {}, code,
                                     lambda name: locs.get(name, set()), self.retail, self.regions)

    def table(self, offsets=(0,), addend=3, leaf=b"archive string"):
        raw = struct.pack("<I", addend) * len(offsets) + b"suffix"
        sections = [(".data", FLAGS, raw, [(off, 1, DIR32) for off in offsets]), (".rdata", FLAGS, leaf, [])]
        return sections, [symbol("_table", 1), symbol("_str", 2)]

    def test_referring_table_proves_local_literal_and_preserves_archive_addend(self):
        sections, symbols = self.table()
        self.retail.patch(TABLE, struct.pack("<I", LEAF + 3) + b"suffix")
        self.retail.patch(LEAF, b"archive string")
        pieces = libdata.available(self.member(sections, symbols), [])
        table, leaf = sorted(pieces, key=lambda p: -p["va"])
        self.assertEqual((table["data"], table["relocs"]),
                         (sections[0][2], [(0, f"_str@pin{LEAF:08X}", DIR32)]))
        self.assertEqual((leaf["va"], leaf["data"], leaf["origin"]), (LEAF, b"archive string", "library"))

    def test_missing_table_pin_or_unverified_leaf_cannot_place_either(self):
        sections, symbols = self.table()
        self.retail.patch(TABLE, struct.pack("<I", LEAF + 3) + b"suffix")
        self.assertEqual(self.member(sections, symbols), [])
        self.retail.patch(LEAF, b"archive string")
        self.assertEqual(self.member(sections, symbols, locs={}), [])
        self.retail.patch(TABLE + 4, b"X")
        self.assertEqual(self.member(sections, symbols), [])

    def test_same_reference_must_resolve_consistently_across_slots(self):
        sections, symbols = self.table(offsets=(0, 4))
        self.retail.patch(TABLE, struct.pack("<II", LEAF + 3, LEAF + 35) + b"suffix")
        for address in (LEAF, LEAF + 32):
            self.retail.patch(address, b"archive string")
        self.assertEqual(self.member(sections, symbols), [])

    def test_file_local_symbol_uses_its_index_and_all_section_anchors_must_agree(self):
        raw = b"abcdefgh"
        sections = [(".data", FLAGS, raw, [])]
        symbols = [symbol("x", 1, 4, coffgen.CLASS_STATIC), symbol("_global", 1)]
        self.retail.patch(TABLE, raw)
        local = {0: {TABLE + 4}}
        self.assertEqual(self.member(sections, symbols, locs={"x": {TABLE + 4}}), [])
        pieces = self.member(sections, symbols, locs={}, local=local)
        self.assertEqual((pieces[0]["va"], pieces[0]["data"]), (TABLE, raw))
        self.assertEqual(self.member(sections, symbols, locs={"_global": {TABLE + 8}}, local=local), [])

    def test_conflicting_external_evidence_and_pointer_disagreement_are_rejected(self):
        sections, syms = self.table()
        self.retail.patch(TABLE, struct.pack("<I", LEAF + 3) + b"suffix")
        self.retail.patch(LEAF, b"archive string")
        for locs in ({"_table": {TABLE, TABLE + 16}}, {"_table": {TABLE}, "_str": {LEAF + 32}}):
            self.assertEqual(self.member(sections, syms, locs=locs), [])

    def test_unknown_external_and_unsupported_or_overlapping_relocations_are_rejected(self):
        syms = [symbol("_table", 1), symbol("_unbound", 0)]
        for relocs in ([(0, 1, DIR32)], [(0, 1, coffgen.REL_REL32)], [(0, 1, DIR32), (2, 1, DIR32)]):
            self.retail.patch(TABLE, bytes(8))
            locs = {"_table": {TABLE}}
            if len(relocs) == 2 or relocs[0][2] != DIR32:
                locs["_unbound"] = {0}
            self.assertEqual(self.member([(".data", FLAGS, bytes(8), relocs)], syms, locs=locs), [])

    def test_sized_common_must_fit_virtual_bss_and_belong_to_a_used_member(self):
        sections = [(".data", FLAGS, bytes(4), [(0, 1, DIR32)])]
        syms = [symbol("_table", 1), symbol("_buffer", 0, 100)]
        self.retail.patch(TABLE, struct.pack("<I", BSS))
        pieces = self.member(sections, syms)
        self.assertEqual([(p["va"], p["size"], p["data"]) for p in pieces], [(TABLE, 4, bytes(4)), (BSS, 100, None)])
        self.retail.patch(TABLE, struct.pack("<I", DATA + 0xfff))
        self.assertEqual(self.member(sections, syms), [])
        self.retail.patch(TABLE, struct.pack("<I", BSS))
        self.assertEqual(self.member(sections, syms, code={}), [])

    def test_bss_requires_zeros_in_file_and_has_no_raw_body_past_file(self):
        sec = [(".bss", 0xC0300080, 8, [])]
        syms = [symbol("_table", 1)]
        self.assertEqual(self.member(sec, syms), [])
        self.retail.patch(TABLE, bytes(8))
        self.assertEqual(self.member(sec, syms)[0]["data"], bytes(8))
        bss, = self.member(sec, syms, locs={"_table": {BSS}})
        self.assertEqual((bss["data"], bss["align"]), (None, 4))
        for size, align in ((1, 1), (3, 4), (7, 8), (12, 16), (15, 16), (31, 32), (100, 32)):
            common = libdata.common_piece("a.lib", {"value": size, "section": 0, "name": "_var",
                                                      "storage_class": coffgen.CLASS_EXTERNAL}, BSS, self.regions)
            self.assertEqual(common["align"], align)

    def test_empty_archive_data_alignment_requires_two_ordered_code_anchors_and_one_gap(self):
        left, empty, data_only, right = [f"L({name})" for name in ("left", "empty", "data", "right")]
        order = {left: ("L", 10, 20), empty: ("L", 30, 40), right: ("L", 50, 60)}

        def contributions(end):
            return [dict(section=".data", object=obj, va=pos, size=4, align=4, names=[obj])
                    for obj, pos in [(left, TABLE), (data_only, TABLE + 16), (right, TABLE + end)]]

        run = contributions(20)
        libdata.empty_data_alignment(run, order, {empty: 16})
        self.assertEqual(run[1]["align"], 16)
        self.assertIn(empty, run[1]["alignment_owner"])
        for end, positions, empties in [(32, order, {empty: 16}), (20, order, {}),
                                        (20, {**order, empty: ("L", 15, 40)}, {empty: 16}),
                                        (20, {**order, empty: ("other.lib", 30, 40)}, {empty: 16}),
                                        (20, order, {empty: 8})]:
            run = contributions(end)
            libdata.empty_data_alignment(run, positions, empties)
            self.assertTrue(all(p["align"] == 4 for p in run))

    def test_overlap_rejects_competing_claims_and_leaves_orphans_unclaimed(self):
        sections, syms = self.table()
        self.retail.patch(TABLE, struct.pack("<I", LEAF + 3) + b"suffix")
        self.retail.patch(LEAF, b"archive string")
        pieces = self.member(sections, syms)
        self.assertEqual(libdata.available(pieces, [{"va": TABLE + 1, "size": 1}]), [])
        competing = dict(pieces[0], object="another.lib(competing.obj)")
        self.assertEqual(libdata.available(self.member(sections, syms) + [competing], []), [])

    def test_inferred_project_literal_requires_a_matching_definition(self):
        sections, syms = self.table()
        self.retail.patch(TABLE, struct.pack("<I", LEAF + 3) + b"suffix")
        self.retail.patch(LEAF, b"archive string")
        pieces = self.member(sections, syms)
        leaf = next(p for p in pieces if p["va"] == LEAF)
        project = dict(leaf, object="p.obj", origin="project")
        self.assertEqual([p["va"] for p in libdata.available(pieces, [project])], [TABLE])
        for mismatch in ({"names": ["wrong"]}, {"data": b"X" * leaf["size"]}, {"size": 1}):
            self.assertEqual(libdata.available(pieces, [dict(project, **mismatch)]), [])

    def test_link_rejection_drops_dependent_table_and_orphan_leaf_on_retry(self):
        sections, syms = self.table()
        self.retail.patch(TABLE, struct.pack("<I", LEAF + 3) + b"suffix")
        self.retail.patch(LEAF, b"archive string")
        pieces = self.member(sections, syms)
        table, leaf = sorted(pieces, key=lambda p: -p["va"])
        for failed in (table, leaf):
            rejected = {(failed["va"], failed["size"])}
            self.assertEqual(libdata.available(pieces, [], rejected_extents=rejected), [])
        project = dict(leaf, object="p.obj", origin="project")
        self.assertEqual(libdata.available(pieces, [project], rejected_extents={(LEAF, leaf["size"])}), [])

    def test_archive_comdats_coalesce_only_when_key_body_and_resolved_relocations_agree(self):
        flag = FLAGS | coffgen.SCN_LNK_COMDAT
        sections = [(".rdata$r", flag, bytes(4), [(0, 1, DIR32)])]
        self.retail.patch(LEAF, struct.pack("<I", TABLE))

        def claim(name, target_name):
            return self.member(sections, [symbol(name, 1), symbol(target_name, 0)],
                               locs={name: {LEAF}, target_name: {TABLE}})[0]

        first = claim("_rtti", "_target")
        second = dict(claim("_rtti", "_target_alias"), object="another.lib(rtti.obj)")
        kept, = libdata.available([first, second], [])
        self.assertEqual((kept["va"], kept["align"], kept["data"]), (LEAF, 4, bytes(4)))
        for conflicting in (claim("_other", "_target"), dict(second, data=b"ABCD"),
                            dict(second, relocs=[(0, f"_target@pin{TABLE + 4:08X}", DIR32)])):
            self.assertEqual(libdata.available([first, conflicting], []), [])

    def test_recursive_eh_graph_requires_all_inferred_descendants_and_a_root(self):
        sections = [(".xdata$x", FLAGS, bytes(4), [(0, 1, DIR32)]),
                    (".xdata$x", FLAGS, bytes(4), [(0, 2, DIR32)]),
                    (".rdata$r", FLAGS, b"verified leaf", [])]
        symbols = [symbol("_table", 1), symbol("_array", 2), symbol("_type", 3)]
        self.retail.patch(TABLE, struct.pack("<I", LEAF))
        self.retail.patch(LEAF, struct.pack("<I", LEAF + 16))
        self.retail.patch(LEAF + 16, b"verified leaf")
        pieces = self.member(sections, symbols)
        self.assertEqual({p["va"] for p in libdata.available(pieces, [])}, {TABLE, LEAF, LEAF + 16})
        for p in pieces:
            self.assertEqual(libdata.available(pieces, [], rejected_extents={(p["va"], p["size"])}), [])
        self.retail.patch(LEAF + 16, b"X")
        self.assertEqual(self.member(sections, symbols), [])

    def test_weak_default_index_and_pinned_code_are_verified_against_the_pointer(self):
        sections = [(".rdata", FLAGS, bytes(4), [(0, 1, DIR32)]),
                    (".text", 0x60101020, b"x", [])]
        symbols = [symbol("_table", 1), ("_weak", 0, 0, coffgen.CLASS_WEAK_EXTERNAL, struct.pack("<II", 3, 2)),
                   symbol("_fallback", 2)]
        self.retail.patch(TABLE, struct.pack("<I", 0x401040))
        piece, = self.member(sections, symbols, code={2: 0x401040})
        self.assertEqual(piece["relocs"], [(0, "_weak@pin00401040", DIR32)])
        self.assertEqual(self.member(sections, symbols, code={2: 0x401050}), [])
        self.assertEqual(self.member(sections, symbols, code={2: 0x401040},
                                     locs={"_table": {TABLE}, "_weak": {0x401080}}), [])

    def test_unreferenced_plain_pointer_requires_used_member_and_unique_fully_linked_body(self):
        sections = [(".data", FLAGS, bytes(4), [(0, 1, DIR32)])]
        symbols = [symbol("_handlerptr", 1), symbol("_handler", 0)]
        locs = {"_handler": {0x401032}}
        self.retail.patch(TABLE, struct.pack("<I", 0x401032))
        piece, = self.member(sections, symbols, locs=locs)
        self.assertEqual((piece["va"], piece["data"], piece["relocs"]),
                         (TABLE, bytes(4), [(0, "_handler@pin00401032", DIR32)]))
        self.assertEqual(self.member(sections, symbols, code={}, locs=locs), [])
        self.assertEqual(self.member(sections, symbols, locs={}), [])
        self.retail.patch(TABLE + 4, struct.pack("<I", 0x401032))
        self.assertEqual(self.member(sections, symbols, locs=locs), [])

    def test_crt_markers_require_both_pinned_bounds_and_verified_archive_contents(self):
        sec = [(".CRT$XIA", FLAGS, bytes(4), []), (".CRT$XIZ", FLAGS, bytes(4), [])]
        syms = [symbol("___xi_a", 1), symbol("___xi_z", 2)]
        lo, hi = TABLE, TABLE + 20
        self.retail.patch(lo, bytes(24))
        locs = {"___xi_a": {lo}, "___xi_z": {hi}}
        pieces = self.member(sec, syms, locs=locs, code={})
        self.assertEqual([(p["va"], p["data"], p["origin"]) for p in pieces],
                         [(lo, bytes(4), "library"), (hi, bytes(4), "library")])
        for bounds in ({"___xi_a": {lo}}, {"___xi_a": {lo, lo + 4}, "___xi_z": {hi}},
                       {"___xi_a": {hi}, "___xi_z": {lo}}):
            self.assertEqual(self.member(sec, syms, locs=bounds, code={}), [])
        self.retail.patch(lo, b"X")
        self.assertEqual([p["va"] for p in self.member(sec, syms, locs=locs, code={})], [hi])
        self.assertEqual(self.member(sec[:1], [symbol("___xi_a", 1, storage=coffgen.CLASS_STATIC)],
                                     locs=locs, code={}), [])

    def test_crt_callbacks_require_unique_slot_in_range_and_own_placed_function(self):
        sec = [(".CRT$XPX", FLAGS, bytes(4), [(0, 1, DIR32)]), (".text", 0x60101020, b"x", [])]
        syms = [symbol("_pterm", 1, storage=coffgen.CLASS_STATIC), symbol("_cleanup", 2)]
        func = 0x401040
        locs = {"___xp_a": {TABLE}, "___xp_z": {TABLE + 12}}
        self.retail.patch(TABLE, struct.pack("<5I", 0, 0, func, 0, func))
        piece, = self.member(sec, syms, locs=locs, code={2: func})
        self.assertEqual((piece["va"], piece["relocs"]), (TABLE + 8, [(0, "_cleanup@pin00401040", DIR32)]))
        self.assertEqual(self.member(sec, syms, locs=locs, code={}), [])
        self.assertEqual(self.member(sec, syms, locs=locs, code={2: func + 4}), [])
        self.assertEqual(self.member(sec, syms, locs=dict(locs, ___xp_z={TABLE + 4}), code={2: func}), [])
        self.retail.patch(TABLE + 4, struct.pack("<I", func))
        self.assertEqual(self.member(sec, syms, locs=locs, code={2: func}), [])

    def test_pinned_table_can_reference_a_complete_archive_code_leaf(self):
        table = build([(".data", FLAGS, bytes(4), [(0, 1, DIR32)]), (".text", 0x60101020, b"x", [])],
                      [symbol("_table", 1), symbol("_callee", 0)])
        body = b"abc"
        function = build([(".text", 0x60101020, body, [])], [symbol("_callee", 1)])
        layout = {"sections": [{"library": "LIBCMT.LIB", "member_index": 0,
                                "member": "table.obj", "section": 2, "addr": "0x401010"}]}
        self.retail.patch(TABLE, struct.pack("<I", 0x401020))
        self.retail.patch(0x401020, body)
        args = (Path("."), layout, {}, datasource.Resolver({"_table": TABLE}), self.retail, self.regions, [])
        archive = [("table.obj", table), ("function.obj", function)]
        with patch.object(libdata.crt_ident, "archive_members",
                          side_effect=lambda p: archive if p.name == "LIBCMT.LIB" else []):
            code_leaves = {}
            piece, = libdata.placements(*args, code_leaves=code_leaves)
            self.assertEqual(piece["relocs"], [(0, "_callee@pin00401020", DIR32)])
            self.assertEqual(code_leaves, {("_callee", 0x401020): body})
            self.retail.patch(0x401020, b"X")
            self.assertEqual(libdata.placements(*args), [])
            self.retail.patch(0x401020, body)
            archive.append(("competing.obj", build([(".text", 0x60101020, b"other", [])], [symbol("_callee", 1)])))
            self.assertEqual(libdata.placements(*args), [])

    def test_per_site_conflicts_follow_the_original_symbol_index_and_member_identity(self):
        raw = self.retail.fill(TABLE, 4)
        object_bytes = build([(".text", 0x60000020, bytes(8), [(0, 0, DIR32), (4, 0, DIR32)]),
                              (".data", FLAGS, raw, [])], [symbol("_global", 2)])
        layout = {"sections": [{"library": "LIBCMT.LIB", "member_index": 0, "member": "a.obj",
                                "section": 1, "addr": "0x401010"}]}
        copy = Path("tail/libcmt_0000.obj")
        resolver = datasource.Resolver({"_global": TABLE})
        sites = {copy: {(1, 0): ("_global", TABLE + 4), (1, 4): ("_global", TABLE)}}

        def archive(path):
            return [("a.obj", object_bytes)] if path.name == "LIBCMT.LIB" else []

        args = (Path("."), layout, {}, resolver, self.retail, self.regions, [])
        with patch.object(libdata.crt_ident, "archive_members", side_effect=archive):
            self.assertEqual(libdata.placements(*args, tail_sites=sites), [])
            # Metadata from another archive version must not attach to the object at this index.
            layout["sections"][0]["member"] = "other.obj"
            piece, = libdata.placements(*args, tail_sites=sites)
            self.assertEqual(piece["data"], raw)

    def test_data_only_member_comes_from_actual_archive_and_keeps_project_priority(self):
        raw = b"0123456789abcdef"
        uuid = build([(".rdata", FLAGS, raw, [])], [symbol("_IID_A", 1)])
        self.retail.patch(LEAF, raw)
        resolver = datasource.Resolver({"_IID_A": LEAF})

        def archive(path):
            return [("guid.obj", uuid)] if path.name == "UUID.LIB" else []
        with patch.object(libdata.crt_ident, "archive_members", side_effect=archive):
            args = (Path("."), {"sections": []}, {}, resolver, self.retail, self.regions)
            piece, = libdata.placements(*args, [])
            self.assertEqual((piece["object"], piece["data"]), ("UUID.LIB(guid.obj)", raw))
            self.assertEqual(libdata.placements(*args, [{"va": LEAF, "size": 16}]), [])
            self.assertEqual(libdata.placements(*args, [], rejected_extents={(LEAF, 16)}), [])
