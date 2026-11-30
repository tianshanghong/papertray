#include "enhancer.h"

#include <QColor>
#include <QImageReader>
#include <QPainter>
#include <QPointF>
#include <QTransform>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace {

constexpr double kPi = 3.14159265358979323846;

int percentileFromHist(const std::array<int, 256> &hist, int totalCount, double frac) {
    if (totalCount <= 0)
        return 0;
    const int target = qBound(1, static_cast<int>(std::ceil(totalCount * frac)), totalCount);
    int acc = 0;
    for (int i = 0; i < 256; ++i) {
        acc += hist[i];
        if (acc >= target)
            return i;
    }
    return 255;
}

QColor detectBorderPaperColor(const QImage &img) {
    const int w = img.width();
    const int h = img.height();
    if (w < 8 || h < 8)
        return Qt::white;

    const QImage rgb = (img.format() == QImage::Format_RGB32 || img.format() == QImage::Format_ARGB32)
                           ? img
                           : img.convertToFormat(QImage::Format_RGB32);

    const int insetX = qMax(1, w / 50);
    const int insetY = qMax(1, h / 50);
    const int maxX = w - 1 - insetX;
    const int maxY = h - 1 - insetY;
    const int stepX = qMax(1, (maxX - insetX) / 48);
    const int stepY = qMax(1, (maxY - insetY) / 48);

    std::vector<int> rs, gs, bs;
    rs.reserve(220);
    gs.reserve(220);
    bs.reserve(220);

    auto samplePixel = [&](int x, int y) {
        const QRgb px = rgb.pixel(x, y);
        rs.push_back(qRed(px));
        gs.push_back(qGreen(px));
        bs.push_back(qBlue(px));
    };

    for (int x = insetX; x <= maxX; x += stepX) {
        samplePixel(x, insetY);
        samplePixel(x, maxY);
    }
    for (int y = insetY; y <= maxY; y += stepY) {
        samplePixel(insetX, y);
        samplePixel(maxX, y);
    }

    if (rs.empty())
        return Qt::white;

    const size_t mid = rs.size() / 2;
    std::nth_element(rs.begin(), rs.begin() + mid, rs.end());
    std::nth_element(gs.begin(), gs.begin() + mid, gs.end());
    std::nth_element(bs.begin(), bs.begin() + mid, bs.end());

    const int r = rs[mid];
    const int g = gs[mid];
    const int b = bs[mid];
    const int lum = (r * 77 + g * 150 + b * 29) >> 8;
    if (lum < 180)
        return Qt::white;
    return QColor(r, g, b);
}

QImage applyCoarseRotation(const QImage &img, int rotationDeg) {
    if (img.isNull())
        return {};
    const int normRot = ((rotationDeg % 360) + 360) % 360;
    if (normRot == 0)
        return img;
    QTransform tr;
    tr.rotate(normRot);
    return img.transformed(tr, Qt::SmoothTransformation);
}

double scoreHorizontalProjectionEnergy(const std::vector<QPointF> &pts, double deg, int halfSpan,
                                       std::vector<int> &hist) {
    const double rad = deg * kPi / 180.0;
    const double sinA = std::sin(rad);
    const double cosA = std::cos(rad);
    const int numBins = 2 * halfSpan + 1;
    std::fill(hist.begin(), hist.end(), 0);

    for (const QPointF &p : pts) {
        const double yp = p.x() * sinA + p.y() * cosA;
        const int bin = qBound(0, static_cast<int>(std::lround(yp)) + halfSpan, numBins - 1);
        ++hist[bin];
    }

    double energy = 0.0;
    for (int i = 1; i < numBins; ++i) {
        const double diff = static_cast<double>(hist[i] - hist[i - 1]);
        energy += diff * diff;
    }
    return energy;
}

} // namespace

QString PageEnhancer::normalizeEnhanceMode(const QString &mode) {
    const QString m = mode.trimmed().toLower();
    if (m == QStringLiteral("document") || m == QStringLiteral("whiten"))
        return QStringLiteral("document");
    if (m == QStringLiteral("bw") || m == QStringLiteral("binarize"))
        return QStringLiteral("bw");
    return QStringLiteral("none");
}

