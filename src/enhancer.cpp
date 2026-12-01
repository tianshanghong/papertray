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
constexpr double kMinCropSpan = 0.03;

inline int pixelLuma(QRgb px) {
    return (qRed(px) * 77 + qGreen(px) * 150 + qBlue(px) * 29) >> 8;
}

int medianInt(std::vector<int> &values) {
    if (values.empty())
        return 0;
    const size_t mid = values.size() / 2;
    std::nth_element(values.begin(), values.begin() + mid, values.end());
    return values[mid];
}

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

struct SegmentedSheet {
    bool valid = false;
    bool fromDarkBed = false;
    bool isSolid = false;
    int w = 0;
    int h = 0;
    int edgeSkip = 0;
    double pxPerMm = 3.0;
    int minX = 0;
    int maxX = -1;
    int minY = 0;
    int maxY = -1;
    std::vector<uint8_t> mask;
};

QColor medianRawBorderColor(const QImage &img) {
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
    return QColor(medianInt(rs), medianInt(gs), medianInt(bs));
}

QColor detectBorderPaperColor(const QImage &img) {
    const QColor raw = medianRawBorderColor(img);
    const int lum = (raw.red() * 77 + raw.green() * 150 + raw.blue() * 29) >> 8;
    return (lum < 180) ? QColor(Qt::white) : raw;
}

QImage rotateWithFillColor(const QImage &img, double angle, const QColor &fillColor) {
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

void refineSolidSheetBounds(const std::vector<uint8_t> &mask, int w, int h, int edgeSkip,
                            int *minX, int *maxX, int *minY, int *maxY) {
    if (*maxX <= *minX || *maxY <= *minY)
        return;
    const int tightW = *maxX - *minX + 1;
    const int tightH = *maxY - *minY + 1;
    if (tightW < 16 || tightH < 16)
        return;

    const int minRowPixels = qMax(4, tightW / 2);
    const int minColPixels = qMax(4, tightH / 2);

    int newMinY = *maxY + 1;
    int newMaxY = *minY - 1;
    for (int y = *minY; y <= *maxY; ++y) {
        int count = 0;
        const size_t rowOff = static_cast<size_t>(y) * static_cast<size_t>(w);
        for (int x = *minX; x <= *maxX; ++x)
            count += mask[rowOff + static_cast<size_t>(x)];
        if (count >= minRowPixels) {
            newMinY = qMin(newMinY, y);
            newMaxY = qMax(newMaxY, y);
        }
    }

    int newMinX = *maxX + 1;
    int newMaxX = *minX - 1;
    for (int x = *minX; x <= *maxX; ++x) {
        int count = 0;
        for (int y = *minY; y <= *maxY; ++y)
            count += mask[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)];
        if (count >= minColPixels) {
            newMinX = qMin(newMinX, x);
            newMaxX = qMax(newMaxX, x);
        }
    }

    if (newMaxX - newMinX >= 12 && newMaxY - newMinY >= 12) {
        if (*minX > edgeSkip + 2)
            *minX = newMinX;
        if (*minY > edgeSkip + 2)
            *minY = newMinY;
        if (*maxX < w - edgeSkip - 3)
            *maxX = newMaxX;
        if (*maxY < h - edgeSkip - 3)
            *maxY = newMaxY;
    }
}

