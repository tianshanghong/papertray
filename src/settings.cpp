#include "settings.h"
#include "enhancer.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>

#include <algorithm>
#include <cmath>

QString AppSettings::defaultConfigDirectory() {
    return QStandardPaths::writableLocation(QStandardPaths::ConfigLocation) + QStringLiteral("/papertray");
}

QString AppSettings::defaultArchivePath() {
    QString docs = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    if (docs.isEmpty())
        docs = QDir::homePath() + QStringLiteral("/Documents");
    return QDir(docs).filePath(QStringLiteral("Archive"));
}

QString AppSettings::normalizeCleanMode(const QString &mode) {
    const QString m = mode.trimmed().toLower();
    if (m == QStringLiteral("off") || m == QStringLiteral("none") || m == QStringLiteral("false"))
        return QStringLiteral("off");
    if (m == QStringLiteral("final") || m == QStringLiteral("clean-final"))
        return QStringLiteral("final");
    return QStringLiteral("ocr");
}

QString AppSettings::normalizeCropUnit(const QString &unit) {
    const QString u = unit.trimmed().toLower();
    if (u == QStringLiteral("in") || u == QStringLiteral("inch") || u == QStringLiteral("inches"))
        return QStringLiteral("in");
    return QStringLiteral("mm");
}

void AppSettings::resetToDefaults() {
    archiveDestination = defaultArchivePath();
    defaultSubfolder.clear();
    namingTemplate = QStringLiteral("{date}_{subject}_{sender}");

    autoDeskew = true;
    autoCrop = false;
    cropUnit = QStringLiteral("mm");
    defaultEnhanceMode = QStringLiteral("none");
    skipBlankPages = false;

    ocrEnabled = true;
    ocrLanguage = Archiver::detectDefaultOcrLang();
    ocrAutoRotate = true;
    ocrDeskew = true;
    ocrCleanMode = QStringLiteral("ocr");
    ocrOptimize = 1;

    scanSource = QStringLiteral("ADF");
    scanMode = QStringLiteral("Color");
    scanDpi = 300;
    pageSize = QStringLiteral("Auto");
    manualDuplexMode = false;
    reverseBackOrder = true;
    selectedScannerId.clear();

    aiProvider = QStringLiteral("auto");
    aiEndpoint.clear();
    aiModel.clear();
    aiApiKey.clear();
    aiAutoFillOnScan = true;

    recentSenders.clear();
}