double PageEnhancer::clampFineAngle(double degrees) {
    const double bounded = qBound(-10.0, degrees, 10.0);
    const double rounded = std::round(bounded * 10.0) / 10.0;
    return (std::abs(rounded) < 0.05) ? 0.0 : rounded;
}

QImage PageEnhancer::rotateFine(const QImage &img, double fineAngleDeg, bool forceWhiteFill) {
    if (img.isNull())
        return {};
    const double angle = clampFineAngle(fineAngleDeg);
    if (std::abs(angle) < 0.05)
        return img;

    const QColor fillColor = forceWhiteFill ? QColor(Qt::white) : detectBorderPaperColor(img);

    QImage dst(img.size(), QImage::Format_RGB32);
    dst.fill(fillColor);

    QPainter painter(&dst);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    painter.translate(img.width() * 0.5, img.height() * 0.5);
    painter.rotate(angle);
    painter.translate(-img.width() * 0.5, -img.height() * 0.5);
    painter.drawImage(0, 0, img);
    painter.end();

    return dst;
}

QImage PageEnhancer::whitenDocument(const QImage &img) {
    if (img.isNull())
        return {};

    QImage rgb = (img.format() == QImage::Format_RGB32)
                     ? img.copy()
                     : img.convertToFormat(QImage::Format_RGB32);

    const int w = rgb.width();
    const int h = rgb.height();
    if (w < 4 || h < 4)
        return rgb;

    const int x0 = w / 20;
    const int x1 = w - x0;
    const int y0 = h / 20;
    const int y1 = h - y0;
    const int step = qMax(1, qMin(w, h) / 250);

    std::array<int, 256> histY{};
    std::array<int, 256> histR{};
    std::array<int, 256> histG{};
    std::array<int, 256> histB{};
    int totalSampled = 0;
    int neutralCount = 0;

    for (int y = y0; y < y1; y += step) {
        const QRgb *line = reinterpret_cast<const QRgb *>(rgb.constScanLine(y));
        for (int x = x0; x < x1; x += step) {
            const QRgb px = line[x];
            const int r = qRed(px);
            const int g = qGreen(px);
            const int b = qBlue(px);
            const int lum = (r * 77 + g * 150 + b * 29) >> 8;
            ++histY[lum];
            ++totalSampled;

            const int spread = qMax(r, qMax(g, b)) - qMin(r, qMin(g, b));
            if (spread <= 45 && lum >= 130) {
                ++histR[r];
                ++histG[g];
                ++histB[b];
                ++neutralCount;
            }
        }
    }

    if (totalSampled == 0)
        return rgb;

    const int p85Y = percentileFromHist(histY, totalSampled, 0.85);
    if (p85Y < 135)
        return rgb; // Preserve dark photographic / non-document images.

    const int p2Y = percentileFromHist(histY, totalSampled, 0.02);
    const int blackPt = (p2Y < 120) ? qBound(0, p2Y - 4, 50) : 0;

    int whiteR = 255;
    int whiteG = 255;
    int whiteB = 255;
    if (neutralCount >= totalSampled / 8) {
        whiteR = qBound(blackPt + 70, percentileFromHist(histR, neutralCount, 0.80) - 8, 250);
        whiteG = qBound(blackPt + 70, percentileFromHist(histG, neutralCount, 0.80) - 8, 250);
        whiteB = qBound(blackPt + 70, percentileFromHist(histB, neutralCount, 0.80) - 8, 250);
    } else {
        const int wPt = qBound(blackPt + 70, p85Y - 8, 250);
        whiteR = wPt;
        whiteG = wPt;
        whiteB = wPt;
    }

    auto buildLut = [blackPt](int whitePt) {
        std::array<uint8_t, 256> lut{};
        const double denom = qMax(1, whitePt - blackPt);
        for (int i = 0; i < 256; ++i) {
            if (i <= blackPt) {
                lut[i] = 0;
            } else if (i >= whitePt) {
                lut[i] = 255;
            } else {
                const double t = (i - blackPt) / denom;
                const double v = std::pow(t, 1.12);
                lut[i] = static_cast<uint8_t>(qBound(0, static_cast<int>(std::lround(v * 255.0)), 255));
            }
        }
        return lut;
    };

    const auto lutR = buildLut(whiteR);
    const auto lutG = buildLut(whiteG);
    const auto lutB = buildLut(whiteB);

    for (int y = 0; y < h; ++y) {
        QRgb *line = reinterpret_cast<QRgb *>(rgb.scanLine(y));
        for (int x = 0; x < w; ++x) {
            const QRgb px = line[x];
            line[x] = qRgb(lutR[qRed(px)], lutG[qGreen(px)], lutB[qBlue(px)]);
        }
    }

    return rgb;
}

