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
| **Manual 2-sided ADF interleaving** | Guided 2-step + auto-interleave | Manual reorder | Yes | No hardware scanner UI |
| **AI auto-naming & batch letter split** | Built-in (`agy`/`claude`/`codex`/Ollama/API) | No | No | Server-side AI plugins |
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

- **Direct SANE scanning & streaming pipeline**: Discovers USB and driverless network (`sane-airscan` / eSCL / WSD) scanners with Flatbed, ADF batch scanning, Color/Gray mode, DPI, and Page Size (`Auto`, `Letter`, `A4`, `A5`, `Legal`) selection. Each ADF page appears immediately while background workers extract preview text, run early AI naming on Page 1, and pre-OCR pages into searchable PDFs.
- **Guided 2-step manual duplex**: Switch to **2-Sided** for single-sided ADF feeders — scan front pages, flip the stack, and follow the on-screen prompt to scan backs and interleave pages automatically (reversed or forward order).
- **Page preparation, cropping, & scan enhancements**: Drag-and-drop or import existing PDFs and images; rotate, reorder, delete, and undo/redo (`Ctrl+Z` / `Ctrl+Shift+Z`). Toggle non-destructive **Crop** mode (`C`) for 8-handle interactive selection, auto-crop with paper-edge straightening (zero-border envelopes, checks, receipts), physical presets (`#10 Envelope`, `DL Envelope`, `Check`, `4×6" Photo`, `A5`, custom `mm`/`in` `W × H`), integrated live `0.1°` tilt grid, and batch apply (`Apply to Doc` / `Apply All`) outputting exact physical PDF page sizes. Includes automatic/manual **Deskew** (`-10°..+10°`), **Whiten Paper**, **Crisp B&W**, and smart **Blank Page Removal**.
- **Searchable PDF/A OCR & in-app language manager**: Uses `ocrmypdf` with auto-rotation, OCR tilt fix, configurable **Dust & Shadow Cleanup** (`Off`, `Hidden OCR copy only`, `Apply to saved PDF pages too`), and compression presets (`0..3`). Toggle languages with readable chips or download extra `tessdata_fast` languages in one click inside Settings without root; merges pre-OCR'd pages nearly instantaneously via `qpdf` / `pdfunite`.
- **Fast non-blocking AI auto-naming**: Runs downscaled local preview OCR (or `pdftotext` for imported PDFs), then fills **Date**, **Title**, and **From / Party** in the background after scanning/importing (or on demand via **✦ AI** / `Ctrl+G`). Supports `Auto (System / Local)` (installed AI CLIs, optional Omarchy Agents config, and local Ollama), `Antigravity CLI (agy)`, `Claude CLI`, `Codex CLI`, and any `OpenAI / Ollama API`.
- **Batch multi-letter splitting**: Feed a mixed stack of letters at once, then split manually (`S` / `✂`) or with **✦ Split** (`Ctrl+Shift+G` — parallel preview OCR + single AI call to split and pre-fill every document). Each document holds independent metadata and subfolder, archived one at a time (**This Only**) or together (**Archive All PDFs**).
- **Local & SMB archiving, Clipboard Copy, & Save As**: Save to any local directory or `smb://server/share/folder` (auto-mounting via `gio` and desktop keyring credentials; GVFS FUSE paths normalize cleanly to `smb://...`), copy the generated PDF file to clipboard (**Copy PDF** / `Ctrl+Shift+C`), or export a copy (**Save As...** / `Ctrl+Shift+S`).
- **Linux & Omarchy integration**: Runs natively on Wayland and X11 with `xdg-desktop-portal` file dialogs, and automatically follows live theme accents, Hyprland corner rounding, language switching, and Agents config on [Omarchy](https://omarchy.org/).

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
| `Ctrl + G` | Auto-fill Date, Title, and From / Party with AI |
| `Ctrl + Shift + G` | Auto-split stacked pages into documents with AI |
| `Ctrl + Return` | Archive PDF (or Archive All when split) |
| `Ctrl + Shift + C` | Copy generated PDF file to clipboard |
| `Ctrl + Shift + S` | Save a PDF copy as... |
| `S` | Split / merge document at selected page |
| `D` | Auto-deskew selected page |
| `E` | Toggle scan enhance toolbar |
| `C` | Toggle crop mode (interactive drag, presets, auto-crop & straighten) |
| `[` / `]` | Rotate selected page left / right |
| `Up` / `Down` | Select previous / next page |
| `I` | Combine front & back sides |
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
- **OCR & PDF Output**: PDF/A OCR toggle, readable language chips + in-app `tessdata_fast` installer, sideways auto-rotation, OCR tilt fix, dust & shadow cleanup (`Off`, `Hidden OCR copy only`, `Apply to saved PDF pages too`), and PDF compression (`No compression`, `Lossless`, `Balanced`, `Compact`).
- **AI Auto-Naming**: Provider (`Auto (System / Local)`, `Antigravity CLI (agy)`, `Claude CLI`, `Codex CLI`, or `OpenAI / Ollama API`), optional model, auto-fill on scan, and endpoint/key.

## Headless CLI & AI Agents

Papertray exposes scriptable CLI commands without opening a window, including an agent skill installer:

```sh
papertray scanners --json
papertray status --json
papertray scan --source ADF --size Letter --enhance document --deskew --auto-crop --skip-blank --subject "Lease Agreement" --sender "Northwind Properties" --json
papertray archive ./scan.pdf --date 2026-11-29 --subject "Invoice" --sender "City Water" --optimize 2 --json
papertray skill install
```

## Dependencies

- **Build**: `g++`, `make`, Qt 6 (`qmake6`, `qt6-base`, `qt6-declarative`, `qt6-svg`)
- **Runtime**: Qt 6 (`qt6-base`, `qt6-declarative`, `qt6-svg`, `qt6-wayland`), `sane` (`scanimage`), `poppler` (`pdftoppm` / `pdftotext` / `pdfunite`), `glib2` (`gio`), `xdg-desktop-portal`
- **Optional (Recommended)**: `sane-airscan` (driverless eSCL/WSD network scanning), `ocrmypdf` & `tesseract` (searchable PDF/A OCR), `qpdf` (fast merging of pre-OCR pages), `gvfs-smb` (SMB/CIFS mounting)

## Contributing

Bug reports, scanner compatibility feedback, translations (`src/i18n/`), and pull requests are welcome — see [CHANGELOG.md](CHANGELOG.md) for recent changes and [GitHub Issues](https://github.com/tianshanghong/papertray/issues) to report a bug or add a scanner.

## License

MIT — see [LICENSE](LICENSE).
