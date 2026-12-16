#include "cli.h"
#include "archiver.h"
#include "enhancer.h"
#include "scanner.h"
#include "settings.h"

#include <QCoreApplication>
#include <QDate>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QTimer>
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace {

void printOut(const QString &text) {
    std::fprintf(stdout, "%s\n", text.toUtf8().constData());
}

void printErr(const QString &text) {
    std::fprintf(stderr, "%s\n", text.toUtf8().constData());
}

void printJson(const QJsonObject &obj) {
    printOut(QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Indented)).trimmed());
}

void printUsage() {
    printOut(QStringLiteral(
        "Usage: papertray [command] [options]\n\n"
        "App:\n"
        "  open [file]                         Open Papertray GUI, optionally importing a PDF/image\n\n"
        "Headless commands:\n"
        "  scanners [--all] [--json]           List available scanners\n"
        "  status [--json]                     Show config, dependencies, and archive target\n"
        "  scan [options] [--json]             Scan pages, OCR, and archive to destination\n"
        "    --device <id>                     Scanner device ID (defaults to saved/first)\n"
        "    --source <Flatbed|ADF>            Paper source\n"
        "    --duplex                          Use hardware 2-sided ADF feeder when supported\n"
        "    --mode <Color|Gray>               Color mode\n"
        "    --resolution <dpi>                Scan resolution in DPI\n"
        "    --size <Auto|Letter|Legal|A4|A5|A6|B5|A3|Env10|Env9|Env6_75|Env6x9|DL|C5|C6>  Page size crop\n"
        "    --crop-preset <key>               Center-crop to ISO/standard size (e.g. id1, passport_page, dl)\n"
        "    --date <YYYY-MM-DD>               Document date (default today)\n"
        "    --subject <text>                  Document subject\n"
        "    --sender <text>                   Document sender\n"
        "    --subfolder <name>                Archive subfolder\n"
        "    --dest <path|smb://...>           Override archive destination\n"
        "    --password <pw>                   Encrypt output PDF with AES-256 password\n"
        "    --ocr / --no-ocr                  Enable or disable OCR\n"
        "    --lang <codes>                    Tesseract OCR languages (e.g. eng, deu+eng)\n"
        "    --enhance <none|document|bw>      Page tone enhancement mode\n"
        "    --deskew / --no-deskew            Enable or disable auto-deskew\n"
        "    --auto-crop / --no-auto-crop      Enable or disable auto-crop\n"
        "    --skip-blank / --no-skip-blank    Skip blank pages when scanning\n"
        "    --optimize <0-3>                  OCR PDF compression level\n"
        "  archive <pdf> [options] [--json]    OCR and archive an existing PDF\n"
        "    (supports --date, --subject, --sender, --subfolder, --dest, --password, --ocr/--no-ocr, --lang, --optimize)\n"
        "  skill [install]                     Print agent skill or install to ~/.agents/skills/papertray"));
}

struct CliOptions {
    QString command;
    QStringList positional;
    bool json = false;
    bool allScanners = false;
    QString device;
    QString source;
    bool duplex = false;
    QString mode;
    int resolution = 0;
    QString pageSize;
    QString cropPreset;
    QString date;
    QString subject;
    QString sender;
    QString subfolder;
    bool subfolderSet = false;
    QString dest;
    QString password;
    bool ocrSet = false;
    bool ocrEnabled = true;
    QString lang;
    QString enhanceMode;
    bool deskewSet = false;
    bool deskewEnabled = true;
    bool autoCropSet = false;
    bool autoCropEnabled = false;
    bool skipBlankSet = false;
    bool skipBlankEnabled = false;
    int optimizeLevel = -1;
};

