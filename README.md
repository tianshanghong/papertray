# Folio

![Folio](screenshot.png)

Scan, OCR, name, and archive letters and contracts on [Omarchy](https://omarchy.org/).

## Features

- **Direct SANE scanning**: Discovers USB and network (`sane-airscan` / eSCL / WSD) scanners with Flatbed, ADF batch scanning, Color/Gray mode, DPI, and Page Size (`Auto`, `Letter`, `A4`, `A5`, `Legal`) selection.
- **Guided 2-step manual duplex**: Switch to **2-Sided** for single-sided ADF feeders — scan front pages, flip the stack, and follow the on-screen prompt to scan backs and interleave pages automatically (with reversed or forward stack order).
- **Page preparation**: Drag-and-drop or import existing PDFs and images, preview pages, rotate, reorder, delete, and undo/redo (`Ctrl+Z` / `Ctrl+Shift+Z`).
- **AI auto-naming & structured templates**: Click **✦ AI** (`Ctrl+G`) to extract document text locally and auto-fill **Date**, **Title**, and **From / Party** using Antigravity (`agy`), `claude`, `codex`, Ollama, or OpenAI-compatible APIs — automatically following Omarchy's Agents panel order, default agent (`~/.config/omarchy/defaults/agent`), and active subscription accounts — rendered via live filename templates (`{date}_{subject}_{sender}` / `{date}_{title}_{party}`).
- **Searchable PDF/A OCR**: Automatically deskews, rotates, cleans, and embeds multi-language OCR text layers using `ocrmypdf`.
- **Local & SMB archiving**: Archive directly to any local directory or `smb://server/share/folder` (auto-mounting via `gio` and desktop keyring credentials), with subfolder browsing/creation, non-clobbering collision handling, and size verification.
- **Omarchy native**: Live theme accent, Hyprland corner rounding, live language switching across Omarchy locales, and native `xdg-desktop-portal` file dialogs.

## Keyboard Shortcuts

| Shortcut | Action |
|---|---|
| `Space` | Scan pages (or scan backs in Step 2 of 2-Sided mode) |
| `Shift + Space` | Scan back sides and interleave |
| `Ctrl + O` | Import PDF or images |
| `Ctrl + G` | Auto-fill Date, Title, and From / Party with AI |
| `Ctrl + Return` | Archive PDF |
| `[` / `]` | Rotate selected page left / right |
| `Up` / `Down` | Select previous / next page |
| `I` | Combine front & back sides |
| `Del` / `Backspace` | Delete selected page |
| `Ctrl + Z` / `Ctrl + Shift + Z` | Undo / Redo |
| `Ctrl + ,` | Open settings |
| `?` | Toggle shortcuts overlay |
| `Q` | Quit |

## Configuration

Settings are stored in `~/.config/folio/settings.json` (defaulting to `~/Documents/Archive`).

Open **Settings** (`Ctrl+,`) to configure:
- **Archive Destination**: A local folder path or an SMB URI (`smb://server/share/folder`).
- **Default Subfolder**: Optional subfolder automatically selected on startup.
- **Filename Template**: Defaults to `{date}_{subject}_{sender}` (supports `{date}`, `{title}` / `{subject}`, `{party}` / `{sender}`).
- **OCR Options**: Toggle OCR on/off, configure Tesseract languages (e.g., `chi_sim+eng`), and background cleaning.
- **AI Auto-Naming**: Choose `Auto (Omarchy / Local)` (follows Omarchy's Agents panel order, default agent, and active accounts, plus local Ollama), `Antigravity CLI (agy)`, `Claude CLI`, `Codex CLI`, or any `OpenAI / Ollama API` endpoint and model.

## Headless CLI

Folio also provides scriptable CLI commands without opening a window:

```sh
folio scanners --json
folio status --json
folio scan --source ADF --size Letter --subject "Lease Agreement" --sender "Northwind Properties" --json
folio archive ./scan.pdf --date 2026-11-29 --subject "Invoice" --sender "City Water" --json
folio skill install
```

## Build & Install

```sh
./bin/build
./bin/test
./bin/install
```

## License

MIT — see [LICENSE](LICENSE).
