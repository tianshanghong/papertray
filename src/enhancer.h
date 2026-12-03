#pragma once

#include <QImage>
#include <QList>
#include <QRectF>
#include <QString>

struct CropSizePreset {
    QString key;
    QString category; // "cards", "passports", "checks", "envelopes", "photos", "paper"
    QString name;
    QString standard;
    double widthMm = 0.0;
    double heightMm = 0.0;
};

struct BookletSizePreset {
    QString key;
    QString name;
    QString standard;
    double pageWidthMm = 0.0;
    double pageHeightMm = 0.0;
    double spreadWidthMm() const { return pageWidthMm * 2.0; }
    double spreadHeightMm() const { return pageHeightMm; }
};

struct MultiItemDetection {
    QRectF cropRect;
    double skewAngle = 0.0;
};

struct PageAnalysisResult {
    double skewAngle = 0.0;
    bool isBlank = false;
    double inkRatio = 0.0;
    QRectF cropRect;
};

struct BookletOptions {
    bool duplex = true;
    bool reverseBackPass = true;
    bool outerFirst = true;
    bool swapFrontBack = false;
    bool rtl = false;
    int frontRotation = 0;
    int backRotation = 0;
    double splitRatio = 0.5;
    double gutterTrimMm = 0.0;
    bool removeTrailingBlanks = true;
    QRectF spreadCropRect;
    int mirrorBackCrop = -1; // -1 = auto (true iff |(frontRot - backRot)| == 180 deg), 0 = no, 1 = yes
};

struct BookletHalfSpec {
    int outputPageNumber = 0; // 1..4N
    int sourceIndex = -1;     // 0..2N-1 within active doc
    int sheetIndex = 0;       // 0..N-1 (0 = outermost cover sheet)
    bool isBackSide = false;
    bool rightHalf = false;
    int extraRotation = 0;    // 0, 90, 180, 270 CW
    double splitRatio = 0.5;  // on upright spread
    QRectF spreadCropRect;    // optional outer trim applied after extraRotation
};

struct BookletDetectionResult {
    bool isPortraitSource = false;
    bool confidentAxis = false;
    bool usedOsd = false;
    int frontRotation = 0;
    int backRotation = 0;
    QRectF spreadCropRect;
};

struct BookletSampleSide {
    QString imagePath;
    int baseRotation = 0;
    double fineAngle = 0.0;
    QRectF cropRect;
    int dpi = 300;
};

// Pure-C++ non-destructive scan image analysis and enhancement utilities.
class PageEnhancer {
public:
    static QString normalizeEnhanceMode(const QString &mode);
    static double clampFineAngle(double degrees);

    static QList<CropSizePreset> standardCropPresets();
    static CropSizePreset findCropPreset(const QString &key);
    static QList<BookletSizePreset> standardBookletPresets();
    static BookletSizePreset findBookletPreset(const QString &key);

    static QRectF normalizeCropRect(const QRectF &rect);
    static bool hasCrop(const QRectF &rect);
    static QRectF rotateCropRect(const QRectF &rect, int deltaDegrees);
    static QString formatCropQuery(const QRectF &rect);
    static QRectF parseCropQuery(const QString &query);
    static QImage applyCrop(const QImage &img, const QRectF &cropRect);

    static QRectF normalizeRedactRect(const QRectF &rect);
    static QList<QRectF> normalizeRedactions(const QList<QRectF> &rects);
    static QList<QRectF> rotateRedactions(const QList<QRectF> &rects, int deltaDegrees);
    static QString formatRedactionsQuery(const QList<QRectF> &rects);
    static QList<QRectF> parseRedactionsQuery(const QString &query);
    static QImage applyRedactions(const QImage &img, const QList<QRectF> &redactions);

    static QImage applyEnhancements(const QImage &source, int rotationDeg,
                                    double fineAngleDeg, const QString &enhanceMode,
                                    const QRectF &cropRect = {},
                                    const QList<QRectF> &redactions = {});

    static QImage rotateFine(const QImage &img, double fineAngleDeg, bool forceWhiteFill = false);
    static QImage whitenDocument(const QImage &img);
    static QImage crispBlackWhite(const QImage &img);

    static QImage mergePagesTwoUp(const QImage &topImg, int topDpi,
                                  const QImage &bottomImg, int bottomDpi,
                                  int outputDpi = 300, bool useLetter = false);

    static double detectSkewAngle(const QImage &img, int coarseRotation = 0);
    static double detectPaperEdgeSkewAngle(const QImage &img, int coarseRotation = 0, int dpi = 300);
    static bool isBlankImage(const QImage &img, double *inkRatioOut = nullptr);
    static QRectF detectAutoCropRect(const QImage &img, int coarseRotation = 0,
                                     double fineAngleDeg = 0.0, int dpi = 300);
    static QList<MultiItemDetection> detectMultiItemCropRects(const QImage &img,
                                                              int coarseRotation = 0,
                                                              int dpi = 300);

    static PageAnalysisResult analyzePageFile(const QString &imagePath, int coarseRotation,
                                              bool checkSkew, bool checkBlank,
                                              bool checkCrop = false,
                                              double existingFineAngle = 0.0,
                                              int dpi = 300);

    static bool shouldMirrorBookletBackCrop(int frontRotation, int backRotation);
    static QList<BookletHalfSpec> computeBookletPlan(int sideCount, const BookletOptions &options);
    static QImage rotateBookletSpread(const QImage &spreadImg, int extraRotationDeg);
    static QImage prepareBookletSpread(const QImage &spreadImg, int extraRotationDeg,
                                       const QRectF &spreadCropRect = {});
    static QImage splitBookletHalfImage(const QImage &spreadImg, int extraRotationDeg,
                                        bool rightHalf, double splitRatio = 0.5,
                                        double gutterTrimMm = 0.0, int dpi = 300,
                                        const QRectF &spreadCropRect = {});
    static BookletDetectionResult detectBookletMultiSheet(const QList<BookletSampleSide> &frontSamples,
                                                          const QList<BookletSampleSide> &backSamples,
                                                          bool allowOsd = true,
                                                          bool detectOuterBorders = true);
    static QRectF detectBookletOuterCrop(const QList<BookletSampleSide> &frontSamples,
                                         const QList<BookletSampleSide> &backSamples,
                                         int frontRotation, int backRotation);
    static BookletDetectionResult detectBookletOptions(const QString &frontImagePath, int frontBaseRotation,
                                                       double frontFineAngle, const QRectF &frontCropRect,
                                                       const QString &backImagePath, int backBaseRotation,
                                                       double backFineAngle, const QRectF &backCropRect,
                                                       bool allowOsd = true);
};
