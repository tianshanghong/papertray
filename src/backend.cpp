#include "backend.h"
#include "portalfilepicker.h"

#include <QDate>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaObject>
#include <QMutexLocker>
#include <QStandardPaths>
#include <QTransform>
#include <QUrl>
#include <QUrlQuery>

#include <algorithm>

namespace {

struct ArchiveJobItem {
    int anchorPageId = 0;
    QList<PageItem> pages;
    QString directSourcePdf;
    QString destDir;
    QString filename;
    QString sender;
};

constexpr int kMaxPreviewOcrWorkers = 3;
constexpr int kMaxPreOcrWorkers = 2;

template <typename ProgressFn>
bool buildJobPdf(const ArchiveJobItem &job, bool doOcr, const QString &lang, bool clean,
                 const QHash<QString, QString> &preOcrCache, const QString &workPath,
                 const QString &fileTag, ProgressFn &&reportProgress,
                 QString *outPdfPath, bool *outIsOwnedTemp, QString *errorOut) {
    if (!doOcr) {
        if (!job.directSourcePdf.isEmpty() && QFileInfo::exists(job.directSourcePdf)) {
            *outPdfPath = job.directSourcePdf;
            *outIsOwnedTemp = false;
            return true;
        }
        const QString rawPdf = workPath + QStringLiteral("/assembled_%1.pdf").arg(fileTag);
        if (!Archiver::assemblePdf(job.pages, rawPdf, errorOut))
            return false;
        *outPdfPath = rawPdf;
        *outIsOwnedTemp = true;
        return true;
    }

    QStringList pageOcrPdfs;
    QList<int> missingIndices;
    pageOcrPdfs.reserve(job.pages.size());
    for (int i = 0; i < job.pages.size(); ++i) {
        const QString key = Backend::preOcrCacheKey(job.pages.at(i), lang, clean);
        const QString cached = preOcrCache.value(key);
        if (!cached.isEmpty() && QFileInfo::exists(cached) && QFileInfo(cached).size() > 0) {
            pageOcrPdfs.append(cached);
        } else {
            pageOcrPdfs.append(QString());
            missingIndices.append(i);
        }
    }

    if (missingIndices.isEmpty()) {
        reportProgress(QObject::tr("Merging pre-OCR pages..."));
        const QString mergedPdf = workPath + QStringLiteral("/merged_%1.pdf").arg(fileTag);
        if (!Archiver::mergePdfs(pageOcrPdfs, mergedPdf, errorOut))
            return false;
        *outPdfPath = mergedPdf;
        *outIsOwnedTemp = true;
        return true;
    }

    if (missingIndices.size() < job.pages.size()) {
        QStringList ownedSinglePdfs;
        for (int idx : missingIndices) {
            reportProgress(QObject::tr("Running OCR..."));
            const QString pRaw = workPath + QStringLiteral("/part_raw_%1_%2.pdf").arg(fileTag).arg(idx);
            const QString pOcr = workPath + QStringLiteral("/part_ocr_%1_%2.pdf").arg(fileTag).arg(idx);
            if (!Archiver::assemblePdf({job.pages.at(idx)}, pRaw, errorOut)) {
                for (const QString &tmp : ownedSinglePdfs)
                    QFile::remove(tmp);
                return false;
            }
            const bool ocrOk = Archiver::runOcr(pRaw, pOcr, lang, clean, errorOut, 0);
            QFile::remove(pRaw);
            if (!ocrOk) {
                QFile::remove(pOcr);
                for (const QString &tmp : ownedSinglePdfs)
                    QFile::remove(tmp);
                return false;
            }
            ownedSinglePdfs.append(pOcr);
            pageOcrPdfs[idx] = pOcr;
        }
        reportProgress(QObject::tr("Merging pre-OCR pages..."));
        const QString mergedPdf = workPath + QStringLiteral("/merged_%1.pdf").arg(fileTag);
        const bool merged = Archiver::mergePdfs(pageOcrPdfs, mergedPdf, errorOut);
        for (const QString &tmp : ownedSinglePdfs)
            QFile::remove(tmp);
        if (!merged)
            return false;
        *outPdfPath = mergedPdf;
        *outIsOwnedTemp = true;
        return true;
    }

    // 0% pre-OCR cache hit: standard whole-document assemblePdf + runOcr.
    QString srcPdf;
    bool deleteSrc = false;
    if (!job.directSourcePdf.isEmpty() && QFileInfo::exists(job.directSourcePdf)) {
        srcPdf = job.directSourcePdf;
    } else {
        srcPdf = workPath + QStringLiteral("/assembled_%1.pdf").arg(fileTag);
        if (!Archiver::assemblePdf(job.pages, srcPdf, errorOut))
            return false;
        deleteSrc = true;
    }

    reportProgress(QObject::tr("Running OCR..."));
    const QString ocrPdf = workPath + QStringLiteral("/ocr_%1.pdf").arg(fileTag);
    const bool ocrOk = Archiver::runOcr(srcPdf, ocrPdf, lang, clean, errorOut, 0);
    if (deleteSrc)
        QFile::remove(srcPdf);
    if (!ocrOk) {
        QFile::remove(ocrPdf);
        return false;
    }
    *outPdfPath = ocrPdf;
    *outIsOwnedTemp = true;
    return true;
}

} // namespace

PageImageProvider::PageImageProvider()
    : QQuickImageProvider(QQuickImageProvider::Image) {}

void PageImageProvider::setPaths(const QHash<int, QString> &paths) {
    QMutexLocker locker(&m_mutex);
    m_paths = paths;
}

QImage PageImageProvider::requestImage(const QString &id, QSize *size, const QSize &requestedSize) {
    const QUrl url(QStringLiteral("image://page/") + id);
    const QString pathPart = id.section(QLatin1Char('?'), 0, 0);
    bool ok = false;
    const int pageId = pathPart.toInt(&ok);
    if (!ok)
        return {};

    QString filePath;
    {
        QMutexLocker locker(&m_mutex);
        filePath = m_paths.value(pageId);
    }
    if (filePath.isEmpty())
        return {};

    const QUrlQuery query(url);
    const int rotation = query.queryItemValue(QStringLiteral("rot")).toInt();
    const bool isThumb = query.queryItemValue(QStringLiteral("thumb")) == QStringLiteral("1");

    QImageReader reader(filePath);
    reader.setAutoTransform(true);

    QSize naturalSize = reader.size();
    if (naturalSize.isValid()) {
        int maxDim = 0;
        if (requestedSize.isValid() && (requestedSize.width() > 0 || requestedSize.height() > 0))
            maxDim = qMax(requestedSize.width(), requestedSize.height());
        else if (isThumb)
            maxDim = 360;

        if (maxDim > 0 && (naturalSize.width() > maxDim || naturalSize.height() > maxDim))
            reader.setScaledSize(naturalSize.scaled(maxDim, maxDim, Qt::KeepAspectRatio));
    }

    QImage img = reader.read();
    if (img.isNull())
        return {};

    const int normRot = ((rotation % 360) + 360) % 360;
    if (normRot != 0) {
        QTransform transform;
        transform.rotate(normRot);
        img = img.transformed(transform, Qt::SmoothTransformation);
    }

    if (size)
        *size = img.size();
    return img;
}

QString Backend::defaultArchivePath() {
    QString docs = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    if (docs.isEmpty())
        docs = QDir::homePath() + QStringLiteral("/Documents");
    return QDir(docs).filePath(QStringLiteral("Archive"));
}

Backend::Backend(const QString &configDirectory, FilePicker *picker, QObject *parent)
    : QObject(parent),
      m_configDir(configDirectory.isEmpty()
                      ? QStandardPaths::writableLocation(QStandardPaths::ConfigLocation) + QStringLiteral("/folio")
                      : configDirectory),
      m_picker(picker) {
    m_imageProvider = new PageImageProvider();
    m_configFilePath = QDir(m_configDir).filePath(QStringLiteral("settings.json"));
    m_emptyDocMeta.date = QDate::currentDate().toString(QStringLiteral("yyyy-MM-dd"));

    if (!m_picker)
        m_picker = new PortalFilePicker(this);

    connect(m_picker, &FilePicker::filesPicked, this, [this](const QStringList &paths) {
        importLocalFiles(paths);
    });
    connect(m_picker, &FilePicker::folderPicked, this, [this](const QString &path) {
        if (m_pickerPurpose == PickerPurpose::ArchiveFolder)
            emit pickedFolderInSettings(path);
    });
    connect(m_picker, &FilePicker::failed, this, [this](const QString &error) {
        setError(error);
    });

    connect(&m_scanner, &Scanner::devicesDiscovered, this, [this](const QList<ScannerDevice> &devices) {
        m_discoveringScanners = false;
        m_scanners = devices;
        emit discoveringScannersChanged();
        emit scannersChanged();

        QString chosen = m_selectedScannerId;
        const bool stillPresent = std::any_of(devices.cbegin(), devices.cend(),
                                              [&](const ScannerDevice &d) { return d.id == chosen; });
        if (!stillPresent) {
            chosen = devices.isEmpty() ? QString() : devices.first().id;
        }
        m_selectedScannerId = chosen;
        emit scannerSelectionChanged();

        if (!m_selectedScannerId.isEmpty())
            m_scanner.probeDeviceOptions(m_selectedScannerId);
    });

    connect(&m_scanner, &Scanner::discoveryFailed, this, [this](const QString &error) {
        m_discoveringScanners = false;
        emit discoveringScannersChanged();
        setError(error);
    });

    connect(&m_scanner, &Scanner::optionsProbed, this,
            [this](const QString &deviceId, const ScannerOptions &options) {
                if (deviceId != m_selectedScannerId)
                    return;
                m_currentOptions = options;
                m_scannerProbed = true;

                if (m_scanSource == QStringLiteral("ADF") && !options.hasAdf && options.hasFlatbed)
                    m_scanSource = QStringLiteral("Flatbed");
                else if (m_scanSource == QStringLiteral("Flatbed") && !options.hasFlatbed && options.hasAdf)
                    m_scanSource = QStringLiteral("ADF");

                if (m_scanMode == QStringLiteral("Color") && !options.supportsColor && options.supportsGray)
                    m_scanMode = QStringLiteral("Gray");
                else if (m_scanMode == QStringLiteral("Gray") && !options.supportsGray && options.supportsColor)
                    m_scanMode = QStringLiteral("Color");

                if (!options.resolutions.isEmpty() && !options.resolutions.contains(m_scanDpi))
                    m_scanDpi = options.defaultResolution;

                emit scannerOptionsChanged();
                emit scanParamsChanged();
            });

    connect(&m_scanner, &Scanner::scanProgress, this, [this](const QString &msg) {
        setBusyState(true, msg);
    });

    connect(&m_scanner, &Scanner::pageScanned, this, [this](const QString &filePath) {
        m_pipelineArmed = true;
        handleStreamedPage(filePath, m_scanDpi, true);
    });

    connect(&m_scanner, &Scanner::scanCompleted, this, [this](const QStringList &paths) {
        const int backTarget = m_pendingBackFrontCount;
        const bool duplexFronts = m_scanningDuplexFronts;
        m_pendingBackFrontCount = -1;
        m_scanningDuplexFronts = false;
        setBusyState(false);
        m_pipelineArmed = true;

        QStringList remaining;
        for (const QString &p : paths) {
            if (!m_streamedScanPaths.contains(p))
                remaining.append(p);
        }
        const int streamedCount = m_streamedScanPaths.size();
        const bool hadSnapshot = m_streamedScanSnapshotPushed;
        m_streamedScanPaths.clear();
        m_streamedScanSnapshotPushed = false;

        if (backTarget > 0) {
            if (!remaining.isEmpty()) {
                if (!hadSnapshot)
                    pushUndoSnapshot();
                QList<PageItem> added;
                for (const QString &p : remaining) {
                    PageItem item;
                    item.id = m_nextPageId++;
                    item.imagePath = p;
                    item.rotation = 0;
                    item.dpi = m_scanDpi;
                    item.startsNewDoc = false;
                    m_pages.append(item);
                    added.append(item);
                }
                for (const PageItem &item : added)
                    enqueueBackgroundWorkForPage(item);
            }
            interleaveBacks(backTarget, m_reverseBackOrder);
            normalizeDocumentBreaks();
            m_awaitingBackSides = false;
            m_duplexFrontCount = 0;
            m_archivedCleanly = false;
            m_unmodifiedSourcePdf.clear();
            syncImageProvider();
            emit pagesChanged();
            emit documentsChanged();
            emit duplexStateChanged();
            emit documentStateChanged();
            emit namingChanged();
            emit preOcrChanged();
            selectPage(qBound(0, m_selectedPageIndex, m_pages.size() - 1));
            setStatus(tr("Scanned %n back pages and interleaved with fronts.", "", paths.size()));
            scheduleBackgroundAiPrefetch();
        } else {
            if (!remaining.isEmpty()) {
                const int prevSize = m_pages.size();
                if (hadSnapshot) {
                    // Already pushed a single undo snapshot for this streamed batch; append tail cleanly.
                    for (const QString &p : remaining) {
                        PageItem item;
                        item.id = m_nextPageId++;
                        item.imagePath = p;
                        item.rotation = 0;
                        item.dpi = m_scanDpi;
                        item.startsNewDoc = false;
                        m_pages.append(item);
                    }
                    normalizeDocumentBreaks();
                    m_archivedCleanly = false;
                    m_unmodifiedSourcePdf.clear();
                    syncImageProvider();
                    emit pagesChanged();
                    emit documentsChanged();
                    emit documentStateChanged();
                    if (m_selectedPageIndex < 0 && !m_pages.isEmpty()) {
                        selectPage(0);
                        emit namingChanged();
                        emit subfolderChanged();
                    }
                } else {
                    addImportedImagePaths(remaining, m_scanDpi, {});
                }
                for (int i = prevSize; i < m_pages.size(); ++i)
                    enqueueBackgroundWorkForPage(m_pages.at(i));
            }
            if (duplexFronts) {
                m_awaitingBackSides = true;
                m_duplexFrontCount = m_pages.size();
                emit duplexStateChanged();
                setStatus(tr("Scanned %n front pages. Flip the stack and load it into the feeder for back sides.",
                             "", qMax(paths.size(), streamedCount)));
            } else {
                setStatus(tr("Scanned %n pages.", "", qMax(paths.size(), streamedCount)));
                scheduleBackgroundAiPrefetch();
            }
        }
    });

    connect(&m_scanner, &Scanner::scanFailed, this, [this](const QString &error) {
        m_pendingBackFrontCount = -1;
        m_scanningDuplexFronts = false;
        m_streamedScanPaths.clear();
        m_streamedScanSnapshotPushed = false;
        setBusyState(false);
        setError(error);
    });

    connect(&m_scanner, &Scanner::scanCancelled, this, [this] {
        const int streamedCount = m_streamedScanPaths.size();
        m_pendingBackFrontCount = -1;
        m_scanningDuplexFronts = false;
        m_streamedScanPaths.clear();
        m_streamedScanSnapshotPushed = false;
        setBusyState(false);
        if (streamedCount > 0)
            setStatus(tr("Scan cancelled (%n pages kept).", "", streamedCount));
        else
            setStatus(tr("Scan cancelled."));
    });

    loadSettings();
}