SegmentedSheet segmentDarkBed(const QImage &rgb, int brightLum, double pxPerMm,
                              const std::vector<int> &perimR, const std::vector<int> &perimG,
                              const std::vector<int> &perimB, const std::vector<int> &perimLum) {
    SegmentedSheet res;
    if (perimLum.empty() || brightLum < 145)
        return res;

    std::vector<int> sortedLum = perimLum;
    const size_t p15Idx = qBound<size_t>(0, (sortedLum.size() * 15) / 100, sortedLum.size() - 1);
    std::nth_element(sortedLum.begin(), sortedLum.begin() + p15Idx, sortedLum.end());
    const int darkBorderLum = sortedLum[p15Idx];
    if (darkBorderLum >= 145 || (brightLum - darkBorderLum) < 42)
        return res;

    std::vector<int> dbRs, dbGs, dbBs;
    dbRs.reserve(perimLum.size());
    dbGs.reserve(perimLum.size());
    dbBs.reserve(perimLum.size());
    const int darkLimit = darkBorderLum + 28;
    for (size_t i = 0; i < perimLum.size(); ++i) {
        if (perimLum[i] <= darkLimit) {
            dbRs.push_back(perimR[i]);
            dbGs.push_back(perimG[i]);
            dbBs.push_back(perimB[i]);
        }
    }

    const double darkFrac = static_cast<double>(dbRs.size()) / static_cast<double>(perimLum.size());
    if (darkFrac < 0.42 || dbRs.empty())
        return res;

    const int dbR = medianInt(dbRs);
    const int dbG = medianInt(dbGs);
    const int dbB = medianInt(dbBs);
    const int borderChroma = qMax(dbR, qMax(dbG, dbB)) - qMin(dbR, qMin(dbG, dbB));
    if (borderChroma > 40)
        return res;

    const int fgLumThr = darkBorderLum + qMax(26, static_cast<int>((brightLum - darkBorderLum) * 0.40));

    const int w = rgb.width();
    const int h = rgb.height();
    int edgeSkip = qMax(3, static_cast<int>(std::lround(pxPerMm * 2.0)));
    if (edgeSkip >= qMin(w, h) / 6)
        edgeSkip = 0;

    std::vector<uint8_t> fgMask(static_cast<size_t>(w) * static_cast<size_t>(h), 0);
    std::vector<int> rowFg(static_cast<size_t>(h), 0);
    std::vector<int> colFg(static_cast<size_t>(w), 0);

    for (int y = edgeSkip; y < h - edgeSkip; ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(rgb.constScanLine(y));
        for (int x = edgeSkip; x < w - edgeSkip; ++x) {
            const QRgb px = line[x];
            const int r = qRed(px);
            const int g = qGreen(px);
            const int b = qBlue(px);
            const int lum = (r * 77 + g * 150 + b * 29) >> 8;
            const int chromaDiff = std::abs(r - dbR) + std::abs(g - dbG) + std::abs(b - dbB);
            if (lum > fgLumThr || chromaDiff > 55) {
                fgMask[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)] = 1;
                ++rowFg[static_cast<size_t>(y)];
                ++colFg[static_cast<size_t>(x)];
            }
        }
    }

    const int minRowFg = qMax(6, static_cast<int>(w * 0.03));
    const int minColFg = qMax(6, static_cast<int>(h * 0.03));

    auto findFilteredSpan = [](const std::vector<int> &counts, int threshold, int *firstOut, int *lastOut) {
        const int n = static_cast<int>(counts.size());
        int first = -1;
        int last = -1;
        for (int i = 0; i < n; ++i) {
            int activeNeighbors = 0;
            for (int k = qMax(0, i - 1); k <= qMin(n - 1, i + 1); ++k) {
                if (counts[static_cast<size_t>(k)] >= threshold)
                    ++activeNeighbors;
            }
            if (activeNeighbors >= 2 && counts[static_cast<size_t>(i)] >= threshold) {
                if (first < 0)
                    first = i;
                last = i;
            }
        }
        *firstOut = first;
        *lastOut = last;
        return first >= 0 && last >= first;
    };

    int y0 = -1, y1 = -1, x0 = -1, x1 = -1;
    if (!findFilteredSpan(rowFg, minRowFg, &y0, &y1) ||
        !findFilteredSpan(colFg, minColFg, &x0, &x1)) {
        return res;
    }

    const int tightW = x1 - x0 + 1;
    const int tightH = y1 - y0 + 1;
    long long insideFg = 0;
    for (int y = y0; y <= y1; ++y) {
        const size_t rowOffset = static_cast<size_t>(y) * static_cast<size_t>(w);
        for (int x = x0; x <= x1; ++x)
            insideFg += fgMask[rowOffset + static_cast<size_t>(x)];
    }
    const double fillDensity = static_cast<double>(insideFg) / qMax(1.0, static_cast<double>(tightW) * tightH);
    if (fillDensity < 0.55)
        return res;

    refineSolidSheetBounds(fgMask, w, h, edgeSkip, &x0, &x1, &y0, &y1);

    res.valid = true;
    res.fromDarkBed = true;
    res.isSolid = true;
    res.w = w;
    res.h = h;
    res.edgeSkip = edgeSkip;
    res.pxPerMm = pxPerMm;
    res.minX = x0;
    res.maxX = x1;
    res.minY = y0;
    res.maxY = y1;
    res.mask.swap(fgMask);
    return res;
}

