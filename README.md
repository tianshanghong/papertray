# Papertray

[![CI](https://github.com/tianshanghong/papertray/actions/workflows/ci.yml/badge.svg)](https://github.com/tianshanghong/papertray/actions/workflows/ci.yml)
[![Release](https://img.shields.io/github/v/release/tianshanghong/papertray)](https://github.com/tianshanghong/papertray/releases/latest)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)

**A fast, ~1 MB native Linux desktop app and scriptable CLI to scan, enhance, OCR, AI-name, split, and archive paper mail, bills, and contracts.**

Built in C++17 & Qt 6 to bridge the gap between minimal utilities like Simple Scan and full self-hosted servers like Paperless-ngx — file directly to local folders, SMB NAS shares, or your Paperless-ngx `consume/` directory without running Docker or a background daemon.

![Papertray](screenshot.png)

## Why Papertray?

| Capability | Papertray | Simple Scan | NAPS2 | Paperless-ngx |
|---|---|---|---|---|
| **Architecture** | Native C++17 / Qt 6 GUI + CLI | GTK desktop app | .NET desktop app | Web server (Docker / DB) |
| **Streaming ADF scan + pre-OCR** | Yes (pages usable & OCR'd live) | Basic | No | Server-side queue only |
| **Duplex ADF & card workflows** | Auto hardware duplex + 2-step manual interleave + 2-up ID merge | Manual reorder | Yes | No hardware scanner UI |
| **AI auto-naming, routing & batch split** | Built-in (`agy`/`claude`/`codex`/Ollama/API) + subfolder routing | No | No | Server-side AI plugins |
| **NAS / SMB & Paperless consume push** | Native `gio` mount + keyring | Save Locally only | Save Locally only | Is the archive server |
| **Agent / scriptable `--json` CLI** | Yes (`papertray skill install`) | No | Partial (`naps2.console`) | REST API only |

> **Using Paperless-ngx?** Point Papertray's destination at your local or SMB `consume/` folder (`~/Documents/Archive` or `smb://nas/paperless/consume`) to scan, straighten, split mixed mail, and pre-name documents cleanly before ingest.

## Installation

### Arch Linux / Omarchy

Download the prebuilt `.pkg.tar.zst` package (`x86_64` or `aarch64`) from [GitHub Releases](https://github.com/tianshanghong/papertray/releases/latest):

```sh
sudo pacman -U ./papertray-*-$(uname -m).pkg.tar.zst
```

Or build directly from the verified [`aur/PKGBUILD`](aur/PKGBUILD) (`makepkg` resolves dependencies and downloads the tagged source tarball automatically):

```sh
mkdir -p /tmp/papertray-pkg && cd /tmp/papertray-pkg
curl -fsSLO https://raw.githubusercontent.com/tianshanghong/papertray/main/aur/PKGBUILD
makepkg -si
```

Or clone and install from source:

```sh
git clone https://github.com/tianshanghong/papertray.git
cd papertray
./bin/install
```

### Ubuntu / Debian

Download the `.deb` package (`amd64` or `arm64`) from [GitHub Releases](https://github.com/tianshanghong/papertray/releases/latest):

```sh
sudo apt install ./papertray_*_$(dpkg --print-architecture).deb
```

### Other Linux Distributions

Download the portable release tarball (`papertray-<version>-linux-<arch>.tar.gz`) from [GitHub Releases](https://github.com/tianshanghong/papertray/releases/latest) and run `sudo ./install.sh`, or build from source with `qmake6`:

```sh
git clone https://github.com/tianshanghong/papertray.git
cd papertray
./bin/build
./bin/test
```

Then install `build/papertray`, `pkgbuild/papertray.desktop`, and `pkgbuild/papertray.svg` into `/usr/local` (see [`scripts/build-tarball.sh`](scripts/build-tarball.sh)).

## Features

- **Direct SANE scanning, live auto-process bar & scan profiles**: Discovers USB and driverless network (`sane-airscan` / eSCL / WSD) scanners with Flatbed, ADF batch streaming, hardware **2-Sided (Auto)** duplex detection alongside guided 2-step manual duplex interleaving, Color/Gray mode, DPI, Page Size (`Auto`, `Letter`, `A4`, `A5`, `Legal`), a live scan-bar **Auto-Process** popover (`Whiten` / `Crisp B&W`, `Auto-Crop`, `Deskew`, `Skip Blanks`), and transparent **Scan Profiles** (`Document`, `Card / Receipt`, `Photo / High-Res`, plus creating, editing, and duplicating custom presets that selectively override only checked capture or processing parameters).
- **Lossless native PDF editing, standalone saddle-stitch booklet studio, targeted insert/replace, zoom, crop, flatbed split, 2-up & pixel-burned redaction**: Open existing PDFs with per-page **lossless `qpdf` passthrough** (keeping untouched vector/text pages native and skipping redundant OCR while selectively rasterizing only cropped/redacted/enhanced/tilted pages) and write back in place cleanly via atomic **Save Original**. Scan or unfold center-stapled booklets (`Scan ▾ → Scan Booklet...` / `⋯ → Unfold Booklet (Saddle-Stitch)...`) via a guided 3-step visual loading assistant and a responsive full-window 2-step Booklet Studio (**Step 1: Align, Crop & Fold** with zoomable/pannable large spread canvas, sequential front/back side stepping across all sheets, orientation-aware outer crop mirroring, **7 standard booklet size presets** plus canonical `W × H` (`mm / in`) inputs, auto-crop, and draggable center seam/gutter trim; **Step 2: Verify Order & Split** with large 4-corner cover preview) powered by projection-axis + Tesseract OSD orientation detection without changing your active scan preset. Drag thumbnails to reorder pages, use right-click or Page Tools for targeted **Scan / Import Before / After** and **Rescan & Replace Page**, rotate, undo/redo (`Ctrl+Z` / `Ctrl+Shift+Z`), and zoom/pan smoothly (`Ctrl+Wheel`, `Ctrl+=`/`-`/`0`, double-click Fit ↔ 200%). Non-destructive **Crop** mode (`C`) provides 8-handle editing, zero-border auto-crop with edge straightening, live `0.1°` tilt grid, and **27 searchable international standard physical size presets** (`ISO/IEC 7810 ID-1` driver's license/bank/medical card, `ICAO 9303 TD3` passport single/2-page spread, `ANSI X9.100` personal/business checks, 80/58 mm POS receipts, `ISO 269` / `USPS` envelopes, photo/passport photos, `US Letter` / `US Legal` / `ISO 216` A4/A5/A6/B5 paper with instant keyboard filtering) plus **Multi-Item Flatbed Auto-Split** (`Split Items`) and **ID Card Front+Back 2-Up Merge** (`M`). Use **Redact** mode (`R`) to draw irreversible black boxes burned directly into raster pixels before OCR and PDF/image export, alongside automatic/manual **Deskew**, **Whiten Paper**, **Crisp B&W**, and **Blank Page Removal**.
- **Searchable PDF/A OCR & in-app language manager**: Uses `ocrmypdf` with background per-page pre-OCR caching (batched multi-core fallback for uncached pages plus a live `OCR X/Y` / `OCR ready` status badge in Archive Details), opt-in OCR auto-rotation and OCR tilt fix (off by default so exported PDFs strictly match Papertray's live preview), configurable **Dust & Shadow Cleanup** (`Off`, `Hidden OCR copy only`, `Apply to saved PDF pages too`), compression presets (`0..3`), and one-click `tessdata_fast` language downloads inside Settings without root; merges pre-OCR'd pages nearly instantaneously via `qpdf` / `pdfunite`.
- **Non-blocking AI auto-naming, multi-level subfolder routing & batch letter splitting**: Runs local preview OCR / `pdftotext` and fills **Date**, **Title**, **From / Party** (consistently reusing saved recent party names when matching recurring organizations), and best-fitting **Subfolder** across nested parent/child/grandchild archive folders (`Medical`, `Medical/Dental`, `Taxes/2025`, selectable via a searchable tree picker or nested `A/B` creation) in the background (`✦ AI` / `Ctrl+G`) via `Auto`, `Antigravity CLI (agy)`, `Claude CLI`, `Codex CLI`, or `OpenAI / Ollama API`. Feed a mixed stack of letters and split manually (`S`) or with **✦ Split** (`Ctrl+Shift+G`) — each split document carries its own metadata and subfolder.
- **Local & SMB archiving, AES-256 encryption, metadata, OCR text & crash recovery**: Save to local folders or `smb://server/share/folder` (auto-mounting via `gio`), write standard PDF `/Info` metadata (`Title`, `Author`, `Subject`, `Creator`, `CreationDate`), optionally protect exported PDFs with a session-only **AES-256 password** (never persisted to disk), **Open File** / **Open Archive Folder** (revealing and selecting the generated PDF via `org.freedesktop.FileManager1`), **Copy PDF** (`Ctrl+Shift+C`), **Save As...** (`Ctrl+Shift+S`), **Copy Page / Document OCR Text**, **Export Page Image...** (PNG/JPEG), and recover unarchived drafts seamlessly after an unexpected close.
- **Linux & Omarchy integration**: Runs natively on Wayland and X11 with `xdg-desktop-portal` file dialogs, and automatically follows live theme accents, Hyprland corner rounding, language switching across 10 languages, and Agents config on [Omarchy](https://omarchy.org/).

## Tested Scanners

Papertray works with standard SANE USB backends and driverless network scanners via `sane-airscan` (eSCL / WSD):

| Connection / Backend | Notes | Status |
|---|---|---|
| Driverless AirScan (`sane-airscan` eSCL / WSD) | Flatbed + ADF batch streaming, 2-sided manual duplex | Verified |
| Standard SANE USB scanners (`scanimage`) | Flatbed + ADF, Color / Gray, standard DPI & paper sizes | Supported |

Confirmed Papertray works with your scanner (or hit a quirk)? [Submit a Scanner Compatibility report](.github/ISSUE_TEMPLATE/scanner_compatibility.yml) or open a PR to add your model to this table!

## Keyboard Shortcuts

| Shortcut | Action |
|---|---|
| `Space` | Scan pages (or scan backs in Step 2 of 2-Sided mode) |
| `Shift + Space` | Scan back sides and interleave |
| `Ctrl + O` | Import PDF or images |
| `Ctrl + G` | Auto-fill Date, Title, From / Party, and Subfolder with AI |
| `Ctrl + Shift + G` | Auto-split stacked pages into documents with AI |
| `Ctrl + Return` | Archive PDF (or Archive All when split) |
| `Ctrl + Shift + C` | Copy generated PDF file to clipboard |
| `Ctrl + Shift + S` | Save a PDF copy as... |
| `Ctrl + N` | Start new document (clear workspace) |
| `S` | Split / merge document at selected page |
| `D` | Auto-deskew selected page |
| `E` | Toggle scan enhance toolbar |
| `C` | Toggle crop mode (interactive drag, ISO/standard presets, auto-crop & split items) |
| `R` | Toggle redact mode (irreversible pixel-burned blackouts) |
| `M` | Combine 2 pages side-by-side onto one sheet (2-up ID front + back) |
| `Ctrl + / - / 0` | Zoom in / out / fit preview (`Ctrl+Wheel` & double-click supported) |
| `[` / `]` | Rotate selected page left / right |
| `Up` / `Down` | Select previous / next page |
| `I` | Interleave front & back sides |
| `Del` / `Backspace` | Delete selected page |
| `Ctrl + Z` / `Ctrl + Shift + Z` | Undo / Redo |
| `Ctrl + ,` | Open settings |
| `?` | Toggle shortcuts overlay |
| `Q` | Quit |

## Configuration

Settings are stored in `~/.config/papertray/settings.json` (default destination: `~/Documents/Archive`).

Open **Settings** (`Ctrl+,`) to configure:
- **Destination & Default Subfolder**: Local path (`~/...`) or SMB URI (`smb://server/share/folder`), plus an optional default subfolder pre-selected on startup.
- **Filename Template**: Defaults to `{date}_{subject}_{sender}` with live preview and presets (`{date}`, `{title}` / `{subject}`, `{party}` / `{sender}`).
- **Scan Enhancements**: Auto-deskew, auto-crop scanned pages (non-standard envelopes/receipts), blank-page skipping during scan, and default tone (`Original`, `Whiten Paper`, or `Crisp B&W`).
- **OCR & PDF Output**: PDF/A OCR toggle, readable language chips + in-app `tessdata_fast` installer, opt-in OCR-stage sideways auto-rotation and extra OCR tilt fix (off by default for strict preview-to-PDF fidelity), dust & shadow cleanup (`Off`, `Hidden OCR copy only`, `Apply to saved PDF pages too`), and PDF compression (`No compression`, `Lossless`, `Balanced`, `Compact`).
- **AI Auto-Naming**: Provider (`Auto (System / Local)`, `Antigravity CLI (agy)`, `Claude CLI`, `Codex CLI`, or `OpenAI / Ollama API`), optional model, auto-fill on scan, and endpoint/key.

## Headless CLI & AI Agents

Papertray exposes scriptable CLI commands without opening a window, including an agent skill installer:

```sh
papertray scanners --json
papertray status --json
papertray scan --source ADF --duplex --size Letter --crop-preset id1 --enhance document --deskew --auto-crop --skip-blank --subject "Lease Agreement" --sender "Northwind Properties" --password "secret" --json
papertray archive ./scan.pdf --date 2026-11-29 --subject "Invoice" --sender "City Water" --optimize 2 --password "secret" --json
papertray skill install
```

## Dependencies

- **Build**: `g++`, `make`, Qt 6 (`qmake6`, `qt6-base`, `qt6-declarative`, `qt6-svg`)
- **Runtime**: Qt 6 (`qt6-base`, `qt6-declarative`, `qt6-svg`, `qt6-wayland`), `sane` (`scanimage`), `poppler` (`pdftoppm` / `pdftotext` / `pdfunite`), `glib2` (`gio`), `xdg-desktop-portal`
- **Optional (Recommended)**: `sane-airscan` (driverless eSCL/WSD network scanning), `ocrmypdf` & `tesseract` (searchable PDF/A OCR), `qpdf` (lossless native PDF editing/merging, fast pre-OCR merging, PDF `/Info` metadata, and AES-256 PDF encryption), `gvfs-smb` (SMB/CIFS mounting)

## Contributing

Bug reports, scanner compatibility feedback, translations (`src/i18n/`), and pull requests are welcome — see [CHANGELOG.md](CHANGELOG.md) for recent changes and [GitHub Issues](https://github.com/tianshanghong/papertray/issues) to report a bug or add a scanner.

## License

MIT — see [LICENSE](LICENSE).
