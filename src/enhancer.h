#pragma once

#include <QImage>
#include <QString>

struct PageAnalysisResult {
    double skewAngle = 0.0;
    bool isBlank = false;
    double inkRatio = 0.0;
};

// Pure-C++ non-destructive scan image analysis and enhancement utilities.
class PageEnhancer {
public:
    static QString normalizeEnhanceMode(const QString &mode);
    static double clampFineAngle(double degrees);

    static QImage applyEnhancements(const QImage &source, int rotationDeg,
                                    double fineAngleDeg, const QString &enhanceMode);

    static QImage rotateFine(const QImage &img, double fineAngleDeg, bool forceWhiteFill = false);
    static QImage whitenDocument(const QImage &img);
    static QImage crispBlackWhite(const QImage &img);

    static double detectSkewAngle(const QImage &img, int coarseRotation = 0);
    static bool isBlankImage(const QImage &img, double *inkRatioOut = nullptr);

    static PageAnalysisResult analyzePageFile(const QString &imagePath, int coarseRotation,
                                              bool checkSkew, bool checkBlank);
};
