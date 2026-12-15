#include "backend.h"
#include "portalfilepicker.h"

#include <QClipboard>
#include <QCryptographicHash>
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
#include <QMetaType>
#include <QMimeData>
#include <QMutexLocker>
#include <QProcess>
#include <QStandardPaths>
#include <QUrl>
#include <QUrlQuery>
#include <QUuid>

#include <algorithm>
#include <cmath>

namespace {

constexpr int kMaxAnalyzeWorkers = 2;
constexpr int kMaxPreviewOcrWorkers = 3;
constexpr int kMaxPreOcrWorkers = 2;

QString filenameForStagedPdf(const QString &desiredFilename) {
    QString base = QFileInfo(desiredFilename).fileName();
    if (base.endsWith(QStringLiteral(".pdf"), Qt::CaseInsensitive))
        base.chop(4);
    QString clean = Archiver::sanitizeSegment(base);
    if (clean.isEmpty())
        clean = QStringLiteral("Document");
    return clean + QStringLiteral(".pdf");
}

int removedPagesBeforeSplit(const Workspace &ws, const QSet<int> &anchorIds,
                            int splitIndex, bool *touchesSplitDocOut) {
    if (touchesSplitDocOut)
        *touchesSplitDocOut = false;
    if (anchorIds.isEmpty())
        return 0;
    int countBefore = 0;
    for (const DocRange &r : ws.computeDocumentRanges()) {
        if (!anchorIds.contains(r.anchorPageId))
            continue;
        if (touchesSplitDocOut && splitIndex >= r.startPage && splitIndex <= r.endPage)
            *touchesSplitDocOut = true;
        if (r.startPage < splitIndex)
            countBefore += qMin(splitIndex, r.endPage + 1) - r.startPage;
    }
    return countBefore;
}

bool findScanProfileById(const AppSettings &settings, const QString &profileId, ScanProfile *out) {
    const QString cleanId = profileId.trimmed();
    if (cleanId.isEmpty())
        return false;
    const QList<ScanProfile> profiles = settings.allScanProfiles();
    for (const ScanProfile &p : profiles) {
        if (p.id == cleanId) {
            if (out)
                *out = p;
            return true;
        }
    }
    return false;
}

int variantToTriState(const QVariant &v) {
    if (!v.isValid() || v.isNull())
        return -1;
    if (v.typeId() == QMetaType::Bool)
        return v.toBool() ? 1 : 0;
    bool ok = false;
    const int n = v.toInt(&ok);
    if (!ok || n < 0)
        return -1;
    return n > 0 ? 1 : 0;
}

template <typename Pred>
bool clearProfileIf(AppSettings &settings, Pred &&mismatch) {
    ScanProfile active;
    if (findScanProfileById(settings, settings.activeScanProfileId, &active) && mismatch(active)) {
        settings.activeScanProfileId.clear();
        return true;
    }
    return false;
}

QString uniqueCustomProfileId(const AppSettings &settings, const QString &cleanName) {
    const QList<ScanProfile> existing = settings.allScanProfiles();
    QString baseId = QStringLiteral("custom_") +
                     Archiver::sanitizeSegment(cleanName).toLower().replace(QLatin1Char(' '), QLatin1Char('_'));
    if (baseId == QStringLiteral("custom_"))
        baseId = QStringLiteral("custom_preset");
    QString uniqueId = baseId;
    int suffix = 2;
    auto idTaken = [&](const QString &cand) {
        return std::any_of(existing.cbegin(), existing.cend(), [&](const ScanProfile &p) { return p.id == cand; });
    };
    while (idTaken(uniqueId))
        uniqueId = QStringLiteral("%1_%2").arg(baseId).arg(suffix++);
    return uniqueId;
}

BookletOptions parseBookletOptions(const QVariantMap &map, bool defaultReverseBack) {
    BookletOptions opts;
    opts.duplex = map.value(QStringLiteral("duplex"), true).toBool();
    opts.reverseBackPass = map.value(QStringLiteral("reverseBackPass"), defaultReverseBack).toBool();
    opts.outerFirst = map.value(QStringLiteral("outerFirst"), true).toBool();
    opts.swapFrontBack = map.value(QStringLiteral("swapFrontBack"), false).toBool();
    opts.rtl = map.value(QStringLiteral("rtl"), false).toBool();
    auto normRot = [](int r) {
        const int m = ((r % 360) + 360) % 360;
        return ((m + 45) / 90 * 90) % 360;
    };
    opts.frontRotation = normRot(map.value(QStringLiteral("frontRotation"), 0).toInt());
    opts.backRotation = normRot(map.value(QStringLiteral("backRotation"), 0).toInt());
    opts.splitRatio = qBound(0.30, map.value(QStringLiteral("splitRatio"), 0.5).toDouble(), 0.70);
    opts.gutterTrimMm = qBound(0.0, map.value(QStringLiteral("gutterTrimMm"), 0.0).toDouble(), 15.0);
    opts.removeTrailingBlanks = map.value(QStringLiteral("removeTrailingBlanks"), true).toBool();
    if (map.value(QStringLiteral("autoCropBorders"), true).toBool()) {
        const QVariant cropVar = map.value(QStringLiteral("spreadCropRect"));
        QRectF r;
        if (cropVar.canConvert<QRectF>())
            r = cropVar.toRectF();
        if ((!r.isValid() || r.isNull()) && cropVar.typeId() == QMetaType::QVariantMap) {
            const QVariantMap cm = cropVar.toMap();
            r = QRectF(cm.value(QStringLiteral("x")).toDouble(),
                       cm.value(QStringLiteral("y")).toDouble(),
                       cm.value(QStringLiteral("width")).toDouble(),
                       cm.value(QStringLiteral("height")).toDouble());
        }
        opts.spreadCropRect = PageEnhancer::normalizeCropRect(r);
    }
    if (map.contains(QStringLiteral("mirrorBackCrop")))
        opts.mirrorBackCrop = map.value(QStringLiteral("mirrorBackCrop")).toBool() ? 1 : 0;
    return opts;
}

QString buildBookletPreviewUrl(const PageItem &item, int extraRot, const QString &bookletHalf,
                               double splitRatio, double gutterTrimMm,
                               const QRectF &spreadCropRect = {}) {
    const double angle = PageEnhancer::clampFineAngle(item.fineAngle);
    const QString enh = PageEnhancer::normalizeEnhanceMode(item.enhanceMode);
    const QString cropQuery = PageEnhancer::formatCropQuery(item.cropRect);
    const QString cropParam = cropQuery.isEmpty() ? QStringLiteral("none") : cropQuery;
    const QString redactQuery = PageEnhancer::formatRedactionsQuery(item.redactions);
    const QString redactParam = redactQuery.isEmpty() ? QStringLiteral("none") : redactQuery;
    const QString spreadCropQuery = PageEnhancer::formatCropQuery(spreadCropRect);
    const QString spreadCropParam = spreadCropQuery.isEmpty() ? QStringLiteral("none") : spreadCropQuery;
    const int dpi = item.dpi > 0 ? item.dpi : 300;
    const int normExtra = ((extraRot % 360) + 360) % 360;
    return QStringLiteral("image://page/%1?rot=%2&angle=%3&enh=%4&thumb=0&crop=%5&redact=%6"
                          "&extraRot=%7&bookletHalf=%8&split=%9&gutter=%10&dpi=%11&spreadCrop=%12")
        .arg(item.id)
        .arg(item.rotation)
        .arg(QString::number(angle, 'f', 1))
        .arg(enh, cropParam, redactParam)
        .arg(normExtra)
        .arg(bookletHalf)
        .arg(QString::number(qBound(0.30, splitRatio, 0.70), 'f', 4))
        .arg(QString::number(qBound(0.0, gutterTrimMm, 15.0), 'f', 2))
        .arg(dpi)
        .arg(spreadCropParam);
}

QSizeF computeSpreadSizeMm(const QSize &orientedPx, const PageItem &page, int extraRot,
                           const QRectF &spreadCropRect = {}) {
    QSize px = orientedPx;
    if (!px.isValid())
        return QSizeF(297.0, 210.0);
    const QRectF crop = PageEnhancer::normalizeCropRect(page.cropRect);
    if (!crop.isNull()) {
        px.setWidth(qMax(1, static_cast<int>(std::lround(px.width() * crop.width()))));
        px.setHeight(qMax(1, static_cast<int>(std::lround(px.height() * crop.height()))));
    }
    const int rotMod180 = ((extraRot % 180) + 180) % 180;
    int widthPx = (rotMod180 == 90) ? px.height() : px.width();
    int heightPx = (rotMod180 == 90) ? px.width() : px.height();
    const QRectF sCrop = PageEnhancer::normalizeCropRect(spreadCropRect);
    if (!sCrop.isNull()) {
        widthPx = qMax(1, static_cast<int>(std::lround(widthPx * sCrop.width())));
        heightPx = qMax(1, static_cast<int>(std::lround(heightPx * sCrop.height())));
    }
    const int dpi = page.dpi > 0 ? page.dpi : 300;
    return QSizeF(qMax(20.0, widthPx * 25.4 / dpi), qMax(20.0, heightPx * 25.4 / dpi));
}

int nearestSupportedResolution(const QList<int> &resolutions, int targetDpi) {
    if (resolutions.isEmpty())
        return targetDpi;
    int best = resolutions.first();
    int bestDist = qAbs(best - targetDpi);
    for (int r : resolutions) {
        const int dist = qAbs(r - targetDpi);
        if (dist < bestDist || (dist == bestDist && r > best)) {
            best = r;
            bestDist = dist;
        }
    }
    return best;
}

void buildBookletSampleLists(const QList<PageItem> &allPages, const DocRange &range,
                             const QList<int> &sheetIndices,
                             const BookletOptions &opts,
                             QList<BookletSampleSide> *frontsOut,
                             QList<BookletSampleSide> *backsOut) {
    const int sideCount = range.endPage - range.startPage + 1;
    const QList<BookletHalfSpec> plan = PageEnhancer::computeBookletPlan(sideCount, opts);
    if (plan.size() >= 4) {
        for (int sh : sheetIndices) {
            const int specFrontIdx = 2 * sh;
            const int specBackIdx = 2 * sh + 1;
            if (specFrontIdx < 0 || specBackIdx >= plan.size())
                continue;
            const int fIdx = range.startPage + plan.at(specFrontIdx).sourceIndex;
            const int bIdx = range.startPage + plan.at(specBackIdx).sourceIndex;
            if (frontsOut && fIdx >= 0 && fIdx <= range.endPage) {
                const PageItem &f = allPages.at(fIdx);
                frontsOut->append(BookletSampleSide{f.imagePath, f.rotation, f.fineAngle, f.cropRect, f.dpi});
            }
            if (backsOut && bIdx >= 0 && bIdx <= range.endPage) {
                const PageItem &b = allPages.at(bIdx);
                backsOut->append(BookletSampleSide{b.imagePath, b.rotation, b.fineAngle, b.cropRect, b.dpi});
            }
        }
        return;
    }

    for (int sh : sheetIndices) {
        const int fIdx = range.startPage + 2 * sh;
        const int bIdx = fIdx + 1;
        if (frontsOut && fIdx >= 0 && fIdx <= range.endPage) {
            const PageItem &f = allPages.at(fIdx);
            frontsOut->append(BookletSampleSide{f.imagePath, f.rotation, f.fineAngle, f.cropRect, f.dpi});
        }
        if (backsOut && bIdx >= 0 && bIdx <= range.endPage) {
            const PageItem &b = allPages.at(bIdx);
            backsOut->append(BookletSampleSide{b.imagePath, b.rotation, b.fineAngle, b.cropRect, b.dpi});
        }
    }
}

} // namespace

PageImageProvider::PageImageProvider()
    : QQuickImageProvider(QQuickImageProvider::Image) {}

void PageImageProvider::setPaths(const QHash<int, QString> &paths, bool clearExisting) {
    QMutexLocker locker(&m_mutex);
    if (clearExisting) {
        m_paths = paths;
    } else {
        for (auto it = paths.cbegin(); it != paths.cend(); ++it)
            m_paths.insert(it.key(), it.value());
    }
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
    const QString cropStr = query.queryItemValue(QStringLiteral("crop"));
    const QRectF cropRect = (cropStr.isEmpty() || cropStr == QStringLiteral("none"))
                                ? QRectF()
                                : PageEnhancer::parseCropQuery(cropStr);
    const QString redactStr = query.queryItemValue(QStringLiteral("redact"));
    const QList<QRectF> redactions = (redactStr.isEmpty() || redactStr == QStringLiteral("none"))
                                         ? QList<QRectF>()
                                         : PageEnhancer::parseRedactionsQuery(redactStr);
    const bool isThumb = query.queryItemValue(QStringLiteral("thumb")) == QStringLiteral("1");
    const QString bookletHalf = query.queryItemValue(QStringLiteral("bookletHalf")).trimmed();
    const int extraRot = query.queryItemValue(QStringLiteral("extraRot")).toInt();
    const QString spreadCropStr = query.queryItemValue(QStringLiteral("spreadCrop"));
    const QRectF spreadCrop = (spreadCropStr.isEmpty() || spreadCropStr == QStringLiteral("none"))
                                  ? QRectF()
                                  : PageEnhancer::parseCropQuery(spreadCropStr);

    QImageReader reader(filePath);
    reader.setAutoTransform(true);

    const QSize naturalSize = reader.size();
    if (naturalSize.isValid()) {
        int maxDim = 0;
        if (requestedSize.isValid() && (requestedSize.width() > 0 || requestedSize.height() > 0)) {
            maxDim = qMax(requestedSize.width(), requestedSize.height());
        } else if (isThumb) {
            if (PageEnhancer::hasCrop(cropRect)) {
                const double minSpan = qMax(0.2, qMin(cropRect.width(), cropRect.height()));
                maxDim = qMin(1400, static_cast<int>(std::ceil(360.0 / minSpan)));
            } else {
                maxDim = 360;
            }
        }

        if (maxDim > 0 && (naturalSize.width() > maxDim || naturalSize.height() > maxDim))
            reader.setScaledSize(naturalSize.scaled(maxDim, maxDim, Qt::KeepAspectRatio));
    }

    QImage img = reader.read();
    if (img.isNull())
        return {};

    const double readerScale = (naturalSize.isValid() && naturalSize.width() > 0 && img.width() > 0)
                                   ? (static_cast<double>(img.width()) / static_cast<double>(naturalSize.width()))
                                   : 1.0;

    img = PageEnhancer::applyEnhancements(img, rotation, fineAngle, enhanceMode, cropRect, redactions);
    if (bookletHalf == QStringLiteral("left") || bookletHalf == QStringLiteral("right")) {
        bool okSplit = false;
        const double rawSplit = query.queryItemValue(QStringLiteral("split")).toDouble(&okSplit);
        const double splitRatio = okSplit ? rawSplit : 0.5;
        bool okGutter = false;
        const double rawGutter = query.queryItemValue(QStringLiteral("gutter")).toDouble(&okGutter);
        const double gutterMm = okGutter ? rawGutter : 0.0;
        const int srcDpi = query.queryItemValue(QStringLiteral("dpi")).toInt();
        const int scaledDpi = qMax(12, static_cast<int>(std::lround((srcDpi > 0 ? srcDpi : 300) * readerScale)));
        img = PageEnhancer::splitBookletHalfImage(img, extraRot, bookletHalf == QStringLiteral("right"),
                                                  splitRatio, gutterMm, scaledDpi, spreadCrop);
    } else if (bookletHalf == QStringLiteral("spread") || extraRot != 0) {
        img = PageEnhancer::prepareBookletSpread(img, extraRot, spreadCrop);
    }
    if (isThumb && PageEnhancer::hasCrop(cropRect) && (img.width() > 360 || img.height() > 360))
        img = img.scaled(360, 360, Qt::KeepAspectRatio, Qt::SmoothTransformation);

    if (size)
        *size = img.size();
    return img;
}

Backend::Backend(const QString &configDirectory, FilePicker *picker, QObject *parent)
    : QObject(parent),
      m_configDir(configDirectory.isEmpty() ? AppSettings::defaultConfigDirectory() : configDirectory),
      m_customConfigDir(!configDirectory.isEmpty()),
      m_picker(picker) {
    m_imageProvider = new PageImageProvider();
    m_configFilePath = QDir(m_configDir).filePath(QStringLiteral("settings.json"));

    if (!m_picker)
        m_picker = new PortalFilePicker(this);

    connect(m_picker, &FilePicker::filesPicked, this, [this](const QStringList &paths) {
        const int insertIdx = m_pendingImportInsertIndex;
        const bool attach = m_pendingImportAttachToFollowing;
        m_pendingImportInsertIndex = -1;
        m_pendingImportAttachToFollowing = false;
        importLocalFilesAt(paths, insertIdx, attach);
    });
    connect(m_picker, &FilePicker::folderPicked, this, [this](const QString &path) {
        if (m_pickerPurpose == PickerPurpose::ArchiveFolder)
            emit pickedFolderInSettings(Archiver::normalizeDestination(path));
    });
    connect(m_picker, &FilePicker::saveFilePicked, this, [this](const QString &path) {
        if (m_pickerPurpose == PickerPurpose::SavePdfAs)
            saveDocumentPdfToPath(path);
        else if (m_pickerPurpose == PickerPurpose::SavePageImageAs)
            savePageImageToPath(m_saveImagePageIndex, path);
    });
    connect(m_picker, &FilePicker::failed, this, [this](const QString &error) {
        m_pendingImportInsertIndex = -1;
        m_pendingImportAttachToFollowing = false;
        setError(error);
    });
    connect(m_picker, &FilePicker::cancelled, this, [this]() {
        m_pendingImportInsertIndex = -1;
        m_pendingImportAttachToFollowing = false;
    });

    connect(&m_scanner, &Scanner::devicesDiscovered, this, [this](const QList<ScannerDevice> &devices) {
        m_discoveringScanners = false;
        m_scanners = devices;
        emit discoveringScannersChanged();
        emit scannersChanged();

        QString chosen = m_settings.selectedScannerId;
        const bool stillPresent = std::any_of(devices.cbegin(), devices.cend(),
                                              [&](const ScannerDevice &d) { return d.id == chosen; });
        if (!stillPresent)
            chosen = devices.isEmpty() ? QString() : devices.first().id;
        m_settings.selectedScannerId = chosen;
        emit scannerSelectionChanged();

        if (!m_settings.selectedScannerId.isEmpty())
            m_scanner.probeDeviceOptions(m_settings.selectedScannerId);
    });

    connect(&m_scanner, &Scanner::discoveryFailed, this, [this](const QString &error) {
        m_discoveringScanners = false;
        emit discoveringScannersChanged();
        setError(error);
    });

    connect(&m_scanner, &Scanner::optionsProbed, this,
            [this](const QString &deviceId, const ScannerOptions &options) {
                if (deviceId != m_settings.selectedScannerId)
                    return;
                m_currentOptions = options;
                m_scannerProbed = true;

                if (m_settings.scanSource == QStringLiteral("ADF") && !options.hasAdf && options.hasFlatbed)
                    m_settings.scanSource = QStringLiteral("Flatbed");
                else if (m_settings.scanSource == QStringLiteral("Flatbed") && !options.hasFlatbed && options.hasAdf)
                    m_settings.scanSource = QStringLiteral("ADF");

                if (m_settings.scanMode == QStringLiteral("Color") && !options.supportsColor && options.supportsGray)
                    m_settings.scanMode = QStringLiteral("Gray");
                else if (m_settings.scanMode == QStringLiteral("Gray") && !options.supportsGray && options.supportsColor)
                    m_settings.scanMode = QStringLiteral("Color");

                if (!options.resolutions.isEmpty() && !options.resolutions.contains(m_settings.scanDpi))
                    m_settings.scanDpi = options.defaultResolution;

                emit scannerOptionsChanged();
                emit scanParamsChanged();
            });

    connect(&m_scanner, &Scanner::scanProgress, this, [this](const QString &msg) {
        setBusyState(true, msg);
    });

    connect(&m_scanner, &Scanner::pageScanned, this, [this](const QString &filePath) {
        m_pipelineArmed = true;
        m_pipelineWasArmed = true;
        handleStreamedPage(filePath, m_activeBookletScan ? m_activeBookletDpi : m_settings.scanDpi, true);
    });

    connect(&m_scanner, &Scanner::scanCompleted, this, [this](const QStringList &paths) {
        onScannerCompleted(paths);
    });

    connect(&m_scanner, &Scanner::scanFailed, this, [this](const QString &error) {
        onScannerFailed(error);
    });

    connect(&m_scanner, &Scanner::scanCancelled, this, [this] {
        onScannerCancelled();
    });

    m_settings.loadFromFile(m_configFilePath);
    m_selectedSubfolder = m_settings.defaultSubfolder;
    m_sessionSaveTimer.setSingleShot(true);
    m_sessionSaveTimer.setInterval(600);
    connect(&m_sessionSaveTimer, &QTimer::timeout, this, &Backend::saveSessionToDisk);
    loadRecoverableSessionInfo();
    emit settingsChanged();
    emit subfolderChanged();
    emit scanParamsChanged();
    emit duplexStateChanged();
    emit namingChanged();
}