Backend::~Backend() {
    m_shuttingDown.store(true);
    ++m_aiGeneration;
    ++m_workspaceGeneration;
    m_previewOcrQueue.clear();
    m_preOcrQueue.clear();
    m_scanner.cancel();
    if (m_workerThread) {
        QPointer<QThread> previous = m_workerThread;
        m_workerThread = nullptr;
        if (previous)
            previous->wait();
    }
    const QList<QPointer<QThread>> aiThreadsCopy = m_aiThreads;
    m_aiThreads.clear();
    for (const QPointer<QThread> &t : aiThreadsCopy) {
        if (t)
            t->wait();
    }
    const QList<QPointer<QThread>> bgThreadsCopy = m_bgOcrThreads;
    m_bgOcrThreads.clear();
    for (const QPointer<QThread> &t : bgThreadsCopy) {
        if (t)
            t->wait();
    }
    if (!m_providerOwnedByEngine)
        delete m_imageProvider;
}

void Backend::initialize() {
    refreshScanners();
    refreshSubfolders();
}

void Backend::loadSettings() {
    m_archiveDestination = defaultArchivePath();
    m_defaultSubfolder.clear();
    m_selectedSubfolder.clear();
    m_namingTemplate = QStringLiteral("{date}_{subject}_{sender}");
    m_ocrEnabled = true;
    m_ocrLanguage = Archiver::detectDefaultOcrLang();
    m_ocrClean = true;
    m_scanSource = QStringLiteral("ADF");
    m_scanMode = QStringLiteral("Color");
    m_scanDpi = 300;
    m_pageSize = QStringLiteral("Auto");
    m_manualDuplexMode = false;
    m_reverseBackOrder = true;
    m_selectedScannerId.clear();
    m_aiProvider = QStringLiteral("auto");
    m_aiEndpoint.clear();
    m_aiModel.clear();
    m_aiApiKey.clear();
    m_aiAutoFillOnScan = true;
    m_recentSenders.clear();

    QFile file(m_configFilePath);
    if (file.open(QIODevice::ReadOnly)) {
        const QJsonObject obj = QJsonDocument::fromJson(file.readAll()).object();
        if (obj.contains(QStringLiteral("archiveDestination")) && !obj.value(QStringLiteral("archiveDestination")).toString().trimmed().isEmpty())
            m_archiveDestination = obj.value(QStringLiteral("archiveDestination")).toString().trimmed();
        m_defaultSubfolder = obj.value(QStringLiteral("defaultSubfolder")).toString().trimmed();
        m_selectedSubfolder = m_defaultSubfolder;
        if (obj.contains(QStringLiteral("namingTemplate")) && !obj.value(QStringLiteral("namingTemplate")).toString().trimmed().isEmpty())
            m_namingTemplate = obj.value(QStringLiteral("namingTemplate")).toString().trimmed();
        if (obj.contains(QStringLiteral("ocrEnabled")))
            m_ocrEnabled = obj.value(QStringLiteral("ocrEnabled")).toBool(true);
        if (obj.contains(QStringLiteral("ocrLanguage")) && !obj.value(QStringLiteral("ocrLanguage")).toString().trimmed().isEmpty())
            m_ocrLanguage = obj.value(QStringLiteral("ocrLanguage")).toString().trimmed();
        if (obj.contains(QStringLiteral("ocrClean")))
            m_ocrClean = obj.value(QStringLiteral("ocrClean")).toBool(true);
        if (obj.contains(QStringLiteral("defaultSource")))
            m_scanSource = obj.value(QStringLiteral("defaultSource")).toString(QStringLiteral("ADF"));
        if (obj.contains(QStringLiteral("defaultMode")))
            m_scanMode = obj.value(QStringLiteral("defaultMode")).toString(QStringLiteral("Color"));
        if (obj.contains(QStringLiteral("defaultDpi")))
            m_scanDpi = obj.value(QStringLiteral("defaultDpi")).toInt(300);
        if (obj.contains(QStringLiteral("defaultPageSize")) && !obj.value(QStringLiteral("defaultPageSize")).toString().trimmed().isEmpty())
            m_pageSize = obj.value(QStringLiteral("defaultPageSize")).toString(QStringLiteral("Auto"));
        if (obj.contains(QStringLiteral("manualDuplex")))
            m_manualDuplexMode = obj.value(QStringLiteral("manualDuplex")).toBool(false);
        if (obj.contains(QStringLiteral("reverseBackOrder")))
            m_reverseBackOrder = obj.value(QStringLiteral("reverseBackOrder")).toBool(true);
        m_selectedScannerId = obj.value(QStringLiteral("selectedScannerId")).toString();

        if (obj.contains(QStringLiteral("aiProvider")) && !obj.value(QStringLiteral("aiProvider")).toString().trimmed().isEmpty())
            m_aiProvider = obj.value(QStringLiteral("aiProvider")).toString(QStringLiteral("auto"));
        m_aiEndpoint = obj.value(QStringLiteral("aiEndpoint")).toString().trimmed();
        m_aiModel = obj.value(QStringLiteral("aiModel")).toString().trimmed();
        m_aiApiKey = obj.value(QStringLiteral("aiApiKey")).toString().trimmed();
        if (obj.contains(QStringLiteral("aiAutoFillOnScan")))
            m_aiAutoFillOnScan = obj.value(QStringLiteral("aiAutoFillOnScan")).toBool(true);

        const QJsonArray arr = obj.value(QStringLiteral("recentSenders")).toArray();
        for (const QJsonValue &v : arr) {
            const QString s = v.toString().trimmed();
            if (!s.isEmpty() && !m_recentSenders.contains(s))
                m_recentSenders.append(s);
        }
    }

    emit settingsChanged();
    emit subfolderChanged();
    emit scanParamsChanged();
    emit duplexStateChanged();
    emit namingChanged();
}

void Backend::persistSettings() {
    QDir().mkpath(m_configDir);
    QJsonObject obj;
    obj.insert(QStringLiteral("archiveDestination"), m_archiveDestination);
    obj.insert(QStringLiteral("defaultSubfolder"), m_defaultSubfolder);
    obj.insert(QStringLiteral("namingTemplate"), m_namingTemplate);
    obj.insert(QStringLiteral("ocrEnabled"), m_ocrEnabled);
    obj.insert(QStringLiteral("ocrLanguage"), m_ocrLanguage);
    obj.insert(QStringLiteral("ocrClean"), m_ocrClean);
    obj.insert(QStringLiteral("defaultSource"), m_scanSource);
    obj.insert(QStringLiteral("defaultMode"), m_scanMode);
    obj.insert(QStringLiteral("defaultDpi"), m_scanDpi);
    obj.insert(QStringLiteral("defaultPageSize"), m_pageSize);
    obj.insert(QStringLiteral("manualDuplex"), m_manualDuplexMode);
    obj.insert(QStringLiteral("reverseBackOrder"), m_reverseBackOrder);
    obj.insert(QStringLiteral("selectedScannerId"), m_selectedScannerId);
    obj.insert(QStringLiteral("aiProvider"), m_aiProvider);
    obj.insert(QStringLiteral("aiEndpoint"), m_aiEndpoint);
    obj.insert(QStringLiteral("aiModel"), m_aiModel);
    obj.insert(QStringLiteral("aiApiKey"), m_aiApiKey);
    obj.insert(QStringLiteral("aiAutoFillOnScan"), m_aiAutoFillOnScan);

    QJsonArray senders;
    for (const QString &s : m_recentSenders)
        senders.append(s);
    obj.insert(QStringLiteral("recentSenders"), senders);

    const QString tmp = m_configFilePath + QStringLiteral(".tmp");
    QFile file(tmp);
    if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        file.write(QJsonDocument(obj).toJson(QJsonDocument::Indented));
        file.close();
        QFile::remove(m_configFilePath);
        QFile::rename(tmp, m_configFilePath);
    }
}

QVariantList Backend::scanners() const {
    QVariantList list;
    for (const ScannerDevice &dev : m_scanners) {
        QVariantMap map;
        map.insert(QStringLiteral("id"), dev.id);
        map.insert(QStringLiteral("name"), dev.name);
        map.insert(QStringLiteral("displayLabel"), dev.displayLabel);
        list.append(map);
    }
    return list;
}

