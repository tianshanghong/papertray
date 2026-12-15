#pragma once

#include "ainamer.h"
#include "archiver.h"
#include "enhancer.h"
#include "filepicker.h"
#include "scanner.h"
#include "settings.h"
#include "workspace.h"

#include <QHash>
#include <QMutex>
#include <QObject>
#include <QPointer>
#include <QQuickImageProvider>
#include <QRectF>
#include <QSet>
#include <QSize>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <QVariantList>

#include <atomic>
#include <functional>

class PageImageProvider : public QQuickImageProvider {
public:
    PageImageProvider();

    void setPaths(const QHash<int, QString> &paths, bool clearExisting = true);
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
    Q_PROPERTY(bool hasHardwareDuplex READ hasHardwareDuplex NOTIFY scannerOptionsChanged)
    Q_PROPERTY(bool supportsColor READ supportsColor NOTIFY scannerOptionsChanged)
    Q_PROPERTY(bool supportsGray READ supportsGray NOTIFY scannerOptionsChanged)
    Q_PROPERTY(QVariantList availableResolutions READ availableResolutions NOTIFY scannerOptionsChanged)

    Q_PROPERTY(QVariantList cropSizePresets READ cropSizePresets CONSTANT)
    Q_PROPERTY(QVariantList bookletSizePresets READ bookletSizePresets CONSTANT)
    Q_PROPERTY(QVariantList scanProfiles READ scanProfiles NOTIFY settingsChanged)
    Q_PROPERTY(QString activeScanProfileId READ activeScanProfileId NOTIFY settingsChanged)

    Q_PROPERTY(QString scanSource READ scanSource WRITE setScanSource NOTIFY scanParamsChanged)
    Q_PROPERTY(QString scanMode READ scanMode WRITE setScanMode NOTIFY scanParamsChanged)
    Q_PROPERTY(int scanDpi READ scanDpi WRITE setScanDpi NOTIFY scanParamsChanged)
    Q_PROPERTY(QString pageSize READ pageSize WRITE setPageSize NOTIFY scanParamsChanged)
    Q_PROPERTY(bool manualDuplexMode READ manualDuplexMode WRITE setManualDuplexMode NOTIFY scanParamsChanged)
    Q_PROPERTY(bool awaitingBackSides READ awaitingBackSides NOTIFY duplexStateChanged)
    Q_PROPERTY(int duplexFrontCount READ duplexFrontCount NOTIFY duplexStateChanged)
    Q_PROPERTY(bool reverseBackOrder READ reverseBackOrder WRITE setReverseBackOrder NOTIFY duplexStateChanged)
    Q_PROPERTY(bool bookletScanActive READ bookletScanActive NOTIFY duplexStateChanged)

