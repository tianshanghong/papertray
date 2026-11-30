#pragma once

#include "ainamer.h"
#include "archiver.h"
#include "enhancer.h"
#include "filepicker.h"
#include "scanner.h"

#include <QHash>
#include <QMutex>
#include <QObject>
#include <QPointer>
#include <QQuickImageProvider>
#include <QSet>
#include <QTemporaryDir>
#include <QThread>
#include <QVariantList>

#include <atomic>

class PageImageProvider : public QQuickImageProvider {
public:
    PageImageProvider();

    void setPaths(const QHash<int, QString> &paths);
    QImage requestImage(const QString &id, QSize *size, const QSize &requestedSize) override;

private:
    QMutex m_mutex;
    QHash<int, QString> m_paths;
};

class Backend : public QObject {
    Q_OBJECT

    Q_PROPERTY(QVariantList scanners READ scanners NOTIFY scannersChanged)
    Q_PROPERTY(QString selectedScannerId READ selectedScannerId WRITE setSelectedScannerId NOTIFY scannerSelectionChanged)
    Q_PROPERTY(int selectedScannerIndex READ selectedScannerIndex NOTIFY scannerSelectionChanged)
    Q_PROPERTY(bool discoveringScanners READ discoveringScanners NOTIFY discoveringScannersChanged)
    Q_PROPERTY(bool scannerProbed READ scannerProbed NOTIFY scannerOptionsChanged)
    Q_PROPERTY(bool hasFlatbed READ hasFlatbed NOTIFY scannerOptionsChanged)
    Q_PROPERTY(bool hasAdf READ hasAdf NOTIFY scannerOptionsChanged)
    Q_PROPERTY(bool supportsColor READ supportsColor NOTIFY scannerOptionsChanged)
    Q_PROPERTY(bool supportsGray READ supportsGray NOTIFY scannerOptionsChanged)
    Q_PROPERTY(QVariantList availableResolutions READ availableResolutions NOTIFY scannerOptionsChanged)

    Q_PROPERTY(QString scanSource READ scanSource WRITE setScanSource NOTIFY scanParamsChanged)
    Q_PROPERTY(QString scanMode READ scanMode WRITE setScanMode NOTIFY scanParamsChanged)
    Q_PROPERTY(int scanDpi READ scanDpi WRITE setScanDpi NOTIFY scanParamsChanged)
    Q_PROPERTY(QString pageSize READ pageSize WRITE setPageSize NOTIFY scanParamsChanged)
    Q_PROPERTY(bool manualDuplexMode READ manualDuplexMode WRITE setManualDuplexMode NOTIFY scanParamsChanged)
    Q_PROPERTY(bool awaitingBackSides READ awaitingBackSides NOTIFY duplexStateChanged)
    Q_PROPERTY(int duplexFrontCount READ duplexFrontCount NOTIFY duplexStateChanged)
    Q_PROPERTY(bool reverseBackOrder READ reverseBackOrder WRITE setReverseBackOrder NOTIFY duplexStateChanged)

