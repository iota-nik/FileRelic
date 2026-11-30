#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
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

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Inspect a disk image read-only."));
    parser.addHelpOption();
    parser.addPositionalArgument(QStringLiteral("image"), QStringLiteral("Disk image to open."),
                                 QStringLiteral("[image]"));
    const QCommandLineOption outputFolder(QStringLiteral("output-folder"),
        QStringLiteral("Set the destination for reports and extracted files."), QStringLiteral("directory"));
    parser.addOption(outputFolder);
    parser.process(application);

    const QStringList images = parser.positionalArguments();
    const QString destination = parser.value(outputFolder);
    if (images.size() > 1 || (parser.isSet(outputFolder) && destination.isEmpty())) {
        std::cerr << "Usage: filerelic-gui [--output-folder <directory>] [image]\n";
        return 2;
    }
    MainWindow window(nullptr, destination.isEmpty() ? QString() : QDir(destination).absolutePath());
    window.show();
    if (!images.isEmpty()) window.loadImage(images.first());
    return application.exec();
}
