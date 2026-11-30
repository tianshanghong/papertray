#include "backend.h"
#include "portalfilepicker.h"

#include <QClipboard>
#include <QDate>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaObject>
#include <QMimeData>
#include <QMutexLocker>
#include <QProcess>
#include <QStandardPaths>
#include <QTransform>
#include <QUrl>
#include <QUrlQuery>

#include <algorithm>

namespace {

constexpr int kMaxAnalyzeWorkers = 2;
constexpr int kMaxPreviewOcrWorkers = 3;
constexpr int kMaxPreOcrWorkers = 2;

QString normalizeCleanModeValue(const QString &mode) {
    const QString m = mode.trimmed().toLower();
    if (m == QStringLiteral("off") || m == QStringLiteral("none") || m == QStringLiteral("false"))
        return QStringLiteral("off");
    if (m == QStringLiteral("final") || m == QStringLiteral("clean-final"))
        return QStringLiteral("final");
    return QStringLiteral("ocr");
}

template <typename ProgressFn>
bool buildJobPdf(const QList<PageItem> &pages, const QString &directSourcePdf,
                 bool doOcr, const OcrOptions &baseOcrOpts,
                 const QHash<QString, QString> &preOcrCache, const QString &workPath,
                 const QString &fileTag, ProgressFn &&reportProgress,
                 QString *outPdfPath, bool *outIsOwnedTemp, QString *errorOut) {
    const bool hasVisualEdits = std::any_of(pages.cbegin(), pages.cend(), [](const PageItem &p) {
        return ((p.rotation % 360) + 360) % 360 != 0 ||
               std::abs(PageEnhancer::clampFineAngle(p.fineAngle)) >= 0.05 ||
               PageEnhancer::normalizeEnhanceMode(p.enhanceMode) != QStringLiteral("none");
    });

    if (!doOcr) {
        if (!hasVisualEdits && !directSourcePdf.isEmpty() && QFileInfo::exists(directSourcePdf)) {
            *outPdfPath = directSourcePdf;
            *outIsOwnedTemp = false;
            return true;
        }
        const QString rawPdf = workPath + QStringLiteral("/assembled_%1.pdf").arg(fileTag);
        if (!Archiver::assemblePdf(pages, rawPdf, errorOut))
            return false;
        *outPdfPath = rawPdf;
        *outIsOwnedTemp = true;
        return true;
    }

    QStringList pageOcrPdfs;
    QList<int> missingIndices;
    pageOcrPdfs.reserve(pages.size());
    for (int i = 0; i < pages.size(); ++i) {
        OcrOptions pageOpts = baseOcrOpts;
        pageOpts.deskew = baseOcrOpts.deskew && (std::abs(PageEnhancer::clampFineAngle(pages.at(i).fineAngle)) < 0.05);
        const QString key = Backend::preOcrCacheKey(pages.at(i), pageOpts);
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

    if (missingIndices.size() < pages.size()) {
        QStringList ownedSinglePdfs;
        for (int idx : missingIndices) {
            reportProgress(QObject::tr("Running OCR..."));
            const PageItem &pg = pages.at(idx);
            const QString pRaw = workPath + QStringLiteral("/part_raw_%1_%2.pdf").arg(fileTag).arg(idx);
            const QString pOcr = workPath + QStringLiteral("/part_ocr_%1_%2.pdf").arg(fileTag).arg(idx);
            if (!Archiver::assemblePdf({pg}, pRaw, errorOut)) {
                for (const QString &tmp : ownedSinglePdfs)
                    QFile::remove(tmp);
                return false;
            }
            OcrOptions pageOpts = baseOcrOpts;
            pageOpts.deskew = baseOcrOpts.deskew && (std::abs(PageEnhancer::clampFineAngle(pg.fineAngle)) < 0.05);
            pageOpts.jobs = 0;
            const bool ocrOk = Archiver::runOcr(pRaw, pOcr, pageOpts, errorOut);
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
    if (!hasVisualEdits && !directSourcePdf.isEmpty() && QFileInfo::exists(directSourcePdf)) {
        srcPdf = directSourcePdf;
    } else {
        srcPdf = workPath + QStringLiteral("/assembled_%1.pdf").arg(fileTag);
        if (!Archiver::assemblePdf(pages, srcPdf, errorOut))
            return false;
        deleteSrc = true;
    }

    reportProgress(QObject::tr("Running OCR..."));
    const QString ocrPdf = workPath + QStringLiteral("/ocr_%1.pdf").arg(fileTag);
    OcrOptions docOpts = baseOcrOpts;
    const bool anyFineAngle = std::any_of(pages.cbegin(), pages.cend(), [](const PageItem &p) {
        return std::abs(PageEnhancer::clampFineAngle(p.fineAngle)) >= 0.05;
    });
    docOpts.deskew = baseOcrOpts.deskew && !anyFineAngle;
    docOpts.jobs = 0;
    const bool ocrOk = Archiver::runOcr(srcPdf, ocrPdf, docOpts, errorOut);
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
    const double fineAngle = query.queryItemValue(QStringLiteral("angle")).toDouble();
    const QString enhanceMode = query.queryItemValue(QStringLiteral("enh"));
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

    img = PageEnhancer::applyEnhancements(img, rotation, fineAngle, enhanceMode);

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
      m_customConfigDir(!configDirectory.isEmpty()),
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
    connect(m_picker, &FilePicker::saveFilePicked, this, [this](const QString &path) {
        if (m_pickerPurpose == PickerPurpose::SavePdfAs)
            saveDocumentPdfToPath(path);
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
                    item.enhanceMode = PageEnhancer::normalizeEnhanceMode(m_defaultEnhanceMode);
                    m_pages.append(item);
                    added.append(item);
                }
                for (const PageItem &item : added)
                    enqueueAnalysisOrBackgroundForPage(item, false);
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
            if (m_skipBlankPages)
                removeBlankPagesInternal(false);
            else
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
                        item.enhanceMode = PageEnhancer::normalizeEnhanceMode(m_defaultEnhanceMode);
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
                    const QString defEnh = PageEnhancer::normalizeEnhanceMode(m_defaultEnhanceMode);
                    if (defEnh != QStringLiteral("none")) {
                        for (int i = prevSize; i < m_pages.size(); ++i)
                            m_pages[i].enhanceMode = defEnh;
                        ++m_revision;
                        emit pagesChanged();
                        emit selectedPageChanged();
                    }
                }
                for (int i = prevSize; i < m_pages.size(); ++i)
                    enqueueAnalysisOrBackgroundForPage(m_pages.at(i), m_skipBlankPages);
            }
            if (duplexFronts) {
                m_awaitingBackSides = true;
                m_duplexFrontCount = m_pages.size();
                emit duplexStateChanged();
                setStatus(tr("Scanned %n front pages. Flip the stack and load it into the feeder for back sides.",
                             "", qMax(paths.size(), streamedCount)));
            } else {
                const int kept = qMax(paths.size(), streamedCount) - m_streamedSkippedBlanks;
                if (m_streamedSkippedBlanks > 0) {
                    setStatus(tr("Scanned %n pages.", "", qMax(0, kept)) + QStringLiteral(" ") +
                              tr("(%n blank skipped)", "", m_streamedSkippedBlanks));
                } else {
                    setStatus(tr("Scanned %n pages.", "", qMax(paths.size(), streamedCount)));
                }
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
    if (!m_lastCopiedClipboardPdf.isEmpty() && QFileInfo::exists(m_lastCopiedClipboardPdf) &&
        qEnvironmentVariable("QT_QPA_PLATFORM") != QStringLiteral("offscreen")) {
        if (QClipboard *cb = QGuiApplication::clipboard()) {
            if (cb->ownsClipboard()) {
                const QString wlCopy = Archiver::findExecutable(QStringLiteral("wl-copy"));
                if (!wlCopy.isEmpty()) {
                    QProcess proc;
                    proc.setStandardOutputFile(QProcess::nullDevice());
                    proc.setStandardErrorFile(QProcess::nullDevice());
                    proc.start(wlCopy, {QStringLiteral("--type"), QStringLiteral("text/uri-list")});
                    if (proc.waitForStarted(300)) {
                        const QByteArray payload = QUrl::fromLocalFile(m_lastCopiedClipboardPdf).toEncoded() + "\r\n";
                        proc.write(payload);
                        proc.closeWriteChannel();
                        proc.waitForFinished(300);
                    }
                }
            }
        }
    }

    m_shuttingDown.store(true);
    ++m_aiGeneration;
    ++m_workspaceGeneration;
    m_analyzeQueue.clear();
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
    m_autoDeskew = true;
    m_defaultEnhanceMode = QStringLiteral("none");
    m_skipBlankPages = false;
    m_ocrEnabled = true;
    m_ocrLanguage = Archiver::detectDefaultOcrLang();
    m_ocrClean = true;
    m_ocrAutoRotate = true;
    m_ocrDeskew = true;
    m_ocrCleanMode = QStringLiteral("ocr");
    m_ocrOptimize = 1;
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
        if (obj.contains(QStringLiteral("autoDeskew")))
            m_autoDeskew = obj.value(QStringLiteral("autoDeskew")).toBool(true);
        if (obj.contains(QStringLiteral("defaultEnhanceMode")))
            m_defaultEnhanceMode = PageEnhancer::normalizeEnhanceMode(obj.value(QStringLiteral("defaultEnhanceMode")).toString());
        if (obj.contains(QStringLiteral("skipBlankPages")))
            m_skipBlankPages = obj.value(QStringLiteral("skipBlankPages")).toBool(false);
        if (obj.contains(QStringLiteral("ocrEnabled")))
            m_ocrEnabled = obj.value(QStringLiteral("ocrEnabled")).toBool(true);
        if (obj.contains(QStringLiteral("ocrLanguage")) && !obj.value(QStringLiteral("ocrLanguage")).toString().trimmed().isEmpty())
            m_ocrLanguage = obj.value(QStringLiteral("ocrLanguage")).toString().trimmed();
        if (obj.contains(QStringLiteral("ocrAutoRotate")))
            m_ocrAutoRotate = obj.value(QStringLiteral("ocrAutoRotate")).toBool(true);
        if (obj.contains(QStringLiteral("ocrDeskew")))
            m_ocrDeskew = obj.value(QStringLiteral("ocrDeskew")).toBool(true);
        if (obj.contains(QStringLiteral("ocrCleanMode"))) {
            m_ocrCleanMode = normalizeCleanModeValue(obj.value(QStringLiteral("ocrCleanMode")).toString());
            m_ocrClean = (m_ocrCleanMode != QStringLiteral("off"));
        } else if (obj.contains(QStringLiteral("ocrClean"))) {
            m_ocrClean = obj.value(QStringLiteral("ocrClean")).toBool(true);
            m_ocrCleanMode = m_ocrClean ? QStringLiteral("ocr") : QStringLiteral("off");
        }
        if (obj.contains(QStringLiteral("ocrOptimize")))
            m_ocrOptimize = qBound(0, obj.value(QStringLiteral("ocrOptimize")).toInt(1), 3);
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
    obj.insert(QStringLiteral("autoDeskew"), m_autoDeskew);
    obj.insert(QStringLiteral("defaultEnhanceMode"), m_defaultEnhanceMode);
    obj.insert(QStringLiteral("skipBlankPages"), m_skipBlankPages);
    obj.insert(QStringLiteral("ocrEnabled"), m_ocrEnabled);
    obj.insert(QStringLiteral("ocrLanguage"), m_ocrLanguage);
    obj.insert(QStringLiteral("ocrClean"), m_ocrClean);
    obj.insert(QStringLiteral("ocrAutoRotate"), m_ocrAutoRotate);
    obj.insert(QStringLiteral("ocrDeskew"), m_ocrDeskew);
    obj.insert(QStringLiteral("ocrCleanMode"), m_ocrCleanMode);
    obj.insert(QStringLiteral("ocrOptimize"), m_ocrOptimize);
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
    m_streamedSkippedBlanks = 0;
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
    m_streamedSkippedBlanks = 0;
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
            const OcrOptions opts = buildOcrOptionsForPage(p, 1);
            const QString key = preOcrCacheKey(p, opts);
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
        const double angle = PageEnhancer::clampFineAngle(item.fineAngle);
        const QString enh = PageEnhancer::normalizeEnhanceMode(item.enhanceMode);
        QVariantMap map;
        map.insert(QStringLiteral("id"), item.id);
        map.insert(QStringLiteral("pageNumber"), i + 1);
        map.insert(QStringLiteral("rotation"), item.rotation);
        map.insert(QStringLiteral("fineAngle"), angle);
        map.insert(QStringLiteral("enhanceMode"), enh);
        map.insert(QStringLiteral("dpi"), item.dpi);
        map.insert(QStringLiteral("startsNewDoc"), i > 0 && item.startsNewDoc);
        map.insert(QStringLiteral("docIndex"), r.docIndex);
        map.insert(QStringLiteral("docNumber"), r.docIndex + 1);
        map.insert(QStringLiteral("pageInDoc"), i - r.startPage + 1);
        map.insert(QStringLiteral("thumbUrl"),
                   QStringLiteral("image://page/%1?rot=%2&angle=%3&enh=%4&thumb=1&v=%5")
                       .arg(item.id)
                       .arg(item.rotation)
                       .arg(QString::number(angle, 'f', 1))
                       .arg(enh)
                       .arg(m_revision));
        map.insert(QStringLiteral("imageUrl"),
                   QStringLiteral("image://page/%1?rot=%2&angle=%3&enh=%4&thumb=0&v=%5")
                       .arg(item.id)
                       .arg(item.rotation)
                       .arg(QString::number(angle, 'f', 1))
                       .arg(enh)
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
    const double angle = PageEnhancer::clampFineAngle(item.fineAngle);
    const QString enh = PageEnhancer::normalizeEnhanceMode(item.enhanceMode);
    return QStringLiteral("image://page/%1?rot=%2&angle=%3&enh=%4&thumb=0&v=%5")
        .arg(item.id)
        .arg(item.rotation)
        .arg(QString::number(angle, 'f', 1))
        .arg(enh)
        .arg(m_revision);
}

int Backend::selectedPageRotation() const {
    if (m_selectedPageIndex < 0 || m_selectedPageIndex >= m_pages.size())
        return 0;
    return m_pages.at(m_selectedPageIndex).rotation;
}

double Backend::selectedPageFineAngle() const {
    if (m_selectedPageIndex < 0 || m_selectedPageIndex >= m_pages.size())
        return 0.0;
    return PageEnhancer::clampFineAngle(m_pages.at(m_selectedPageIndex).fineAngle);
}

QString Backend::selectedPageEnhanceMode() const {
    if (m_selectedPageIndex < 0 || m_selectedPageIndex >= m_pages.size())
        return QStringLiteral("none");
    return PageEnhancer::normalizeEnhanceMode(m_pages.at(m_selectedPageIndex).enhanceMode);
}

bool Backend::selectedPageHasEnhancement() const {
    return std::abs(selectedPageFineAngle()) >= 0.05 ||
           selectedPageEnhanceMode() != QStringLiteral("none");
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

void Backend::setPageFineAngle(int index, double degrees) {
    if (index < 0 || index >= m_pages.size())
        return;
    const double clamped = PageEnhancer::clampFineAngle(degrees);
    if (std::abs(m_pages.at(index).fineAngle - clamped) < 0.05)
        return;
    pushUndoSnapshot();
    m_pages[index].fineAngle = clamped;
    ++m_revision;
    m_archivedCleanly = false;
    m_unmodifiedSourcePdf.clear();
    syncImageProvider();
    emit pagesChanged();
    if (index == m_selectedPageIndex)
        emit selectedPageChanged();
    emit documentStateChanged();
    emit preOcrChanged();
    if (m_pipelineArmed)
        enqueueBackgroundWorkForPage(m_pages.at(index));
}

void Backend::nudgePageFineAngle(int index, double deltaDegrees) {
    if (index < 0 || index >= m_pages.size())
        return;
    setPageFineAngle(index, m_pages.at(index).fineAngle + deltaDegrees);
}

void Backend::setPageEnhanceMode(int index, const QString &mode) {
    if (index < 0 || index >= m_pages.size())
        return;
    const QString norm = PageEnhancer::normalizeEnhanceMode(mode);
    if (PageEnhancer::normalizeEnhanceMode(m_pages.at(index).enhanceMode) == norm)
        return;
    pushUndoSnapshot();
    m_pages[index].enhanceMode = norm;
    ++m_revision;
    m_archivedCleanly = false;
    m_unmodifiedSourcePdf.clear();
    syncImageProvider();
    emit pagesChanged();
    if (index == m_selectedPageIndex)
        emit selectedPageChanged();
    emit documentStateChanged();
    emit preOcrChanged();
    if (m_pipelineArmed)
        enqueueBackgroundWorkForPage(m_pages.at(index));
}

void Backend::applyEnhanceModeToAll(const QString &mode) {
    if (m_pages.isEmpty())
        return;
    const QString norm = PageEnhancer::normalizeEnhanceMode(mode);
    bool anyChanged = false;
    for (const PageItem &p : m_pages) {
        if (PageEnhancer::normalizeEnhanceMode(p.enhanceMode) != norm) {
            anyChanged = true;
            break;
        }
    }
    if (!anyChanged)
        return;

    pushUndoSnapshot();
    for (PageItem &p : m_pages)
        p.enhanceMode = norm;
    ++m_revision;
    m_archivedCleanly = false;
    m_unmodifiedSourcePdf.clear();
    syncImageProvider();
    emit pagesChanged();
    emit selectedPageChanged();
    emit documentStateChanged();
    emit preOcrChanged();
    if (m_pipelineArmed)
        enqueueBackgroundWorkForAllPages();
    setStatus(tr("Applied enhancement to all pages."));
}

void Backend::resetPageEnhancements(int index) {
    if (index < 0 || index >= m_pages.size())
        return;
    const bool hasAngle = std::abs(m_pages.at(index).fineAngle) >= 0.05;
    const bool hasMode = PageEnhancer::normalizeEnhanceMode(m_pages.at(index).enhanceMode) != QStringLiteral("none");
    if (!hasAngle && !hasMode)
        return;
    pushUndoSnapshot();
    m_pages[index].fineAngle = 0.0;
    m_pages[index].enhanceMode = QStringLiteral("none");
    ++m_revision;
    m_archivedCleanly = false;
    m_unmodifiedSourcePdf.clear();
    syncImageProvider();
    emit pagesChanged();
    if (index == m_selectedPageIndex)
        emit selectedPageChanged();
    emit documentStateChanged();
    emit preOcrChanged();
    if (m_pipelineArmed)
        enqueueBackgroundWorkForPage(m_pages.at(index));
}

void Backend::autoDeskewPage(int index) {
    if (m_busy || index < 0 || index >= m_pages.size())
        return;
    clearMessages();
    const PageItem target = m_pages.at(index);
    const int pageNumber = index + 1;

    startWorker(tr("Detecting skew..."), [this, target, pageNumber]() {
        const PageAnalysisResult res = PageEnhancer::analyzePageFile(target.imagePath, target.rotation, true, false);
        const double detected = PageEnhancer::clampFineAngle(res.skewAngle);

        QMetaObject::invokeMethod(this, [this, targetId = target.id, pageNumber, detected]() {
            setBusyState(false);
            int curIdx = -1;
            for (int i = 0; i < m_pages.size(); ++i) {
                if (m_pages.at(i).id == targetId) {
                    curIdx = i;
                    break;
                }
            }
            if (curIdx < 0)
                return;
            if (std::abs(detected) < 0.05) {
                if (std::abs(m_pages.at(curIdx).fineAngle) >= 0.05) {
                    setPageFineAngle(curIdx, 0.0);
                    setStatus(tr("Reset tilt on page %1.").arg(pageNumber));
                } else {
                    setStatus(tr("Page %1 is already straight.").arg(pageNumber));
                }
                return;
            }
            setPageFineAngle(curIdx, detected);
            setStatus(tr("Straightened page %1 (%2°).")
                          .arg(pageNumber)
                          .arg(detected > 0.0 ? QStringLiteral("+%1").arg(detected, 0, 'f', 1)
                                              : QString::number(detected, 'f', 1)));
        }, Qt::QueuedConnection);
    });
}

void Backend::autoDeskewAllPages() {
    if (m_busy || m_pages.isEmpty())
        return;
    clearMessages();
    const QList<PageItem> snapshot = m_pages;

    startWorker(tr("Auto-deskewing pages..."), [this, snapshot]() {
        QHash<int, double> angles;
        for (const PageItem &p : snapshot) {
            const PageAnalysisResult res = PageEnhancer::analyzePageFile(p.imagePath, p.rotation, true, false);
            angles.insert(p.id, PageEnhancer::clampFineAngle(res.skewAngle));
        }

        QMetaObject::invokeMethod(this, [this, angles]() {
            setBusyState(false);
            QList<int> changedIndices;
            for (int i = 0; i < m_pages.size(); ++i) {
                const int id = m_pages.at(i).id;
                if (!angles.contains(id))
                    continue;
                const double detected = angles.value(id);
                if (std::abs(m_pages.at(i).fineAngle - detected) >= 0.05)
                    changedIndices.append(i);
            }
            if (changedIndices.isEmpty()) {
                setStatus(tr("All pages are already straight."));
                return;
            }
            pushUndoSnapshot();
            for (int idx : changedIndices)
                m_pages[idx].fineAngle = angles.value(m_pages.at(idx).id);
            ++m_revision;
            m_archivedCleanly = false;
            m_unmodifiedSourcePdf.clear();
            syncImageProvider();
            emit pagesChanged();
            emit selectedPageChanged();
            emit documentStateChanged();
            emit preOcrChanged();
            if (m_pipelineArmed) {
                for (int idx : changedIndices)
                    enqueueBackgroundWorkForPage(m_pages.at(idx));
            }
            setStatus(tr("Straightened %n pages.", "", changedIndices.size()));
        }, Qt::QueuedConnection);
    });
}

void Backend::removeBlankPages() {
    if (m_busy || m_pages.isEmpty())
        return;
    clearMessages();
    removeBlankPagesInternal(true);
}

void Backend::removeBlankPagesInternal(bool showStatusIfNone) {
    if (m_pages.isEmpty())
        return;
    const QList<PageItem> snapshot = m_pages;

    startWorker(tr("Checking for blank pages..."), [this, snapshot, showStatusIfNone]() {
        QSet<int> blankIds;
        for (const PageItem &p : snapshot) {
            const PageAnalysisResult res = PageEnhancer::analyzePageFile(p.imagePath, p.rotation, false, true);
            if (res.isBlank)
                blankIds.insert(p.id);
        }

        QMetaObject::invokeMethod(this, [this, blankIds, showStatusIfNone]() {
            setBusyState(false);
            QList<int> indicesToRemove;
            for (int i = 0; i < m_pages.size(); ++i) {
                if (blankIds.contains(m_pages.at(i).id))
                    indicesToRemove.append(i);
            }
            if (indicesToRemove.isEmpty()) {
                if (showStatusIfNone)
                    setStatus(tr("No blank pages detected."));
                else
                    scheduleBackgroundAiPrefetch();
                return;
            }

            pushUndoSnapshot();
            for (int i = indicesToRemove.size() - 1; i >= 0; --i)
                removePageAtIndexInternal(indicesToRemove.at(i));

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
            selectPage(m_pages.isEmpty() ? -1 : qBound(0, m_selectedPageIndex, m_pages.size() - 1));
            emit namingChanged();
            emit subfolderChanged();
            emit documentStateChanged();
            emit preOcrChanged();
            setStatus(tr("Removed %n blank pages.", "", indicesToRemove.size()));
            if (!showStatusIfNone)
                scheduleBackgroundAiPrefetch();
        }, Qt::QueuedConnection);
    });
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

void Backend::removePageAtIndexInternal(int index) {
    if (index < 0 || index >= m_pages.size())
        return;
    const PageItem removed = m_pages.at(index);
    const bool wasAnchor = (index == 0 || removed.startsNewDoc);
    if (wasAnchor && index + 1 < m_pages.size() && !m_pages.at(index + 1).startsNewDoc) {
        if (m_docMeta.contains(removed.id))
            m_docMeta.insert(m_pages[index + 1].id, m_docMeta.value(removed.id));
        if (index > 0)
            m_pages[index + 1].startsNewDoc = true;
    }
    m_pages.removeAt(index);
}

void Backend::deletePage(int index) {
    if (index < 0 || index >= m_pages.size())
        return;
    pushUndoSnapshot();
    removePageAtIndexInternal(index);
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
    m_analyzeQueue.clear();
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
    m_ocrCleanMode = ocrClean ? QStringLiteral("ocr") : QStringLiteral("off");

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

void Backend::saveAllSettings(const QVariantMap &settings) {
    const QString trimmedDest = settings.value(QStringLiteral("archiveDestination")).toString().trimmed();
    m_archiveDestination = trimmedDest.isEmpty() ? defaultArchivePath() : trimmedDest;
    m_defaultSubfolder = settings.value(QStringLiteral("defaultSubfolder")).toString().trimmed();
    m_selectedSubfolder = m_defaultSubfolder;
    const QString tmpl = settings.value(QStringLiteral("namingTemplate")).toString().trimmed();
    m_namingTemplate = tmpl.isEmpty() ? QStringLiteral("{date}_{subject}_{sender}") : tmpl;

    if (settings.contains(QStringLiteral("autoDeskew")))
        m_autoDeskew = settings.value(QStringLiteral("autoDeskew")).toBool();
    if (settings.contains(QStringLiteral("defaultEnhanceMode")))
        m_defaultEnhanceMode = PageEnhancer::normalizeEnhanceMode(settings.value(QStringLiteral("defaultEnhanceMode")).toString());
    if (settings.contains(QStringLiteral("skipBlankPages")))
        m_skipBlankPages = settings.value(QStringLiteral("skipBlankPages")).toBool();

    if (settings.contains(QStringLiteral("ocrEnabled")))
        m_ocrEnabled = settings.value(QStringLiteral("ocrEnabled")).toBool();
    if (settings.contains(QStringLiteral("ocrLanguage"))) {
        const QString lang = settings.value(QStringLiteral("ocrLanguage")).toString().trimmed();
        m_ocrLanguage = lang.isEmpty() ? Archiver::detectDefaultOcrLang() : lang;
    }
    if (settings.contains(QStringLiteral("ocrAutoRotate")))
        m_ocrAutoRotate = settings.value(QStringLiteral("ocrAutoRotate")).toBool();
    if (settings.contains(QStringLiteral("ocrDeskew")))
        m_ocrDeskew = settings.value(QStringLiteral("ocrDeskew")).toBool();
    if (settings.contains(QStringLiteral("ocrCleanMode"))) {
        m_ocrCleanMode = normalizeCleanModeValue(settings.value(QStringLiteral("ocrCleanMode")).toString());
        m_ocrClean = (m_ocrCleanMode != QStringLiteral("off"));
    } else if (settings.contains(QStringLiteral("ocrClean"))) {
        m_ocrClean = settings.value(QStringLiteral("ocrClean")).toBool();
        m_ocrCleanMode = m_ocrClean ? QStringLiteral("ocr") : QStringLiteral("off");
    }
    if (settings.contains(QStringLiteral("ocrOptimize"))) {
        bool ok = false;
        const int lvl = settings.value(QStringLiteral("ocrOptimize")).toInt(&ok);
        if (ok)
            m_ocrOptimize = qBound(0, lvl, 3);
    }

    const QString provider = settings.value(QStringLiteral("aiProvider")).toString().trimmed();
    if (!provider.isEmpty()) {
        m_aiProvider = provider;
        m_aiEndpoint = settings.value(QStringLiteral("aiEndpoint")).toString().trimmed();
        m_aiModel = settings.value(QStringLiteral("aiModel")).toString().trimmed();
        m_aiApiKey = settings.value(QStringLiteral("aiApiKey")).toString().trimmed();
    }
    if (settings.contains(QStringLiteral("aiAutoFillOnScan")))
        m_aiAutoFillOnScan = settings.value(QStringLiteral("aiAutoFillOnScan")).toBool();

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

OcrOptions Backend::buildOcrOptionsForPage(const PageItem &page, int jobs) const {
    OcrOptions opts;
    opts.language = m_ocrLanguage.trimmed().isEmpty() ? Archiver::detectDefaultOcrLang() : m_ocrLanguage.trimmed();
    opts.autoRotate = m_ocrAutoRotate;
    opts.deskew = m_ocrDeskew && (std::abs(PageEnhancer::clampFineAngle(page.fineAngle)) < 0.05);
    opts.cleanMode = normalizeCleanModeValue(m_ocrCleanMode);
    opts.optimizeLevel = qBound(0, m_ocrOptimize, 3);
    opts.jobs = jobs;
    return opts;
}

OcrOptions Backend::buildOcrOptionsForPages(const QList<PageItem> &pages, int jobs) const {
    OcrOptions opts;
    opts.language = m_ocrLanguage.trimmed().isEmpty() ? Archiver::detectDefaultOcrLang() : m_ocrLanguage.trimmed();
    opts.autoRotate = m_ocrAutoRotate;
    const bool anyFineAngle = std::any_of(pages.cbegin(), pages.cend(), [](const PageItem &p) {
        return std::abs(PageEnhancer::clampFineAngle(p.fineAngle)) >= 0.05;
    });
    opts.deskew = m_ocrDeskew && !anyFineAngle;
    opts.cleanMode = normalizeCleanModeValue(m_ocrCleanMode);
    opts.optimizeLevel = qBound(0, m_ocrOptimize, 3);
    opts.jobs = jobs;
    return opts;
}

QString Backend::preOcrCacheKey(const PageItem &page, const OcrOptions &opts) {
    const QString lang = opts.language.trimmed().isEmpty() ? QStringLiteral("default") : opts.language.trimmed();
    const int angleTenths = qRound(PageEnhancer::clampFineAngle(page.fineAngle) * 10.0);
    const QString enh = PageEnhancer::normalizeEnhanceMode(page.enhanceMode);
    const QString clean = normalizeCleanModeValue(opts.cleanMode);
    return QStringLiteral("%1:%2:%3:%4:%5:%6:%7:%8:%9")
        .arg(page.id)
        .arg(page.rotation)
        .arg(angleTenths)
        .arg(enh, lang)
        .arg(opts.autoRotate ? 1 : 0)
        .arg(opts.deskew ? 1 : 0)
        .arg(clean)
        .arg(qBound(0, opts.optimizeLevel, 3));
}

QString Backend::preOcrCacheKey(const PageItem &page, const QString &ocrLang, bool ocrClean) {
    OcrOptions opts;
    opts.language = ocrLang;
    opts.autoRotate = true;
    opts.deskew = std::abs(PageEnhancer::clampFineAngle(page.fineAngle)) < 0.05;
    opts.cleanMode = ocrClean ? QStringLiteral("ocr") : QStringLiteral("off");
    opts.optimizeLevel = 1;
    return preOcrCacheKey(page, opts);
}

int Backend::preOcrReadyCount() const {
    if (!m_ocrEnabled || m_pages.isEmpty())
        return 0;
    int ready = 0;
    for (const PageItem &p : m_pages) {
        const OcrOptions opts = buildOcrOptionsForPage(p, 1);
        const QString key = preOcrCacheKey(p, opts);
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
    item.enhanceMode = PageEnhancer::normalizeEnhanceMode(m_defaultEnhanceMode);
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

    if (enqueueBackground) {
        const bool checkBlank = m_skipBlankPages && !m_scanningDuplexFronts &&
                                m_pendingBackFrontCount <= 0 && !m_awaitingBackSides;
        enqueueAnalysisOrBackgroundForPage(item, checkBlank);
    }
}

void Backend::enqueueAnalysisOrBackgroundForPage(const PageItem &page, bool checkBlank) {
    if (m_shuttingDown.load())
        return;
    if (!m_autoDeskew && !checkBlank) {
        enqueueBackgroundWorkForPage(page);
        return;
    }
    const bool alreadyQueued = std::any_of(m_analyzeQueue.cbegin(), m_analyzeQueue.cend(),
                                           [&](const AnalyzeTask &t) { return t.page.id == page.id; });
    if (m_analyzeInFlight.contains(page.id) || alreadyQueued)
        return;

    m_analyzeQueue.append(AnalyzeTask{page, m_autoDeskew, checkBlank});
    pumpAnalyzeQueue();
}

void Backend::pumpAnalyzeQueue() {
    if (m_shuttingDown.load())
        return;

    while (m_analyzeRunning < kMaxAnalyzeWorkers && !m_analyzeQueue.isEmpty()) {
        const AnalyzeTask task = m_analyzeQueue.takeFirst();
        if (m_analyzeInFlight.contains(task.page.id))
            continue;

        m_analyzeInFlight.insert(task.page.id);
        ++m_analyzeRunning;
        const int wsGen = m_workspaceGeneration.load();

        QThread *thread = QThread::create([this, task, wsGen]() {
            if (m_shuttingDown.load())
                return;

            const PageAnalysisResult res = (wsGen == m_workspaceGeneration.load())
                                               ? PageEnhancer::analyzePageFile(task.page.imagePath,
                                                                               task.page.rotation,
                                                                               task.checkSkew,
                                                                               task.checkBlank)
                                               : PageAnalysisResult{};

            QMetaObject::invokeMethod(this, [this, task, wsGen, res]() {
                m_analyzeInFlight.remove(task.page.id);
                --m_analyzeRunning;

                if (!m_shuttingDown.load() && wsGen == m_workspaceGeneration.load()) {
                    int idx = -1;
                    for (int i = 0; i < m_pages.size(); ++i) {
                        if (m_pages.at(i).id == task.page.id) {
                            idx = i;
                            break;
                        }
                    }

                    if (idx >= 0) {
                        if (task.checkBlank && res.isBlank) {
                            removePageAtIndexInternal(idx);
                            if (!m_pages.isEmpty())
                                normalizeDocumentBreaks();
                            ++m_streamedSkippedBlanks;
                            syncImageProvider();
                            emit pagesChanged();
                            emit documentsChanged();
                            selectPage(m_pages.isEmpty() ? -1 : qBound(0, m_selectedPageIndex, m_pages.size() - 1));
                            emit namingChanged();
                            emit subfolderChanged();
                            emit documentStateChanged();
                            emit preOcrChanged();
                            pumpAnalyzeQueue();
                            return;
                        }

                        if (task.checkSkew && std::abs(res.skewAngle) >= 0.3 &&
                            std::abs(m_pages.at(idx).fineAngle) < 0.05) {
                            m_pages[idx].fineAngle = PageEnhancer::clampFineAngle(res.skewAngle);
                            ++m_revision;
                            syncImageProvider();
                            emit pagesChanged();
                            if (idx == m_selectedPageIndex)
                                emit selectedPageChanged();
                        }

                        enqueueBackgroundWorkForPage(m_pages.at(idx));
                    }
                }
                pumpAnalyzeQueue();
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
        const OcrOptions opts = buildOcrOptionsForPage(page, 1);
        const QString preKey = preOcrCacheKey(page, opts);
        const QString cachedPdf = m_pagePreOcrPdfCache.value(preKey);
        const bool haveCached = !cachedPdf.isEmpty() && QFileInfo::exists(cachedPdf) && QFileInfo(cachedPdf).size() > 0;
        const bool preQueued = std::any_of(m_preOcrQueue.cbegin(), m_preOcrQueue.cend(),
                                           [&](const PreOcrTask &t) { return t.cacheKey == preKey; });
        if (!haveCached && !m_preOcrInFlight.contains(preKey) && !preQueued) {
            m_preOcrQueue.append(PreOcrTask{page, opts, preKey});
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
                finalPdf = preDir + QStringLiteral("/page_%1_%2_%3_%4_%5.pdf")
                                        .arg(task.page.id)
                                        .arg(task.page.rotation)
                                        .arg(task.ocrOpts.cleanMode)
                                        .arg(task.ocrOpts.optimizeLevel)
                                        .arg(stamp);

                if (Archiver::assemblePdf({task.page}, rawPdf, nullptr)) {
                    if (!m_shuttingDown.load() && wsGen == m_workspaceGeneration.load() &&
                        Archiver::runOcr(rawPdf, tmpOutPdf, task.ocrOpts, nullptr) &&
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

Backend::ArchiveJobItem Backend::buildActiveArchiveJob(bool includeDestination) const {
    const QList<DocRange> ranges = computeDocumentRanges();
    const int docIdx = qBound(0, activeDocumentIndex(), ranges.size() - 1);
    const DocRange targetRange = ranges.at(docIdx);
    const DocMeta meta = m_docMeta.value(targetRange.anchorPageId, m_emptyDocMeta);

    ArchiveJobItem job;
    job.anchorPageId = targetRange.anchorPageId;
    job.pages = m_pages.mid(targetRange.startPage, targetRange.endPage - targetRange.startPage + 1);
    job.directSourcePdf = (ranges.size() == 1) ? m_unmodifiedSourcePdf : QString();
    if (includeDestination)
        job.destDir = Archiver::joinDestination(m_archiveDestination, effectiveSubfolderForDoc(meta));
    job.filename = Archiver::formatFilename(m_namingTemplate, meta.date, meta.title, meta.party);
    job.sender = meta.party;
    return job;
}

QString Backend::clipboardStagingDir() const {
    if (m_customConfigDir)
        return QDir(m_configDir).filePath(QStringLiteral("clipboard"));
    const QString cache = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    if (!cache.isEmpty())
        return QDir(cache).filePath(QStringLiteral("clipboard"));
    return QDir(m_configDir).filePath(QStringLiteral("clipboard"));
}

QString Backend::stagePdfForClipboard(const QString &sourcePdfPath, const QString &desiredFilename,
                                      QString *errorOut) const {
    const QFileInfo srcInfo(sourcePdfPath);
    if (!srcInfo.exists() || srcInfo.size() <= 0) {
        if (errorOut)
            *errorOut = tr("Source PDF is missing or empty.");
        return {};
    }

    const QString dirPath = clipboardStagingDir();
    QDir dir(dirPath);
    if (!dir.mkpath(QStringLiteral("."))) {
        if (errorOut)
            *errorOut = tr("Unable to prepare clipboard staging folder: %1").arg(dirPath);
        return {};
    }

    // Prune staged PDFs older than 24 hours or beyond the 12 most recent entries.
    const QDateTime cutoff = QDateTime::currentDateTimeUtc().addSecs(-86400);
    const QFileInfoList existing = dir.entryInfoList({QStringLiteral("*.pdf")}, QDir::Files, QDir::Time);
    for (int i = 0; i < existing.size(); ++i) {
        const QFileInfo &fi = existing.at(i);
        if (i >= 12 || fi.lastModified().toUTC() < cutoff)
            QFile::remove(fi.absoluteFilePath());
    }

    QString cleanName = Archiver::sanitizeSegment(QFileInfo(desiredFilename).completeBaseName());
    if (cleanName.isEmpty())
        cleanName = QStringLiteral("Document");
    cleanName += QStringLiteral(".pdf");

    const QString targetPath = dir.filePath(cleanName);
    const QString tmpPath = dir.filePath(QStringLiteral(".folio.clip.%1.pdf").arg(QDateTime::currentMSecsSinceEpoch()));
    QFile::remove(tmpPath);
    if (!QFile::copy(sourcePdfPath, tmpPath) || QFileInfo(tmpPath).size() != srcInfo.size()) {
        QFile::remove(tmpPath);
        if (errorOut)
            *errorOut = tr("Failed to stage PDF for clipboard.");
        return {};
    }
    QFile::remove(targetPath);
    if (!QFile::rename(tmpPath, targetPath)) {
        QFile::remove(tmpPath);
        if (errorOut)
            *errorOut = tr("Unable to finalize staged PDF at %1").arg(targetPath);
        return {};
    }
    return QFileInfo(targetPath).absoluteFilePath();
}

bool Backend::copyLocalFileToClipboard(const QString &absFilePath, QString *errorOut) {
    const QFileInfo fi(absFilePath);
    if (!fi.exists() || fi.size() <= 0) {
        if (errorOut)
            *errorOut = tr("Generated PDF file is missing or empty.");
        return false;
    }

    QClipboard *cb = QGuiApplication::clipboard();
    if (!cb) {
        if (errorOut)
            *errorOut = tr("Clipboard is unavailable.");
        return false;
    }

    const QString canonicalPath = fi.absoluteFilePath();
    const QUrl fileUrl = QUrl::fromLocalFile(canonicalPath);
    auto *mime = new QMimeData();
    mime->setUrls({fileUrl});
    mime->setData(QStringLiteral("x-special/gnome-copied-files"),
                  QByteArray("copy\n") + fileUrl.toEncoded());
    mime->setData(QStringLiteral("application/x-kde-cutselection"), QByteArray("0"));
    mime->setText(canonicalPath);
    cb->setMimeData(mime);
    m_lastCopiedClipboardPdf = canonicalPath;
    return true;
}

void Backend::copyLastArchivedPdf() {
    if (m_lastExportedPdfPath.isEmpty() || !QFileInfo::exists(m_lastExportedPdfPath)) {
        setError(tr("No generated PDF file is available to copy."));
        return;
    }
    clearMessages();
    QString error;
    if (!copyLocalFileToClipboard(m_lastExportedPdfPath, &error)) {
        setError(error);
        return;
    }
    setStatus(tr("Copied %1 to clipboard.").arg(QFileInfo(m_lastExportedPdfPath).fileName()));
}

void Backend::copyDocumentPdfToClipboard() {
    if (m_busy)
        return;
    if (m_pages.isEmpty()) {
        setError(tr("Scan or import at least one page before copying."));
        return;
    }

    clearMessages();
    const ArchiveJobItem job = buildActiveArchiveJob(false);
    const bool doOcr = m_ocrEnabled;
    const OcrOptions baseOcrOpts = buildOcrOptionsForPages(job.pages, 0);
    const QHash<QString, QString> preOcrCache = m_pagePreOcrPdfCache;
    const QString workPath = m_workDir.path();

    m_archiving = true;
    startWorker(tr("Preparing PDF..."),
                [this, job, doOcr, baseOcrOpts, preOcrCache, workPath]() {
        QString error;
        const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss_zzz"));
        QString builtPdf;
        bool builtIsTemp = false;
        QString stagedPath;

        bool ok = buildJobPdf(
            job.pages, job.directSourcePdf, doOcr, baseOcrOpts, preOcrCache, workPath, stamp,
            [this](const QString &stageMsg) {
                QMetaObject::invokeMethod(this, [this, stageMsg]() {
                    setBusyState(true, stageMsg);
                }, Qt::QueuedConnection);
            },
            &builtPdf, &builtIsTemp, &error);

        if (ok) {
            stagedPath = stagePdfForClipboard(builtPdf, job.filename, &error);
            ok = !stagedPath.isEmpty();
            if (builtIsTemp)
                QFile::remove(builtPdf);
        }

        QMetaObject::invokeMethod(this, [this, ok, stagedPath, error]() {
            m_archiving = false;
            setBusyState(false);
            if (!ok) {
                setError(error);
                pumpPreOcrQueue();
                return;
            }
            m_lastExportedPdfPath = stagedPath;
            QString clipErr;
            if (!copyLocalFileToClipboard(stagedPath, &clipErr)) {
                setError(clipErr);
                pumpPreOcrQueue();
                return;
            }
            setStatus(tr("Copied %1 to clipboard.").arg(QFileInfo(stagedPath).fileName()));
            pumpPreOcrQueue();
        }, Qt::QueuedConnection);
    });
}

void Backend::saveDocumentPdfAs() {
    if (m_busy)
        return;
    if (m_pages.isEmpty()) {
        setError(tr("Scan or import at least one page before saving."));
        return;
    }

    clearMessages();
    m_pickerPurpose = PickerPurpose::SavePdfAs;
    m_picker->pickSaveFile(tr("Save PDF Copy As"), previewFilename());
}

void Backend::saveDocumentPdfToPath(const QString &targetPath) {
    const QString cleanTarget = targetPath.trimmed();
    if (m_busy || m_pages.isEmpty() || cleanTarget.isEmpty())
        return;

    clearMessages();
    const ArchiveJobItem job = buildActiveArchiveJob(false);
    const bool doOcr = m_ocrEnabled;
    const OcrOptions baseOcrOpts = buildOcrOptionsForPages(job.pages, 0);
    const QHash<QString, QString> preOcrCache = m_pagePreOcrPdfCache;
    const QString workPath = m_workDir.path();

    m_archiving = true;
    startWorker(tr("Preparing PDF..."),
                [this, job, cleanTarget, doOcr, baseOcrOpts, preOcrCache, workPath]() {
        QString error;
        const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss_zzz"));
        QString builtPdf;
        bool builtIsTemp = false;

        bool ok = buildJobPdf(
            job.pages, job.directSourcePdf, doOcr, baseOcrOpts, preOcrCache, workPath, stamp,
            [this](const QString &stageMsg) {
                QMetaObject::invokeMethod(this, [this, stageMsg]() {
                    setBusyState(true, stageMsg);
                }, Qt::QueuedConnection);
            },
            &builtPdf, &builtIsTemp, &error);

        if (ok) {
            QMetaObject::invokeMethod(this, [this]() {
                setBusyState(true, tr("Saving copy..."));
            }, Qt::QueuedConnection);

            const QFileInfo dstInfo(cleanTarget);
            const QFileInfo srcInfo(builtPdf);
            QDir().mkpath(dstInfo.absolutePath());
            const QString tmpOut = dstInfo.dir().filePath(
                QStringLiteral(".folio.save.%1.pdf").arg(QDateTime::currentMSecsSinceEpoch()));
            QFile::remove(tmpOut);
            if (!QFile::copy(builtPdf, tmpOut) || QFileInfo(tmpOut).size() != srcInfo.size()) {
                QFile::remove(tmpOut);
                error = tr("Failed to save copy to %1").arg(cleanTarget);
                ok = false;
            } else {
                QFile::remove(cleanTarget);
                if (!QFile::rename(tmpOut, cleanTarget)) {
                    QFile::remove(tmpOut);
                    error = tr("Unable to finalize saved PDF at %1").arg(cleanTarget);
                    ok = false;
                }
            }
            if (builtIsTemp)
                QFile::remove(builtPdf);
        }

        QMetaObject::invokeMethod(this, [this, ok, cleanTarget, error]() {
            m_archiving = false;
            setBusyState(false);
            if (!ok) {
                setError(error);
                pumpPreOcrQueue();
                return;
            }
            m_lastExportedPdfPath = QFileInfo(cleanTarget).absoluteFilePath();
            setStatus(tr("Saved copy to %1").arg(cleanTarget), cleanTarget);
            pumpPreOcrQueue();
        }, Qt::QueuedConnection);
    });
}

void Backend::archiveDocument() {
    if (m_busy)
        return;
    if (m_pages.isEmpty()) {
        setError(tr("Scan or import at least one page before archiving."));
        return;
    }

    clearMessages();

    const int docCount = computeDocumentRanges().size();
    const ArchiveJobItem job = buildActiveArchiveJob(true);

    const bool removeAfterArchive = (docCount > 1);
    const bool doOcr = m_ocrEnabled;
    const OcrOptions baseOcrOpts = buildOcrOptionsForPages(job.pages, 0);
    const QHash<QString, QString> preOcrCache = m_pagePreOcrPdfCache;
    const QString workPath = m_workDir.path();

    m_archiving = true;
    startWorker(tr("Preparing PDF..."),
                [this, job, removeAfterArchive, doOcr, baseOcrOpts, preOcrCache, workPath]() {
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
        QString localCopy;
        bool ok = buildJobPdf(
            job.pages, job.directSourcePdf, doOcr, baseOcrOpts, preOcrCache, workPath, stamp,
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
            if (ok) {
                if (!Archiver::isSmbDestination(archivedLocation) && QFileInfo::exists(archivedLocation)) {
                    localCopy = archivedLocation;
                } else {
                    const QString archivedName = QFileInfo(archivedLocation).fileName();
                    localCopy = stagePdfForClipboard(uploadPdf,
                                                     archivedName.isEmpty() ? job.filename : archivedName,
                                                     nullptr);
                }
            }
            if (uploadIsTemp)
                QFile::remove(uploadPdf);
        }

        QMetaObject::invokeMethod(this, [this, ok, archivedLocation, localCopy, error, authNeeded, job, removeAfterArchive]() {
            m_archiving = false;
            setBusyState(false);
            if (!ok) {
                setError(error, authNeeded);
                pumpPreOcrQueue();
                return;
            }
            m_lastExportedPdfPath = localCopy;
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
    OcrOptions baseOcrOpts;
    baseOcrOpts.language = m_ocrLanguage.trimmed().isEmpty() ? Archiver::detectDefaultOcrLang() : m_ocrLanguage.trimmed();
    baseOcrOpts.autoRotate = m_ocrAutoRotate;
    baseOcrOpts.deskew = m_ocrDeskew;
    baseOcrOpts.cleanMode = normalizeCleanModeValue(m_ocrCleanMode);
    baseOcrOpts.optimizeLevel = qBound(0, m_ocrOptimize, 3);
    const QHash<QString, QString> preOcrCache = m_pagePreOcrPdfCache;
    const QString workPath = m_workDir.path();

    m_archiving = true;
    startWorker(tr("Preparing %1 documents...").arg(jobs.size()),
                [this, jobs, doOcr, baseOcrOpts, preOcrCache, workPath]() {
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
        QString lastLocalCopy;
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
                    job.pages, job.directSourcePdf, doOcr, baseOcrOpts, preOcrCache, workPath, stamp,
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
            if (ok) {
                if (!Archiver::isSmbDestination(archivedLocation) && QFileInfo::exists(archivedLocation)) {
                    lastLocalCopy = archivedLocation;
                } else {
                    const QString archivedName = QFileInfo(archivedLocation).fileName();
                    lastLocalCopy = stagePdfForClipboard(uploadPdf,
                                                         archivedName.isEmpty() ? job.filename : archivedName,
                                                         nullptr);
                }
            }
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
                                         succeededAnchorIds, archivedLocations, succeededSenders, lastLocalCopy]() {
            m_archiving = false;
            setBusyState(false);
            if (!lastLocalCopy.isEmpty())
                m_lastExportedPdfPath = lastLocalCopy;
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