int Backend::selectedScannerIndex() const {
    for (int i = 0; i < m_scanners.size(); ++i) {
        if (m_scanners.at(i).id == m_selectedScannerId)
            return i;
    }
    return m_scanners.isEmpty() ? -1 : 0;
}

void Backend::setSelectedScannerId(const QString &id) {
    if (id == m_selectedScannerId)
        return;
    m_selectedScannerId = id;
    m_scannerProbed = false;
    persistSettings();
    emit scannerSelectionChanged();
    emit scannerOptionsChanged();
    if (!id.isEmpty())
        m_scanner.probeDeviceOptions(id);
}

void Backend::selectScannerAt(int index) {
    if (index >= 0 && index < m_scanners.size())
        setSelectedScannerId(m_scanners.at(index).id);
}

QVariantList Backend::availableResolutions() const {
    QVariantList list;
    for (int dpi : m_currentOptions.resolutions)
        list.append(dpi);
    return list;
}

void Backend::setScanSource(const QString &source) {
    if (m_scanSource == source)
        return;
    m_scanSource = source;
    persistSettings();
    emit scanParamsChanged();
}

void Backend::setScanMode(const QString &mode) {
    if (m_scanMode == mode)
        return;
    m_scanMode = mode;
    persistSettings();
    emit scanParamsChanged();
}

void Backend::setScanDpi(int dpi) {
    if (m_scanDpi == dpi || dpi <= 0)
        return;
    m_scanDpi = dpi;
    persistSettings();
    emit scanParamsChanged();
}

void Backend::setPageSize(const QString &size) {
    const QString cleaned = size.trimmed().isEmpty() ? QStringLiteral("Auto") : size.trimmed();
    if (m_pageSize == cleaned)
        return;
    m_pageSize = cleaned;
    persistSettings();
    emit scanParamsChanged();
}

void Backend::setManualDuplexMode(bool enabled) {
    if (m_manualDuplexMode == enabled)
        return;
    m_manualDuplexMode = enabled;
    persistSettings();
    emit scanParamsChanged();
}

void Backend::setReverseBackOrder(bool reversed) {
    if (m_reverseBackOrder == reversed)
        return;
    m_reverseBackOrder = reversed;
    persistSettings();
    emit duplexStateChanged();
}

void Backend::refreshScanners() {
    m_discoveringScanners = true;
    emit discoveringScannersChanged();
    m_scanner.discoverDevices(false);
}

void Backend::scan() {
    if (m_busy || m_scanner.isBusy())
        return;
    if (m_awaitingBackSides) {
        scanBackSidesAndInterleave();
        return;
    }
    if (m_selectedScannerId.isEmpty()) {
        setError(tr("No scanner selected. Click Refresh Scanners or import a PDF."));
        return;
    }

    clearMessages();
    const bool useAdf = (m_scanSource == QStringLiteral("ADF")) && m_currentOptions.hasAdf;
    const QString sourceOption = useAdf ? m_currentOptions.adfOption : m_currentOptions.flatbedOption;
    const QString modeOption = (m_scanMode == QStringLiteral("Gray"))
                                   ? m_currentOptions.grayOption
                                   : m_currentOptions.colorOption;

    m_pendingBackFrontCount = -1;
    m_scanningDuplexFronts = m_manualDuplexMode && useAdf;
    m_streamedScanPaths.clear();
    m_streamedScanSnapshotPushed = false;
    setBusyState(true, useAdf ? tr("Starting feeder scan...") : tr("Scanning flatbed page..."));
    m_scanner.scanPages(m_selectedScannerId, sourceOption, useAdf, modeOption, m_scanDpi,
                        m_pageSize, m_currentOptions, m_workDir.path());
}

void Backend::scanBackSidesAndInterleave() {
    if (m_busy || m_scanner.isBusy())
        return;
    if (m_pages.isEmpty()) {
        setError(tr("Scan the front pages first before scanning the back sides."));
        return;
    }
    if (m_selectedScannerId.isEmpty()) {
        setError(tr("No scanner selected."));
        return;
    }

    clearMessages();
    const bool useAdf = (m_scanSource == QStringLiteral("ADF")) && m_currentOptions.hasAdf;
    const QString sourceOption = useAdf ? m_currentOptions.adfOption : m_currentOptions.flatbedOption;
    const QString modeOption = (m_scanMode == QStringLiteral("Gray"))
                                   ? m_currentOptions.grayOption
                                   : m_currentOptions.colorOption;

    m_pendingBackFrontCount = m_pages.size();
    m_scanningDuplexFronts = false;
    m_streamedScanPaths.clear();
    m_streamedScanSnapshotPushed = false;
    setBusyState(true, tr("Scanning back sides..."));
    m_scanner.scanPages(m_selectedScannerId, sourceOption, useAdf, modeOption, m_scanDpi,
                        m_pageSize, m_currentOptions, m_workDir.path());
}

void Backend::skipBackSides() {
    if (!m_awaitingBackSides)
        return;
    m_awaitingBackSides = false;
    m_duplexFrontCount = 0;
    emit duplexStateChanged();
    scheduleBackgroundAiPrefetch();
}

void Backend::cancelOperation() {
    if (m_scanner.isBusy())
        m_scanner.cancel();
}

void Backend::openImportDialog() {
    clearMessages();
    m_pickerPurpose = PickerPurpose::ImportFiles;
    m_picker->pickImportFiles(tr("Import PDF or Images"));
}

void Backend::importUrls(const QVariantList &urls) {
    QStringList paths;
    for (const QVariant &v : urls) {
        const QUrl url = v.canConvert<QUrl>() ? v.toUrl() : QUrl::fromUserInput(v.toString());
        if (url.isLocalFile())
            paths.append(url.toLocalFile());
        else if (QFileInfo::exists(v.toString()))
            paths.append(v.toString());
    }
    if (!paths.isEmpty())
        importLocalFiles(paths);
}

void Backend::importLocalFiles(const QStringList &paths) {
    if (m_busy || paths.isEmpty())
        return;
    clearMessages();

    const QString workPath = m_workDir.path();
    const bool canReuseSinglePdf = m_pages.isEmpty() && paths.size() == 1 &&
                                   paths.first().endsWith(QStringLiteral(".pdf"), Qt::CaseInsensitive);
    const QString singlePdfPath = canReuseSinglePdf ? paths.first() : QString();

    startWorker(tr("Importing pages..."), [this, paths, workPath, singlePdfPath]() {
        QStringList rendered;
        QString error;
        for (const QString &path : paths) {
            const QFileInfo info(path);
            if (!info.exists() || !info.isFile()) {
                error = tr("File not found: %1").arg(path);
                break;
            }
            if (path.endsWith(QStringLiteral(".pdf"), Qt::CaseInsensitive)) {
                QStringList pdfImgs;
                if (!Archiver::renderPdfPages(path, workPath, 300, &pdfImgs, &error))
                    break;
                rendered.append(pdfImgs);
            } else {
                const QString ext = info.suffix().isEmpty() ? QStringLiteral("png") : info.suffix();
                const QString copyPath = workPath + QStringLiteral("/import_%1_%2.%3")
                                                        .arg(QDateTime::currentMSecsSinceEpoch())
                                                        .arg(rendered.size())
                                                        .arg(ext);
                if (!QFile::copy(path, copyPath)) {
                    error = tr("Unable to read image: %1").arg(path);
                    break;
                }
                rendered.append(copyPath);
            }
        }

        QMetaObject::invokeMethod(this, [this, rendered, error, singlePdfPath]() {
            setBusyState(false);
            if (!error.isEmpty()) {
                setError(error);
                return;
            }
            if (!rendered.isEmpty()) {
                m_pipelineArmed = true;
                const int prevSize = m_pages.size();
                addImportedImagePaths(rendered, 300, singlePdfPath);
                for (int i = prevSize; i < m_pages.size(); ++i)
                    enqueueBackgroundWorkForPage(m_pages.at(i));
                setStatus(tr("Imported %n pages.", "", rendered.size()));
                scheduleBackgroundAiPrefetch();
            }
        }, Qt::QueuedConnection);
    });
}

void Backend::addPageImagesForTesting(const QStringList &imagePaths, int dpi) {
    addImportedImagePaths(imagePaths, dpi, {});
}

void Backend::setSubfoldersForTesting(const QStringList &folders) {
    m_subfolders = folders;
    emit subfoldersChanged();
}

void Backend::setScannersForTesting(const QList<ScannerDevice> &devices, const ScannerOptions &opts) {
    m_scanners = devices;
    m_selectedScannerId = devices.isEmpty() ? QString() : devices.first().id;
    m_currentOptions = opts;
    m_scannerProbed = !devices.isEmpty();
    emit scannersChanged();
    emit scannerSelectionChanged();
    emit scannerOptionsChanged();
}

void Backend::setAwaitingBackSidesForTesting(int frontCount) {
    m_awaitingBackSides = frontCount > 0;
    m_duplexFrontCount = qMax(0, frontCount);
    emit duplexStateChanged();
}

void Backend::interleaveBacksForTesting(int frontCount, bool reverseBacks) {
    pushUndoSnapshot();
    interleaveBacks(frontCount, reverseBacks);
    normalizeDocumentBreaks();
    syncImageProvider();
    emit pagesChanged();
    emit documentsChanged();
    emit namingChanged();
}

void Backend::applySplitsForTesting(const QList<AiDocSplit> &splits) {
    applyDocumentSplits(splits);
}

void Backend::simulateStreamedScanForTesting(const QStringList &paths) {
    m_streamedScanPaths.clear();
    m_streamedScanSnapshotPushed = false;
    for (const QString &p : paths)
        handleStreamedPage(p, m_scanDpi, false);
    m_streamedScanPaths.clear();
    m_streamedScanSnapshotPushed = false;
}

void Backend::setPreOcrPdfForTesting(int pageId, const QString &pdfPath) {
    for (const PageItem &p : m_pages) {
        if (p.id == pageId) {
            const QString key = preOcrCacheKey(p, m_ocrLanguage, m_ocrClean);
            m_pagePreOcrPdfCache.insert(key, pdfPath);
            emit preOcrChanged();
            return;
        }
    }
}

void Backend::runChainedWorkersForTesting() {
    startWorker(QStringLiteral("Worker 1"), [this]() {
        QMetaObject::invokeMethod(this, [this]() {
            startWorker(QStringLiteral("Worker 2"), [this]() {
                QMetaObject::invokeMethod(this, [this]() {
                    setBusyState(false);
                    setStatus(QStringLiteral("Chained OK"));
                }, Qt::QueuedConnection);
            });
        }, Qt::QueuedConnection);
    });
}

QList<Backend::DocRange> Backend::computeDocumentRanges() const {
    QList<DocRange> ranges;
    if (m_pages.isEmpty())
        return ranges;

    DocRange cur;
    cur.docIndex = 0;
    cur.startPage = 0;
    cur.endPage = 0;
    cur.anchorPageId = m_pages.first().id;

    for (int i = 1; i < m_pages.size(); ++i) {
        if (m_pages.at(i).startsNewDoc) {
            ranges.append(cur);
            cur.docIndex = ranges.size();
            cur.startPage = i;
            cur.endPage = i;
            cur.anchorPageId = m_pages.at(i).id;
        } else {
            cur.endPage = i;
        }
    }
    ranges.append(cur);
    return ranges;
}

int Backend::docIndexForPage(int pageIndex, const QList<DocRange> &ranges) const {
    if (ranges.isEmpty() || pageIndex < 0)
        return -1;
    for (const DocRange &r : ranges) {
        if (pageIndex >= r.startPage && pageIndex <= r.endPage)
            return r.docIndex;
    }
    return 0;
}