bool parseCliArgs(const QStringList &args, CliOptions *out, QString *errorOut) {
    if (args.size() <= 1) {
        out->command = QStringLiteral("open");
        return true;
    }

    int idx = 1;
    const QString first = args.at(idx);
    if (first == QStringLiteral("-h") || first == QStringLiteral("--help") || first == QStringLiteral("help")) {
        out->command = QStringLiteral("help");
        return true;
    }
    if (first == QStringLiteral("-v") || first == QStringLiteral("--version") || first == QStringLiteral("version")) {
        out->command = QStringLiteral("version");
        return true;
    }

    if (first == QStringLiteral("scanners") || first == QStringLiteral("status") ||
        first == QStringLiteral("scan") || first == QStringLiteral("archive") ||
        first == QStringLiteral("skill") || first == QStringLiteral("open")) {
        out->command = first;
        ++idx;
    } else {
        out->command = QStringLiteral("open");
    }

    auto requireValue = [&](const QString &flag) -> QString {
        if (idx + 1 >= args.size()) {
            *errorOut = QStringLiteral("Missing value for %1").arg(flag);
            return {};
        }
        ++idx;
        return args.at(idx);
    };

    for (; idx < args.size(); ++idx) {
        const QString &arg = args.at(idx);
        if (arg == QStringLiteral("-h") || arg == QStringLiteral("--help")) {
            out->command = QStringLiteral("help");
            return true;
        } else if (arg == QStringLiteral("--json")) {
            out->json = true;
        } else if (arg == QStringLiteral("--all")) {
            out->allScanners = true;
        } else if (arg == QStringLiteral("--ocr")) {
            out->ocrSet = true;
            out->ocrEnabled = true;
        } else if (arg == QStringLiteral("--no-ocr")) {
            out->ocrSet = true;
            out->ocrEnabled = false;
        } else if (arg == QStringLiteral("--device")) {
            out->device = requireValue(arg);
            if (!errorOut->isEmpty()) return false;
        } else if (arg == QStringLiteral("--source")) {
            out->source = requireValue(arg);
            if (!errorOut->isEmpty()) return false;
        } else if (arg == QStringLiteral("--duplex")) {
            out->duplex = true;
        } else if (arg == QStringLiteral("--mode")) {
            out->mode = requireValue(arg);
            if (!errorOut->isEmpty()) return false;
        } else if (arg == QStringLiteral("--resolution")) {
            const QString val = requireValue(arg);
            if (!errorOut->isEmpty()) return false;
            bool ok = false;
            out->resolution = val.toInt(&ok);
            if (!ok || out->resolution <= 0) {
                *errorOut = QStringLiteral("Invalid resolution: %1").arg(val);
                return false;
            }
        } else if (arg == QStringLiteral("--size")) {
            out->pageSize = requireValue(arg);
            if (!errorOut->isEmpty()) return false;
        } else if (arg == QStringLiteral("--crop-preset")) {
            const QString val = requireValue(arg);
            if (!errorOut->isEmpty()) return false;
            const CropSizePreset preset = PageEnhancer::findCropPreset(val);
            if (preset.key.isEmpty()) {
                *errorOut = QStringLiteral("Unknown crop preset: %1").arg(val);
                return false;
            }
            out->cropPreset = preset.key;
        } else if (arg == QStringLiteral("--password")) {
            out->password = requireValue(arg);
            if (!errorOut->isEmpty()) return false;
            if (out->password.isEmpty()) {
                *errorOut = QStringLiteral("PDF password cannot be empty.");
                return false;
            }
        } else if (arg == QStringLiteral("--date")) {
            out->date = requireValue(arg);
            if (!errorOut->isEmpty()) return false;
        } else if (arg == QStringLiteral("--subject")) {
            out->subject = requireValue(arg);
            if (!errorOut->isEmpty()) return false;
        } else if (arg == QStringLiteral("--sender")) {
            out->sender = requireValue(arg);
            if (!errorOut->isEmpty()) return false;
        } else if (arg == QStringLiteral("--subfolder")) {
            out->subfolder = requireValue(arg);
            out->subfolderSet = true;
            if (!errorOut->isEmpty()) return false;
        } else if (arg == QStringLiteral("--dest")) {
            out->dest = requireValue(arg);
            if (!errorOut->isEmpty()) return false;
        } else if (arg == QStringLiteral("--lang")) {
            out->lang = requireValue(arg);
            if (!errorOut->isEmpty()) return false;
        } else if (arg == QStringLiteral("--enhance")) {
            const QString val = requireValue(arg).trimmed().toLower();
            if (!errorOut->isEmpty()) return false;
            if (val != QStringLiteral("none") && val != QStringLiteral("document") &&
                val != QStringLiteral("whiten") && val != QStringLiteral("bw") &&
                val != QStringLiteral("binarize")) {
                *errorOut = QStringLiteral("Invalid enhance mode (expected none, document, or bw): %1").arg(val);
                return false;
            }
            out->enhanceMode = PageEnhancer::normalizeEnhanceMode(val);
        } else if (arg == QStringLiteral("--deskew")) {
            out->deskewSet = true;
            out->deskewEnabled = true;
        } else if (arg == QStringLiteral("--no-deskew")) {
            out->deskewSet = true;
            out->deskewEnabled = false;
        } else if (arg == QStringLiteral("--auto-crop")) {
            out->autoCropSet = true;
            out->autoCropEnabled = true;
        } else if (arg == QStringLiteral("--no-auto-crop")) {
            out->autoCropSet = true;
            out->autoCropEnabled = false;
        } else if (arg == QStringLiteral("--skip-blank")) {
            out->skipBlankSet = true;
            out->skipBlankEnabled = true;
        } else if (arg == QStringLiteral("--no-skip-blank")) {
            out->skipBlankSet = true;
            out->skipBlankEnabled = false;
        } else if (arg == QStringLiteral("--optimize")) {
            const QString val = requireValue(arg);
            if (!errorOut->isEmpty()) return false;
            bool ok = false;
            out->optimizeLevel = val.toInt(&ok);
            if (!ok || out->optimizeLevel < 0 || out->optimizeLevel > 3) {
                *errorOut = QStringLiteral("Invalid optimize level (expected 0-3): %1").arg(val);
                return false;
            }
        } else if (arg.startsWith(QLatin1Char('-'))) {
            *errorOut = QStringLiteral("Unknown option: %1").arg(arg);
            return false;
        } else {
            out->positional.append(arg);
        }
    }

    return true;
}

