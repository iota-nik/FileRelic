#include "main_window.h"

#include <QApplication>
#include <QComboBox>
#include <QCheckBox>
#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>
#include <QListWidget>
#include <QPalette>
#include <QPixmap>
#include <QPushButton>
#include <QScrollArea>
#include <QStyleOptionButton>
#include <QTimer>
#include <QtTest/QtTest>

class GuiExt4Test : public QObject {
    Q_OBJECT
public:
    GuiExt4Test(QString imagePath, QString outDir)
        : imagePath_(std::move(imagePath)), outDir_(std::move(outDir)) {}

private slots:
    void inspectBrowseResizeAndGrab() {
        MainWindow window(nullptr, outDir_);
        window.resize(1280, 800);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        window.loadImage(imagePath_);

        // Prove event loop keeps ticking during async work
        int ticks = 0;
        QTimer timer;
        connect(&timer, &QTimer::timeout, [&]() { ++ticks; });
        timer.start(10);

        auto* partCombo = window.findChild<QComboBox*>();
        QVERIFY(partCombo != nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(partCombo->count() > 0, 10000);
        QVERIFY(ticks > 0);

        // Exercise MainWindow::exportPdfToPath (GUI PDF export code path)
        QString pdfErr;
        const QString guiPdfPath = outDir_ + "/gui-button-export.pdf";
        QVERIFY2(window.exportPdfToPath(guiPdfPath, pdfErr), qPrintable(pdfErr));
        QFile pdfFile(guiPdfPath);
        QVERIFY(pdfFile.open(QIODevice::ReadOnly));
        QVERIFY(pdfFile.read(5) == "%PDF-");

        // Verify PDF text does not have "Unrecorded" for populated fields
        QProcess pdftotext;
        pdftotext.start(QStringLiteral("pdftotext"), {guiPdfPath, QStringLiteral("-")});
        QVERIFY2(pdftotext.waitForFinished(5000), qPrintable(pdftotext.errorString()));
        const QByteArray pdfError = pdftotext.readAllStandardError();
        QVERIFY2(pdftotext.exitStatus() == QProcess::NormalExit && pdftotext.exitCode() == 0,
                 pdfError.constData());
        const QString pdfText = QString::fromUtf8(pdftotext.readAllStandardOutput());
        QVERIFY2(!pdfText.contains(QStringLiteral("17825792")) ? !pdfText.contains(QStringLiteral("Path Unrecorded")) : true,
                 "Image path must not be Unrecorded");
        QVERIFY2(!pdfText.contains(QStringLiteral("Path\n\nUnrecorded")) &&
                 !pdfText.contains(QStringLiteral("SHA-256\n\nUnrecorded")),
                 "Image path and SHA-256 must not be Unrecorded");

        // Resize to 3 sizes and grab screenshots
        for (const QSize sz : {QSize(800, 600), QSize(1280, 800), QSize(1920, 1080)}) {
            window.resize(sz);
            QTest::qWait(50);
            QCOMPARE(window.size(), sz);
            if (sz == QSize(800, 600)) {
                auto* scroll = window.findChild<QScrollArea*>("leftScroll");
                QVERIFY(scroll);
                for (const QString& text : {QStringLiteral("Choose output folder"),
                                            QStringLiteral("Export case report")}) {
                    QPushButton* button = nullptr;
                    for (auto* candidate : scroll->findChildren<QPushButton*>()) {
                        if (candidate->text() == text) {
                            button = candidate;
                            break;
                        }
                    }
                    QVERIFY2(button, qPrintable(text));
                    const QRect bounds(button->mapTo(scroll->viewport(), QPoint()), button->size());
                    QVERIFY2(scroll->viewport()->rect().contains(bounds),
                             qPrintable(text + " is clipped by the viewport"));
                    QStyleOptionButton option;
                    option.initFrom(button);
                    option.text = text;
                    const QRect contents = button->style()->subElementRect(
                        QStyle::SE_PushButtonContents, &option, button);
                    QVERIFY2(contents.width() >= button->fontMetrics().horizontalAdvance(text),
                             qPrintable(text + " does not fit in the button"));
                }
            }
            const QPixmap pix = window.grab();
            QVERIFY(!pix.isNull());
            const QString pngPath = QString("%1/gui-%2x%3.png").arg(outDir_).arg(sz.width()).arg(sz.height());
            QVERIFY(pix.save(pngPath));
        }

        // Light palette screenshot at 800x600
        QPalette lightPal = QApplication::style()->standardPalette();
        QApplication::setPalette(lightPal);
        window.resize(800, 600);
        QTest::qWait(50);
        QVERIFY(window.grab().save(outDir_ + "/gui-light-800x600.png"));
    }

    void browseExtractNtfsAndReport() {
        MainWindow window(nullptr, outDir_);
        window.show();
        window.loadImage(imagePath_);

        auto* candidates = window.findChild<QListWidget*>();
        auto* path = window.findChild<QLineEdit*>();
        QVERIFY(candidates);
        QVERIFY(path);
        auto button = [&](const QString& label) -> QPushButton* {
            for (auto* candidate : window.findChildren<QPushButton*>()) {
                if (candidate->text() == label) return candidate;
            }
            return nullptr;
        };
        auto findItem = [&](const QString& prefix) -> QListWidgetItem* {
            for (int i = 0; i < candidates->count(); ++i) {
                if (candidates->item(i)->text().startsWith(prefix)) return candidates->item(i);
            }
            return nullptr;
        };
        auto* go = button("Go");
        auto* extract = button("Extract selected");
        QVERIFY(go);
        QVERIFY(extract);
        QTRY_VERIFY(findItem("[Folder] nested"));
        for (auto* checkbox : window.findChildren<QCheckBox*>()) {
            if (checkbox->text() == "Include deleted names") QVERIFY(!checkbox->isEnabled());
        }
        QTRY_VERIFY(go->isEnabled());
        path->setText("/nested");
        go->click();
        const QString filename = QString::fromUtf8("café notes.txt");
        const QString item = "[File] " + filename;
        QTRY_VERIFY(findItem(item));
        candidates->setCurrentItem(findItem(item));
        QTRY_VERIFY(extract->isEnabled());
        extract->click();

        const QDir output(outDir_);
        const QDir fixture = QFileInfo(imagePath_).dir();
        QFile original(fixture.filePath("ntfs-fixture-originals/nested/" + filename));
        QFile recovered(output.filePath(filename));
        QVERIFY(original.open(QIODevice::ReadOnly));
        const auto expected = original.readAll();
        QTRY_COMPARE(QFileInfo(recovered).size(), expected.size());
        QVERIFY(recovered.open(QIODevice::ReadOnly));
        QCOMPARE(recovered.readAll(), expected);

        const auto actionInManifest = [&]() {
            for (const auto& name : output.entryList({"*.manifest.json"}, QDir::Files)) {
                QFile file(output.filePath(name));
                if (!file.open(QIODevice::ReadOnly)) continue;
                const auto manifest = QJsonDocument::fromJson(file.readAll()).object();
                const auto actions = manifest.value("actions").toArray();
                if (!actions.isEmpty()) return manifest;
            }
            return QJsonObject{};
        };
        QTRY_VERIFY(!actionInManifest().isEmpty());
        const auto manifest = actionInManifest();
        const auto action = manifest.value("actions").toArray().first().toObject();
        QCOMPARE(action.value("status").toString(), "complete");
        QCOMPARE(action.value("source_path").toString(), "/nested/" + filename);
        const auto hash = QCryptographicHash::hash(expected, QCryptographicHash::Sha256).toHex();
        QCOMPARE(action.value("sha256").toString().toLatin1(), hash);
        const auto filesystem = manifest.value("partitions").toArray().first().toObject()
            .value("filesystem").toObject();
        QVERIFY(filesystem.value("summary").toString().contains("allocated file listing and extraction"));

        QString error;
        const auto pdf = output.filePath("ntfs-report.pdf");
        QVERIFY2(window.exportPdfToPath(pdf, error), qPrintable(error));
        QProcess text;
        text.start("pdftotext", {pdf, "-"});
        QVERIFY(text.waitForFinished(5000));
        QCOMPARE(text.exitCode(), 0);
        const auto report = QString::fromUtf8(text.readAllStandardOutput());
        QVERIFY(report.normalized(QString::NormalizationForm_KC).simplified()
                    .contains("allocated file listing and extraction"));
        QVERIFY(report.contains("COMPLETE"));
        QVERIFY(report.contains(QString::fromLatin1(hash.left(16))));
    }

private:
    QString imagePath_;
    QString outDir_;
};

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    if (argc == 3 && QByteArray(argv[1]) == "--ntfs") {
        const QDir fixture = QFileInfo(QString::fromLocal8Bit(argv[2])).dir();
        GuiExt4Test tc(fixture.filePath("ntfs-fixture.raw"), fixture.filePath("FileRelicReports"));
        char slot[] = "browseExtractNtfsAndReport";
        char* arguments[] = {argv[0], slot, nullptr};
        return QTest::qExec(&tc, 2, arguments);
    }
    QString imagePath = argc >= 2 ? QString::fromLocal8Bit(argv[1]) : QString();
    QString outDir = argc >= 3 ? QString::fromLocal8Bit(argv[2]) : QDir::tempPath();
    GuiExt4Test tc(imagePath, outDir);
    char slot[] = "inspectBrowseResizeAndGrab";
    char outputOption[] = "-o";
    char consoleLog[] = "-,txt";
    QByteArray fileLog = QFile::encodeName(QDir(outDir).filePath("gui-ext4-qt-test.log")) + ",txt";
    char* arguments[] = {argv[0], outputOption, consoleLog, outputOption, fileLog.data(), slot, nullptr};
    return QTest::qExec(&tc, 6, arguments);
}

#include "gui_ext4_test.moc"
