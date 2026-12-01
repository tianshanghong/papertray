#pragma once

#include <QImage>
#include <QRectF>
#include <QString>

struct PageAnalysisResult {
    double skewAngle = 0.0;
    bool isBlank = false;
    double inkRatio = 0.0;
    QRectF cropRect;
};

// Pure-C++ non-destructive scan image analysis and enhancement utilities.
class PageEnhancer {
public:
    static QString normalizeEnhanceMode(const QString &mode);
    static double clampFineAngle(double degrees);

    static QRectF normalizeCropRect(const QRectF &rect);
    static bool hasCrop(const QRectF &rect);
    static QRectF rotateCropRect(const QRectF &rect, int deltaDegrees);
    static QString formatCropQuery(const QRectF &rect);
    static QRectF parseCropQuery(const QString &query);
    static QImage applyCrop(const QImage &img, const QRectF &cropRect);

    static QImage applyEnhancements(const QImage &source, int rotationDeg,
                                    double fineAngleDeg, const QString &enhanceMode,
                                    const QRectF &cropRect = {});

    static QImage rotateFine(const QImage &img, double fineAngleDeg, bool forceWhiteFill = false);
    static QImage whitenDocument(const QImage &img);
    static QImage crispBlackWhite(const QImage &img);

    static double detectSkewAngle(const QImage &img, int coarseRotation = 0);
    static double detectPaperEdgeSkewAngle(const QImage &img, int coarseRotation = 0, int dpi = 300);
    static bool isBlankImage(const QImage &img, double *inkRatioOut = nullptr);
    static QRectF detectAutoCropRect(const QImage &img, int coarseRotation = 0,
                                     double fineAngleDeg = 0.0, int dpi = 300);

    static PageAnalysisResult analyzePageFile(const QString &imagePath, int coarseRotation,
                                              bool checkSkew, bool checkBlank,
                                              bool checkCrop = false,
                                              double existingFineAngle = 0.0,
                                              int dpi = 300);
};
