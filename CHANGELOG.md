# Changelog

All notable changes to Papertray are documented in this file.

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
