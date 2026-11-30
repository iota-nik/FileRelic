#include <QApplication>
#include <QStringList>
#include <iostream>

#include "main_window.h"
#include "pdf_report.h"

int main(int argc, char* argv[]) {
    QApplication application(argc, argv);
    const QStringList arguments = application.arguments();

    if (arguments.size() >= 2 && arguments.at(1) == QStringLiteral("--export-pdf")) {
        if (arguments.size() != 4) {
            std::cerr << "Usage: filerelic-gui --export-pdf <manifest.json> <out.pdf>\n";
            return 2;
        }
        QString err;
        if (!filerelic_gui::export_manifest_file_to_pdf(arguments.at(2), arguments.at(3), err)) {
            std::cerr << "filerelic-gui --export-pdf: " << err.toStdString() << '\n';
            return 1;
        }
        return 0;
    }

    MainWindow window;
    window.show();
    if (arguments.size() > 1) {
        window.loadImage(arguments.at(1));   // optional: filerelic-gui <image>
    }
    return application.exec();
}