Backend::~Backend() {
    m_sessionSaveTimer.stop();
    if (!m_lastCopiedClipboardPdfs.isEmpty() &&
        qEnvironmentVariable("QT_QPA_PLATFORM") != QStringLiteral("offscreen")) {
        if (QClipboard *cb = QGuiApplication::clipboard()) {
            if (cb->ownsClipboard()) {
                QByteArray payload;
                for (const QString &path : m_lastCopiedClipboardPdfs) {
                    if (!path.isEmpty() && QFileInfo::exists(path))
                        payload += QUrl::fromLocalFile(path).toEncoded() + "\r\n";
                }
                if (!payload.isEmpty()) {
                    const QString wlCopy = Archiver::findExecutable(QStringLiteral("wl-copy"));
                    if (!wlCopy.isEmpty()) {
                        QProcess proc;
                        proc.setStandardOutputFile(QProcess::nullDevice());
                        proc.setStandardErrorFile(QProcess::nullDevice());
                        proc.start(wlCopy, {QStringLiteral("--type"), QStringLiteral("text/uri-list")});
                        if (proc.waitForStarted(300)) {
                            proc.write(payload);
                            proc.closeWriteChannel();
                            proc.waitForFinished(300);
                        }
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

void Backend::persistSettings() {
    m_settings.saveToFile(m_configFilePath);
}

void Backend::clearDuplexAndBookletState() {
    const bool changed = m_awaitingBackSides || m_duplexFrontCount != 0 ||
                         m_duplexStartIndex != 0 || m_inBackSidesPass ||
                         !m_backPassStreamedPageIds.isEmpty() ||
                         m_activeBookletScan || m_pendingBookletReadyAfterAnalysis;
    const bool wasBooklet = m_activeBookletScan;
    m_awaitingBackSides = false;
    m_duplexFrontCount = 0;
    m_duplexStartIndex = 0;
    m_inBackSidesPass = false;
    m_backPassStreamedPageIds.clear();
    m_activeBookletScan = false;
    m_pendingBookletReadyAfterAnalysis = false;
    if (changed)
        emit duplexStateChanged();
    if (wasBooklet)
        emit bookletScanAborted();
}

void Backend::notifyWorkspaceChanged(int flags) {
    if ((flags & ResetDuplexIfEmpty) && m_workspace.isEmpty() &&
        (m_awaitingBackSides || m_activeBookletScan)) {
        clearDuplexAndBookletState();
    }
    if (flags & SyncProvider)
        syncImageProvider();
    if (flags & NotifyPages)
        emit pagesChanged();
    if (flags & NotifySelected)
        emit selectedPageChanged();
    if (flags & (NotifyPages | NotifySelected))
        emit mergeStateChanged();
    if (flags & NotifyDocuments)
        emit documentsChanged();
    if (flags & NotifyNaming)
        emit namingChanged();
    if (flags & NotifySubfolder)
        emit subfolderChanged();
    if (flags & NotifyHistory)
        emit historyChanged();
    if (flags & NotifyState)
        emit documentStateChanged();
    if (flags & NotifyPreOcr)
        emit preOcrChanged();
    if (flags & NotifyDuplex)
        emit duplexStateChanged();
    if (m_workspace.hasUnsavedWork())
        scheduleSessionSave();
    else if (m_workspace.isEmpty() && !m_hasRecoverableSession)
        clearSessionStorage();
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
        if (m_scanners.at(i).id == m_settings.selectedScannerId)
            return i;
    }
    return m_scanners.isEmpty() ? -1 : 0;
}

void Backend::setSelectedScannerId(const QString &id) {
    if (id == m_settings.selectedScannerId)
        return;
    m_settings.selectedScannerId = id;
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

QVariantList Backend::cropSizePresets() const {
    QVariantList list;
    const QList<CropSizePreset> presets = PageEnhancer::standardCropPresets();
    list.reserve(presets.size());
    for (const CropSizePreset &p : presets) {
        QVariantMap m;
        m.insert(QStringLiteral("key"), p.key);
        m.insert(QStringLiteral("category"), p.category);
        m.insert(QStringLiteral("name"), p.name);
        m.insert(QStringLiteral("standard"), p.standard);
        m.insert(QStringLiteral("widthMm"), p.widthMm);
        m.insert(QStringLiteral("heightMm"), p.heightMm);
        list.append(m);
    }
    return list;
}

QVariantList Backend::bookletSizePresets() const {
    QVariantList list;
    const QList<BookletSizePreset> presets = PageEnhancer::standardBookletPresets();
    list.reserve(presets.size());
    for (const BookletSizePreset &p : presets) {
        QVariantMap m;
        m.insert(QStringLiteral("key"), p.key);
        m.insert(QStringLiteral("name"), p.name);
        m.insert(QStringLiteral("standard"), p.standard);
        m.insert(QStringLiteral("pageWidthMm"), p.pageWidthMm);
        m.insert(QStringLiteral("pageHeightMm"), p.pageHeightMm);
        m.insert(QStringLiteral("spreadWidthMm"), p.spreadWidthMm());
        m.insert(QStringLiteral("spreadHeightMm"), p.spreadHeightMm());
        list.append(m);
    }
    return list;
}

QVariantList Backend::scanProfiles() const {
    QVariantList list;
    const QList<ScanProfile> profiles = m_settings.allScanProfiles();
    list.reserve(profiles.size());
    for (const ScanProfile &p : profiles) {
        QVariantMap m;
        m.insert(QStringLiteral("id"), p.id);
        m.insert(QStringLiteral("name"), p.name);
        m.insert(QStringLiteral("builtIn"), p.builtIn);
        m.insert(QStringLiteral("scanSource"), p.scanSource);
        m.insert(QStringLiteral("scanMode"), p.scanMode);
        m.insert(QStringLiteral("scanDpi"), p.scanDpi);
        m.insert(QStringLiteral("pageSize"), p.pageSize);
        m.insert(QStringLiteral("duplexMode"), p.duplexMode);
        m.insert(QStringLiteral("autoDeskew"), p.autoDeskew);
        m.insert(QStringLiteral("autoCrop"), p.autoCrop);
        m.insert(QStringLiteral("skipBlankPages"), p.skipBlankPages);
        const QString cleanEnh = p.enhanceMode.trimmed();
        m.insert(QStringLiteral("enhanceMode"),
                 cleanEnh.isEmpty() ? QString() : PageEnhancer::normalizeEnhanceMode(cleanEnh));
        list.append(m);
    }
    return list;
}

void Backend::setScanSource(const QString &source) {
    if (m_settings.scanSource == source)
        return;
    m_settings.scanSource = source;
    bool clearedProfile = false;
    ScanProfile active;
    if (findScanProfileById(m_settings, m_settings.activeScanProfileId, &active) &&
        !active.scanSource.isEmpty() && active.scanSource != source) {
        m_settings.activeScanProfileId.clear();
        clearedProfile = true;
    }
    persistSettings();
    emit scanParamsChanged();
    if (clearedProfile)
        emit settingsChanged();
}

void Backend::setScanMode(const QString &mode) {
    if (m_settings.scanMode == mode)
        return;
    m_settings.scanMode = mode;
    bool clearedProfile = false;
    ScanProfile active;
    if (findScanProfileById(m_settings, m_settings.activeScanProfileId, &active) &&
        !active.scanMode.isEmpty() && active.scanMode != mode) {
        m_settings.activeScanProfileId.clear();
        clearedProfile = true;
    }
    persistSettings();
    emit scanParamsChanged();
    if (clearedProfile)
        emit settingsChanged();
}

void Backend::setScanDpi(int dpi) {
    if (m_settings.scanDpi == dpi || dpi <= 0)
        return;
    m_settings.scanDpi = dpi;
    bool clearedProfile = false;
    ScanProfile active;
    if (findScanProfileById(m_settings, m_settings.activeScanProfileId, &active) &&
        active.scanDpi > 0 && active.scanDpi != dpi) {
        m_settings.activeScanProfileId.clear();
        clearedProfile = true;
    }
    persistSettings();
    emit scanParamsChanged();
    if (clearedProfile)
        emit settingsChanged();
}

void Backend::setPageSize(const QString &size) {
    const QString cleaned = size.trimmed().isEmpty() ? QStringLiteral("Auto") : size.trimmed();
    if (m_settings.pageSize == cleaned)
        return;
    m_settings.pageSize = cleaned;
    bool clearedProfile = false;
    ScanProfile active;
    if (findScanProfileById(m_settings, m_settings.activeScanProfileId, &active) &&
        !active.pageSize.isEmpty() && active.pageSize != cleaned) {
        m_settings.activeScanProfileId.clear();
        clearedProfile = true;
    }
    persistSettings();
    emit scanParamsChanged();
    if (clearedProfile)
        emit settingsChanged();
}

void Backend::setManualDuplexMode(bool enabled) {
    if (m_settings.manualDuplexMode == enabled)
        return;
    m_settings.manualDuplexMode = enabled;
    bool clearedProfile = false;
    ScanProfile active;
    if (findScanProfileById(m_settings, m_settings.activeScanProfileId, &active) &&
        active.duplexMode >= 0 && (active.duplexMode != 0) != enabled) {
        m_settings.activeScanProfileId.clear();
        clearedProfile = true;
    }
    persistSettings();
    emit scanParamsChanged();
    if (clearedProfile)
        emit settingsChanged();
}

void Backend::setReverseBackOrder(bool reversed) {
    if (m_settings.reverseBackOrder == reversed)
        return;
    m_settings.reverseBackOrder = reversed;
    persistSettings();
    emit duplexStateChanged();
}

void Backend::updateAutoProcessBool(bool AppSettings::*settingMember, int ScanProfile::*profileMember, bool enabled) {
    if (m_settings.*settingMember == enabled)
        return;
    m_settings.*settingMember = enabled;
    clearProfileIf(m_settings, [&](const ScanProfile &a) {
        const int pv = a.*profileMember;
        return pv >= 0 && (pv != 0) != enabled;
    });
    persistSettings();
    emit settingsChanged();
}

void Backend::setAutoDeskew(bool enabled) {
    updateAutoProcessBool(&AppSettings::autoDeskew, &ScanProfile::autoDeskew, enabled);
}

void Backend::setAutoCrop(bool enabled) {
    updateAutoProcessBool(&AppSettings::autoCrop, &ScanProfile::autoCrop, enabled);
}

void Backend::setSkipBlankPages(bool enabled) {
    updateAutoProcessBool(&AppSettings::skipBlankPages, &ScanProfile::skipBlankPages, enabled);
}

void Backend::setDefaultEnhanceMode(const QString &mode) {
    const QString norm = PageEnhancer::normalizeEnhanceMode(mode);
    if (PageEnhancer::normalizeEnhanceMode(m_settings.defaultEnhanceMode) == norm)
        return;
    m_settings.defaultEnhanceMode = norm;
    clearProfileIf(m_settings, [&](const ScanProfile &a) {
        const QString ae = a.enhanceMode.trimmed();
        return !ae.isEmpty() && PageEnhancer::normalizeEnhanceMode(ae) != norm;
    });
    persistSettings();
    emit settingsChanged();
}

void Backend::applyScanProfile(const QString &profileId) {
    ScanProfile prof;
    if (!findScanProfileById(m_settings, profileId, &prof))
        return;

    m_settings.activeScanProfileId = prof.id;

    if (!prof.scanSource.isEmpty()) {
        if (m_scannerProbed) {
            if (prof.scanSource == QStringLiteral("ADF") && !m_currentOptions.hasAdf && m_currentOptions.hasFlatbed)
                m_settings.scanSource = QStringLiteral("Flatbed");
            else if (prof.scanSource == QStringLiteral("Flatbed") && !m_currentOptions.hasFlatbed && m_currentOptions.hasAdf)
                m_settings.scanSource = QStringLiteral("ADF");
            else
                m_settings.scanSource = prof.scanSource;
        } else {
            m_settings.scanSource = prof.scanSource;
        }
    }

    if (!prof.scanMode.isEmpty()) {
        if (m_scannerProbed) {
            if (prof.scanMode == QStringLiteral("Gray") && !m_currentOptions.supportsGray && m_currentOptions.supportsColor)
                m_settings.scanMode = QStringLiteral("Color");
            else if (prof.scanMode == QStringLiteral("Color") && !m_currentOptions.supportsColor && m_currentOptions.supportsGray)
                m_settings.scanMode = QStringLiteral("Gray");
            else
                m_settings.scanMode = prof.scanMode;
        } else {
            m_settings.scanMode = prof.scanMode;
        }
    }

    if (prof.scanDpi > 0) {
        if (m_scannerProbed && !m_currentOptions.resolutions.isEmpty()) {
            int bestDpi = m_currentOptions.resolutions.first();
            int bestDiff = std::abs(bestDpi - prof.scanDpi);
            for (int r : m_currentOptions.resolutions) {
                const int diff = std::abs(r - prof.scanDpi);
                if (diff < bestDiff) {
                    bestDiff = diff;
                    bestDpi = r;
                }
            }
            m_settings.scanDpi = bestDpi;
        } else {
            m_settings.scanDpi = prof.scanDpi;
        }
    }

    if (!prof.pageSize.trimmed().isEmpty())
        m_settings.pageSize = prof.pageSize.trimmed();
    if (prof.duplexMode >= 0)
        m_settings.manualDuplexMode = (prof.duplexMode != 0);

    if (prof.autoDeskew >= 0)
        m_settings.autoDeskew = (prof.autoDeskew != 0);
    if (prof.autoCrop >= 0)
        m_settings.autoCrop = (prof.autoCrop != 0);
    if (prof.skipBlankPages >= 0)
        m_settings.skipBlankPages = (prof.skipBlankPages != 0);
    if (!prof.enhanceMode.trimmed().isEmpty())
        m_settings.defaultEnhanceMode = PageEnhancer::normalizeEnhanceMode(prof.enhanceMode);

    persistSettings();
    emit scanParamsChanged();
    emit settingsChanged();
    emit duplexStateChanged();
    const QString displayName = prof.builtIn ? tr(prof.name.toUtf8().constData()) : prof.name;
    setStatus(tr("Applied scan preset: %1").arg(displayName));
}

bool Backend::saveScanProfile(const QVariantMap &spec) {
    const QString cleanName = spec.value(QStringLiteral("name")).toString().trimmed();
    if (cleanName.isEmpty()) {
        setError(tr("Scan preset name cannot be empty."));
        return false;
    }

    ScanProfile prof;
    prof.name = cleanName;
    prof.builtIn = false;

    const QString rawSource = spec.value(QStringLiteral("scanSource")).toString().trimmed();
    if (rawSource.compare(QStringLiteral("Flatbed"), Qt::CaseInsensitive) == 0)
        prof.scanSource = QStringLiteral("Flatbed");
    else if (rawSource.compare(QStringLiteral("ADF"), Qt::CaseInsensitive) == 0)
        prof.scanSource = QStringLiteral("ADF");

    const QString rawMode = spec.value(QStringLiteral("scanMode")).toString().trimmed();
    if (rawMode.compare(QStringLiteral("Gray"), Qt::CaseInsensitive) == 0)
        prof.scanMode = QStringLiteral("Gray");
    else if (rawMode.compare(QStringLiteral("Color"), Qt::CaseInsensitive) == 0)
        prof.scanMode = QStringLiteral("Color");

    bool dpiOk = false;
    const int rawDpi = spec.value(QStringLiteral("scanDpi")).toInt(&dpiOk);
    prof.scanDpi = (dpiOk && rawDpi > 0) ? rawDpi : 0;

    prof.pageSize = spec.value(QStringLiteral("pageSize")).toString().trimmed();
    prof.duplexMode = variantToTriState(spec.value(QStringLiteral("duplexMode"), -1));
    prof.autoDeskew = variantToTriState(spec.value(QStringLiteral("autoDeskew"), -1));
    prof.autoCrop = variantToTriState(spec.value(QStringLiteral("autoCrop"), -1));
    prof.skipBlankPages = variantToTriState(spec.value(QStringLiteral("skipBlankPages"), -1));

    const QString rawEnh = spec.value(QStringLiteral("enhanceMode")).toString().trimmed();
    if (!rawEnh.isEmpty())
        prof.enhanceMode = PageEnhancer::normalizeEnhanceMode(rawEnh);

    const bool hasAnyParam =
        !prof.scanSource.isEmpty() ||
        !prof.scanMode.isEmpty() ||
        prof.scanDpi > 0 ||
        !prof.pageSize.isEmpty() ||
        prof.duplexMode >= 0 ||
        prof.autoDeskew >= 0 ||
        prof.autoCrop >= 0 ||
        prof.skipBlankPages >= 0 ||
        !prof.enhanceMode.isEmpty();
    if (!hasAnyParam) {
        setError(tr("Select at least one parameter for the preset."));
        return false;
    }

    const QString requestedId = spec.value(QStringLiteral("id")).toString().trimmed();
    int editIdx = -1;
    if (!requestedId.isEmpty()) {
        for (int i = 0; i < m_settings.customScanProfiles.size(); ++i) {
            if (m_settings.customScanProfiles.at(i).id == requestedId) {
                editIdx = i;
                break;
            }
        }
    }

    if (editIdx >= 0) {
        prof.id = requestedId;
        m_settings.customScanProfiles[editIdx] = prof;
        if (m_settings.activeScanProfileId == prof.id)
            applyScanProfile(prof.id);
        else {
            persistSettings();
            emit settingsChanged();
        }
        setStatus(tr("Updated scan preset \"%1\".").arg(prof.name));
        return true;
    }

    if (m_settings.customScanProfiles.size() >= 20) {
        setError(tr("Maximum of 20 custom scan presets reached."));
        return false;
    }

    prof.id = uniqueCustomProfileId(m_settings, cleanName);
    m_settings.customScanProfiles.append(prof);
    applyScanProfile(prof.id);
    setStatus(tr("Saved scan preset \"%1\".").arg(prof.name));
    return true;
}

void Backend::saveCurrentAsScanProfile(const QString &name) {
    QVariantMap spec;
    spec.insert(QStringLiteral("name"), name);
    spec.insert(QStringLiteral("scanSource"), m_settings.scanSource);
    spec.insert(QStringLiteral("scanMode"), m_settings.scanMode);
    spec.insert(QStringLiteral("scanDpi"), m_settings.scanDpi);
    spec.insert(QStringLiteral("pageSize"), m_settings.pageSize);
    spec.insert(QStringLiteral("duplexMode"), m_settings.manualDuplexMode ? 1 : 0);
    spec.insert(QStringLiteral("autoDeskew"), m_settings.autoDeskew ? 1 : 0);
    spec.insert(QStringLiteral("autoCrop"), m_settings.autoCrop ? 1 : 0);
    spec.insert(QStringLiteral("skipBlankPages"), m_settings.skipBlankPages ? 1 : 0);
    spec.insert(QStringLiteral("enhanceMode"), PageEnhancer::normalizeEnhanceMode(m_settings.defaultEnhanceMode));
    saveScanProfile(spec);
}

void Backend::deleteScanProfile(const QString &profileId) {
    const QString cleanId = profileId.trimmed();
    for (int i = 0; i < m_settings.customScanProfiles.size(); ++i) {
        if (m_settings.customScanProfiles.at(i).id == cleanId) {
            const QString removedName = m_settings.customScanProfiles.at(i).name;
            m_settings.customScanProfiles.removeAt(i);
            if (m_settings.activeScanProfileId == cleanId)
                m_settings.activeScanProfileId.clear();
            persistSettings();
            emit settingsChanged();
            setStatus(tr("Removed scan preset \"%1\".").arg(removedName));
            return;
        }
    }
}

void Backend::refreshScanners() {
    m_discoveringScanners = true;
    emit discoveringScannersChanged();
    m_scanner.discoverDevices(false);
}

QString Backend::editableSourcePdfName() const {
    const QString src = m_workspace.editableSourcePdf();
    return src.isEmpty() ? QString() : QFileInfo(src).fileName();
}

bool Backend::canOverwriteSourcePdf() const {
    const QString src = m_workspace.editableSourcePdf();
    return !src.isEmpty() && QFileInfo::exists(src) &&
           m_workspace.pageCount() > 0 && documentCount() == 1;
}

void Backend::resetScanTargetState() {
    m_scanTargetMode = ScanTargetMode::Append;
    m_scanInsertCursor = -1;
    m_scanAttachToFollowing = false;
    m_scanReplaceTargetIndex = -1;
    m_scanReplaceDone = false;
    m_scanInsertedFirstIndex = -1;
}

void Backend::startScanWithTarget(ScanTargetMode mode, int targetIndex) {
    if (m_busy || m_scanner.isBusy())
        return;
    if (mode == ScanTargetMode::Append && m_awaitingBackSides) {
        scanBackSidesAndInterleave();
        return;
    }
    if (mode != ScanTargetMode::Append && (targetIndex < 0 || targetIndex >= m_workspace.pageCount()))
        return;
    if (m_settings.selectedScannerId.isEmpty()) {
        setError(tr("No scanner selected. Click Refresh Scanners or import a PDF."));
        return;
    }

    clearMessages();
    if (mode != ScanTargetMode::Append || m_activeBookletScan)
        clearDuplexAndBookletState();
    const bool useAdf = (m_settings.scanSource == QStringLiteral("ADF")) && m_currentOptions.hasAdf;
    const bool useHwDuplex = useAdf && m_settings.manualDuplexMode &&
                             m_currentOptions.hasHardwareDuplex &&
                             !m_currentOptions.adfDuplexOption.isEmpty();
    const QString sourceOption = useAdf
                                     ? (useHwDuplex ? m_currentOptions.adfDuplexOption : m_currentOptions.adfOption)
                                     : m_currentOptions.flatbedOption;
    const QString modeOption = (m_settings.scanMode == QStringLiteral("Gray"))
                                   ? m_currentOptions.grayOption
                                   : m_currentOptions.colorOption;

    resetScanTargetState();
    m_scanTargetMode = mode;
    if (mode == ScanTargetMode::InsertBefore) {
        m_scanInsertCursor = targetIndex;
        m_scanAttachToFollowing = true;
    } else if (mode == ScanTargetMode::InsertAfter) {
        m_scanInsertCursor = targetIndex + 1;
    } else if (mode == ScanTargetMode::ReplacePage) {
        m_scanReplaceTargetIndex = targetIndex;
        m_scanReplaceDone = false;
        m_scanInsertCursor = targetIndex + 1;
    }

    m_scanBatchStartIndex = (mode == ScanTargetMode::Append) ? m_workspace.pageCount() : 0;
    m_pendingBackFrontCount = -1;
    m_pendingBackStartIndex = 0;
    m_inBackSidesPass = false;
    m_backPassStreamedPageIds.clear();
    m_markFirstScannedPageNewDoc = false;
    m_pendingBookletReadyAfterAnalysis = false;
    m_scanningDuplexFronts = (mode == ScanTargetMode::Append) && m_settings.manualDuplexMode && useAdf && !useHwDuplex;
    m_streamedScanPaths.clear();
    m_streamedScanSnapshotPushed = false;
    m_streamedScannedTotal = 0;
    m_streamedSkippedBlanks = 0;
    m_scanFinishedWhileAnalyzing = false;
    m_pendingAiPrefetchAfterAnalysis = false;

    QString msg = useHwDuplex
                      ? tr("Starting 2-sided feeder scan...")
                      : (useAdf ? tr("Starting feeder scan...") : tr("Scanning flatbed page..."));
    if (mode == ScanTargetMode::ReplacePage)
        msg = tr("Scanning replacement for page %1...").arg(targetIndex + 1);
    else if (mode == ScanTargetMode::InsertBefore)
        msg = tr("Scanning page to insert before page %1...").arg(targetIndex + 1);
    else if (mode == ScanTargetMode::InsertAfter)
        msg = tr("Scanning page to insert after page %1...").arg(targetIndex + 1);

    setBusyState(true, msg);
    m_scanner.scanPages(m_settings.selectedScannerId, sourceOption, useAdf, modeOption,
                        m_settings.scanDpi, m_settings.pageSize, m_currentOptions, m_workDir.path());
}

void Backend::scan() {
    startScanWithTarget(ScanTargetMode::Append, -1);
}

Backend::BookletCaptureSpec Backend::resolveBookletCaptureSpec() const {
    BookletCaptureSpec spec;
    spec.useAdf = m_currentOptions.hasAdf;
    spec.useHwDuplex = spec.useAdf && m_currentOptions.hasHardwareDuplex &&
                       !m_currentOptions.adfDuplexOption.isEmpty();
    spec.scanningDuplexFronts = spec.useAdf && !spec.useHwDuplex;
    spec.sourceOption = spec.useAdf
                            ? (spec.useHwDuplex ? m_currentOptions.adfDuplexOption : m_currentOptions.adfOption)
                            : m_currentOptions.flatbedOption;
    spec.modeOption = (m_settings.scanMode == QStringLiteral("Gray") && m_currentOptions.supportsGray)
                          ? m_currentOptions.grayOption
                          : (m_currentOptions.supportsColor ? m_currentOptions.colorOption : m_currentOptions.grayOption);
    spec.dpi = nearestSupportedResolution(m_currentOptions.resolutions, 300);
    return spec;
}

void Backend::startBookletScan() {
    if (m_busy || m_scanner.isBusy())
        return;
    if (m_awaitingBackSides) {
        if (m_activeBookletScan) {
            scanBackSidesAndInterleave();
            return;
        }
        setError(tr("Finish or skip the pending back-side scan before starting a booklet scan."));
        emit bookletScanAborted();
        return;
    }
    if (m_settings.selectedScannerId.isEmpty()) {
        setError(tr("No scanner selected. Click Refresh Scanners or import a PDF."));
        emit bookletScanAborted();
        return;
    }

    clearMessages();
    resetScanTargetState();

    const BookletCaptureSpec spec = resolveBookletCaptureSpec();
    m_activeBookletScan = true;
    m_activeBookletDpi = spec.dpi;
    m_scanBatchStartIndex = m_workspace.pageCount();
    m_markFirstScannedPageNewDoc = !m_workspace.isEmpty();
    m_pendingBackFrontCount = -1;
    m_pendingBackStartIndex = 0;
    m_inBackSidesPass = false;
    m_backPassStreamedPageIds.clear();
    m_pendingBookletReadyAfterAnalysis = false;
    m_scanningDuplexFronts = spec.scanningDuplexFronts;
    m_streamedScanPaths.clear();
    m_streamedScanSnapshotPushed = false;
    m_streamedScannedTotal = 0;
    m_streamedSkippedBlanks = 0;
    m_scanFinishedWhileAnalyzing = false;
    m_pendingAiPrefetchAfterAnalysis = false;
    emit duplexStateChanged();

    const QString msg = spec.useHwDuplex
                            ? tr("Scanning booklet sheets (2-sided ADF)...")
                            : (spec.useAdf
                                   ? tr("Scanning booklet front sides via ADF...")
                                   : tr("Scanning booklet spread on flatbed..."));
    setBusyState(true, msg);
    m_scanner.scanPages(m_settings.selectedScannerId, spec.sourceOption, spec.useAdf, spec.modeOption,
                        spec.dpi, QStringLiteral("Auto"), m_currentOptions, m_workDir.path());
}

void Backend::scanInsertBefore(int index) {
    startScanWithTarget(ScanTargetMode::InsertBefore, index);
}

void Backend::scanInsertAfter(int index) {
    startScanWithTarget(ScanTargetMode::InsertAfter, index);
}

void Backend::scanReplacePage(int index) {
    startScanWithTarget(ScanTargetMode::ReplacePage, index);
}

void Backend::scanBackSidesAndInterleave() {
    if (m_busy || m_scanner.isBusy())
        return;
    if (m_workspace.isEmpty()) {
        setError(tr("Scan the front pages first before scanning the back sides."));
        return;
    }
    if (m_settings.selectedScannerId.isEmpty()) {
        setError(tr("No scanner selected."));
        return;
    }

    clearMessages();
    resetScanTargetState();
    const bool useAdf = m_activeBookletScan
                            ? m_currentOptions.hasAdf
                            : ((m_settings.scanSource == QStringLiteral("ADF")) && m_currentOptions.hasAdf);
    const QString sourceOption = useAdf ? m_currentOptions.adfOption : m_currentOptions.flatbedOption;
    const QString modeOption = (m_settings.scanMode == QStringLiteral("Gray"))
                                   ? m_currentOptions.grayOption
                                   : m_currentOptions.colorOption;
    const int dpi = m_activeBookletScan ? m_activeBookletDpi : m_settings.scanDpi;
    const QString pageSz = m_activeBookletScan ? QStringLiteral("Auto") : m_settings.pageSize;

    if (m_awaitingBackSides && m_duplexFrontCount > 0) {
        m_pendingBackStartIndex = qBound(0, m_duplexStartIndex, m_workspace.pageCount());
        m_pendingBackFrontCount = qMin(m_duplexFrontCount, m_workspace.pageCount() - m_pendingBackStartIndex);
    } else {
        const QList<DocRange> ranges = m_workspace.computeDocumentRanges();
        const int docIdx = m_workspace.activeDocumentIndex();
        if (docIdx >= 0 && docIdx < ranges.size() &&
            ranges.at(docIdx).endPage == m_workspace.pageCount() - 1) {
            m_pendingBackStartIndex = ranges.at(docIdx).startPage;
            m_pendingBackFrontCount = ranges.at(docIdx).endPage - ranges.at(docIdx).startPage + 1;
        } else {
            m_pendingBackStartIndex = 0;
            m_pendingBackFrontCount = m_workspace.pageCount();
        }
    }
    if (m_pendingBackFrontCount <= 0) {
        clearDuplexAndBookletState();
        setError(tr("Scan the front pages first before scanning the back sides."));
        return;
    }
    m_inBackSidesPass = true;
    m_backPassStreamedPageIds.clear();
    m_markFirstScannedPageNewDoc = false;
    m_pendingBookletReadyAfterAnalysis = false;
    m_scanningDuplexFronts = false;
    m_streamedScanPaths.clear();
    m_streamedScanSnapshotPushed = false;
    m_streamedScannedTotal = 0;
    m_streamedSkippedBlanks = 0;
    m_scanFinishedWhileAnalyzing = false;
    m_pendingAiPrefetchAfterAnalysis = false;
    setBusyState(true, m_activeBookletScan ? tr("Scanning booklet back sides...") : tr("Scanning back sides..."));
    m_scanner.scanPages(m_settings.selectedScannerId, sourceOption, useAdf, modeOption,
                        dpi, pageSz, m_currentOptions, m_workDir.path());
}

void Backend::skipBackSides() {
    if (!m_awaitingBackSides)
        return;
    clearDuplexAndBookletState();
    scheduleBackgroundAiPrefetch();
}

void Backend::cancelOperation() {
    if (m_scanner.isBusy())
        m_scanner.cancel();
}

void Backend::openImportDialog() {
    clearMessages();
    m_pendingImportInsertIndex = -1;
    m_pendingImportAttachToFollowing = false;
    m_pickerPurpose = PickerPurpose::ImportFiles;
    m_picker->pickImportFiles(tr("Import PDF or Images"));
}

void Backend::openImportInsertBefore(int index) {
    if (m_busy || index < 0 || index >= m_workspace.pageCount())
        return;
    clearMessages();
    m_pendingImportInsertIndex = index;
    m_pendingImportAttachToFollowing = true;
    m_pickerPurpose = PickerPurpose::ImportFiles;
    m_picker->pickImportFiles(tr("Import PDF or Images Before Page %1").arg(index + 1));
}

void Backend::openImportInsertAfter(int index) {
    if (m_busy || index < 0 || index >= m_workspace.pageCount())
        return;
    clearMessages();
    m_pendingImportInsertIndex = index + 1;
    m_pendingImportAttachToFollowing = false;
    m_pickerPurpose = PickerPurpose::ImportFiles;
    m_picker->pickImportFiles(tr("Import PDF or Images After Page %1").arg(index + 1));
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
    m_pendingImportInsertIndex = -1;
    m_pendingImportAttachToFollowing = false;
    importLocalFilesAt(paths, -1, false);
}

void Backend::importLocalFilesAt(const QStringList &paths, int insertIndex, bool attachToFollowing) {
    if (m_busy || paths.isEmpty())
        return;
    clearMessages();

    struct ImportedChunk {
        QStringList imagePaths;
        QString snapshotPdfPath;
        QHash<int, QString> pageTexts;
        QHash<int, bool> hasTextMap;
    };

    const QString workPath = m_workDir.path();
    const bool wasEmptyAtDispatch = m_workspace.isEmpty();
    const QString singleOrigPdf = (wasEmptyAtDispatch && paths.size() == 1 &&
                                   paths.first().endsWith(QStringLiteral(".pdf"), Qt::CaseInsensitive))
                                      ? QFileInfo(paths.first()).absoluteFilePath()
                                      : QString();
    const QString langCopy = m_settings.ocrLanguage.trimmed().isEmpty()
                                 ? Archiver::detectDefaultOcrLang()
                                 : m_settings.ocrLanguage.trimmed();
    const int wsGen = m_workspaceGeneration.load();

    startWorker(tr("Importing pages..."), [this, paths, workPath, singleOrigPdf, langCopy,
                                           insertIndex, attachToFollowing, wsGen]() {
        QList<ImportedChunk> chunks;
        QString error;
        const QString stamp = QDateTime::currentMSecsSinceEpoch() > 0
                                  ? QString::number(QDateTime::currentMSecsSinceEpoch())
                                  : QStringLiteral("0");

        auto cleanupChunks = [](const QList<ImportedChunk> &list) {
            for (const ImportedChunk &c : list) {
                if (!c.snapshotPdfPath.isEmpty())
                    QFile::remove(c.snapshotPdfPath);
                for (const QString &img : c.imagePaths) {
                    if (!img.isEmpty())
                        QFile::remove(img);
                }
            }
        };

        for (int fIdx = 0; fIdx < paths.size(); ++fIdx) {
            if (m_shuttingDown.load())
                break;
            const QString &path = paths.at(fIdx);
            const QFileInfo info(path);
            if (!info.exists() || !info.isFile()) {
                error = tr("File not found: %1").arg(path);
                break;
            }
            if (path.endsWith(QStringLiteral(".pdf"), Qt::CaseInsensitive)) {
                const QString snapshotPdf = workPath + QStringLiteral("/srcpdf_%1_%2.pdf").arg(stamp).arg(fIdx);
                if (!Archiver::copyFileAtomically(path, snapshotPdf, true, &error))
                    break;
                QStringList pdfImgs;
                if (!Archiver::renderPdfPages(snapshotPdf, workPath, 300, &pdfImgs, &error)) {
                    QFile::remove(snapshotPdf);
                    break;
                }
                const QHash<int, QString> texts = Archiver::extractPdfPagesText(snapshotPdf, pdfImgs.size());
                QHash<int, bool> hasText;
                for (auto it = texts.cbegin(); it != texts.cend(); ++it) {
                    if (!it.value().trimmed().isEmpty())
                        hasText.insert(it.key(), true);
                }
                chunks.append(ImportedChunk{pdfImgs, snapshotPdf, texts, hasText});
            } else {
                const QString ext = info.suffix().isEmpty() ? QStringLiteral("png") : info.suffix();
                const QString copyPath = workPath + QStringLiteral("/import_%1_%2.%3")
                                                        .arg(stamp)
                                                        .arg(fIdx)
                                                        .arg(ext);
                if (!QFile::copy(path, copyPath)) {
                    error = tr("Unable to read image: %1").arg(path);
                    break;
                }
                chunks.append(ImportedChunk{{copyPath}, {}, {}, {}});
            }
        }

        if (m_shuttingDown.load()) {
            cleanupChunks(chunks);
            return;
        }

        QMetaObject::invokeMethod(this, [this, chunks, cleanupChunks, error, singleOrigPdf, langCopy,
                                         insertIndex, attachToFollowing, wsGen]() {
            setBusyState(false);
            if (m_shuttingDown.load() || wsGen != m_workspaceGeneration.load()) {
                cleanupChunks(chunks);
                return;
            }
            if (!error.isEmpty()) {
                cleanupChunks(chunks);
                setError(error);
                return;
            }
            if (chunks.isEmpty())
                return;

            m_pipelineArmed = true;
            m_pipelineWasArmed = true;

            const bool wasEmpty = m_workspace.isEmpty();
            m_workspace.pushUndoSnapshot();
            int cursor = (insertIndex >= 0 && insertIndex <= m_workspace.pageCount())
                             ? insertIndex
                             : m_workspace.pageCount();
            bool attachFirst = !wasEmpty && attachToFollowing && (cursor < m_workspace.pageCount());
            int firstAddedIdx = -1;
            int totalAdded = 0;
            QList<PageItem> allAdded;

            for (const ImportedChunk &chunk : chunks) {
                const QList<PageItem> added = m_workspace.insertImagePaths(
                    cursor, chunk.imagePaths, 300, chunk.snapshotPdfPath, {},
                    false, chunk.hasTextMap, attachFirst);
                if (!added.isEmpty()) {
                    if (firstAddedIdx < 0)
                        firstAddedIdx = cursor;
                    cursor += added.size();
                    totalAdded += added.size();
                    attachFirst = false;
                    for (const PageItem &item : added) {
                        allAdded.append(item);
                        const QString pdfTxt = chunk.pageTexts.value(item.sourcePdfPage).trimmed();
                        if (!pdfTxt.isEmpty())
                            m_pageOcrCache.insert(AiNamer::pageOcrCacheKey(item, langCopy), pdfTxt);
                    }
                }
            }

            if (allAdded.isEmpty()) {
                cleanupChunks(chunks);
                return;
            }

            if (wasEmpty && !singleOrigPdf.isEmpty() && chunks.size() == 1 &&
                !chunks.first().snapshotPdfPath.isEmpty()) {
                m_workspace.setEditableSourcePdf(singleOrigPdf, chunks.first().snapshotPdfPath);
                m_workspace.setUnmodifiedSourcePdf(chunks.first().snapshotPdfPath);
            }
            if (m_awaitingBackSides || m_activeBookletScan)
                clearDuplexAndBookletState();
            m_workspace.setSelectedPageIndex(wasEmpty ? 0 : firstAddedIdx);
            notifyWorkspaceChanged(NotifyAllDoc);

            for (const PageItem &item : allAdded)
                enqueueBackgroundWorkForPage(item);
            setStatus(tr("Imported %n pages.", "", totalAdded));
            scheduleBackgroundAiPrefetch();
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
    m_settings.selectedScannerId = devices.isEmpty() ? QString() : devices.first().id;
    m_currentOptions = opts;
    m_scannerProbed = !devices.isEmpty();
    emit scannersChanged();
    emit scannerSelectionChanged();
    emit scannerOptionsChanged();
}

void Backend::setAwaitingBackSidesForTesting(int frontCount) {
    m_awaitingBackSides = frontCount > 0;
    m_duplexStartIndex = 0;
    m_duplexFrontCount = qMax(0, frontCount);
    emit duplexStateChanged();
}

void Backend::interleaveBacksForTesting(int frontCount, bool reverseBacks) {
    m_workspace.pushUndoSnapshot();
    m_workspace.interleaveBacks(frontCount, reverseBacks);
    notifyWorkspaceChanged(NotifyPages | NotifyDocuments | NotifyNaming | NotifyHistory | SyncProvider);
}

void Backend::applySplitsForTesting(const QList<AiDocSplit> &splits) {
    m_workspace.applyDocumentSplits(splits);
    notifyWorkspaceChanged(NotifyPages | NotifyDocuments | NotifyNaming | NotifySubfolder | NotifyHistory | NotifyState);
}

bool Backend::applyAiSuggestionForTesting(const AiSuggestion &suggestion, bool automatic) {
    if (m_workspace.isEmpty())
        return false;
    return applyAiSuggestionToAnchor(m_workspace.activeDocAnchorId(), suggestion, automatic);
}

void Backend::simulateStreamedScanForTesting(const QStringList &paths) {
    m_streamedScanPaths.clear();
    m_streamedScanSnapshotPushed = false;
    for (const QString &p : paths)
        handleStreamedPage(p, m_settings.scanDpi, false);
    m_streamedScanPaths.clear();
    m_streamedScanSnapshotPushed = false;
}

QVariantMap Backend::resolveBookletScanParamsForTesting() const {
    const BookletCaptureSpec spec = resolveBookletCaptureSpec();
    QVariantMap out;
    out.insert(QStringLiteral("useAdf"), spec.useAdf);
    out.insert(QStringLiteral("useHwDuplex"), spec.useHwDuplex);
    out.insert(QStringLiteral("scanningDuplexFronts"), spec.scanningDuplexFronts);
    out.insert(QStringLiteral("dpi"), spec.dpi);
    out.insert(QStringLiteral("autoDeskew"), true);
    out.insert(QStringLiteral("autoCrop"), false);
    out.insert(QStringLiteral("skipBlankPages"), false);
    out.insert(QStringLiteral("enhanceMode"), QStringLiteral("none"));
    return out;
}

void Backend::simulateBookletScanForTesting(const QStringList &paths) {
    const BookletCaptureSpec spec = resolveBookletCaptureSpec();
    m_activeBookletScan = true;
    m_activeBookletDpi = spec.dpi;
    m_scanBatchStartIndex = m_workspace.pageCount();
    m_markFirstScannedPageNewDoc = !m_workspace.isEmpty();
    m_pendingBackFrontCount = -1;
    m_pendingBackStartIndex = 0;
    m_inBackSidesPass = false;
    m_backPassStreamedPageIds.clear();
    m_pendingBookletReadyAfterAnalysis = false;
    m_scanningDuplexFronts = false;
    m_streamedScanPaths.clear();
    m_streamedScanSnapshotPushed = false;
    m_streamedScannedTotal = 0;
    m_streamedSkippedBlanks = 0;
    resetScanTargetState();
    m_pipelineArmed = true;
    m_pipelineWasArmed = true;

    for (const QString &p : paths)
        handleStreamedPage(p, m_activeBookletDpi, true);

    m_streamedScanPaths.clear();
    m_streamedScanSnapshotPushed = false;
    m_markFirstScannedPageNewDoc = false;
    m_activeBookletScan = false;
    emit duplexStateChanged();
    if (m_analyzeRunning > 0 || !m_analyzeQueue.isEmpty())
        m_pendingBookletReadyAfterAnalysis = true;
    else if (canUnfoldBooklet())
        emit bookletScanReady();
}

void Backend::setScanPassStateForTesting(bool isBooklet, bool duplexFronts, bool backPass) {
    resetScanTargetState();
    clearMessages();
    m_streamedScanPaths.clear();
    m_streamedScanSnapshotPushed = false;
    m_streamedScannedTotal = 0;
    m_streamedSkippedBlanks = 0;
    m_scanFinishedWhileAnalyzing = false;
    m_pendingAiPrefetchAfterAnalysis = false;
    m_pendingBookletReadyAfterAnalysis = false;
    m_pipelineArmed = true;
    m_pipelineWasArmed = true;

    if (!backPass) {
        m_activeBookletScan = isBooklet;
        m_activeBookletDpi = 300;
        m_scanBatchStartIndex = m_workspace.pageCount();
        m_markFirstScannedPageNewDoc = isBooklet && !m_workspace.isEmpty();
        m_scanningDuplexFronts = duplexFronts;
        m_pendingBackFrontCount = -1;
        m_pendingBackStartIndex = 0;
        m_inBackSidesPass = false;
        m_backPassStreamedPageIds.clear();
        emit duplexStateChanged();
        return;
    }

    if (m_awaitingBackSides && m_duplexFrontCount > 0) {
        m_pendingBackStartIndex = qBound(0, m_duplexStartIndex, m_workspace.pageCount());
        m_pendingBackFrontCount = qMin(m_duplexFrontCount, m_workspace.pageCount() - m_pendingBackStartIndex);
    } else {
        m_pendingBackStartIndex = 0;
        m_pendingBackFrontCount = m_workspace.pageCount();
    }
    m_inBackSidesPass = true;
    m_backPassStreamedPageIds.clear();
    m_markFirstScannedPageNewDoc = false;
    m_scanningDuplexFronts = false;
    if (isBooklet)
        m_activeBookletScan = true;
    emit duplexStateChanged();
}

void Backend::simulateScannerPageForTesting(const QString &path, int dpi, bool enqueueBackground) {
    m_pipelineArmed = true;
    m_pipelineWasArmed = true;
    handleStreamedPage(path, dpi, enqueueBackground);
}

void Backend::simulateScannerCompletedForTesting(const QStringList &paths) {
    onScannerCompleted(paths);
}

void Backend::simulateScannerFailedForTesting(const QString &error) {
    onScannerFailed(error);
}

void Backend::simulateScannerCancelledForTesting() {
    onScannerCancelled();
}

void Backend::simulateTargetedScanForTesting(const QStringList &paths, int mode, int targetIndex) {
    ScanTargetMode targetMode = ScanTargetMode::Append;
    if (mode == 1)
        targetMode = ScanTargetMode::InsertBefore;
    else if (mode == 2)
        targetMode = ScanTargetMode::InsertAfter;
    else if (mode == 3)
        targetMode = ScanTargetMode::ReplacePage;

    resetScanTargetState();
    m_scanTargetMode = targetMode;
    m_scanAttachToFollowing = (targetMode == ScanTargetMode::InsertBefore);
    m_scanReplaceTargetIndex = (targetMode == ScanTargetMode::ReplacePage) ? targetIndex : -1;
    m_scanReplaceDone = false;
    if (targetMode == ScanTargetMode::InsertBefore)
        m_scanInsertCursor = targetIndex;
    else if (targetMode == ScanTargetMode::InsertAfter || targetMode == ScanTargetMode::ReplacePage)
        m_scanInsertCursor = targetIndex + 1;

    simulateStreamedScanForTesting(paths);
    resetScanTargetState();
}

void Backend::setPreOcrPdfForTesting(int pageId, const QString &pdfPath) {
    const int idx = m_workspace.indexOfPageId(pageId);
    if (idx < 0)
        return;
    const PageItem &p = m_workspace.pages().at(idx);
    const QString key = preOcrCacheKey(p, m_settings.ocrOptionsForPage(p, 1));
    m_pagePreOcrPdfCache.insert(key, pdfPath);
    emit preOcrChanged();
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

void Backend::addImportedImagePaths(const QStringList &imagePaths, int dpi, const QString &sourcePdfPath,
                                    const QString &enhanceMode) {
    if (imagePaths.isEmpty())
        return;
    const int prevCount = m_workspace.pageCount();
    m_workspace.appendImagePaths(imagePaths, dpi, sourcePdfPath, enhanceMode, true);
    if (m_workspace.selectedPageIndex() < 0)
        m_workspace.setSelectedPageIndex(0);
    else
        m_workspace.setSelectedPageIndex(prevCount);
    notifyWorkspaceChanged(NotifyAllDoc);
}

bool Backend::canSplitAtSelected() const {
    const int idx = m_workspace.selectedPageIndex();
    return idx > 0 && idx < m_workspace.pageCount();
}

bool Backend::selectedStartsNewDoc() const {
    const int idx = m_workspace.selectedPageIndex();
    if (idx <= 0 || idx >= m_workspace.pageCount())
        return false;
    return m_workspace.pages().at(idx).startsNewDoc;
}

QString Backend::selectedPreviewUrl() const {
    const int idx = m_workspace.selectedPageIndex();
    if (idx < 0 || idx >= m_workspace.pageCount())
        return {};
    const PageItem &item = m_workspace.pages().at(idx);
    const double angle = PageEnhancer::clampFineAngle(item.fineAngle);
    const QString enh = PageEnhancer::normalizeEnhanceMode(item.enhanceMode);
    const QString cropQuery = PageEnhancer::formatCropQuery(item.cropRect);
    const QString cropParam = cropQuery.isEmpty() ? QStringLiteral("none") : cropQuery;
    const QString redactQuery = PageEnhancer::formatRedactionsQuery(item.redactions);
    const QString redactParam = redactQuery.isEmpty() ? QStringLiteral("none") : redactQuery;
    return QStringLiteral("image://page/%1?rot=%2&angle=%3&enh=%4&thumb=0&v=%5&crop=%6&redact=%7")
        .arg(item.id)
        .arg(item.rotation)
        .arg(QString::number(angle, 'f', 1))
        .arg(enh)
        .arg(m_workspace.revision())
        .arg(cropParam, redactParam);
}

QString Backend::selectedUncroppedPreviewUrl() const {
    const int idx = m_workspace.selectedPageIndex();
    if (idx < 0 || idx >= m_workspace.pageCount())
        return {};
    const PageItem &item = m_workspace.pages().at(idx);
    const double angle = PageEnhancer::clampFineAngle(item.fineAngle);
    const QString enh = PageEnhancer::normalizeEnhanceMode(item.enhanceMode);
    const QString redactQuery = PageEnhancer::formatRedactionsQuery(item.redactions);
    const QString redactParam = redactQuery.isEmpty() ? QStringLiteral("none") : redactQuery;
    return QStringLiteral("image://page/%1?rot=%2&angle=%3&enh=%4&thumb=0&crop=none&redact=%5")
        .arg(item.id)
        .arg(item.rotation)
        .arg(QString::number(angle, 'f', 1))
        .arg(enh, redactParam);
}

QString Backend::selectedUnredactedPreviewUrl() const {
    const int idx = m_workspace.selectedPageIndex();
    if (idx < 0 || idx >= m_workspace.pageCount())
        return {};
    const PageItem &item = m_workspace.pages().at(idx);
    const double angle = PageEnhancer::clampFineAngle(item.fineAngle);
    const QString enh = PageEnhancer::normalizeEnhanceMode(item.enhanceMode);
    const QString cropQuery = PageEnhancer::formatCropQuery(item.cropRect);
    const QString cropParam = cropQuery.isEmpty() ? QStringLiteral("none") : cropQuery;
    return QStringLiteral("image://page/%1?rot=%2&angle=%3&enh=%4&thumb=0&crop=%5&redact=none")
        .arg(item.id)
        .arg(item.rotation)
        .arg(QString::number(angle, 'f', 1))
        .arg(enh, cropParam);
}

int Backend::selectedPageRotation() const {
    const int idx = m_workspace.selectedPageIndex();
    if (idx < 0 || idx >= m_workspace.pageCount())
        return 0;
    return m_workspace.pages().at(idx).rotation;
}

double Backend::selectedPageFineAngle() const {
    const int idx = m_workspace.selectedPageIndex();
    if (idx < 0 || idx >= m_workspace.pageCount())
        return 0.0;
    return PageEnhancer::clampFineAngle(m_workspace.pages().at(idx).fineAngle);
}

QString Backend::selectedPageEnhanceMode() const {
    const int idx = m_workspace.selectedPageIndex();
    if (idx < 0 || idx >= m_workspace.pageCount())
        return QStringLiteral("none");
    return PageEnhancer::normalizeEnhanceMode(m_workspace.pages().at(idx).enhanceMode);
}

bool Backend::selectedPageHasEnhancement() const {
    return std::abs(selectedPageFineAngle()) >= 0.05 ||
           selectedPageEnhanceMode() != QStringLiteral("none");
}

QRectF Backend::selectedPageCropRect() const {
    const int idx = m_workspace.selectedPageIndex();
    if (idx < 0 || idx >= m_workspace.pageCount())
        return QRectF(0.0, 0.0, 1.0, 1.0);
    const QRectF r = PageEnhancer::normalizeCropRect(m_workspace.pages().at(idx).cropRect);
    return r.isNull() ? QRectF(0.0, 0.0, 1.0, 1.0) : r;
}

bool Backend::selectedPageHasCrop() const {
    const int idx = m_workspace.selectedPageIndex();
    if (idx < 0 || idx >= m_workspace.pageCount())
        return false;
    return PageEnhancer::hasCrop(m_workspace.pages().at(idx).cropRect);
}

QVariantList Backend::selectedPageRedactions() const {
    QVariantList list;
    const int idx = m_workspace.selectedPageIndex();
    if (idx < 0 || idx >= m_workspace.pageCount())
        return list;
    const QList<QRectF> rects = PageEnhancer::normalizeRedactions(m_workspace.pages().at(idx).redactions);
    list.reserve(rects.size());
    for (const QRectF &r : rects) {
        QVariantMap m;
        m.insert(QStringLiteral("x"), r.x());
        m.insert(QStringLiteral("y"), r.y());
        m.insert(QStringLiteral("width"), r.width());
        m.insert(QStringLiteral("height"), r.height());
        list.append(m);
    }
    return list;
}

bool Backend::selectedPageHasRedactions() const {
    const int idx = m_workspace.selectedPageIndex();
    if (idx < 0 || idx >= m_workspace.pageCount())
        return false;
    return !PageEnhancer::normalizeRedactions(m_workspace.pages().at(idx).redactions).isEmpty();
}

QSize Backend::orientedPagePixelSize(const PageItem &page) const {
    QSize nat = m_pagePixelSizeCache.value(page.id);
    if (!nat.isValid() && !page.imagePath.isEmpty()) {
        QImageReader reader(page.imagePath);
        reader.setAutoTransform(true);
        nat = reader.size();
        if (nat.isValid())
            m_pagePixelSizeCache.insert(page.id, nat);
    }
    if (!nat.isValid())
        return {};
    const int rotMod180 = ((page.rotation % 180) + 180) % 180;
    return (rotMod180 == 90) ? QSize(nat.height(), nat.width()) : nat;
}

double Backend::selectedPageWidthMm() const {
    const int idx = m_workspace.selectedPageIndex();
    if (idx < 0 || idx >= m_workspace.pageCount())
        return 210.0;
    const PageItem &page = m_workspace.pages().at(idx);
    const QSize px = orientedPagePixelSize(page);
    if (!px.isValid())
        return 210.0;
    const int dpi = page.dpi > 0 ? page.dpi : 300;
    return px.width() * 25.4 / dpi;
}

double Backend::selectedPageHeightMm() const {
    const int idx = m_workspace.selectedPageIndex();
    if (idx < 0 || idx >= m_workspace.pageCount())
        return 297.0;
    const PageItem &page = m_workspace.pages().at(idx);
    const QSize px = orientedPagePixelSize(page);
    if (!px.isValid())
        return 297.0;
    const int dpi = page.dpi > 0 ? page.dpi : 300;
    return px.height() * 25.4 / dpi;
}

int Backend::activeDocPageCount() const {
    const QList<DocRange> ranges = m_workspace.computeDocumentRanges();
    const int docIdx = m_workspace.activeDocumentIndex();
    if (docIdx < 0 || docIdx >= ranges.size())
        return 0;
    const DocRange &r = ranges.at(docIdx);
    return r.endPage - r.startPage + 1;
}

QString Backend::activeDocFingerprint() const {
    const QList<DocRange> ranges = m_workspace.computeDocumentRanges();
    const int docIdx = m_workspace.activeDocumentIndex();
    if (docIdx < 0 || docIdx >= ranges.size())
        return {};
    const DocRange &r = ranges.at(docIdx);
    const auto &pages = m_workspace.pages();
    if (r.startPage < 0 || r.endPage >= pages.size() || r.startPage > r.endPage)
        return {};
    return QStringLiteral("%1:%2:%3")
        .arg(pages.at(r.startPage).id)
        .arg(pages.at(r.endPage).id)
        .arg(r.endPage - r.startPage + 1);
}

void Backend::selectPage(int index) {
    const int prevDoc = m_workspace.activeDocumentIndex();
    const bool samePage = (!m_workspace.isEmpty() && index == m_workspace.selectedPageIndex());
    m_workspace.setSelectedPageIndex(index);
    const int nextDoc = m_workspace.activeDocumentIndex();
    emit selectedPageChanged();
    emit mergeStateChanged();
    if (!samePage) {
        emit documentsChanged();
        if (prevDoc != nextDoc) {
            emit namingChanged();
            emit subfolderChanged();
        }
    }
}

void Backend::selectDocument(int docIndex) {
    const QList<DocRange> ranges = m_workspace.computeDocumentRanges();
    if (docIndex < 0 || docIndex >= ranges.size())
        return;
    selectPage(ranges.at(docIndex).startPage);
}

void Backend::toggleSplitAtPage(int index) {
    if (!m_workspace.toggleSplitAtPage(index))
        return;
    notifyWorkspaceChanged(NotifyPages | NotifyDocuments | NotifyNaming | NotifySubfolder | NotifyHistory | NotifyState);
}

void Backend::clearAllSplits() {
    if (!m_workspace.clearAllSplits())
        return;
    notifyWorkspaceChanged(NotifyPages | NotifyDocuments | NotifyNaming | NotifySubfolder | NotifyHistory | NotifyState);
}

void Backend::rotatePage(int index, int deltaDegrees) {
    if (!m_workspace.rotatePage(index, deltaDegrees))
        return;
    notifyWorkspaceChanged(NotifyPages | NotifySelected | NotifyHistory | NotifyState | NotifyPreOcr | SyncProvider);
    if (m_pipelineArmed)
        enqueueBackgroundWorkForPage(m_workspace.pages().at(index));
}

void Backend::setPageFineAngle(int index, double degrees) {
    if (!m_workspace.setPageFineAngle(index, degrees))
        return;
    int flags = NotifyPages | NotifyHistory | NotifyState | NotifyPreOcr | SyncProvider;
    if (index == m_workspace.selectedPageIndex())
        flags |= NotifySelected;
    notifyWorkspaceChanged(flags);
    if (m_pipelineArmed)
        enqueueBackgroundWorkForPage(m_workspace.pages().at(index));
}

void Backend::nudgePageFineAngle(int index, double deltaDegrees) {
    if (index < 0 || index >= m_workspace.pageCount())
        return;
    setPageFineAngle(index, m_workspace.pages().at(index).fineAngle + deltaDegrees);
}

void Backend::setPageEnhanceMode(int index, const QString &mode) {
    if (!m_workspace.setPageEnhanceMode(index, mode))
        return;
    int flags = NotifyPages | NotifyHistory | NotifyState | NotifyPreOcr | SyncProvider;
    if (index == m_workspace.selectedPageIndex())
        flags |= NotifySelected;
    notifyWorkspaceChanged(flags);
    if (m_pipelineArmed)
        enqueueBackgroundWorkForPage(m_workspace.pages().at(index));
}

void Backend::applyEnhanceModeToAll(const QString &mode) {
    if (!m_workspace.applyEnhanceModeToAll(mode))
        return;
    notifyWorkspaceChanged(NotifyPages | NotifySelected | NotifyHistory | NotifyState | NotifyPreOcr | SyncProvider);
    if (m_pipelineArmed)
        enqueueBackgroundWorkForAllPages();
    setStatus(tr("Applied enhancement to all pages."));
}

void Backend::resetPageEnhancements(int index) {
    if (!m_workspace.resetPageEnhancements(index))
        return;
    int flags = NotifyPages | NotifyHistory | NotifyState | NotifyPreOcr | SyncProvider;
    if (index == m_workspace.selectedPageIndex())
        flags |= NotifySelected;
    notifyWorkspaceChanged(flags);
    if (m_pipelineArmed)
        enqueueBackgroundWorkForPage(m_workspace.pages().at(index));
}

void Backend::autoDeskewPage(int index) {
    if (m_busy || index < 0 || index >= m_workspace.pageCount())
        return;
    clearMessages();
    const PageItem target = m_workspace.pages().at(index);
    const int pageNumber = index + 1;
    const int wsGen = m_workspaceGeneration.load();

    startWorker(tr("Detecting skew..."), [this, target, pageNumber, wsGen]() {
        const PageAnalysisResult res = PageEnhancer::analyzePageFile(target.imagePath, target.rotation, true, false);
        const double detected = PageEnhancer::clampFineAngle(res.skewAngle);

        QMetaObject::invokeMethod(this, [this, targetId = target.id, pageNumber, detected, wsGen]() {
            setBusyState(false);
            if (m_shuttingDown.load() || wsGen != m_workspaceGeneration.load())
                return;
            const int curIdx = m_workspace.indexOfPageId(targetId);
            if (curIdx < 0)
                return;
            if (std::abs(detected) < 0.05) {
                if (std::abs(m_workspace.pages().at(curIdx).fineAngle) >= 0.05) {
                    setPageFineAngle(curIdx, 0.0);
                    setStatus(tr("Reset tilt on page %1.").arg(pageNumber));
                } else {
                    m_workspace.setPageFineAngle(curIdx, 0.0);
                    if (m_pipelineArmed)
                        enqueueBackgroundWorkForPage(m_workspace.pages().at(curIdx));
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
    if (m_busy || m_workspace.isEmpty())
        return;
    clearMessages();
    const QList<PageItem> snapshot = m_workspace.pages();
    const int wsGen = m_workspaceGeneration.load();

    startWorker(tr("Auto-deskewing pages..."), [this, snapshot, wsGen]() {
        QHash<int, double> angles;
        for (const PageItem &p : snapshot) {
            if (m_shuttingDown.load())
                return;
            const PageAnalysisResult res = PageEnhancer::analyzePageFile(p.imagePath, p.rotation, true, false);
            angles.insert(p.id, PageEnhancer::clampFineAngle(res.skewAngle));
        }

        QMetaObject::invokeMethod(this, [this, angles, wsGen]() {
            setBusyState(false);
            if (m_shuttingDown.load() || wsGen != m_workspaceGeneration.load())
                return;
            const QList<int> changedIndices = m_workspace.applyFineAngles(angles);
            if (changedIndices.isEmpty()) {
                if (m_settings.ocrDeskew && m_pipelineArmed)
                    enqueueBackgroundWorkForAllPages();
                setStatus(tr("All pages are already straight."));
                return;
            }
            notifyWorkspaceChanged(NotifyPages | NotifySelected | NotifyHistory | NotifyState | NotifyPreOcr | SyncProvider);
            if (m_pipelineArmed) {
                const auto &pages = m_workspace.pages();
                for (int idx : changedIndices)
                    enqueueBackgroundWorkForPage(pages.at(idx));
            }
            setStatus(tr("Straightened %n pages.", "", changedIndices.size()));
        }, Qt::QueuedConnection);
    });
}

void Backend::finishCropUpdate(const QList<int> &changedIndices) {
    if (changedIndices.isEmpty())
        return;
    notifyWorkspaceChanged(NotifyPages | NotifySelected | NotifyHistory | NotifyState | NotifyPreOcr | SyncProvider);
    if (m_pipelineArmed) {
        const auto &pages = m_workspace.pages();
        for (int idx : changedIndices)
            enqueueBackgroundWorkForPage(pages.at(idx));
    }
}

void Backend::setPageCropRect(int index, double x, double y, double width, double height) {
    if (!m_workspace.setPageCropRect(index, QRectF(x, y, width, height)))
        return;
    finishCropUpdate({index});
}

void Backend::resetPageCrop(int index) {
    if (!m_workspace.resetPageCrop(index))
        return;
    finishCropUpdate({index});
}

void Backend::applyCropRectToActiveDoc(double x, double y, double width, double height) {
    if (m_workspace.isEmpty())
        return;
    const QList<int> changedIndices =
        m_workspace.applyCropRectToDocument(m_workspace.activeDocumentIndex(), QRectF(x, y, width, height));
    if (changedIndices.isEmpty())
        return;
    finishCropUpdate(changedIndices);
    setStatus(tr("Applied crop to current document."));
}

void Backend::applyCropRectToAll(double x, double y, double width, double height) {
    if (m_workspace.isEmpty())
        return;
    const QList<int> changedIndices = m_workspace.applyCropRectToAll(QRectF(x, y, width, height));
    if (changedIndices.isEmpty())
        return;
    finishCropUpdate(changedIndices);
    setStatus(tr("Applied crop to all pages."));
}

void Backend::autoCropPage(int index) {
    if (m_busy || index < 0 || index >= m_workspace.pageCount())
        return;
    clearMessages();
    const PageItem target = m_workspace.pages().at(index);
    const int pageNumber = index + 1;
    const int wsGen = m_workspaceGeneration.load();

    startWorker(tr("Auto-cropping page..."), [this, target, pageNumber, wsGen]() {
        const PageAnalysisResult res =
            PageEnhancer::analyzePageFile(target.imagePath, target.rotation, false, false, true, target.fineAngle,
                                          target.dpi);
        const QRectF detected = PageEnhancer::normalizeCropRect(res.cropRect);
        const double detectedAngle = PageEnhancer::clampFineAngle(res.skewAngle);

        QMetaObject::invokeMethod(this, [this, targetId = target.id, pageNumber, detected, detectedAngle, wsGen]() {
            setBusyState(false);
            if (m_shuttingDown.load() || wsGen != m_workspaceGeneration.load())
                return;
            const int curIdx = m_workspace.indexOfPageId(targetId);
            if (curIdx < 0)
                return;
            if (!PageEnhancer::hasCrop(detected)) {
                setStatus(tr("No smaller document edges detected on page %1.").arg(pageNumber));
                return;
            }
            const double curAngle = m_workspace.pages().at(curIdx).fineAngle;
            const double targetAngle = (std::abs(curAngle) < 0.05 && std::abs(detectedAngle) >= 0.2)
                                           ? detectedAngle
                                           : curAngle;
            if (m_workspace.setPageCropAndAngle(curIdx, detected, targetAngle))
                finishCropUpdate({curIdx});
            setStatus(tr("Auto-cropped page %1.").arg(pageNumber));
        }, Qt::QueuedConnection);
    });
}

void Backend::autoCropAllPages() {
    if (m_busy || m_workspace.isEmpty())
        return;
    clearMessages();
    const QList<PageItem> snapshot = m_workspace.pages();
    const int wsGen = m_workspaceGeneration.load();

    startWorker(tr("Auto-cropping pages..."), [this, snapshot, wsGen]() {
        QHash<int, QRectF> crops;
        QHash<int, double> angles;
        for (const PageItem &p : snapshot) {
            if (m_shuttingDown.load())
                return;
            const PageAnalysisResult res =
                PageEnhancer::analyzePageFile(p.imagePath, p.rotation, false, false, true, p.fineAngle, p.dpi);
            if (PageEnhancer::hasCrop(res.cropRect)) {
                crops.insert(p.id, res.cropRect);
                const double detectedAngle = PageEnhancer::clampFineAngle(res.skewAngle);
                if (std::abs(p.fineAngle) < 0.05 && std::abs(detectedAngle) >= 0.2)
                    angles.insert(p.id, detectedAngle);
            }
        }

        QMetaObject::invokeMethod(this, [this, crops, angles, wsGen]() {
            setBusyState(false);
            if (m_shuttingDown.load() || wsGen != m_workspaceGeneration.load())
                return;
            const QList<int> changedIndices = m_workspace.applyCropAndAngles(crops, angles);
            if (changedIndices.isEmpty()) {
                setStatus(tr("No smaller document edges detected."));
                return;
            }
            finishCropUpdate(changedIndices);
            setStatus(tr("Auto-cropped %n pages.", "", changedIndices.size()));
        }, Qt::QueuedConnection);
    });
}

void Backend::addPageRedaction(int index, double x, double y, double width, double height) {
    if (!m_workspace.addPageRedaction(index, QRectF(x, y, width, height)))
        return;
    finishCropUpdate({index});
}

void Backend::removePageRedaction(int index, int redactIndex) {
    if (!m_workspace.removePageRedaction(index, redactIndex))
        return;
    finishCropUpdate({index});
}

void Backend::clearPageRedactions(int index) {
    if (!m_workspace.clearPageRedactions(index))
        return;
    finishCropUpdate({index});
}

void Backend::mergePagesTwoUp(int firstIndex, int secondIndex) {
    if (m_busy || firstIndex < 0 || firstIndex >= m_workspace.pageCount() ||
        secondIndex < 0 || secondIndex >= m_workspace.pageCount() || firstIndex == secondIndex) {
        return;
    }
    clearMessages();

    const PageItem p1 = m_workspace.pages().at(firstIndex);
    const PageItem p2 = m_workspace.pages().at(secondIndex);
    const bool useLetter = (m_settings.pageSize.compare(QStringLiteral("Letter"), Qt::CaseInsensitive) == 0) ||
                           (m_settings.pageSize.compare(QStringLiteral("Auto"), Qt::CaseInsensitive) == 0 &&
                            AppSettings::normalizeCropUnit(m_settings.cropUnit) == QStringLiteral("in"));
    const int outDpi = qBound(150, qMax(p1.dpi, p2.dpi), 600);
    const QString workPath = m_workDir.path();
    const int wsGen = m_workspaceGeneration.load();

    startWorker(tr("Combining two pages onto one sheet..."), [this, p1, p2, useLetter, outDpi, workPath, wsGen]() {
        QString error;
        QImage raw1(p1.imagePath);
        QImage raw2(p2.imagePath);
        if (raw1.isNull() || raw2.isNull()) {
            error = tr("Failed to read source pages for 2-up merge.");
            QMetaObject::invokeMethod(this, [this, error, wsGen]() {
                setBusyState(false);
                if (!m_shuttingDown.load() && wsGen == m_workspaceGeneration.load())
                    setError(error);
            }, Qt::QueuedConnection);
            return;
        }

        const QImage prep1 = PageEnhancer::applyEnhancements(raw1, p1.rotation, p1.fineAngle,
                                                             p1.enhanceMode, p1.cropRect, p1.redactions);
        const QImage prep2 = PageEnhancer::applyEnhancements(raw2, p2.rotation, p2.fineAngle,
                                                             p2.enhanceMode, p2.cropRect, p2.redactions);
        const QImage merged = PageEnhancer::mergePagesTwoUp(prep1, p1.dpi, prep2, p2.dpi, outDpi, useLetter);

        QDir().mkpath(workPath);
        const QString outPath = workPath + QStringLiteral("/merged_2up_%1_%2.png")
                                               .arg(QDateTime::currentMSecsSinceEpoch())
                                               .arg(p1.id);
        const QString tmpOut = outPath + QStringLiteral(".part.png");
        QFile::remove(tmpOut);
        bool saved = !merged.isNull() && merged.save(tmpOut, "PNG");
        if (saved) {
            QFile::remove(outPath);
            saved = QFile::rename(tmpOut, outPath);
        }
        if (!saved) {
            QFile::remove(tmpOut);
            error = tr("Failed to save merged 2-up image.");
        }

        QMetaObject::invokeMethod(this, [this, p1Id = p1.id, p2Id = p2.id, outPath, outDpi, saved, error, wsGen]() {
            setBusyState(false);
            if (m_shuttingDown.load() || wsGen != m_workspaceGeneration.load()) {
                QFile::remove(outPath);
                return;
            }
            if (!saved) {
                setError(error);
                return;
            }
            const int idx1 = m_workspace.indexOfPageId(p1Id);
            const int idx2 = m_workspace.indexOfPageId(p2Id);
            if (idx1 < 0 || idx2 < 0 || idx1 == idx2) {
                QFile::remove(outPath);
                return;
            }
            if (!m_workspace.replacePagesWithMerged(idx1, idx2, outPath, outDpi))
                return;

            m_pipelineArmed = true;
            m_pipelineWasArmed = true;
            clearDuplexAndBookletState();
            notifyWorkspaceChanged(NotifyAllDoc | ResetDuplexIfEmpty);
            const int sel = m_workspace.selectedPageIndex();
            if (sel >= 0 && sel < m_workspace.pageCount())
                enqueueBackgroundWorkForPage(m_workspace.pages().at(sel));
            setStatus(tr("Merged 2 pages onto one sheet."));
        }, Qt::QueuedConnection);
    });
}

void Backend::mergeSelectedWithAdjacentTwoUp() {
    const int count = m_workspace.pageCount();
    const int sel = m_workspace.selectedPageIndex();
    if (count < 2 || sel < 0 || sel >= count)
        return;
    const int other = (sel + 1 < count) ? (sel + 1) : (sel - 1);
    mergePagesTwoUp(sel, other);
}

void Backend::splitMultiItemsOnPage(int index) {
    if (m_busy || index < 0 || index >= m_workspace.pageCount())
        return;
    clearMessages();

    const PageItem target = m_workspace.pages().at(index);
    const int pageNumber = index + 1;
    const int wsGen = m_workspaceGeneration.load();

    startWorker(tr("Detecting multiple items on flatbed..."), [this, target, pageNumber, wsGen]() {
        const QImage img(target.imagePath);
        const QList<MultiItemDetection> detected =
            img.isNull() ? QList<MultiItemDetection>()
                         : PageEnhancer::detectMultiItemCropRects(img, target.rotation, target.dpi);

        QMetaObject::invokeMethod(this, [this, targetId = target.id, pageNumber, detected, wsGen]() {
            setBusyState(false);
            if (m_shuttingDown.load() || wsGen != m_workspaceGeneration.load())
                return;
            const int curIdx = m_workspace.indexOfPageId(targetId);
            if (curIdx < 0)
                return;
            if (detected.size() < 2) {
                setStatus(tr("Fewer than 2 separate items detected on page %1.").arg(pageNumber));
                return;
            }
            if (!m_workspace.splitPageIntoCroppedItems(curIdx, detected)) {
                setStatus(tr("Unable to split page %1 into multiple items.").arg(pageNumber));
                return;
            }
            m_pipelineArmed = true;
            m_pipelineWasArmed = true;
            clearDuplexAndBookletState();
            notifyWorkspaceChanged(NotifyAllDoc);
            const auto &allPages = m_workspace.pages();
            for (int k = 0; k < detected.size() && curIdx + k < allPages.size(); ++k)
                enqueueBackgroundWorkForPage(allPages.at(curIdx + k));
            setStatus(tr("Split flatbed scan into %n pages.", "", detected.size()));
        }, Qt::QueuedConnection);
    });
}

void Backend::copyPageOcrText(int index) {
    if (m_busy || index < 0 || index >= m_workspace.pageCount())
        return;
    clearMessages();

    const PageItem target = m_workspace.pages().at(index);
    const QString lang = m_settings.ocrLanguage.trimmed().isEmpty()
                             ? Archiver::detectDefaultOcrLang()
                             : m_settings.ocrLanguage.trimmed();
    const QString cacheKey = AiNamer::pageOcrCacheKey(target, lang);
    const QString cached = m_pageOcrCache.value(cacheKey);
    const int pageNumber = index + 1;

    if (!cached.isEmpty()) {
        if (QClipboard *cb = QGuiApplication::clipboard())
            cb->setText(cached);
        setStatus(tr("Copied OCR text from page %1.").arg(pageNumber));
        return;
    }

    const int wsGen = m_workspaceGeneration.load();
    startWorker(tr("Extracting page text..."), [this, target, lang, cacheKey, pageNumber, wsGen]() {
        QString err;
        const QString text = AiNamer::extractPageText(target, lang, &err);
        QMetaObject::invokeMethod(this, [this, text, err, cacheKey, pageNumber, wsGen]() {
            setBusyState(false);
            if (m_shuttingDown.load() || wsGen != m_workspaceGeneration.load())
                return;
            if (text.isEmpty()) {
                setError(err.isEmpty() ? tr("No readable text found on page %1.").arg(pageNumber) : err);
                return;
            }
            m_pageOcrCache.insert(cacheKey, text);
            if (QClipboard *cb = QGuiApplication::clipboard())
                cb->setText(text);
            setStatus(tr("Copied OCR text from page %1 (%2 chars).").arg(pageNumber).arg(text.size()));
        }, Qt::QueuedConnection);
    });
}

void Backend::copyDocumentOcrText() {
    if (m_busy || m_workspace.isEmpty())
        return;
    clearMessages();

    const QList<DocRange> ranges = m_workspace.computeDocumentRanges();
    const int docIdx = qBound(0, m_workspace.activeDocumentIndex(), ranges.size() - 1);
    const DocRange targetRange = ranges.at(docIdx);
    const QList<PageItem> pagesCopy = m_workspace.pages().mid(targetRange.startPage,
                                                              targetRange.endPage - targetRange.startPage + 1);
    const QString pdfCopy = (ranges.size() == 1) ? m_workspace.unmodifiedSourcePdf() : QString();
    const QString langCopy = m_settings.ocrLanguage;
    const QHash<QString, QString> cacheSnapshot = m_pageOcrCache;
    const int wsGen = m_workspaceGeneration.load();

    startWorker(tr("Extracting document text..."), [this, pagesCopy, pdfCopy, langCopy, cacheSnapshot, wsGen]() {
        QHash<QString, QString> newCache;
        const QStringList pageTexts = AiNamer::extractPagesTextParallel(pagesCopy, pdfCopy, langCopy,
                                                                        &cacheSnapshot, &newCache);
        QStringList nonEmpty;
        for (const QString &t : pageTexts) {
            const QString trimmed = t.trimmed();
            if (!trimmed.isEmpty())
                nonEmpty.append(trimmed);
        }
        const QString joined = nonEmpty.join(QStringLiteral("\n\n"));

        QMetaObject::invokeMethod(this, [this, joined, newCache, wsGen]() {
            for (auto it = newCache.cbegin(); it != newCache.cend(); ++it)
                m_pageOcrCache.insert(it.key(), it.value());
            setBusyState(false);
            if (m_shuttingDown.load() || wsGen != m_workspaceGeneration.load())
                return;
            if (joined.isEmpty()) {
                setError(tr("No readable text found in the current document."));
                return;
            }
            if (QClipboard *cb = QGuiApplication::clipboard())
                cb->setText(joined);
            setStatus(tr("Copied document OCR text (%1 chars).").arg(joined.size()));
        }, Qt::QueuedConnection);
    });
}

void Backend::savePageImageAs(int index) {
    if (m_busy || index < 0 || index >= m_workspace.pageCount())
        return;
    clearMessages();
    QString base = previewFilename();
    if (base.endsWith(QStringLiteral(".pdf"), Qt::CaseInsensitive))
        base.chop(4);
    const QString suggested = QStringLiteral("%1_p%2.png").arg(base).arg(index + 1);
    m_saveImagePageIndex = index;
    m_pickerPurpose = PickerPurpose::SavePageImageAs;
    m_picker->pickSaveFile(tr("Save Page Image As"), suggested);
}

void Backend::savePageImageToPath(int pageIndex, const QString &targetPath) {
    const QString clean = targetPath.trimmed();
    if (clean.isEmpty() || m_busy || pageIndex < 0 || pageIndex >= m_workspace.pageCount())
        return;

    const PageItem target = m_workspace.pages().at(pageIndex);
    const int wsGen = m_workspaceGeneration.load();
    startWorker(tr("Exporting page image..."), [this, target, clean, wsGen]() {
        QString error;
        const bool ok = Archiver::exportPageImage(target, clean, &error);
        QMetaObject::invokeMethod(this, [this, ok, clean, error, wsGen]() {
            setBusyState(false);
            if (m_shuttingDown.load() || wsGen != m_workspaceGeneration.load())
                return;
            if (!ok) {
                setError(error);
                return;
            }
            setStatus(tr("Saved page image to %1").arg(clean), clean);
        }, Qt::QueuedConnection);
    });
}

void Backend::removeBlankPages() {
    if (m_busy || m_workspace.isEmpty())
        return;
    clearMessages();
    removeBlankPagesInternal(true);
}

void Backend::removeBlankPagesInternal(bool showStatusIfNone) {
    if (m_workspace.isEmpty())
        return;
    const QList<PageItem> snapshot = m_workspace.pages();
    const int wsGen = m_workspaceGeneration.load();

    startWorker(tr("Checking for blank pages..."), [this, snapshot, showStatusIfNone, wsGen]() {
        QSet<int> blankIds;
        for (const PageItem &p : snapshot) {
            if (m_shuttingDown.load())
                return;
            const PageAnalysisResult res = PageEnhancer::analyzePageFile(p.imagePath, p.rotation, false, true);
            if (res.isBlank)
                blankIds.insert(p.id);
        }

        QMetaObject::invokeMethod(this, [this, blankIds, showStatusIfNone, wsGen]() {
            setBusyState(false);
            if (m_shuttingDown.load() || wsGen != m_workspaceGeneration.load())
                return;
            int removedBeforeDuplex = 0;
            if (m_awaitingBackSides && m_duplexStartIndex > 0) {
                const auto &curPages = m_workspace.pages();
                const int limit = qMin(m_duplexStartIndex, curPages.size());
                for (int i = 0; i < limit; ++i) {
                    if (blankIds.contains(curPages.at(i).id))
                        ++removedBeforeDuplex;
                }
            }
            const int removed = m_workspace.removePagesByIds(blankIds, true);
            if (removed == 0) {
                if (showStatusIfNone)
                    setStatus(tr("No blank pages detected."));
                else
                    scheduleBackgroundAiPrefetch();
                return;
            }
            if (m_awaitingBackSides && removedBeforeDuplex > 0)
                m_duplexStartIndex = qMax(0, m_duplexStartIndex - removedBeforeDuplex);
            notifyWorkspaceChanged(NotifyAllDoc | ResetDuplexIfEmpty);
            reconcileDuplexStateAfterMutation();
            setStatus(tr("Removed %n blank pages.", "", removed));
            if (!showStatusIfNone)
                scheduleBackgroundAiPrefetch();
        }, Qt::QueuedConnection);
    });
}

void Backend::reconcileDuplexStateAfterMutation() {
    if (!m_awaitingBackSides)
        return;
    if (m_workspace.isEmpty() || m_duplexStartIndex < 0 || m_duplexStartIndex >= m_workspace.pageCount() ||
        m_workspace.pageCount() - m_duplexStartIndex <= 0) {
        clearDuplexAndBookletState();
        return;
    }
    const int nextFronts = m_workspace.pageCount() - m_duplexStartIndex;
    if (nextFronts != m_duplexFrontCount) {
        m_duplexFrontCount = nextFronts;
        emit duplexStateChanged();
    }
}

void Backend::movePage(int fromIndex, int toIndex) {
    if (!m_workspace.movePage(fromIndex, toIndex))
        return;
    notifyWorkspaceChanged(NotifyPages | NotifySelected | NotifyDocuments | NotifyNaming |
                           NotifySubfolder | NotifyHistory | NotifyState | NotifyPreOcr);
}

void Backend::deletePage(int index) {
    const bool shiftStart = m_awaitingBackSides && index >= 0 && index < m_duplexStartIndex;
    if (!m_workspace.deletePage(index))
        return;
    if (shiftStart)
        --m_duplexStartIndex;
    notifyWorkspaceChanged(NotifyAllDoc | ResetDuplexIfEmpty);
    reconcileDuplexStateAfterMutation();
}

void Backend::combineSides() {
    if (m_awaitingBackSides)
        return;
    if (!m_workspace.combineSides(m_settings.reverseBackOrder))
        return;
    clearDuplexAndBookletState();
    notifyWorkspaceChanged(NotifyAllDoc);
    setStatus(tr("Interleaved front and back sides."));
}

void Backend::undo() {
    if (!m_workspace.undo())
        return;
    if (!m_workspace.isEmpty() && m_pipelineWasArmed)
        m_pipelineArmed = true;
    notifyWorkspaceChanged(NotifyAllDoc | ResetDuplexIfEmpty);
    reconcileDuplexStateAfterMutation();
    if (m_pipelineArmed && !m_workspace.isEmpty())
        enqueueBackgroundWorkForAllPages();
}

void Backend::redo() {
    if (!m_workspace.redo())
        return;
    if (!m_workspace.isEmpty() && m_pipelineWasArmed)
        m_pipelineArmed = true;
    notifyWorkspaceChanged(NotifyAllDoc | ResetDuplexIfEmpty);
    reconcileDuplexStateAfterMutation();
    if (m_pipelineArmed && !m_workspace.isEmpty())
        enqueueBackgroundWorkForAllPages();
}

void Backend::clearDocument() {
    if (m_workspace.isEmpty())
        return;
    ++m_aiGeneration;
    ++m_workspaceGeneration;
    ++m_bookletDetectSeq;
    ++m_bookletCropSeq;
    m_analyzeQueue.clear();
    m_previewOcrQueue.clear();
    m_preOcrQueue.clear();
    m_earlyAiTriggeredAnchorId = 0;
    m_pendingAiPrefetchAfterAnalysis = false;
    m_scanFinishedWhileAnalyzing = false;
    m_pendingBookletReadyAfterAnalysis = false;
    m_pipelineArmed = false;
    m_pendingImportInsertIndex = -1;
    m_pendingImportAttachToFollowing = false;
    resetScanTargetState();

    m_workspace.clear();
    m_selectedSubfolder = m_settings.defaultSubfolder;
    m_pageOcrCache.clear();
    m_pagePreOcrPdfCache.clear();
    m_pagePixelSizeCache.clear();
    clearDuplexAndBookletState();
    setAiBusyState(false);
    clearSessionStorage();
    clearMessages();
    notifyWorkspaceChanged(NotifyAllDoc);
}

void Backend::syncImageProvider() {
    QHash<int, QString> paths;
    for (const PageItem &p : m_workspace.pages())
        paths.insert(p.id, p.imagePath);
    m_imageProvider->setPaths(paths, m_workspace.isEmpty());
}

void Backend::setDateText(const QString &date) {
    DocMeta &meta = m_workspace.activeDocMeta();
    if (meta.date == date)
        return;
    meta.date = date;
    meta.dateEdited = true;
    emit namingChanged();
    emit documentsChanged();
    if (m_workspace.hasUnsavedWork())
        scheduleSessionSave();
}

void Backend::setSubject(const QString &subject) {
    DocMeta &meta = m_workspace.activeDocMeta();
    if (meta.title == subject)
        return;
    meta.title = subject;
    emit namingChanged();
    emit documentsChanged();
    if (m_workspace.hasUnsavedWork())
        scheduleSessionSave();
}

void Backend::setSender(const QString &sender) {
    DocMeta &meta = m_workspace.activeDocMeta();
    if (meta.party == sender)
        return;
    meta.party = sender;
    emit namingChanged();
    emit documentsChanged();
    if (m_workspace.hasUnsavedWork())
        scheduleSessionSave();
}

void Backend::setPdfEncryptEnabled(bool enabled) {
    if (m_pdfEncryptEnabled == enabled)
        return;
    m_pdfEncryptEnabled = enabled;
    emit encryptionChanged();
}

void Backend::setPdfPassword(const QString &password) {
    if (m_pdfPassword == password)
        return;
    m_pdfPassword = password;
    emit encryptionChanged();
}

void Backend::resetDateToToday() {
    setDateText(QDate::currentDate().toString(QStringLiteral("yyyy-MM-dd")));
}

QString Backend::previewFilename() const {
    const DocMeta &meta = m_workspace.activeDocMeta();
    return Archiver::formatFilename(m_settings.namingTemplate, meta.date, meta.title, meta.party);
}

void Backend::setOcrEnabled(bool enabled) {
    if (m_settings.ocrEnabled == enabled)
        return;
    m_settings.ocrEnabled = enabled;
    persistSettings();
    emit settingsChanged();
    if (!m_settings.ocrEnabled)
        m_preOcrQueue.clear();
    else if (m_pipelineArmed && !m_workspace.isEmpty())
        enqueueBackgroundWorkForAllPages();
    emit preOcrChanged();
}

void Backend::setCropUnit(const QString &unit) {
    const QString norm = AppSettings::normalizeCropUnit(unit);
    if (m_settings.cropUnit == norm)
        return;
    m_settings.cropUnit = norm;
    persistSettings();
    emit settingsChanged();
}

QString Backend::selectedSubfolder() const {
    if (m_workspace.isEmpty())
        return m_selectedSubfolder;
    return Workspace::effectiveSubfolder(m_workspace.activeDocMeta(), m_selectedSubfolder);
}

void Backend::setSelectedSubfolder(const QString &subfolder) {
    if (m_workspace.isEmpty()) {
        if (m_selectedSubfolder == subfolder)
            return;
        m_selectedSubfolder = subfolder;
        emit subfolderChanged();
        return;
    }

    DocMeta &meta = m_workspace.activeDocMeta();
    const QString currentEffective = Workspace::effectiveSubfolder(meta, m_selectedSubfolder);
    if (currentEffective == subfolder && meta.hasCustomSubfolder)
        return;

    meta.subfolder = subfolder;
    meta.hasCustomSubfolder = true;
    emit subfolderChanged();
    emit documentsChanged();
    if (m_workspace.hasUnsavedWork())
        scheduleSessionSave();
}

bool Backend::documentsHaveMixedSubfolders() const {
    const QList<DocRange> ranges = m_workspace.computeDocumentRanges();
    if (ranges.size() <= 1)
        return false;
    const QString firstSub = Workspace::effectiveSubfolder(
        m_workspace.metaForAnchor(ranges.first().anchorPageId), m_selectedSubfolder);
    for (int i = 1; i < ranges.size(); ++i) {
        const QString sub = Workspace::effectiveSubfolder(
            m_workspace.metaForAnchor(ranges.at(i).anchorPageId), m_selectedSubfolder);
        if (sub != firstSub)
            return true;
    }
    return false;
}

void Backend::applySubfolderToAllDocuments() {
    if (m_busy || m_workspace.isEmpty())
        return;

    const QString target = selectedSubfolder();
    m_workspace.applySubfolderToAll(target);
    emit subfolderChanged();
    emit documentsChanged();
    if (m_workspace.hasUnsavedWork())
        scheduleSessionSave();

    const int count = documentCount();
    setStatus(target.isEmpty()
                  ? tr("Applied root archive folder to all %n documents.", "", count)
                  : tr("Applied subfolder \"%1\" to all %n documents.", "", count).arg(target));
}

QString Backend::sessionDirPath() const {
    if (m_customConfigDir)
        return QDir(m_configDir).filePath(QStringLiteral("session"));
    const QString cache = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    if (!cache.trimmed().isEmpty())
        return QDir(cache).filePath(QStringLiteral("session"));
    return QDir(m_configDir).filePath(QStringLiteral("session"));
}

void Backend::loadRecoverableSessionInfo() {
    m_hasRecoverableSession = false;
    m_recoverablePageCount = 0;
    m_recoverableTimestamp.clear();

    const QString sessDir = sessionDirPath();
    const QString jsonPath = QDir(sessDir).filePath(QStringLiteral("session.json"));
    const QString pagesDir = QDir(sessDir).filePath(QStringLiteral("pages"));
    const QString sourcesDir = QDir(sessDir).filePath(QStringLiteral("sources"));
    QFile file(jsonPath);
    if (!file.exists() || !file.open(QIODevice::ReadOnly)) {
        emit recoverableSessionChanged();
        return;
    }

    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    if (!doc.isObject()) {
        emit recoverableSessionChanged();
        return;
    }

    Workspace probe;
    if (probe.loadFromSessionJson(doc.object(), pagesDir, nullptr, sourcesDir)) {
        m_hasRecoverableSession = true;
        m_recoverablePageCount = probe.pageCount();
        m_recoverableTimestamp = doc.object().value(QStringLiteral("timestamp")).toString();
    }
    emit recoverableSessionChanged();
}

void Backend::scheduleSessionSave() {
    if (!m_shuttingDown.load())
        m_sessionSaveTimer.start();
}

void Backend::saveSessionToDisk() {
    m_sessionSaveTimer.stop();
    if (!m_workspace.hasUnsavedWork() || m_workspace.isEmpty())
        return;

    const QString sessDir = sessionDirPath();
    const QString pagesDir = QDir(sessDir).filePath(QStringLiteral("pages"));
    const QString sourcesDir = QDir(sessDir).filePath(QStringLiteral("sources"));
    QDir().mkpath(pagesDir);

    QHash<int, QString> relFiles;
    QSet<QString> keepNames;
    QHash<QString, QString> relSourcePdfs;
    QSet<QString> keepSourceNames;
    for (const PageItem &p : m_workspace.pages()) {
        if (p.imagePath.isEmpty() || !QFileInfo::exists(p.imagePath))
            continue;
        QString ext = QFileInfo(p.imagePath).suffix().toLower();
        if (ext.isEmpty())
            ext = QStringLiteral("png");
        const QString fileName = QStringLiteral("page_%1.%2").arg(p.id).arg(ext);
        const QString targetPath = QDir(pagesDir).filePath(fileName);
        if (QFileInfo(p.imagePath).canonicalFilePath() != QFileInfo(targetPath).canonicalFilePath() &&
            !QFileInfo::exists(targetPath)) {
            if (!Archiver::copyFileAtomically(p.imagePath, targetPath, true, nullptr))
                continue;
        }
        relFiles.insert(p.id, fileName);
        keepNames.insert(fileName);

        const QString srcPdf = p.sourcePdfPath.trimmed();
        if (!srcPdf.isEmpty() && p.sourcePdfPage > 0 && QFileInfo::exists(srcPdf)) {
            if (!relSourcePdfs.contains(srcPdf)) {
                QDir().mkpath(sourcesDir);
                const QString hashHex = QString::fromLatin1(
                    QCryptographicHash::hash(srcPdf.toUtf8(), QCryptographicHash::Sha1).toHex().left(16));
                const QString relSrc = QStringLiteral("src_%1.pdf").arg(hashHex);
                const QString targetSrc = QDir(sourcesDir).filePath(relSrc);
                if (QFileInfo(srcPdf).canonicalFilePath() != QFileInfo(targetSrc).canonicalFilePath() &&
                    !QFileInfo::exists(targetSrc)) {
                    if (Archiver::copyFileAtomically(srcPdf, targetSrc, true, nullptr)) {
                        relSourcePdfs.insert(srcPdf, relSrc);
                        keepSourceNames.insert(relSrc);
                    }
                } else {
                    relSourcePdfs.insert(srcPdf, relSrc);
                    keepSourceNames.insert(relSrc);
                }
            }
        }
    }

    if (relFiles.isEmpty())
        return;

    const QStringList existingPages = QDir(pagesDir).entryList(QDir::Files | QDir::NoDotAndDotDot);
    for (const QString &f : existingPages) {
        if (!keepNames.contains(f))
            QFile::remove(QDir(pagesDir).filePath(f));
    }
    if (QDir(sourcesDir).exists()) {
        const QStringList existingSources = QDir(sourcesDir).entryList(QDir::Files | QDir::NoDotAndDotDot);
        for (const QString &f : existingSources) {
            if (!keepSourceNames.contains(f))
                QFile::remove(QDir(sourcesDir).filePath(f));
        }
    }

    const QJsonObject payload = m_workspace.toSessionJson(relFiles, m_selectedSubfolder, relSourcePdfs);
    const QString jsonPath = QDir(sessDir).filePath(QStringLiteral("session.json"));
    const QString tmpPath = jsonPath + QStringLiteral(".%1.tmp").arg(QDateTime::currentMSecsSinceEpoch());
    QFile out(tmpPath);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return;
    const QByteArray bytes = QJsonDocument(payload).toJson(QJsonDocument::Compact);
    if (out.write(bytes) != bytes.size() || !out.flush()) {
        out.close();
        QFile::remove(tmpPath);
        return;
    }
    out.close();
    QFile::remove(jsonPath);
    if (!QFile::rename(tmpPath, jsonPath))
        QFile::remove(tmpPath);

    if (m_hasRecoverableSession) {
        m_hasRecoverableSession = false;
        m_recoverablePageCount = 0;
        m_recoverableTimestamp.clear();
        emit recoverableSessionChanged();
    }
}

void Backend::clearSessionStorage() {
    m_sessionSaveTimer.stop();
    QDir(sessionDirPath()).removeRecursively();
    if (m_hasRecoverableSession) {
        m_hasRecoverableSession = false;
        m_recoverablePageCount = 0;
        m_recoverableTimestamp.clear();
        emit recoverableSessionChanged();
    }
}

void Backend::restoreRecoverableSession() {
    if (m_busy || !m_workspace.isEmpty())
        return;

    const QString sessDir = sessionDirPath();
    const QString jsonPath = QDir(sessDir).filePath(QStringLiteral("session.json"));
    const QString pagesDir = QDir(sessDir).filePath(QStringLiteral("pages"));
    const QString sourcesDir = QDir(sessDir).filePath(QStringLiteral("sources"));
    QFile file(jsonPath);
    if (!file.open(QIODevice::ReadOnly)) {
        clearSessionStorage();
        return;
    }

    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    file.close();
    if (!doc.isObject()) {
        clearSessionStorage();
        return;
    }

    const QString restoredDir =
        m_workDir.path() + QStringLiteral("/restored_%1").arg(QDateTime::currentMSecsSinceEpoch());
    const QString restoredSourcesDir = QDir(restoredDir).filePath(QStringLiteral("sources"));
    QDir().mkpath(restoredDir);
    const QStringList cachedPages = QDir(pagesDir).entryList(QDir::Files | QDir::NoDotAndDotDot);
    for (const QString &f : cachedPages) {
        if (!Archiver::copyFileAtomically(QDir(pagesDir).filePath(f), QDir(restoredDir).filePath(f), true, nullptr)) {
            QDir(restoredDir).removeRecursively();
            clearSessionStorage();
            return;
        }
    }
    if (QDir(sourcesDir).exists()) {
        const QStringList cachedSources = QDir(sourcesDir).entryList(QDir::Files | QDir::NoDotAndDotDot);
        if (!cachedSources.isEmpty())
            QDir().mkpath(restoredSourcesDir);
        for (const QString &f : cachedSources) {
            if (!Archiver::copyFileAtomically(QDir(sourcesDir).filePath(f), QDir(restoredSourcesDir).filePath(f), true, nullptr)) {
                QDir(restoredDir).removeRecursively();
                clearSessionStorage();
                return;
            }
        }
    }

    QString restoredSubfolder;
    if (!m_workspace.loadFromSessionJson(doc.object(), restoredDir, &restoredSubfolder, restoredSourcesDir)) {
        QDir(restoredDir).removeRecursively();
        clearSessionStorage();
        return;
    }

    m_selectedSubfolder = restoredSubfolder;
    m_hasRecoverableSession = false;
    m_recoverablePageCount = 0;
    m_recoverableTimestamp.clear();
    emit recoverableSessionChanged();

    m_pageOcrCache.clear();
    m_pagePreOcrPdfCache.clear();
    m_pagePixelSizeCache.clear();
    m_pipelineArmed = true;
    m_pipelineWasArmed = true;
    notifyWorkspaceChanged(NotifyAllDoc | NotifyDuplex);
    enqueueBackgroundWorkForAllPages();
    setStatus(tr("Restored %n unarchived page(s) from previous session.", "", m_workspace.pageCount()));
}

void Backend::discardRecoverableSession() {
    clearSessionStorage();
}

void Backend::discardUnsavedSession() {
    m_workspace.setArchivedCleanly(true);
    clearSessionStorage();
    emit documentStateChanged();
}

void Backend::saveSessionNowForTesting() {
    saveSessionToDisk();
}

void Backend::checkRecoverableSessionForTesting() {
    loadRecoverableSessionInfo();
}

void Backend::pickArchiveFolder() {
    clearMessages();
    m_pickerPurpose = PickerPurpose::ArchiveFolder;
    m_picker->pickFolder(tr("Choose Archive Folder"));
}

void Backend::finalizeSettingsUpdate() {
    clearProfileIf(m_settings, [&](const ScanProfile &active) {
        const QString ae = active.enhanceMode.trimmed();
        const bool enhMismatch =
            !ae.isEmpty() &&
            PageEnhancer::normalizeEnhanceMode(ae) !=
                PageEnhancer::normalizeEnhanceMode(m_settings.defaultEnhanceMode);
        return (active.autoDeskew >= 0 && (active.autoDeskew != 0) != m_settings.autoDeskew) ||
               (active.autoCrop >= 0 && (active.autoCrop != 0) != m_settings.autoCrop) ||
               (active.skipBlankPages >= 0 && (active.skipBlankPages != 0) != m_settings.skipBlankPages) ||
               enhMismatch;
    });
    m_selectedSubfolder = m_settings.defaultSubfolder;
    persistSettings();
    emit settingsChanged();
    emit subfolderChanged();
    emit namingChanged();
    emit documentsChanged();
    if (!m_settings.ocrEnabled)
        m_preOcrQueue.clear();
    else if (m_pipelineArmed && !m_workspace.isEmpty())
        enqueueBackgroundWorkForAllPages();
    emit preOcrChanged();
    refreshSubfolders();
}

void Backend::saveSettings(const QString &archiveDestination, const QString &defaultSubfolder,
                           const QString &namingTemplate, bool ocrEnabled,
                           const QString &ocrLanguage, bool ocrClean,
                           const QString &aiProvider, const QString &aiEndpoint,
                           const QString &aiModel, const QString &aiApiKey,
                           bool aiAutoFillOnScan) {
    const QString trimmedDest = Archiver::normalizeDestination(archiveDestination);
    m_settings.archiveDestination = trimmedDest.isEmpty() ? AppSettings::defaultArchivePath() : trimmedDest;
    m_settings.defaultSubfolder = defaultSubfolder.trimmed();
    m_settings.namingTemplate = namingTemplate.trimmed().isEmpty()
                                    ? QStringLiteral("{date}_{subject}_{sender}")
                                    : namingTemplate.trimmed();
    m_settings.ocrEnabled = ocrEnabled;
    m_settings.ocrLanguage = ocrLanguage.trimmed().isEmpty()
                                 ? Archiver::detectDefaultOcrLang()
                                 : ocrLanguage.trimmed();
    m_settings.ocrCleanMode = ocrClean ? QStringLiteral("ocr") : QStringLiteral("off");

    if (!aiProvider.trimmed().isEmpty()) {
        m_settings.aiProvider = aiProvider.trimmed();
        m_settings.aiEndpoint = aiEndpoint.trimmed();
        m_settings.aiModel = aiModel.trimmed();
        m_settings.aiApiKey = aiApiKey.trimmed();
    }
    m_settings.aiAutoFillOnScan = aiAutoFillOnScan;

    finalizeSettingsUpdate();
}

void Backend::saveAllSettings(const QVariantMap &settings) {
    m_settings.applyVariantMap(settings);
    finalizeSettingsUpdate();
}

void Backend::refreshSubfolders() {
    if (m_busy)
        return;

    const QString dest = m_settings.archiveDestination;
    startWorker(tr("Connecting to archive destination..."), [this, dest]() {
        QString error;
        bool authNeeded = false;
        QStringList folders = Archiver::listSubfolders(dest, &error, &authNeeded);

        QMetaObject::invokeMethod(this, [this, folders, error, authNeeded]() {
            setBusyState(false);
            if (m_shuttingDown.load())
                return;
            if (!error.isEmpty()) {
                setError(error, authNeeded);
                return;
            }
            m_subfolders = folders;
            if (!m_settings.defaultSubfolder.isEmpty() && !m_subfolders.contains(m_settings.defaultSubfolder))
                m_subfolders.prepend(m_settings.defaultSubfolder);
            emit subfoldersChanged();
            setError(QString(), false);
        }, Qt::QueuedConnection);
    });
}

void Backend::createSubfolder(const QString &name) {
    if (m_busy)
        return;
    const QString cleanName = Archiver::sanitizeSubfolderPath(name);
    if (cleanName.isEmpty()) {
        setError(tr("Folder name cannot be empty."));
        return;
    }

    const QString dest = m_settings.archiveDestination;
    startWorker(tr("Creating subfolder..."), [this, dest, cleanName]() {
        QString error;
        bool authNeeded = false;
        const bool ok = Archiver::createSubfolder(dest, cleanName, &error, &authNeeded);
        QStringList folders;
        if (ok)
            folders = Archiver::listSubfolders(dest, nullptr, nullptr);

        QMetaObject::invokeMethod(this, [this, ok, cleanName, folders, error, authNeeded]() {
            setBusyState(false);
            if (m_shuttingDown.load())
                return;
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

    const QString dest = overrideDest.trimmed().isEmpty()
                             ? m_settings.archiveDestination
                             : overrideDest.trimmed();
    const bool refreshCurrentFolders = (dest == m_settings.archiveDestination);
    startWorker(tr("Testing archive destination..."), [this, dest, refreshCurrentFolders]() {
        QString error;
        bool authNeeded = false;
        const bool ok = Archiver::ensureDestinationReady(dest, &error, &authNeeded);
        QStringList folders;
        if (ok && refreshCurrentFolders)
            folders = Archiver::listSubfolders(dest, nullptr, nullptr);

        QMetaObject::invokeMethod(this, [this, ok, error, authNeeded, dest, refreshCurrentFolders, folders]() {
            setBusyState(false);
            if (m_shuttingDown.load())
                return;
            if (!ok) {
                setError(error, authNeeded);
                return;
            }
            if (refreshCurrentFolders) {
                m_subfolders = folders;
                if (!m_settings.defaultSubfolder.isEmpty() && !m_subfolders.contains(m_settings.defaultSubfolder))
                    m_subfolders.prepend(m_settings.defaultSubfolder);
                emit subfoldersChanged();
            }
            setStatus(tr("Connected to %1").arg(Archiver::displayDestination(dest)));
        }, Qt::QueuedConnection);
    });
}

void Backend::openSmbSignIn() {
    QString error;
    const QString target = Archiver::isSmbDestination(m_settings.archiveDestination)
                               ? Archiver::smbShareRoot(m_settings.archiveDestination)
                               : m_settings.archiveDestination;
    if (!Archiver::openLocation(target, &error))
        setError(error);
}

QString Backend::ocrLanguageDisplay() const {
    const QStringList parts = m_settings.ocrLanguage.split(QLatin1Char('+'), Qt::SkipEmptyParts);
    QStringList names;
    for (const QString &raw : parts) {
        const QString code = raw.trimmed();
        if (code.isEmpty())
            continue;
        const QString label = Archiver::ocrLanguageDisplayName(code);
        if (!names.contains(label))
            names.append(label);
    }
    if (names.isEmpty())
        return Archiver::ocrLanguageDisplayName(QStringLiteral("eng"));
    return names.join(QStringLiteral(" + "));
}

QStringList Backend::availableOcrLangs() const {
    if (!m_ocrLangsLoaded) {
        m_availableOcrLangs = Archiver::availableOcrLangs();
        m_ocrLangsLoaded = true;
    }
    return m_availableOcrLangs;
}

QVariantList Backend::ocrLanguageCatalog() const {
    const QStringList installed = availableOcrLangs();
    const QStringList userInstalled = Archiver::userInstalledOcrLangs();
    const QList<OcrLanguageInfo> catalog = Archiver::ocrLanguageCatalog();
    QVariantList list;
    list.reserve(catalog.size());
    for (const OcrLanguageInfo &info : catalog) {
        QVariantMap map;
        map.insert(QStringLiteral("code"), info.code);
        map.insert(QStringLiteral("nativeName"), info.nativeName);
        map.insert(QStringLiteral("englishName"), info.englishName);
        map.insert(QStringLiteral("installed"), installed.contains(info.code));
        map.insert(QStringLiteral("userInstalled"), userInstalled.contains(info.code));
        list.append(map);
    }
    return list;
}

void Backend::refreshOcrLanguages() {
    m_availableOcrLangs = Archiver::availableOcrLangs();
    m_ocrLangsLoaded = true;
    emit ocrLangsChanged();
}

void Backend::downloadOcrLanguage(const QString &code) {
    const QString trimmed = code.trimmed();
    if (!Archiver::isValidOcrLangCode(trimmed)) {
        setError(tr("Invalid OCR language code: %1").arg(code));
        return;
    }
    if (!m_downloadingOcrLang.isEmpty())
        return;

    clearMessages();
    m_downloadingOcrLang = trimmed;
    emit ocrLangDownloadChanged();

    spawnBackgroundThread([this, trimmed]() {
        QString error;
        const bool ok = Archiver::downloadOcrLanguage(trimmed, &error);
        QMetaObject::invokeMethod(this, [this, trimmed, ok, error]() {
            m_downloadingOcrLang.clear();
            emit ocrLangDownloadChanged();
            if (m_shuttingDown.load())
                return;
            if (!ok) {
                setError(error);
                return;
            }
            refreshOcrLanguages();
            emit ocrLangInstalled(trimmed);
            setStatus(tr("Installed OCR language: %1.").arg(Archiver::ocrLanguageDisplayName(trimmed)));
        }, Qt::QueuedConnection);
    });
}

void Backend::removeOcrLanguage(const QString &code) {
    const QString trimmed = code.trimmed();
    if (trimmed.isEmpty())
        return;
    clearMessages();

    QString error;
    if (!Archiver::removeOcrLanguage(trimmed, &error)) {
        setError(error);
        return;
    }
    refreshOcrLanguages();
    emit ocrLangRemoved(trimmed);
    setStatus(tr("Removed OCR language: %1.").arg(Archiver::ocrLanguageDisplayName(trimmed)));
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

void Backend::spawnBackgroundThread(std::function<void()> fn) {
    QThread *thread = QThread::create(std::move(fn));
    m_bgOcrThreads.append(thread);
    connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    connect(thread, &QThread::finished, this, [this, thread]() {
        m_bgOcrThreads.removeAll(thread);
    });
    thread->start();
}

QString Backend::preOcrCacheKey(const PageItem &page, const OcrOptions &opts) {
    return Archiver::preOcrCacheKey(page, opts);
}

QString Backend::preOcrCacheKey(const PageItem &page, const QString &ocrLang, bool ocrClean) {
    OcrOptions opts;
    opts.language = ocrLang;
    opts.autoRotate = false;
    opts.deskew = false;
    opts.cleanMode = ocrClean ? QStringLiteral("ocr") : QStringLiteral("off");
    opts.optimizeLevel = 1;
    return Archiver::preOcrCacheKey(page, opts);
}

int Backend::preOcrReadyCount() const {
    if (!m_settings.ocrEnabled || m_workspace.isEmpty())
        return 0;
    const bool hasQpdf = !Archiver::findExecutable(QStringLiteral("qpdf")).isEmpty();
    int ready = 0;
    for (const PageItem &p : m_workspace.pages()) {
        if (hasQpdf && Archiver::isPageLosslessNativePdf(p) && p.sourcePdfHasText) {
            ++ready;
            continue;
        }
        const QString key = preOcrCacheKey(p, m_settings.ocrOptionsForPage(p, 1));
        const QString pdfPath = m_pagePreOcrPdfCache.value(key);
        if (!pdfPath.isEmpty() && QFileInfo::exists(pdfPath) && QFileInfo(pdfPath).size() > 0)
            ++ready;
    }
    return ready;
}

bool Backend::preOcrBusy() const {
    return m_settings.ocrEnabled && (m_preOcrRunning > 0 || !m_preOcrQueue.isEmpty());
}

PageItem Backend::applyScanTargetPage(const QString &path, int dpi, bool pushSnapshot, bool *insertedOut) {
    if (insertedOut)
        *insertedOut = false;
    PageItem result;
    const int prevCount = m_workspace.pageCount();
    const QString effEnhance = m_activeBookletScan ? QStringLiteral("none") : m_settings.defaultEnhanceMode;

    if (m_scanTargetMode == ScanTargetMode::ReplacePage && !m_scanReplaceDone &&
        m_scanReplaceTargetIndex >= 0 && m_scanReplaceTargetIndex < prevCount) {
        if (m_workspace.replacePageAt(m_scanReplaceTargetIndex, path, dpi,
                                      effEnhance, pushSnapshot, &result)) {
            m_scanReplaceDone = true;
            m_scanInsertCursor = m_scanReplaceTargetIndex + 1;
            m_scanAttachToFollowing = false;
            if (m_scanInsertedFirstIndex < 0)
                m_scanInsertedFirstIndex = m_scanReplaceTargetIndex;
            if (insertedOut)
                *insertedOut = true;
        }
        return result;
    }

    if (m_scanTargetMode != ScanTargetMode::Append && m_scanInsertCursor >= 0) {
        const int insertAt = qBound(0, m_scanInsertCursor, prevCount);
        const QList<PageItem> added = m_workspace.insertImagePaths(
            insertAt, {path}, dpi, {}, effEnhance,
            pushSnapshot, {}, m_scanAttachToFollowing);
        if (!added.isEmpty()) {
            result = added.first();
            m_scanAttachToFollowing = false;
            m_scanInsertCursor = insertAt + 1;
            if (m_scanInsertedFirstIndex < 0)
                m_scanInsertedFirstIndex = insertAt;
            m_workspace.setSelectedPageIndex(insertAt);
            if (insertedOut)
                *insertedOut = true;
        }
        return result;
    }

    const QList<PageItem> added = m_workspace.appendImagePaths(
        {path}, dpi, {}, effEnhance, pushSnapshot);
    if (!added.isEmpty()) {
        result = added.first();
        if (m_markFirstScannedPageNewDoc && prevCount > 0 && prevCount < m_workspace.pageCount()) {
            m_workspace.pagesMutable()[prevCount].startsNewDoc = true;
            m_workspace.normalizeDocumentBreaks();
            m_workspace.setSelectedPageIndex(prevCount);
            m_markFirstScannedPageNewDoc = false;
        } else if (m_workspace.selectedPageIndex() < 0) {
            m_workspace.setSelectedPageIndex(0);
        }
        if (m_scanInsertedFirstIndex < 0)
            m_scanInsertedFirstIndex = prevCount;
        if (insertedOut)
            *insertedOut = true;
    }
    return result;
}

void Backend::handleStreamedPage(const QString &path, int dpi, bool enqueueBackground) {
    if (path.isEmpty() || m_streamedScanPaths.contains(path))
        return;
    m_streamedScanPaths.append(path);

    const bool pushSnapshot = !m_streamedScanSnapshotPushed;
    m_streamedScanSnapshotPushed = true;

    bool inserted = false;
    const PageItem item = applyScanTargetPage(path, dpi, pushSnapshot, &inserted);
    if (!inserted)
        return;

    if (m_inBackSidesPass)
        m_backPassStreamedPageIds.insert(item.id);

    notifyWorkspaceChanged(NotifyAllDoc);

    if (enqueueBackground) {
        const bool checkBlank = !m_activeBookletScan &&
                                (m_scanTargetMode == ScanTargetMode::Append) &&
                                m_settings.skipBlankPages && !m_scanningDuplexFronts &&
                                m_pendingBackFrontCount <= 0 && !m_awaitingBackSides;
        enqueueAnalysisOrBackgroundForPage(item, checkBlank);
    }
}

void Backend::onScannerCompleted(const QStringList &paths) {
    const int backTarget = m_pendingBackFrontCount;
    const int backStart = m_pendingBackStartIndex;
    const bool wasBackPass = m_inBackSidesPass;
    const bool duplexFronts = m_scanningDuplexFronts;
    const ScanTargetMode completedMode = m_scanTargetMode;
    m_pendingBackFrontCount = -1;
    m_pendingBackStartIndex = 0;
    m_inBackSidesPass = false;
    m_scanningDuplexFronts = false;
    m_backPassStreamedPageIds.clear();
    setBusyState(false);
    m_pipelineArmed = true;
    m_pipelineWasArmed = true;

    QStringList remaining;
    for (const QString &p : paths) {
        if (!m_streamedScanPaths.contains(p))
            remaining.append(p);
    }
    const int streamedCount = m_streamedScanPaths.size();
    const bool hadSnapshot = m_streamedScanSnapshotPushed;
    m_streamedScanPaths.clear();
    m_streamedScanSnapshotPushed = false;
    m_streamedScannedTotal = qMax(paths.size(), streamedCount);

    if (backTarget > 0 || wasBackPass) {
        const bool wasBooklet = m_activeBookletScan;
        const int effDpi = wasBooklet ? m_activeBookletDpi : m_settings.scanDpi;
        const QString effEnhance = wasBooklet ? QStringLiteral("none") : m_settings.defaultEnhanceMode;
        m_markFirstScannedPageNewDoc = false;
        resetScanTargetState();
        if (!remaining.isEmpty()) {
            const QList<PageItem> added = m_workspace.appendImagePaths(
                remaining, effDpi, {}, effEnhance, !hadSnapshot);
            notifyWorkspaceChanged(NotifyAllDoc);
            for (const PageItem &item : added)
                enqueueAnalysisOrBackgroundForPage(item, false);
        }
        const int totalBacksAdded = streamedCount + remaining.size();
        if (totalBacksAdded <= 0 || backTarget <= 0) {
            setError(tr("No back pages were scanned. Load the flipped stack into the feeder and try Scan Backs again."));
            return;
        }
        m_workspace.interleaveBacks(backTarget, m_settings.reverseBackOrder, backStart);
        m_activeBookletScan = false;
        m_awaitingBackSides = false;
        m_duplexFrontCount = 0;
        m_duplexStartIndex = 0;
        m_workspace.setSelectedPageIndex(qBound(0, backStart, m_workspace.pageCount() - 1));
        notifyWorkspaceChanged(NotifyAllDoc | NotifyDuplex);
        setStatus(tr("Scanned %n back pages and interleaved with fronts.", "", totalBacksAdded));
        if (wasBooklet) {
            if (m_analyzeRunning > 0 || !m_analyzeQueue.isEmpty())
                m_pendingBookletReadyAfterAnalysis = true;
            else if (canUnfoldBooklet())
                emit bookletScanReady();
        } else if (m_settings.skipBlankPages) {
            removeBlankPagesInternal(false);
        } else {
            scheduleBackgroundAiPrefetch();
        }
        return;
    }

    if (!remaining.isEmpty()) {
        const int effDpi = m_activeBookletScan ? m_activeBookletDpi : m_settings.scanDpi;
        bool pushSnap = !hadSnapshot;
        QList<PageItem> addedList;
        for (const QString &p : remaining) {
            bool inserted = false;
            const PageItem item = applyScanTargetPage(p, effDpi, pushSnap, &inserted);
            if (inserted) {
                pushSnap = false;
                addedList.append(item);
            }
        }
        if (!addedList.isEmpty()) {
            notifyWorkspaceChanged(NotifyAllDoc);
            const bool allowBlankCheck = !m_activeBookletScan &&
                                         !duplexFronts &&
                                         (completedMode == ScanTargetMode::Append) &&
                                         m_settings.skipBlankPages;
            for (const PageItem &item : addedList)
                enqueueAnalysisOrBackgroundForPage(item, allowBlankCheck);
        }
    }
    m_markFirstScannedPageNewDoc = false;
    resetScanTargetState();

    if (duplexFronts) {
        const int frontsScanned = qMax(0, m_workspace.pageCount() - m_scanBatchStartIndex);
        if (frontsScanned <= 0) {
            if (m_activeBookletScan) {
                m_activeBookletScan = false;
                emit duplexStateChanged();
                emit bookletScanAborted();
            }
            setError(tr("No pages were scanned. Check the feeder and try again."));
            return;
        }
        m_awaitingBackSides = true;
        m_duplexStartIndex = m_scanBatchStartIndex;
        m_duplexFrontCount = frontsScanned;
        emit duplexStateChanged();
        setStatus(tr("Scanned %n front pages. Flip the stack and load it into the feeder for back sides.",
                     "", frontsScanned));
        return;
    }

    const bool finishedBooklet = m_activeBookletScan;
    if (m_activeBookletScan) {
        m_activeBookletScan = false;
        emit duplexStateChanged();
    }

    if (m_analyzeRunning > 0 || !m_analyzeQueue.isEmpty())
        m_scanFinishedWhileAnalyzing = true;

    const int kept = qMax(0, m_streamedScannedTotal - m_streamedSkippedBlanks);
    if (completedMode == ScanTargetMode::ReplacePage && m_streamedScannedTotal > 0) {
        setStatus(m_streamedScannedTotal == 1
                      ? tr("Replaced page with new scan.")
                      : tr("Replaced page (%n scanned).", "", m_streamedScannedTotal));
    } else if ((completedMode == ScanTargetMode::InsertBefore ||
                completedMode == ScanTargetMode::InsertAfter) &&
               m_streamedScannedTotal > 0) {
        setStatus(tr("Inserted %n scanned page(s).", "", m_streamedScannedTotal));
    } else if (m_streamedSkippedBlanks > 0) {
        setStatus(tr("Scanned %n pages.", "", kept) + QStringLiteral(" ") +
                  tr("(%n blank skipped)", "", m_streamedSkippedBlanks));
    } else {
        setStatus(tr("Scanned %n pages.", "", m_streamedScannedTotal));
    }

    if (finishedBooklet) {
        if (m_streamedScannedTotal <= 0) {
            emit bookletScanAborted();
        } else if (m_analyzeRunning > 0 || !m_analyzeQueue.isEmpty()) {
            m_pendingBookletReadyAfterAnalysis = true;
        } else if (canUnfoldBooklet()) {
            emit bookletScanReady();
        }
    } else {
        scheduleBackgroundAiPrefetch();
    }
}

void Backend::onScannerFailed(const QString &error) {
    const bool wasBackPass = m_inBackSidesPass;
    const QSet<int> partialBackIds = m_backPassStreamedPageIds;
    m_pendingBackFrontCount = -1;
    m_pendingBackStartIndex = 0;
    m_inBackSidesPass = false;
    m_backPassStreamedPageIds.clear();
    m_scanningDuplexFronts = false;
    m_markFirstScannedPageNewDoc = false;
    m_pendingBookletReadyAfterAnalysis = false;
    m_streamedScanPaths.clear();
    m_streamedScanSnapshotPushed = false;
    m_scanFinishedWhileAnalyzing = false;
    resetScanTargetState();
    setBusyState(false);

    if (wasBackPass) {
        if (!partialBackIds.isEmpty()) {
            m_workspace.removePagesByIds(partialBackIds, false);
            notifyWorkspaceChanged(NotifyAllDoc);
        }
        setError(error);
        return;
    }

    if (m_activeBookletScan) {
        m_activeBookletScan = false;
        emit duplexStateChanged();
        emit bookletScanAborted();
    }
    setError(error);
}

void Backend::onScannerCancelled() {
    const int streamedCount = m_streamedScanPaths.size();
    const bool wasBackPass = m_inBackSidesPass;
    const QSet<int> partialBackIds = m_backPassStreamedPageIds;
    m_pendingBackFrontCount = -1;
    m_pendingBackStartIndex = 0;
    m_inBackSidesPass = false;
    m_backPassStreamedPageIds.clear();
    m_scanningDuplexFronts = false;
    m_markFirstScannedPageNewDoc = false;
    m_pendingBookletReadyAfterAnalysis = false;
    m_streamedScanPaths.clear();
    m_streamedScanSnapshotPushed = false;
    m_scanFinishedWhileAnalyzing = false;
    resetScanTargetState();
    setBusyState(false);

    if (wasBackPass) {
        if (!partialBackIds.isEmpty()) {
            m_workspace.removePagesByIds(partialBackIds, false);
            notifyWorkspaceChanged(NotifyAllDoc);
        }
        setStatus(tr("Back-side scan cancelled. Reload back sides and click Scan Backs to retry."));
        return;
    }

    if (m_activeBookletScan) {
        m_activeBookletScan = false;
        emit duplexStateChanged();
        emit bookletScanAborted();
    }
    if (streamedCount > 0)
        setStatus(tr("Scan cancelled (%n pages kept).", "", streamedCount));
    else
        setStatus(tr("Scan cancelled."));
}

void Backend::enqueueAnalysisOrBackgroundForPage(const PageItem &page, bool checkBlank) {
    if (m_shuttingDown.load())
        return;
    const bool effDeskew = m_activeBookletScan ? true : m_settings.autoDeskew;
    const bool effBlank = m_activeBookletScan ? false : checkBlank;
    const bool effCrop = m_activeBookletScan ? false : m_settings.autoCrop;
    const bool skipBg = m_activeBookletScan;
    if (!effDeskew && !effBlank && !effCrop) {
        if (!skipBg)
            enqueueBackgroundWorkForPage(page);
        return;
    }
    const bool alreadyQueued = std::any_of(m_analyzeQueue.cbegin(), m_analyzeQueue.cend(),
                                           [&](const AnalyzeTask &t) { return t.page.id == page.id; });
    if (m_analyzeInFlight.contains(page.id) || alreadyQueued)
        return;

    m_analyzeQueue.append(AnalyzeTask{page, effDeskew, effBlank, effCrop, skipBg});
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

        spawnBackgroundThread([this, task, wsGen]() {
            if (m_shuttingDown.load())
                return;

            const PageAnalysisResult res =
                (wsGen == m_workspaceGeneration.load())
                    ? PageEnhancer::analyzePageFile(task.page.imagePath, task.page.rotation,
                                                    task.checkSkew, task.checkBlank,
                                                    task.checkCrop, task.page.fineAngle, task.page.dpi)
                    : PageAnalysisResult{};

            QMetaObject::invokeMethod(this, [this, task, wsGen, res]() {
                m_analyzeInFlight.remove(task.page.id);
                --m_analyzeRunning;

                if (!m_shuttingDown.load() && wsGen == m_workspaceGeneration.load()) {
                    const int idx = m_workspace.indexOfPageId(task.page.id);
                    if (idx >= 0) {
                        if (task.checkBlank && res.isBlank) {
                            m_workspace.removePagesByIds({task.page.id}, false);
                            ++m_streamedSkippedBlanks;
                            notifyWorkspaceChanged(NotifyAllDoc | ResetDuplexIfEmpty);
                            if (m_scanFinishedWhileAnalyzing && !m_busy && m_analyzeRunning == 0 && m_analyzeQueue.isEmpty()) {
                                const int kept = qMax(0, m_streamedScannedTotal - m_streamedSkippedBlanks);
                                setStatus(tr("Scanned %n pages.", "", kept) + QStringLiteral(" ") +
                                          tr("(%n blank skipped)", "", m_streamedSkippedBlanks));
                            }
                            if (m_analyzeRunning == 0 && m_analyzeQueue.isEmpty()) {
                                m_scanFinishedWhileAnalyzing = false;
                                if (m_pendingBookletReadyAfterAnalysis) {
                                    m_pendingBookletReadyAfterAnalysis = false;
                                    if (canUnfoldBooklet())
                                        emit bookletScanReady();
                                } else if (m_pendingAiPrefetchAfterAnalysis) {
                                    m_pendingAiPrefetchAfterAnalysis = false;
                                    scheduleBackgroundAiPrefetch();
                                }
                            }
                            pumpAnalyzeQueue();
                            return;
                        }

                        bool modified = false;
                        if (task.checkSkew)
                            m_workspace.pagesMutable()[idx].autoDeskewChecked = true;
                        const double minSkew = task.checkCrop ? 0.2 : 0.3;
                        if ((task.checkSkew || task.checkCrop) && std::abs(res.skewAngle) >= minSkew &&
                            std::abs(m_workspace.pages().at(idx).fineAngle) < 0.05) {
                            m_workspace.pagesMutable()[idx].fineAngle = PageEnhancer::clampFineAngle(res.skewAngle);
                            modified = true;
                        }
                        if (task.checkCrop && PageEnhancer::hasCrop(res.cropRect) &&
                            !PageEnhancer::hasCrop(m_workspace.pages().at(idx).cropRect)) {
                            m_workspace.pagesMutable()[idx].cropRect = PageEnhancer::normalizeCropRect(res.cropRect);
                            modified = true;
                        }
                        if (modified) {
                            m_workspace.bumpRevision();
                            int flags = NotifyPages | SyncProvider;
                            if (idx == m_workspace.selectedPageIndex())
                                flags |= NotifySelected;
                            notifyWorkspaceChanged(flags);
                        }

                        if (!task.skipPostBackground)
                            enqueueBackgroundWorkForPage(m_workspace.pages().at(idx));
                    }

                    if (m_analyzeRunning == 0 && m_analyzeQueue.isEmpty()) {
                        m_scanFinishedWhileAnalyzing = false;
                        if (m_pendingBookletReadyAfterAnalysis) {
                            m_pendingBookletReadyAfterAnalysis = false;
                            if (canUnfoldBooklet())
                                emit bookletScanReady();
                        } else if (m_pendingAiPrefetchAfterAnalysis) {
                            m_pendingAiPrefetchAfterAnalysis = false;
                            scheduleBackgroundAiPrefetch();
                        }
                    }
                }
                pumpAnalyzeQueue();
            }, Qt::QueuedConnection);
        });
    }
}

void Backend::enqueueBackgroundWorkForPage(const PageItem &page, bool includePreviewOcr) {
    if (m_shuttingDown.load())
        return;

    if (includePreviewOcr) {
        const QString lang = m_settings.ocrLanguage.trimmed().isEmpty()
                                 ? Archiver::detectDefaultOcrLang()
                                 : m_settings.ocrLanguage.trimmed();

        const QString previewKey = AiNamer::pageOcrCacheKey(page, lang);
        const bool previewQueued = std::any_of(m_previewOcrQueue.cbegin(), m_previewOcrQueue.cend(),
                                               [&](const PreviewOcrTask &t) { return t.cacheKey == previewKey; });
        if (!m_pageOcrCache.contains(previewKey) && !m_previewOcrInFlight.contains(previewKey) && !previewQueued) {
            m_previewOcrQueue.append(PreviewOcrTask{page, lang, previewKey});
            pumpPreviewOcrQueue();
        }
    }

    const bool hasQpdf = !Archiver::findExecutable(QStringLiteral("qpdf")).isEmpty();
    const bool needsPreOcr = !(hasQpdf && Archiver::isPageLosslessNativePdf(page) && page.sourcePdfHasText);
    if (needsPreOcr && m_settings.ocrEnabled && !Archiver::findExecutable(QStringLiteral("ocrmypdf")).isEmpty()) {
        const OcrOptions opts = m_settings.ocrOptionsForPage(page, 1);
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
    for (const PageItem &p : m_workspace.pages())
        enqueueBackgroundWorkForPage(p);
}

void Backend::pumpPreviewOcrQueue() {
    if (m_shuttingDown.load())
        return;

    while (m_previewOcrRunning < kMaxPreviewOcrWorkers && !m_previewOcrQueue.isEmpty()) {
        const PreviewOcrTask task = m_previewOcrQueue.takeFirst();
        if (m_workspace.indexOfPageId(task.page.id) < 0 ||
            m_pageOcrCache.contains(task.cacheKey) ||
            m_previewOcrInFlight.contains(task.cacheKey)) {
            continue;
        }

        m_previewOcrInFlight.insert(task.cacheKey);
        ++m_previewOcrRunning;
        const int wsGen = m_workspaceGeneration.load();

        spawnBackgroundThread([this, task, wsGen]() {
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
    }
}

void Backend::pumpPreOcrQueue() {
    if (m_shuttingDown.load() || m_archiving || !m_settings.ocrEnabled)
        return;

    const QString workPath = m_workDir.path();
    while (m_preOcrRunning < kMaxPreOcrWorkers && !m_preOcrQueue.isEmpty()) {
        const PreOcrTask task = m_preOcrQueue.takeFirst();
        if (m_workspace.indexOfPageId(task.page.id) < 0)
            continue;
        const QString existing = m_pagePreOcrPdfCache.value(task.cacheKey);
        if ((!existing.isEmpty() && QFileInfo::exists(existing)) || m_preOcrInFlight.contains(task.cacheKey))
            continue;

        m_preOcrInFlight.insert(task.cacheKey);
        ++m_preOcrRunning;
        const int wsGen = m_workspaceGeneration.load();

        spawnBackgroundThread([this, task, wsGen, workPath]() {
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

                bool prepared = false;
                if (Archiver::isPageLosslessNativePdf(task.page) &&
                    !Archiver::findExecutable(QStringLiteral("qpdf")).isEmpty()) {
                    prepared = Archiver::extractPdfPage(task.page.sourcePdfPath,
                                                        task.page.sourcePdfPage,
                                                        task.page.rotation,
                                                        rawPdf, nullptr);
                }
                if (!prepared)
                    prepared = Archiver::assemblePdf({task.page}, rawPdf, nullptr);
                if (prepared) {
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
    }
    emit preOcrChanged();
}

void Backend::maybeTriggerEarlyAiAfterPreviewOcr(int finishedPageId, const QString &extractedText) {
    if (!m_settings.aiAutoFillOnScan || m_workspace.isEmpty() || m_aiBusy)
        return;
    if (extractedText.trimmed().size() < 60)
        return;
    if (finishedPageId != m_workspace.pages().first().id || m_earlyAiTriggeredAnchorId == finishedPageId)
        return;
    if (m_workspace.activeDocAnchorId() != finishedPageId)
        return;

    const DocMeta meta = m_workspace.metaForAnchor(finishedPageId);
    if (!meta.title.trimmed().isEmpty() && !meta.party.trimmed().isEmpty())
        return;

    m_earlyAiTriggeredAnchorId = finishedPageId;
    runAiNamingForActiveDoc(true);
}

void Backend::scheduleBackgroundAiPrefetch() {
    if (!m_settings.aiAutoFillOnScan || m_workspace.isEmpty() || m_awaitingBackSides || m_aiBusy)
        return;

    if (m_analyzeRunning > 0 || !m_analyzeQueue.isEmpty()) {
        m_pendingAiPrefetchAfterAnalysis = true;
        return;
    }

    const int anchorId = m_workspace.activeDocAnchorId();
    if (m_earlyAiTriggeredAnchorId == anchorId)
        return;

    const DocMeta &meta = m_workspace.activeDocMeta();
    if (!meta.title.trimmed().isEmpty() && !meta.party.trimmed().isEmpty())
        return;

    m_earlyAiTriggeredAnchorId = anchorId;
    runAiNamingForActiveDoc(true);
}

bool Backend::applyAiSuggestionToAnchor(int anchorPageId, const AiSuggestion &suggestion, bool automatic) {
    const QList<DocRange> curRanges = m_workspace.computeDocumentRanges();
    const bool anchorValid = std::any_of(curRanges.cbegin(), curRanges.cend(),
                                         [&](const DocRange &r) { return r.anchorPageId == anchorPageId; });
    if (!anchorValid)
        return false;

    const int prevSel = m_workspace.selectedPageIndex();
    const bool isSelectedAnchor = (m_workspace.activeDocAnchorId() == anchorPageId);
    DocMeta updated = m_workspace.metaForAnchor(anchorPageId);
    bool filledAny = false;
    bool subfolderUpdated = false;
    auto maybeSet = [&](QString &field, const QString &val, bool guardEmpty, bool editedGuard = false) {
        if (val.isEmpty())
            return;
        if (automatic && (editedGuard || (guardEmpty && !field.trimmed().isEmpty())))
            return;
        field = val;
        filledAny = true;
    };
    maybeSet(updated.date, suggestion.date, false, updated.dateEdited);
    maybeSet(updated.title, suggestion.title, true);
    maybeSet(updated.party, suggestion.party, true);

    const bool userCustomizedSubfolder =
        updated.hasCustomSubfolder ||
        (m_selectedSubfolder.trimmed() != m_settings.defaultSubfolder.trimmed());
    if (!suggestion.subfolder.isEmpty() && (!automatic || !userCustomizedSubfolder)) {
        updated.subfolder = suggestion.subfolder;
        updated.hasCustomSubfolder = true;
        subfolderUpdated = true;
        filledAny = true;
    }

    if (!filledAny)
        return false;

    const auto &pages = m_workspace.pages();
    for (const DocRange &r : curRanges) {
        if (r.anchorPageId == anchorPageId && r.startPage < pages.size()) {
            m_workspace.setSelectedPageIndex(r.startPage);
            DocMeta &targetMeta = m_workspace.activeDocMeta();
            targetMeta.date = updated.date;
            targetMeta.title = updated.title;
            targetMeta.party = updated.party;
            if (subfolderUpdated) {
                targetMeta.subfolder = updated.subfolder;
                targetMeta.hasCustomSubfolder = updated.hasCustomSubfolder;
            }
            break;
        }
    }
    m_workspace.setSelectedPageIndex(prevSel);
    if (isSelectedAnchor) {
        emit namingChanged();
        if (subfolderUpdated)
            emit subfolderChanged();
    }
    emit documentsChanged();
    if (m_workspace.hasUnsavedWork())
        scheduleSessionSave();
    return true;
}

void Backend::runAiNamingForActiveDoc(bool automatic) {
    const QList<DocRange> ranges = m_workspace.computeDocumentRanges();
    if (ranges.isEmpty())
        return;

    const int docIdx = qBound(0, m_workspace.activeDocumentIndex(), ranges.size() - 1);
    const DocRange targetRange = ranges.at(docIdx);
    const QList<PageItem> pagesCopy = m_workspace.pages().mid(targetRange.startPage,
                                                              targetRange.endPage - targetRange.startPage + 1);
    const QString pdfCopy = (ranges.size() == 1) ? m_workspace.unmodifiedSourcePdf() : QString();
    const QString langCopy = m_settings.ocrLanguage;
    const AiConfig cfg{m_settings.aiProvider, m_settings.aiEndpoint, m_settings.aiModel, m_settings.aiApiKey};
    const QHash<QString, QString> cacheSnapshot = m_pageOcrCache;
    const QStringList subfoldersSnapshot = m_subfolders;
    const QStringList recentSendersSnapshot = m_settings.recentSenders;
    const QString destCopy = m_settings.archiveDestination;
    const int anchorPageId = targetRange.anchorPageId;

    startAiWorker(automatic ? tr("Auto-reading title and party...") : tr("Reading text for AI naming..."),
                  [this, pagesCopy, pdfCopy, langCopy, cfg, cacheSnapshot, subfoldersSnapshot, recentSendersSnapshot,
                   destCopy, anchorPageId, automatic](int gen) {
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

        QStringList effectiveSubfolders = subfoldersSnapshot;
        bool discoveredLocalSubfolders = false;
        if (effectiveSubfolders.isEmpty() && !destCopy.trimmed().isEmpty() && !Archiver::isSmbDestination(destCopy)) {
            effectiveSubfolders = Archiver::listSubfolders(destCopy, nullptr, nullptr);
            discoveredLocalSubfolders = !effectiveSubfolders.isEmpty();
        }

        AiSuggestion suggestion;
        const bool ok = AiNamer::suggestMetadata(docText, cfg, &suggestion, &error,
                                                 effectiveSubfolders, recentSendersSnapshot);

        QMetaObject::invokeMethod(this, [this, gen, ok, suggestion, error, anchorPageId, automatic, newCache,
                                         destCopy, effectiveSubfolders, discoveredLocalSubfolders]() {
            for (auto it = newCache.cbegin(); it != newCache.cend(); ++it)
                m_pageOcrCache.insert(it.key(), it.value());

            if (discoveredLocalSubfolders && m_subfolders.isEmpty() &&
                destCopy == m_settings.archiveDestination && !effectiveSubfolders.isEmpty()) {
                m_subfolders = effectiveSubfolders;
                emit subfoldersChanged();
            }

            if (gen != m_aiGeneration.load())
                return;

            setAiBusyState(false);
            if (!ok) {
                if (!automatic && !error.isEmpty())
                    setError(error);
                return;
            }

            if (applyAiSuggestionToAnchor(anchorPageId, suggestion, automatic) &&
                (!automatic || m_errorMessage.isEmpty())) {
                setStatus(tr("AI filled details via %1").arg(suggestion.usedProvider));
            }
        }, Qt::QueuedConnection);
    });
}

void Backend::autoFillWithAi() {
    if (m_busy || m_aiBusy)
        return;
    if (m_workspace.isEmpty()) {
        setError(tr("Scan or import at least one page before running AI auto-fill."));
        return;
    }

    clearMessages();
    runAiNamingForActiveDoc(false);
}

void Backend::autoSplitWithAi() {
    if (m_busy || m_aiBusy)
        return;
    if (m_workspace.isEmpty()) {
        setError(tr("Scan or import at least one page before splitting."));
        return;
    }
    if (m_workspace.pageCount() == 1) {
        autoFillWithAi();
        return;
    }

    clearMessages();

    const QList<PageItem> pagesCopy = m_workspace.pages();
    QList<int> pageIds;
    pageIds.reserve(pagesCopy.size());
    for (const PageItem &p : pagesCopy)
        pageIds.append(p.id);

    const QString pdfCopy = m_workspace.unmodifiedSourcePdf();
    const QString langCopy = m_settings.ocrLanguage;
    const AiConfig cfg{m_settings.aiProvider, m_settings.aiEndpoint, m_settings.aiModel, m_settings.aiApiKey};
    const QHash<QString, QString> cacheSnapshot = m_pageOcrCache;
    const QStringList subfoldersSnapshot = m_subfolders;
    const QStringList recentSendersSnapshot = m_settings.recentSenders;
    const QString destCopy = m_settings.archiveDestination;

    startAiWorker(tr("Reading pages in parallel for AI split..."),
                  [this, pagesCopy, pageIds, pdfCopy, langCopy, cfg, cacheSnapshot, subfoldersSnapshot,
                   recentSendersSnapshot, destCopy](int gen) {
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

        QStringList effectiveSubfolders = subfoldersSnapshot;
        bool discoveredLocalSubfolders = false;
        if (effectiveSubfolders.isEmpty() && !destCopy.trimmed().isEmpty() && !Archiver::isSmbDestination(destCopy)) {
            effectiveSubfolders = Archiver::listSubfolders(destCopy, nullptr, nullptr);
            discoveredLocalSubfolders = !effectiveSubfolders.isEmpty();
        }

        QList<AiDocSplit> splits;
        QString usedProvider, error;
        const bool ok = AiNamer::suggestDocumentSplits(pageTexts, cfg, &splits, &usedProvider, &error,
                                                       effectiveSubfolders, recentSendersSnapshot);

        QMetaObject::invokeMethod(this, [this, gen, ok, splits, usedProvider, error, pageIds, newCache,
                                         destCopy, effectiveSubfolders, discoveredLocalSubfolders]() {
            for (auto it = newCache.cbegin(); it != newCache.cend(); ++it)
                m_pageOcrCache.insert(it.key(), it.value());

            if (discoveredLocalSubfolders && m_subfolders.isEmpty() &&
                destCopy == m_settings.archiveDestination && !effectiveSubfolders.isEmpty()) {
                m_subfolders = effectiveSubfolders;
                emit subfoldersChanged();
            }

            if (gen != m_aiGeneration.load())
                return;

            setAiBusyState(false);
            if (!ok) {
                setError(error);
                return;
            }

            const auto &curPages = m_workspace.pages();
            if (curPages.size() != pageIds.size())
                return;
            for (int i = 0; i < pageIds.size(); ++i) {
                if (curPages.at(i).id != pageIds.at(i))
                    return;
            }

            m_workspace.applyDocumentSplits(splits);
            notifyWorkspaceChanged(NotifyPages | NotifyDocuments | NotifyNaming | NotifySubfolder | NotifyHistory | NotifyState);
            if (splits.size() > 1)
                setStatus(tr("AI split into %n documents via %1", "", splits.size()).arg(usedProvider));
            else
                setStatus(tr("AI kept all pages as 1 document via %1").arg(usedProvider));
        }, Qt::QueuedConnection);
    });
}

void Backend::recordRecentSender(const QString &senderName) {
    const QString clean = senderName.trimmed();
    if (clean.isEmpty())
        return;
    m_settings.recordRecentSender(clean);
    persistSettings();
    emit settingsChanged();
}

void Backend::removeRecentSender(const QString &senderName) {
    if (!m_settings.removeRecentSender(senderName))
        return;
    persistSettings();
    emit settingsChanged();
}

void Backend::clearRecentSenders() {
    if (!m_settings.clearRecentSenders())
        return;
    persistSettings();
    emit settingsChanged();
}

PdfMetadata Backend::metadataForDocMeta(const DocMeta &meta) const {
    PdfMetadata pm;
    pm.title = meta.title.trimmed();
    pm.author = meta.party.trimmed();
    pm.subject = meta.title.trimmed();
    pm.creationDate = meta.date.trimmed();
    return pm;
}

Backend::ArchiveJobItem Backend::buildActiveArchiveJob(bool includeDestination) const {
    const QList<DocRange> ranges = m_workspace.computeDocumentRanges();
    const int docIdx = qBound(0, m_workspace.activeDocumentIndex(), ranges.size() - 1);
    const DocRange targetRange = ranges.at(docIdx);
    const DocMeta meta = m_workspace.metaForAnchor(targetRange.anchorPageId);

    ArchiveJobItem job;
    job.anchorPageId = targetRange.anchorPageId;
    job.pages = m_workspace.pages().mid(targetRange.startPage, targetRange.endPage - targetRange.startPage + 1);
    job.directSourcePdf = (ranges.size() == 1) ? m_workspace.unmodifiedSourcePdf() : QString();
    if (includeDestination) {
        job.destDir = Archiver::joinDestination(m_settings.archiveDestination,
                                              Workspace::effectiveSubfolder(meta, m_selectedSubfolder));
    }
    job.filename = Archiver::formatFilename(m_settings.namingTemplate, meta.date, meta.title, meta.party);
    job.sender = meta.party;
    job.pdfMeta = metadataForDocMeta(meta);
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
                                      QString *errorOut, int minKeepCount) const {
    const QString dirPath = clipboardStagingDir();
    QDir dir(dirPath);
    if (!dir.mkpath(QStringLiteral("."))) {
        if (errorOut)
            *errorOut = tr("Unable to prepare clipboard staging folder: %1").arg(dirPath);
        return {};
    }

    // Prune staged PDFs older than 24 hours or beyond max(12, minKeepCount) recent entries.
    const int keepLimit = qMax(12, minKeepCount);
    const QDateTime cutoff = QDateTime::currentDateTimeUtc().addSecs(-86400);
    const QFileInfoList existing = dir.entryInfoList({QStringLiteral("*.pdf")}, QDir::Files, QDir::Time);
    for (int i = 0; i < existing.size(); ++i) {
        const QFileInfo &fi = existing.at(i);
        if (i >= keepLimit || fi.lastModified().toUTC() < cutoff)
            QFile::remove(fi.absoluteFilePath());
    }

    const QString targetPath = dir.filePath(filenameForStagedPdf(desiredFilename));
    if (!Archiver::copyFileAtomically(sourcePdfPath, targetPath, true, errorOut))
        return {};
    return QFileInfo(targetPath).absoluteFilePath();
}

bool Backend::copyLocalFilesToClipboard(const QStringList &absFilePaths, QString *errorOut) {
    QList<QUrl> urls;
    QStringList canonicalPaths;
    QByteArray gnomeData("copy");
    QSet<QString> seen;

    for (const QString &rawPath : absFilePaths) {
        const QFileInfo fi(rawPath);
        if (!fi.exists() || fi.size() <= 0)
            continue;
        const QString canonicalPath = fi.absoluteFilePath();
        if (seen.contains(canonicalPath))
            continue;
        seen.insert(canonicalPath);
        const QUrl fileUrl = QUrl::fromLocalFile(canonicalPath);
        urls.append(fileUrl);
        canonicalPaths.append(canonicalPath);
        gnomeData += '\n' + fileUrl.toEncoded();
    }

    if (canonicalPaths.isEmpty()) {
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

    auto *mime = new QMimeData();
    mime->setUrls(urls);
    mime->setData(QStringLiteral("x-special/gnome-copied-files"), gnomeData);
    mime->setData(QStringLiteral("application/x-kde-cutselection"), QByteArray("0"));
    mime->setText(canonicalPaths.join(QLatin1Char('\n')));
    cb->setMimeData(mime);
    m_lastCopiedClipboardPdfs = canonicalPaths;
    return true;
}

bool Backend::copyLocalFileToClipboard(const QString &absFilePath, QString *errorOut) {
    return copyLocalFilesToClipboard({absFilePath}, errorOut);
}

int Backend::lastExportedPdfCount() const {
    if (!m_lastExportedPdfPaths.isEmpty()) {
        int count = 0;
        QSet<QString> seen;
        for (const QString &p : m_lastExportedPdfPaths) {
            if (p.isEmpty() || seen.contains(p))
                continue;
            const QFileInfo fi(p);
            if (fi.exists() && fi.size() > 0) {
                seen.insert(p);
                ++count;
            }
        }
        return count;
    }
    const QFileInfo fi(m_lastExportedPdfPath);
    return (!m_lastExportedPdfPath.isEmpty() && fi.exists() && fi.size() > 0) ? 1 : 0;
}

void Backend::copyLastArchivedPdf() {
    QStringList candidates = m_lastExportedPdfPaths;
    if (candidates.isEmpty() && !m_lastExportedPdfPath.isEmpty())
        candidates.append(m_lastExportedPdfPath);

    QStringList validPaths;
    QSet<QString> seen;
    for (const QString &p : candidates) {
        if (p.isEmpty() || seen.contains(p))
            continue;
        const QFileInfo fi(p);
        if (fi.exists() && fi.size() > 0) {
            seen.insert(p);
            validPaths.append(p);
        }
    }

    if (validPaths.isEmpty()) {
        setError(tr("No generated PDF file is available to copy."));
        return;
    }
    clearMessages();
    QString error;
    if (!copyLocalFilesToClipboard(validPaths, &error)) {
        setError(error);
        return;
    }
    if (validPaths.size() == 1)
        setStatus(tr("Copied %1 to clipboard.").arg(QFileInfo(validPaths.first()).fileName()));
    else
        setStatus(tr("Copied %n PDFs to clipboard.", "", validPaths.size()));
}

void Backend::runSingleDocumentExport(ExportMode mode, const QString &saveTargetPath) {
    if (m_busy || m_workspace.isEmpty())
        return;

    if (m_pdfEncryptEnabled && m_pdfPassword.isEmpty()) {
        setError(tr("Enter a password to encrypt the PDF, or disable PDF encryption."));
        return;
    }

    clearMessages();

    const int docCount = documentCount();
    const ArchiveJobItem job = buildActiveArchiveJob(mode == ExportMode::Archive);
    const bool removeAfterArchive = (mode == ExportMode::Archive) && (docCount > 1);
    const bool doOcr = m_settings.ocrEnabled;
    const OcrOptions baseOcrOpts = m_settings.baseOcrOptions(0);
    const QHash<QString, QString> preOcrCache = m_pagePreOcrPdfCache;
    const QString workPath = m_workDir.path();
    const QString cleanTarget = saveTargetPath.trimmed();
    const QString passwordCopy = m_pdfEncryptEnabled ? m_pdfPassword : QString();

    m_archiving = true;
    startWorker(tr("Preparing PDF..."),
                [this, mode, job, removeAfterArchive, doOcr, baseOcrOpts, preOcrCache, workPath, cleanTarget, passwordCopy]() {
        QString error;
        bool authNeeded = false;

        if (mode == ExportMode::Archive &&
            !Archiver::ensureDestinationReady(job.destDir, &error, &authNeeded)) {
            QMetaObject::invokeMethod(this, [this, error, authNeeded]() {
                m_archiving = false;
                setBusyState(false);
                if (!m_shuttingDown.load()) {
                    setError(error, authNeeded);
                    pumpPreOcrQueue();
                }
            }, Qt::QueuedConnection);
            return;
        }

        const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss_zzz"));
        QString builtPdf;
        bool builtIsTemp = false;
        bool ok = Archiver::buildDocumentPdf(
            job.pages, job.directSourcePdf, doOcr, baseOcrOpts, preOcrCache, workPath, stamp,
            [this](const QString &stageMsg) {
                QMetaObject::invokeMethod(this, [this, stageMsg]() {
                    setBusyState(true, stageMsg);
                }, Qt::QueuedConnection);
            },
            &builtPdf, &builtIsTemp, &error, job.pdfMeta, passwordCopy);

        QString resultLocation;
        QString localCopy;
        if (ok) {
            if (mode == ExportMode::Archive) {
                QMetaObject::invokeMethod(this, [this]() {
                    setBusyState(true, tr("Archiving to destination..."));
                }, Qt::QueuedConnection);
                ok = Archiver::archiveFile(builtPdf, job.destDir, job.filename,
                                           &resultLocation, &error, &authNeeded);
                if (ok) {
                    if (!Archiver::isSmbDestination(resultLocation) && QFileInfo::exists(resultLocation)) {
                        localCopy = resultLocation;
                    } else {
                        const QString archivedName = QFileInfo(resultLocation).fileName();
                        localCopy = stagePdfForClipboard(builtPdf,
                                                         archivedName.isEmpty() ? job.filename : archivedName,
                                                         nullptr);
                    }
                }
            } else if (mode == ExportMode::Clipboard) {
                localCopy = stagePdfForClipboard(builtPdf, job.filename, &error);
                ok = !localCopy.isEmpty();
                resultLocation = localCopy;
            } else {
                const QString savingMsg = (mode == ExportMode::OverwriteSource)
                                              ? tr("Saving changes to PDF...")
                                              : tr("Saving copy...");
                QMetaObject::invokeMethod(this, [this, savingMsg]() {
                    setBusyState(true, savingMsg);
                }, Qt::QueuedConnection);
                ok = Archiver::copyFileAtomically(builtPdf, cleanTarget, true, &error);
                if (ok) {
                    resultLocation = cleanTarget;
                    localCopy = QFileInfo(cleanTarget).absoluteFilePath();
                }
            }
            if (builtIsTemp)
                QFile::remove(builtPdf);
        }

        QMetaObject::invokeMethod(this, [this, mode, ok, resultLocation, localCopy, error, authNeeded, job, removeAfterArchive]() {
            m_archiving = false;
            setBusyState(false);
            if (m_shuttingDown.load())
                return;
            if (!ok) {
                setError(error, authNeeded);
                pumpPreOcrQueue();
                return;
            }

            if (!localCopy.isEmpty()) {
                m_lastExportedPdfPath = localCopy;
                m_lastExportedPdfPaths = {localCopy};
            }

            if (mode == ExportMode::Clipboard) {
                QString clipErr;
                if (!copyLocalFileToClipboard(localCopy, &clipErr)) {
                    setError(clipErr);
                    pumpPreOcrQueue();
                    return;
                }
                setStatus(tr("Copied %1 to clipboard.").arg(QFileInfo(localCopy).fileName()));
            } else if (mode == ExportMode::SaveAs) {
                setStatus(tr("Saved copy to %1").arg(resultLocation), resultLocation);
            } else if (mode == ExportMode::OverwriteSource) {
                m_workspace.setArchivedCleanly(true);
                clearDuplexAndBookletState();
                clearSessionStorage();
                emit documentStateChanged();
                setStatus(tr("Saved changes to %1").arg(resultLocation), resultLocation);
            } else {
                recordRecentSender(job.sender);
                if (removeAfterArchive) {
                    bool touchesSplitDoc = false;
                    const int removedBefore = m_awaitingBackSides
                                                  ? removedPagesBeforeSplit(m_workspace, {job.anchorPageId},
                                                                            m_duplexStartIndex, &touchesSplitDoc)
                                                  : 0;
                    m_workspace.removeAnchorIds({job.anchorPageId});
                    if (touchesSplitDoc) {
                        clearDuplexAndBookletState();
                    } else if (m_awaitingBackSides && removedBefore > 0) {
                        m_duplexStartIndex = qMax(0, m_duplexStartIndex - removedBefore);
                    }
                    notifyWorkspaceChanged(NotifyAllDoc | ResetDuplexIfEmpty);
                    reconcileDuplexStateAfterMutation();
                    const int remaining = documentCount();
                    setStatus(tr("Archived %1 (%n remaining)", "", remaining)
                                  .arg(QFileInfo(resultLocation).fileName()),
                              resultLocation);
                } else {
                    m_workspace.setArchivedCleanly(true);
                    clearDuplexAndBookletState();
                    clearSessionStorage();
                    emit documentStateChanged();
                    setStatus(tr("Archived to %1").arg(resultLocation), resultLocation);
                }
                emit archiveSucceeded(resultLocation);
            }
            pumpPreOcrQueue();
        }, Qt::QueuedConnection);
    });
}

void Backend::overwriteSourcePdf() {
    if (m_busy)
        return;
    if (!canOverwriteSourcePdf()) {
        setError(tr("Original PDF file is unavailable to overwrite."));
        return;
    }
    runSingleDocumentExport(ExportMode::OverwriteSource, m_workspace.editableSourcePdf());
}

void Backend::copyDocumentPdfToClipboard() {
    if (m_busy)
        return;
    if (m_workspace.isEmpty()) {
        setError(tr("Scan or import at least one page before copying."));
        return;
    }
    runSingleDocumentExport(ExportMode::Clipboard);
}

void Backend::saveDocumentPdfAs() {
    if (m_busy)
        return;
    if (m_workspace.isEmpty()) {
        setError(tr("Scan or import at least one page before saving."));
        return;
    }
    if (m_pdfEncryptEnabled && m_pdfPassword.isEmpty()) {
        setError(tr("Enter a password to encrypt the PDF, or disable PDF encryption."));
        return;
    }

    clearMessages();
    m_pickerPurpose = PickerPurpose::SavePdfAs;
    m_picker->pickSaveFile(tr("Save PDF Copy As"), previewFilename());
}

void Backend::saveDocumentPdfToPath(const QString &targetPath) {
    if (targetPath.trimmed().isEmpty())
        return;
    runSingleDocumentExport(ExportMode::SaveAs, targetPath);
}

void Backend::archiveDocument() {
    if (m_busy)
        return;
    if (m_workspace.isEmpty()) {
        setError(tr("Scan or import at least one page before archiving."));
        return;
    }
    runSingleDocumentExport(ExportMode::Archive);
}

void Backend::archiveAllDocuments() {
    if (m_busy)
        return;
    if (m_workspace.isEmpty()) {
        setError(tr("Scan or import at least one page before archiving."));
        return;
    }
    if (m_pdfEncryptEnabled && m_pdfPassword.isEmpty()) {
        setError(tr("Enter a password to encrypt the PDF, or disable PDF encryption."));
        return;
    }

    const QList<DocRange> ranges = m_workspace.computeDocumentRanges();
    if (ranges.size() <= 1) {
        archiveDocument();
        return;
    }

    clearMessages();

    QList<ArchiveJobItem> jobs;
    jobs.reserve(ranges.size());
    const auto &allPages = m_workspace.pages();
    for (const DocRange &r : ranges) {
        const DocMeta meta = m_workspace.metaForAnchor(r.anchorPageId);
        ArchiveJobItem job;
        job.anchorPageId = r.anchorPageId;
        job.pages = allPages.mid(r.startPage, r.endPage - r.startPage + 1);
        job.destDir = Archiver::joinDestination(m_settings.archiveDestination,
                                                Workspace::effectiveSubfolder(meta, m_selectedSubfolder));
        job.filename = Archiver::formatFilename(m_settings.namingTemplate, meta.date, meta.title, meta.party);
        job.sender = meta.party;
        job.pdfMeta = metadataForDocMeta(meta);
        jobs.append(job);
    }

    const bool doOcr = m_settings.ocrEnabled;
    const OcrOptions baseOcrOpts = m_settings.baseOcrOptions(0);
    const QHash<QString, QString> preOcrCache = m_pagePreOcrPdfCache;
    const QString workPath = m_workDir.path();
    const QString passwordCopy = m_pdfEncryptEnabled ? m_pdfPassword : QString();

    m_archiving = true;
    startWorker(tr("Preparing %1 documents...").arg(jobs.size()),
                [this, jobs, doOcr, baseOcrOpts, preOcrCache, workPath, passwordCopy]() {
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
                    if (!m_shuttingDown.load()) {
                        setError(error, authNeeded);
                        pumpPreOcrQueue();
                    }
                }, Qt::QueuedConnection);
                return;
            }
            checkedDestDirs.insert(job.destDir);
        }

        QSet<int> succeededAnchorIds;
        QStringList archivedLocations;
        QStringList succeededSenders;
        QStringList exportedLocalCopies;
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
            if (!Archiver::buildDocumentPdf(
                    job.pages, job.directSourcePdf, doOcr, baseOcrOpts, preOcrCache, workPath, stamp,
                    [this, docNum, totalDocs](const QString &stageMsg) {
                        QMetaObject::invokeMethod(this, [this, docNum, totalDocs, stageMsg]() {
                            setBusyState(true, tr("Document %1/%2: %3").arg(docNum).arg(totalDocs).arg(stageMsg));
                        }, Qt::QueuedConnection);
                    },
                    &uploadPdf, &uploadIsTemp, &error, job.pdfMeta, passwordCopy)) {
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
                QString localCopy;
                if (!Archiver::isSmbDestination(archivedLocation) && QFileInfo::exists(archivedLocation)) {
                    localCopy = archivedLocation;
                } else {
                    const QString archivedName = QFileInfo(archivedLocation).fileName();
                    localCopy = stagePdfForClipboard(uploadPdf,
                                                     archivedName.isEmpty() ? job.filename : archivedName,
                                                     nullptr, qMax(12, totalDocs));
                }
                if (!localCopy.isEmpty())
                    exportedLocalCopies.append(localCopy);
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
                                         succeededAnchorIds, archivedLocations, succeededSenders, exportedLocalCopies]() {
            m_archiving = false;
            setBusyState(false);
            if (m_shuttingDown.load())
                return;
            if (!exportedLocalCopies.isEmpty()) {
                m_lastExportedPdfPaths = exportedLocalCopies;
                m_lastExportedPdfPath = exportedLocalCopies.last();
            }
            for (const QString &s : succeededSenders)
                recordRecentSender(s);

            if (failedDocNumber > 0) {
                if (!succeededAnchorIds.isEmpty()) {
                    bool touchesSplitDoc = false;
                    const int removedBefore = m_awaitingBackSides
                                                  ? removedPagesBeforeSplit(m_workspace, succeededAnchorIds,
                                                                            m_duplexStartIndex, &touchesSplitDoc)
                                                  : 0;
                    m_workspace.removeAnchorIds(succeededAnchorIds);
                    if (touchesSplitDoc) {
                        clearDuplexAndBookletState();
                    } else if (m_awaitingBackSides && removedBefore > 0) {
                        m_duplexStartIndex = qMax(0, m_duplexStartIndex - removedBefore);
                    }
                    notifyWorkspaceChanged(NotifyAllDoc | ResetDuplexIfEmpty);
                    reconcileDuplexStateAfterMutation();
                }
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

            m_workspace.setArchivedCleanly(true);
            clearDuplexAndBookletState();
            clearSessionStorage();
            emit documentStateChanged();

            const QString lastLoc = archivedLocations.last();
            auto parentFolderOf = [](const QString &loc) {
                if (Archiver::isSmbDestination(loc)) {
                    QString norm = Archiver::normalizeSmbUri(loc);
                    while (norm.size() > 7 && norm.endsWith(QLatin1Char('/')))
                        norm.chop(1);
                    const int slash = norm.lastIndexOf(QLatin1Char('/'));
                    return (slash > 6) ? norm.left(slash) : norm;
                }
                return QDir::cleanPath(QFileInfo(loc).absolutePath());
            };

            QStringList uniqueFolders;
            for (const QString &loc : archivedLocations) {
                const QString folder = parentFolderOf(loc);
                if (!folder.isEmpty() && !uniqueFolders.contains(folder))
                    uniqueFolders.append(folder);
            }

            QString statusMsg;
            if (uniqueFolders.size() <= 1) {
                const QString folderLoc = uniqueFolders.isEmpty() ? parentFolderOf(lastLoc) : uniqueFolders.first();
                statusMsg = tr("Archived %n PDFs to %1", "", archivedLocations.size())
                                .arg(Archiver::displayDestination(folderLoc));
            } else {
                const bool baseSmb = Archiver::isSmbDestination(m_settings.archiveDestination);
                const QString baseNorm = baseSmb
                                             ? Archiver::displayDestination(m_settings.archiveDestination)
                                             : QDir::cleanPath(m_settings.archiveDestination);
                QStringList labels;
                labels.reserve(uniqueFolders.size());
                for (const QString &folder : uniqueFolders) {
                    const QString folderCmp = baseSmb ? Archiver::displayDestination(folder) : QDir::cleanPath(folder);
                    if (!baseNorm.isEmpty() && folderCmp == baseNorm) {
                        labels.append(tr("Archive root"));
                    } else if (!baseNorm.isEmpty() && folderCmp.startsWith(baseNorm + QLatin1Char('/'))) {
                        labels.append(folderCmp.mid(baseNorm.size() + 1));
                    } else {
                        labels.append(Archiver::displayDestination(folder));
                    }
                }
                const QString summaryLabels = (labels.size() > 3)
                                                  ? QStringLiteral("%1, %2, …").arg(labels.at(0), labels.at(1))
                                                  : labels.join(QStringLiteral(", "));
                statusMsg = tr("Archived %n PDFs across %1 folders (%2)", "", archivedLocations.size())
                                .arg(uniqueFolders.size())
                                .arg(summaryLabels);
            }
            setStatus(statusMsg, lastLoc, archivedLocations);
            emit archiveSucceeded(lastLoc);
            pumpPreOcrQueue();
        }, Qt::QueuedConnection);
    });
}

void Backend::openLastArchived() {
    if (m_lastArchivedLocation.isEmpty())
        return;
    const QStringList targets = m_lastArchivedBatchLocations.isEmpty()
                                    ? QStringList{m_lastArchivedLocation}
                                    : m_lastArchivedBatchLocations;
    QString error;
    if (!Archiver::revealInFileManager(targets, &error))
        setError(error);
}

void Backend::openLastArchivedFile() {
    QString target;
    if (!m_lastArchivedLocation.isEmpty()) {
        if (Archiver::isSmbDestination(m_lastArchivedLocation) || QFileInfo::exists(m_lastArchivedLocation))
            target = m_lastArchivedLocation;
    }
    if (target.isEmpty() && !m_lastExportedPdfPath.isEmpty() && QFileInfo::exists(m_lastExportedPdfPath))
        target = m_lastExportedPdfPath;
    if (target.isEmpty()) {
        setError(tr("Archived file was not found."));
        return;
    }
    QString error;
    if (!Archiver::openLocation(target, &error))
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

void Backend::setStatus(const QString &message, const QString &archivedLocation,
                        const QStringList &archivedBatchLocations) {
    m_errorMessage.clear();
    m_smbAuthNeeded = false;
    m_statusMessage = message;
    if (!archivedLocation.isEmpty()) {
        m_lastArchivedLocation = archivedLocation;
        m_lastArchivedBatchLocations = archivedBatchLocations.isEmpty()
                                           ? QStringList{archivedLocation}
                                           : archivedBatchLocations;
    }
    emit statusChanged();
}

void Backend::clearMessages() {
    m_errorMessage.clear();
    m_smbAuthNeeded = false;
    m_statusMessage.clear();
    emit statusChanged();
}

bool Backend::canUnfoldBooklet() const {
    const int n = activeDocPageCount();
    return n >= 2 && (n % 2) == 0;
}

QVariantMap Backend::detectBookletDefaults(bool runOsd) const {
    BookletDetectionResult det;
    const QList<DocRange> ranges = m_workspace.computeDocumentRanges();
    const int docIdx = m_workspace.activeDocumentIndex();
    if (docIdx >= 0 && docIdx < ranges.size()) {
        const DocRange &range = ranges.at(docIdx);
        const int sideCount = range.endPage - range.startPage + 1;
        if (sideCount >= 1 && range.startPage < m_workspace.pageCount()) {
            const PageItem &front = m_workspace.pages().at(range.startPage);
            const PageItem back = (sideCount >= 2 && range.startPage + 1 <= range.endPage)
                                      ? m_workspace.pages().at(range.startPage + 1)
                                      : PageItem{};
            if (runOsd) {
                det = PageEnhancer::detectBookletOptions(
                    front.imagePath, front.rotation, front.fineAngle, front.cropRect,
                    back.imagePath, back.rotation, back.fineAngle, back.cropRect, true);
            } else {
                QSize px = orientedPagePixelSize(front);
                const QRectF crop = PageEnhancer::normalizeCropRect(front.cropRect);
                if (px.isValid() && !crop.isNull()) {
                    px.setWidth(qMax(1, static_cast<int>(std::lround(px.width() * crop.width()))));
                    px.setHeight(qMax(1, static_cast<int>(std::lround(px.height() * crop.height()))));
                }
                det.isPortraitSource = px.isValid() && (px.height() > px.width());
                det.frontRotation = det.isPortraitSource ? 90 : 0;
                det.backRotation = det.isPortraitSource ? 270 : 0;
            }
        }
    }

    QVariantMap out;
    out.insert(QStringLiteral("duplex"), true);
    out.insert(QStringLiteral("reverseBackPass"), m_settings.reverseBackOrder);
    out.insert(QStringLiteral("outerFirst"), true);
    out.insert(QStringLiteral("swapFrontBack"), false);
    out.insert(QStringLiteral("rtl"), false);
    out.insert(QStringLiteral("frontRotation"), det.frontRotation);
    out.insert(QStringLiteral("backRotation"), det.backRotation);
    out.insert(QStringLiteral("splitRatio"), 0.5);
    out.insert(QStringLiteral("gutterTrimMm"), 0.0);
    out.insert(QStringLiteral("removeTrailingBlanks"), true);
    out.insert(QStringLiteral("autoCropBorders"), true);
    out.insert(QStringLiteral("isPortraitSource"), det.isPortraitSource);
    out.insert(QStringLiteral("usedOsd"), det.usedOsd);
    return out;
}

QList<int> Backend::sampledBookletSheetIndices(int sheetCount) const {
    QList<int> indices;
    if (sheetCount <= 0)
        return indices;
    indices.append(0);
    if (sheetCount >= 3 && !indices.contains(sheetCount / 2))
        indices.append(sheetCount / 2);
    if (sheetCount >= 2 && !indices.contains(1))
        indices.append(1);
    if (sheetCount >= 4 && !indices.contains(sheetCount - 1))
        indices.append(sheetCount - 1);
    return indices;
}

void Backend::cancelBookletDetection() {
    ++m_bookletDetectSeq;
    ++m_bookletCropSeq;
}

void Backend::detectBookletOrientation(const QVariantMap &options) {
    const QList<DocRange> ranges = m_workspace.computeDocumentRanges();
    const int docIdx = m_workspace.activeDocumentIndex();
    if (docIdx < 0 || docIdx >= ranges.size())
        return;
    const DocRange &range = ranges.at(docIdx);
    const int sideCount = range.endPage - range.startPage + 1;
    if (sideCount < 2 || range.startPage + 1 >= m_workspace.pageCount())
        return;

    const BookletOptions opts = parseBookletOptions(options, m_settings.reverseBackOrder);
    const int sheetCount = sideCount / 2;
    const QList<int> sheetIndices = sampledBookletSheetIndices(sheetCount);
    QList<BookletSampleSide> frontSamples;
    QList<BookletSampleSide> backSamples;
    buildBookletSampleLists(m_workspace.pages(), range, sheetIndices, opts, &frontSamples, &backSamples);
    const int wsGen = m_workspaceGeneration.load();
    const int anchorId = range.anchorPageId;
    const int seq = ++m_bookletDetectSeq;

    spawnBackgroundThread([this, frontSamples, backSamples, wsGen, anchorId, seq]() {
        if (m_shuttingDown.load())
            return;
        const BookletDetectionResult det = PageEnhancer::detectBookletMultiSheet(
            frontSamples, backSamples, true, true);
        if (m_shuttingDown.load())
            return;
        QMetaObject::invokeMethod(this, [this, det, wsGen, anchorId, seq]() {
            if (!m_shuttingDown.load() && wsGen == m_workspaceGeneration.load() &&
                seq == m_bookletDetectSeq.load() && m_workspace.activeDocAnchorId() == anchorId) {
                emit bookletOrientationDetected(det.frontRotation, det.backRotation,
                                                det.usedOsd || det.confidentAxis,
                                                det.spreadCropRect);
            }
        }, Qt::QueuedConnection);
    });
}

void Backend::requestBookletAutoCrop(int frontRotation, int backRotation, const QVariantMap &options) {
    const QList<DocRange> ranges = m_workspace.computeDocumentRanges();
    const int docIdx = m_workspace.activeDocumentIndex();
    if (docIdx < 0 || docIdx >= ranges.size()) {
        emit bookletOuterCropDetected({}, false);
        return;
    }
    const DocRange &range = ranges.at(docIdx);
    const int sideCount = range.endPage - range.startPage + 1;
    if (sideCount < 2 || range.startPage + 1 >= m_workspace.pageCount()) {
        emit bookletOuterCropDetected({}, false);
        return;
    }

    const BookletOptions opts = parseBookletOptions(options, m_settings.reverseBackOrder);
    const int sheetCount = sideCount / 2;
    const QList<int> sheetIndices = sampledBookletSheetIndices(sheetCount);
    QList<BookletSampleSide> frontSamples;
    QList<BookletSampleSide> backSamples;
    buildBookletSampleLists(m_workspace.pages(), range, sheetIndices, opts, &frontSamples, &backSamples);
    const int wsGen = m_workspaceGeneration.load();
    const int anchorId = range.anchorPageId;
    const int seq = ++m_bookletCropSeq;

    spawnBackgroundThread([this, frontSamples, backSamples, frontRotation, backRotation, wsGen, anchorId, seq]() {
        if (m_shuttingDown.load())
            return;
        const QRectF cropRect = PageEnhancer::detectBookletOuterCrop(
            frontSamples, backSamples, frontRotation, backRotation);
        if (m_shuttingDown.load())
            return;
        QMetaObject::invokeMethod(this, [this, cropRect, wsGen, anchorId, seq]() {
            if (!m_shuttingDown.load() && wsGen == m_workspaceGeneration.load() &&
                seq == m_bookletCropSeq.load() && m_workspace.activeDocAnchorId() == anchorId) {
                emit bookletOuterCropDetected(cropRect, PageEnhancer::hasCrop(cropRect));
            }
        }, Qt::QueuedConnection);
    });
}

QVariantMap Backend::bookletPreviewState(const QVariantMap &options) const {
    QVariantMap out;
    const QList<DocRange> ranges = m_workspace.computeDocumentRanges();
    const int docIdx = m_workspace.activeDocumentIndex();
    out.insert(QStringLiteral("docCount"), ranges.size());
    out.insert(QStringLiteral("docIndex"), qMax(0, docIdx));

    if (docIdx < 0 || docIdx >= ranges.size()) {
        out.insert(QStringLiteral("valid"), false);
        out.insert(QStringLiteral("sideCount"), 0);
        out.insert(QStringLiteral("error"), tr("No pages in workspace."));
        return out;
    }

    const DocRange &range = ranges.at(docIdx);
    const int sideCount = range.endPage - range.startPage + 1;
    out.insert(QStringLiteral("sideCount"), sideCount);

    if (sideCount < 2 || (sideCount % 2) != 0) {
        out.insert(QStringLiteral("valid"), false);
        out.insert(QStringLiteral("error"),
                   tr("Booklet unfolding requires an even number of scanned sides in the current document (currently %1).")
                       .arg(sideCount));
        return out;
    }

    const BookletOptions opts = parseBookletOptions(options, m_settings.reverseBackOrder);
    const QList<BookletHalfSpec> plan = PageEnhancer::computeBookletPlan(sideCount, opts);
    if (plan.size() < 4) {
        out.insert(QStringLiteral("valid"), false);
        out.insert(QStringLiteral("error"), tr("Unable to compute booklet page order."));
        return out;
    }

    const int sheetCount = sideCount / 2;
    const int totalPages = plan.size();
    const int sheetIdx = qBound(0, options.value(QStringLiteral("previewSheetIndex"), 0).toInt(), sheetCount - 1);
    const auto &allPages = m_workspace.pages();

    // Sheet 0 (for legacy keys & fallback)
    const int s1FrontGlobalIdx = range.startPage + plan.first().sourceIndex;
    const int s1BackGlobalIdx = range.startPage + plan.at(1).sourceIndex;
    const PageItem &s1FrontPage = allPages.at(s1FrontGlobalIdx);
    const PageItem &s1BackPage = allPages.at(s1BackGlobalIdx);
    const QString sheet1FrontUrl = buildBookletPreviewUrl(
        s1FrontPage, opts.frontRotation, QStringLiteral("spread"), opts.splitRatio, opts.gutterTrimMm, {});
    const QString sheet1BackUrl = buildBookletPreviewUrl(
        s1BackPage, opts.backRotation, QStringLiteral("spread"), 1.0 - opts.splitRatio, opts.gutterTrimMm, {});
    const QSizeF s1FrontSizeMm = computeSpreadSizeMm(
        orientedPagePixelSize(s1FrontPage), s1FrontPage, opts.frontRotation, {});
    const QSizeF s1BackSizeMm = computeSpreadSizeMm(
        orientedPagePixelSize(s1BackPage), s1BackPage, opts.backRotation, {});

    // Currently selected Step-1 preview sheet (ALWAYS uncropped spread so outer crop handles overlay cleanly)
    const BookletHalfSpec &selFrontSpec = plan.at(2 * sheetIdx);
    const BookletHalfSpec &selBackSpec = plan.at(2 * sheetIdx + 1);
    const PageItem &selFrontPage = allPages.at(range.startPage + selFrontSpec.sourceIndex);
    const PageItem &selBackPage = allPages.at(range.startPage + selBackSpec.sourceIndex);
    const QString sheetFrontUrl = buildBookletPreviewUrl(
        selFrontPage, opts.frontRotation, QStringLiteral("spread"), opts.splitRatio, opts.gutterTrimMm, {});
    const QString sheetBackUrl = buildBookletPreviewUrl(
        selBackPage, opts.backRotation, QStringLiteral("spread"), 1.0 - opts.splitRatio, opts.gutterTrimMm, {});
    const QSizeF sheetFrontSizeMm = computeSpreadSizeMm(
        orientedPagePixelSize(selFrontPage), selFrontPage, opts.frontRotation, {});
    const QSizeF sheetBackSizeMm = computeSpreadSizeMm(
        orientedPagePixelSize(selBackPage), selBackPage, opts.backRotation, {});

    const int sheetFrontRightRaw = 2 * sheetIdx + 1;
    const int sheetFrontLeftRaw = totalPages - 2 * sheetIdx;
    const int sheetBackLeftRaw = 2 * sheetIdx + 2;
    const int sheetBackRightRaw = totalPages - 2 * sheetIdx - 1;

    const int sheetFrontLeftPage = opts.rtl ? sheetFrontRightRaw : sheetFrontLeftRaw;
    const int sheetFrontRightPage = opts.rtl ? sheetFrontLeftRaw : sheetFrontRightRaw;
    const int sheetBackLeftPage = opts.rtl ? sheetBackRightRaw : sheetBackLeftRaw;
    const int sheetBackRightPage = opts.rtl ? sheetBackLeftRaw : sheetBackRightRaw;

    const int s1FrontLeftPage = opts.rtl ? 1 : totalPages;
    const int s1FrontRightPage = opts.rtl ? totalPages : 1;
    const int s1BackLeftPage = opts.rtl ? (totalPages - 1) : 2;
    const int s1BackRightPage = opts.rtl ? 2 : (totalPages - 1);

    QVariantList cornerPages;
    const std::array<int, 4> cornerIndices = {0, 1, totalPages - 2, totalPages - 1};
    for (int pi : cornerIndices) {
        const BookletHalfSpec &spec = plan.at(pi);
        const PageItem &srcItem = allPages.at(range.startPage + spec.sourceIndex);
        QVariantMap cm;
        cm.insert(QStringLiteral("pageNumber"), spec.outputPageNumber);
        cm.insert(QStringLiteral("sourceSideNumber"), spec.sourceIndex + 1);
        cm.insert(QStringLiteral("isBack"), spec.isBackSide);
        cm.insert(QStringLiteral("url"),
                  buildBookletPreviewUrl(srcItem, spec.extraRotation,
                                         spec.rightHalf ? QStringLiteral("right") : QStringLiteral("left"),
                                         spec.splitRatio, opts.gutterTrimMm, spec.spreadCropRect));
        cornerPages.append(cm);
    }

    out.insert(QStringLiteral("valid"), true);
    out.insert(QStringLiteral("error"), QString());
    out.insert(QStringLiteral("sheetIndex"), sheetIdx);
    out.insert(QStringLiteral("sheetCount"), sheetCount);
    out.insert(QStringLiteral("outputPageCount"), totalPages);
    out.insert(QStringLiteral("frontSplitRatio"), opts.splitRatio);
    out.insert(QStringLiteral("backSplitRatio"), 1.0 - opts.splitRatio);
    const bool mirrorBack = (opts.mirrorBackCrop < 0)
                                ? PageEnhancer::shouldMirrorBookletBackCrop(opts.frontRotation, opts.backRotation)
                                : (opts.mirrorBackCrop != 0);
    out.insert(QStringLiteral("mirrorBackCrop"), mirrorBack);

    out.insert(QStringLiteral("sheetFrontWidthMm"), sheetFrontSizeMm.width());
    out.insert(QStringLiteral("sheetFrontHeightMm"), sheetFrontSizeMm.height());
    out.insert(QStringLiteral("sheetBackWidthMm"), sheetBackSizeMm.width());
    out.insert(QStringLiteral("sheetBackHeightMm"), sheetBackSizeMm.height());
    out.insert(QStringLiteral("sheetFrontUrl"), sheetFrontUrl);
    out.insert(QStringLiteral("sheetBackUrl"), sheetBackUrl);
    out.insert(QStringLiteral("sheetFrontSourceSide"), selFrontSpec.sourceIndex + 1);
    out.insert(QStringLiteral("sheetBackSourceSide"), selBackSpec.sourceIndex + 1);
    out.insert(QStringLiteral("sheetFrontLeftPage"), sheetFrontLeftPage);
    out.insert(QStringLiteral("sheetFrontRightPage"), sheetFrontRightPage);
    out.insert(QStringLiteral("sheetBackLeftPage"), sheetBackLeftPage);
    out.insert(QStringLiteral("sheetBackRightPage"), sheetBackRightPage);

    out.insert(QStringLiteral("sheet1FrontWidthMm"), s1FrontSizeMm.width());
    out.insert(QStringLiteral("sheet1FrontHeightMm"), s1FrontSizeMm.height());
    out.insert(QStringLiteral("sheet1BackWidthMm"), s1BackSizeMm.width());
    out.insert(QStringLiteral("sheet1BackHeightMm"), s1BackSizeMm.height());
    out.insert(QStringLiteral("sheet1FrontUrl"), sheet1FrontUrl);
    out.insert(QStringLiteral("sheet1BackUrl"), sheet1BackUrl);
    out.insert(QStringLiteral("sheet1FrontLeftPage"), s1FrontLeftPage);
    out.insert(QStringLiteral("sheet1FrontRightPage"), s1FrontRightPage);
    out.insert(QStringLiteral("sheet1BackLeftPage"), s1BackLeftPage);
    out.insert(QStringLiteral("sheet1BackRightPage"), s1BackRightPage);
    out.insert(QStringLiteral("cornerPages"), cornerPages);
    return out;
}

void Backend::unfoldBooklet(const QVariantMap &options) {
    if (m_busy || m_workspace.isEmpty())
        return;
    clearMessages();

    const QList<DocRange> ranges = m_workspace.computeDocumentRanges();
    const int docIdx = m_workspace.activeDocumentIndex();
    if (docIdx < 0 || docIdx >= ranges.size())
        return;
    const DocRange targetRange = ranges.at(docIdx);
    const int sideCount = targetRange.endPage - targetRange.startPage + 1;
    if (sideCount < 2 || (sideCount % 2) != 0) {
        setError(tr("Booklet unfolding requires an even number of scanned sides in the current document."));
        return;
    }

    const BookletOptions opts = parseBookletOptions(options, m_settings.reverseBackOrder);
    const QList<BookletHalfSpec> plan = PageEnhancer::computeBookletPlan(sideCount, opts);
    if (plan.isEmpty()) {
        setError(tr("Unable to compute booklet page order."));
        return;
    }

    const QList<PageItem> docPages = m_workspace.pages().mid(targetRange.startPage, sideCount);
    const int anchorId = targetRange.anchorPageId;
    const QString workPath = m_workDir.path();
    const int wsGen = m_workspaceGeneration.load();

    struct RenderedHalf {
        QString outputPath;
        int dpi = 300;
        bool isBlank = false;
    };

    startWorker(tr("Unfolding booklet pages..."), [this, docPages, sideCount, anchorId, opts, plan, workPath, wsGen]() {
        QString error;
        QVector<RenderedHalf> rendered(plan.size());
        QVector<QList<int>> planIndicesBySource(sideCount);
        for (int i = 0; i < plan.size(); ++i) {
            const int sIdx = plan.at(i).sourceIndex;
            if (sIdx >= 0 && sIdx < sideCount)
                planIndicesBySource[sIdx].append(i);
        }

        QDir().mkpath(workPath);
        const qint64 stamp = QDateTime::currentMSecsSinceEpoch();

        for (int sIdx = 0; sIdx < sideCount; ++sIdx) {
            if (m_shuttingDown.load())
                return;
            if (planIndicesBySource.at(sIdx).isEmpty())
                continue;

            const PageItem &src = docPages.at(sIdx);
            QImageReader reader(src.imagePath);
            reader.setAutoTransform(true);
            const QImage raw = reader.read();
            if (raw.isNull()) {
                error = tr("Failed to read scanned booklet sheet %1.").arg(sIdx + 1);
                break;
            }
            const QImage spread = PageEnhancer::applyEnhancements(raw, src.rotation, src.fineAngle,
                                                                  src.enhanceMode, src.cropRect, src.redactions);
            if (spread.isNull()) {
                error = tr("Failed to prepare booklet sheet %1.").arg(sIdx + 1);
                break;
            }
            const int srcDpi = src.dpi > 0 ? src.dpi : 300;

            for (int planIdx : planIndicesBySource.at(sIdx)) {
                if (m_shuttingDown.load())
                    return;
                const BookletHalfSpec &spec = plan.at(planIdx);
                const QImage half = PageEnhancer::splitBookletHalfImage(
                    spread, spec.extraRotation, spec.rightHalf, spec.splitRatio,
                    opts.gutterTrimMm, srcDpi, spec.spreadCropRect);
                if (half.isNull()) {
                    error = tr("Failed to split booklet page %1.").arg(spec.outputPageNumber);
                    break;
                }

                const QString outPath = workPath + QStringLiteral("/booklet_%1_p%2.png")
                                                       .arg(stamp)
                                                       .arg(spec.outputPageNumber, 4, 10, QLatin1Char('0'));
                const QString tmpOut = outPath + QStringLiteral(".part.png");
                QFile::remove(tmpOut);
                bool saved = half.save(tmpOut, "PNG");
                if (saved) {
                    QFile::remove(outPath);
                    saved = QFile::rename(tmpOut, outPath);
                }
                if (!saved) {
                    QFile::remove(tmpOut);
                    error = tr("Failed to save split booklet page %1.").arg(spec.outputPageNumber);
                    break;
                }

                const bool blank = opts.removeTrailingBlanks && PageEnhancer::isBlankImage(half);
                rendered[planIdx] = RenderedHalf{outPath, srcDpi, blank};
            }
            if (!error.isEmpty())
                break;
        }

        int trimmedBlanks = 0;
        if (error.isEmpty()) {
            while (rendered.size() > 1 && rendered.last().isBlank) {
                if (!rendered.last().outputPath.isEmpty())
                    QFile::remove(rendered.last().outputPath);
                rendered.removeLast();
                ++trimmedBlanks;
            }
        }

        auto cleanupRendered = [&rendered]() {
            for (const RenderedHalf &rh : rendered) {
                if (!rh.outputPath.isEmpty())
                    QFile::remove(rh.outputPath);
            }
        };

        if (m_shuttingDown.load()) {
            cleanupRendered();
            return;
        }

        QMetaObject::invokeMethod(this, [this, rendered, anchorId, sideCount, trimmedBlanks, error, wsGen]() {
            setBusyState(false);
            auto removeAllFiles = [&rendered]() {
                for (const RenderedHalf &rh : rendered) {
                    if (!rh.outputPath.isEmpty())
                        QFile::remove(rh.outputPath);
                }
            };
            if (m_shuttingDown.load() || wsGen != m_workspaceGeneration.load()) {
                removeAllFiles();
                return;
            }
            if (!error.isEmpty()) {
                removeAllFiles();
                setError(error);
                return;
            }

            const QList<DocRange> curRanges = m_workspace.computeDocumentRanges();
            int targetStart = -1;
            for (const DocRange &r : curRanges) {
                if (r.anchorPageId == anchorId && (r.endPage - r.startPage + 1) == sideCount) {
                    targetStart = r.startPage;
                    break;
                }
            }
            if (targetStart < 0) {
                removeAllFiles();
                setError(tr("Document changed before booklet unfolding completed."));
                return;
            }

            QList<PageItem> replacement;
            replacement.reserve(rendered.size());
            for (const RenderedHalf &rh : rendered)
                replacement.append(m_workspace.createPageItem(rh.outputPath, rh.dpi, QStringLiteral("none")));

            if (!m_workspace.replaceRangeWithPages(targetStart, sideCount, replacement, true)) {
                removeAllFiles();
                setError(tr("Unable to replace booklet pages in workspace."));
                return;
            }

            m_pipelineArmed = true;
            m_pipelineWasArmed = true;
            clearDuplexAndBookletState();
            notifyWorkspaceChanged(NotifyAllDoc | ResetDuplexIfEmpty);

            const auto &allPages = m_workspace.pages();
            for (int k = 0; k < replacement.size() && targetStart + k < allPages.size(); ++k)
                enqueueBackgroundWorkForPage(allPages.at(targetStart + k), k < 2);
            scheduleBackgroundAiPrefetch();

            if (trimmedBlanks > 0) {
                setStatus(tr("Unfolded %1 sides into %2 booklet pages (%3 trailing blank removed).")
                              .arg(sideCount)
                              .arg(replacement.size())
                              .arg(trimmedBlanks));
            } else {
                setStatus(tr("Unfolded %1 sides into %2 booklet pages.")
                              .arg(sideCount)
                              .arg(replacement.size()));
            }
        }, Qt::QueuedConnection);
    });
}
