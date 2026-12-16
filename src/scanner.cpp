#include "scanner.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>
#include <QStandardPaths>

Scanner::Scanner(QObject *parent) : QObject(parent) {}

Scanner::~Scanner() {
    cancel();
    for (QProcess *proc : {m_discoverProc, m_probeProc, m_scanProc}) {
        if (proc && proc->state() != QProcess::NotRunning) {
            proc->kill();
            proc->waitForFinished(1000);
        }
    }
}

bool Scanner::isBusy() const {
    return m_scanProc && m_scanProc->state() != QProcess::NotRunning;
}

QList<ScannerDevice> Scanner::parseDeviceList(const QString &output, bool includeCameras) {
    QList<ScannerDevice> devices;
    const QStringList lines = output.split('\n', Qt::SkipEmptyParts);
    for (const QString &rawLine : lines) {
        const QString line = rawLine.trimmed();
        if (line.isEmpty())
            continue;

        const QStringList parts = line.split('|');
        if (parts.size() < 4)
            continue;

        const QString id = parts.at(0).trimmed();
        const QString vendor = parts.at(1).trimmed();
        const QString model = parts.at(2).trimmed();
        const QString type = parts.mid(3).join(QStringLiteral("|")).trimmed();

        if (id.isEmpty())
            continue;

        if (!includeCameras &&
            (id.startsWith(QStringLiteral("v4l:"), Qt::CaseInsensitive) ||
             type.contains(QStringLiteral("virtual device"), Qt::CaseInsensitive) ||
             type.contains(QStringLiteral("camera"), Qt::CaseInsensitive))) {
            continue;
        }

        QString name;
        if (vendor.isEmpty() ||
            vendor.compare(QStringLiteral("eSCL"), Qt::CaseInsensitive) == 0 ||
            vendor.compare(QStringLiteral("WSD"), Qt::CaseInsensitive) == 0 ||
            vendor.compare(QStringLiteral("Noname"), Qt::CaseInsensitive) == 0 ||
            model.startsWith(vendor, Qt::CaseInsensitive)) {
            name = model.isEmpty() ? id : model;
        } else {
            name = (vendor + QLatin1Char(' ') + model).trimmed();
        }

        devices.append({id, name, type, name});
    }

    QHash<QString, int> nameCounts;
    for (const auto &dev : devices)
        nameCounts[dev.name] += 1;

    for (auto &dev : devices) {
        if (nameCounts.value(dev.name) > 1) {
            const QString backend = dev.id.section(QLatin1Char(':'), 0, 0);
            if (!backend.isEmpty())
                dev.displayLabel = QStringLiteral("%1 (%2)").arg(dev.name, backend);
        }
    }

    return devices;
}