    Q_PROPERTY(QVariantList pagesModel READ pagesModel NOTIFY pagesChanged)
    Q_PROPERTY(int pageCount READ pageCount NOTIFY pagesChanged)
    Q_PROPERTY(int selectedPageIndex READ selectedPageIndex WRITE selectPage NOTIFY selectedPageChanged)
    Q_PROPERTY(QString selectedPreviewUrl READ selectedPreviewUrl NOTIFY selectedPageChanged)
    Q_PROPERTY(int selectedPageRotation READ selectedPageRotation NOTIFY selectedPageChanged)
    Q_PROPERTY(double selectedPageFineAngle READ selectedPageFineAngle NOTIFY selectedPageChanged)
    Q_PROPERTY(QString selectedPageEnhanceMode READ selectedPageEnhanceMode NOTIFY selectedPageChanged)
    Q_PROPERTY(bool selectedPageHasEnhancement READ selectedPageHasEnhancement NOTIFY selectedPageChanged)
    Q_PROPERTY(bool canCombineSides READ canCombineSides NOTIFY pagesChanged)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY historyChanged)
    Q_PROPERTY(bool canRedo READ canRedo NOTIFY historyChanged)
    Q_PROPERTY(bool hasUnsavedWork READ hasUnsavedWork NOTIFY documentStateChanged)

    Q_PROPERTY(int documentCount READ documentCount NOTIFY documentsChanged)
    Q_PROPERTY(int activeDocumentIndex READ activeDocumentIndex NOTIFY documentsChanged)
    Q_PROPERTY(QVariantList documentsModel READ documentsModel NOTIFY documentsChanged)
    Q_PROPERTY(bool canSplitAtSelected READ canSplitAtSelected NOTIFY documentsChanged)
    Q_PROPERTY(bool selectedStartsNewDoc READ selectedStartsNewDoc NOTIFY documentsChanged)

    Q_PROPERTY(QString dateText READ dateText WRITE setDateText NOTIFY namingChanged)
    Q_PROPERTY(QString subject READ subject WRITE setSubject NOTIFY namingChanged)
    Q_PROPERTY(QString sender READ sender WRITE setSender NOTIFY namingChanged)
    Q_PROPERTY(QString previewFilename READ previewFilename NOTIFY namingChanged)

    Q_PROPERTY(QString archiveDestination READ archiveDestination NOTIFY settingsChanged)
    Q_PROPERTY(QString archiveDestinationDisplay READ archiveDestinationDisplay NOTIFY settingsChanged)
    Q_PROPERTY(bool isSmbArchive READ isSmbArchive NOTIFY settingsChanged)
    Q_PROPERTY(QString defaultSubfolder READ defaultSubfolder NOTIFY settingsChanged)
    Q_PROPERTY(QString namingTemplate READ namingTemplate NOTIFY settingsChanged)
    Q_PROPERTY(bool autoDeskew READ autoDeskew NOTIFY settingsChanged)
    Q_PROPERTY(QString defaultEnhanceMode READ defaultEnhanceMode NOTIFY settingsChanged)
    Q_PROPERTY(bool skipBlankPages READ skipBlankPages NOTIFY settingsChanged)
    Q_PROPERTY(bool ocrEnabled READ ocrEnabled WRITE setOcrEnabled NOTIFY settingsChanged)
    Q_PROPERTY(QString ocrLanguage READ ocrLanguage NOTIFY settingsChanged)
    Q_PROPERTY(bool ocrClean READ ocrClean NOTIFY settingsChanged)
    Q_PROPERTY(bool ocrAutoRotate READ ocrAutoRotate NOTIFY settingsChanged)
    Q_PROPERTY(bool ocrDeskew READ ocrDeskew NOTIFY settingsChanged)
    Q_PROPERTY(QString ocrCleanMode READ ocrCleanMode NOTIFY settingsChanged)
    Q_PROPERTY(int ocrOptimize READ ocrOptimize NOTIFY settingsChanged)
    Q_PROPERTY(QString aiProvider READ aiProvider NOTIFY settingsChanged)
    Q_PROPERTY(QString aiEndpoint READ aiEndpoint NOTIFY settingsChanged)
    Q_PROPERTY(QString aiModel READ aiModel NOTIFY settingsChanged)
    Q_PROPERTY(QString aiApiKey READ aiApiKey NOTIFY settingsChanged)
    Q_PROPERTY(bool aiAutoFillOnScan READ aiAutoFillOnScan NOTIFY settingsChanged)
    Q_PROPERTY(QStringList availableOcrLangs READ availableOcrLangs CONSTANT)
    Q_PROPERTY(QStringList recentSenders READ recentSenders NOTIFY settingsChanged)

    Q_PROPERTY(QString selectedSubfolder READ selectedSubfolder WRITE setSelectedSubfolder NOTIFY subfolderChanged)
    Q_PROPERTY(QStringList subfolders READ subfolders NOTIFY subfoldersChanged)

    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(bool scanning READ scanning NOTIFY busyChanged)
    Q_PROPERTY(QString busyMessage READ busyMessage NOTIFY busyChanged)
    Q_PROPERTY(bool aiBusy READ aiBusy NOTIFY aiBusyChanged)
    Q_PROPERTY(QString aiBusyMessage READ aiBusyMessage NOTIFY aiBusyChanged)
    Q_PROPERTY(int preOcrReadyCount READ preOcrReadyCount NOTIFY preOcrChanged)
    Q_PROPERTY(bool preOcrBusy READ preOcrBusy NOTIFY preOcrChanged)
    Q_PROPERTY(QString errorMessage READ errorMessage NOTIFY statusChanged)
    Q_PROPERTY(bool smbAuthNeeded READ smbAuthNeeded NOTIFY statusChanged)
    Q_PROPERTY(QString statusMessage READ statusMessage NOTIFY statusChanged)
    Q_PROPERTY(QString lastArchivedLocation READ lastArchivedLocation NOTIFY statusChanged)
    Q_PROPERTY(QString lastExportedPdfPath READ lastExportedPdfPath NOTIFY statusChanged)