    Q_PROPERTY(QVariantList pagesModel READ pagesModel NOTIFY pagesChanged)
    Q_PROPERTY(int pageCount READ pageCount NOTIFY pagesChanged)
    Q_PROPERTY(int selectedPageIndex READ selectedPageIndex WRITE selectPage NOTIFY selectedPageChanged)
    Q_PROPERTY(QString selectedPreviewUrl READ selectedPreviewUrl NOTIFY selectedPageChanged)
    Q_PROPERTY(QString selectedUncroppedPreviewUrl READ selectedUncroppedPreviewUrl NOTIFY selectedPageChanged)
    Q_PROPERTY(QString selectedUnredactedPreviewUrl READ selectedUnredactedPreviewUrl NOTIFY selectedPageChanged)
    Q_PROPERTY(int selectedPageRotation READ selectedPageRotation NOTIFY selectedPageChanged)
    Q_PROPERTY(double selectedPageFineAngle READ selectedPageFineAngle NOTIFY selectedPageChanged)
    Q_PROPERTY(QString selectedPageEnhanceMode READ selectedPageEnhanceMode NOTIFY selectedPageChanged)
    Q_PROPERTY(bool selectedPageHasEnhancement READ selectedPageHasEnhancement NOTIFY selectedPageChanged)
    Q_PROPERTY(QRectF selectedPageCropRect READ selectedPageCropRect NOTIFY selectedPageChanged)
    Q_PROPERTY(bool selectedPageHasCrop READ selectedPageHasCrop NOTIFY selectedPageChanged)
    Q_PROPERTY(QVariantList selectedPageRedactions READ selectedPageRedactions NOTIFY selectedPageChanged)
    Q_PROPERTY(bool selectedPageHasRedactions READ selectedPageHasRedactions NOTIFY selectedPageChanged)
    Q_PROPERTY(double selectedPageWidthMm READ selectedPageWidthMm NOTIFY selectedPageChanged)
    Q_PROPERTY(double selectedPageHeightMm READ selectedPageHeightMm NOTIFY selectedPageChanged)
    Q_PROPERTY(bool canCombineSides READ canCombineSides NOTIFY pagesChanged)
    Q_PROPERTY(bool canMergeTwoUp READ canMergeTwoUp NOTIFY mergeStateChanged)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY historyChanged)
    Q_PROPERTY(bool canRedo READ canRedo NOTIFY historyChanged)
    Q_PROPERTY(bool hasUnsavedWork READ hasUnsavedWork NOTIFY documentStateChanged)
    Q_PROPERTY(QString editableSourcePdf READ editableSourcePdf NOTIFY documentStateChanged)
    Q_PROPERTY(QString editableSourcePdfName READ editableSourcePdfName NOTIFY documentStateChanged)
    Q_PROPERTY(bool canOverwriteSourcePdf READ canOverwriteSourcePdf NOTIFY documentStateChanged)
    Q_PROPERTY(bool hasRecoverableSession READ hasRecoverableSession NOTIFY recoverableSessionChanged)
    Q_PROPERTY(int recoverablePageCount READ recoverablePageCount NOTIFY recoverableSessionChanged)
    Q_PROPERTY(QString recoverableTimestamp READ recoverableTimestamp NOTIFY recoverableSessionChanged)

    Q_PROPERTY(bool pdfEncryptEnabled READ pdfEncryptEnabled WRITE setPdfEncryptEnabled NOTIFY encryptionChanged)
    Q_PROPERTY(QString pdfPassword READ pdfPassword WRITE setPdfPassword NOTIFY encryptionChanged)

    Q_PROPERTY(int documentCount READ documentCount NOTIFY documentsChanged)
    Q_PROPERTY(int activeDocumentIndex READ activeDocumentIndex NOTIFY documentsChanged)
    Q_PROPERTY(int activeDocPageCount READ activeDocPageCount NOTIFY documentsChanged)
    Q_PROPERTY(QString activeDocFingerprint READ activeDocFingerprint NOTIFY documentsChanged)
    Q_PROPERTY(QVariantList documentsModel READ documentsModel NOTIFY documentsChanged)
    Q_PROPERTY(bool documentsHaveMixedSubfolders READ documentsHaveMixedSubfolders NOTIFY documentsChanged)
    Q_PROPERTY(bool canSplitAtSelected READ canSplitAtSelected NOTIFY documentsChanged)
    Q_PROPERTY(bool selectedStartsNewDoc READ selectedStartsNewDoc NOTIFY documentsChanged)
    Q_PROPERTY(bool canUnfoldBooklet READ canUnfoldBooklet NOTIFY documentsChanged)

    Q_PROPERTY(QString dateText READ dateText WRITE setDateText NOTIFY namingChanged)
    Q_PROPERTY(QString subject READ subject WRITE setSubject NOTIFY namingChanged)
    Q_PROPERTY(QString sender READ sender WRITE setSender NOTIFY namingChanged)
    Q_PROPERTY(QString previewFilename READ previewFilename NOTIFY namingChanged)

    Q_PROPERTY(QString archiveDestination READ archiveDestination NOTIFY settingsChanged)
    Q_PROPERTY(QString archiveDestinationDisplay READ archiveDestinationDisplay NOTIFY settingsChanged)
    Q_PROPERTY(bool isSmbArchive READ isSmbArchive NOTIFY settingsChanged)
    Q_PROPERTY(QString defaultSubfolder READ defaultSubfolder NOTIFY settingsChanged)
    Q_PROPERTY(QString namingTemplate READ namingTemplate NOTIFY settingsChanged)
    Q_PROPERTY(bool autoDeskew READ autoDeskew WRITE setAutoDeskew NOTIFY settingsChanged)
    Q_PROPERTY(bool autoCrop READ autoCrop WRITE setAutoCrop NOTIFY settingsChanged)
    Q_PROPERTY(QString cropUnit READ cropUnit WRITE setCropUnit NOTIFY settingsChanged)
    Q_PROPERTY(QString defaultEnhanceMode READ defaultEnhanceMode WRITE setDefaultEnhanceMode NOTIFY settingsChanged)
    Q_PROPERTY(bool skipBlankPages READ skipBlankPages WRITE setSkipBlankPages NOTIFY settingsChanged)
    Q_PROPERTY(bool ocrEnabled READ ocrEnabled WRITE setOcrEnabled NOTIFY settingsChanged)
    Q_PROPERTY(QString ocrLanguage READ ocrLanguage NOTIFY settingsChanged)
    Q_PROPERTY(QString ocrLanguageDisplay READ ocrLanguageDisplay NOTIFY settingsChanged)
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
    Q_PROPERTY(QStringList availableOcrLangs READ availableOcrLangs NOTIFY ocrLangsChanged)
    Q_PROPERTY(QVariantList ocrLanguageCatalog READ ocrLanguageCatalog NOTIFY ocrLangsChanged)
    Q_PROPERTY(QString downloadingOcrLang READ downloadingOcrLang NOTIFY ocrLangDownloadChanged)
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
    Q_PROPERTY(int lastExportedPdfCount READ lastExportedPdfCount NOTIFY statusChanged)

