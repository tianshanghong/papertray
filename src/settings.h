#pragma once

#include "archiver.h"

#include <QList>
#include <QString>
#include <QStringList>
#include <QVariantMap>

// Named scan workflow preset combining scanner capture and page prep options.
struct ScanProfile {
    QString id;
    QString name;
    bool builtIn = false;
    QString scanSource;        // "" = keep current, "Flatbed", "ADF"
    QString scanMode;          // "" = keep current, "Color", "Gray"
    int scanDpi = 0;           // 0 = keep current
    QString pageSize;          // "" = keep current, "Auto", "Letter", "Legal", "A4", "A5", "A6", "B5", "A3", "Env10", "Env9", "Env6_75", "Env6x9", "DL", "C5", "C6"
    int duplexMode = -1;       // -1 = keep current, 0 = 1-Sided, 1 = 2-Sided
    int autoDeskew = -1;       // -1 = keep current, 0 = off, 1 = on
    int autoCrop = -1;         // -1 = keep current, 0 = off, 1 = on
    int skipBlankPages = -1;   // -1 = keep current, 0 = off, 1 = on
    QString enhanceMode;       // "" = keep current, "none", "document", "bw"
};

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
    bool ocrAutoRotate = false;
    bool ocrDeskew = false;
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

    static constexpr int kMaxRecentSenders = 20;

    QStringList recentSenders;
    QList<ScanProfile> customScanProfiles;
    QString activeScanProfileId;

    bool ocrClean() const { return ocrCleanMode != QStringLiteral("off"); }

    static QList<ScanProfile> builtInScanProfiles();
    QList<ScanProfile> allScanProfiles() const;

    void resetToDefaults();
    bool loadFromFile(const QString &filePath);
    bool saveToFile(const QString &filePath) const;
    void applyVariantMap(const QVariantMap &map);
    void recordRecentSender(const QString &senderName);
    bool removeRecentSender(const QString &senderName);
    bool clearRecentSenders();

    OcrOptions baseOcrOptions(int jobs = 0) const;
    OcrOptions ocrOptionsForPage(const PageItem &page, int jobs = 0) const;
    OcrOptions ocrOptionsForPages(const QList<PageItem> &pages, int jobs = 0) const;

    static QString defaultConfigDirectory();
    static QString defaultArchivePath();
    static QString normalizeCleanMode(const QString &mode);
    static QString normalizeCropUnit(const QString &unit);
};
