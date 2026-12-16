<div align="center">

<img src="pkgbuild/papertray.svg" alt="Papertray" width="68" height="68" />

# Papertray

**Fast, ~1 MB native Linux document scanner, lossless PDF editor, and AI archiver — GUI & scriptable CLI.**

[![CI](https://github.com/tianshanghong/papertray/actions/workflows/ci.yml/badge.svg)](https://github.com/tianshanghong/papertray/actions/workflows/ci.yml)
[![Release](https://img.shields.io/github/v/release/tianshanghong/papertray)](https://github.com/tianshanghong/papertray/releases/latest)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)
![C++17 · Qt 6](https://img.shields.io/badge/C%2B%2B17%20%C2%B7%20Qt%206-~1%20MB-2ea44f)
![Linux Wayland | X11](https://img.shields.io/badge/Linux-Wayland%20%7C%20X11-5865f2)

[Why Papertray?](#why-papertray) ·
[Features](#features) ·
[Booklet Studio](#saddle-stitch-booklet-studio) ·
[Installation](#installation) ·
[CLI & AI Agents](#headless-cli--ai-agents) ·
[Reference](#reference)

<br />

<img src="screenshot.png" alt="Papertray main workspace showing ADF/AirScan scanning, AI multi-document split, nested subfolder routing, and live pre-OCR status" width="100%" />

*Stream ADF or AirScan batches live, split mixed mail into separate PDFs, let local/cloud AI name and route documents into nested folders, and monitor background per-page pre-OCR readiness.*

</div>

---

Papertray is written in **C++17 & Qt 6** to bridge the gap between bare-bones scanning utilities like **Simple Scan** and heavy self-hosted stacks like **Paperless-ngx**. Scan, straighten, unfold booklets, edit existing PDFs losslessly, redact sensitive fields, run searchable PDF/A OCR, and file directly to local folders, SMB NAS shares, or a Paperless-ngx `consume/` directory — with **zero Docker containers or background daemons**.

## Why Papertray?

| Capability | Papertray | Simple Scan | NAPS2 | Paperless-ngx |
|---|---|---|---|---|
| **Footprint & Stack** | **~1 MB native C++17 / Qt 6 GUI + CLI** | GTK desktop app | .NET desktop app | Web server (Docker / DB) |
| **Streaming ADF & Live Pre-OCR** | **Live stream + batched multi-core pre-OCR & status pill** | Basic | No | Server queue only |
| **Saddle-Stitch Booklet Unfolding** | **Guided scan + 2-step studio + auto-orient & fold crop** | No | No | No |
| **Lossless Native PDF Editing** | **Yes — `qpdf` passthrough, drag reorder, rescan/replace & Save Original** | Re-encodes | Re-encodes | Ingest only |
| **Smart Crop, Split & Redaction** | **41 ISO/ANSI presets (incl. 15 envelopes), flatbed multi-item split, 2-up ID & pixel-burned blackout** | Basic crop | Basic crop | No |
| **AI Naming, Routing & Batch Split** | **Built-in (`agy` / `claude` / `codex` / Ollama / API) + nested subfolders** | No | No | Server-side AI plugins |
| **NAS / SMB, AES-256 & Recovery** | **Native `gio` SMB + session AES-256 + draft crash recovery** | Local only | Local only | Is the archive server |
| **Scriptable `--json` CLI & Agents** | **Yes (`papertray skill install`)** | No | Partial (`naps2.console`) | REST API only |

> **Using Paperless-ngx?** Point Papertray at your local or SMB `consume/` folder (`~/Documents/Archive` or `smb://nas/paperless/consume`) to straighten pages, split mixed mail, burn in redactions, and pre-name files cleanly before ingest.

## Features

### Saddle-Stitch Booklet Studio

Unfold center-stapled mail booklets (insurance policies, member handbooks, financial brochures) from start to finish without disturbing your active scan preset.

<p align="center">
  <img src="assets/booklet-studio.png" alt="Papertray Saddle-Stitch Booklet Studio showing zoomable spread canvas, outer crop frame, center fold seam, and live page size inspector" width="100%" />
</p>

- **Guided 3-step booklet capture** (`Scan ▾ → Scan Booklet...`): State-reactive vector feeder diagrams (*Cover First / Center First*, *Auto / Upright 0° / Sideways 90°*) launch a one-shot safe duplex scan (`ADF`, `2-Sided`, `300 DPI`, `Auto-Deskew`, `Original` tone) while keeping your sticky scan profile intact.
- **Responsive 2-step large-canvas studio**: **Step 1 (Align, Crop & Fold)** lets you step sequentially through every front and back side (`Sheet k/N · Front/Back`), zoom/pan smoothly (`Fit Crop`, drag pan), mirror outer crops automatically when opposite passes differ by 180°, snap to **7 folded booklet presets** (*Half Letter*, *A5 Booklet*, *US #10 Slim*, *DL Mailer*, *Quarter Letter*, *A6 Pocket*, *B6 Booklet*) or custom `mm / in` dimensions, and drag the center fold seam with `0–15 mm` gutter trim.
- **Fast C++ + OSD auto-orientation**: Dual-axis projection profiles across inner spreads find upright vs. sideways orientation first, using Tesseract OSD strictly to disambiguate 180° flips with confidence guarding and dense-spread outer-margin detection.
- **Verify & split safely**: **Step 2 (Verify Order & Split)** previews the 4 resulting corners (`Page 1`, `Page 2`, `Page N-1`, `Page N`) with *Outer ↔ Center*, *Swap Front / Back*, RTL reading order, trailing blank trimming, and single-step atomic `Ctrl+Z` / `Ctrl+Shift+Z` Undo/Redo.

### Smart Crop, 41 Standard Size Presets & Irreversible Redaction

<table>
  <tr>
    <td width="50%" align="center" valign="top">
      <img src="assets/crop-presets.png" alt="Searchable 41 ISO/ANSI physical size presets dropdown alongside ID-1 cropped flatbed scan" width="100%" />
      <sub><b>41 Searchable ISO/ANSI Size Presets</b> — Keyboard-filtered cards, passports, checks, receipts, 15 envelopes &amp; ISO 216 paper sizes with live <code>mm / in</code> dimensions</sub>
    </td>
    <td width="50%" align="center" valign="top">
      <img src="assets/redact-mode.png" alt="Irreversible pixel-burned redaction mode with AES-256 encryption and live OCR readiness pill" width="100%" />
      <sub><b>Pixel-Burned Redaction &amp; AES-256</b> — Draw irreversible blackouts burned into pixels before OCR &amp; export, with session-only PDF encryption</sub>
    </td>
  </tr>
</table>

- **41 standard physical presets + envelope & ISO 216 scan sizes + auto-crop**: Keyboard-searchable `C` crop overlay (`ISO/IEC 7810 ID-1/ID-2`, `ICAO 9303 TD3` single & 2-page passports, `ANSI X9.100` checks, 80/58 mm POS receipts, 15 `USPS` / `ISO 269` / `JIS` envelopes including `#10`, `#9`, `#6¾`, `Monarch`, `6×9`, `9×12`, `A7`, `A2`, `DL`, `C4`, `C5`, `C6/C5`, `C6`, `B6`, `Chou #3`, photos, `US Letter` / `Legal` / `ISO 216` `A3–A6` & `B4–B6`), direct scan-bar/CLI page sizes (`A6`, `B5`, `A3`, `Env10`, `Env9`, `Env6_75`, `Env6x9`, `DL`, `C5`, `C6`), zero-border flatbed auto-crop with paper-edge straightening, and live `0.1°` tilt alignment.
- **Multi-item flatbed split & 2-up ID merge**: Drop multiple receipts or cards on a single flatbed pass and run **Split Items** to extract individually cropped, edge-straightened pages, or press `M` to combine two sides onto one scale-accurate A4/Letter sheet.
- **Irreversible pixel-burned redaction**: Press `R` to drag blackouts over SSNs, account numbers, or medical IDs — boxes burn directly into raster pixels **before** OCR and PDF/image export so hidden text can never leak underneath.
- **Live scan bar & partial-override profiles**: Switch **Auto-Process** (`Whiten`, `Crisp B&W`, `Auto-Crop`, `Deskew`, `Skip Blanks`) on the fly, or save custom **Scan Profiles** that override only selected capture parameters.

### Lossless Native PDF Editing

- **Lossless `qpdf` passthrough**: Opening an existing PDF records immutable per-page provenance (`PDF` badge) and extracts embedded text immediately with `pdftotext` (skipping redundant OCR when `qpdf` is present). Untouched vector/text pages pass through losslessly via `qpdf` (including lossless 90°/180°/270° rotation), while only cropped, redacted, enhanced, or fine-tilted pages rasterize.
- **Drag-and-drop ordering & targeted fixes**: Drag thumbnails directly to reorder pages (across vertical, horizontal, and RTL strips), right-click or open `⋯` Page Tools to **Scan / Import Before / After**, or **Rescan & Replace Page** without restarting a batch.
- **Atomic Save Original**: Edit an opened PDF and overwrite it cleanly in place using POSIX temp-file write + `fsync` + atomic `rename` with confirmation and symlink/permission preservation.

### Fast OCR, AI Auto-Naming & Archiving

- **Batched multi-core pre-OCR & live status pill**: Pages begin OCR in the background as they arrive; any pages not yet finished when you click Archive run in grouped multi-core `ocrmypdf` batches with live remaining page counts and a color-coded **`OCR X/Y` / `OCR ready`** pill in Archive Details. Install `tessdata_fast` languages in one click without root, with WYSIWYG defaults (no surprise rotation/re-tilting unless opted in).
- **Non-blocking `✦ AI` naming, `✦ Split` & nested subfolder routing**: Fills **Date**, **Title**, saved **From / Party** (with autocomplete history across 20 recent parties), and best-fit recursive parent/child **Subfolder** via `Auto`, `Antigravity CLI (agy)`, `Claude CLI`, `Codex CLI`, or `OpenAI / Ollama API`.
- **Local & SMB archiving + crash recovery**: Save to local paths or `smb://server/share/folder` (`gio` auto-mount), embed PDF `/Info` metadata, reveal generated PDFs directly in your file manager, copy OCR text or export PNG/JPEG pages, protect PDFs with session-only **AES-256 encryption**, and recover unarchived drafts seamlessly after an unexpected close.
- **Linux & Omarchy first**: Native Wayland & X11 via `xdg-desktop-portal`, live theme/corner sync on [Omarchy](https://omarchy.org/), and 10 full UI languages (including Arabic RTL).

## Installation

### Arch Linux / Omarchy

Download the prebuilt `.pkg.tar.zst` package (`x86_64` or `aarch64`) from [GitHub Releases](https://github.com/tianshanghong/papertray/releases/latest):

```sh
sudo pacman -U ./papertray-*-$(uname -m).pkg.tar.zst
```

Or build directly from the verified [`aur/PKGBUILD`](aur/PKGBUILD):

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

## Headless CLI & AI Agents

Papertray exposes scriptable `--json` automation commands without opening a window, plus an agent skill installer:

```sh
papertray scanners --json
papertray status --json
papertray scan --source ADF --duplex --size Letter --crop-preset id1 --enhance document --deskew --auto-crop --skip-blank --subject "Lease Agreement" --sender "Northwind Properties" --password "secret" --json
papertray archive ./scan.pdf --date 2026-12-01 --subject "Invoice" --sender "City Water" --optimize 2 --password "secret" --json
papertray skill install
```

## Tested Scanners

Papertray works with standard SANE USB backends and driverless network scanners via `sane-airscan` (eSCL / WSD):

| Connection / Backend | Notes | Status |
|---|---|---|
| Driverless AirScan (`sane-airscan` eSCL / WSD) | Flatbed + ADF batch streaming, hardware & manual duplex | Verified |
| Standard SANE USB scanners (`scanimage`) | Flatbed + ADF, Color / Gray, standard DPI & paper sizes | Supported |

Confirmed Papertray works with your scanner (or hit a quirk)? [Submit a Scanner Compatibility report](.github/ISSUE_TEMPLATE/scanner_compatibility.yml) or open a PR to add your model!

## Reference

<details>
<summary><strong>Keyboard shortcuts &amp; drag-and-drop reordering</strong></summary>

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
| `C` | Toggle crop mode (interactive drag, ISO presets, auto-crop & split items) |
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

*Tip: Drag thumbnails directly in the page strip to reorder pages, or right-click any thumbnail for insert/replace actions.*

</details>

<details>
<summary><strong>Configuration (<code>~/.config/papertray/settings.json</code>)</strong></summary>

Default destination: `~/Documents/Archive`. Open **Settings** (`Ctrl+,`) to configure:
- **Destination & Default Subfolder**: Local path (`~/...`) or SMB URI (`smb://server/share/folder`), plus an optional default subfolder pre-selected on startup.
- **Filename Template**: Defaults to `{date}_{subject}_{sender}` with live preview and `{date}`, `{title}` / `{subject}`, `{party}` / `{sender}` tokens.
- **Scan Enhancements**: Auto-deskew, auto-crop scanned pages, blank-page skipping during scan, and default tone (`Original`, `Whiten Paper`, or `Crisp B&W`).
- **OCR & PDF Output**: PDF/A OCR toggle, readable multi-language chips + rootless in-app `tessdata_fast` installer, opt-in OCR-stage sideways auto-rotation and extra OCR tilt fix (off by default for strict preview-to-PDF fidelity), dust & shadow cleanup (`Off`, `Hidden OCR copy only`, `Apply to saved PDF pages too`), and PDF compression (`No compression`, `Lossless`, `Balanced`, `Compact`).
- **AI Auto-Naming**: Provider (`Auto (System / Local)`, `Antigravity CLI (agy)`, `Claude CLI`, `Codex CLI`, or `OpenAI / Ollama API`), optional model, auto-fill on scan, and endpoint/key.

</details>

<details>
<summary><strong>Build, runtime & optional dependencies</strong></summary>

- **Build**: `g++`, `make`, Qt 6 (`qmake6`, `qt6-base`, `qt6-declarative`, `qt6-svg`)
- **Runtime**: Qt 6 (`qt6-base`, `qt6-declarative`, `qt6-svg`, `qt6-wayland`), `sane` (`scanimage`), `poppler` (`pdftoppm` / `pdftotext` / `pdfunite`), `glib2` (`gio`), `xdg-desktop-portal`
- **Optional (Recommended)**: `sane-airscan` (driverless eSCL/WSD network scanning), `ocrmypdf` & `tesseract` (searchable PDF/A OCR), `qpdf` (lossless native PDF editing/merging, fast pre-OCR merging, PDF `/Info` metadata, and AES-256 PDF encryption), `gvfs-smb` (SMB/CIFS mounting)

</details>

## Contributing

Bug reports, scanner compatibility feedback, translations (`src/i18n/`), and pull requests are welcome — see [CHANGELOG.md](CHANGELOG.md) for full release notes and [GitHub Issues](https://github.com/tianshanghong/papertray/issues) to report a bug or add a scanner.

## License

MIT — see [LICENSE](LICENSE).