void Backend::normalizeDocumentBreaks() {
    if (m_pages.isEmpty())
        return;

    m_pages[0].startsNewDoc = false;
    const QList<DocRange> ranges = computeDocumentRanges();
    const QString today = QDate::currentDate().toString(QStringLiteral("yyyy-MM-dd"));

    QSet<int> validAnchors;
    for (const DocRange &r : ranges) {
        validAnchors.insert(r.anchorPageId);
        if (!m_docMeta.contains(r.anchorPageId)) {
            DocMeta meta;
            meta.date = today;
            m_docMeta.insert(r.anchorPageId, meta);
        } else if (m_docMeta[r.anchorPageId].date.isEmpty()) {
            m_docMeta[r.anchorPageId].date = today;
        }
    }

    auto it = m_docMeta.begin();
    while (it != m_docMeta.end()) {
        if (!validAnchors.contains(it.key()))
            it = m_docMeta.erase(it);
        else
            ++it;
    }
}

int Backend::activeDocAnchorId() const {
    if (m_pages.isEmpty())
        return 0;
    const QList<DocRange> ranges = computeDocumentRanges();
    const int pageIdx = qBound(0, m_selectedPageIndex, m_pages.size() - 1);
    const int docIdx = qBound(0, docIndexForPage(pageIdx, ranges), ranges.size() - 1);
    return ranges.at(docIdx).anchorPageId;
}

Backend::DocMeta &Backend::activeDocMeta() {
    if (m_pages.isEmpty())
        return m_emptyDocMeta;
    const int anchorId = activeDocAnchorId();
    if (!m_docMeta.contains(anchorId)) {
        DocMeta meta;
        meta.date = QDate::currentDate().toString(QStringLiteral("yyyy-MM-dd"));
        m_docMeta.insert(anchorId, meta);
    }
    return m_docMeta[anchorId];
}

const Backend::DocMeta &Backend::activeDocMeta() const {
    if (m_pages.isEmpty())
        return m_emptyDocMeta;
    const int anchorId = activeDocAnchorId();
    auto it = m_docMeta.constFind(anchorId);
    if (it != m_docMeta.constEnd())
        return it.value();
    return m_emptyDocMeta;
}

QString Backend::effectiveSubfolderForDoc(const DocMeta &meta) const {
    return meta.hasCustomSubfolder ? meta.subfolder : m_selectedSubfolder;
}

void Backend::addImportedImagePaths(const QStringList &imagePaths, int dpi, const QString &sourcePdfPath) {
    if (imagePaths.isEmpty())
        return;

    const bool wasEmpty = m_pages.isEmpty();
    pushUndoSnapshot();
    for (const QString &path : imagePaths) {
        PageItem item;
        item.id = m_nextPageId++;
        item.imagePath = path;
        item.rotation = 0;
        item.dpi = dpi > 0 ? dpi : 300;
        item.startsNewDoc = false;
        m_pages.append(item);
    }

    if (wasEmpty && !m_pages.isEmpty())
        m_docMeta.insert(m_pages.first().id, m_emptyDocMeta);

    normalizeDocumentBreaks();
    m_archivedCleanly = false;
    m_unmodifiedSourcePdf = (wasEmpty && !sourcePdfPath.isEmpty()) ? sourcePdfPath : QString();
    syncImageProvider();
    emit pagesChanged();
    emit documentsChanged();
    emit documentStateChanged();
    emit namingChanged();
    emit subfolderChanged();
    if (m_selectedPageIndex < 0)
        selectPage(0);
    else
        selectPage(m_pages.size() - imagePaths.size());
}

QVariantList Backend::pagesModel() const {
    const QList<DocRange> ranges = computeDocumentRanges();
    int curDocIdx = 0;

    QVariantList list;
    for (int i = 0; i < m_pages.size(); ++i) {
        const PageItem &item = m_pages.at(i);
        while (curDocIdx + 1 < ranges.size() && i >= ranges.at(curDocIdx + 1).startPage)
            ++curDocIdx;

        const DocRange &r = ranges.at(curDocIdx);
        QVariantMap map;
        map.insert(QStringLiteral("id"), item.id);
        map.insert(QStringLiteral("pageNumber"), i + 1);
        map.insert(QStringLiteral("rotation"), item.rotation);
        map.insert(QStringLiteral("dpi"), item.dpi);
        map.insert(QStringLiteral("startsNewDoc"), i > 0 && item.startsNewDoc);
        map.insert(QStringLiteral("docIndex"), r.docIndex);
        map.insert(QStringLiteral("docNumber"), r.docIndex + 1);
        map.insert(QStringLiteral("pageInDoc"), i - r.startPage + 1);
        map.insert(QStringLiteral("thumbUrl"),
                   QStringLiteral("image://page/%1?rot=%2&thumb=1&v=%3")
                       .arg(item.id)
                       .arg(item.rotation)
                       .arg(m_revision));
        map.insert(QStringLiteral("imageUrl"),
                   QStringLiteral("image://page/%1?rot=%2&thumb=0&v=%3")
                       .arg(item.id)
                       .arg(item.rotation)
                       .arg(m_revision));
        list.append(map);
    }
    return list;
}

int Backend::documentCount() const {
    return computeDocumentRanges().size();
}

int Backend::activeDocumentIndex() const {
    const QList<DocRange> ranges = computeDocumentRanges();
    if (ranges.isEmpty())
        return -1;
    const int pageIdx = qBound(0, m_selectedPageIndex, m_pages.size() - 1);
    return docIndexForPage(pageIdx, ranges);
}

QVariantList Backend::documentsModel() const {
    const QList<DocRange> ranges = computeDocumentRanges();
    const int activeDoc = activeDocumentIndex();
    QVariantList list;
    for (const DocRange &r : ranges) {
        const DocMeta meta = m_docMeta.value(r.anchorPageId, m_emptyDocMeta);
        const int count = r.endPage - r.startPage + 1;
        const QString rangeLabel = (r.startPage == r.endPage)
                                       ? QStringLiteral("p.%1").arg(r.startPage + 1)
                                       : QStringLiteral("p.%1-%2").arg(r.startPage + 1).arg(r.endPage + 1);
        QVariantMap map;
        map.insert(QStringLiteral("docIndex"), r.docIndex);
        map.insert(QStringLiteral("docNumber"), r.docIndex + 1);
        map.insert(QStringLiteral("startPage"), r.startPage);
        map.insert(QStringLiteral("endPage"), r.endPage);
        map.insert(QStringLiteral("pageCount"), count);
        map.insert(QStringLiteral("pageRangeLabel"), rangeLabel);
        map.insert(QStringLiteral("title"), meta.title);
        map.insert(QStringLiteral("party"), meta.party);
        map.insert(QStringLiteral("filename"), Archiver::formatFilename(m_namingTemplate, meta.date, meta.title, meta.party));
        map.insert(QStringLiteral("isActive"), r.docIndex == activeDoc);
        list.append(map);
    }
    return list;
}

bool Backend::canSplitAtSelected() const {
    return m_selectedPageIndex > 0 && m_selectedPageIndex < m_pages.size();
}

bool Backend::selectedStartsNewDoc() const {
    if (m_selectedPageIndex <= 0 || m_selectedPageIndex >= m_pages.size())
        return false;
    return m_pages.at(m_selectedPageIndex).startsNewDoc;
}

QString Backend::selectedPreviewUrl() const {
    if (m_selectedPageIndex < 0 || m_selectedPageIndex >= m_pages.size())
        return {};
    const PageItem &item = m_pages.at(m_selectedPageIndex);
    return QStringLiteral("image://page/%1?rot=%2&thumb=0&v=%3")
        .arg(item.id)
        .arg(item.rotation)
        .arg(m_revision);
}

int Backend::selectedPageRotation() const {
    if (m_selectedPageIndex < 0 || m_selectedPageIndex >= m_pages.size())
        return 0;
    return m_pages.at(m_selectedPageIndex).rotation;
}

void Backend::selectPage(int index) {
    const int prevDoc = activeDocumentIndex();
    const int clamped = m_pages.isEmpty() ? -1 : qBound(0, index, m_pages.size() - 1);
    const bool samePage = (clamped == m_selectedPageIndex && !m_pages.isEmpty());
    m_selectedPageIndex = clamped;
    const int nextDoc = activeDocumentIndex();
    emit selectedPageChanged();
    if (!samePage) {
        emit documentsChanged();
        if (prevDoc != nextDoc) {
            emit namingChanged();
            emit subfolderChanged();
        }
    }
}

void Backend::selectDocument(int docIndex) {
    const QList<DocRange> ranges = computeDocumentRanges();
    if (docIndex < 0 || docIndex >= ranges.size())
        return;
    selectPage(ranges.at(docIndex).startPage);
}

void Backend::toggleSplitAtPage(int index) {
    if (index <= 0 || index >= m_pages.size())
        return;
    pushUndoSnapshot();
    const bool nowSplit = !m_pages[index].startsNewDoc;
    m_pages[index].startsNewDoc = nowSplit;
    normalizeDocumentBreaks();
    m_archivedCleanly = false;
    emit pagesChanged();
    emit documentsChanged();
    emit namingChanged();
    emit subfolderChanged();
    emit documentStateChanged();
}

void Backend::clearAllSplits() {
    bool anySplit = false;
    for (int i = 1; i < m_pages.size(); ++i) {
        if (m_pages.at(i).startsNewDoc) {
            anySplit = true;
            break;
        }
    }
    if (!anySplit)
        return;

    pushUndoSnapshot();
    for (PageItem &p : m_pages)
        p.startsNewDoc = false;
    normalizeDocumentBreaks();
    m_archivedCleanly = false;
    emit pagesChanged();
    emit documentsChanged();
    emit namingChanged();
    emit subfolderChanged();
    emit documentStateChanged();
}

void Backend::rotatePage(int index, int deltaDegrees) {
    if (index < 0 || index >= m_pages.size())
        return;
    pushUndoSnapshot();
    m_pages[index].rotation = ((m_pages[index].rotation + deltaDegrees) % 360 + 360) % 360;
    ++m_revision;
    m_archivedCleanly = false;
    m_unmodifiedSourcePdf.clear();
    syncImageProvider();
    emit pagesChanged();
    emit selectedPageChanged();
    emit documentStateChanged();
    emit preOcrChanged();
    if (m_pipelineArmed)
        enqueueBackgroundWorkForPage(m_pages.at(index));
}

void Backend::movePage(int fromIndex, int toIndex) {
    if (fromIndex < 0 || fromIndex >= m_pages.size() || toIndex < 0 || toIndex >= m_pages.size() ||
        fromIndex == toIndex) {
        return;
    }

    const QList<DocRange> beforeRanges = computeDocumentRanges();
    const int prevDoc0Anchor = beforeRanges.isEmpty() ? 0 : beforeRanges.first().anchorPageId;

    pushUndoSnapshot();
    m_pages.move(fromIndex, toIndex);
    if (!m_pages.isEmpty() && m_pages.first().id != prevDoc0Anchor && m_docMeta.contains(prevDoc0Anchor)) {
        if (!m_pages.first().startsNewDoc)
            m_docMeta.insert(m_pages.first().id, m_docMeta.value(prevDoc0Anchor));
    }
    normalizeDocumentBreaks();
    m_archivedCleanly = false;
    m_unmodifiedSourcePdf.clear();
    emit pagesChanged();
    emit documentsChanged();
    selectPage(toIndex);
    emit namingChanged();
    emit subfolderChanged();
    emit documentStateChanged();
    emit preOcrChanged();
}