bool AppSettings::loadFromFile(const QString &filePath) {
    resetToDefaults();

    QFile file(filePath);
    if (!file.exists() || !file.open(QIODevice::ReadOnly))
        return false;

    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    if (!doc.isObject())
        return false;

    const QJsonObject obj = doc.object();
    const QString dest = Archiver::normalizeDestination(obj.value(QStringLiteral("archiveDestination")).toString());
    if (!dest.isEmpty())
        archiveDestination = dest;

    defaultSubfolder = obj.value(QStringLiteral("defaultSubfolder")).toString().trimmed();

    const QString tmpl = obj.value(QStringLiteral("namingTemplate")).toString().trimmed();
    if (!tmpl.isEmpty())
        namingTemplate = tmpl;

    if (obj.contains(QStringLiteral("autoDeskew")))
        autoDeskew = obj.value(QStringLiteral("autoDeskew")).toBool(true);
    if (obj.contains(QStringLiteral("autoCrop")))
        autoCrop = obj.value(QStringLiteral("autoCrop")).toBool(false);
    if (obj.contains(QStringLiteral("cropUnit")))
        cropUnit = normalizeCropUnit(obj.value(QStringLiteral("cropUnit")).toString());
    if (obj.contains(QStringLiteral("defaultEnhanceMode")))
        defaultEnhanceMode = PageEnhancer::normalizeEnhanceMode(obj.value(QStringLiteral("defaultEnhanceMode")).toString());
    if (obj.contains(QStringLiteral("skipBlankPages")))
        skipBlankPages = obj.value(QStringLiteral("skipBlankPages")).toBool(false);

    if (obj.contains(QStringLiteral("ocrEnabled")))
        ocrEnabled = obj.value(QStringLiteral("ocrEnabled")).toBool(true);
    const QString lang = obj.value(QStringLiteral("ocrLanguage")).toString().trimmed();
    if (!lang.isEmpty())
        ocrLanguage = lang;
    if (obj.contains(QStringLiteral("ocrAutoRotate")))
        ocrAutoRotate = obj.value(QStringLiteral("ocrAutoRotate")).toBool(true);
    if (obj.contains(QStringLiteral("ocrDeskew")))
        ocrDeskew = obj.value(QStringLiteral("ocrDeskew")).toBool(true);
    if (obj.contains(QStringLiteral("ocrCleanMode"))) {
        ocrCleanMode = normalizeCleanMode(obj.value(QStringLiteral("ocrCleanMode")).toString());
    } else if (obj.contains(QStringLiteral("ocrClean"))) {
        ocrCleanMode = obj.value(QStringLiteral("ocrClean")).toBool(true)
                           ? QStringLiteral("ocr")
                           : QStringLiteral("off");
    }
    if (obj.contains(QStringLiteral("ocrOptimize")))
        ocrOptimize = qBound(0, obj.value(QStringLiteral("ocrOptimize")).toInt(1), 3);

    if (obj.contains(QStringLiteral("defaultSource")))
        scanSource = obj.value(QStringLiteral("defaultSource")).toString(QStringLiteral("ADF"));
    if (obj.contains(QStringLiteral("defaultMode")))
        scanMode = obj.value(QStringLiteral("defaultMode")).toString(QStringLiteral("Color"));
    if (obj.contains(QStringLiteral("defaultDpi"))) {
        const int dpi = obj.value(QStringLiteral("defaultDpi")).toInt(300);
        if (dpi > 0)
            scanDpi = dpi;
    }
    const QString sz = obj.value(QStringLiteral("defaultPageSize")).toString().trimmed();
    if (!sz.isEmpty())
        pageSize = sz;
    if (obj.contains(QStringLiteral("manualDuplex")))
        manualDuplexMode = obj.value(QStringLiteral("manualDuplex")).toBool(false);
    if (obj.contains(QStringLiteral("reverseBackOrder")))
        reverseBackOrder = obj.value(QStringLiteral("reverseBackOrder")).toBool(true);
    selectedScannerId = obj.value(QStringLiteral("selectedScannerId")).toString();

    const QString prov = obj.value(QStringLiteral("aiProvider")).toString().trimmed();
    if (!prov.isEmpty())
        aiProvider = prov;
    aiEndpoint = obj.value(QStringLiteral("aiEndpoint")).toString().trimmed();
    aiModel = obj.value(QStringLiteral("aiModel")).toString().trimmed();
    aiApiKey = obj.value(QStringLiteral("aiApiKey")).toString().trimmed();
    if (obj.contains(QStringLiteral("aiAutoFillOnScan")))
        aiAutoFillOnScan = obj.value(QStringLiteral("aiAutoFillOnScan")).toBool(true);

    const QJsonArray arr = obj.value(QStringLiteral("recentSenders")).toArray();
    for (const QJsonValue &v : arr) {
        const QString s = v.toString().trimmed();
        if (!s.isEmpty() && !recentSenders.contains(s) && recentSenders.size() < 12)
            recentSenders.append(s);
    }
    return true;
}