int cmdScanners(const CliOptions &opts) {
    Scanner scanner;
    QList<ScannerDevice> result;
    QString error;
    bool finished = false;

    QEventLoop loop;
    QTimer timer;
    timer.setSingleShot(true);
    timer.setInterval(30000);
    QObject::connect(&timer, &QTimer::timeout, &loop, [&]() {
        error = QStringLiteral("Timed out waiting for scanner discovery.");
        finished = true;
        loop.quit();
    });
    QObject::connect(&scanner, &Scanner::devicesDiscovered, &loop, [&](const QList<ScannerDevice> &devs) {
        result = devs;
        finished = true;
        loop.quit();
    });
    QObject::connect(&scanner, &Scanner::discoveryFailed, &loop, [&](const QString &err) {
        error = err;
        finished = true;
        loop.quit();
    });

    timer.start();
    scanner.discoverDevices(opts.allScanners);
    if (!finished)
        loop.exec();

    if (!error.isEmpty()) {
        printErr(error);
        return 1;
    }

    if (opts.json) {
        QJsonArray arr;
        for (const auto &d : result) {
            QJsonObject o;
            o.insert(QStringLiteral("id"), d.id);
            o.insert(QStringLiteral("name"), d.name);
            o.insert(QStringLiteral("displayLabel"), d.displayLabel);
            o.insert(QStringLiteral("type"), d.type);
            arr.append(o);
        }
        QJsonObject root;
        root.insert(QStringLiteral("scanners"), arr);
        printJson(root);
    } else {
        for (const auto &d : result)
            printOut(QStringLiteral("%1\t%2").arg(d.id, d.displayLabel));
    }
    return 0;
}

