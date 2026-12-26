# exelink: link the whole executable at the original's addresses

These tools link every object built from `src/` into one `gamemd.exe`, with each matched
function at its original address, and compare the result with the original section by section.
They answer two questions the per-function checker cannot: does the matched code still sit
where the original has it once everything is linked together, and how much of the executable
already comes from source?

Four levels, each a superset of the last:

| level | command | what you get |
|---|---|---|
| stub link | `link.py` | Every object linked with LINK 6, with `/ORDER` laying `.text` out in the original's order. Each function no matched row provides is an int3 stub of its original size. `mapcheck.json` reports, for every matched function, its linked address against its manifest address, and the first place the layout drifts. The image does not run. |
| hybrid | `link.py --hybrid` | An image meant to run (it was not run for this port). Unmatched code, gaps, `.rdata`, `.data`, the import tables and `.rsrc` take the original's bytes. Every reference in matched code is pinned to the address the original uses, and the CRT, COMSUPP and LIBCPMT tail is laid out as the original's. `compare.json` compares every section with the original. |
| source data | `link.py --hybrid --source-data --search-literals` | Data the objects define (globals, vtables, RTTI, literals, initialiser tables, import records, library data) comes from the objects and archives wherever its bytes and relocation targets equal the original's. |
| source resources | `link.py --hybrid --source-data --search-literals --source-resources` | Compiles `src/resources/gamemd.rc` with VC6 `RC.EXE` and `CVTRES.EXE` and swaps verified Win32 dialog, menu, version and string-table leaves into `.rsrc`, keeping only uncommitted icon and cursor art from the player's exe. |

## Running it

Run the toolchain setup first (`tools/setup_toolchain.sh`), and put your exe at `orig/gamemd.exe`
as for the checker.

```sh
uv run tools/exelink/build.py --jobs 4        # src/ -> build/exelink/obj
uv run tools/exelink/prepare.py --objdir build/exelink/obj
uv run tools/exelink/link.py --hybrid --source-data --search-literals --source-resources
```

