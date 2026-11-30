#!/usr/bin/env python3
"""Export a saved FileRelic JSON manifest to a printable HTML or PDF report."""

import argparse
import json
from html import escape
from pathlib import Path


STYLE = '''
body { font: 16px/1.5 system-ui, sans-serif; color: #19232e; margin: 2em auto; max-width: 60em; padding: 0 1.2em }
h1,h2,h3 { line-height: 1.2; break-after: avoid }
h2 { border-bottom: 1px solid #76818a; margin-top: 1.6em }
dl { display: grid; grid-template-columns: minmax(7em, 28%) 1fr; gap: .25em .75em }
dl { margin: .25em 0 } dt { font-weight: 600 } dd { margin: 0; overflow-wrap: anywhere; white-space: pre-wrap }
li,h1,h3 { overflow-wrap: anywhere } article { border-left: 3px solid #76818a; padding-left: 1em }
@media print { body { font-size: 10pt; max-width: none; margin: 0 } article { break-inside: avoid } }
@page { margin: 17mm }
'''


def value(raw):
    if raw is None or raw == '':
        return 'Unrecorded'
    if isinstance(raw, bool):
        return 'Yes' if raw else 'No'
    if isinstance(raw, (list, dict)):
        raise ValueError('expected a scalar field')
    return str(raw)


def fields(record, labels):
    if not isinstance(record, dict):
        raise ValueError('expected an object')
    return [(label, value(record.get(key))) for key, label in labels]


def items(record, key):
    group = record.get(key, [])
    if not isinstance(group, list):
        raise ValueError(f'{key} must be an array')
    return group


def report_sections(manifest):
    if not isinstance(manifest, dict) or (manifest.get('schema_version'), manifest.get('tool')) != ('1.0', 'FileRelic'):
        raise ValueError('expected a FileRelic schema 1.0 manifest')
    for key in ('status', 'image_path', 'partitions'):
        if key not in manifest:
            raise ValueError(f'missing {key}')
    yield 'Case details', fields(manifest, [
        ('case_name','Case'), ('examiner','Examiner'), ('generated_at','Manifest generated'),
        ('tool_version','FileRelic version'), ('status','Inspection status'), ('output_directory','Output directory')])
    yield 'Source image', fields(manifest, [
        ('image_path','Recorded path'), ('image_size_bytes','Bytes'), ('image_sha256','Recorded SHA-256'),
        ('partition_table','Partition table')])
    partitions = items(manifest, 'partitions')
    if not partitions:
        yield 'Partitions', [('', 'No partitions recorded.')]
    for p in partitions:
        if not isinstance(p, dict):
            raise ValueError('expected partition object')
        rows = fields(p, [ ('name','Name'), ('type_name','Type'), ('type_code','Type code'),
            ('start_sector','Start sector'), ('sector_count','Sector count'), ('start_byte','First byte'),
            ('length_bytes','Length in bytes'), ('range_valid','Within bounds'), ('logical','Logical partition'),
            ('extended','Extended container')])
        filesystem = p.get('filesystem', {})
        rows += fields(filesystem, [('kind','Filesystem identification')])
        if filesystem.get('summary'):
            rows += fields(filesystem, [('summary','Filesystem support')])
        yield f'Partition {value(p.get("number"))}', rows
    for key in ('warnings', 'diagnostics'):
        yield key.capitalize(), [('', value(x)) for x in items(manifest, key)] or [('', 'None recorded.')]
    actions = items(manifest, 'actions')
    if not actions:
        yield 'Recorded actions', [('', 'No actions recorded.')]
    for i, action in enumerate(actions, 1):
        yield f'Action {i}', fields(action, [ ('operation','Operation'), ('source_path','Source path'),
            ('status','Result'), ('output_path','Output path'), ('bytes_written','Bytes written'),
            ('sha256','Output SHA-256'), ('note','Notes')])


TITLE = 'FileRelic investigation report'
HASH_NOTE = 'Output hashes identify the bytes written. A recovered file can contain changed or incomplete data.'


def render_html(sections):
    html = ['<!doctype html><html lang="en"><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">',
            f'<title>{TITLE}</title><style>{STYLE}</style><main><h1>{TITLE}</h1>']
    for heading, rows in sections:
        html.append(f'<h2>{escape(heading)}</h2>')
        for label, data in rows:
            if label:
                html.append(f'<dl><dt>{escape(label)}</dt><dd>{escape(data)}</dd></dl>')
            else:
                html.append(f'<p>{escape(data)}</p>')
    html.append(f'<p>{HASH_NOTE}</p></main></html>')
    return '\n'.join(html).encode('utf-8')


def render_pdf(sections, font_path=None):
    from io import BytesIO
    try:
        from reportlab.lib import colors
        from reportlab.lib.pagesizes import A4
        from reportlab.lib.styles import getSampleStyleSheet
        from reportlab.pdfbase import pdfmetrics
        from reportlab.pdfbase.ttfonts import TTFont
        from reportlab.platypus import SimpleDocTemplate, Paragraph, Spacer
    except ImportError as error:
        raise ValueError('PDF export requires ReportLab. Install reportlab or export HTML and print it.') from error

    styles = getSampleStyleSheet()
    if font_path:
        pdfmetrics.registerFont(TTFont('CaseFont', str(font_path)))
        styles['BodyText'].fontName = 'CaseFont'
        styles['Heading2'].fontName = 'CaseFont'
    body = styles['BodyText']
    body.fontSize = 10
    body.leading = 13
    body.spaceBefore = 2
    story = [Paragraph(TITLE, styles['Title'])]
    for heading, rows in sections:
        story.append(Paragraph(escape(heading), styles['Heading2']))
        for label, data in rows:
            prefix = escape(label) + ' — ' if label else ''
            story.append(Paragraph(prefix + escape(data).replace('\n', '<br/>'), body))
    story += [Spacer(1, 12), Paragraph(HASH_NOTE, body)]
    stream = BytesIO()
    def footer(canvas, doc):
        canvas.saveState()
        canvas.setFont('Helvetica', 9)
        canvas.setFillColor(colors.HexColor('#425163'))
        canvas.drawRightString(A4[0] - 48, 26, str(doc.page))
        canvas.restoreState()
    doc = SimpleDocTemplate(stream, pagesize=A4, title=TITLE, leftMargin=48, rightMargin=48,
                            topMargin=48, bottomMargin=52)
    doc.build(story, onFirstPage=footer, onLaterPages=footer)
    return stream.getvalue()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('manifest', type=Path)
    parser.add_argument('output', type=Path, help='new .html or .pdf file')
    parser.add_argument('--font', type=Path, help='TrueType font containing the characters in the case (PDF)')
    args = parser.parse_args()
    kind = args.output.suffix.lower()
    if kind not in {'.html', '.pdf'}:
        parser.error('output must be an .html or .pdf file')
    try:
        manifest = json.loads(args.manifest.read_text(encoding='utf-8'))
        sections = report_sections(manifest)
        content = render_html(sections) if kind == '.html' else render_pdf(sections, args.font)
        with args.output.open('xb') as dest:
            dest.write(content)
    except (OSError, ValueError, RecursionError) as error:
        parser.exit(1, f'Cannot export case report: {error}\n')
    print(args.output)


if __name__ == '__main__':
    main()
