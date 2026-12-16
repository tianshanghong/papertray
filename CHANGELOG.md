# Changelog

All notable changes to Papertray are documented in this file.

## [0.7.2] - 2026-12-15

### Added
- **Common Envelope & ISO 216 Scan Page Sizes**: Added 7 envelope sizes (`Env10`, `Env9`, `Env6_75`, `Env6x9`, `DL`, `C5`, `C6`) and 3 ISO 216 paper sizes (`A6`, `B5`, `A3`) to the scan-bar page size selector, Scan Profile **Preset Editor**, and headless `--size` CLI flag (15 page sizes total with hardware boundary clamping and CLI aliases across all 10 UI languages).
- **Expanded Envelope & ISO 216 Physical Crop Presets (41 Total Presets)**: Expanded the Crop mode **Envelopes** category and `--crop-preset` CLI flag from 4 to 15 international envelope standards—adding US #9 (`env9`), US #6¾ (`env6_75`), Monarch (`env_monarch`), 6×9 Catalog (`env_6x9`), 9×12 Catalog (`env_9x12`), A7 Greeting (`env_a7`), A2 Invitation (`env_a2`), ISO C4 (`c4`), ISO C6/C5 (`c65`), ISO B6 (`b6_env`), and Japanese Chou #3 (`env_chou3`) alongside existing US #10, DL, C5, and C6—and added ISO 216 `A3`, `B4`, and `B6` paper presets (plus corrected the EU business card standard label to `EU 85×55 mm`), bringing total searchable physical crop presets to 41 across all 10 UI languages.

## [0.7.1] - 2026-12-15

### Added
- **Multi-Document Subfolder Inheritance, `Apply to All` & Per-Document Visibility**: Manually splitting a document (`S` / scissors) now inherits the parent document's selected subfolder, and AI split (`✦ Split`) preserves a single-document pre-split subfolder whenever a split item has no AI subfolder match. Added an **Apply to All** button beside **Subfolder (optional)** in multi-document mode, an inline amber notice when documents in the batch target different folders, and per-document destination folders in document-switcher chip tooltips across all 10 translations.

### Fixed
- **Accurate Multi-Folder Batch Archiving Status**: `Archive All X PDFs` now inspects every archived file's actual parent directory instead of only the last document, clearly reporting `Archived N PDFs across M folders (...)` whenever a split batch writes to multiple folders while keeping the single-folder message when all documents share one destination.
- **Multi-Folder `Open Archive Folder` & Batch `Copy N PDFs`**: Added `Archiver::fileManagerRevealGroups()` so **Open Archive Folder** reveals archived PDFs across each target folder via `org.freedesktop.FileManager1.ShowItems` (or falls back to their lowest common ancestor folder), and upgraded post-archive clipboard copying (`Copy N PDFs`) and Wayland `wl-copy` exit handoff to copy every PDF in the archived batch instead of only the last file.

## [0.7.0] - 2026-12-02