- `prepare.py` writes everything the link reads to `build/exelink/inputs/`, derived from `data/`
  and your exe: the manifest, the function map's slots, the exe's RTTI graph, and the library
  tail (from the toolchain's own `LIB/`). It also writes `build/exelink/gamemd_1001.exe`, your
  exe with the post-link changes in `data/exe_patches.csv` put back. Every comparison is
  against that file, so the target is retail 1.001 whichever build you own.
- `build.py` compiles exactly as `tools/check.py` does, plus `/Gy`. `/Gy` puts every function
  in its own COMDAT so `/ORDER` can place it; it changes how code is packaged, not the code.
  Archived `.asm` objects get `comdatize.py`, which marks their `.text` a COMDAT keyed on the
  routine at offset 0.
- `src/asmdata/` contains archived data-only assembly objects. The function checker skips them.
  The source-data link checks their compiled data against the original at the addresses
  recorded in `data/names.csv`.
- Everything written goes under `build/exelink/` and contains bytes of the original: never
  commit it. `link.py` refuses an `--out` outside it.
- `export_map.py OUT.csv` writes a symbol map after a source-data link: address, decorated
  name, size and kind for every matched or reconstructed function and every data piece placed
  at its original address. It holds no bytes of the original, so it can be shared.

## How it keeps the image honest

- **Only bodies that equal the original are placed.** A matched row whose compiled bytes differ
  from the original outside relocation sites gives its slot back to the original's bytes, and
  is listed in `link_report.json` (`hybrid_rows_demoted_to_retail_bytes`). In an assembly
  object, every routine must also sit at the offset the original has it at.
- **Reconstructed assembly is placed like a match.** `prepare.py` adds the rows
  `data/progress.csv` records as `RECONSTRUCTED` (`src/ra2asm/`, rebuilt from the exe) to the
  manifest's, and `build.py` retires an archive object's own copy of each routine `src/ra2asm/`
  rebuilds (a static in a section of its own, which `/OPT:REF` drops), so the routines after it
  in the archive's object start a placeable section of their own.
- **References are pinned from the original, not from names.** `pindata.py` reads each
  relocation site of each placed matched function in the original: the dword there, less the
  object's addend, is where the original's reference goes. A name with one address everywhere
  is pinned once. A name the original keeps per module (a COMDAT, a file-local, an inline body
  each module kept its own copy of, a const that a header defines with external linkage) is
  pinned per object. A name whose sites disagree is pinned site by site. No external symbol
  table is needed or read.
- A row in `data/vtable_slot_aliases.csv` can resolve an otherwise unknown
  vtable target to an existing matched body. Its offset is in bytes from the
  first virtual slot. The alias applies only to the named vtable, offset and
  symbol, and the source-data link still checks the target address against the
  original before placing the table.
- **A definition nothing else places takes its address from the field that points at it.** When a
  placed data piece points at a definition in its own object that has no other known address, the
  original's dword there, less the addend, gives that address. The definition is then checked
  against the original like any other, and the piece pointing at it is placed only if it is.
- The source-data link also uses the import libraries and the CRT, C++ runtime and UUID
  archives. It converts short imports to COFF with VC6 `LIB /CONVERT /LINK50COMPAT`,
  places each verified thunk with its IAT relocation, and orders the import records at
  the addresses identified by the original's import directory. LINK resolves each RVA
  against a section-relative symbol. A differing import hint stays retail fill.
- For archive data, a section needs an address established by a symbol binding, a reference
  from placed code, or a verified pointer from a placed table. Archive payloads retain
  their addends and relocations. A virtual BSS contribution reserves its declared extent.
  The placement report identifies each library member, and the section comparison checks
  the resulting image.
- For plain `.rdata`, `.data`, and virtual `.bss`, a zero gap can come from the next
  contribution's compiled COFF alignment. A slice inside a plain section inherits only the
  alignment its offset guarantees. COMMON symbols use VC6's size-based alignment up to 32
  bytes. The hybrid object omits an eligible gap entirely and carries the incoming piece's
  alignment flag. `placement.json` shows these gaps as separate `LINK alignment before`
  ranges, so symbol extents still describe the object bytes or BSS reservations.
- The same report identifies INT3 bytes supplied by the incoming code contribution's LINK
  alignment. Compiler padding already present in a matched function section stays with that
  section when its bytes match. Resource template payloads rebuilt by RC can also carry
  CVTRES trailing zero alignment up to the next physical leaf or the section end.
- Equivalent archive COMDATs at the same address share one placement after checking the
  key, extent, raw payload, alignment and resolved relocation targets. Verified DIR32 chains
  in the selected CRT members also identify RTTI and exception tables. Placement credits
  require a successful link, matching section addresses, sizes and bytes, and matching
  function and library-tail addresses in the native map.

- **The linker resolves everything.** There is no `/FORCE`. A name no placed code explains
  gets a stub, and `link_report.json` lists every one.

## Current result on `codex/local-development`

Measured with the pinned toolchain (`tools/setup_toolchain.sh`, VC6 SP3 + MASM 6.15):

- `LINK` exits 0 with 0 unresolved symbols, 0 duplicates, 0 drift events, 0 stubs and 0 demoted rows: all 19,313 ordered engine/assembly entries and all 923 library-tail entries sit at their retail addresses, with 371 import thunks linked.
- `.text` (`4,060,045` B): `3,970,328` B (`97.79%`) project + `89,717` B (`2.21%`) library = **100.00% (`0` B retail fill)**.
- `.rdata` (`196,724` B): `182,396` B (`92.72%`) project + `14,328` B (`7.28%`) library = **100.00% (`0` B retail fill)** (including `9,628 / 9,628` B `.idata` and `92 / 92` B PE debug directory).
- `.data` (`3,570,660` B): `3,556,596` B (`99.61%`) project + `14,064` B (`0.39%`) library = **100.00% (`0` B retail fill)** (including `100.00%` `.CRT$X*` initialiser/terminator tables and `.bss`).
- `.rsrc` (`98,600` B): `92,764` B (`94.08%`) project from `src/resources/gamemd.rc` + `5,836` B (`5.92%`) `RC`/`CVTRES`-compiled icon/cursor art unpacked from the player's executable at build time = **100.00% (`0` B retail fill)**.
- Total across all four sections (`7,926,029` B): **`7,802,084` B (`98.44%`) project + `118,109` B (`1.49%`) library + `5,836` B (`0.07%`) compiled art = 100.00% (`0` B retail fill, `0` differing bytes)**.

## Result at upstream `3814b14`

This was measured with the EA app exe and a VC6 install other than the one
`tools/setup_toolchain.sh` fetches (the same `C1`, `C1XX`, `C2`, `LINK`, `LIB` and `CVTRES`, but
different headers and MASM):

- The stub link places every one of the manifest's 18,974 addresses at its address, with no drift:
  18,954 as entries of their own, and 21 assembly routines inside their object's entry.
- The hybrid image has `.text`, `.rdata`, `.data` and `.rsrc` byte-identical to retail 1.001.
  80.05% of `.text` comes from compiled source and 2.15% from the toolchain's libraries.
- With source data the four sections are still identical, and 73.78% of all their bytes
  (8,391,297) come from source.
- Seven rows were demoted to the original's bytes:
  - `0x5A6510`, `0x640A40`, `0x64DEA0` and `0x66D530` don't match under this header set
    (`tools/check.py` agrees), so they should place on the pinned toolchain.
  - `0x7C60C0` is the first routine of `isoasm.asm`, which no row claims.
  - `0x7C6D40` (`_ASM_UnVQ_4x2`) and `0x7C8110` (`_OLD_VQA_LCW_Uncompress`) are each assembled
    one byte away from where the original has them inside their object. Each routine matches
    on its own, so check whether the pinned MASM does the same.

The PE headers are not compared: the linker writes its own (timestamp, checksum, debug
directory). Whole-file identity is the next step, not something this claims.

## What the link found in the source

`link_report.json` lists these so they can be fixed in the source. The link works around them
meanwhile:

- `include/geometry.h` defines 14 constants (`ONE_RAD`, `CELL_NONE`, `COORD_NONE` and others)
  that `include/globals.h` declares `extern`, so each of the 55 objects that includes both
  defines them with external linkage. LINK refuses that (LNK2005). The original has a separate
  copy per module, as file-local constants would give.
- `RandomStraw::~RandomStraw` is defined out of line in both `src/rle.cpp` and
  `src/rndstraw.cpp`, and `WWMouseClass::~WWMouseClass` in both `src/wwmous.cpp` and
  `src/wwmouse.cpp`.
- `data/functions.csv` lists `0x005F5B4C` as a 1-byte function. It is one `nop` of padding
  (`data/attempts.csv` says so too), and as a function it shrinks `ObjectClass::Paradrop`'s
  slot. `prepare.py` leaves padding-only entries out of the layout and prints them.

## Files

| file | role |
|---|---|
| `build.py`, `prepare.py`, `link.py`, `paths.py` | the driver and the inputs |
| `stubgen.py` | plans the layout: providers, stubs, fillers, renames, the `/ORDER` file |
| `pindata.py` | derives every pinned address from the original's relocation sites |
| `hybrid.py` | the original's data as an object; checks and trims compiled bodies |
| `datasource.py`, `rttimap.py` | source data: which data pieces equal the original's, and RTTI names |
| `import_thunks.py`, `idata.py`, `libdata.py` | archive-backed thunks, PE import records and library data |
| `taillink.py`, `tail_layout.py`, `crt_ident.py` | find and order the library tail |
| `mapcheck.py`, `compare_image.py` | the address check and the section comparison |
| `export_map.py` | the shareable symbol map (address, name, size, kind) |
| `coffgen.py`, `comdatize.py`, `implib.py`, `binkw32.def`, `link_diag.py`, `coff_equivalence.py`, `verify_vtable.py`, `verify_relocations.py` | COFF reading and writing, the Bink import library, LINK plumbing |

The `test_*.py` files run with the rest of `tools/` (`python -m unittest discover -s tools`).
The LINK probes run when Wine and the toolchain are installed.

## Origin and licence

Ported from the link pipeline of [gagarin](https://github.com/r-melvin/gagarin), another
matching decompilation of the same executable. Its author contributes it here under the MIT
licence. The `M1`/`M2`/`M3` that some comments mention are
gagarin's names for the stub link, the hybrid image and source data.

Five independent tests by MiaoGua use [MITNC-1.1](../../LICENSE.MITNC).
Their headers carry `LicenseRef-MITNC-1.1`. See the [file list](../../LICENSE).