int cmdStatus(const CliOptions &opts) {
    const QString cfgPath = QDir(AppSettings::defaultConfigDirectory()).filePath(QStringLiteral("settings.json"));
    AppSettings settings;
    settings.loadFromFile(cfgPath);
    const QString scanimage = Archiver::findExecutable(QStringLiteral("scanimage"));
    const QString ocrmypdf = Archiver::findExecutable(QStringLiteral("ocrmypdf"));
    const QString gio = Archiver::findExecutable(QStringLiteral("gio"));
    const QString pdftoppm = Archiver::findExecutable(QStringLiteral("pdftoppm"));
    const QStringList langs = Archiver::availableOcrLangs();

    if (opts.json) {
        QJsonObject root;
        root.insert(QStringLiteral("version"), QCoreApplication::applicationVersion());
        root.insert(QStringLiteral("configFile"), cfgPath);
        root.insert(QStringLiteral("archiveDestination"), settings.archiveDestination);
        root.insert(QStringLiteral("defaultSubfolder"), settings.defaultSubfolder);
        root.insert(QStringLiteral("namingTemplate"), settings.namingTemplate);
        root.insert(QStringLiteral("autoDeskew"), settings.autoDeskew);
        root.insert(QStringLiteral("autoCrop"), settings.autoCrop);
        root.insert(QStringLiteral("defaultEnhanceMode"), settings.defaultEnhanceMode);
        root.insert(QStringLiteral("skipBlankPages"), settings.skipBlankPages);
        root.insert(QStringLiteral("ocrEnabled"), settings.ocrEnabled);
        root.insert(QStringLiteral("ocrLanguage"), settings.ocrLanguage);
        root.insert(QStringLiteral("ocrClean"), settings.ocrClean());
        root.insert(QStringLiteral("ocrAutoRotate"), settings.ocrAutoRotate);
        root.insert(QStringLiteral("ocrDeskew"), settings.ocrDeskew);
        root.insert(QStringLiteral("ocrCleanMode"), settings.ocrCleanMode);
        root.insert(QStringLiteral("ocrOptimize"), settings.ocrOptimize);
        root.insert(QStringLiteral("selectedScannerId"), settings.selectedScannerId);
        QJsonObject tools;
        tools.insert(QStringLiteral("scanimage"), scanimage);
        tools.insert(QStringLiteral("ocrmypdf"), ocrmypdf);
        tools.insert(QStringLiteral("gio"), gio);
        tools.insert(QStringLiteral("pdftoppm"), pdftoppm);
        root.insert(QStringLiteral("tools"), tools);
        root.insert(QStringLiteral("ocrLangs"), QJsonArray::fromStringList(langs));
        printJson(root);
    } else {
        printOut(QStringLiteral("Config: %1").arg(cfgPath));
        printOut(QStringLiteral("Destination: %1").arg(Archiver::displayDestination(settings.archiveDestination)));
        printOut(QStringLiteral("Subfolder: %1").arg(settings.defaultSubfolder));
        printOut(QStringLiteral("Template: %1").arg(settings.namingTemplate));
        printOut(QStringLiteral("OCR: %1 (%2)").arg(settings.ocrEnabled ? QStringLiteral("enabled") : QStringLiteral("disabled"),
                                                    settings.ocrLanguage));
        printOut(QStringLiteral("scanimage: %1").arg(scanimage.isEmpty() ? QStringLiteral("missing") : scanimage));
        printOut(QStringLiteral("ocrmypdf: %1").arg(ocrmypdf.isEmpty() ? QStringLiteral("missing") : ocrmypdf));
    }
    return 0;
}