SegmentedSheet segmentWhiteBed(const QImage &rgb, int bgLum, double pxPerMm,
                               const std::vector<int> &perimR, const std::vector<int> &perimG,
                               const std::vector<int> &perimB, const std::vector<int> &perimLum) {
    SegmentedSheet res;
    if (bgLum < 160)
        return res;

    std::vector<int> bgRs, bgGs, bgBs;
    bgRs.reserve(perimLum.size());
    bgGs.reserve(perimLum.size());
    bgBs.reserve(perimLum.size());
    const int brightCut = qMax(180, bgLum - 25);
    for (size_t i = 0; i < perimLum.size(); ++i) {
        if (perimLum[i] >= brightCut) {
            bgRs.push_back(perimR[i]);
            bgGs.push_back(perimG[i]);
            bgBs.push_back(perimB[i]);
        }
    }

    const int bgR = bgRs.empty() ? bgLum : medianInt(bgRs);
    const int bgG = bgGs.empty() ? bgLum : medianInt(bgGs);
    const int bgB = bgBs.empty() ? bgLum : medianInt(bgBs);

    const int w = rgb.width();
    const int h = rgb.height();
    int edgeSkip = qMax(4, static_cast<int>(std::lround(pxPerMm * 3.0)));
    if (edgeSkip >= qMin(w, h) / 6)
        edgeSkip = 0;

    const int stride = w + 1;
    std::vector<uint8_t> mask(static_cast<size_t>(w) * static_cast<size_t>(h), 0);
    std::vector<int> pref(static_cast<size_t>(stride) * static_cast<size_t>(h + 1), 0);

    for (int y = 0; y < h; ++y) {
        const QRgb *line = reinterpret_cast<const QRgb *>(rgb.constScanLine(y));
        int rowSum = 0;
        for (int x = 0; x < w; ++x) {
            uint8_t marked = 0;
            if (x >= edgeSkip && x < w - edgeSkip && y >= edgeSkip && y < h - edgeSkip) {
                const QRgb px = line[x];
                const int r = qRed(px);
                const int g = qGreen(px);
                const int b = qBlue(px);
                const int lum = (r * 77 + g * 150 + b * 29) >> 8;
                const int chromaDiff = std::abs(r - bgR) + std::abs(g - bgG) + std::abs(b - bgB);
                if (lum < bgLum - 26 || chromaDiff > 36)
                    marked = 1;
            }
            mask[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)] = marked;
            rowSum += marked;
            pref[static_cast<size_t>(y + 1) * stride + static_cast<size_t>(x + 1)] =
                pref[static_cast<size_t>(y) * stride + static_cast<size_t>(x + 1)] + rowSum;
        }
    }

    std::vector<uint8_t> cleanMask(static_cast<size_t>(w) * static_cast<size_t>(h), 0);
    std::vector<int> rowCount(static_cast<size_t>(h), 0);
    std::vector<int> colCount(static_cast<size_t>(w), 0);

    for (int y = edgeSkip; y < h - edgeSkip; ++y) {
        const int ry0 = qMax(0, y - 2);
        const int ry1 = qMin(h - 1, y + 2);
        const size_t rowOff = static_cast<size_t>(y) * static_cast<size_t>(w);
        for (int x = edgeSkip; x < w - edgeSkip; ++x) {
            if (!mask[rowOff + static_cast<size_t>(x)])
                continue;
            const int rx0 = qMax(0, x - 2);
            const int rx1 = qMin(w - 1, x + 2);
            const int sum = pref[static_cast<size_t>(ry1 + 1) * stride + static_cast<size_t>(rx1 + 1)] -
                            pref[static_cast<size_t>(ry0) * stride + static_cast<size_t>(rx1 + 1)] -
                            pref[static_cast<size_t>(ry1 + 1) * stride + static_cast<size_t>(rx0)] +
                            pref[static_cast<size_t>(ry0) * stride + static_cast<size_t>(rx0)];
            if (sum >= 4) {
                cleanMask[rowOff + static_cast<size_t>(x)] = 1;
                ++rowCount[static_cast<size_t>(y)];
                ++colCount[static_cast<size_t>(x)];
            }
        }
    }

    const int maxRow = *std::max_element(rowCount.cbegin(), rowCount.cend());
    const int maxCol = *std::max_element(colCount.cbegin(), colCount.cend());
    const int minRowSupport = qMax(5, static_cast<int>(w * 0.008));
    const int minColSupport = qMax(5, static_cast<int>(h * 0.008));
    const int effRowSupport = qMax(minRowSupport, qMin(18, maxRow / 20));
    const int effColSupport = qMax(minColSupport, qMin(18, maxCol / 20));

    int minX = w, minY = h, maxX = -1, maxY = -1;
    for (int y = edgeSkip; y < h - edgeSkip; ++y) {
        if (rowCount[static_cast<size_t>(y)] >= effRowSupport) {
            minY = qMin(minY, y);
            maxY = qMax(maxY, y);
        }
    }
    for (int x = edgeSkip; x < w - edgeSkip; ++x) {
        if (colCount[static_cast<size_t>(x)] >= effColSupport) {
            minX = qMin(minX, x);
            maxX = qMax(maxX, x);
        }
    }

    if (maxX < minX || maxY < minY)
        return res;

    long long insideClean = 0;
    for (int y = minY; y <= maxY; ++y) {
        const size_t rowOff = static_cast<size_t>(y) * static_cast<size_t>(w);
        for (int x = minX; x <= maxX; ++x)
            insideClean += cleanMask[rowOff + static_cast<size_t>(x)];
    }
    const double fillDensity = static_cast<double>(insideClean) /
                               qMax(1.0, static_cast<double>(maxX - minX + 1) * (maxY - minY + 1));

    const bool solid = fillDensity >= 0.45;
    if (solid)
        refineSolidSheetBounds(cleanMask, w, h, edgeSkip, &minX, &maxX, &minY, &maxY);

    res.valid = true;
    res.fromDarkBed = false;
    res.isSolid = solid;
    res.w = w;
    res.h = h;
    res.edgeSkip = edgeSkip;
    res.pxPerMm = pxPerMm;
    res.minX = minX;
    res.maxX = maxX;
    res.minY = minY;
    res.maxY = maxY;
    res.mask.swap(cleanMask);
    return res;
}