bool AppSettings::saveToFile(const QString &filePath) const {
    const QFileInfo info(filePath);
    QDir().mkpath(info.absolutePath());

    QJsonObject obj;
    obj.insert(QStringLiteral("archiveDestination"), archiveDestination);
    obj.insert(QStringLiteral("defaultSubfolder"), defaultSubfolder);
    obj.insert(QStringLiteral("namingTemplate"), namingTemplate);
    obj.insert(QStringLiteral("autoDeskew"), autoDeskew);
    obj.insert(QStringLiteral("autoCrop"), autoCrop);
    obj.insert(QStringLiteral("cropUnit"), normalizeCropUnit(cropUnit));
    obj.insert(QStringLiteral("defaultEnhanceMode"), PageEnhancer::normalizeEnhanceMode(defaultEnhanceMode));
    obj.insert(QStringLiteral("skipBlankPages"), skipBlankPages);
    obj.insert(QStringLiteral("ocrEnabled"), ocrEnabled);
    obj.insert(QStringLiteral("ocrLanguage"), ocrLanguage);
    obj.insert(QStringLiteral("ocrClean"), ocrClean());
    obj.insert(QStringLiteral("ocrAutoRotate"), ocrAutoRotate);
    obj.insert(QStringLiteral("ocrDeskew"), ocrDeskew);
    obj.insert(QStringLiteral("ocrCleanMode"), normalizeCleanMode(ocrCleanMode));
    obj.insert(QStringLiteral("ocrOptimize"), qBound(0, ocrOptimize, 3));
    obj.insert(QStringLiteral("defaultSource"), scanSource);
    obj.insert(QStringLiteral("defaultMode"), scanMode);
    obj.insert(QStringLiteral("defaultDpi"), scanDpi);
    obj.insert(QStringLiteral("defaultPageSize"), pageSize);
    obj.insert(QStringLiteral("manualDuplex"), manualDuplexMode);
    obj.insert(QStringLiteral("reverseBackOrder"), reverseBackOrder);
    obj.insert(QStringLiteral("selectedScannerId"), selectedScannerId);
    obj.insert(QStringLiteral("aiProvider"), aiProvider);
    obj.insert(QStringLiteral("aiEndpoint"), aiEndpoint);
    obj.insert(QStringLiteral("aiModel"), aiModel);
    obj.insert(QStringLiteral("aiApiKey"), aiApiKey);
    obj.insert(QStringLiteral("aiAutoFillOnScan"), aiAutoFillOnScan);

    QJsonArray senders;
    for (const QString &s : recentSenders)
        senders.append(s);
    obj.insert(QStringLiteral("recentSenders"), senders);

    const QString tmp = filePath + QStringLiteral(".%1.tmp").arg(QDateTime::currentMSecsSinceEpoch());
    QFile file(tmp);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;

    const QByteArray payload = QJsonDocument(obj).toJson(QJsonDocument::Indented);
    if (file.write(payload) != payload.size() || !file.flush()) {
        file.close();
        QFile::remove(tmp);
        return false;
    }
    file.close();

    QFile::remove(filePath);
    if (!QFile::rename(tmp, filePath)) {
        QFile::remove(tmp);
        return false;
    }
    return true;
}

