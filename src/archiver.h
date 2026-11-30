#pragma once

#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <QStringList>

struct PageItem {
    int id = 0;
    QString imagePath;
    int rotation = 0;
    int dpi = 300;
    bool startsNewDoc = false;
    double fineAngle = 0.0;
    QString enhanceMode; // "", "none", "document", "bw"
};

struct OcrOptions {
    QString language;
    bool autoRotate = true;
    bool deskew = true;
    QString cleanMode = QStringLiteral("ocr"); // "off", "ocr", "final"
    int optimizeLevel = 1;                     // 0..3
    int jobs = 0;
};

// Naming, PDF assembly, OCR, and local/SMB archiving operations.
class Archiver {
public:
    static QProcessEnvironment enrichedEnvironment();
    static QString findExecutable(const QString &name);

    static QString sanitizeSegment(const QString &text);
    static QString formatFilename(const QString &templateStr, const QString &date,
                                  const QString &subject, const QString &sender);

    static bool isSmbDestination(const QString &dest);
    static QString normalizeSmbUri(const QString &rawUri);
    static QString smbShareRoot(const QString &smbUri);
    static QString displayDestination(const QString &dest);
    static QString joinDestination(const QString &base, const QString &subfolder,
                                   const QString &filename = {});

    static QStringList availableOcrLangs();
    static QString detectDefaultOcrLang();

    static bool ensureDestinationReady(const QString &dest, QString *errorOut,
                                       bool *authNeededOut = nullptr);
    static QStringList listSubfolders(const QString &dest, QString *errorOut,
                                      bool *authNeededOut = nullptr);
    static bool createSubfolder(const QString &dest, const QString &name, QString *errorOut,
                                bool *authNeededOut = nullptr);

    static bool assemblePdf(const QList<PageItem> &pages, const QString &outputPath,
                            QString *errorOut);
    static bool mergePdfs(const QStringList &pdfPaths, const QString &outputPath,
                          QString *errorOut);
    static bool renderPdfPages(const QString &pdfPath, const QString &outputDir, int dpi,
                               QStringList *imagePathsOut, QString *errorOut);
    static bool runOcr(const QString &inputPdf, const QString &outputPdf, const OcrOptions &opts,
                       QString *errorOut);
    static bool runOcr(const QString &inputPdf, const QString &outputPdf, const QString &lang,
                       bool clean, QString *errorOut, int jobs = 0);

    static bool archiveFile(const QString &localPdfPath, const QString &destDir,
                            const QString &desiredFilename, QString *archivedLocationOut,
                            QString *errorOut, bool *authNeededOut = nullptr);
    static bool openLocation(const QString &location, QString *errorOut);
};
