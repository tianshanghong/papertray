# Papertray

[![CI](https://github.com/tianshanghong/papertray/actions/workflows/ci.yml/badge.svg)](https://github.com/tianshanghong/papertray/actions/workflows/ci.yml) [![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)

![Papertray](screenshot.png)

A fast, lightweight Linux desktop app and CLI to scan, enhance, OCR, AI-name, split, and archive paper letters, bills, and contracts.

## Features

- **Direct SANE scanning & streaming pipeline**: Discovers USB and network (`sane-airscan` / eSCL / WSD) scanners with Flatbed, ADF batch scanning, Color/Gray mode, DPI, and Page Size (`Auto`, `Letter`, `A4`, `A5`, `Legal`) selection. Each ADF page appears in the UI immediately as it scans while background workers simultaneously extract preview text, trigger early AI naming on Page 1, and pre-OCR pages into searchable PDFs.
- **Guided 2-step manual duplex**: Switch to **2-Sided** for single-sided ADF feeders — scan front pages, flip the stack, and follow the on-screen prompt to scan backs and interleave pages automatically (with reversed or forward stack order).
- **Page preparation**: Drag-and-drop or import existing PDFs and images, preview pages, rotate, reorder, delete, and undo/redo (`Ctrl+Z` / `Ctrl+Shift+Z`).
- **Scan enhancements**: Automatic and manual **Deskew** (slight tilt straightening, `-10°..+10°` with live preview slider), **Whiten Paper** (neutralizes gray/yellowed paper while preserving color stamps and ink), **Crisp B&W**, and smart **Blank Page Removal** (both manual and auto-skip during ADF scans), plus fine-grained `ocrmypdf` controls (`--rotate-pages`, `--deskew`, `--clean` / `--clean-final`, and compression level `0..3`).
- **Fast non-blocking AI auto-naming**: Runs fast downscaled local preview OCR first (or `pdftotext` for existing PDFs), then automatically fills **Date**, **Title**, and **From / Party** in a non-blocking background worker after scanning/importing (or on demand via **✦ AI** / `Ctrl+G`). Uses fast low-reasoning models automatically (`gemini-3.8-flash-low` for `agy`, `-c model_reasoning_effort="low"` for `codex`, `haiku --effort low` for `claude`) alongside Ollama/OpenAI APIs (`Auto (System / Local)` detects installed CLIs, optional Omarchy Agents config, and local Ollama).
- **Batch multi-letter splitting**: Load a whole stack of different letters in the ADF at once, then split manually (`S` / `✂` button) or with **✦ Split** (`Ctrl+Shift+G` — parallel preview OCR + single AI call to split and pre-fill every document). Each split document holds independent naming metadata and subfolder, and can be archived individually (**This Only**) or all at once (**Archive All PDFs**).
- **Searchable PDF/A OCR**: Automatically deskews, rotates, cleans, and embeds multi-language OCR text layers using `ocrmypdf` — pre-running per page in the background after scanning/importing so archiving merges ready PDFs nearly instantaneously via `qpdf` / `pdfunite`.
- **Local & SMB archiving, Clipboard Copy, & Save As**: Archive directly to any local directory or `smb://server/share/folder` (auto-mounting via `gio` and desktop keyring credentials), copy the generated PDF file directly to your clipboard (**Copy PDF** / `Ctrl+Shift+C`) to paste into any file manager folder, or export a one-off copy via **Save As...** (`Ctrl+Shift+S`).
- **Linux & Omarchy integration**: Runs cleanly on any Qt 6 / Wayland or X11 Linux desktop with standard `xdg-desktop-portal` file dialogs, and automatically integrates live theme accents, Hyprland corner rounding, language switching, and Agents configuration when running on [Omarchy](https://omarchy.org/).

## Keyboard Shortcuts

| Shortcut | Action |
|---|---|
| `Space` | Scan pages (or scan backs in Step 2 of 2-Sided mode) |
| `Shift + Space` | Scan back sides and interleave |
| `Ctrl + O` | Import PDF or images |
| `Ctrl + G` | Auto-fill Date, Title, and From / Party with AI |
| `Ctrl + Shift + G` | Auto-split stacked pages into documents with AI |
| `Ctrl + Return` | Archive PDF (or Archive All when split) |
| `Ctrl + Shift + C` | Copy generated PDF file to clipboard |
| `Ctrl + Shift + S` | Save a PDF copy as... |
| `S` | Split / merge document at selected page |
| `D` | Auto-deskew selected page |
| `E` | Toggle scan enhance toolbar |
| `[` / `]` | Rotate selected page left / right |
| `Up` / `Down` | Select previous / next page |
| `I` | Combine front & back sides |
| `Del` / `Backspace` | Delete selected page |
| `Ctrl + Z` / `Ctrl + Shift + Z` | Undo / Redo |
| `Ctrl + ,` | Open settings |
| `?` | Toggle shortcuts overlay |
| `Q` | Quit |

## Configuration

Settings are stored in `~/.config/papertray/settings.json` (defaulting to `~/Documents/Archive`).

Open **Settings** (`Ctrl+,`) to configure:
- **Archive Destination**: A local folder path or an SMB URI (`smb://server/share/folder`).
- **Default Subfolder**: Optional subfolder automatically selected on startup.
- **Filename Template**: Defaults to `{date}_{subject}_{sender}` (supports `{date}`, `{title}` / `{subject}`, `{party}` / `{sender}`).
- **Scan Enhancements**: Configure automatic deskewing, blank-page skipping during scan, and default tone enhancement (`Original`, `Whiten Paper`, or `Crisp B&W`).
- **OCR & PDF Output**: Toggle OCR (PDF/A), pick document languages with human-readable chips (or download extra languages in-app in one click via `tessdata_fast` without root), configure sideways auto-rotation, OCR tilt fix, dust & shadow cleanup (`Off`, `Hidden OCR copy only`, `Apply to saved PDF pages too`), and PDF compression (`No compression`, `Lossless`, `Balanced`, `Compact`).
- **AI Auto-Naming**: Choose `Auto (System / Local)` (uses installed CLIs, optional Omarchy Agents config, and local Ollama), `Antigravity CLI (agy)`, `Claude CLI`, `Codex CLI`, or any `OpenAI / Ollama API` endpoint and model.

## Headless CLI

Papertray also provides scriptable CLI commands without opening a window:

```sh
papertray scanners --json
papertray status --json
papertray scan --source ADF --size Letter --enhance document --deskew --skip-blank --subject "Lease Agreement" --sender "Northwind Properties" --json
papertray archive ./scan.pdf --date 2026-11-29 --subject "Invoice" --sender "City Water" --optimize 2 --json
papertray skill install
```

## Build & Install

```sh
git clone https://github.com/tianshanghong/papertray.git
cd papertray
./bin/build
./bin/test
./bin/install   # Arch Linux (builds and installs PKGBUILD)
```

For non-Arch distros, build with `qmake6` (`./bin/build`) and install the `build/papertray` binary alongside `pkgbuild/papertray.desktop` and `pkgbuild/papertray.svg`.

### Dependencies

- **Build & Runtime**: Qt 6 (`qt6-base`, `qt6-declarative`, `qt6-svg`), `sane` (`scanimage`), `poppler` (`pdftoppm` / `pdftotext` / `pdfunite`), `glib2` (`gio`), `xdg-desktop-portal`
- **Optional (Recommended)**: `sane-airscan` (driverless eSCL/WSD network scanners), `ocrmypdf` & `tesseract` (searchable PDF/A OCR), `qpdf` (fast merging of pre-OCR pages), `gvfs-smb` (SMB/CIFS share mounting)

## License

MIT — see [LICENSE](LICENSE).