int cmdArchive(const CliOptions &opts) {
    if (opts.positional.isEmpty()) {
        printErr(QStringLiteral("Usage: papertray archive <pdf> [options]"));
        return 1;
    }

    const QString inputPdf = opts.positional.first();
    if (!QFileInfo::exists(inputPdf)) {
        printErr(QStringLiteral("File not found: %1").arg(inputPdf));
        return 1;
    }

    AppSettings settings;
    settings.loadFromFile(QDir(AppSettings::defaultConfigDirectory()).filePath(QStringLiteral("settings.json")));
    const QString date = opts.date.isEmpty() ? QDate::currentDate().toString(QStringLiteral("yyyy-MM-dd")) : opts.date;
    const QString baseDest = opts.dest.isEmpty() ? settings.archiveDestination : opts.dest;
    const QString subfolder = opts.subfolderSet ? opts.subfolder : settings.defaultSubfolder;
    const QString destDir = Archiver::joinDestination(baseDest, subfolder);
    const QString filename = Archiver::formatFilename(settings.namingTemplate, date, opts.subject, opts.sender);
    const bool doOcr = opts.ocrSet ? opts.ocrEnabled : settings.ocrEnabled;

    QString error;
    bool authNeeded = false;
    if (!Archiver::ensureDestinationReady(destDir, &error, &authNeeded)) {
        printErr(error);
        return 1;
    }

    QTemporaryDir tempDir;
    QString uploadPdf = inputPdf;
    const PdfMetadata meta{opts.subject.trimmed(), opts.sender.trimmed(), opts.subject.trimmed(), date};

    if (doOcr) {
        const QString ocrPdf = tempDir.filePath(QStringLiteral("ocr.pdf"));
        OcrOptions ocrOpts = settings.baseOcrOptions(0);
        if (!opts.lang.isEmpty())
            ocrOpts.language = opts.lang;
        if (opts.deskewSet)
            ocrOpts.deskew = opts.deskewEnabled;
        if (opts.optimizeLevel >= 0)
            ocrOpts.optimizeLevel = opts.optimizeLevel;
        if (!Archiver::runOcr(inputPdf, ocrPdf, ocrOpts, &error, meta)) {
            printErr(error);
            return 1;
        }
        uploadPdf = ocrPdf;
    }

    if (!meta.isEmpty() && !Archiver::findExecutable(QStringLiteral("qpdf")).isEmpty()) {
        const QString metaPdf = tempDir.filePath(QStringLiteral("meta.pdf"));
        QString metaErr;
        if (Archiver::applyPdfMetadata(uploadPdf, metaPdf, meta, &metaErr))
            uploadPdf = metaPdf;
    }

    if (!opts.password.isEmpty()) {
        const QString encPdf = tempDir.filePath(QStringLiteral("enc.pdf"));
        if (!Archiver::encryptPdf(uploadPdf, encPdf, opts.password, &error)) {
            printErr(error);
            return 1;
        }
        uploadPdf = encPdf;
    }

    QString archivedLocation;
    if (!Archiver::archiveFile(uploadPdf, destDir, filename, &archivedLocation, &error, &authNeeded)) {
        printErr(error);
        return 1;
    }

    if (opts.json) {
        QJsonObject root;
        root.insert(QStringLiteral("ok"), true);
        root.insert(QStringLiteral("filename"), filename);
        root.insert(QStringLiteral("location"), archivedLocation);
        root.insert(QStringLiteral("ocr"), doOcr);
        printJson(root);
    } else {
        printOut(archivedLocation);
    }
    return 0;
}

