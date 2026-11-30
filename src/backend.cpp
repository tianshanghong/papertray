#include "backend.h"
#include "ainamer.h"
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
      m_picker(picker),
      m_dateText(QDate::currentDate().toString(QStringLiteral("yyyy-MM-dd"))) {
    m_imageProvider = new PageImageProvider();
    m_configFilePath = QDir(m_configDir).filePath(QStringLiteral("settings.json"));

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

    connect(&m_scanner, &Scanner::scanCompleted, this, [this](const QStringList &paths) {
        const int backTarget = m_pendingBackFrontCount;
        const bool duplexFronts = m_scanningDuplexFronts;
        m_pendingBackFrontCount = -1;
        m_scanningDuplexFronts = false;
        setBusyState(false);

        if (backTarget > 0) {
            pushUndoSnapshot();
            for (const QString &p : paths) {
                PageItem item;
                item.id = m_nextPageId++;
                item.imagePath = p;
                item.rotation = 0;
                item.dpi = m_scanDpi;
                m_pages.append(item);
            }
            interleaveBacks(backTarget, m_reverseBackOrder);
            m_awaitingBackSides = false;
            m_duplexFrontCount = 0;
            m_archivedCleanly = false;
            m_unmodifiedSourcePdf.clear();
            syncImageProvider();
            emit pagesChanged();
            emit duplexStateChanged();
            emit documentStateChanged();
            selectPage(qBound(0, m_selectedPageIndex, m_pages.size() - 1));
            setStatus(tr("Scanned %n back pages and interleaved with fronts.", "", paths.size()));
        } else {
            addImportedImagePaths(paths, m_scanDpi, {});
            if (duplexFronts) {
                m_awaitingBackSides = true;
                m_duplexFrontCount = m_pages.size();
                emit duplexStateChanged();
                setStatus(tr("Scanned %n front pages. Flip the stack and load it into the feeder for back sides.",
                             "", paths.size()));
            } else {
                setStatus(tr("Scanned %n pages.", "", paths.size()));
            }
        }
    });

    connect(&m_scanner, &Scanner::scanFailed, this, [this](const QString &error) {
        m_pendingBackFrontCount = -1;
        m_scanningDuplexFronts = false;
        setBusyState(false);
        setError(error);
    });

    connect(&m_scanner, &Scanner::scanCancelled, this, [this] {
        m_pendingBackFrontCount = -1;
        m_scanningDuplexFronts = false;
        setBusyState(false);
        setStatus(tr("Scan cancelled."));
    });

    loadSettings();
}

Backend::~Backend() {
    m_scanner.cancel();
    if (m_workerThread) {
        QPointer<QThread> previous = m_workerThread;
        m_workerThread = nullptr;
        if (previous)
            previous->wait();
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
                addImportedImagePaths(rendered, 300, singlePdfPath);
                setStatus(tr("Imported %n pages.", "", rendered.size()));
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
    syncImageProvider();
    emit pagesChanged();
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
        m_pages.append(item);
    }

    m_archivedCleanly = false;
    m_unmodifiedSourcePdf = (wasEmpty && !sourcePdfPath.isEmpty()) ? sourcePdfPath : QString();
    syncImageProvider();
    emit pagesChanged();
    emit documentStateChanged();
    if (m_selectedPageIndex < 0)
        selectPage(0);
    else
        selectPage(m_pages.size() - imagePaths.size());
}

QVariantList Backend::pagesModel() const {
    QVariantList list;
    for (int i = 0; i < m_pages.size(); ++i) {
        const PageItem &item = m_pages.at(i);
        QVariantMap map;
        map.insert(QStringLiteral("id"), item.id);
        map.insert(QStringLiteral("pageNumber"), i + 1);
        map.insert(QStringLiteral("rotation"), item.rotation);
        map.insert(QStringLiteral("dpi"), item.dpi);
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
    const int clamped = m_pages.isEmpty() ? -1 : qBound(0, index, m_pages.size() - 1);
    if (clamped == m_selectedPageIndex && !m_pages.isEmpty()) {
        emit selectedPageChanged();
        return;
    }
    m_selectedPageIndex = clamped;
    emit selectedPageChanged();
}

void Backend::rotatePage(int index, int deltaDegrees) {
    if (index < 0 || index >= m_pages.size())
        return;
    pushUndoSnapshot();
    m_pages[index].rotation = ((m_pages[index].rotation + deltaDegrees) % 360 + 360) % 360;
    ++m_revision;
    m_archivedCleanly = false;
    m_unmodifiedSourcePdf.clear();
    emit pagesChanged();
    emit selectedPageChanged();
    emit documentStateChanged();
}

void Backend::movePage(int fromIndex, int toIndex) {
    if (fromIndex < 0 || fromIndex >= m_pages.size() || toIndex < 0 || toIndex >= m_pages.size() ||
        fromIndex == toIndex) {
        return;
    }
    pushUndoSnapshot();
    m_pages.move(fromIndex, toIndex);
    m_archivedCleanly = false;
    m_unmodifiedSourcePdf.clear();
    emit pagesChanged();
    selectPage(toIndex);
    emit documentStateChanged();
}

void Backend::deletePage(int index) {
    if (index < 0 || index >= m_pages.size())
        return;
    pushUndoSnapshot();
    m_pages.removeAt(index);
    m_archivedCleanly = false;
    m_unmodifiedSourcePdf.clear();
    if (m_pages.isEmpty() && m_awaitingBackSides) {
        m_awaitingBackSides = false;
        m_duplexFrontCount = 0;
        emit duplexStateChanged();
    }
    syncImageProvider();
    emit pagesChanged();
    selectPage(m_pages.isEmpty() ? -1 : qMin(index, m_pages.size() - 1));
    emit documentStateChanged();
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
        if (i < fronts.size())
            combined.append(fronts.at(i));
        if (i < backs.size())
            combined.append(backs.at(i));
    }
    m_pages = combined;
}