public:
    explicit Backend(const QString &configDirectory = {}, FilePicker *picker = nullptr,
                     QObject *parent = nullptr);
    ~Backend() override;

    PageImageProvider *imageProvider() const { return m_imageProvider; }
    void setImageProviderOwned() { m_providerOwnedByEngine = true; }

    QVariantList scanners() const;
    QString selectedScannerId() const { return m_selectedScannerId; }
    void setSelectedScannerId(const QString &id);
    int selectedScannerIndex() const;
    bool discoveringScanners() const { return m_discoveringScanners; }
    bool scannerProbed() const { return m_scannerProbed; }
    bool hasFlatbed() const { return m_currentOptions.hasFlatbed; }
    bool hasAdf() const { return m_currentOptions.hasAdf; }
    bool supportsColor() const { return m_currentOptions.supportsColor; }
    bool supportsGray() const { return m_currentOptions.supportsGray; }
    QVariantList availableResolutions() const;

    QString scanSource() const { return m_scanSource; }
    void setScanSource(const QString &source);
    QString scanMode() const { return m_scanMode; }
    void setScanMode(const QString &mode);
    int scanDpi() const { return m_scanDpi; }
    void setScanDpi(int dpi);
    QString pageSize() const { return m_pageSize; }
    void setPageSize(const QString &size);
    bool manualDuplexMode() const { return m_manualDuplexMode; }
    void setManualDuplexMode(bool enabled);
    bool awaitingBackSides() const { return m_awaitingBackSides; }
    int duplexFrontCount() const { return m_duplexFrontCount; }
    bool reverseBackOrder() const { return m_reverseBackOrder; }
    void setReverseBackOrder(bool reversed);

    QVariantList pagesModel() const;
    int pageCount() const { return m_pages.size(); }
    int selectedPageIndex() const { return m_selectedPageIndex; }
    QString selectedPreviewUrl() const;
    int selectedPageRotation() const;
    double selectedPageFineAngle() const;
    QString selectedPageEnhanceMode() const;
    bool selectedPageHasEnhancement() const;
    bool canCombineSides() const { return m_pages.size() >= 2 && (m_pages.size() % 2) == 0; }
    bool canUndo() const { return !m_undoStack.isEmpty(); }
    bool canRedo() const { return !m_redoStack.isEmpty(); }
    bool hasUnsavedWork() const { return !m_pages.isEmpty() && !m_archivedCleanly; }

    int documentCount() const;
    int activeDocumentIndex() const;
    QVariantList documentsModel() const;
    bool canSplitAtSelected() const;
    bool selectedStartsNewDoc() const;

    QString dateText() const;
    void setDateText(const QString &date);
    QString subject() const;
    void setSubject(const QString &subject);
    QString sender() const;
    void setSender(const QString &sender);
    QString previewFilename() const;

    QString archiveDestination() const { return m_archiveDestination; }
    QString archiveDestinationDisplay() const;
    bool isSmbArchive() const { return Archiver::isSmbDestination(m_archiveDestination); }
    QString defaultSubfolder() const { return m_defaultSubfolder; }
    QString namingTemplate() const { return m_namingTemplate; }
    bool autoDeskew() const { return m_autoDeskew; }
    QString defaultEnhanceMode() const { return m_defaultEnhanceMode; }
    bool skipBlankPages() const { return m_skipBlankPages; }
    bool ocrEnabled() const { return m_ocrEnabled; }
    void setOcrEnabled(bool enabled);
    QString ocrLanguage() const { return m_ocrLanguage; }
    bool ocrClean() const { return m_ocrClean; }
    bool ocrAutoRotate() const { return m_ocrAutoRotate; }
    bool ocrDeskew() const { return m_ocrDeskew; }
    QString ocrCleanMode() const { return m_ocrCleanMode; }
    int ocrOptimize() const { return m_ocrOptimize; }
    QString aiProvider() const { return m_aiProvider; }
    QString aiEndpoint() const { return m_aiEndpoint; }
    QString aiModel() const { return m_aiModel; }
    QString aiApiKey() const { return m_aiApiKey; }
    bool aiAutoFillOnScan() const { return m_aiAutoFillOnScan; }
    QStringList availableOcrLangs() const;
    QStringList recentSenders() const { return m_recentSenders; }

    QString selectedSubfolder() const;
    void setSelectedSubfolder(const QString &subfolder);
    QStringList subfolders() const { return m_subfolders; }

    bool busy() const { return m_busy; }
    bool scanning() const { return m_scanner.isBusy(); }
    QString busyMessage() const { return m_busyMessage; }
    bool aiBusy() const { return m_aiBusy; }
    QString aiBusyMessage() const { return m_aiBusyMessage; }
    int preOcrReadyCount() const;
    bool preOcrBusy() const;
    QString errorMessage() const { return m_errorMessage; }
    bool smbAuthNeeded() const { return m_smbAuthNeeded; }
    QString statusMessage() const { return m_statusMessage; }
    QString lastArchivedLocation() const { return m_lastArchivedLocation; }
    QString lastExportedPdfPath() const { return m_lastExportedPdfPath; }

    Q_INVOKABLE void initialize();
    Q_INVOKABLE void refreshScanners();
    Q_INVOKABLE void selectScannerAt(int index);
    Q_INVOKABLE void scan();
    Q_INVOKABLE void scanBackSidesAndInterleave();
    Q_INVOKABLE void skipBackSides();
    Q_INVOKABLE void cancelOperation();

    Q_INVOKABLE void openImportDialog();
    Q_INVOKABLE void importUrls(const QVariantList &urls);
    Q_INVOKABLE void importLocalFiles(const QStringList &paths);

    Q_INVOKABLE void selectPage(int index);
    Q_INVOKABLE void rotatePage(int index, int deltaDegrees);
    Q_INVOKABLE void setPageFineAngle(int index, double degrees);
    Q_INVOKABLE void nudgePageFineAngle(int index, double deltaDegrees);
    Q_INVOKABLE void setPageEnhanceMode(int index, const QString &mode);
    Q_INVOKABLE void applyEnhanceModeToAll(const QString &mode);
    Q_INVOKABLE void resetPageEnhancements(int index);
    Q_INVOKABLE void autoDeskewPage(int index);
    Q_INVOKABLE void autoDeskewAllPages();
    Q_INVOKABLE void removeBlankPages();
    Q_INVOKABLE void movePage(int fromIndex, int toIndex);
    Q_INVOKABLE void deletePage(int index);
    Q_INVOKABLE void toggleSplitAtPage(int index);
    Q_INVOKABLE void selectDocument(int docIndex);
    Q_INVOKABLE void clearAllSplits();
    Q_INVOKABLE void combineSides();
    Q_INVOKABLE void undo();
    Q_INVOKABLE void redo();
    Q_INVOKABLE void clearDocument();
    Q_INVOKABLE void resetDateToToday();
    Q_INVOKABLE void autoFillWithAi();
    Q_INVOKABLE void autoSplitWithAi();

    Q_INVOKABLE void pickArchiveFolder();
    Q_INVOKABLE void saveSettings(const QString &archiveDestination, const QString &defaultSubfolder,
                                  const QString &namingTemplate, bool ocrEnabled,
                                  const QString &ocrLanguage, bool ocrClean,
                                  const QString &aiProvider = {}, const QString &aiEndpoint = {},
                                  const QString &aiModel = {}, const QString &aiApiKey = {},
                                  bool aiAutoFillOnScan = true);
    Q_INVOKABLE void saveAllSettings(const QVariantMap &settings);
    Q_INVOKABLE void refreshSubfolders();
    Q_INVOKABLE void createSubfolder(const QString &name);
    Q_INVOKABLE void testConnection(const QString &overrideDest = {});
    Q_INVOKABLE void openSmbSignIn();
    Q_INVOKABLE void archiveDocument();
    Q_INVOKABLE void archiveAllDocuments();
    Q_INVOKABLE void copyDocumentPdfToClipboard();
    Q_INVOKABLE void copyLastArchivedPdf();
    Q_INVOKABLE void saveDocumentPdfAs();
    Q_INVOKABLE void openLastArchived();
    Q_INVOKABLE void clearMessages();

    // Synchronous helpers exposed for unit tests and offscreen visual harness.
    void addPageImagesForTesting(const QStringList &imagePaths, int dpi = 300);
    void setSubfoldersForTesting(const QStringList &folders);
    void setScannersForTesting(const QList<ScannerDevice> &devices, const ScannerOptions &opts);
    void setAwaitingBackSidesForTesting(int frontCount);
    void interleaveBacksForTesting(int frontCount, bool reverseBacks);
    void applySplitsForTesting(const QList<AiDocSplit> &splits);
    void simulateStreamedScanForTesting(const QStringList &paths);
    void setPreOcrPdfForTesting(int pageId, const QString &pdfPath);
    void runChainedWorkersForTesting();
    static QString preOcrCacheKey(const PageItem &page, const OcrOptions &opts);
    static QString preOcrCacheKey(const PageItem &page, const QString &ocrLang, bool ocrClean);
    QString configFilePath() const { return m_configFilePath; }
    static QString defaultArchivePath();