ScannerOptions Scanner::parseDeviceOptions(const QString &output) {
    ScannerOptions opts;

    // Parse --source <choices> [<default>]
    static const QRegularExpression sourceRe(
        QStringLiteral(R"re(--source\s+([^\[\r\n]+?)(?:\s+\[([^\]]+)\])?(?:\r?\n|$))re"));
    const auto sourceMatch = sourceRe.match(output);
    if (sourceMatch.hasMatch()) {
        const QStringList choices = sourceMatch.captured(1).trimmed().split(QLatin1Char('|'), Qt::SkipEmptyParts);
        opts.hasFlatbed = false;
        opts.hasAdf = false;
        opts.hasHardwareDuplex = false;
        opts.adfDuplexOption.clear();
        QString firstNonAdf;
        QString fallbackAdf;
        for (const QString &raw : choices) {
            const QString c = raw.trimmed();
            const QString lower = c.toLower();
            if (lower.contains(QStringLiteral("adf")) || lower.contains(QStringLiteral("feeder"))) {
                opts.hasAdf = true;
                if (fallbackAdf.isEmpty())
                    fallbackAdf = c;
                const bool isDuplexChoice = lower.contains(QStringLiteral("duplex")) ||
                                            lower.contains(QStringLiteral("both")) ||
                                            lower.contains(QStringLiteral("double"));
                if (isDuplexChoice) {
                    opts.hasHardwareDuplex = true;
                    if (opts.adfDuplexOption.isEmpty() || lower.contains(QStringLiteral("adf")))
                        opts.adfDuplexOption = c;
                } else if (opts.adfOption == QStringLiteral("ADF") || opts.adfOption.isEmpty() ||
                           lower == QStringLiteral("adf") || lower.contains(QStringLiteral("front"))) {
                    opts.adfOption = c;
                }
            } else {
                if (firstNonAdf.isEmpty())
                    firstNonAdf = c;
                if (lower.contains(QStringLiteral("flatbed")) || lower.contains(QStringLiteral("platen"))) {
                    opts.hasFlatbed = true;
                    opts.flatbedOption = c;
                }
            }
        }
        if (opts.hasAdf && opts.adfOption.isEmpty())
            opts.adfOption = fallbackAdf;
        if (!opts.hasFlatbed && !firstNonAdf.isEmpty()) {
            opts.hasFlatbed = true;
            opts.flatbedOption = firstNonAdf;
        }
    }

    // Parse --mode <choices> [<default>]
    static const QRegularExpression modeRe(
        QStringLiteral(R"re(--mode\s+([^\[\r\n]+?)(?:\s+\[([^\]]+)\])?(?:\r?\n|$))re"));
    const auto modeMatch = modeRe.match(output);
    if (modeMatch.hasMatch()) {
        const QStringList choices = modeMatch.captured(1).trimmed().split(QLatin1Char('|'), Qt::SkipEmptyParts);
        opts.supportsColor = false;
        opts.supportsGray = false;
        for (const QString &raw : choices) {
            const QString c = raw.trimmed();
            const QString lower = c.toLower();
            if (lower.contains(QStringLiteral("color")) || lower.contains(QStringLiteral("colour"))) {
                opts.supportsColor = true;
                opts.colorOption = c;
            } else if (lower.contains(QStringLiteral("gray")) || lower.contains(QStringLiteral("grey"))) {
                opts.supportsGray = true;
                opts.grayOption = c;
            }
        }
        if (!opts.supportsGray) {
            for (const QString &raw : choices) {
                const QString c = raw.trimmed();
                const QString lower = c.toLower();
                if (lower.contains(QStringLiteral("lineart")) || lower.contains(QStringLiteral("mono"))) {
                    opts.supportsGray = true;
                    opts.grayOption = c;
                    break;
                }
            }
        }
        if (!opts.supportsColor && !opts.supportsGray && !choices.isEmpty()) {
            opts.supportsColor = true;
            opts.colorOption = choices.first().trimmed();
        }
    }

    // Parse --resolution <spec> [<default>]
    static const QRegularExpression resRe(
        QStringLiteral(R"re(--resolution\s+([^\[\r\n]+?)(?:\s+\[([^\]]+)\])?(?:\r?\n|$))re"));
    static const QRegularExpression dpiUnitRe(
        QStringLiteral("dpi$"), QRegularExpression::CaseInsensitiveOption);
    const auto resMatch = resRe.match(output);
    if (resMatch.hasMatch()) {
        QString spec = resMatch.captured(1).trimmed();
        spec.remove(dpiUnitRe);
        QList<int> parsed;
        if (spec.contains(QLatin1Char('|'))) {
            for (const QString &token : spec.split(QLatin1Char('|'), Qt::SkipEmptyParts)) {
                bool ok = false;
                const int dpi = token.trimmed().toInt(&ok);
                if (ok && dpi >= 50 && dpi <= 4800 && !parsed.contains(dpi))
                    parsed.append(dpi);
            }
        } else if (spec.contains(QStringLiteral(".."))) {
            const QStringList bounds = spec.split(QStringLiteral(".."));
            if (bounds.size() == 2) {
                bool ok1 = false, ok2 = false;
                const int minDpi = bounds.at(0).trimmed().toInt(&ok1);
                const int maxDpi = bounds.at(1).trimmed().toInt(&ok2);
                if (ok1 && ok2 && minDpi <= maxDpi) {
                    for (int cand : {100, 150, 200, 300, 600}) {
                        if (cand >= minDpi && cand <= maxDpi)
                            parsed.append(cand);
                    }
                    if (parsed.isEmpty())
                        parsed.append(qBound(minDpi, 300, maxDpi));
                }
            }
        }
        if (!parsed.isEmpty()) {
            std::sort(parsed.begin(), parsed.end());
            opts.resolutions = parsed;
            if (parsed.contains(300))
                opts.defaultResolution = 300;
            else
                opts.defaultResolution = parsed.at(parsed.size() / 2);
        }
    }

    // Parse -x 0..215.9mm and -y 0..296.926mm geometry limits
    static const QRegularExpression xRe(QStringLiteral(R"re(-x\s+[\d.]+\.\.([\d.]+)mm)re"));
    static const QRegularExpression yRe(QStringLiteral(R"re(-y\s+[\d.]+\.\.([\d.]+)mm)re"));
    const auto xm = xRe.match(output);
    const auto ym = yRe.match(output);
    if (xm.hasMatch() && ym.hasMatch()) {
        bool okX = false, okY = false;
        const double maxX = xm.captured(1).toDouble(&okX);
        const double maxY = ym.captured(1).toDouble(&okY);
        if (okX && okY && maxX > 10.0 && maxY > 10.0) {
            opts.supportsGeometry = true;
            opts.maxWidthMm = maxX;
            opts.maxHeightMm = maxY;
        }
    }

    return opts;
}