int cmdScan(const CliOptions &opts) {
    AppSettings settings;
    settings.loadFromFile(QDir(AppSettings::defaultConfigDirectory()).filePath(QStringLiteral("settings.json")));
    Scanner scanner;

    QString deviceId = opts.device.isEmpty() ? settings.selectedScannerId : opts.device;
    if (deviceId.isEmpty()) {
        QList<ScannerDevice> devices;
        QString err;
        QEventLoop loop;
        QObject::connect(&scanner, &Scanner::devicesDiscovered, &loop, [&](const QList<ScannerDevice> &d) {
            devices = d;
            loop.quit();
        });
        QObject::connect(&scanner, &Scanner::discoveryFailed, &loop, [&](const QString &e) {
            err = e;
            loop.quit();
        });
        scanner.discoverDevices(false);
        loop.exec();
        if (!err.isEmpty()) {
            printErr(err);
            return 1;
        }
        if (devices.isEmpty()) {
            printErr(QStringLiteral("No scanners found."));
            return 1;
        }
        deviceId = devices.first().id;
    }

    ScannerOptions scanOpts;
    {
        QString probeErr;
        QEventLoop loop;
        QObject::connect(&scanner, &Scanner::optionsProbed, &loop, [&](const QString &, const ScannerOptions &o) {
            scanOpts = o;
            loop.quit();
        });
        QObject::connect(&scanner, &Scanner::probeFailed, &loop, [&](const QString &, const QString &e) {
            probeErr = e;
            loop.quit();
        });
        scanner.probeDeviceOptions(deviceId);
        loop.exec();
    }

    const QString reqSource = opts.source.isEmpty() ? settings.scanSource : opts.source;
    const bool useAdf = reqSource.compare(QStringLiteral("ADF"), Qt::CaseInsensitive) == 0 && scanOpts.hasAdf;
    const bool useHwDuplex = opts.duplex && useAdf && scanOpts.hasHardwareDuplex &&
                             !scanOpts.adfDuplexOption.isEmpty();
    const QString sourceOpt = useAdf
                                  ? (useHwDuplex ? scanOpts.adfDuplexOption : scanOpts.adfOption)
                                  : scanOpts.flatbedOption;
    const QString reqMode = opts.mode.isEmpty() ? settings.scanMode : opts.mode;
    const QString modeOpt = reqMode.compare(QStringLiteral("Gray"), Qt::CaseInsensitive) == 0
                                ? scanOpts.grayOption
                                : scanOpts.colorOption;
    const int dpi = opts.resolution > 0 ? opts.resolution : settings.scanDpi;
    const QString pageSize = opts.pageSize.isEmpty() ? settings.pageSize : opts.pageSize;

    QTemporaryDir tempDir;
    QStringList scannedFiles;
    QString scanError;
    {
        QEventLoop loop;
        QObject::connect(&scanner, &Scanner::scanCompleted, &loop, [&](const QStringList &files) {
            scannedFiles = files;
            loop.quit();
        });
        QObject::connect(&scanner, &Scanner::scanFailed, &loop, [&](const QString &e) {
            scanError = e;
            loop.quit();
        });
        scanner.scanPages(deviceId, sourceOpt, useAdf, modeOpt, dpi, pageSize, scanOpts, tempDir.path());
        loop.exec();
    }

    if (!scanError.isEmpty() || scannedFiles.isEmpty()) {
        printErr(scanError.isEmpty() ? QStringLiteral("No pages were scanned.") : scanError);
        return 1;
    }

    const QString enhanceMode = opts.enhanceMode.isEmpty()
                                    ? PageEnhancer::normalizeEnhanceMode(settings.defaultEnhanceMode)
                                    : opts.enhanceMode;
    const bool doAutoDeskew = opts.deskewSet ? opts.deskewEnabled : settings.autoDeskew;
    const bool doAutoCrop = opts.cropPreset.isEmpty() && (opts.autoCropSet ? opts.autoCropEnabled : settings.autoCrop);
    const bool doSkipBlank = opts.skipBlankSet ? opts.skipBlankEnabled : settings.skipBlankPages;
    const CropSizePreset cliPreset = opts.cropPreset.isEmpty() ? CropSizePreset{}
                                                               : PageEnhancer::findCropPreset(opts.cropPreset);

    QList<PageItem> pages;
    int skippedBlanks = 0;
    for (int i = 0; i < scannedFiles.size(); ++i) {
        PageItem item;
        item.id = i + 1;
        item.imagePath = scannedFiles.at(i);
        item.rotation = 0;
        item.dpi = dpi;
        item.enhanceMode = enhanceMode;
        if (doAutoDeskew || doSkipBlank || doAutoCrop) {
            const PageAnalysisResult res =
                PageEnhancer::analyzePageFile(item.imagePath, 0, doAutoDeskew, doSkipBlank, doAutoCrop, 0.0, dpi);
            if (doSkipBlank && res.isBlank) {
                ++skippedBlanks;
                continue;
            }
            if (doAutoDeskew)
                item.autoDeskewChecked = true;
            if (doAutoDeskew || (doAutoCrop && PageEnhancer::hasCrop(res.cropRect) && std::abs(res.skewAngle) >= 0.2))
                item.fineAngle = res.skewAngle;
            if (doAutoCrop && PageEnhancer::hasCrop(res.cropRect))
                item.cropRect = PageEnhancer::normalizeCropRect(res.cropRect);
        }
        if (!cliPreset.key.isEmpty() && cliPreset.widthMm > 0.0 && cliPreset.heightMm > 0.0) {
            QImageReader rdr(item.imagePath);
            rdr.setAutoTransform(true);
            const QSize px = rdr.size();
            const double pageW = px.isValid() ? (px.width() * 25.4 / dpi) : 210.0;
            const double pageH = px.isValid() ? (px.height() * 25.4 / dpi) : 297.0;
            double tw = cliPreset.widthMm;
            double th = cliPreset.heightMm;
            if ((tw > pageW || th > pageH) && th <= pageW && tw <= pageH)
                std::swap(tw, th);
            const double nw = qBound(0.03, tw / qMax(1.0, pageW), 1.0);
            const double nh = qBound(0.03, th / qMax(1.0, pageH), 1.0);
            item.cropRect = PageEnhancer::normalizeCropRect(QRectF(0.5 - 0.5 * nw, 0.5 - 0.5 * nh, nw, nh));
        }
        pages.append(item);
    }

    if (pages.isEmpty()) {
        printErr(QStringLiteral("All scanned pages were blank and skipped."));
        return 1;
    }

    const QString date = opts.date.isEmpty() ? QDate::currentDate().toString(QStringLiteral("yyyy-MM-dd")) : opts.date;
    const QString baseDest = opts.dest.isEmpty() ? settings.archiveDestination : opts.dest;
    const QString subfolder = opts.subfolderSet ? opts.subfolder : settings.defaultSubfolder;
    const QString destDir = Archiver::joinDestination(baseDest, subfolder);
    const QString filename = Archiver::formatFilename(settings.namingTemplate, date, opts.subject, opts.sender);
    const bool doOcr = opts.ocrSet ? opts.ocrEnabled : settings.ocrEnabled;

    OcrOptions ocrOpts = settings.ocrOptionsForPages(pages, 0);
    if (!opts.lang.isEmpty())
        ocrOpts.language = opts.lang;
    if (opts.deskewSet && !opts.deskewEnabled)
        ocrOpts.deskew = false;
    if (opts.optimizeLevel >= 0)
        ocrOpts.optimizeLevel = opts.optimizeLevel;

    const PdfMetadata meta{opts.subject.trimmed(), opts.sender.trimmed(), opts.subject.trimmed(), date};
    QString error;
    QString uploadPdf;
    bool ownedTemp = false;
    if (!Archiver::buildDocumentPdf(pages, {}, doOcr, ocrOpts, {}, tempDir.path(),
                                    QStringLiteral("cli"), nullptr, &uploadPdf, &ownedTemp, &error,
                                    meta, opts.password)) {
        printErr(error);
        return 1;
    }
    Q_UNUSED(ownedTemp);

    QString archivedLocation;
    if (!Archiver::archiveFile(uploadPdf, destDir, filename, &archivedLocation, &error)) {
        printErr(error);
        return 1;
    }

    if (opts.json) {
        QJsonObject root;
        root.insert(QStringLiteral("ok"), true);
        root.insert(QStringLiteral("pages"), pages.size());
        root.insert(QStringLiteral("skippedBlanks"), skippedBlanks);
        root.insert(QStringLiteral("filename"), filename);
        root.insert(QStringLiteral("location"), archivedLocation);
        root.insert(QStringLiteral("ocr"), doOcr);
        printJson(root);
    } else {
        printOut(archivedLocation);
    }
    return 0;
}