void Backend::deletePage(int index) {
    if (index < 0 || index >= m_pages.size())
        return;
    pushUndoSnapshot();

    const PageItem removed = m_pages.at(index);
    const bool wasAnchor = (index == 0 || removed.startsNewDoc);
    if (wasAnchor && index + 1 < m_pages.size() && !m_pages.at(index + 1).startsNewDoc) {
        if (m_docMeta.contains(removed.id))
            m_docMeta.insert(m_pages[index + 1].id, m_docMeta.value(removed.id));
        if (index > 0)
            m_pages[index + 1].startsNewDoc = true;
    }

    m_pages.removeAt(index);
    normalizeDocumentBreaks();
    m_archivedCleanly = false;
    m_unmodifiedSourcePdf.clear();
    if (m_pages.isEmpty() && m_awaitingBackSides) {
        m_awaitingBackSides = false;
        m_duplexFrontCount = 0;
        emit duplexStateChanged();
    }
    syncImageProvider();
    emit pagesChanged();
    emit documentsChanged();
    selectPage(m_pages.isEmpty() ? -1 : qMin(index, m_pages.size() - 1));
    emit namingChanged();
    emit subfolderChanged();
    emit documentStateChanged();
    emit preOcrChanged();
}

void Backend::interleaveBacks(int frontCount, bool reverseBacks) {
    if (frontCount <= 0 || frontCount >= m_pages.size())
        return;
    const QList<PageItem> fronts = m_pages.mid(0, frontCount);
    QList<PageItem> backs = m_pages.mid(frontCount);
    if (reverseBacks)
        std::reverse(backs.begin(), backs.end());

    QList<PageItem> combined;
    combined.reserve(m_pages.size());
    const int maxLen = qMax(fronts.size(), backs.size());
    for (int i = 0; i < maxLen; ++i) {
        if (i < fronts.size()) {
            PageItem f = fronts.at(i);
            f.startsNewDoc = false;
            combined.append(f);
        }
        if (i < backs.size()) {
            PageItem b = backs.at(i);
            b.startsNewDoc = false;
            combined.append(b);
        }
    }
    m_pages = combined;
}

void Backend::combineSides() {
    if (!canCombineSides())
        return;
    pushUndoSnapshot();
    interleaveBacks(m_pages.size() / 2, m_reverseBackOrder);
    normalizeDocumentBreaks();
    m_awaitingBackSides = false;
    m_duplexFrontCount = 0;
    m_archivedCleanly = false;
    m_unmodifiedSourcePdf.clear();
    emit pagesChanged();
    emit documentsChanged();
    emit duplexStateChanged();
    selectPage(0);
    emit namingChanged();
    emit documentStateChanged();
    setStatus(tr("Interleaved front and back sides."));
}

void Backend::pushUndoSnapshot() {
    m_undoStack.append(WorkspaceSnapshot{m_pages, m_docMeta});
    if (m_undoStack.size() > 30)
        m_undoStack.removeFirst();
    m_redoStack.clear();
    emit historyChanged();
}

void Backend::undo() {
    if (m_undoStack.isEmpty())
        return;
    m_redoStack.append(WorkspaceSnapshot{m_pages, m_docMeta});
    const WorkspaceSnapshot snap = m_undoStack.takeLast();
    m_pages = snap.pages;
    m_docMeta = snap.docMeta;
    normalizeDocumentBreaks();
    ++m_revision;
    m_archivedCleanly = false;
    m_unmodifiedSourcePdf.clear();
    if (m_pages.isEmpty() && m_awaitingBackSides) {
        m_awaitingBackSides = false;
        m_duplexFrontCount = 0;
        emit duplexStateChanged();
    }
    syncImageProvider();
    emit pagesChanged();
    emit documentsChanged();
    selectPage(m_pages.isEmpty() ? -1 : qBound(0, m_selectedPageIndex, m_pages.size() - 1));
    emit namingChanged();
    emit subfolderChanged();
    emit historyChanged();
    emit documentStateChanged();
    emit preOcrChanged();
    if (m_pipelineArmed && !m_pages.isEmpty())
        enqueueBackgroundWorkForAllPages();
}

void Backend::redo() {
    if (m_redoStack.isEmpty())
        return;
    m_undoStack.append(WorkspaceSnapshot{m_pages, m_docMeta});
    const WorkspaceSnapshot snap = m_redoStack.takeLast();
    m_pages = snap.pages;
    m_docMeta = snap.docMeta;
    normalizeDocumentBreaks();
    ++m_revision;
    m_archivedCleanly = false;
    m_unmodifiedSourcePdf.clear();
    syncImageProvider();
    emit pagesChanged();
    emit documentsChanged();
    selectPage(m_pages.isEmpty() ? -1 : qBound(0, m_selectedPageIndex, m_pages.size() - 1));
    emit namingChanged();
    emit subfolderChanged();
    emit historyChanged();
    emit documentStateChanged();
    emit preOcrChanged();
    if (m_pipelineArmed && !m_pages.isEmpty())
        enqueueBackgroundWorkForAllPages();
}

void Backend::clearDocument() {
    if (m_pages.isEmpty())
        return;
    ++m_aiGeneration;
    ++m_workspaceGeneration;
    m_previewOcrQueue.clear();
    m_preOcrQueue.clear();
    m_earlyAiTriggeredAnchorId = 0;
    m_pipelineArmed = false;

    pushUndoSnapshot();
    m_pages.clear();
    m_docMeta.clear();
    m_pageOcrCache.clear();
    m_pagePreOcrPdfCache.clear();
    m_emptyDocMeta = DocMeta{};
    m_emptyDocMeta.date = QDate::currentDate().toString(QStringLiteral("yyyy-MM-dd"));
    m_archivedCleanly = false;
    m_unmodifiedSourcePdf.clear();
    if (m_awaitingBackSides) {
        m_awaitingBackSides = false;
        m_duplexFrontCount = 0;
        emit duplexStateChanged();
    }
    setAiBusyState(false);
    syncImageProvider();
    emit pagesChanged();
    emit documentsChanged();
    selectPage(-1);
    emit namingChanged();
    emit subfolderChanged();
    emit documentStateChanged();
    emit preOcrChanged();
}

void Backend::syncImageProvider() {
    QHash<int, QString> paths;
    for (const PageItem &p : m_pages)
        paths.insert(p.id, p.imagePath);
    m_imageProvider->setPaths(paths);
}

QString Backend::dateText() const {
    return activeDocMeta().date;
}

void Backend::setDateText(const QString &date) {
    DocMeta &meta = activeDocMeta();
    if (meta.date == date)
        return;
    meta.date = date;
    meta.dateEdited = true;
    emit namingChanged();
    emit documentsChanged();
}

QString Backend::subject() const {
    return activeDocMeta().title;
}

void Backend::setSubject(const QString &subject) {
    DocMeta &meta = activeDocMeta();
    if (meta.title == subject)
        return;
    meta.title = subject;
    emit namingChanged();
    emit documentsChanged();
}

QString Backend::sender() const {
    return activeDocMeta().party;
}

void Backend::setSender(const QString &sender) {
    DocMeta &meta = activeDocMeta();
    if (meta.party == sender)
        return;
    meta.party = sender;
    emit namingChanged();
    emit documentsChanged();
}

void Backend::resetDateToToday() {
    setDateText(QDate::currentDate().toString(QStringLiteral("yyyy-MM-dd")));
}

QString Backend::previewFilename() const {
    const DocMeta &meta = activeDocMeta();
    return Archiver::formatFilename(m_namingTemplate, meta.date, meta.title, meta.party);
}

QString Backend::archiveDestinationDisplay() const {
    return Archiver::displayDestination(m_archiveDestination);
}

void Backend::setOcrEnabled(bool enabled) {
    if (m_ocrEnabled == enabled)
        return;
    m_ocrEnabled = enabled;
    persistSettings();
    emit settingsChanged();
    if (!m_ocrEnabled)
        m_preOcrQueue.clear();
    else if (m_pipelineArmed && !m_pages.isEmpty())
        enqueueBackgroundWorkForAllPages();
    emit preOcrChanged();
}

QStringList Backend::availableOcrLangs() const {
    return Archiver::availableOcrLangs();
}

QString Backend::selectedSubfolder() const {
    if (m_pages.isEmpty())
        return m_selectedSubfolder;
    return effectiveSubfolderForDoc(activeDocMeta());
}

void Backend::setSelectedSubfolder(const QString &subfolder) {
    if (m_pages.isEmpty()) {
        if (m_selectedSubfolder == subfolder)
            return;
        m_selectedSubfolder = subfolder;
        emit subfolderChanged();
        return;
    }

    DocMeta &meta = activeDocMeta();
    const QString currentEffective = effectiveSubfolderForDoc(meta);
    if (currentEffective == subfolder && m_selectedSubfolder == subfolder)
        return;

    if (documentCount() <= 1) {
        m_selectedSubfolder = subfolder;
        meta.subfolder = subfolder;
        meta.hasCustomSubfolder = false;
    } else {
        meta.subfolder = subfolder;
        meta.hasCustomSubfolder = true;
    }
    emit subfolderChanged();
    emit documentsChanged();
}

void Backend::pickArchiveFolder() {
    clearMessages();
    m_pickerPurpose = PickerPurpose::ArchiveFolder;
    m_picker->pickFolder(tr("Choose Archive Folder"));
}

void Backend::saveSettings(const QString &archiveDestination, const QString &defaultSubfolder,
                           const QString &namingTemplate, bool ocrEnabled,
                           const QString &ocrLanguage, bool ocrClean,
                           const QString &aiProvider, const QString &aiEndpoint,
                           const QString &aiModel, const QString &aiApiKey,
                           bool aiAutoFillOnScan) {
    const QString trimmedDest = archiveDestination.trimmed();
    m_archiveDestination = trimmedDest.isEmpty() ? defaultArchivePath() : trimmedDest;
    m_defaultSubfolder = defaultSubfolder.trimmed();
    m_selectedSubfolder = m_defaultSubfolder;
    m_namingTemplate = namingTemplate.trimmed().isEmpty()
                           ? QStringLiteral("{date}_{subject}_{sender}")
                           : namingTemplate.trimmed();
    m_ocrEnabled = ocrEnabled;
    m_ocrLanguage = ocrLanguage.trimmed().isEmpty() ? Archiver::detectDefaultOcrLang() : ocrLanguage.trimmed();
    m_ocrClean = ocrClean;

    if (!aiProvider.trimmed().isEmpty()) {
        m_aiProvider = aiProvider.trimmed();
        m_aiEndpoint = aiEndpoint.trimmed();
        m_aiModel = aiModel.trimmed();
        m_aiApiKey = aiApiKey.trimmed();
    }
    m_aiAutoFillOnScan = aiAutoFillOnScan;

    persistSettings();
    emit settingsChanged();
    emit subfolderChanged();
    emit namingChanged();
    emit documentsChanged();
    if (!m_ocrEnabled)
        m_preOcrQueue.clear();
    else if (m_pipelineArmed && !m_pages.isEmpty())
        enqueueBackgroundWorkForAllPages();
    emit preOcrChanged();
    refreshSubfolders();
}

void Backend::refreshSubfolders() {
    if (m_busy)
        return;

    const QString dest = m_archiveDestination;
    startWorker(tr("Connecting to archive destination..."), [this, dest]() {
        QString error;
        bool authNeeded = false;
        QStringList folders = Archiver::listSubfolders(dest, &error, &authNeeded);

        QMetaObject::invokeMethod(this, [this, folders, error, authNeeded]() {
            setBusyState(false);
            if (!error.isEmpty()) {
                setError(error, authNeeded);
                return;
            }
            m_subfolders = folders;
            if (!m_defaultSubfolder.isEmpty() && !m_subfolders.contains(m_defaultSubfolder))
                m_subfolders.prepend(m_defaultSubfolder);
            emit subfoldersChanged();
            setError(QString(), false);
        }, Qt::QueuedConnection);
    });
}