SegmentedSheet segmentSheetForCrop(const QImage &img, int coarseRotation,
                                     double fineAngleDeg, int dpi) {
    SegmentedSheet empty;
    if (img.isNull())
        return empty;

    QImage work = applyCoarseRotation(img, coarseRotation);
    const int rotW = qMax(1, work.width());
    const int maxDim = qMax(work.width(), work.height());
    if (maxDim > 800)
        work = work.scaled(800, 800, Qt::KeepAspectRatio, Qt::SmoothTransformation);

    const double scale = static_cast<double>(work.width()) / static_cast<double>(rotW);
    const int effDpi = dpi > 0 ? dpi : 300;
    const double pxPerMm = (static_cast<double>(effDpi) / 25.4) * scale;

    const double clampedAngle = PageEnhancer::clampFineAngle(fineAngleDeg);
    if (std::abs(clampedAngle) >= 0.05)
        work = rotateWithFillColor(work, clampedAngle, medianRawBorderColor(work));

    if (work.format() != QImage::Format_RGB32 && work.format() != QImage::Format_ARGB32)
        work = work.convertToFormat(QImage::Format_RGB32);

    const int w = work.width();
    const int h = work.height();
    if (w < 24 || h < 24)
        return empty;

    std::array<int, 256> histY{};
    int totalSampled = 0;
    const int step = qMax(1, qMin(w, h) / 250);
    for (int y = 0; y < h; y += step) {
        const QRgb *line = reinterpret_cast<const QRgb *>(work.constScanLine(y));
        for (int x = 0; x < w; x += step) {
            ++histY[pixelLuma(line[x])];
            ++totalSampled;
        }
    }
    if (totalSampled == 0)
        return empty;

    const int brightLum = percentileFromHist(histY, totalSampled, 0.98);
    const int bgLum = percentileFromHist(histY, totalSampled, 0.80);

    std::vector<int> perimR, perimG, perimB, perimLum;
    perimR.reserve(512);
    perimG.reserve(512);
    perimB.reserve(512);
    perimLum.reserve(512);

    auto samplePerim = [&](int x, int y) {
        const QRgb px = work.pixel(x, y);
        const int r = qRed(px);
        const int g = qGreen(px);
        const int b = qBlue(px);
        perimR.push_back(r);
        perimG.push_back(g);
        perimB.push_back(b);
        perimLum.push_back((r * 77 + g * 150 + b * 29) >> 8);
    };

    for (double frac : {0.015, 0.030}) {
        const int insetX = qBound(0, static_cast<int>(std::lround(w * frac)), qMax(0, w / 2 - 1));
        const int insetY = qBound(0, static_cast<int>(std::lround(h * frac)), qMax(0, h / 2 - 1));
        const int maxX = qMax(insetX, w - 1 - insetX);
        const int maxY = qMax(insetY, h - 1 - insetY);
        const int stepX = qMax(1, (maxX - insetX) / 64);
        const int stepY = qMax(1, (maxY - insetY) / 64);

        for (int x = insetX; x <= maxX; x += stepX) {
            samplePerim(x, insetY);
            samplePerim(x, maxY);
        }
        for (int y = insetY; y <= maxY; y += stepY) {
            samplePerim(insetX, y);
            samplePerim(maxX, y);
        }
    }

    SegmentedSheet dark = segmentDarkBed(work, brightLum, pxPerMm, perimR, perimG, perimB, perimLum);
    if (dark.valid)
        return dark;

    return segmentWhiteBed(work, bgLum, pxPerMm, perimR, perimG, perimB, perimLum);
}

