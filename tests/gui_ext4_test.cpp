#include "main_window.h"

#include <QApplication>
#include <QComboBox>
#include <QListWidget>
#include <QPixmap>
#include <QTimer>
#include <QtTest/QtTest>

class GuiExt4Test : public QObject {
    Q_OBJECT
public:
    GuiExt4Test(QString imagePath, QString outDir)
        : imagePath_(std::move(imagePath)), outDir_(std::move(outDir)) {}

private slots:
    void inspectBrowseResizeAndGrab() {
        MainWindow window;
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

        // Resize to 3 sizes and grab screenshots
        for (const QSize sz : {QSize(800, 600), QSize(1280, 800), QSize(1920, 1080)}) {
            window.resize(sz);
            QTest::qWait(50);
            QCOMPARE(window.size(), sz);
            const QPixmap pix = window.grab();
            QVERIFY(!pix.isNull());
            const QString pngPath = QString("%1/gui-%2x%3.png").arg(outDir_).arg(sz.width()).arg(sz.height());
            QVERIFY(pix.save(pngPath));
        }
    }

private:
    QString imagePath_;
    QString outDir_;
};

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    QString imagePath = argc >= 2 ? QString::fromLocal8Bit(argv[1]) : QString();
    QString outDir = argc >= 3 ? QString::fromLocal8Bit(argv[2]) : QDir::tempPath();
    GuiExt4Test tc(imagePath, outDir);
    return QTest::qExec(&tc, 1, argv);
}

#include "gui_ext4_test.moc"