signals:
    void scannersChanged();
    void scannerSelectionChanged();
    void discoveringScannersChanged();
    void scannerOptionsChanged();
    void scanParamsChanged();
    void duplexStateChanged();
    void pagesChanged();
    void selectedPageChanged();
    void documentsChanged();
    void historyChanged();
    void documentStateChanged();
    void namingChanged();
    void settingsChanged();
    void subfolderChanged();
    void subfoldersChanged();
    void busyChanged();
    void aiBusyChanged();
    void preOcrChanged();
    void statusChanged();
    void pickedFolderInSettings(const QString &path);
    void archiveSucceeded(const QString &location);

private:
    enum class PickerPurpose { ImportFiles, ArchiveFolder, SavePdfAs };

    struct ArchiveJobItem {
        int anchorPageId = 0;
        QList<PageItem> pages;
        QString directSourcePdf;
        QString destDir;
        QString filename;
        QString sender;
    };

    struct DocMeta {
        QString date;
        QString title;
        QString party;
        QString subfolder;
        bool hasCustomSubfolder = false;
        bool dateEdited = false;
    };

    struct DocRange {
        int docIndex = 0;
        int startPage = 0;
        int endPage = 0;
        int anchorPageId = 0;
    };

    struct WorkspaceSnapshot {
        QList<PageItem> pages;
        QHash<int, DocMeta> docMeta;
    };

    struct PreviewOcrTask {
        PageItem page;
        QString lang;
        QString cacheKey;
    };

    struct PreOcrTask {
        PageItem page;
        OcrOptions ocrOpts;
        QString cacheKey;
    };

    struct AnalyzeTask {
        PageItem page;
        bool checkSkew = false;
        bool checkBlank = false;
    };

    void loadSettings();
    void persistSettings();
    void pushUndoSnapshot();
    void syncImageProvider();
    void addImportedImagePaths(const QStringList &imagePaths, int dpi, const QString &sourcePdfPath);
    void interleaveBacks(int frontCount, bool reverseBacks);
    void removePageAtIndexInternal(int index);
    void removeBlankPagesInternal(bool showStatusIfNone);

    QList<DocRange> computeDocumentRanges() const;
    int docIndexForPage(int pageIndex, const QList<DocRange> &ranges) const;
    void normalizeDocumentBreaks();
    int activeDocAnchorId() const;
    DocMeta &activeDocMeta();
    const DocMeta &activeDocMeta() const;
    QString effectiveSubfolderForDoc(const DocMeta &meta) const;
    void applyDocumentSplits(const QList<AiDocSplit> &splits);
    void removePagesForAnchorIds(const QSet<int> &anchorIds);

    OcrOptions buildOcrOptionsForPage(const PageItem &page, int jobs = 0) const;
    OcrOptions buildOcrOptionsForPages(const QList<PageItem> &pages, int jobs = 0) const;

    void handleStreamedPage(const QString &path, int dpi, bool enqueueBackground);
    void enqueueAnalysisOrBackgroundForPage(const PageItem &page, bool checkBlank);
    void pumpAnalyzeQueue();
    void enqueueBackgroundWorkForPage(const PageItem &page);
    void enqueueBackgroundWorkForAllPages();
    void pumpPreviewOcrQueue();
    void pumpPreOcrQueue();
    void maybeTriggerEarlyAiAfterPreviewOcr(int finishedPageId, const QString &extractedText);

    void scheduleBackgroundAiPrefetch();
    void runAiNamingForActiveDoc(bool automatic);
    void startAiWorker(const QString &message, std::function<void(int generation)> work);

    void startWorker(const QString &message, std::function<void()> work);
    ArchiveJobItem buildActiveArchiveJob(bool includeDestination) const;
    QString clipboardStagingDir() const;
    QString stagePdfForClipboard(const QString &sourcePdfPath, const QString &desiredFilename,
                                 QString *errorOut) const;
    bool copyLocalFileToClipboard(const QString &absFilePath, QString *errorOut);
    void saveDocumentPdfToPath(const QString &targetPath);
    void setBusyState(bool busy, const QString &message = {});
    void setAiBusyState(bool busy, const QString &message = {});
    void setError(const QString &message, bool authNeeded = false);
    void setStatus(const QString &message, const QString &archivedLocation = {});
    void recordRecentSender(const QString &senderName);

    QString m_configDir;
    bool m_customConfigDir = false;
    QString m_configFilePath;
    QTemporaryDir m_workDir;
    PageImageProvider *m_imageProvider = nullptr;
    bool m_providerOwnedByEngine = false;
    FilePicker *m_picker = nullptr;
    PickerPurpose m_pickerPurpose = PickerPurpose::ImportFiles;
    Scanner m_scanner;

    QList<ScannerDevice> m_scanners;
    QString m_selectedScannerId;
    bool m_discoveringScanners = false;
    bool m_scannerProbed = false;
    ScannerOptions m_currentOptions;

    QString m_scanSource = QStringLiteral("ADF");
    QString m_scanMode = QStringLiteral("Color");
    int m_scanDpi = 300;
    QString m_pageSize = QStringLiteral("Auto");
    bool m_manualDuplexMode = false;
    bool m_awaitingBackSides = false;
    int m_duplexFrontCount = 0;
    bool m_reverseBackOrder = true;
    bool m_scanningDuplexFronts = false;
    int m_pendingBackFrontCount = -1;

    QList<PageItem> m_pages;
    int m_selectedPageIndex = -1;
    int m_nextPageId = 1;
    int m_revision = 1;
    bool m_archivedCleanly = false;
    QString m_unmodifiedSourcePdf;
    QHash<int, DocMeta> m_docMeta;
    DocMeta m_emptyDocMeta;
    QList<WorkspaceSnapshot> m_undoStack;
    QList<WorkspaceSnapshot> m_redoStack;

    QString m_archiveDestination;
    QString m_defaultSubfolder;
    QString m_namingTemplate = QStringLiteral("{date}_{subject}_{sender}");
    bool m_autoDeskew = true;
    QString m_defaultEnhanceMode = QStringLiteral("none");
    bool m_skipBlankPages = false;
    bool m_ocrEnabled = true;
    QString m_ocrLanguage;
    bool m_ocrClean = true;
    bool m_ocrAutoRotate = true;
    bool m_ocrDeskew = true;
    QString m_ocrCleanMode = QStringLiteral("ocr");
    int m_ocrOptimize = 1;
    QString m_aiProvider = QStringLiteral("auto");
    QString m_aiEndpoint;
    QString m_aiModel;
    QString m_aiApiKey;
    bool m_aiAutoFillOnScan = true;
    QStringList m_recentSenders;

    QString m_selectedSubfolder;
    QStringList m_subfolders;

    bool m_busy = false;
    QString m_busyMessage;
    bool m_archiving = false;
    bool m_aiBusy = false;
    QString m_aiBusyMessage;
    std::atomic<int> m_aiGeneration{0};
    std::atomic<int> m_workspaceGeneration{0};
    std::atomic<bool> m_shuttingDown{false};
    QList<QPointer<QThread>> m_aiThreads;
    QHash<QString, QString> m_pageOcrCache;

    bool m_pipelineArmed = false;
    QStringList m_streamedScanPaths;
    bool m_streamedScanSnapshotPushed = false;
    int m_streamedSkippedBlanks = 0;
    int m_earlyAiTriggeredAnchorId = 0;

    QList<AnalyzeTask> m_analyzeQueue;
    QSet<int> m_analyzeInFlight;
    int m_analyzeRunning = 0;

    QList<PreviewOcrTask> m_previewOcrQueue;
    QSet<QString> m_previewOcrInFlight;
    int m_previewOcrRunning = 0;

    QList<PreOcrTask> m_preOcrQueue;
    QSet<QString> m_preOcrInFlight;
    int m_preOcrRunning = 0;
    QHash<QString, QString> m_pagePreOcrPdfCache;
    QList<QPointer<QThread>> m_bgOcrThreads;

    QString m_errorMessage;
    bool m_smbAuthNeeded = false;
    QString m_statusMessage;
    QString m_lastArchivedLocation;
    QString m_lastExportedPdfPath;
    QString m_lastCopiedClipboardPdf;

    QPointer<QThread> m_workerThread;
};
