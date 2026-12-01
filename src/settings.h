#pragma once

#include "archiver.h"

#include <QList>
#include <QString>
#include <QStringList>
#include <QVariantMap>

// Persistent Papertray configuration, normalization, and OCR option builder.
struct AppSettings {
    QString archiveDestination;
    QString defaultSubfolder;
    QString namingTemplate = QStringLiteral("{date}_{subject}_{sender}");

    bool autoDeskew = true;
    bool autoCrop = false;
    QString cropUnit = QStringLiteral("mm");
    QString defaultEnhanceMode = QStringLiteral("none");
    bool skipBlankPages = false;

    bool ocrEnabled = true;
    QString ocrLanguage;
    bool ocrAutoRotate = true;
    bool ocrDeskew = true;
    QString ocrCleanMode = QStringLiteral("ocr");
    int ocrOptimize = 1;

    QString scanSource = QStringLiteral("ADF");
    QString scanMode = QStringLiteral("Color");
    int scanDpi = 300;
    QString pageSize = QStringLiteral("Auto");
    bool manualDuplexMode = false;
    bool reverseBackOrder = true;
    QString selectedScannerId;

    QString aiProvider = QStringLiteral("auto");
    QString aiEndpoint;
    QString aiModel;
    QString aiApiKey;
    bool aiAutoFillOnScan = true;

    QStringList recentSenders;

    bool ocrClean() const { return ocrCleanMode != QStringLiteral("off"); }

    void resetToDefaults();
    bool loadFromFile(const QString &filePath);
    bool saveToFile(const QString &filePath) const;
    void applyVariantMap(const QVariantMap &map);
    void recordRecentSender(const QString &senderName);

    OcrOptions baseOcrOptions(int jobs = 0) const;
    OcrOptions ocrOptionsForPage(const PageItem &page, int jobs = 0) const;
    OcrOptions ocrOptionsForPages(const QList<PageItem> &pages, int jobs = 0) const;

    static QString defaultConfigDirectory();
    static QString defaultArchivePath();
    static QString normalizeCleanMode(const QString &mode);
    static QString normalizeCropUnit(const QString &unit);
};