### Added
- **Standalone Saddle-Stitch Booklet Workflow & Responsive 2-Step Large-Canvas Booklet Studio**: Unfold center-stapled mail booklets (credit card policies, insurance brochures) through a dedicated end-to-end **Booklet** workflow separated from sticky scan presets:
  - Added a unified **`[Scan | ▾]`** primary capture split control (keeping **Scan Booklet...** and **Scan Back Sides** under capture with explanatory subtitles while moving post-capture **Unfold Booklet**, **Scan Back Sides & Interleave**, and **Interleave Fronts & Backs** into a sectioned **`⋯`** Page Tools menu so the secondary scan strip holds pure scanner settings) plus an interactive 3-step **`BookletScanGuideDialog`** (state-reactive vector diagrams for removing staples, preserving stack order, and loading upright vs. sideways spreads into the feeder, plus choosing **Cover First / Center First** and **Auto / Upright (0°) / Sideways (90°)**), running a one-shot safe booklet capture (`ADF`, `2-Sided`, `300 DPI`, `Auto-Deskew`, `Auto-Crop = Off`, `Skip Blank Pages = Off`, `Original` tone) without altering the user's active scan preset and launching Booklet Studio automatically on completion.
  - Built **`BookletSplitDialog`** as a responsive full-window **2-Step Large-Canvas Studio** (`>= 960px` wide right inspector sidebar / `< 960px` compact bottom fallback): **Step 1 (Align, Crop & Fold)** provides a zoomable/pannable spread preview (`Fit Crop` zoom, middle/right/`Space+Left` drag pan) with sequential side stepping across all scanned fronts & backs (**`Sheet k/N · Front/Back (s/M)`**) plus direct **`Front (#a) / Back (#b)`** tabs, **`Rotate Front / Back`**, orientation-aware back-crop mirroring (`shouldMirrorBookletBackCrop`), interactive **4-edge draggable outer crop frame** down to `10%` span (fold-axis **Symmetric L/R** toggle on by default, **Rotate Front** rotates crop rect synchronously), **7 standard folded booklet size presets** (*Half Letter*, *A5 Booklet*, *US #10 Slim Mailer*, *DL Mailer Booklet*, *Quarter Letter*, *A6 Pocket*, *B6 Booklet*) plus exact canonical physical `W × H` (`mm / in`) inputs with `⇄` dimension swap and finished single-page size readout, **Auto-Crop** button, draggable vertical center fold line with exact `%` / `±0.2%` nudge controls, and `0–15 mm` **Center Trim** gutter removal; **Step 2 (Verify Order & Split)** provides a scrollable 2×2 four-corner output preview (`Page 1`, `Page 2`, `Page N-1`, `Page N`) with **Order: Outer ↔ Center**, **Swap Front / Back**, collapsible **Input Page Pairing / Reading Direction / Trailing Blank** options, single-step atomic Undo/Redo, and per-document fingerprint-scoped calibration memory.
  - Added fast pure-C++ horizontal vs. vertical projection-axis orientation detection across multi-sheet inner spreads, reserving Tesseract OSD strictly for within-axis polarity disambiguation with strict 180° confidence guarding and DPI-scaled dense-spread union outer-margin detection so both sideways A4/Letter spreads and upright portrait booklets auto-orient and crop reliably.
- **Lossless Native PDF Editing & `qpdf` Passthrough Merging**: Opening an existing PDF records immutable per-page provenance (`PDF` thumbnail badge) and extracts embedded text immediately with `pdftotext` (skipping redundant background OCR on text-bearing pages when `qpdf` is available). On save/archive, untouched native PDF pages pass through losslessly via `qpdf` (including lossless 90°/180°/270° rotation and contiguous range coalescing), while only cropped, redacted, enhanced, or fine-tilted pages rasterize, preserved across session crash recovery.
- **Targeted Page Insertion, Rescan & Replace, and Atomic `Save Original`**: Added **Scan Page Before**, **Scan Page After**, **Rescan & Replace Page**, **Import Files Before...**, and **Import Files After...** to both the thumbnail right-click menu and the `⋯` Page Tools menu, plus an inline **Editing `<file>` / `Save Original`** bar with confirmation to atomically overwrite a single opened PDF in place (auto-unbinding if all pages from the source PDF are removed).
- **Drag-and-Drop Page Reordering & Right-Click Page Context Menu**: Reorder pages directly by dragging thumbnails (with floating ghost preview, accent drop-indicator bar, and bounded edge auto-scroll in both vertical and horizontal compact strips including RTL), paired with a per-page right-click menu (`Move Up` / `Move Down`, `Delete Page`, insert/replace actions) and updated `HelpOverlay` hints.

### Changed
- **Batched Multi-Core Pre-OCR Archiving & Clearer Progress**: Partial background pre-OCR cache hits now group missing pages into at most two `ocrmypdf` batches (non-deskew / deskew) running multi-core in a single pass and stitching back with cached pages in exact order via `qpdf` (with non-`qpdf` single-page fallback); unfolding a booklet limits background preview text extraction to the first 2 pages so background pre-OCR receives full CPU; archive progress shows remaining OCR page counts (`Running OCR (%n pages)...`); and Archive Details displays an inline color-coded `OCR X/Y` / `OCR ready` status pill beside **Searchable OCR (PDF/A)**.

### Fixed
- **Scoped Manual Duplex & Booklet State Machine**: Interleaving in non-empty workspaces now scopes cleanly to the active booklet/duplex batch without disrupting earlier documents or split breaks; failed, cancelled, or 0-page back-side scans roll back partial streamed backs while keeping **Scan Backs** retry state intact; delete/undo/blank-removal/multi-doc archive/export operations accurately shift or clear duplex and booklet tracking state and guard the `I` shortcut while awaiting backs.
- **Atomic File Overwrite, Multi-Doc `movePage` & UI Polish**: `Archiver::copyFileAtomically()` now writes to an adjacent temp file, calls `::fsync`, preserves existing permissions and symlink targets, and atomically replaces via POSIX `::rename` without pre-unlinking the destination; `Workspace::movePage()` heals document split anchors and metadata across standalone and multi-page moves; white-bed dense-spread outer-crop detection no longer clips interior pages after sparse covers; `PageStrip` context menu closing/drag-stealing, `BookletSplitDialog` `Escape` cancel, Step-2 overflow, `spacePanActive` focus reset, and Arabic RTL layouts are hardened across all 9 translations.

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
