# Printable case reports

From the repository root, generate a manifest and export it with Python 3. For a case with extractions, use the manifest saved by the GUI so the report includes its recorded actions.

```sh
./build/filerelic report testdata/practice-mbr.raw case.json
python3 tools/export_case_report.py case.json case.html
```

Open `case.html` in a browser. Choose **Print**, then **Save as PDF** (on Windows, **Microsoft Print to PDF** is also available). The HTML contains its styles and evidence text and works offline. Use a fresh output filename for each export. Keep the JSON alongside it for machine processing.

The report presents the source path and recorded hash, partition bounds, diagnostics, warnings, and each extraction’s result, byte count, hash, and notes. A blank field appears as **Unrecorded**. The exporter reads schema 1.0 manifests without opening the image or any paths named in the evidence.

For direct PDF export, install ReportLab in the Python environment running the exporter (`python3 -m pip install reportlab`), then run `python3 tools/export_case_report.py case.json case.pdf`. Use `--font /path/to/font.ttf` to embed a TrueType font covering the characters in the recorded filenames. HTML uses the fonts available to the browser.
