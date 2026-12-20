# Changelog

## 1.0.0 · 2026-12-20

- Export complete, deduplicated physical lines from a finished search with an optional header. Preserve unsaved edits, BOM and existing line endings. Esc cancels before commit.
- Detect LF, CRLF and mixed samples. Choose the ending for Enter and paste or convert the entire document on save.
- Protect a document with `-r`, `--read-only`, Ctrl+Shift+R or the status bar lock. Respect the Windows read-only attribute and allow export and Save As while locked.
- Added untitled documents, Save As, reload, recent files and context menus. Recheck file identity on activation and before overwriting the source.
- Added Ctrl+H, F3 navigation, undoable single replacement and cancellable streaming Replace All. Bulk replacement commits all changes to disk after confirmation.
- Added free-space checks, manual encoding selection and two-pass conversion with explicit confirmation for unrepresentable GBK characters.
- Added comma, Tab, semicolon and pipe detection, cell selection and copying, and navigation from a cell to the source row.
- Added rectangular selections and multi-row edits with one undo step. Column operations are limited to 20,000 rows.
- Added system, light and dark themes, portable INI settings and the new [application icon](assets/gigapad.ico).
- Locked the compiler baseline to x86-64 and SSE2. Added dynamic DPI and title bar fallbacks, Unicode path tests and a release disassembly check.

See [benchmarks and usage](README.md), [中文说明](README_zh.md) and [Windows compatibility audit](docs/compatibility.md).

## 0.1.0 · 2026-12-20

- Introduced memory-mapped editing, asynchronous line indexing, CSV preview and background search.
- Hardened input routing and save synchronization. Added [concurrent save tests](tests/test_save_stress.cpp) and [search cache cleanup tests](tests/spill_cleanup.py).
