---
name: papertray
description: >
  Scan documents from SANE scanners, run OCR into searchable PDF/A files, and
  archive PDFs to local folders or SMB shares using the papertray CLI.
---

# Papertray CLI

`papertray` provides headless subcommands for scanning, OCR, and archiving documents
without launching a window. Pass `--json` to any command for machine-readable output.

## Commands

```bash
# List detected scanners
papertray scanners --json

# Check configuration, archive destination, and tool availability
papertray status --json

# Scan pages from a scanner, run OCR, and archive
papertray scan \
  --source ADF \
  --duplex \
  --mode Color \
  --resolution 300 \
  --size Auto \
  --crop-preset id1 \
  --enhance document \
  --deskew \
  --auto-crop \
  --skip-blank \
  --optimize 1 \
  --date 2026-11-29 \
  --subject "Lease Agreement" \
  --sender "Northwind Properties" \
  --subfolder "Contracts" \
  --password "optional-secret" \
  --json

# OCR and archive an existing PDF
papertray archive /path/to/letter.pdf \
  --date 2026-11-29 \
  --subject "Invoice" \
  --sender "Utility Co" \
  --dest "smb://server/share/Archive" \
  --optimize 2 \
  --password "optional-secret" \
  --json

# Open the desktop window (optionally loading a PDF or image)
papertray open [file]
```

## Notes

- Settings live in `~/.config/papertray/settings.json` and default to `~/Documents/Archive`.
- `--duplex` automatically uses the scanner's hardware 2-sided ADF feeder option when supported.
- `--crop-preset <key>` center-crops to standard physical sizes (e.g. `id1`, `id2`, `biz_us`, `biz_iso`, `biz_cn`, `passport_page`, `passport_spread`, `check_personal`, `check_business`, `receipt_80`, `receipt_58`, `env10`, `dl`, `c5`, `c6`, `photo_4x6`, `photo_passport_iso`, `letter`, `a4`, `legal`, `a5`, `a6`, `b5`, `statement`).
- `--subfolder <path>` supports nested archive paths (e.g. `"Medical/Dental"` or `"Taxes/2026"`), creating missing parent/child folders on archive.
- `--password <pw>` encrypts the output PDF with AES-256 via `qpdf`.
- SMB destinations (`smb://server/share/folder`) are mounted automatically via `gio mount` using desktop keyring credentials.
- Commands exit `0` on success and `1` on error with details written to `stderr`.
