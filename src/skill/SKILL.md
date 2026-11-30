---
name: folio
description: >
  Scan documents from SANE scanners, run OCR into searchable PDF/A files, and
  archive PDFs to local folders or SMB shares using the folio CLI.
---

# Folio CLI

`folio` provides headless subcommands for scanning, OCR, and archiving documents
without launching a window. Pass `--json` to any command for machine-readable output.

## Commands

```bash
# List detected scanners
folio scanners --json

# Check configuration, archive destination, and tool availability
folio status --json

# Scan pages from a scanner, run OCR, and archive
folio scan \
  --source ADF \
  --mode Color \
  --resolution 300 \
  --size Auto \
  --date 2026-11-29 \
  --subject "Lease Agreement" \
  --sender "Northwind Properties" \
  --subfolder "Contracts" \
  --json

# OCR and archive an existing PDF
folio archive /path/to/letter.pdf \
  --date 2026-11-29 \
  --subject "Invoice" \
  --sender "Utility Co" \
  --dest "smb://server/share/Archive" \
  --json

# Open the desktop window (optionally loading a PDF or image)
folio open [file]
```

## Notes

- Settings live in `~/.config/folio/settings.json` and default to `~/Documents/Archive`.
- SMB destinations (`smb://server/share/folder`) are mounted automatically via `gio mount` using desktop keyring credentials.
- Commands exit `0` on success and `1` on error with details written to `stderr`.