public:
    explicit Backend(const QString &configDirectory = {}, FilePicker *picker = nullptr,
                     QObject *parent = nullptr);
    ~Backend() override;

    PageImageProvider *imageProvider() const { return m_imageProvider; }
    void setImageProviderOwned() { m_providerOwnedByEngine = true; }

    QVariantList scanners() const;
    QString selectedScannerId() const { return m_settings.selectedScannerId; }
    void setSelectedScannerId(const QString &id);
    int selectedScannerIndex() const;
    bool discoveringScanners() const { return m_discoveringScanners; }
    bool scannerProbed() const { return m_scannerProbed; }
    bool hasFlatbed() const { return m_currentOptions.hasFlatbed; }
    bool hasAdf() const { return m_currentOptions.hasAdf; }
    bool hasHardwareDuplex() const { return m_currentOptions.hasHardwareDuplex; }
    bool supportsColor() const { return m_currentOptions.supportsColor; }
    bool supportsGray() const { return m_currentOptions.supportsGray; }
    QVariantList availableResolutions() const;
    QVariantList cropSizePresets() const;
    QVariantList bookletSizePresets() const;
    QVariantList scanProfiles() const;
    QString activeScanProfileId() const { return m_settings.activeScanProfileId; }

    QString scanSource() const { return m_settings.scanSource; }
    void setScanSource(const QString &source);
    QString scanMode() const { return m_settings.scanMode; }
    void setScanMode(const QString &mode);
    int scanDpi() const { return m_settings.scanDpi; }
    void setScanDpi(int dpi);
    QString pageSize() const { return m_settings.pageSize; }
    void setPageSize(const QString &size);
    bool manualDuplexMode() const { return m_settings.manualDuplexMode; }
    void setManualDuplexMode(bool enabled);
    bool awaitingBackSides() const { return m_awaitingBackSides; }
    int duplexFrontCount() const { return m_duplexFrontCount; }
    bool reverseBackOrder() const { return m_settings.reverseBackOrder; }
    void setReverseBackOrder(bool reversed);
    bool bookletScanActive() const { return m_activeBookletScan; }

    QVariantList pagesModel() const { return m_workspace.pagesModel(); }
    int pageCount() const { return m_workspace.pageCount(); }
    int selectedPageIndex() const { return m_workspace.selectedPageIndex(); }
    QString selectedPreviewUrl() const;
    QString selectedUncroppedPreviewUrl() const;
    QString selectedUnredactedPreviewUrl() const;
    int selectedPageRotation() const;
    double selectedPageFineAngle() const;
    QString selectedPageEnhanceMode() const;
    bool selectedPageHasEnhancement() const;
    QRectF selectedPageCropRect() const;
    bool selectedPageHasCrop() const;
    QVariantList selectedPageRedactions() const;
    bool selectedPageHasRedactions() const;
    double selectedPageWidthMm() const;
    double selectedPageHeightMm() const;
    bool canCombineSides() const { return m_workspace.pageCount() >= 2 && (m_workspace.pageCount() % 2) == 0; }
    bool canMergeTwoUp() const { return m_workspace.pageCount() >= 2 && m_workspace.selectedPageIndex() >= 0; }
    bool canUndo() const { return m_workspace.canUndo(); }
    bool canRedo() const { return m_workspace.canRedo(); }
    bool hasUnsavedWork() const { return m_workspace.hasUnsavedWork(); }
    QString editableSourcePdf() const { return m_workspace.editableSourcePdf(); }
    QString editableSourcePdfName() const;
    bool canOverwriteSourcePdf() const;
    bool hasRecoverableSession() const { return m_hasRecoverableSession; }
    int recoverablePageCount() const { return m_recoverablePageCount; }
    QString recoverableTimestamp() const { return m_recoverableTimestamp; }

    bool pdfEncryptEnabled() const { return m_pdfEncryptEnabled; }
    void setPdfEncryptEnabled(bool enabled);
    QString pdfPassword() const { return m_pdfPassword; }
    void setPdfPassword(const QString &password);

    int documentCount() const { return m_workspace.documentCount(); }
    int activeDocumentIndex() const { return m_workspace.activeDocumentIndex(); }
    int activeDocPageCount() const;
    QString activeDocFingerprint() const;
    QVariantList documentsModel() const { return m_workspace.documentsModel(m_settings.namingTemplate, m_selectedSubfolder); }
    bool documentsHaveMixedSubfolders() const;
    bool canSplitAtSelected() const;
    bool selectedStartsNewDoc() const;
    bool canUnfoldBooklet() const;

    QString dateText() const { return m_workspace.activeDocMeta().date; }
    void setDateText(const QString &date);
    QString subject() const { return m_workspace.activeDocMeta().title; }
    void setSubject(const QString &subject);
    QString sender() const { return m_workspace.activeDocMeta().party; }
    void setSender(const QString &sender);
    QString previewFilename() const;

    QString archiveDestination() const { return m_settings.archiveDestination; }
    QString archiveDestinationDisplay() const { return Archiver::displayDestination(m_settings.archiveDestination); }
    bool isSmbArchive() const { return Archiver::isSmbDestination(m_settings.archiveDestination); }
    QString defaultSubfolder() const { return m_settings.defaultSubfolder; }
    QString namingTemplate() const { return m_settings.namingTemplate; }
    bool autoDeskew() const { return m_settings.autoDeskew; }
    void setAutoDeskew(bool enabled);
    bool autoCrop() const { return m_settings.autoCrop; }
    void setAutoCrop(bool enabled);
    QString cropUnit() const { return AppSettings::normalizeCropUnit(m_settings.cropUnit); }
    void setCropUnit(const QString &unit);
    QString defaultEnhanceMode() const { return m_settings.defaultEnhanceMode; }
    void setDefaultEnhanceMode(const QString &mode);
    bool skipBlankPages() const { return m_settings.skipBlankPages; }
    void setSkipBlankPages(bool enabled);
    bool ocrEnabled() const { return m_settings.ocrEnabled; }
    void setOcrEnabled(bool enabled);
    QString ocrLanguage() const { return m_settings.ocrLanguage; }
    QString ocrLanguageDisplay() const;
    bool ocrClean() const { return m_settings.ocrClean(); }
    bool ocrAutoRotate() const { return m_settings.ocrAutoRotate; }
    bool ocrDeskew() const { return m_settings.ocrDeskew; }
    QString ocrCleanMode() const { return m_settings.ocrCleanMode; }
    int ocrOptimize() const { return m_settings.ocrOptimize; }
    QString aiProvider() const { return m_settings.aiProvider; }
    QString aiEndpoint() const { return m_settings.aiEndpoint; }
    QString aiModel() const { return m_settings.aiModel; }
    QString aiApiKey() const { return m_settings.aiApiKey; }
    bool aiAutoFillOnScan() const { return m_settings.aiAutoFillOnScan; }
    QStringList availableOcrLangs() const;
    QVariantList ocrLanguageCatalog() const;
    QString downloadingOcrLang() const { return m_downloadingOcrLang; }
    QStringList recentSenders() const { return m_settings.recentSenders; }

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
    int lastExportedPdfCount() const;

    Q_INVOKABLE void initialize();
    Q_INVOKABLE void refreshScanners();
    Q_INVOKABLE void selectScannerAt(int index);
    Q_INVOKABLE void scan();
    Q_INVOKABLE void startBookletScan();
    Q_INVOKABLE void scanInsertBefore(int index);
    Q_INVOKABLE void scanInsertAfter(int index);
    Q_INVOKABLE void scanReplacePage(int index);
    Q_INVOKABLE void scanBackSidesAndInterleave();
    Q_INVOKABLE void skipBackSides();
    Q_INVOKABLE void cancelOperation();

    Q_INVOKABLE void openImportDialog();
    Q_INVOKABLE void openImportInsertBefore(int index);
    Q_INVOKABLE void openImportInsertAfter(int index);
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
    Q_INVOKABLE void setPageCropRect(int index, double x, double y, double width, double height);
    Q_INVOKABLE void resetPageCrop(int index);
    Q_INVOKABLE void applyCropRectToActiveDoc(double x, double y, double width, double height);
    Q_INVOKABLE void applyCropRectToAll(double x, double y, double width, double height);
    Q_INVOKABLE void autoCropPage(int index);
    Q_INVOKABLE void autoCropAllPages();
    Q_INVOKABLE void addPageRedaction(int index, double x, double y, double width, double height);
    Q_INVOKABLE void removePageRedaction(int index, int redactIndex);
    Q_INVOKABLE void clearPageRedactions(int index);
    Q_INVOKABLE void mergePagesTwoUp(int firstIndex, int secondIndex);
    Q_INVOKABLE void mergeSelectedWithAdjacentTwoUp();
    Q_INVOKABLE void splitMultiItemsOnPage(int index);
    Q_INVOKABLE QVariantMap detectBookletDefaults(bool runOsd = false) const;
    Q_INVOKABLE void detectBookletOrientation(const QVariantMap &options = {});
    Q_INVOKABLE void requestBookletAutoCrop(int frontRotation, int backRotation, const QVariantMap &options = {});
    Q_INVOKABLE void cancelBookletDetection();
    Q_INVOKABLE QVariantMap bookletPreviewState(const QVariantMap &options) const;
    Q_INVOKABLE void unfoldBooklet(const QVariantMap &options);
    Q_INVOKABLE void applyScanProfile(const QString &profileId);
    Q_INVOKABLE bool saveScanProfile(const QVariantMap &spec);
    Q_INVOKABLE void saveCurrentAsScanProfile(const QString &name);
    Q_INVOKABLE void deleteScanProfile(const QString &profileId);
    Q_INVOKABLE void copyPageOcrText(int index);
    Q_INVOKABLE void copyDocumentOcrText();
    Q_INVOKABLE void savePageImageAs(int index);
    Q_INVOKABLE void restoreRecoverableSession();
    Q_INVOKABLE void discardRecoverableSession();
    Q_INVOKABLE void discardUnsavedSession();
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
    Q_INVOKABLE void applySubfolderToAllDocuments();
    Q_INVOKABLE void testConnection(const QString &overrideDest = {});
    Q_INVOKABLE void openSmbSignIn();
    Q_INVOKABLE void refreshOcrLanguages();
    Q_INVOKABLE void downloadOcrLanguage(const QString &code);
    Q_INVOKABLE void removeOcrLanguage(const QString &code);
    Q_INVOKABLE void archiveDocument();
    Q_INVOKABLE void archiveAllDocuments();
    Q_INVOKABLE void overwriteSourcePdf();
    Q_INVOKABLE void copyDocumentPdfToClipboard();
    Q_INVOKABLE void copyLastArchivedPdf();
    Q_INVOKABLE void saveDocumentPdfAs();
    Q_INVOKABLE void openLastArchived();
    Q_INVOKABLE void openLastArchivedFile();
    Q_INVOKABLE void removeRecentSender(const QString &senderName);
    Q_INVOKABLE void clearRecentSenders();
    Q_INVOKABLE void clearMessages();

    // Synchronous helpers exposed for unit tests and offscreen visual harness.
    void addPageImagesForTesting(const QStringList &imagePaths, int dpi = 300);
    void setSubfoldersForTesting(const QStringList &folders);
    void setScannersForTesting(const QList<ScannerDevice> &devices, const ScannerOptions &opts);
    void setAwaitingBackSidesForTesting(int frontCount);
    void interleaveBacksForTesting(int frontCount, bool reverseBacks);
    void applySplitsForTesting(const QList<AiDocSplit> &splits);
    bool applyAiSuggestionForTesting(const AiSuggestion &suggestion, bool automatic = true);
    void simulateStreamedScanForTesting(const QStringList &paths);
    void simulateTargetedScanForTesting(const QStringList &paths, int mode, int targetIndex);
    QVariantMap resolveBookletScanParamsForTesting() const;
    void simulateBookletScanForTesting(const QStringList &paths);
    void setScanPassStateForTesting(bool isBooklet, bool duplexFronts, bool backPass);
    void simulateScannerPageForTesting(const QString &path, int dpi = 300, bool enqueueBackground = false);
    void simulateScannerCompletedForTesting(const QStringList &paths);
    void simulateScannerFailedForTesting(const QString &error);
    void simulateScannerCancelledForTesting();
    void importLocalFilesAt(const QStringList &paths, int insertIndex, bool attachToFollowing = false);
    void setPreOcrPdfForTesting(int pageId, const QString &pdfPath);
    void saveSessionNowForTesting();
    void checkRecoverableSessionForTesting();
    void runChainedWorkersForTesting();
    static QString preOcrCacheKey(const PageItem &page, const OcrOptions &opts);
    static QString preOcrCacheKey(const PageItem &page, const QString &ocrLang, bool ocrClean);
    QString configFilePath() const { return m_configFilePath; }
    static QString defaultArchivePath() { return AppSettings::defaultArchivePath(); }