int cmdSkill(const CliOptions &opts) {
    QFile file(QStringLiteral(":/skill/SKILL.md"));
    if (!file.open(QIODevice::ReadOnly)) {
        printErr(QStringLiteral("Bundled skill file is missing."));
        return 1;
    }
    const QByteArray content = file.readAll();

    if (!opts.positional.isEmpty() && opts.positional.first() == QStringLiteral("install")) {
        const QString agentsDir = QDir::homePath() + QStringLiteral("/.agents/skills/papertray");
        if (!QDir().mkpath(agentsDir)) {
            printErr(QStringLiteral("Unable to create %1").arg(agentsDir));
            return 1;
        }
        const QString skillPath = QDir(agentsDir).filePath(QStringLiteral("SKILL.md"));
        QFile out(skillPath);
        if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate) || out.write(content) != content.size()) {
            printErr(QStringLiteral("Failed to write %1").arg(skillPath));
            return 1;
        }
        out.close();

        const QString claudeSkills = QDir::homePath() + QStringLiteral("/.claude/skills");
        QDir().mkpath(claudeSkills);
        const QString linkPath = QDir(claudeSkills).filePath(QStringLiteral("papertray"));
        QFile::remove(linkPath);
        QFile::link(agentsDir, linkPath);

        if (opts.json) {
            QJsonObject root;
            root.insert(QStringLiteral("installed"), skillPath);
            root.insert(QStringLiteral("linked"), linkPath);
            printJson(root);
        } else {
            printOut(QStringLiteral("Installed skill to %1").arg(skillPath));
        }
        return 0;
    }

    printOut(QString::fromUtf8(content));
    return 0;
}

} // namespace

