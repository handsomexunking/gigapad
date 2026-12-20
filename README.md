<img src="assets/logo.png" width="88" alt="GigaPad">

# GigaPad 1.0.0

English · [简体中文](README_zh.md)

GigaPad is a single-file Windows 10/11 x64 editor for opening, searching and editing multi-gigabyte text files and inspecting CSV data in a read-only grid.

[![Release v1.0.0](https://img.shields.io/badge/Release-v1.0.0-1763b6)](https://github.com/handsomexunking/gigapad/releases/tag/v1.0.0) [![Windows 10 / 11 x64](https://img.shields.io/badge/Windows-10%20%2F%2011%20x64-2563a7)](https://github.com/handsomexunking/gigapad/releases/latest/download/gigapad.exe) [![420.5 KiB](https://img.shields.io/badge/Size-420.5%20KiB-117864)](https://github.com/handsomexunking/gigapad/releases/latest/download/gigapad.exe) [![Downloads](https://img.shields.io/github/downloads/handsomexunking/gigapad/total?label=Downloads&color=117864)](https://github.com/handsomexunking/gigapad/releases) [![MIT](https://img.shields.io/badge/License-MIT-6654ab)](LICENSE)

**[Download GigaPad for Windows x64](https://github.com/handsomexunking/gigapad/releases/latest/download/gigapad.exe)** · [SHA-256 checksum](https://github.com/handsomexunking/gigapad/releases/latest/download/SHA256SUMS.txt) · [Release notes](https://github.com/handsomexunking/gigapad/releases/latest)

No installation required. The interface is in Simplified Chinese. [Changelog](CHANGELOG.md) · [Windows compatibility audit](docs/compatibility.md)

## Try it

Open `gigapad.exe`, press **Ctrl+O** or drop a file onto the window. From the folder containing the executable, you can also run `.\gigapad.exe "D:\data\orders.csv"`. Files open as plain text. A `*` in the title marks unsaved changes. **Ctrl+S replaces the file at its original path**. Use a copy for your first test.

**Ctrl+Shift+C** pins the header and aligns the visible columns. Here the first data row on screen is physical line 12,000,000.

![CSV view with the header above line 12,000,000 and quoted commas in product names](docs/images/csv.png)

**Ctrl+H** opens Find and Replace in the source text. The amber selection shows the first of 1,748,735 matches for `USB-C hub` in a 2 GiB UTF-8 file.

![Find bar, match count and highlighted text in a real 2 GiB file](docs/images/search.png)

Both screenshots show the same synthetic shipment data. The benchmarks use separate files.

## Filter a file safely

~~~powershell
.\gigapad.exe -r "D:\data\orders.csv"
.\gigapad.exe "D:\data\orders.csv" --read-only
~~~

Either flag works before or after the path. **Ctrl+Shift+R** or the status bar lock toggles protection. The title shows `[只读]` when locked. You can still navigate, copy, search, export and reinterpret the encoding. Use **Ctrl+Shift+S** to continue in an editable copy. Files with the Windows read-only attribute start locked and stay locked while that attribute is set.

Press **Ctrl+F**, enter a query and wait for the search to finish. Choose **导出命中行** in the bar or main menu. Including line 1 defaults to Yes for CSV, TSV and searches started from the grid. Each matching physical line is written once in source order, even if the header matches. A match spanning lines includes all lines it touches. This works on physical lines even inside a quoted CSV field.

Export reads the current text including unsaved changes. It preserves the BOM, encoding, original line endings and complete long lines beyond the 16 KiB preview. Choose a different file. The source and its undo history stay open. Esc cancels before commit. The status bar reports lines, bytes and elapsed time.

## Editing and saving

- **Files.** Start typing in an empty window. Ctrl+S asks for a path for an untitled document. Use the top-left menu for recent files, reload, encoding and theme. Opening, dropping, reloading, creating or closing prompts you to save, discard or cancel when there are edits.
- **Find and replace.** Ctrl+H opens two fields. Tab switches between them. Enter in the replacement field replaces the current match as one undoable edit. Replace All always asks for confirmation and streams a new file to disk, even for a short query. It includes unsaved changes and clears undo history on success. Replacement text is literal, including in regex mode. Wait for the complete hit count before replacing all.
- **Line endings.** GigaPad samples up to 64 KiB or 200 breaks. Mixed files use the majority ending for Enter and paste, including column paste. Ties use the first break. Blank files and samples without a break default to CRLF. Click LF, CRLF or Mixed in the status bar to change future input only, or stream a full conversion with Save or Save As. Ordinary saves preserve existing breaks. Conversion leaves isolated CR bytes alone.
- **Disk space.** Save, Save As, export, conversion and Replace All check the destination volume before creating a sibling temporary file. Reserve the output size plus 2% rounded up, with a minimum margin of 16 MiB and maximum of 64 MiB. Esc cancels before the final commit. The original file remains intact if the operation is cancelled.
- **Encoding.** Click the encoding in the status bar. Reinterpret reopens the source bytes without converting them. Convert and Save or Convert and Save As first scan for output size and count characters GBK cannot represent. Confirm explicitly to substitute `?` or cancel and choose a Unicode format. UTF-16LE output includes a BOM.
- **CSV.** The first 64 KiB inform the delimiter choice. Use the dropdown to choose comma, Tab, semicolon or pipe. Click a cell to see its row, column and header. Ctrl+C copies the parsed value, including unescaped double quotes. Right-click to copy a physical row or edit the row in text view.
- **Columns.** Alt+drag or Alt+Shift+arrows creates a rectangle. CJK wide characters occupy two columns. Type or paste one value on every row, or paste one line per selected row. Ctrl+Z undoes the whole operation. Column operations allow 20,000 rows, 8 MiB of UTF-16 clipboard data and 16 MiB of inserted bytes. Rows exceeding the 16 KiB display slice cannot be edited as a rectangle.
- **Portable settings.** System, light and dark modes are available from the menu. `gigapad.ini` stores window geometry, zoom, theme and up to ten recent paths beside the executable. If that location is read-only, settings fall back to `%APPDATA%\GigaPad\gigapad.ini`. The app reads the Windows theme preference and writes no registry settings. Recent paths are plain text. Distribute the executable alone.
- **External changes.** On activation the app compares file identity, timestamp and size. Reloading asks before discarding unsaved edits. A changed source blocks saving over it. The read-only mapping permits renames, but Windows can deny in-place writes or removal of a mapped file. Keep backups and avoid simultaneous writers.

## Local measurements

| Local run with 1.0.0 | UTF-8 | GBK |
| --- | ---: | ---: |
| 1 · First 60 lines decoded | 0.721 ms | 0.651 ms |
| LF count | 26,023,497 | 27,349,190 |
| Full index | 2.997 s | 2.922 s |
| Core peak working set | 6,660,096 B | 6,791,168 B |
| Slowest individual edit, undo or redo | 0.2101 ms | 0.1274 ms |
| 2 · File open to first frame | 48.206 ms | 41.909 ms |
| Process launch to window response | 263.6 ms | 108.3 ms |
| GUI peak working set through scrolling | 53,293,056 B | 53,616,640 B |
| Save and remap | 2.846 s | 2.710 s |
| 3 · Case-sensitive literal hits | 26,023,495 | 27,349,188 |
| Full scan including hit storage | 2.401 s | 2.295 s |
| Frequent literal throughput | 894.6 MB/s | 935.8 MB/s |
| Mixed-language throughput | 1,306.4 MB/s | 1,299.1 MB/s |
| Search test peak working set | 7,266,304 B | 7,634,944 B |
| Literal / regex cancellation to join | 0.485 / 0.179 ms | 0.324 / 0.372 ms |

Measured on 2026-12-20 with Windows 11 x64, an Intel Core Ultra 5 225H, 32 GiB RAM, an NVMe SSD (NTFS) and 200% display scaling. Each column reports one run of the Stage 1–3 suites per encoding with newly generated 2 GiB CSVs. Unbuffered writes reduce cache warming. OS and drive caches were **not flushed**. Searches follow indexing and can benefit from cached reads. Results depend on data, hardware and system load.

1. **Core.** Timing starts at document open and ends after decoding 60 rows. The benchmark scrolls while indexing and reads another 2,000 random screens. A separate 100,000-step comparison against `std::string` found zero differences across 60,040 edits, 34,659 undos and 5,301 redos.
2. **Desktop.** File timing ends at the first successful Direct2D `EndDraw` after graphics initialization. Launch timing includes initialization and polling until the title is visible to the test and `WM_NULL` returns. The save test checks the inserted prefix and hashes every remaining byte.
3. **Search.** Decimal MB/s includes storing all hits for `sample`, then a case-insensitive scan for `杭州,"测试, SaMpLe`. Both are literal queries. Regex performance depends on the expression. Peak working sets are per process.

The additional 2 GiB UTF-8 desktop test jumped to line 20,000,000 during indexing, started a search and cancelled it. The process peaked at 59,514,880 B.

The Stage 5 replacement test streamed 2,097,152 matches in a 2 GiB file. Cancellation at 5% left every input byte unchanged. A second run produced 2,153,775,104 bytes verified on disk and after remapping. Peak working set for the native Stage 5 test process was 13,881,344 B.

**Search and export.** On a separate 2 GiB UTF-8 CSV, the case-sensitive search for `needle` took **1.888 s**. It found 8,388,608 hits on 4,194,304 lines. Export took **3.213 s** including sizing, preflight, flushing and commit. The combined **5.101 s** starts after opening the document and excludes the subsequent byte comparison of the 536,870,912-byte output. Peak working set through commit was **17,256,448 B** in the native test process. The fixture used buffered writes with no cache flush. Cancelling a second export at 48% left no partial file and the input passed full verification.

## Controls

| Action | Keys or gesture |
|---|---|
| New / Save As | Ctrl+N / Ctrl+Shift+S |
| Open / save | Ctrl+O or drop a file / Ctrl+S |
| Toggle read-only lock | Ctrl+Shift+R or click the lock status |
| Export matching lines | Ctrl+F, then 导出命中行 after search completes |
| Choose or convert line endings | Click the line ending next to the encoding |
| Place caret / select | Click / drag, Shift+click or Shift+navigation |
| Move / page | Arrows / PageUp, PageDown |
| Line start or end / file start or end | Home, End / Ctrl+Home, Ctrl+End |
| Insert line break or tab / delete | Enter, Tab / Backspace, Delete |
| Select all / copy / cut / paste | Ctrl+A / Ctrl+C / Ctrl+X / Ctrl+V |
| Undo / redo | Ctrl+Z / Ctrl+Y or Ctrl+Shift+Z |
| Scroll vertically / horizontally | Wheel / Shift+wheel or horizontal wheel |
| Zoom 60–300% / reset | Ctrl+wheel, Ctrl+plus, Ctrl+minus / Ctrl+0 |
| Toggle CSV | Ctrl+Shift+C, toolbar CSV button or left edge of status bar |
| Scroll in CSV | Arrows and PageUp/PageDown. Home/End scroll sideways. Ctrl+Home/End scroll vertically |
| Rectangular selection | Alt+drag or Alt+Shift+arrows |
| Cell or row actions / text actions | Right-click a cell / right-click the text area |
| Find and replace | Ctrl+H, Tab switches fields, Enter in the second field replaces one |
| Find | Ctrl+F. Toggle case with Aa and regex with 正则 |
| Next / previous match | Enter / Shift+Enter in Find, or F3 / Shift+F3 to repeat Find |
| Jump to a physical line | Ctrl+G, one-based 64-bit line number, Enter |
| Cancel search or pending jump | Esc or × on the bar |

Find starts after 300 ms of inactivity or on Enter. A jump beyond the indexed prefix waits for the index. Closing Find keeps the selected text, so typing in the editor replaces the hit. Editing, saving and opening another file stop the current search.

## How it works

~~~text
Win32 + Direct2D / DirectWrite
    └─ Document ─┬─ Piece Table ─┬─ MappedFile (read-only)
                 │               └─ Append buffer + undo/redo
                 ├─ LineIndex (worker) ── private mapping
                 ├─ Search (worker) ───── logical spans + private mapping
                 └─ Viewport ──────────── decoded text / CSV
~~~

- **Open.** Read-only memory mapping uses independent 1 MiB windows. A foreground pass covers up to 200 lines or 256 KiB. The index worker adds sparse checkpoints every 1,024 line feeds and at block boundaries of at most 64 KiB. The GUI draws visible rows using system fonts.
- **Edit.** A randomized balanced tree tracks original spans and appended bytes, including their line counts. Undo and redo swap subtrees. Document positions use 64-bit byte offsets in the source encoding.
- **Find.** SSE2 filters literal candidates in overlapping 256 KiB blocks across piece boundaries. The regex engine carries state between blocks. Hits are non-overlapping. Full pages of 4,096 offsets are compressed into a temporary file created with `FILE_FLAG_DELETE_ON_CLOSE`. Dense queries need free space in the Windows temporary directory.
- **Save.** Stop and join searches. Stream to a sibling file, call `FlushFileBuffers` and close it. Join the indexer and release the original mapping and handles. Replace the path with `MoveFileExW` using replace-existing and write-through flags, then remap and reindex. [Concurrent save tests](tests/test_save_stress.cpp) compare the file on disk and the remapped document byte for byte.

## Limits

- CSV is read-only. Switch back to edit. Only the header and visible rows are parsed. Quoted commas, doubled quotes and empty fields are supported. Widths may change on scroll. Quoted newlines can be joined within the viewport. Jumping into the middle of a multiline field can misalign the record.
- The viewport decodes 16 KiB slices per physical line. Text follows the caret into later slices and can show byte columns. CSV can truncate long lines. LF separates lines and CRLF displays as one break.
- Encoding detection samples up to 64 KiB for UTF-8 with or without BOM, UTF-16LE, GBK and GB18030. ASCII-only prefixes can be ambiguous. Copy or cut is limited to 8 MiB of source bytes. Paste accepts up to 8,388,608 UTF-16 code units.
- Regex supports `.`, line anchors `^ $`, ranges such as `[a-z]` and `[^0-9]`, `\d \w \s` and their uppercase complements, `\r \n \t` and `* + ? {n} {m,n} {m,}`. Try `GP-\d{5}`. Empty matches are ignored. Groups, alternation, lookaround and backreferences are unsupported. Queries allow 4,096 UTF-16 units and up to 256 expanded regex tokens.
- Save needs space for a full copy, suspends editing and clears history on success. Keep backups. An interrupted save or failed recovery may leave a sibling `.gp-tmp-*` file. Power failure and simultaneous writers during the final rename are outside test coverage.

## Build and verify

Put the x64 w64devkit `bin` directory on PATH. The tested toolchain uses GCC 16.2.0 and GNU Make 4.4.1. From the repository root run

~~~powershell
make release
.\build\gigapad.exe
~~~

`windres` embeds the checked-in icon, version information and PerMonitorV2 manifest. The build statically links the C++ runtime and checks the x64 GUI subsystem, Windows DLL allowlist and size below 500 KiB. Only `build/gigapad.exe` is needed to run. Building the release requires no Python, CMake or package manager.

For the full suite use Python 3.11+, an interactive Windows desktop, a sparse-file capable volume and at least 5 GiB of free space. Run each target separately. `make clean` removes the entire `build/` directory.

~~~powershell
make test
make stage1
make stage2
make stage3
make stress
python tests/gui_stage3.py --large
make stage5
make stage5_5
~~~

`make test` covers the core, including sparse offsets above 4 GiB and locked-file recovery. Stages 1–3 run the core benchmark, desktop save tests and CSV/search tests respectively. `make stress` runs 36 concurrent save cycles, a forced termination test for search spill files and a GUI input-routing regression. The large GUI run exercises a jump to line 20,000,000 and cancellation. `make stage5` runs replacement, conversion, grid, column, file and configuration regressions, then disassembles the executable. `make stage5_5` verifies export and cancellation on 2 GiB, line endings, read-only input routing, clipboard and Save As.

[MIT license](LICENSE)