bool Scanner::geometryForPageSize(const QString &pageSize, const ScannerOptions &opts,
                                  double *widthMmOut, double *heightMmOut) {
    const QString normalized = pageSize.trimmed().toLower();
    double w = 0.0, h = 0.0;
    if (normalized == QStringLiteral("letter")) {
        w = 215.9;
        h = 279.4;
    } else if (normalized == QStringLiteral("a4")) {
        w = 210.0;
        h = 297.0;
    } else if (normalized == QStringLiteral("a5")) {
        w = 148.0;
        h = 210.0;
    } else if (normalized == QStringLiteral("a6")) {
        w = 105.0;
        h = 148.0;
    } else if (normalized == QStringLiteral("b5")) {
        w = 176.0;
        h = 250.0;
    } else if (normalized == QStringLiteral("a3")) {
        w = 297.0;
        h = 420.0;
    } else if (normalized == QStringLiteral("legal")) {
        w = 215.9;
        h = 355.6;
    } else if (normalized == QStringLiteral("env10") || normalized == QStringLiteral("#10") ||
               normalized == QStringLiteral("10") || normalized == QStringLiteral("envelope10") ||
               normalized == QStringLiteral("us10")) {
        w = 104.8;
        h = 241.3;
    } else if (normalized == QStringLiteral("env9") || normalized == QStringLiteral("#9") ||
               normalized == QStringLiteral("9") || normalized == QStringLiteral("envelope9")) {
        w = 98.4;
        h = 225.4;
    } else if (normalized == QStringLiteral("env6_75") || normalized == QStringLiteral("env6.75") ||
               normalized == QStringLiteral("#6.75") || normalized == QStringLiteral("#6¾") ||
               normalized == QStringLiteral("6_75") || normalized == QStringLiteral("6.75")) {
        w = 92.1;
        h = 165.1;
    } else if (normalized == QStringLiteral("env6x9") || normalized == QStringLiteral("env_6x9") ||
               normalized == QStringLiteral("6x9") || normalized == QStringLiteral("6×9")) {
        w = 152.4;
        h = 228.6;
    } else if (normalized == QStringLiteral("dl") || normalized == QStringLiteral("env_dl") ||
               normalized == QStringLiteral("envdl")) {
        w = 110.0;
        h = 220.0;
    } else if (normalized == QStringLiteral("c5") || normalized == QStringLiteral("env_c5") ||
               normalized == QStringLiteral("envc5")) {
        w = 162.0;
        h = 229.0;
    } else if (normalized == QStringLiteral("c6") || normalized == QStringLiteral("env_c6") ||
               normalized == QStringLiteral("envc6")) {
        w = 114.0;
        h = 162.0;
    } else {
        return false; // "Auto" leaves scanner geometry at hardware/auto defaults.
    }

    if (opts.supportsGeometry) {
        w = qMin(w, opts.maxWidthMm);
        h = qMin(h, opts.maxHeightMm);
    }
    if (widthMmOut)
        *widthMmOut = w;
    if (heightMmOut)
        *heightMmOut = h;
    return true;
}

bool Scanner::isEmptyFeederExit(int exitCode, const QString &stderrText) {
    const QString lower = stderrText.toLower();
    if (lower.contains(QStringLiteral("jam")) ||
        lower.contains(QStringLiteral("cover")) ||
        lower.contains(QStringLiteral("open"))) {
        return false;
    }
    return exitCode == 7 ||
           lower.contains(QStringLiteral("out of documents")) ||
           lower.contains(QStringLiteral("no more documents")) ||
           lower.contains(QStringLiteral("feeder is empty")) ||
           lower.contains(QStringLiteral("feeder empty")) ||
           lower.contains(QStringLiteral("adf is empty")) ||
           lower.contains(QStringLiteral("adf empty")) ||
           lower.contains(QStringLiteral("no document"));
}