void Backend::createSubfolder(const QString &name) {
    if (m_busy)
        return;
    const QString cleanName = Archiver::sanitizeSegment(name);
    if (cleanName.isEmpty()) {
        setError(tr("Folder name cannot be empty."));
        return;
    }

    const QString dest = m_archiveDestination;
    startWorker(tr("Creating subfolder..."), [this, dest, cleanName]() {
        QString error;
        bool authNeeded = false;
        const bool ok = Archiver::createSubfolder(dest, cleanName, &error, &authNeeded);
        QStringList folders;
        if (ok)
            folders = Archiver::listSubfolders(dest, nullptr, nullptr);

        QMetaObject::invokeMethod(this, [this, ok, cleanName, folders, error, authNeeded]() {
            setBusyState(false);
            if (!ok) {
                setError(error, authNeeded);
                return;
            }
            m_subfolders = folders;
            if (!m_subfolders.contains(cleanName))
                m_subfolders.append(cleanName);
            emit subfoldersChanged();
            setSelectedSubfolder(cleanName);
            setStatus(tr("Created folder \"%1\".").arg(cleanName));
        }, Qt::QueuedConnection);
    });
}

void Backend::testConnection(const QString &overrideDest) {
    if (m_busy)
        return;

    const QString dest = overrideDest.trimmed().isEmpty() ? m_archiveDestination : overrideDest.trimmed();
    const bool refreshCurrentFolders = (dest == m_archiveDestination);
    startWorker(tr("Testing archive destination..."), [this, dest, refreshCurrentFolders]() {
        QString error;
        bool authNeeded = false;
        const bool ok = Archiver::ensureDestinationReady(dest, &error, &authNeeded);
        QStringList folders;
        if (ok && refreshCurrentFolders)
            folders = Archiver::listSubfolders(dest, nullptr, nullptr);

        QMetaObject::invokeMethod(this, [this, ok, error, authNeeded, dest, refreshCurrentFolders, folders]() {
            setBusyState(false);
            if (!ok) {
                setError(error, authNeeded);
                return;
            }
            if (refreshCurrentFolders) {
                m_subfolders = folders;
                if (!m_defaultSubfolder.isEmpty() && !m_subfolders.contains(m_defaultSubfolder))
                    m_subfolders.prepend(m_defaultSubfolder);
                emit subfoldersChanged();
            }
            setStatus(tr("Connected to %1").arg(Archiver::displayDestination(dest)));
        }, Qt::QueuedConnection);
    });
}

void Backend::openSmbSignIn() {
    QString error;
    const QString target = Archiver::isSmbDestination(m_archiveDestination)
                               ? Archiver::smbShareRoot(m_archiveDestination)
                               : m_archiveDestination;
    if (!Archiver::openLocation(target, &error))
        setError(error);
}

void Backend::startAiWorker(const QString &message, std::function<void(int generation)> work) {
    const int gen = ++m_aiGeneration;
    setAiBusyState(true, message);

    QThread *thread = QThread::create([work = std::move(work), gen]() { work(gen); });
    m_aiThreads.append(thread);
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    connect(thread, &QThread::finished, this, [this, thread]() {
        m_aiThreads.removeAll(thread);
    });
    thread->start();
}

QString Backend::preOcrCacheKey(const PageItem &page, const QString &ocrLang, bool ocrClean) {
    const QString lang = ocrLang.trimmed().isEmpty() ? QStringLiteral("default") : ocrLang.trimmed();
    return QStringLiteral("%1:%2:%3:%4").arg(page.id).arg(page.rotation).arg(lang).arg(ocrClean ? 1 : 0);
}

int Backend::preOcrReadyCount() const {
    if (!m_ocrEnabled || m_pages.isEmpty())
        return 0;
    int ready = 0;
    for (const PageItem &p : m_pages) {
        const QString key = preOcrCacheKey(p, m_ocrLanguage, m_ocrClean);
        const QString pdfPath = m_pagePreOcrPdfCache.value(key);
        if (!pdfPath.isEmpty() && QFileInfo::exists(pdfPath) && QFileInfo(pdfPath).size() > 0)
            ++ready;
    }
    return ready;
}

bool Backend::preOcrBusy() const {
    return m_ocrEnabled && (m_preOcrRunning > 0 || !m_preOcrQueue.isEmpty());
}

void Backend::handleStreamedPage(const QString &path, int dpi, bool enqueueBackground) {
    if (path.isEmpty() || m_streamedScanPaths.contains(path))
        return;
    m_streamedScanPaths.append(path);

    if (!m_streamedScanSnapshotPushed) {
        pushUndoSnapshot();
        m_streamedScanSnapshotPushed = true;
    }

    const bool wasEmpty = m_pages.isEmpty();
    PageItem item;
    item.id = m_nextPageId++;
    item.imagePath = path;
    item.rotation = 0;
    item.dpi = dpi > 0 ? dpi : 300;
    item.startsNewDoc = false;
    m_pages.append(item);

    if (wasEmpty)
        m_docMeta.insert(item.id, m_emptyDocMeta);

    normalizeDocumentBreaks();
    m_archivedCleanly = false;
    m_unmodifiedSourcePdf.clear();
    syncImageProvider();
    emit pagesChanged();
    emit documentsChanged();
    emit documentStateChanged();
    emit preOcrChanged();
    if (m_selectedPageIndex < 0) {
        selectPage(0);
        emit namingChanged();
        emit subfolderChanged();
    }

    if (enqueueBackground)
        enqueueBackgroundWorkForPage(item);
}

void Backend::enqueueBackgroundWorkForPage(const PageItem &page) {
    if (m_shuttingDown.load())
        return;

    const QString lang = m_ocrLanguage.trimmed().isEmpty()
                             ? Archiver::detectDefaultOcrLang()
                             : m_ocrLanguage.trimmed();

    const QString previewKey = AiNamer::pageOcrCacheKey(page, lang);
    const bool previewQueued = std::any_of(m_previewOcrQueue.cbegin(), m_previewOcrQueue.cend(),
                                           [&](const PreviewOcrTask &t) { return t.cacheKey == previewKey; });
    if (!m_pageOcrCache.contains(previewKey) && !m_previewOcrInFlight.contains(previewKey) && !previewQueued) {
        m_previewOcrQueue.append(PreviewOcrTask{page, lang, previewKey});
        pumpPreviewOcrQueue();
    }

    if (m_ocrEnabled && !Archiver::findExecutable(QStringLiteral("ocrmypdf")).isEmpty()) {
        const QString preKey = preOcrCacheKey(page, m_ocrLanguage, m_ocrClean);
        const QString cachedPdf = m_pagePreOcrPdfCache.value(preKey);
        const bool haveCached = !cachedPdf.isEmpty() && QFileInfo::exists(cachedPdf) && QFileInfo(cachedPdf).size() > 0;
        const bool preQueued = std::any_of(m_preOcrQueue.cbegin(), m_preOcrQueue.cend(),
                                           [&](const PreOcrTask &t) { return t.cacheKey == preKey; });
        if (!haveCached && !m_preOcrInFlight.contains(preKey) && !preQueued) {
            m_preOcrQueue.append(PreOcrTask{page, lang, m_ocrClean, preKey});
            pumpPreOcrQueue();
        }
    }

    emit preOcrChanged();
}

void Backend::enqueueBackgroundWorkForAllPages() {
    for (const PageItem &p : m_pages)
        enqueueBackgroundWorkForPage(p);
}

void Backend::pumpPreviewOcrQueue() {
    if (m_shuttingDown.load())
        return;

    while (m_previewOcrRunning < kMaxPreviewOcrWorkers && !m_previewOcrQueue.isEmpty()) {
        const PreviewOcrTask task = m_previewOcrQueue.takeFirst();
        if (m_pageOcrCache.contains(task.cacheKey) || m_previewOcrInFlight.contains(task.cacheKey))
            continue;

        m_previewOcrInFlight.insert(task.cacheKey);
        ++m_previewOcrRunning;
        const int wsGen = m_workspaceGeneration.load();

        QThread *thread = QThread::create([this, task, wsGen]() {
            if (m_shuttingDown.load())
                return;

            const QString text = (wsGen == m_workspaceGeneration.load())
                                     ? AiNamer::extractPageText(task.page, task.lang, nullptr)
                                     : QString();

            QMetaObject::invokeMethod(this, [this, task, wsGen, text]() {
                m_previewOcrInFlight.remove(task.cacheKey);
                --m_previewOcrRunning;
                if (!m_shuttingDown.load() && wsGen == m_workspaceGeneration.load() && !text.isEmpty()) {
                    m_pageOcrCache.insert(task.cacheKey, text);
                    maybeTriggerEarlyAiAfterPreviewOcr(task.page.id, text);
                }
                pumpPreviewOcrQueue();
            }, Qt::QueuedConnection);
        });
        m_bgOcrThreads.append(thread);
        connect(thread, &QThread::finished, thread, &QObject::deleteLater);
        connect(thread, &QThread::finished, this, [this, thread]() {
            m_bgOcrThreads.removeAll(thread);
        });
        thread->start();
    }
}

void Backend::pumpPreOcrQueue() {
    if (m_shuttingDown.load() || m_archiving || !m_ocrEnabled)
        return;

    const QString workPath = m_workDir.path();
    while (m_preOcrRunning < kMaxPreOcrWorkers && !m_preOcrQueue.isEmpty()) {
        const PreOcrTask task = m_preOcrQueue.takeFirst();
        const QString existing = m_pagePreOcrPdfCache.value(task.cacheKey);
        if ((!existing.isEmpty() && QFileInfo::exists(existing)) || m_preOcrInFlight.contains(task.cacheKey))
            continue;

        m_preOcrInFlight.insert(task.cacheKey);
        ++m_preOcrRunning;
        const int wsGen = m_workspaceGeneration.load();

        QThread *thread = QThread::create([this, task, wsGen, workPath]() {
            if (m_shuttingDown.load())
                return;

            QString finalPdf;
            bool ok = false;
            if (wsGen == m_workspaceGeneration.load()) {
                const QString preDir = workPath + QStringLiteral("/preocr");
                QDir().mkpath(preDir);
                const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss_zzz"));
                const QString rawPdf = preDir + QStringLiteral("/raw_%1_%2_%3.pdf")
                                                    .arg(task.page.id)
                                                    .arg(task.page.rotation)
                                                    .arg(stamp);
                const QString tmpOutPdf = preDir + QStringLiteral("/tmp_%1_%2_%3.pdf")
                                                       .arg(task.page.id)
                                                       .arg(task.page.rotation)
                                                       .arg(stamp);
                finalPdf = preDir + QStringLiteral("/page_%1_%2_%3_%4.pdf")
                                        .arg(task.page.id)
                                        .arg(task.page.rotation)
                                        .arg(task.clean ? 1 : 0)
                                        .arg(stamp);

                if (Archiver::assemblePdf({task.page}, rawPdf, nullptr)) {
                    if (!m_shuttingDown.load() && wsGen == m_workspaceGeneration.load() &&
                        Archiver::runOcr(rawPdf, tmpOutPdf, task.lang, task.clean, nullptr, 1) &&
                        QFileInfo(tmpOutPdf).size() > 0) {
                        QFile::remove(finalPdf);
                        ok = QFile::rename(tmpOutPdf, finalPdf);
                    }
                }
                QFile::remove(rawPdf);
                if (!ok)
                    QFile::remove(tmpOutPdf);
            }

            QMetaObject::invokeMethod(this, [this, task, wsGen, finalPdf, ok]() {
                m_preOcrInFlight.remove(task.cacheKey);
                --m_preOcrRunning;
                if (!m_shuttingDown.load() && wsGen == m_workspaceGeneration.load() && ok)
                    m_pagePreOcrPdfCache.insert(task.cacheKey, finalPdf);
                else if (!finalPdf.isEmpty())
                    QFile::remove(finalPdf);
                emit preOcrChanged();
                pumpPreOcrQueue();
            }, Qt::QueuedConnection);
        });
        m_bgOcrThreads.append(thread);
        connect(thread, &QThread::finished, thread, &QObject::deleteLater);
        connect(thread, &QThread::finished, this, [this, thread]() {
            m_bgOcrThreads.removeAll(thread);
        });
        thread->start();
    }
    emit preOcrChanged();
}

