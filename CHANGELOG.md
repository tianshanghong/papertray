# Changelog

All notable changes to Papertray are documented in this file.

## [0.6.0] - 2026-12-02

### Added
- **27 Searchable International Standard Physical Size Presets** in Crop mode (`ISO/IEC 7810 ID-1` / `ID-2` cards & driver's licenses/bank/medical cards, US/EU/CN-JP business cards, `ICAO 9303 TD3` single & 2-page spread passports, `ANSI X9.100` personal/business checks, 80/58 mm POS receipts, `ISO 269` / `USPS` envelopes, standard photos & passport photos, `US Letter`, `A4`, `US Legal`, and `ISO 216` A5/A6/B5/Statement), exposed via a categorized keyboard-searchable picker (arrow/Enter navigation) and `--crop-preset <key>` CLI flag.
- **Reveal Archived PDF & Direct Open File**: Clicking **Open Archive Folder** highlights the newly archived PDF(s) directly inside the file manager (`org.freedesktop.FileManager1.ShowItems`, with folder fallback), paired with a dedicated **Open File** button and a post-archive **New Document** (`Ctrl+N`) action (and confirmation-free **Clear** once pages are archived).
- **Irreversible Pixel-Burned Redaction** (`R` shortcut, Redact toolbar & overlay) burning solid `#000000` masks into raster pixels after tone whitening and before OCR and PDF/image export.
- **Preview Canvas Zoom & Pan** (`Ctrl+Wheel`, `Ctrl+=`/`Ctrl+-`/`Ctrl+0`, double-click Fit ↔ 200%, drag/wheel pan when zoomed, floating bottom-right Zoom HUD) keeping Crop and Redact overlays pixel-aligned at any magnification.
- **Live Auto-Process Popover & Editable Partial-Override Scan Profiles**: Added a direct scan-bar **Auto-Process** control (`Tone Enhancement`, `Auto-Crop`, `Auto-Deskew`, `Skip Blank Pages`) plus a dedicated **Preset Editor** (`New` / `Edit` / `Duplicate`) allowing all 9 capture & processing parameters to be selectively included or left unchanged, alongside built-in presets (`Document`, `Card / Receipt`, `Photo / High-Res`), 2-line parameter summaries, full hover tooltips, and hardware capability/DPI clamping.
- **ID Card / 2-Up Page Merge** (`Combine 2-Up (ID Front + Back)` / `M` shortcut) placing two prepared items onto a single A4/Letter sheet preserving physical scale, with full Undo/Redo.
- **Multi-Item Flatbed Auto-Split** (`Split Items` / `Split Flatbed Items`) detecting 2–8 distinct cards, receipts, or photos on a white or dark flatbed scan and splitting them into individually cropped, edge-straightened pages sorted in reading order.
- **AI Best-Fit Multi-Level Subfolder Routing & Searchable Tree Picker**: Recursively discovers nested archive subfolders (parent/child/grandchild via bounded BFS) across local and SMB destinations, guides `AiNamer` (`✦ AI` & `✦ Split`) to pick the best-fitting parent or deeper child path without forcing loose matches into wrong leaves, supports nested folder creation (`A/B`), and adds a searchable indented tree picker in Archive Details.
- **Unsaved Draft Crash Recovery** with debounced session auto-saving (`session.json` + durable page copies) and a startup Restore/Discard banner.
- **Optional AES-256 PDF Password Protection** via `qpdf` (`Password Protect PDF` toggle in Archive Details using a session-only password never written to disk, plus `--password <pw>` CLI flag).
- **Copy OCR Text & Export Page Image** (`Copy Page Text (OCR)`, `Copy Document Text (OCR)`, and `Export Page Image...` as PNG/JPEG with all enhancements, crop, and redactions applied).
- **Native Hardware Duplex ADF Auto-Detection & PDF `/Info` Metadata** (`2-Sided (Auto)` and `--duplex` CLI flag when hardware supports `ADF Duplex`, plus writing `Title`, `Author`, `Subject`, `Creator`, and `CreationDate` into exported PDFs across OCR and non-OCR paths).

### Changed
- **Compact `From / Party` Autocomplete & History Popover**: Replaced the always-visible multi-row recent-party chips with an inline autocomplete dropdown and `▾` history menu supporting up to 20 entries, live keyboard filtering (`↑`/`↓`/`Enter`/`Esc`), single-item removal (`✕`), and clear-all, freeing ~68px of vertical space in Archive Details. Saved recent parties are also passed to AI naming and splitting so recurring organizations keep consistent spelling across archived PDFs.

### Fixed
- **Strict WYSIWYG Preview vs. Exported PDF**: Defaulted `ocrAutoRotate` (**Auto-rotate sideways pages**) and `ocrDeskew` (**Extra tilt fix during OCR**) to off so exported PDFs match Papertray's live preview out of the box, added a clear Settings note explaining that both options run only during OCR export, and tracked analyzed pages (`autoDeskewChecked`) so already-straight pages checked by Papertray auto-deskew are never re-tilted by `ocrmypdf --deskew` during OCR.
- **Per-Document AI Subfolder Routing Across Tasks**: Isolated per-document subfolder selections onto `DocMeta` and reset workspace subfolder state on `Clear`, preventing previous document subfolders from blocking automatic best-fit subfolder selection on subsequent scans or after deleting all pages.

## [0.5.8] - 2026-12-01

### Added
- Interactive **Crop** mode (`C` shortcut) with 8-handle bounding-box editing, drag-to-move, drag-outside-to-draw, live physical dimension badge (`mm` / `in`), and exact cropped physical PDF page sizes.
- Physical size presets (`Free`, `#10 Envelope`, `DL Envelope`, `Check`, `4×6" Photo`, `A5`, `Custom`), manual `W × H` dimension inputs with `⇄` orientation swap, persisted `mm` / `in` unit toggle, and batch `Apply to Doc` / `Apply All` with full Undo/Redo and rotation synchronization.
- Smart **Auto-Crop** (`Auto-Crop`, `Auto-Crop All`, opt-in **Auto-crop scanned pages** setting, and `--auto-crop` / `--no-auto-crop` CLI flags) supporting dark-lid and white-bed flatbeds, bezel/dust filtering, zero-white-border solid-sheet trimming, and full-page Letter/A4 guard.
- Paper-edge auto-straightening (`PageEnhancer::detectPaperEdgeSkewAngle`) integrated into `Auto-Crop` (single atomic Undo) and `Deskew`, plus an integrated live tilt slider (`0.1°` step with `6×6` alignment grid) directly inside Crop mode.

## [0.5.7] - 2026-11-30

### Added
- `Archiver::displayDestination()` shortens paths under `$HOME` to `~` / `~/...` in the UI and CLI status output.
- Packaging scripts `scripts/build-deb.sh` and `scripts/build-tarball.sh`, plus automated multi-arch (`amd64` / `arm64`) `.deb`, `.tar.gz`, and `SHA256SUMS.txt` GitHub Release workflows.
- `aur/PKGBUILD` and `aur/.SRCINFO` for Arch User Repository publishing.
- Updated `README.md` with comparison matrix, distribution install instructions, tested scanners section, `CHANGELOG.md`, GitHub issue templates, and `assets/social-preview.png`.

## [0.5.6] - 2026-11-30

### Changed
- Unified button chrome, height tokens (`34px` / `28px` / `22px`), icon-only button sizing, `ghost-danger` card remove icons, and corner radii across all panels and dialogs.
- Replaced the `Archive Root` default entry with an explicit `Subfolder (optional)` header and `None (save directly here)` default, moved the `SMB`/`LOCAL` tag into the Destination card as a borderless status pill, and formatted OCR languages with human-readable names under `Searchable OCR (PDF/A)`.
- Reworded `Background Cleanup` to `Dust & Shadow Cleanup` (`Off`, `Hidden OCR copy only (Recommended)`, `Apply to saved PDF pages too`).
- Cleared `QT_QPA_PLATFORMTHEME` in headless CLI mode and `bin/test` to prevent GTK3 display warnings in offscreen sessions.

## [0.5.5] - 2026-11-30

### Added
- Built-in one-click OCR language browser and `tessdata_fast` downloader inside Settings (`~/.local/share/papertray/tessdata/`), symlinking system tessdata entries and injecting `TESSDATA_PREFIX` without requiring root.

## [0.5.4] - 2026-11-30

### Changed
- Overhauled Settings with clickable multi-language OCR chips, plain-language options with one-line explanations, live filename template preview, and an SMB "Open in Files to Sign In" action.
- Normalized GVFS SMB FUSE paths (`/run/user/<uid>/gvfs/smb-share:...`) into canonical `smb://...` URIs and closed stdin on `gio` commands so unauthenticated mounts fail fast instead of stalling.

## [0.5.3] - 2026-11-29

### Fixed
- Fixed non-TTY whitespace splitting for `agy models`, avoided persisting failed model sentinel lookups, and removed slow multi-turn tool schema overhead so `agy` single-turn naming finishes in ~2–3s.

## [0.5.2] - 2026-11-29

### Changed
- Renamed project to **Papertray** (`papertray` binary, `main` branch, MIT license, icon & `.desktop` file, GitHub Actions CI).
- Added locale-aware default OCR language selection and enriched subprocess `PATH` lookup.

## [0.5.1] - 2026-11-29

### Changed
- Refactored settings (`AppSettings`) and document workspace (`Workspace`) into dedicated modules, hardened `Archiver`, `Scanner`, and `AiNamer`, and expanded unit test coverage.

## [0.5.0] - 2026-11-29

### Added
- Scan enhancements (auto/manual deskew, paper whitening, Crisp B&W, blank-page detection), copy-PDF-to-clipboard (`Ctrl+Shift+C`), and Save As export (`Ctrl+Shift+S`).