void AppSettings::applyVariantMap(const QVariantMap &map) {
    const QString trimmedDest = Archiver::normalizeDestination(map.value(QStringLiteral("archiveDestination")).toString());
    archiveDestination = trimmedDest.isEmpty() ? defaultArchivePath() : trimmedDest;
    defaultSubfolder = map.value(QStringLiteral("defaultSubfolder")).toString().trimmed();

    const QString tmpl = map.value(QStringLiteral("namingTemplate")).toString().trimmed();
    namingTemplate = tmpl.isEmpty() ? QStringLiteral("{date}_{subject}_{sender}") : tmpl;

    if (map.contains(QStringLiteral("autoDeskew")))
        autoDeskew = map.value(QStringLiteral("autoDeskew")).toBool();
    if (map.contains(QStringLiteral("autoCrop")))
        autoCrop = map.value(QStringLiteral("autoCrop")).toBool();
    if (map.contains(QStringLiteral("cropUnit")))
        cropUnit = normalizeCropUnit(map.value(QStringLiteral("cropUnit")).toString());
    if (map.contains(QStringLiteral("defaultEnhanceMode")))
        defaultEnhanceMode = PageEnhancer::normalizeEnhanceMode(map.value(QStringLiteral("defaultEnhanceMode")).toString());
    if (map.contains(QStringLiteral("skipBlankPages")))
        skipBlankPages = map.value(QStringLiteral("skipBlankPages")).toBool();

    if (map.contains(QStringLiteral("ocrEnabled")))
        ocrEnabled = map.value(QStringLiteral("ocrEnabled")).toBool();
    if (map.contains(QStringLiteral("ocrLanguage"))) {
        const QString lang = map.value(QStringLiteral("ocrLanguage")).toString().trimmed();
        ocrLanguage = lang.isEmpty() ? Archiver::detectDefaultOcrLang() : lang;
    }
    if (map.contains(QStringLiteral("ocrAutoRotate")))
        ocrAutoRotate = map.value(QStringLiteral("ocrAutoRotate")).toBool();
    if (map.contains(QStringLiteral("ocrDeskew")))
        ocrDeskew = map.value(QStringLiteral("ocrDeskew")).toBool();
    if (map.contains(QStringLiteral("ocrCleanMode"))) {
        ocrCleanMode = normalizeCleanMode(map.value(QStringLiteral("ocrCleanMode")).toString());
    } else if (map.contains(QStringLiteral("ocrClean"))) {
        ocrCleanMode = map.value(QStringLiteral("ocrClean")).toBool()
                           ? QStringLiteral("ocr")
                           : QStringLiteral("off");
    }
    if (map.contains(QStringLiteral("ocrOptimize"))) {
        bool ok = false;
        const int lvl = map.value(QStringLiteral("ocrOptimize")).toInt(&ok);
        if (ok)
            ocrOptimize = qBound(0, lvl, 3);
    }

    const QString provider = map.value(QStringLiteral("aiProvider")).toString().trimmed();
    if (!provider.isEmpty()) {
        aiProvider = provider;
        aiEndpoint = map.value(QStringLiteral("aiEndpoint")).toString().trimmed();
        aiModel = map.value(QStringLiteral("aiModel")).toString().trimmed();
        aiApiKey = map.value(QStringLiteral("aiApiKey")).toString().trimmed();
    }
    if (map.contains(QStringLiteral("aiAutoFillOnScan")))
        aiAutoFillOnScan = map.value(QStringLiteral("aiAutoFillOnScan")).toBool();
}

void AppSettings::recordRecentSender(const QString &senderName) {
    const QString clean = senderName.trimmed();
    if (clean.isEmpty())
        return;
    recentSenders.removeAll(clean);
    recentSenders.prepend(clean);
    while (recentSenders.size() > 12)
        recentSenders.removeLast();
}

OcrOptions AppSettings::baseOcrOptions(int jobs) const {
    OcrOptions opts;
    opts.language = ocrLanguage.trimmed().isEmpty() ? Archiver::detectDefaultOcrLang() : ocrLanguage.trimmed();
    opts.autoRotate = ocrAutoRotate;
    opts.deskew = ocrDeskew;
    opts.cleanMode = normalizeCleanMode(ocrCleanMode);
    opts.optimizeLevel = qBound(0, ocrOptimize, 3);
    opts.jobs = jobs;
    return opts;
}

OcrOptions AppSettings::ocrOptionsForPage(const PageItem &page, int jobs) const {
    OcrOptions opts = baseOcrOptions(jobs);
    opts.deskew = ocrDeskew && (std::abs(PageEnhancer::clampFineAngle(page.fineAngle)) < 0.05);
    return opts;
}

OcrOptions AppSettings::ocrOptionsForPages(const QList<PageItem> &pages, int jobs) const {
    OcrOptions opts = baseOcrOptions(jobs);
    const bool anyFineAngle = std::any_of(pages.cbegin(), pages.cend(), [](const PageItem &p) {
        return std::abs(PageEnhancer::clampFineAngle(p.fineAngle)) >= 0.05;
    });
    opts.deskew = ocrDeskew && !anyFineAngle;
    return opts;
}