signals:
    void scannersChanged();
    void scannerSelectionChanged();
    void discoveringScannersChanged();
    void scannerOptionsChanged();
    void scanParamsChanged();
    void duplexStateChanged();
    void pagesChanged();
    void selectedPageChanged();
    void mergeStateChanged();
    void documentsChanged();
    void historyChanged();
    void documentStateChanged();
    void recoverableSessionChanged();
    void encryptionChanged();
    void namingChanged();
    void settingsChanged();
    void subfolderChanged();
    void subfoldersChanged();
    void busyChanged();
    void aiBusyChanged();
    void preOcrChanged();
    void statusChanged();
    void ocrLangsChanged();
    void ocrLangDownloadChanged();
    void ocrLangInstalled(const QString &code);
    void ocrLangRemoved(const QString &code);
    void pickedFolderInSettings(const QString &path);
    void archiveSucceeded(const QString &location);
    void bookletOrientationDetected(int frontRotation, int backRotation, bool confidentOrientation,
                                    const QRectF &spreadCropRect);
    void bookletOuterCropDetected(const QRectF &spreadCropRect, bool found);
    void bookletScanReady();
    void bookletScanAborted();

private:
    enum class PickerPurpose { ImportFiles, ArchiveFolder, SavePdfAs, SavePageImageAs };
    enum class ExportMode { Archive, Clipboard, SaveAs, OverwriteSource };
    enum class ScanTargetMode { Append, InsertBefore, InsertAfter, ReplacePage };

    enum WorkspaceNotifyFlag {
        NotifyPages = 1 << 0,
        NotifySelected = 1 << 1,
        NotifyDocuments = 1 << 2,
        NotifyNaming = 1 << 3,
        NotifySubfolder = 1 << 4,
        NotifyHistory = 1 << 5,
        NotifyState = 1 << 6,
        NotifyPreOcr = 1 << 7,
        SyncProvider = 1 << 8,
        ResetDuplexIfEmpty = 1 << 9,
        NotifyDuplex = 1 << 10,
        NotifyAllDoc = NotifyPages | NotifySelected | NotifyDocuments | NotifyNaming |
                       NotifySubfolder | NotifyHistory | NotifyState | NotifyPreOcr | SyncProvider
    };

    struct ArchiveJobItem {
        int anchorPageId = 0;
        QList<PageItem> pages;
        QString directSourcePdf;
        QString destDir;
        QString filename;
        QString sender;
        PdfMetadata pdfMeta;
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
        bool checkCrop = false;
        bool skipPostBackground = false;
    };

    struct BookletCaptureSpec {
        bool useAdf = false;
        bool useHwDuplex = false;
        bool scanningDuplexFronts = false;
        QString sourceOption;
        QString modeOption;
        int dpi = 300;
    };

    void persistSettings();
    BookletCaptureSpec resolveBookletCaptureSpec() const;
    QList<int> sampledBookletSheetIndices(int sheetCount) const;
    void updateAutoProcessBool(bool AppSettings::*settingMember, int ScanProfile::*profileMember, bool enabled);
    void finalizeSettingsUpdate();
    void notifyWorkspaceChanged(int flags);
    void finishCropUpdate(const QList<int> &changedIndices);
    QSize orientedPagePixelSize(const PageItem &page) const;
    void syncImageProvider();
    void addImportedImagePaths(const QStringList &imagePaths, int dpi, const QString &sourcePdfPath,
                               const QString &enhanceMode = {});
    void removeBlankPagesInternal(bool showStatusIfNone);

    void startScanWithTarget(ScanTargetMode mode, int targetIndex);
    void resetScanTargetState();
    PageItem applyScanTargetPage(const QString &path, int dpi, bool pushSnapshot, bool *insertedOut = nullptr);
    void handleStreamedPage(const QString &path, int dpi, bool enqueueBackground);
    void onScannerCompleted(const QStringList &paths);
    void onScannerFailed(const QString &error);
    void onScannerCancelled();
    void reconcileDuplexStateAfterMutation();
    void clearDuplexAndBookletState();
    void enqueueAnalysisOrBackgroundForPage(const PageItem &page, bool checkBlank);
    void spawnBackgroundThread(std::function<void()> fn);
    void pumpAnalyzeQueue();
    void enqueueBackgroundWorkForPage(const PageItem &page, bool includePreviewOcr = true);
    void enqueueBackgroundWorkForAllPages();
    void pumpPreviewOcrQueue();
    void pumpPreOcrQueue();
    void maybeTriggerEarlyAiAfterPreviewOcr(int finishedPageId, const QString &extractedText);

    void scheduleBackgroundAiPrefetch();
    bool applyAiSuggestionToAnchor(int anchorPageId, const AiSuggestion &suggestion, bool automatic);
    void runAiNamingForActiveDoc(bool automatic);
    void startAiWorker(const QString &message, std::function<void(int generation)> work);

    void startWorker(const QString &message, std::function<void()> work);
    ArchiveJobItem buildActiveArchiveJob(bool includeDestination) const;
    void runSingleDocumentExport(ExportMode mode, const QString &saveTargetPath = {});
    QString clipboardStagingDir() const;
    QString stagePdfForClipboard(const QString &sourcePdfPath, const QString &desiredFilename,
                                 QString *errorOut, int minKeepCount = 12) const;
    bool copyLocalFilesToClipboard(const QStringList &absFilePaths, QString *errorOut);
    bool copyLocalFileToClipboard(const QString &absFilePath, QString *errorOut);
    void saveDocumentPdfToPath(const QString &targetPath);
    void savePageImageToPath(int pageIndex, const QString &targetPath);
    QString sessionDirPath() const;
    void loadRecoverableSessionInfo();
    void scheduleSessionSave();
    void saveSessionToDisk();
    void clearSessionStorage();
    PdfMetadata metadataForDocMeta(const DocMeta &meta) const;
    void setBusyState(bool busy, const QString &message = {});
    void setAiBusyState(bool busy, const QString &message = {});
    void setError(const QString &message, bool authNeeded = false);
    void setStatus(const QString &message, const QString &archivedLocation = {},
                   const QStringList &archivedBatchLocations = {});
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

    AppSettings m_settings;
    Workspace m_workspace;

    QList<ScannerDevice> m_scanners;
    bool m_discoveringScanners = false;
    bool m_scannerProbed = false;
    ScannerOptions m_currentOptions;

    bool m_awaitingBackSides = false;
    int m_duplexFrontCount = 0;
    int m_duplexStartIndex = 0;
    int m_scanBatchStartIndex = 0;
    bool m_scanningDuplexFronts = false;
    int m_pendingBackFrontCount = -1;
    int m_pendingBackStartIndex = 0;
    bool m_inBackSidesPass = false;
    QSet<int> m_backPassStreamedPageIds;
    bool m_activeBookletScan = false;
    int m_activeBookletDpi = 300;
    bool m_markFirstScannedPageNewDoc = false;
    bool m_pendingBookletReadyAfterAnalysis = false;
    std::atomic<int> m_bookletDetectSeq{0};
    std::atomic<int> m_bookletCropSeq{0};

    ScanTargetMode m_scanTargetMode = ScanTargetMode::Append;
    int m_scanInsertCursor = -1;
    bool m_scanAttachToFollowing = false;
    int m_scanReplaceTargetIndex = -1;
    bool m_scanReplaceDone = false;
    int m_scanInsertedFirstIndex = -1;
    int m_pendingImportInsertIndex = -1;
    bool m_pendingImportAttachToFollowing = false;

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
    bool m_pipelineWasArmed = false;
    QStringList m_streamedScanPaths;
    bool m_streamedScanSnapshotPushed = false;
    int m_streamedScannedTotal = 0;
    int m_streamedSkippedBlanks = 0;
    bool m_scanFinishedWhileAnalyzing = false;
    bool m_pendingAiPrefetchAfterAnalysis = false;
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
    mutable QHash<int, QSize> m_pagePixelSizeCache;
    QList<QPointer<QThread>> m_bgOcrThreads;

    QString m_errorMessage;
    bool m_smbAuthNeeded = false;
    QString m_statusMessage;
    mutable QStringList m_availableOcrLangs;
    mutable bool m_ocrLangsLoaded = false;
    QString m_downloadingOcrLang;
    QString m_lastArchivedLocation;
    QStringList m_lastArchivedBatchLocations;
    QString m_lastExportedPdfPath;
    QStringList m_lastExportedPdfPaths;
    QStringList m_lastCopiedClipboardPdfs;

    bool m_pdfEncryptEnabled = false;
    QString m_pdfPassword;
    int m_saveImagePageIndex = -1;

    bool m_hasRecoverableSession = false;
    int m_recoverablePageCount = 0;
    QString m_recoverableTimestamp;
    QTimer m_sessionSaveTimer;

    QPointer<QThread> m_workerThread;
};
