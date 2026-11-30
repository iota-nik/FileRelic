#pragma once

#include <QJsonObject>
#include <QString>

namespace filerelic_gui {

// Renders a schema 1.0 JSON case manifest into a human-readable PDF using QPdfWriter + QTextDocument.
// Returns true on success; on failure sets `errorOut` and returns false.
bool export_manifest_to_pdf(const QJsonObject& manifest,
                            const QString& pdfPath,
                            QString& errorOut);

// Convenience overload: reads `manifestJsonPath` and renders it to `pdfPath`.
bool export_manifest_file_to_pdf(const QString& manifestJsonPath,
                                 const QString& pdfPath,
                                 QString& errorOut);

} // namespace filerelic_gui