void Scanner::discoverDevices(bool includeCameras) {
    if (m_discoverProc && m_discoverProc->state() != QProcess::NotRunning) {
        m_discoverProc->kill();
        m_discoverProc->waitForFinished(500);
    }

    const QString exe = QStandardPaths::findExecutable(QStringLiteral("scanimage"));
    if (exe.isEmpty()) {
        emit discoveryFailed(tr("scanimage was not found. Please install the sane package."));
        return;
    }

    if (!m_discoverProc)
        m_discoverProc = new QProcess(this);
    m_discoverProc->disconnect();

    connect(m_discoverProc, &QProcess::errorOccurred, this, [this](QProcess::ProcessError) {
        emit discoveryFailed(tr("Failed to run scanimage: %1").arg(m_discoverProc->errorString()));
    });
    connect(m_discoverProc, &QProcess::finished, this,
            [this, includeCameras](int exitCode, QProcess::ExitStatus status) {
                const QString out = QString::fromUtf8(m_discoverProc->readAllStandardOutput());
                const QString err = QString::fromUtf8(m_discoverProc->readAllStandardError()).trimmed();
                if (status != QProcess::NormalExit || exitCode != 0) {
                    emit discoveryFailed(err.isEmpty() ? tr("Scanner discovery failed.") : err);
                    return;
                }
                emit devicesDiscovered(parseDeviceList(out, includeCameras));
            });

    m_discoverProc->start(exe, {QStringLiteral("-f"), QStringLiteral("%d|%v|%m|%t%n")});
}

void Scanner::probeDeviceOptions(const QString &deviceId) {
    if (deviceId.isEmpty())
        return;

    if (m_probeProc && m_probeProc->state() != QProcess::NotRunning) {
        m_probeProc->kill();
        m_probeProc->waitForFinished(500);
    }

    const QString exe = QStandardPaths::findExecutable(QStringLiteral("scanimage"));
    if (exe.isEmpty()) {
        emit probeFailed(deviceId, tr("scanimage was not found."));
        return;
    }

    if (!m_probeProc)
        m_probeProc = new QProcess(this);
    m_probeProc->disconnect();

    connect(m_probeProc, &QProcess::errorOccurred, this, [this, deviceId](QProcess::ProcessError) {
        emit probeFailed(deviceId, m_probeProc->errorString());
    });
    connect(m_probeProc, &QProcess::finished, this,
            [this, deviceId](int exitCode, QProcess::ExitStatus status) {
                const QString out = QString::fromUtf8(m_probeProc->readAllStandardOutput());
                const QString err = QString::fromUtf8(m_probeProc->readAllStandardError()).trimmed();
                if (status != QProcess::NormalExit || exitCode != 0) {
                    emit probeFailed(deviceId, err.isEmpty() ? tr("Could not query scanner options.") : err);
                    return;
                }
                emit optionsProbed(deviceId, parseDeviceOptions(out));
            });

    m_probeProc->start(exe, {QStringLiteral("-d"), deviceId, QStringLiteral("-A")});
}

