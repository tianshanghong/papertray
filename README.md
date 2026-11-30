# Folio

![Folio](screenshot.png)

Scan, OCR, name, and archive letters and contracts on [Omarchy](https://omarchy.org/).

## Features

- **Direct SANE scanning**: Discovers USB and network (`sane-airscan` / eSCL / WSD) scanners with Flatbed, ADF batch scanning, Color/Gray mode, and DPI selection.
- **Manual duplex helper**: Scan front sides from an ADF, flip the stack, and click **Scan Backs** (`Shift+Space`) or **Combine Sides** (`I`) to interleave pages in order.
- **Page preparation**: Drag-and-drop or import existing PDFs and images, preview pages, rotate, reorder, delete, and undo/redo (`Ctrl+Z` / `Ctrl+Shift+Z`).
- **Structured naming**: Live filename preview using configurable templates (default `{date}_{subject}_{sender}` → `YYYY-MM-DD_Subject_Sender.pdf`) with recent sender quick-chips.
- **Searchable PDF/A OCR**: Automatically deskews, rotates, cleans, and embeds multi-language OCR text layers using `ocrmypdf`.
- **Local & SMB archiving**: Archive directly to any local directory or `smb://server/share/folder` (auto-mounting via `gio` and desktop keyring credentials), with subfolder browsing/creation, non-clobbering collision handling, and size verification.
- **Omarchy native**: Live theme accent, Hyprland corner rounding, live language switching across Omarchy locales, and native `xdg-desktop-portal` file dialogs.

## Keyboard Shortcuts

| Shortcut | Action |
|---|---|
| `Space` | Scan pages |
| `Shift + Space` | Scan back sides and interleave |
| `Ctrl + O` | Import PDF or images |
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
- **Filename Template**: Defaults to `{date}_{subject}_{sender}` (supports `{date}`, `{subject}`, `{sender}`).
- **OCR Options**: Toggle OCR on/off, configure Tesseract languages (e.g., `chi_sim+eng`), and background cleaning.

## Headless CLI

Folio also provides scriptable CLI commands without opening a window:

```sh
folio scanners --json
folio status --json
folio scan --source ADF --subject "Lease Agreement" --sender "Northwind Properties" --json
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