QImage PageEnhancer::crispBlackWhite(const QImage &img) {
    if (img.isNull())
        return {};

    QImage gray = (img.format() == QImage::Format_Grayscale8)
                      ? img.copy()
                      : img.convertToFormat(QImage::Format_Grayscale8);

    const int w = gray.width();
    const int h = gray.height();
    if (w < 4 || h < 4)
        return gray;

    const int x0 = w / 20;
    const int x1 = w - x0;
    const int y0 = h / 20;
    const int y1 = h - y0;
    const int step = qMax(1, qMin(w, h) / 250);

    std::array<int, 256> hist{};
    int totalSampled = 0;
    for (int y = y0; y < y1; y += step) {
        const uint8_t *line = gray.constScanLine(y);
        for (int x = x0; x < x1; x += step) {
            ++hist[line[x]];
            ++totalSampled;
        }
    }

    if (totalSampled == 0)
        return gray;

    const int p85 = percentileFromHist(hist, totalSampled, 0.85);
    const int p2 = percentileFromHist(hist, totalSampled, 0.02);
    const int whitePt = qBound(140, p85 - 18, 240);
    const int rawBlack = (p2 < 120) ? (p2 + 20) : (whitePt - 120);
    const int blackPt = qBound(0, qMax(rawBlack, whitePt - 130), whitePt - 35);

    std::array<uint8_t, 256> lut{};
    const double denom = qMax(1, whitePt - blackPt);
    for (int i = 0; i < 256; ++i) {
        if (i <= blackPt) {
            lut[i] = 0;
        } else if (i >= whitePt) {
            lut[i] = 255;
        } else {
            const double t = (i - blackPt) / denom;
            const double smooth = t * t * (3.0 - 2.0 * t);
            lut[i] = static_cast<uint8_t>(qBound(0, static_cast<int>(std::lround(smooth * 255.0)), 255));
        }
    }

    for (int y = 0; y < h; ++y) {
        uint8_t *line = gray.scanLine(y);
        for (int x = 0; x < w; ++x)
            line[x] = lut[line[x]];
    }

    return gray;
}

QImage PageEnhancer::applyEnhancements(const QImage &source, int rotationDeg,
                                       double fineAngleDeg, const QString &enhanceMode) {
    if (source.isNull())
        return {};

    QImage img = applyCoarseRotation(source, rotationDeg);
    const QString mode = normalizeEnhanceMode(enhanceMode);
    if (mode == QStringLiteral("document"))
        img = whitenDocument(img);
    else if (mode == QStringLiteral("bw"))
        img = crispBlackWhite(img);

    img = rotateFine(img, fineAngleDeg, mode != QStringLiteral("none"));
    return img;
}