void Scanner::scanPages(const QString &deviceId, const QString &sourceOption, bool isAdf,
                        const QString &modeOption, int dpi, const QString &pageSize,
                        const ScannerOptions &opts, const QString &outputDir) {
    if (isBusy()) {
        emit scanFailed(tr("A scan is already in progress."));
        return;
    }
    if (deviceId.isEmpty()) {
        emit scanFailed(tr("No scanner selected."));
        return;
    }

    const QString exe = QStandardPaths::findExecutable(QStringLiteral("scanimage"));
    if (exe.isEmpty()) {
        emit scanFailed(tr("scanimage was not found. Please install the sane package."));
        return;
    }

    QDir().mkpath(outputDir);
    m_cancelRequested = false;
    m_scanOutputDir = outputDir;
    m_scanUseAdf = isAdf;
    m_scannedCount = 0;

    const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss_zzz"));
    m_scanBatchPrefix = QStringLiteral("scan_%1_").arg(stamp);
    m_scanSingleFile = outputDir + QStringLiteral("/scan_%1.png").arg(stamp);
    m_stdoutBuffer.clear();

    if (!m_scanProc)
        m_scanProc = new QProcess(this);
    m_scanProc->disconnect();

    connect(m_scanProc, &QProcess::readyReadStandardOutput, this, [this] {
        m_stdoutBuffer += QString::fromUtf8(m_scanProc->readAllStandardOutput());
        int nlIdx = -1;
        while ((nlIdx = m_stdoutBuffer.indexOf(QLatin1Char('\n'))) >= 0) {
            const QString rawLine = m_stdoutBuffer.left(nlIdx).trimmed();
            m_stdoutBuffer.remove(0, nlIdx + 1);
            if (!rawLine.isEmpty()) {
                ++m_scannedCount;
                emit scanProgress(tr("Scanning page %1...").arg(m_scannedCount));
                const QString resolved = QFileInfo(rawLine).isAbsolute()
                                             ? rawLine
                                             : QDir(m_scanOutputDir).filePath(rawLine);
                if (m_scanUseAdf && QFileInfo::exists(resolved) && QFileInfo(resolved).size() > 0)
                    emit pageScanned(resolved);
            }
        }
    });

    connect(m_scanProc, &QProcess::errorOccurred, this, [this](QProcess::ProcessError) {
        if (!m_cancelRequested)
            emit scanFailed(tr("Failed to start scanner process: %1").arg(m_scanProc->errorString()));
    });

    connect(m_scanProc, &QProcess::finished, this, [this](int exitCode, QProcess::ExitStatus status) {
        if (!m_stdoutBuffer.trimmed().isEmpty()) {
            const QString rawTail = m_stdoutBuffer.trimmed();
            m_stdoutBuffer.clear();
            const QString resolvedTail = QFileInfo(rawTail).isAbsolute()
                                             ? rawTail
                                             : QDir(m_scanOutputDir).filePath(rawTail);
            if (m_scanUseAdf && QFileInfo::exists(resolvedTail) && QFileInfo(resolvedTail).size() > 0)
                emit pageScanned(resolvedTail);
        } else {
            m_stdoutBuffer.clear();
        }

        if (m_cancelRequested) {
            emit scanCancelled();
            return;
        }

        const QString err = QString::fromUtf8(m_scanProc->readAllStandardError()).trimmed();

        QStringList produced;
        if (m_scanUseAdf) {
            QDir dir(m_scanOutputDir);
            const QStringList entries = dir.entryList({m_scanBatchPrefix + QStringLiteral("*.png")},
                                                      QDir::Files, QDir::Name);
            for (const QString &name : entries) {
                const QString fullPath = dir.filePath(name);
                if (QFileInfo(fullPath).size() > 0)
                    produced.append(fullPath);
            }

            // SANE batch scanning exits with status 7 (SANE_STATUS_NO_DOCS) once the ADF empties,
            // while jams or open covers must report the real hardware error instead.
            const bool emptyFeeder = isEmptyFeederExit(exitCode, err);
            if (!produced.isEmpty() && (exitCode == 0 || emptyFeeder)) {
                emit scanCompleted(produced);
                return;
            }
            if (produced.isEmpty() && emptyFeeder) {
                emit scanFailed(tr("The automatic document feeder is empty."));
                return;
            }
        } else {
            if (status == QProcess::NormalExit && exitCode == 0 && QFileInfo(m_scanSingleFile).size() > 0) {
                produced.append(m_scanSingleFile);
                emit scanCompleted(produced);
                return;
            }
        }

        QFile::remove(m_scanSingleFile);
        if (!err.isEmpty())
            emit scanFailed(err);
        else
            emit scanFailed(tr("Scanning failed (exit code %1).").arg(exitCode));
    });

    const QString effectiveSource = sourceOption.trimmed().isEmpty()
                                        ? (isAdf ? QStringLiteral("ADF") : QStringLiteral("Flatbed"))
                                        : sourceOption.trimmed();
    QStringList args{
        QStringLiteral("-d"), deviceId,
        QStringLiteral("--source"), effectiveSource,
        QStringLiteral("--mode"), modeOption,
        QStringLiteral("--resolution"), QString::number(dpi),
        QStringLiteral("--format=png"),
    };

    double widthMm = 0.0, heightMm = 0.0;
    if (opts.supportsGeometry && geometryForPageSize(pageSize, opts, &widthMm, &heightMm)) {
        args << QStringLiteral("-l") << QStringLiteral("0")
             << QStringLiteral("-t") << QStringLiteral("0")
             << QStringLiteral("-x") << QString::number(widthMm, 'f', 2)
             << QStringLiteral("-y") << QString::number(heightMm, 'f', 2);
    }

    if (isAdf) {
        args << QStringLiteral("--batch=%1/%2%04d.png").arg(outputDir, m_scanBatchPrefix)
             << QStringLiteral("--batch-print");
    } else {
        args << QStringLiteral("-o") << m_scanSingleFile;
    }

    emit scanProgress(isAdf ? tr("Starting feeder scan...") : tr("Scanning flatbed page..."));
    m_scanProc->start(exe, args);
}

void Scanner::cancel() {
    if (m_scanProc && m_scanProc->state() != QProcess::NotRunning) {
        m_cancelRequested = true;
        m_scanProc->terminate();
        if (!m_scanProc->waitForFinished(1500)) {
            m_scanProc->kill();
            m_scanProc->waitForFinished(1000);
        }
    }
}
