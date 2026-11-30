#include "pdf_report.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPageLayout>
#include <QPageSize>
#include <QPainter>
#include <QPdfWriter>
#include <QRectF>
#include <QTextDocument>

namespace filerelic_gui {
namespace {

QString valOrUnrecorded(const QString& s) {
    return s.trimmed().isEmpty() ? QStringLiteral("Unrecorded") : s.toHtmlEscaped();
}

QString jsonStr(const QJsonObject& obj, const char* key) {
    const QJsonValue v = obj.value(QLatin1String(key));
    if (v.isString()) return v.toString();
    if (v.isDouble()) return QString::number(static_cast<qint64>(v.toDouble()));
    return {};
}

QString firstNonEmpty(const QJsonObject& obj, const char* key1, const char* key2) {
    const QString a = jsonStr(obj, key1);
    return a.isEmpty() ? jsonStr(obj, key2) : a;
}

QString describeFsSupport(const QString& kind) {
    if (kind == QLatin1String("ext2") || kind == QLatin1String("ext3") || kind == QLatin1String("ext4")) {
        return kind + QStringLiteral(" (listing, extraction, deleted recovery)");
    }
    if (kind == QLatin1String("NTFS") || kind == QLatin1String("ntfs")) {
        return QStringLiteral("NTFS (signature / optional TSK inventory)");
    }
    if (!kind.isEmpty()) {
        return kind + QStringLiteral(" (signature detection only)");
    }
    return {};
}

} // namespace

bool export_manifest_to_pdf(const QJsonObject& manifest,
                            const QString& pdfPath,
                            QString& errorOut) {
    if (pdfPath.trimmed().isEmpty()) {
        errorOut = QStringLiteral("Output PDF path is empty.");
        return false;
    }

    const QString caseName = valOrUnrecorded(jsonStr(manifest, "case_name"));
    const QString generatedAt = valOrUnrecorded(firstNonEmpty(manifest, "generated_at", "generated_at_utc"));
    const QJsonObject source = manifest.value(QStringLiteral("source")).toObject();
    const QString srcPath = valOrUnrecorded(
        jsonStr(manifest, "image_path").isEmpty() ? jsonStr(source, "path") : jsonStr(manifest, "image_path"));
    const QString srcSize = valOrUnrecorded(
        jsonStr(manifest, "image_size_bytes").isEmpty() ? jsonStr(source, "size_bytes") : jsonStr(manifest, "image_size_bytes"));
    const QString srcSha = valOrUnrecorded(
        jsonStr(manifest, "image_sha256").isEmpty() ? jsonStr(source, "sha256") : jsonStr(manifest, "image_sha256"));

    QString html;
    html += QStringLiteral(
        "<html><head><style>"
        "body { font-family: sans-serif; font-size: 9pt; color: #1a1a1a; }"
        "h1 { font-size: 16pt; margin-bottom: 2pt; color: #0f2942; }"
        "h2 { font-size: 11pt; margin-top: 12pt; margin-bottom: 4pt; color: #0f2942; border-bottom: 1px solid #cbd5e1; }"
        "table { width: 100%; border-collapse: collapse; margin-top: 4pt; table-layout: fixed; }"
        "th, td { border: 1px solid #cbd5e1; padding: 4pt; text-align: left; vertical-align: top; word-wrap: break-word; overflow-wrap: break-word; }"
        "th { background-color: #f1f5f9; font-weight: bold; }"
        ".meta { color: #475569; font-size: 8.5pt; margin-bottom: 10pt; }"
        "</style></head><body>");

    // 1. Title + case name + generation time
    html += QStringLiteral("<h1>FileRelic Investigation Report</h1>");
    html += QStringLiteral("<div class='meta'><b>Case:</b> %1 &nbsp;|&nbsp; <b>Generated (UTC):</b> %2</div>")
                .arg(caseName, generatedAt);

    // 2. Evidence image
    html += QStringLiteral("<h2>Evidence Image</h2><table>"
                           "<tr><th width='22%'>Path</th><td>%1</td></tr>"
                           "<tr><th>Size (bytes)</th><td>%2</td></tr>"
                           "<tr><th>SHA-256</th><td>%3</td></tr>"
                           "</table>")
                .arg(srcPath, srcSize, srcSha);

    // 3. Partition table summary with bounds
    html += QStringLiteral("<h2>Partition Table Summary</h2>");
    const QJsonArray partitions = manifest.value(QStringLiteral("partitions")).toArray();
    if (partitions.isEmpty()) {
        html += QStringLiteral("<p>Unrecorded</p>");
    } else {
        html += QStringLiteral("<table><tr><th width='8%'>#</th><th width='22%'>Type</th><th width='18%'>Start (bytes)</th><th width='18%'>Size (bytes)</th><th width='34%'>Filesystem / Support</th></tr>");
        for (const QJsonValue& pv : partitions) {
            const QJsonObject p = pv.toObject();
            const QJsonObject fs = p.contains(QStringLiteral("filesystem"))
                                       ? p.value(QStringLiteral("filesystem")).toObject()
                                       : p.value(QStringLiteral("file_system")).toObject();
            const QString fsSummaryRaw = jsonStr(fs, "summary").isEmpty()
                                             ? describeFsSupport(jsonStr(fs, "kind"))
                                             : jsonStr(fs, "summary");
            html += QStringLiteral("<tr><td>%1</td><td>%2</td><td>%3</td><td>%4</td><td>%5</td></tr>")
                        .arg(valOrUnrecorded(jsonStr(p, "number")),
                             valOrUnrecorded(jsonStr(p, "type_name")),
                             valOrUnrecorded(firstNonEmpty(p, "start_byte", "start_bytes")),
                             valOrUnrecorded(firstNonEmpty(p, "length_bytes", "size_bytes")),
                             valOrUnrecorded(fsSummaryRaw));
        }
        html += QStringLiteral("</table>");
    }

    // 4. Warnings / diagnostics
    html += QStringLiteral("<h2>Warnings &amp; Diagnostics</h2>");
    const QJsonArray warnings = manifest.value(QStringLiteral("warnings")).toArray();
    if (warnings.isEmpty()) {
        html += QStringLiteral("<p>None recorded.</p>");
    } else {
        html += QStringLiteral("<ul>");
        for (const QJsonValue& w : warnings) {
            html += QStringLiteral("<li>%1</li>").arg(valOrUnrecorded(w.toString()));
        }
        html += QStringLiteral("</ul>");
    }

    // 5. Per-extraction table
    html += QStringLiteral("<h2>Extracted &amp; Recovered Items</h2>");
    const QJsonArray actions = manifest.value(QStringLiteral("actions")).toArray();
    if (actions.isEmpty()) {
        html += QStringLiteral("<p>No extractions recorded.</p>");
    } else {
        html += QStringLiteral("<table><tr><th width='20%'>Source Path</th><th width='22%'>Output Path</th><th width='11%'>Status</th><th width='10%'>Bytes</th><th width='22%'>SHA-256</th><th width='15%'>Notes</th></tr>");
        for (const QJsonValue& av : actions) {
            const QJsonObject a = av.toObject();
            html += QStringLiteral("<tr><td>%1</td><td>%2</td><td>%3</td><td>%4</td><td>%5</td><td>%6</td></tr>")
                        .arg(valOrUnrecorded(jsonStr(a, "source_path")),
                             valOrUnrecorded(jsonStr(a, "output_path")),
                             valOrUnrecorded(jsonStr(a, "status")).toUpper(),
                             valOrUnrecorded(jsonStr(a, "bytes_written")),
                             valOrUnrecorded(jsonStr(a, "sha256")),
                             valOrUnrecorded(firstNonEmpty(a, "note", "notes")));
        }
        html += QStringLiteral("</table>");
    }

    // 6. Limitations
    html += QStringLiteral(
        "<h2>Limitations</h2>"
        "<p>FileRelic inspects disk images strictly read-only and never mounts or modifies evidence. "
        "A filesystem signature match is evidence, not proof of full filesystem support. "
        "A SHA-256 hash of an extracted file proves the integrity of the written output bytes only; "
        "it does not prove that a deleted or partial recovery matches the original file.</p>"
        "</body></html>");

    QPdfWriter writer(pdfPath);
    writer.setResolution(96);
    writer.setPageSize(QPageSize(QPageSize::A4));
    writer.setPageMargins(QMarginsF(15, 15, 15, 18), QPageLayout::Millimeter);
    writer.setTitle(QStringLiteral("FileRelic Investigation Report"));

    QTextDocument doc;
    doc.setHtml(html);
    const QRectF pageRect = writer.pageLayout().paintRectPixels(writer.resolution());
    doc.setPageSize(QSizeF(pageRect.width(), pageRect.height() - 40));

    QPainter painter(&writer);
    if (!painter.isActive()) {
        errorOut = QStringLiteral("Could not open PDF writer for: %1").arg(pdfPath);
        return false;
    }

    const int totalPages = doc.pageCount();
    for (int page = 0; page < totalPages; ++page) {
        if (page > 0) writer.newPage();
        painter.save();
        painter.translate(0, -page * doc.pageSize().height());
        const QRectF clip(0, page * doc.pageSize().height(), doc.pageSize().width(), doc.pageSize().height());
        doc.drawContents(&painter, clip);
        painter.restore();

        // Footer with page numbers
        painter.save();
        painter.setPen(QColor(100, 116, 139));
        QFont f = painter.font();
        f.setPointSize(8);
        painter.setFont(f);
        const QString footer = QStringLiteral("FileRelic Read-Only Forensic Report  |  Page %1 of %2")
                                   .arg(page + 1)
                                   .arg(totalPages);
        painter.drawText(QRectF(0, doc.pageSize().height() + 8, doc.pageSize().width(), 24),
                         Qt::AlignRight | Qt::AlignVCenter, footer);
        painter.restore();
    }

    return true;
}

bool export_manifest_file_to_pdf(const QString& manifestJsonPath,
                                 const QString& pdfPath,
                                 QString& errorOut) {
    QFile f(manifestJsonPath);
    if (!f.open(QIODevice::ReadOnly)) {
        errorOut = QStringLiteral("Could not open manifest: %1").arg(manifestJsonPath);
        return false;
    }
    QJsonParseError parseErr;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &parseErr);
    if (parseErr.error != QJsonParseError::NoError || !doc.isObject()) {
        errorOut = QStringLiteral("Invalid JSON manifest: %1").arg(parseErr.errorString());
        return false;
    }
    return export_manifest_to_pdf(doc.object(), pdfPath, errorOut);
}

} // namespace filerelic_gui