bool fitEdgeLine(const std::vector<QPointF> &pts, bool isHorizontal, int expectedSpan,
                 double *angleOut, int *spanOut) {
    if (pts.size() < 12 || expectedSpan < 20)
        return false;

    auto fitPass = [&](const std::vector<QPointF> &in, double *slope, double *intercept) {
        double sumU = 0.0, sumV = 0.0;
        for (const QPointF &p : in) {
            sumU += isHorizontal ? p.x() : p.y();
            sumV += isHorizontal ? p.y() : p.x();
        }
        const double meanU = sumU / in.size();
        const double meanV = sumV / in.size();
        double num = 0.0, den = 0.0;
        for (const QPointF &p : in) {
            const double du = (isHorizontal ? p.x() : p.y()) - meanU;
            const double dv = (isHorizontal ? p.y() : p.x()) - meanV;
            num += du * dv;
            den += du * du;
        }
        if (den < 1e-6)
            return false;
        *slope = num / den;
        *intercept = meanV - (*slope) * meanU;
        return true;
    };

    double slope = 0.0, intercept = 0.0;
    if (!fitPass(pts, &slope, &intercept))
        return false;

    std::vector<QPointF> inliers;
    inliers.reserve(pts.size());
    for (const QPointF &p : pts) {
        const double u = isHorizontal ? p.x() : p.y();
        const double v = isHorizontal ? p.y() : p.x();
        if (std::abs(v - (slope * u + intercept)) <= 2.5)
            inliers.push_back(p);
    }

    if (static_cast<int>(inliers.size()) < qMax(10, static_cast<int>(expectedSpan * 0.65)))
        return false;
    if (!fitPass(inliers, &slope, &intercept))
        return false;

    double sqErr = 0.0;
    for (const QPointF &p : inliers) {
        const double u = isHorizontal ? p.x() : p.y();
        const double v = isHorizontal ? p.y() : p.x();
        const double d = v - (slope * u + intercept);
        sqErr += d * d;
    }
    const double rms = std::sqrt(sqErr / inliers.size());
    if (rms > 2.2)
        return false;

    const double angleDeg = isHorizontal
                                ? (-std::atan(slope) * 180.0 / kPi)
                                : (std::atan(slope) * 180.0 / kPi);
    if (std::abs(angleDeg) > 8.0)
        return false;

    *angleOut = angleDeg;
    *spanOut = static_cast<int>(inliers.size());
    return true;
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

QRectF PageEnhancer::normalizeCropRect(const QRectF &rect) {
    if (!rect.isValid() || rect.width() <= 0.0 || rect.height() <= 0.0)
        return {};

    double l = qBound(0.0, rect.left(), 1.0);
    double t = qBound(0.0, rect.top(), 1.0);
    double r = qBound(0.0, rect.right(), 1.0);
    double b = qBound(0.0, rect.bottom(), 1.0);
    if (r <= l || b <= t)
        return {};

    auto enforceMinSpan = [](double &a, double &z) {
        if (z - a >= kMinCropSpan)
            return;
        const double center = 0.5 * (a + z);
        a = center - 0.5 * kMinCropSpan;
        z = center + 0.5 * kMinCropSpan;
        if (a < 0.0) {
            z = qMin(1.0, z - a);
            a = 0.0;
        }
        if (z > 1.0) {
            a = qMax(0.0, a - (z - 1.0));
            z = 1.0;
        }
    };
    enforceMinSpan(l, r);
    enforceMinSpan(t, b);

    if ((r - l) < kMinCropSpan - 1e-6 || (b - t) < kMinCropSpan - 1e-6)
        return {};

    auto round4 = [](double v) { return std::round(v * 10000.0) / 10000.0; };
    l = round4(l);
    t = round4(t);
    r = round4(r);
    b = round4(b);
    if (r <= l || b <= t)
        return {};

    if (l <= 0.002 && t <= 0.002 && r >= 0.998 && b >= 0.998)
        return {};

    return QRectF(l, t, r - l, b - t);
}

bool PageEnhancer::hasCrop(const QRectF &rect) {
    return !normalizeCropRect(rect).isNull();
}

QRectF PageEnhancer::rotateCropRect(const QRectF &rect, int deltaDegrees) {
    const QRectF r = normalizeCropRect(rect);
    const int d = ((deltaDegrees % 360) + 360) % 360;
    if (r.isNull() || d == 0)
        return r;
    if (d == 90)
        return normalizeCropRect(QRectF(1.0 - r.bottom(), r.left(), r.height(), r.width()));
    if (d == 180)
        return normalizeCropRect(QRectF(1.0 - r.right(), 1.0 - r.bottom(), r.width(), r.height()));
    if (d == 270)
        return normalizeCropRect(QRectF(r.top(), 1.0 - r.right(), r.height(), r.width()));
    return r;
}

QString PageEnhancer::formatCropQuery(const QRectF &rect) {
    const QRectF r = normalizeCropRect(rect);
    if (r.isNull())
        return {};
    return QStringLiteral("%1,%2,%3,%4")
        .arg(r.x(), 0, 'f', 4)
        .arg(r.y(), 0, 'f', 4)
        .arg(r.width(), 0, 'f', 4)
        .arg(r.height(), 0, 'f', 4);
}

QRectF PageEnhancer::parseCropQuery(const QString &query) {
    const QString clean = query.trimmed();
    if (clean.isEmpty() || clean == QStringLiteral("none"))
        return {};
    const QStringList parts = clean.split(QLatin1Char(','));
    if (parts.size() != 4)
        return {};
    bool okX = false, okY = false, okW = false, okH = false;
    const double x = parts.at(0).toDouble(&okX);
    const double y = parts.at(1).toDouble(&okY);
    const double w = parts.at(2).toDouble(&okW);
    const double h = parts.at(3).toDouble(&okH);
    if (!okX || !okY || !okW || !okH)
        return {};
    return normalizeCropRect(QRectF(x, y, w, h));
}

QImage PageEnhancer::applyCrop(const QImage &img, const QRectF &cropRect) {
    const QRectF r = normalizeCropRect(cropRect);
    if (img.isNull() || r.isNull())
        return img;

    const int w = img.width();
    const int h = img.height();
    const int x1 = qBound(0, static_cast<int>(std::floor(r.left() * w)), qMax(0, w - 1));
    const int y1 = qBound(0, static_cast<int>(std::floor(r.top() * h)), qMax(0, h - 1));
    const int x2 = qBound(x1 + 1, static_cast<int>(std::ceil(r.right() * w)), w);
    const int y2 = qBound(y1 + 1, static_cast<int>(std::ceil(r.bottom() * h)), h);
    return img.copy(QRect(x1, y1, x2 - x1, y2 - y1));
}

QImage PageEnhancer::rotateFine(const QImage &img, double fineAngleDeg, bool forceWhiteFill) {
    if (img.isNull())
        return {};
    const double angle = clampFineAngle(fineAngleDeg);
    if (std::abs(angle) < 0.05)
        return img;

    const QColor fillColor = forceWhiteFill ? QColor(Qt::white) : detectBorderPaperColor(img);
    return rotateWithFillColor(img, angle, fillColor);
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
                                       double fineAngleDeg, const QString &enhanceMode,
                                       const QRectF &cropRect) {
    if (source.isNull())
        return {};

    QImage img = applyCoarseRotation(source, rotationDeg);
    const QString mode = normalizeEnhanceMode(enhanceMode);
    const QRectF normCrop = normalizeCropRect(cropRect);
    auto applyTone = [&](const QImage &in) -> QImage {
        if (mode == QStringLiteral("document"))
            return whitenDocument(in);
        if (mode == QStringLiteral("bw"))
            return crispBlackWhite(in);
        return in;
    };

    if (normCrop.isNull()) {
        img = applyTone(img);
        img = rotateFine(img, fineAngleDeg, mode != QStringLiteral("none"));
        return img;
    }

    img = rotateFine(img, fineAngleDeg, mode != QStringLiteral("none"));
    img = applyCrop(img, normCrop);
    img = applyTone(img);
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
        return detectPaperEdgeSkewAngle(img, coarseRotation, 300);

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
        return detectPaperEdgeSkewAngle(img, coarseRotation, 300);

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
            return detectPaperEdgeSkewAngle(img, coarseRotation, 300);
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
    if (std::abs(clamped) < 0.3 || bestScore <= zeroScore * 1.03 || bestScore <= meanCoarse * 1.12)
        return detectPaperEdgeSkewAngle(img, coarseRotation, 300);

    return clamped;
}

double PageEnhancer::detectPaperEdgeSkewAngle(const QImage &img, int coarseRotation, int dpi) {
    const SegmentedSheet sheet = segmentSheetForCrop(img, coarseRotation, 0.0, dpi);
    if (!sheet.valid || !sheet.isSolid)
        return 0.0;

    const int tightW = sheet.maxX - sheet.minX + 1;
    const int tightH = sheet.maxY - sheet.minY + 1;
    const double areaFrac = (static_cast<double>(tightW) * tightH) / qMax(1.0, static_cast<double>(sheet.w) * sheet.h);
    if (tightW < 60 || tightH < 60 || areaFrac > 0.94)
        return 0.0;

    const int xMid0 = sheet.minX + static_cast<int>(std::lround(tightW * 0.15));
    const int xMid1 = sheet.maxX - static_cast<int>(std::lround(tightW * 0.15));
    const int yMid0 = sheet.minY + static_cast<int>(std::lround(tightH * 0.15));
    const int yMid1 = sheet.maxY - static_cast<int>(std::lround(tightH * 0.15));

    const int ySearch0 = qMax(sheet.edgeSkip, sheet.minY - 6);
    const int ySearch1 = qMin(sheet.h - sheet.edgeSkip - 1, sheet.maxY + 6);
    const int xSearch0 = qMax(sheet.edgeSkip, sheet.minX - 6);
    const int xSearch1 = qMin(sheet.w - sheet.edgeSkip - 1, sheet.maxX + 6);

    struct EdgeEstimate {
        double angle = 0.0;
        int weight = 0;
    };
    std::vector<EdgeEstimate> estimates;

    // Top open edge
    if (sheet.minY > sheet.edgeSkip + 4 && xMid1 - xMid0 >= 24) {
        std::vector<QPointF> pts;
        pts.reserve(static_cast<size_t>(xMid1 - xMid0 + 1));
        for (int x = xMid0; x <= xMid1; ++x) {
            for (int y = ySearch0; y <= sheet.maxY; ++y) {
                if (sheet.mask[static_cast<size_t>(y) * static_cast<size_t>(sheet.w) + static_cast<size_t>(x)]) {
                    pts.emplace_back(x, y);
                    break;
                }
            }
        }
        double a = 0.0;
        int wgt = 0;
        if (fitEdgeLine(pts, true, xMid1 - xMid0 + 1, &a, &wgt))
            estimates.push_back({a, wgt});
    }

    // Bottom open edge
    if (sheet.maxY < sheet.h - sheet.edgeSkip - 4 && xMid1 - xMid0 >= 24) {
        std::vector<QPointF> pts;
        pts.reserve(static_cast<size_t>(xMid1 - xMid0 + 1));
        for (int x = xMid0; x <= xMid1; ++x) {
            for (int y = ySearch1; y >= sheet.minY; --y) {
                if (sheet.mask[static_cast<size_t>(y) * static_cast<size_t>(sheet.w) + static_cast<size_t>(x)]) {
                    pts.emplace_back(x, y);
                    break;
                }
            }
        }
        double a = 0.0;
        int wgt = 0;
        if (fitEdgeLine(pts, true, xMid1 - xMid0 + 1, &a, &wgt))
            estimates.push_back({a, wgt});
    }

    // Left open edge
    if (sheet.minX > sheet.edgeSkip + 4 && yMid1 - yMid0 >= 24) {
        std::vector<QPointF> pts;
        pts.reserve(static_cast<size_t>(yMid1 - yMid0 + 1));
        for (int y = yMid0; y <= yMid1; ++y) {
            const size_t rowOff = static_cast<size_t>(y) * static_cast<size_t>(sheet.w);
            for (int x = xSearch0; x <= sheet.maxX; ++x) {
                if (sheet.mask[rowOff + static_cast<size_t>(x)]) {
                    pts.emplace_back(x, y);
                    break;
                }
            }
        }
        double a = 0.0;
        int wgt = 0;
        if (fitEdgeLine(pts, false, yMid1 - yMid0 + 1, &a, &wgt))
            estimates.push_back({a, wgt});
    }

    // Right open edge
    if (sheet.maxX < sheet.w - sheet.edgeSkip - 4 && yMid1 - yMid0 >= 24) {
        std::vector<QPointF> pts;
        pts.reserve(static_cast<size_t>(yMid1 - yMid0 + 1));
        for (int y = yMid0; y <= yMid1; ++y) {
            const size_t rowOff = static_cast<size_t>(y) * static_cast<size_t>(sheet.w);
            for (int x = xSearch1; x >= sheet.minX; --x) {
                if (sheet.mask[rowOff + static_cast<size_t>(x)]) {
                    pts.emplace_back(x, y);
                    break;
                }
            }
        }
        double a = 0.0;
        int wgt = 0;
        if (fitEdgeLine(pts, false, yMid1 - yMid0 + 1, &a, &wgt))
            estimates.push_back({a, wgt});
    }

    if (estimates.empty())
        return 0.0;

    if (estimates.size() >= 2) {
        double minA = estimates.front().angle;
        double maxA = estimates.front().angle;
        for (const EdgeEstimate &e : estimates) {
            minA = qMin(minA, e.angle);
            maxA = qMax(maxA, e.angle);
        }
        if (maxA - minA > 1.8)
            return 0.0;
    }

    double sumWeighted = 0.0;
    int sumWeights = 0;
    for (const EdgeEstimate &e : estimates) {
        sumWeighted += e.angle * e.weight;
        sumWeights += e.weight;
    }
    if (sumWeights <= 0)
        return 0.0;

    const double clamped = clampFineAngle(sumWeighted / sumWeights);
    return (std::abs(clamped) < 0.2) ? 0.0 : clamped;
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

QRectF PageEnhancer::detectAutoCropRect(const QImage &img, int coarseRotation,
                                        double fineAngleDeg, int dpi) {
    const SegmentedSheet sheet = segmentSheetForCrop(img, coarseRotation, fineAngleDeg, dpi);
    if (!sheet.valid)
        return {};

    int px0 = 0, py0 = 0, px1 = sheet.w, py1 = sheet.h;
    if (sheet.isSolid) {
        const double insetMm = sheet.fromDarkBed ? 0.3 : 0.4;
        const int inset = qMax(1, static_cast<int>(std::lround(sheet.pxPerMm * insetMm)));
        px0 = (sheet.minX <= sheet.edgeSkip + 2) ? 0 : qMin(sheet.maxX, sheet.minX + inset);
        py0 = (sheet.minY <= sheet.edgeSkip + 2) ? 0 : qMin(sheet.maxY, sheet.minY + inset);
        px1 = (sheet.maxX >= sheet.w - sheet.edgeSkip - 3) ? sheet.w : qMax(px0 + 1, sheet.maxX + 1 - inset);
        py1 = (sheet.maxY >= sheet.h - sheet.edgeSkip - 3) ? sheet.h : qMax(py0 + 1, sheet.maxY + 1 - inset);
    } else {
        const int pad = qMax(8, static_cast<int>(std::lround(sheet.pxPerMm * 6.0)));
        px0 = (sheet.minX <= sheet.edgeSkip + 2) ? 0 : qMax(0, sheet.minX - pad);
        py0 = (sheet.minY <= sheet.edgeSkip + 2) ? 0 : qMax(0, sheet.minY - pad);
        px1 = (sheet.maxX >= sheet.w - sheet.edgeSkip - 3) ? sheet.w : qMin(sheet.w, sheet.maxX + 1 + pad);
        py1 = (sheet.maxY >= sheet.h - sheet.edgeSkip - 3) ? sheet.h : qMin(sheet.h, sheet.maxY + 1 + pad);
    }

    const double wFrac = static_cast<double>(px1 - px0) / sheet.w;
    const double hFrac = static_cast<double>(py1 - py0) / sheet.h;
    const double areaFrac = wFrac * hFrac;
    if (wFrac < 0.08 || hFrac < 0.08 || areaFrac < 0.03)
        return {};
    if (sheet.fromDarkBed) {
        if (areaFrac > 0.96)
            return {};
    } else {
        if (areaFrac > 0.78 || (wFrac >= 0.78 && hFrac >= 0.75))
            return {};
    }

    return normalizeCropRect(
        QRectF(static_cast<double>(px0) / sheet.w, static_cast<double>(py0) / sheet.h, wFrac, hFrac));
}

PageAnalysisResult PageEnhancer::analyzePageFile(const QString &imagePath, int coarseRotation,
                                                 bool checkSkew, bool checkBlank,
                                                 bool checkCrop, double existingFineAngle, int dpi) {
    PageAnalysisResult res;
    if (imagePath.isEmpty() || (!checkSkew && !checkBlank && !checkCrop))
        return res;

    QImageReader reader(imagePath);
    reader.setAutoTransform(true);
    const QSize nat = reader.size();
    if (nat.isValid() && (nat.width() > 1000 || nat.height() > 1000))
        reader.setScaledSize(nat.scaled(1000, 1000, Qt::KeepAspectRatio));

    const QImage img = reader.read();
    if (img.isNull())
        return res;

    const int effDpi = (nat.isValid() && nat.width() > 0)
                           ? qMax(24, static_cast<int>(std::lround((dpi > 0 ? dpi : 300) *
                                                                   static_cast<double>(img.width()) / nat.width())))
                           : (dpi > 0 ? dpi : 300);

    if (checkBlank)
        res.isBlank = isBlankImage(img, &res.inkRatio);
    if (checkSkew && !res.isBlank) {
        res.skewAngle = detectSkewAngle(img, coarseRotation);
        if (std::abs(res.skewAngle) < 0.05)
            res.skewAngle = detectPaperEdgeSkewAngle(img, coarseRotation, effDpi);
    }
    if (checkCrop && !res.isBlank) {
        if (!checkSkew && std::abs(existingFineAngle) < 0.05) {
            const double edgeAngle = detectPaperEdgeSkewAngle(img, coarseRotation, effDpi);
            if (std::abs(edgeAngle) >= 0.2)
                res.skewAngle = edgeAngle;
        }
        const double effAngle = (std::abs(existingFineAngle) >= 0.05 && !checkSkew)
                                    ? existingFineAngle
                                    : res.skewAngle;
        res.cropRect = detectAutoCropRect(img, coarseRotation, effAngle, effDpi);
    }

    return res;
}