void Backend::maybeTriggerEarlyAiAfterPreviewOcr(int finishedPageId, const QString &extractedText) {
    if (!m_aiAutoFillOnScan || m_pages.isEmpty() || m_aiBusy)
        return;
    if (extractedText.trimmed().size() < 60)
        return;
    if (finishedPageId != m_pages.first().id || m_earlyAiTriggeredAnchorId == finishedPageId)
        return;
    if (activeDocAnchorId() != finishedPageId)
        return;

    const DocMeta &meta = m_docMeta.value(finishedPageId, m_emptyDocMeta);
    if (!meta.title.trimmed().isEmpty() && !meta.party.trimmed().isEmpty())
        return;

    m_earlyAiTriggeredAnchorId = finishedPageId;
    runAiNamingForActiveDoc(true);
}

void Backend::scheduleBackgroundAiPrefetch() {
    if (!m_aiAutoFillOnScan || m_pages.isEmpty() || m_awaitingBackSides || m_aiBusy)
        return;

    const int anchorId = activeDocAnchorId();
    if (m_earlyAiTriggeredAnchorId == anchorId)
        return;

    const DocMeta &meta = activeDocMeta();
    if (!meta.title.trimmed().isEmpty() && !meta.party.trimmed().isEmpty())
        return;

    m_earlyAiTriggeredAnchorId = anchorId;
    runAiNamingForActiveDoc(true);
}

void Backend::runAiNamingForActiveDoc(bool automatic) {
    const QList<DocRange> ranges = computeDocumentRanges();
    if (ranges.isEmpty())
        return;

    const int docIdx = qBound(0, activeDocumentIndex(), ranges.size() - 1);
    const DocRange targetRange = ranges.at(docIdx);
    const QList<PageItem> pagesCopy = m_pages.mid(targetRange.startPage,
                                                  targetRange.endPage - targetRange.startPage + 1);
    const QString pdfCopy = (ranges.size() == 1) ? m_unmodifiedSourcePdf : QString();
    const QString langCopy = m_ocrLanguage;
    const AiConfig cfg{m_aiProvider, m_aiEndpoint, m_aiModel, m_aiApiKey};
    const QHash<QString, QString> cacheSnapshot = m_pageOcrCache;
    const int anchorPageId = targetRange.anchorPageId;

    startAiWorker(automatic ? tr("Auto-reading title and party...") : tr("Reading text for AI naming..."),
                  [this, pagesCopy, pdfCopy, langCopy, cfg, cacheSnapshot, anchorPageId, automatic](int gen) {
        QString error;
        QHash<QString, QString> newCache;
        const QString docText = AiNamer::extractDocumentText(pagesCopy, pdfCopy, langCopy, &error,
                                                             &cacheSnapshot, &newCache);
        if (docText.isEmpty()) {
            QMetaObject::invokeMethod(this, [this, gen, error, automatic, newCache]() {
                for (auto it = newCache.cbegin(); it != newCache.cend(); ++it)
                    m_pageOcrCache.insert(it.key(), it.value());
                if (gen != m_aiGeneration.load())
                    return;
                setAiBusyState(false);
                if (!automatic && !error.isEmpty())
                    setError(error);
            }, Qt::QueuedConnection);
            return;
        }

        if (gen == m_aiGeneration.load()) {
            QMetaObject::invokeMethod(this, [this, gen, automatic]() {
                if (gen == m_aiGeneration.load() && m_aiBusy)
                    setAiBusyState(true, automatic ? tr("Auto-naming in background...")
                                                   : tr("Generating title and party with AI..."));
            }, Qt::QueuedConnection);
        }

        AiSuggestion suggestion;
        const bool ok = AiNamer::suggestMetadata(docText, cfg, &suggestion, &error);

        QMetaObject::invokeMethod(this, [this, gen, ok, suggestion, error, anchorPageId, automatic, newCache]() {
            for (auto it = newCache.cbegin(); it != newCache.cend(); ++it)
                m_pageOcrCache.insert(it.key(), it.value());

            if (gen != m_aiGeneration.load())
                return;

            setAiBusyState(false);
            if (!ok) {
                if (!automatic && !error.isEmpty())
                    setError(error);
                return;
            }

            if (!m_docMeta.contains(anchorPageId))
                return;

            DocMeta &meta = m_docMeta[anchorPageId];
            bool filledAny = false;
            if (automatic) {
                if (!meta.dateEdited && !suggestion.date.isEmpty()) {
                    meta.date = suggestion.date;
                    filledAny = true;
                }
                if (meta.title.trimmed().isEmpty() && !suggestion.title.isEmpty()) {
                    meta.title = suggestion.title;
                    filledAny = true;
                }
                if (meta.party.trimmed().isEmpty() && !suggestion.party.isEmpty()) {
                    meta.party = suggestion.party;
                    filledAny = true;
                }
            } else {
                if (!suggestion.date.isEmpty()) {
                    meta.date = suggestion.date;
                    filledAny = true;
                }
                if (!suggestion.title.isEmpty()) {
                    meta.title = suggestion.title;
                    filledAny = true;
                }
                if (!suggestion.party.isEmpty()) {
                    meta.party = suggestion.party;
                    filledAny = true;
                }
            }

            if (filledAny) {
                emit namingChanged();
                emit documentsChanged();
                if (!automatic || m_errorMessage.isEmpty())
                    setStatus(tr("AI filled details via %1").arg(suggestion.usedProvider));
            }
        }, Qt::QueuedConnection);
    });
}

void Backend::autoFillWithAi() {
    if (m_busy || m_aiBusy)
        return;
    if (m_pages.isEmpty()) {
        setError(tr("Scan or import at least one page before running AI auto-fill."));
        return;
    }

    clearMessages();
    runAiNamingForActiveDoc(false);
}

void Backend::applyDocumentSplits(const QList<AiDocSplit> &splits) {
    if (m_pages.isEmpty() || splits.isEmpty())
        return;

    pushUndoSnapshot();
    for (PageItem &p : m_pages)
        p.startsNewDoc = false;

    for (const AiDocSplit &sp : splits) {
        const int idx = sp.startPage - 1;
        if (idx > 0 && idx < m_pages.size())
            m_pages[idx].startsNewDoc = true;
    }

    normalizeDocumentBreaks();
    for (const AiDocSplit &sp : splits) {
        const int idx = sp.startPage - 1;
        if (idx < 0 || idx >= m_pages.size())
            continue;
        DocMeta &meta = m_docMeta[m_pages.at(idx).id];
        if (!sp.date.isEmpty())
            meta.date = sp.date;
        if (!sp.title.isEmpty())
            meta.title = sp.title;
        if (!sp.party.isEmpty())
            meta.party = sp.party;
    }

    m_archivedCleanly = false;
    emit pagesChanged();
    emit documentsChanged();
    emit namingChanged();
    emit subfolderChanged();
    emit documentStateChanged();
}

void Backend::autoSplitWithAi() {
    if (m_busy || m_aiBusy)
        return;
    if (m_pages.isEmpty()) {
        setError(tr("Scan or import at least one page before splitting."));
        return;
    }
    if (m_pages.size() == 1) {
        autoFillWithAi();
        return;
    }

    clearMessages();

    const QList<PageItem> pagesCopy = m_pages;
    QList<int> pageIds;
    pageIds.reserve(pagesCopy.size());
    for (const PageItem &p : pagesCopy)
        pageIds.append(p.id);

    const QString pdfCopy = m_unmodifiedSourcePdf;
    const QString langCopy = m_ocrLanguage;
    const AiConfig cfg{m_aiProvider, m_aiEndpoint, m_aiModel, m_aiApiKey};
    const QHash<QString, QString> cacheSnapshot = m_pageOcrCache;

    startAiWorker(tr("Reading pages in parallel for AI split..."),
                  [this, pagesCopy, pageIds, pdfCopy, langCopy, cfg, cacheSnapshot](int gen) {
        QHash<QString, QString> newCache;
        const QStringList pageTexts = AiNamer::extractPagesTextParallel(pagesCopy, pdfCopy, langCopy,
                                                                        &cacheSnapshot, &newCache);
        const bool anyText = std::any_of(pageTexts.cbegin(), pageTexts.cend(),
                                         [](const QString &t) { return !t.trimmed().isEmpty(); });
        if (!anyText) {
            const QString err = Archiver::findExecutable(QStringLiteral("tesseract")).isEmpty()
                                    ? tr("tesseract was not found to read scanned text.")
                                    : tr("Could not extract readable text from any page to split.");
            QMetaObject::invokeMethod(this, [this, gen, err, newCache]() {
                for (auto it = newCache.cbegin(); it != newCache.cend(); ++it)
                    m_pageOcrCache.insert(it.key(), it.value());
                if (gen != m_aiGeneration.load())
                    return;
                setAiBusyState(false);
                setError(err);
            }, Qt::QueuedConnection);
            return;
        }

        if (gen == m_aiGeneration.load()) {
            QMetaObject::invokeMethod(this, [this, gen]() {
                if (gen == m_aiGeneration.load() && m_aiBusy)
                    setAiBusyState(true, tr("Grouping letters and bills with AI..."));
            }, Qt::QueuedConnection);
        }

        QList<AiDocSplit> splits;
        QString usedProvider, error;
        const bool ok = AiNamer::suggestDocumentSplits(pageTexts, cfg, &splits, &usedProvider, &error);

        QMetaObject::invokeMethod(this, [this, gen, ok, splits, usedProvider, error, pageIds, newCache]() {
            for (auto it = newCache.cbegin(); it != newCache.cend(); ++it)
                m_pageOcrCache.insert(it.key(), it.value());

            if (gen != m_aiGeneration.load())
                return;

            setAiBusyState(false);
            if (!ok) {
                setError(error);
                return;
            }

            if (m_pages.size() != pageIds.size())
                return;
            for (int i = 0; i < pageIds.size(); ++i) {
                if (m_pages.at(i).id != pageIds.at(i))
                    return;
            }

            applyDocumentSplits(splits);
            if (splits.size() > 1)
                setStatus(tr("AI split into %n documents via %1", "", splits.size()).arg(usedProvider));
            else
                setStatus(tr("AI kept all pages as 1 document via %1").arg(usedProvider));
        }, Qt::QueuedConnection);
    });
}

void Backend::removePagesForAnchorIds(const QSet<int> &anchorIds) {
    if (anchorIds.isEmpty() || m_pages.isEmpty())
        return;

    const QList<DocRange> ranges = computeDocumentRanges();
    QList<PageItem> remaining;
    for (const DocRange &r : ranges) {
        if (anchorIds.contains(r.anchorPageId))
            continue;
        for (int i = r.startPage; i <= r.endPage; ++i) {
            PageItem item = m_pages.at(i);
            if (remaining.isEmpty())
                item.startsNewDoc = false;
            remaining.append(item);
        }
    }

    pushUndoSnapshot();
    m_pages = remaining;
    for (int id : anchorIds)
        m_docMeta.remove(id);
    if (!m_pages.isEmpty())
        normalizeDocumentBreaks();

    m_archivedCleanly = false;
    m_unmodifiedSourcePdf.clear();
    if (m_pages.isEmpty() && m_awaitingBackSides) {
        m_awaitingBackSides = false;
        m_duplexFrontCount = 0;
        emit duplexStateChanged();
    }

    syncImageProvider();
    emit pagesChanged();
    emit documentsChanged();
    selectPage(m_pages.isEmpty() ? -1 : 0);
    emit namingChanged();
    emit subfolderChanged();
    emit documentStateChanged();
    emit preOcrChanged();
}

void Backend::recordRecentSender(const QString &senderName) {
    const QString clean = senderName.trimmed();
    if (clean.isEmpty())
        return;
    m_recentSenders.removeAll(clean);
    m_recentSenders.prepend(clean);
    while (m_recentSenders.size() > 12)
        m_recentSenders.removeLast();
    persistSettings();
    emit settingsChanged();
}