void Backend::combineSides() {
    if (!canCombineSides())
        return;
    pushUndoSnapshot();
    interleaveBacks(m_pages.size() / 2, m_reverseBackOrder);
    m_awaitingBackSides = false;
    m_duplexFrontCount = 0;
    m_archivedCleanly = false;
    m_unmodifiedSourcePdf.clear();
    emit pagesChanged();
    emit duplexStateChanged();
    selectPage(0);
    emit documentStateChanged();
    setStatus(tr("Interleaved front and back sides."));
}

void Backend::pushUndoSnapshot() {
    m_undoStack.append(m_pages);
    if (m_undoStack.size() > 30)
        m_undoStack.removeFirst();
    m_redoStack.clear();
    emit historyChanged();
}

void Backend::undo() {
    if (m_undoStack.isEmpty())
        return;
    m_redoStack.append(m_pages);
    m_pages = m_undoStack.takeLast();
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
    selectPage(m_pages.isEmpty() ? -1 : qBound(0, m_selectedPageIndex, m_pages.size() - 1));
    emit historyChanged();
    emit documentStateChanged();
}

void Backend::redo() {
    if (m_redoStack.isEmpty())
        return;
    m_undoStack.append(m_pages);
    m_pages = m_redoStack.takeLast();
    ++m_revision;
    m_archivedCleanly = false;
    m_unmodifiedSourcePdf.clear();
    syncImageProvider();
    emit pagesChanged();
    selectPage(m_pages.isEmpty() ? -1 : qBound(0, m_selectedPageIndex, m_pages.size() - 1));
    emit historyChanged();
    emit documentStateChanged();
}

void Backend::clearDocument() {
    if (m_pages.isEmpty())
        return;
    pushUndoSnapshot();
    m_pages.clear();
    m_archivedCleanly = false;
    m_unmodifiedSourcePdf.clear();
    if (m_awaitingBackSides) {
        m_awaitingBackSides = false;
        m_duplexFrontCount = 0;
        emit duplexStateChanged();
    }
    syncImageProvider();
    emit pagesChanged();
    selectPage(-1);
    emit documentStateChanged();
}

void Backend::syncImageProvider() {
    QHash<int, QString> paths;
    for (const PageItem &p : m_pages)
        paths.insert(p.id, p.imagePath);
    m_imageProvider->setPaths(paths);
}

void Backend::setDateText(const QString &date) {
    if (m_dateText == date)
        return;
    m_dateText = date;
    emit namingChanged();
}

void Backend::setSubject(const QString &subject) {
    if (m_subject == subject)
        return;
    m_subject = subject;
    emit namingChanged();
}

void Backend::setSender(const QString &sender) {
    if (m_sender == sender)
        return;
    m_sender = sender;
    emit namingChanged();
}

void Backend::resetDateToToday() {
    setDateText(QDate::currentDate().toString(QStringLiteral("yyyy-MM-dd")));
}

QString Backend::previewFilename() const {
    return Archiver::formatFilename(m_namingTemplate, m_dateText, m_subject, m_sender);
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
}

QStringList Backend::availableOcrLangs() const {
    return Archiver::availableOcrLangs();
}

