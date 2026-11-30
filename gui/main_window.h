#pragma once

#include <QMainWindow>
#include <QFutureWatcher>
#include <QProgressBar>
#include <QString>

#include "case_manifest.h"
#include "image_inspector.h"
#include "volume_access.h"

struct ManifestWriteResult {
    QString path;
    QString error;
};

struct CandidateLoadResult {
    filerelic::ListingResult live;
    filerelic::DeletedListingResult deleted;
    bool included_deleted = false;
};

class QComboBox;
class QCheckBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QSplitter;
class QToolButton;
class QVBoxLayout;
class QWidget;

class MainWindow final : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr, const QString& outputDirectory = {});
    // Selects and inspects an image (used by `filerelic-gui <image>`).
    void loadImage(const QString& imagePath);
    bool exportPdfToPath(const QString& pdfPath, QString& errorOut);

private slots:
    void chooseImage();
    void analyzeImage();
    void chooseOutputDirectory();
    void exportCaseReport();
    void exportPdfReport();
    void refreshCandidates();
    void navigateUp();
    void extractSelectedCandidate();
    void inspectionFinished();
    void extractionFinished();
    void manifestWriteFinished();
    void candidatesFinished();
    void toggleRawLog(bool visible);
    void toggleDetails(bool shown);

private:
    void inspectImage(const QString& imagePath);
    void renderResults(const filerelic::InspectionReport& report);
    void clearResults();
    void addSectionCard(const filerelic::ReportSection& section);
    void addResultCard(const QString& title, const QString& content, const QString& tone = {});
    void updateWorkflowState();
    void setStatusMessage(const QString& message, const QString& tone = {});
    bool saveAutomaticManifest();
    void startManifestWrite(const QString& path,
                            const filerelic::CaseManifestOptions& options,
                            bool automatic);
    void populateFileSystems();

    QLabel* selectedImage_;
    QLabel* imageDetails_;
    QLabel* status_;
    QPushButton* chooseButton_;
    QPushButton* analyzeButton_;
    QPushButton* cancelButton_;
    std::shared_ptr<std::atomic_bool> stop_;
    QPushButton* reportButton_;
    QPushButton* pdfButton_;
    QPushButton* destinationButton_;
    QPushButton* refreshCandidatesButton_;
    QPushButton* upDirectoryButton_;
    QPushButton* extractButton_;
    QComboBox* partitionSelector_;
    QLineEdit* candidatePath_;
    QCheckBox* showDeleted_;
    QListWidget* candidateList_;
    QPlainTextEdit* rawLog_;
    QToolButton* rawLogToggle_;
    QCheckBox* detailsToggle_;
    QProgressBar* workflowProgress_;
    QLabel* exportLocation_;
    QWidget* resultsContainer_;
    QVBoxLayout* resultsLayout_;
    QFutureWatcher<filerelic::InspectionReport>* inspectionWatcher_;
    QFutureWatcher<filerelic::ExtractionResult>* extractionWatcher_;
    QFutureWatcher<ManifestWriteResult>* manifestWatcher_;
    QFutureWatcher<CandidateLoadResult>* candidatesWatcher_;
    QString selectedImagePath_;
    QString exportDirectory_;
    QString automaticManifestPath_;
    bool pendingManifestAutomatic_ = false;
    QString currentDirectory_ = "/";
    QString pendingExtractionPath_;
    QString pendingBrowsePath_;
    bool pendingExtractionDeleted_ = false;
    bool pendingExtractionDirectory_ = false;
    QString rawReport_;
    std::vector<filerelic::CaseActionInfo> caseActions_;
    filerelic::InspectionReport report_;
    bool haveReport_ = false;
};