double PageEnhancer::detectSkewAngle(const QImage &img, int coarseRotation) {
    if (img.isNull())
        return 0.0;

    QImage work = applyCoarseRotation(img, coarseRotation);
    const int maxDim = qMax(work.width(), work.height());
    if (maxDim > 760)
        work = work.scaled(760, 760, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    if (work.format() != QImage::Format_Grayscale8)
        work = work.convertToFormat(QImage::Format_Grayscale8);

    const int w = work.width();
    const int h = work.height();
    const int mx = qMax(2, static_cast<int>(std::lround(w * 0.06)));
    const int my = qMax(2, static_cast<int>(std::lround(h * 0.06)));
    const int cw = w - 2 * mx;
    const int ch = h - 2 * my;
    if (cw < 40 || ch < 40)
        return 0.0;

    std::array<int, 256> hist{};
    const int totalPixels = cw * ch;
    for (int y = my; y < my + ch; ++y) {
        const uint8_t *line = work.constScanLine(y);
        for (int x = mx; x < mx + cw; ++x)
            ++hist[line[x]];
    }

    const int bg = percentileFromHist(hist, totalPixels, 0.80);
    const int p5 = percentileFromHist(hist, totalPixels, 0.05);
    if (bg - p5 < 24)
        return 0.0;

    const int thr = bg - qMax(24, static_cast<int>((bg - p5) * 0.35));
    const double cx = mx + cw * 0.5;
    const double cy = my + ch * 0.5;

    std::vector<QPointF> transitions;
    transitions.reserve(16000);
    int inkCount = 0;

    for (int y = my + 1; y < my + ch; ++y) {
        const uint8_t *prev = work.constScanLine(y - 1);
        const uint8_t *row = work.constScanLine(y);
        for (int x = mx; x < mx + cw; ++x) {
            if (row[x] < thr) {
                ++inkCount;
                if (prev[x] >= thr)
                    transitions.emplace_back(x - cx, y - cy);
            }
        }
    }

    const double inkRatio = static_cast<double>(inkCount) / qMax(1, cw * (ch - 1));
    if (inkRatio < 0.004 || inkRatio > 0.65)
        return 0.0;

    std::vector<QPointF> &pts = transitions;
    std::vector<QPointF> fallbackInk;
    if (pts.size() < 200) {
        fallbackInk.reserve(inkCount);
        for (int y = my; y < my + ch; ++y) {
            const uint8_t *row = work.constScanLine(y);
            for (int x = mx; x < mx + cw; ++x) {
                if (row[x] < thr)
                    fallbackInk.emplace_back(x - cx, y - cy);
            }
        }
        if (fallbackInk.size() < 200)
            return 0.0;
        pts.swap(fallbackInk);
    }

    if (pts.size() > 12000) {
        std::vector<QPointF> sampled;
        sampled.reserve(12000);
        const double stride = static_cast<double>(pts.size()) / 12000.0;
        for (int i = 0; i < 12000; ++i)
            sampled.push_back(pts[static_cast<size_t>(i * stride)]);
        pts.swap(sampled);
    }

    const int halfSpan = static_cast<int>(std::ceil(std::hypot(cw, ch) * 0.5)) + 4;
    std::vector<int> projHist(static_cast<size_t>(2 * halfSpan + 1), 0);

    double zeroScore = 0.0;
    double bestCoarseDeg = 0.0;
    double bestCoarseScore = -1.0;
    double sumCoarseScore = 0.0;
    int coarseCount = 0;

    for (int stepIdx = -16; stepIdx <= 16; ++stepIdx) {
        const double deg = stepIdx * 0.5;
        const double score = scoreHorizontalProjectionEnergy(pts, deg, halfSpan, projHist);
        if (stepIdx == 0)
            zeroScore = score;
        if (score > bestCoarseScore) {
            bestCoarseScore = score;
            bestCoarseDeg = deg;
        }
        sumCoarseScore += score;
        ++coarseCount;
    }

    double bestDeg = bestCoarseDeg;
    double bestScore = bestCoarseScore;
    for (int subIdx = -6; subIdx <= 6; ++subIdx) {
        const double deg = qBound(-8.0, bestCoarseDeg + subIdx * 0.1, 8.0);
        const double score = scoreHorizontalProjectionEnergy(pts, deg, halfSpan, projHist);
        if (score > bestScore) {
            bestScore = score;
            bestDeg = deg;
        }
    }

    const double meanCoarse = sumCoarseScore / qMax(1, coarseCount);
    const double clamped = clampFineAngle(bestDeg);
    if (std::abs(clamped) < 0.3)
        return 0.0;
    if (bestScore <= zeroScore * 1.03 || bestScore <= meanCoarse * 1.12)
        return 0.0;

    return clamped;
}

bool PageEnhancer::isBlankImage(const QImage &img, double *inkRatioOut) {
    if (img.isNull()) {
        if (inkRatioOut)
            *inkRatioOut = 0.0;
        return true;
    }

    QImage work = img;
    const int maxDim = qMax(work.width(), work.height());
    if (maxDim > 500)
        work = work.scaled(500, 500, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    if (work.format() != QImage::Format_Grayscale8)
        work = work.convertToFormat(QImage::Format_Grayscale8);

    const int w = work.width();
    const int h = work.height();
    const int mx = qMax(1, static_cast<int>(std::lround(w * 0.08)));
    const int my = qMax(1, static_cast<int>(std::lround(h * 0.08)));
    const int cw = w - 2 * mx;
    const int ch = h - 2 * my;
    if (cw < 10 || ch < 10) {
        if (inkRatioOut)
            *inkRatioOut = 0.0;
        return true;
    }

    std::array<int, 256> hist{};
    const int totalPixels = cw * ch;
    for (int y = my; y < my + ch; ++y) {
        const uint8_t *line = work.constScanLine(y);
        for (int x = mx; x < mx + cw; ++x)
            ++hist[line[x]];
    }

    const int bg = percentileFromHist(hist, totalPixels, 0.80);
    const int inkThr = bg - 38;
    if (inkThr <= 0) {
        if (inkRatioOut)
            *inkRatioOut = 0.0;
        return true;
    }

    constexpr int kCols = 10;
    constexpr int kRows = 12;
    std::array<int, kCols * kRows> blockInk{};
    std::array<int, kCols * kRows> blockTotal{};
    int totalInk = 0;

    for (int y = my; y < my + ch; ++y) {
        const uint8_t *line = work.constScanLine(y);
        const int br = qBound(0, ((y - my) * kRows) / ch, kRows - 1);
        for (int x = mx; x < mx + cw; ++x) {
            const int bc = qBound(0, ((x - mx) * kCols) / cw, kCols - 1);
            const int idx = br * kCols + bc;
            ++blockTotal[idx];
            if (line[x] < inkThr) {
                ++totalInk;
                ++blockInk[idx];
            }
        }
    }

    const double overallRatio = static_cast<double>(totalInk) / qMax(1, totalPixels);
    double maxBlockRatio = 0.0;
    for (size_t i = 0; i < blockInk.size(); ++i) {
        if (blockTotal[i] > 0)
            maxBlockRatio = qMax(maxBlockRatio, static_cast<double>(blockInk[i]) / blockTotal[i]);
    }

    if (inkRatioOut)
        *inkRatioOut = overallRatio;

    return overallRatio < 0.0025 && maxBlockRatio < 0.025;
}

PageAnalysisResult PageEnhancer::analyzePageFile(const QString &imagePath, int coarseRotation,
                                                 bool checkSkew, bool checkBlank) {
    PageAnalysisResult res;
    if (imagePath.isEmpty() || (!checkSkew && !checkBlank))
        return res;

    QImageReader reader(imagePath);
    reader.setAutoTransform(true);
    const QSize nat = reader.size();
    if (nat.isValid() && (nat.width() > 1000 || nat.height() > 1000))
        reader.setScaledSize(nat.scaled(1000, 1000, Qt::KeepAspectRatio));

    const QImage img = reader.read();
    if (img.isNull())
        return res;

    if (checkBlank)
        res.isBlank = isBlankImage(img, &res.inkRatio);
    if (checkSkew && !res.isBlank)
        res.skewAngle = detectSkewAngle(img, coarseRotation);

    return res;
}