bool shouldRunHeadless(int argc, char *argv[]) {
    if (argc <= 1)
        return false;
    const QString first = QString::fromLocal8Bit(argv[1]);
    return first == QStringLiteral("scanners") ||
           first == QStringLiteral("status") ||
           first == QStringLiteral("scan") ||
           first == QStringLiteral("archive") ||
           first == QStringLiteral("skill") ||
           first == QStringLiteral("help") ||
           first == QStringLiteral("--help") ||
           first == QStringLiteral("-h") ||
           first == QStringLiteral("--version") ||
           first == QStringLiteral("-v") ||
           first == QStringLiteral("version");
}

QString initialOpenFileArg(int argc, char *argv[]) {
    if (argc <= 1)
        return {};
    const QString first = QString::fromLocal8Bit(argv[1]);
    if (first == QStringLiteral("open")) {
        return argc > 2 ? QString::fromLocal8Bit(argv[2]) : QString();
    }
    if (!first.startsWith(QLatin1Char('-')) && QFileInfo::exists(first))
        return first;
    return {};
}

int runHeadlessCli(QGuiApplication &app) {
    CliOptions opts;
    QString err;
    if (!parseCliArgs(app.arguments(), &opts, &err)) {
        printErr(err);
        return 1;
    }

    if (opts.command == QStringLiteral("help")) {
        printUsage();
        return 0;
    }
    if (opts.command == QStringLiteral("version")) {
        printOut(QStringLiteral("papertray %1").arg(QCoreApplication::applicationVersion()));
        return 0;
    }
    if (opts.command == QStringLiteral("scanners"))
        return cmdScanners(opts);
    if (opts.command == QStringLiteral("status"))
        return cmdStatus(opts);
    if (opts.command == QStringLiteral("archive"))
        return cmdArchive(opts);
    if (opts.command == QStringLiteral("scan"))
        return cmdScan(opts);
    if (opts.command == QStringLiteral("skill"))
        return cmdSkill(opts);

    printUsage();
    return 1;
}
