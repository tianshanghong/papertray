#pragma once

#include <QHash>
#include <QList>
#include <QProcessEnvironment>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <functional>

struct PageItem {
    int id = 0;
    QString imagePath;
    int rotation = 0;
    int dpi = 300;
    bool startsNewDoc = false;
    double fineAngle = 0.0;
    QString enhanceMode; // "", "none", "document", "bw"
    QRectF cropRect;     // normalized 0..1 post-rotation/deskew rect; null = full page
    QList<QRectF> redactions; // normalized 0..1 pre-crop rects burned pure black before export & OCR
    bool autoDeskewChecked = false;
    QString sourcePdfPath = {}; // immutable snapshot PDF path if imported from a PDF
    int sourcePdfPage = 0;     // 1-based page index inside sourcePdfPath; 0 if not from a PDF
    bool sourcePdfHasText = false;
};

struct PdfPageSpec {
    QString pdfPath;
    int startPage = 1; // 1-based inclusive
    int endPage = 1;   // 1-based inclusive; <= 0 means 1-z (all pages)
};

struct PdfMetadata {
    QString title;
    QString author;
    QString subject;
    QString creationDate; // YYYY-MM-DD

    bool isEmpty() const {
        return title.trimmed().isEmpty() &&
               author.trimmed().isEmpty() &&
               subject.trimmed().isEmpty() &&
               creationDate.trimmed().isEmpty();
    }
};

struct OcrLanguageInfo {
    QString code;
    QString nativeName;
    QString englishName;
};

struct OcrOptions {
    QString language;
    bool autoRotate = false;
    bool deskew = false;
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
    static QString sanitizeSubfolderPath(const QString &rawPath);
    static QString formatFilename(const QString &templateStr, const QString &date,
                                  const QString &subject, const QString &sender);

    static bool isSmbDestination(const QString &dest);
    static QString gvfsPathToSmbUri(const QString &path);
    static QString normalizeDestination(const QString &dest);
    static QString normalizeSmbUri(const QString &rawUri);
    static QString smbShareRoot(const QString &smbUri);
    static QString displayDestination(const QString &dest);
    static QString joinDestination(const QString &base, const QString &subfolder,
                                   const QString &filename = {});

    static QList<OcrLanguageInfo> ocrLanguageCatalog();
    static QString ocrLanguageDisplayName(const QString &code);
    static QString userTessdataDir();
    static QString findSystemTessdataDir();
    static QStringList userInstalledOcrLangs(const QString &userDir = {});
    static bool syncUserTessdataDir(const QString &userDir = {}, const QString &systemDir = {});
    static bool isValidOcrLangCode(const QString &code);
    static bool downloadOcrLanguage(const QString &langCode, QString *errorOut,
                                    const QString &targetDir = {}, const QString &customUrl = {});
    static bool removeOcrLanguage(const QString &langCode, QString *errorOut,
                                  const QString &targetDir = {}, const QString &systemDir = {});

    static QStringList availableOcrLangs();
    static QString detectDefaultOcrLang();
    static QString detectDefaultOcrLangForLocale(const QString &localeName,
                                                 const QStringList &installedLangs);

    static bool ensureDestinationReady(const QString &dest, QString *errorOut,
                                       bool *authNeededOut = nullptr);
    static QStringList listSubfolders(const QString &dest, QString *errorOut,
                                      bool *authNeededOut = nullptr,
                                      int maxDepth = 4, int maxFolders = 200);
    static bool createSubfolder(const QString &dest, const QString &name, QString *errorOut,
                                bool *authNeededOut = nullptr);

    static bool assemblePdf(const QList<PageItem> &pages, const QString &outputPath,
                            QString *errorOut, const PdfMetadata &meta = {});
    static bool isPageLosslessNativePdf(const PageItem &page);
    static QHash<int, QString> extractPdfPagesText(const QString &pdfPath, int expectedPages = 0);
    static bool extractPdfPage(const QString &sourcePdfPath, int oneBasedPage, int rotationDegrees,
                               const QString &outputPath, QString *errorOut);
    static bool mergePdfSpecs(const QList<PdfPageSpec> &specs, const QString &outputPath,
                              QString *errorOut);
    static bool buildDocumentPdf(const QList<PageItem> &pages, const QString &directSourcePdf,
                                 bool doOcr, const OcrOptions &baseOcrOpts,
                                 const QHash<QString, QString> &preOcrCache,
                                 const QString &workPath, const QString &fileTag,
                                 const std::function<void(const QString &)> &reportProgress,
                                 QString *outPdfPath, bool *outIsOwnedTemp, QString *errorOut,
                                 const PdfMetadata &meta = {}, const QString &pdfPassword = {});
    static QString preOcrCacheKey(const PageItem &page, const OcrOptions &opts);
    static bool mergePdfs(const QStringList &pdfPaths, const QString &outputPath,
                          QString *errorOut);
    static bool renderPdfPages(const QString &pdfPath, const QString &outputDir, int dpi,
                               QStringList *imagePathsOut, QString *errorOut);
    static bool runOcr(const QString &inputPdf, const QString &outputPdf, const OcrOptions &opts,
                       QString *errorOut, const PdfMetadata &meta = {});
    static bool runOcr(const QString &inputPdf, const QString &outputPdf, const QString &lang,
                       bool clean, QString *errorOut, int jobs = 0);
    static bool applyPdfMetadata(const QString &inputPdf, const QString &outputPdf,
                                 const PdfMetadata &meta, QString *errorOut);
    static bool encryptPdf(const QString &inputPdf, const QString &outputPdf,
                           const QString &userPassword, QString *errorOut);
    static bool exportPageImage(const PageItem &page, const QString &outputPath, QString *errorOut);

    static bool copyFileAtomically(const QString &srcPath, const QString &dstPath, bool overwrite,
                                   QString *errorOut);
    static bool archiveFile(const QString &localPdfPath, const QString &destDir,
                            const QString &desiredFilename, QString *archivedLocationOut,
                            QString *errorOut, bool *authNeededOut = nullptr);
    struct RevealGroup {
        QString folder;
        QStringList uris;
    };

    static bool openLocation(const QString &location, QString *errorOut);
    static QStringList fileManagerRevealUris(const QStringList &locations,
                                             QString *fallbackFolderOut = nullptr);
    static QList<RevealGroup> fileManagerRevealGroups(const QStringList &locations,
                                                      QString *commonFolderOut = nullptr);
    static bool revealInFileManager(const QStringList &locations, QString *errorOut);
};