void Backend::archiveDocument() {
    if (m_busy)
        return;
    if (m_pages.isEmpty()) {
        setError(tr("Scan or import at least one page before archiving."));
        return;
    }

    clearMessages();

    const QList<DocRange> ranges = computeDocumentRanges();
    const int docIdx = qBound(0, activeDocumentIndex(), ranges.size() - 1);
    const DocRange targetRange = ranges.at(docIdx);
    const DocMeta meta = m_docMeta.value(targetRange.anchorPageId, m_emptyDocMeta);

    ArchiveJobItem job;
    job.anchorPageId = targetRange.anchorPageId;
    job.pages = m_pages.mid(targetRange.startPage, targetRange.endPage - targetRange.startPage + 1);
    job.directSourcePdf = (ranges.size() == 1) ? m_unmodifiedSourcePdf : QString();
    job.destDir = Archiver::joinDestination(m_archiveDestination, effectiveSubfolderForDoc(meta));
    job.filename = Archiver::formatFilename(m_namingTemplate, meta.date, meta.title, meta.party);
    job.sender = meta.party;

    const bool removeAfterArchive = (ranges.size() > 1);
    const bool doOcr = m_ocrEnabled;
    const QString lang = m_ocrLanguage;
    const bool clean = m_ocrClean;
    const QHash<QString, QString> preOcrCache = m_pagePreOcrPdfCache;
    const QString workPath = m_workDir.path();

    m_archiving = true;
    startWorker(tr("Preparing PDF..."),
                [this, job, removeAfterArchive, doOcr, lang, clean, preOcrCache, workPath]() {
        QString error;
        bool authNeeded = false;

        if (!Archiver::ensureDestinationReady(job.destDir, &error, &authNeeded)) {
            QMetaObject::invokeMethod(this, [this, error, authNeeded]() {
                m_archiving = false;
                setBusyState(false);
                setError(error, authNeeded);
                pumpPreOcrQueue();
            }, Qt::QueuedConnection);
            return;
        }

        const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss_zzz"));
        QString uploadPdf;
        bool uploadIsTemp = false;
        QString archivedLocation;
        bool ok = buildJobPdf(
            job, doOcr, lang, clean, preOcrCache, workPath, stamp,
            [this](const QString &stageMsg) {
                QMetaObject::invokeMethod(this, [this, stageMsg]() {
                    setBusyState(true, stageMsg);
                }, Qt::QueuedConnection);
            },
            &uploadPdf, &uploadIsTemp, &error);

        if (ok) {
            QMetaObject::invokeMethod(this, [this]() {
                setBusyState(true, tr("Archiving to destination..."));
            }, Qt::QueuedConnection);

            ok = Archiver::archiveFile(uploadPdf, job.destDir, job.filename,
                                       &archivedLocation, &error, &authNeeded);
            if (uploadIsTemp)
                QFile::remove(uploadPdf);
        }

        QMetaObject::invokeMethod(this, [this, ok, archivedLocation, error, authNeeded, job, removeAfterArchive]() {
            m_archiving = false;
            setBusyState(false);
            if (!ok) {
                setError(error, authNeeded);
                pumpPreOcrQueue();
                return;
            }
            recordRecentSender(job.sender);
            if (removeAfterArchive) {
                removePagesForAnchorIds({job.anchorPageId});
                const int remaining = documentCount();
                setStatus(tr("Archived %1 (%n remaining)", "", remaining)
                              .arg(QFileInfo(archivedLocation).fileName()),
                          archivedLocation);
            } else {
                m_archivedCleanly = true;
                if (m_awaitingBackSides) {
                    m_awaitingBackSides = false;
                    m_duplexFrontCount = 0;
                    emit duplexStateChanged();
                }
                emit documentStateChanged();
                setStatus(tr("Archived to %1").arg(archivedLocation), archivedLocation);
            }
            emit archiveSucceeded(archivedLocation);
            pumpPreOcrQueue();
        }, Qt::QueuedConnection);
    });
}

void Backend::archiveAllDocuments() {
    if (m_busy)
        return;
    if (m_pages.isEmpty()) {
        setError(tr("Scan or import at least one page before archiving."));
        return;
    }

    const QList<DocRange> ranges = computeDocumentRanges();
    if (ranges.size() <= 1) {
        archiveDocument();
        return;
    }

    clearMessages();

    QList<ArchiveJobItem> jobs;
    jobs.reserve(ranges.size());
    for (const DocRange &r : ranges) {
        const DocMeta meta = m_docMeta.value(r.anchorPageId, m_emptyDocMeta);
        ArchiveJobItem job;
        job.anchorPageId = r.anchorPageId;
        job.pages = m_pages.mid(r.startPage, r.endPage - r.startPage + 1);
        job.destDir = Archiver::joinDestination(m_archiveDestination, effectiveSubfolderForDoc(meta));
        job.filename = Archiver::formatFilename(m_namingTemplate, meta.date, meta.title, meta.party);
        job.sender = meta.party;
        jobs.append(job);
    }

    const bool doOcr = m_ocrEnabled;
    const QString lang = m_ocrLanguage;
    const bool clean = m_ocrClean;
    const QHash<QString, QString> preOcrCache = m_pagePreOcrPdfCache;
    const QString workPath = m_workDir.path();

    m_archiving = true;
    startWorker(tr("Preparing %1 documents...").arg(jobs.size()),
                [this, jobs, doOcr, lang, clean, preOcrCache, workPath]() {
        QString error;
        bool authNeeded = false;

        QSet<QString> checkedDestDirs;
        for (const ArchiveJobItem &job : jobs) {
            if (checkedDestDirs.contains(job.destDir))
                continue;
            if (!Archiver::ensureDestinationReady(job.destDir, &error, &authNeeded)) {
                QMetaObject::invokeMethod(this, [this, error, authNeeded]() {
                    m_archiving = false;
                    setBusyState(false);
                    setError(error, authNeeded);
                    pumpPreOcrQueue();
                }, Qt::QueuedConnection);
                return;
            }
            checkedDestDirs.insert(job.destDir);
        }

        QSet<int> succeededAnchorIds;
        QStringList archivedLocations;
        QStringList succeededSenders;
        int failedDocNumber = 0;

        for (int i = 0; i < jobs.size(); ++i) {
            const ArchiveJobItem &job = jobs.at(i);
            const int docNum = i + 1;
            const int totalDocs = jobs.size();

            QMetaObject::invokeMethod(this, [this, docNum, totalDocs]() {
                setBusyState(true, tr("Document %1/%2: Preparing PDF...").arg(docNum).arg(totalDocs));
            }, Qt::QueuedConnection);

            const QString stamp = QStringLiteral("%1_%2")
                                      .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss_zzz")))
                                      .arg(i);
            QString uploadPdf;
            bool uploadIsTemp = false;
            if (!buildJobPdf(
                    job, doOcr, lang, clean, preOcrCache, workPath, stamp,
                    [this, docNum, totalDocs](const QString &stageMsg) {
                        QMetaObject::invokeMethod(this, [this, docNum, totalDocs, stageMsg]() {
                            setBusyState(true, tr("Document %1/%2: %3").arg(docNum).arg(totalDocs).arg(stageMsg));
                        }, Qt::QueuedConnection);
                    },
                    &uploadPdf, &uploadIsTemp, &error)) {
                failedDocNumber = docNum;
                break;
            }

            QMetaObject::invokeMethod(this, [this, docNum, totalDocs]() {
                setBusyState(true, tr("Document %1/%2: Archiving...").arg(docNum).arg(totalDocs));
            }, Qt::QueuedConnection);

            QString archivedLocation;
            const bool ok = Archiver::archiveFile(uploadPdf, job.destDir, job.filename,
                                                  &archivedLocation, &error, &authNeeded);
            if (uploadIsTemp)
                QFile::remove(uploadPdf);

            if (!ok) {
                failedDocNumber = docNum;
                break;
            }
            succeededAnchorIds.insert(job.anchorPageId);
            archivedLocations.append(archivedLocation);
            succeededSenders.append(job.sender);
        }

        const int totalCount = jobs.size();
        QMetaObject::invokeMethod(this, [this, totalCount, failedDocNumber, error, authNeeded,
                                         succeededAnchorIds, archivedLocations, succeededSenders]() {
            m_archiving = false;
            setBusyState(false);
            for (const QString &s : succeededSenders)
                recordRecentSender(s);

            if (failedDocNumber > 0) {
                if (!succeededAnchorIds.isEmpty())
                    removePagesForAnchorIds(succeededAnchorIds);
                const QString msg = succeededAnchorIds.isEmpty()
                                        ? error
                                        : tr("Archived %1/%2 PDFs, stopped on document %3: %4")
                                              .arg(succeededAnchorIds.size())
                                              .arg(totalCount)
                                              .arg(failedDocNumber)
                                              .arg(error);
                setError(msg, authNeeded);
                pumpPreOcrQueue();
                return;
            }

            m_archivedCleanly = true;
            if (m_awaitingBackSides) {
                m_awaitingBackSides = false;
                m_duplexFrontCount = 0;
                emit duplexStateChanged();
            }
            emit documentStateChanged();

            const QString lastLoc = archivedLocations.last();
            const QString folderLoc = Archiver::isSmbDestination(lastLoc)
                                          ? lastLoc.left(lastLoc.lastIndexOf(QLatin1Char('/')))
                                          : QFileInfo(lastLoc).absolutePath();
            setStatus(tr("Archived %n PDFs to %1", "", archivedLocations.size())
                          .arg(Archiver::displayDestination(folderLoc)),
                      lastLoc);
            emit archiveSucceeded(lastLoc);
            pumpPreOcrQueue();
        }, Qt::QueuedConnection);
    });
}

void Backend::openLastArchived() {
    if (m_lastArchivedLocation.isEmpty())
        return;
    QString folder = m_lastArchivedLocation;
    if (!Archiver::isSmbDestination(folder)) {
        folder = QFileInfo(folder).absolutePath();
    } else {
        const int slash = folder.lastIndexOf(QLatin1Char('/'));
        if (slash > 6)
            folder = folder.left(slash);
    }
    QString error;
    if (!Archiver::openLocation(folder, &error))
        setError(error);
}

void Backend::startWorker(const QString &message, std::function<void()> work) {
    if (m_workerThread) {
        QPointer<QThread> previous = m_workerThread;
        m_workerThread = nullptr;
        if (previous)
            previous->wait();
    }
    setBusyState(true, message);
    QThread *thread = QThread::create(std::move(work));
    m_workerThread = thread;
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    connect(thread, &QThread::finished, this, [this, thread]() {
        if (m_workerThread == thread)
            m_workerThread = nullptr;
    });
    thread->start();
}

void Backend::setBusyState(bool busy, const QString &message) {
    m_busy = busy;
    m_busyMessage = message;
    emit busyChanged();
}

void Backend::setAiBusyState(bool busy, const QString &message) {
    m_aiBusy = busy;
    m_aiBusyMessage = message;
    emit aiBusyChanged();
}

void Backend::setError(const QString &message, bool authNeeded) {
    m_errorMessage = message;
    m_smbAuthNeeded = authNeeded;
    if (!message.isEmpty())
        m_statusMessage.clear();
    emit statusChanged();
}

void Backend::setStatus(const QString &message, const QString &archivedLocation) {
    m_errorMessage.clear();
    m_smbAuthNeeded = false;
    m_statusMessage = message;
    if (!archivedLocation.isEmpty())
        m_lastArchivedLocation = archivedLocation;
    emit statusChanged();
}

void Backend::clearMessages() {
    m_errorMessage.clear();
    m_smbAuthNeeded = false;
    m_statusMessage.clear();
    emit statusChanged();
}