void Backend::setSelectedSubfolder(const QString &subfolder) {
    if (m_selectedSubfolder == subfolder)
        return;
    m_selectedSubfolder = subfolder;
    emit subfolderChanged();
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
                           const QString &aiModel, const QString &aiApiKey) {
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

    persistSettings();
    emit settingsChanged();
    emit subfolderChanged();
    emit namingChanged();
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

void Backend::autoFillWithAi() {
    if (m_busy)
        return;
    if (m_pages.isEmpty()) {
        setError(tr("Scan or import at least one page before running AI auto-fill."));
        return;
    }

    clearMessages();

    const QList<PageItem> pagesCopy = m_pages;
    const QString pdfCopy = m_unmodifiedSourcePdf;
    const QString langCopy = m_ocrLanguage;
    const AiConfig cfg{m_aiProvider, m_aiEndpoint, m_aiModel, m_aiApiKey};

    startWorker(tr("Reading text for AI naming..."), [this, pagesCopy, pdfCopy, langCopy, cfg]() {
        QString error;
        const QString docText = AiNamer::extractDocumentText(pagesCopy, pdfCopy, langCopy, &error);
        if (docText.isEmpty()) {
            QMetaObject::invokeMethod(this, [this, error]() {
                setBusyState(false);
                setError(error);
            }, Qt::QueuedConnection);
            return;
        }

        QMetaObject::invokeMethod(this, [this]() {
            setBusyState(true, tr("Generating title and party with AI..."));
        }, Qt::QueuedConnection);

        AiSuggestion suggestion;
        const bool ok = AiNamer::suggestMetadata(docText, cfg, &suggestion, &error);

        QMetaObject::invokeMethod(this, [this, ok, suggestion, error]() {
            setBusyState(false);
            if (!ok) {
                setError(error);
                return;
            }
            if (!suggestion.date.isEmpty())
                setDateText(suggestion.date);
            if (!suggestion.title.isEmpty())
                setSubject(suggestion.title);
            if (!suggestion.party.isEmpty())
                setSender(suggestion.party);
            setStatus(tr("AI filled details via %1").arg(suggestion.usedProvider));
        }, Qt::QueuedConnection);
    });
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

    const QList<PageItem> pagesCopy = m_pages;
    const QString directSourcePdf = m_unmodifiedSourcePdf;
    const QString destDir = Archiver::joinDestination(m_archiveDestination, m_selectedSubfolder);
    const QString filename = previewFilename();
    const bool doOcr = m_ocrEnabled;
    const QString lang = m_ocrLanguage;
    const bool clean = m_ocrClean;
    const QString senderUsed = m_sender;
    const QString workPath = m_workDir.path();

    startWorker(tr("Preparing PDF..."),
                [this, pagesCopy, directSourcePdf, destDir, filename, doOcr, lang, clean, senderUsed, workPath]() {
        QString error;
        bool authNeeded = false;

        if (!Archiver::ensureDestinationReady(destDir, &error, &authNeeded)) {
            QMetaObject::invokeMethod(this, [this, error, authNeeded]() {
                setBusyState(false);
                setError(error, authNeeded);
            }, Qt::QueuedConnection);
            return;
        }

        const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss_zzz"));
        const QString rawPdf = workPath + QStringLiteral("/assembled_%1.pdf").arg(stamp);
        QString uploadPdf;

        if (!directSourcePdf.isEmpty() && QFileInfo::exists(directSourcePdf)) {
            uploadPdf = directSourcePdf;
        } else {
            if (!Archiver::assemblePdf(pagesCopy, rawPdf, &error)) {
                QMetaObject::invokeMethod(this, [this, error]() {
                    setBusyState(false);
                    setError(error);
                }, Qt::QueuedConnection);
                return;
            }
            uploadPdf = rawPdf;
        }

        const QString ocrPdf = workPath + QStringLiteral("/ocr_%1.pdf").arg(stamp);
        if (doOcr) {
            QMetaObject::invokeMethod(this, [this]() {
                setBusyState(true, tr("Running OCR..."));
            }, Qt::QueuedConnection);
            if (!Archiver::runOcr(uploadPdf, ocrPdf, lang, clean, &error)) {
                QFile::remove(rawPdf);
                QMetaObject::invokeMethod(this, [this, error]() {
                    setBusyState(false);
                    setError(error);
                }, Qt::QueuedConnection);
                return;
            }
            uploadPdf = ocrPdf;
        }

        QMetaObject::invokeMethod(this, [this]() {
            setBusyState(true, tr("Archiving to destination..."));
        }, Qt::QueuedConnection);

        QString archivedLocation;
        const bool ok = Archiver::archiveFile(uploadPdf, destDir, filename, &archivedLocation, &error, &authNeeded);
        QFile::remove(rawPdf);
        QFile::remove(ocrPdf);

        QMetaObject::invokeMethod(this, [this, ok, archivedLocation, error, authNeeded, senderUsed]() {
            setBusyState(false);
            if (!ok) {
                setError(error, authNeeded);
                return;
            }
            m_archivedCleanly = true;
            if (m_awaitingBackSides) {
                m_awaitingBackSides = false;
                m_duplexFrontCount = 0;
                emit duplexStateChanged();
            }
            recordRecentSender(senderUsed);
            emit documentStateChanged();
            setStatus(tr("Archived to %1").arg(archivedLocation), archivedLocation);
            emit archiveSucceeded(archivedLocation);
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
