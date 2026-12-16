#include "enhancer.h"

#include <QColor>
#include <QDir>
#include <QImageReader>
#include <QPainter>
#include <QPointF>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTemporaryFile>
#include <QTransform>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <deque>
#include <vector>

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kMinCropSpan = 0.03;
constexpr double kMinRedactSpan = 0.005;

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
    QImage workRgb;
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
                              const std::vector<int> &perimB, const std::vector<int> &perimLum,
                              bool requireSolidDensity) {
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
    if (requireSolidDensity && fillDensity < 0.55)
        return res;

    if (fillDensity >= 0.55)
        refineSolidSheetBounds(fgMask, w, h, edgeSkip, &x0, &x1, &y0, &y1);

    res.valid = true;
    res.fromDarkBed = true;
    res.isSolid = (fillDensity >= 0.55);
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
                                     double fineAngleDeg, int dpi,
                                     bool requireSingleSolidDensity = true) {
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

    SegmentedSheet dark = segmentDarkBed(work, brightLum, pxPerMm, perimR, perimG, perimB, perimLum,
                                         requireSingleSolidDensity);
    if (dark.valid) {
        dark.workRgb = work;
        return dark;
    }

    SegmentedSheet white = segmentWhiteBed(work, bgLum, pxPerMm, perimR, perimG, perimB, perimLum);
    if (white.valid)
        white.workRgb = work;
    return white;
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

double estimateEdgeSkewForBox(const std::vector<uint8_t> &mask, int w, int h, int edgeSkip,
                              int minX, int maxX, int minY, int maxY) {
    const int tightW = maxX - minX + 1;
    const int tightH = maxY - minY + 1;
    if (tightW < 40 || tightH < 40)
        return 0.0;

    const int xMid0 = minX + static_cast<int>(std::lround(tightW * 0.15));
    const int xMid1 = maxX - static_cast<int>(std::lround(tightW * 0.15));
    const int yMid0 = minY + static_cast<int>(std::lround(tightH * 0.15));
    const int yMid1 = maxY - static_cast<int>(std::lround(tightH * 0.15));

    const int ySearch0 = qMax(edgeSkip, minY - 6);
    const int ySearch1 = qMin(h - edgeSkip - 1, maxY + 6);
    const int xSearch0 = qMax(edgeSkip, minX - 6);
    const int xSearch1 = qMin(w - edgeSkip - 1, maxX + 6);

    struct EdgeEstimate {
        double angle = 0.0;
        int weight = 0;
    };
    std::vector<EdgeEstimate> estimates;

    if (minY > edgeSkip + 4 && xMid1 - xMid0 >= 24) {
        std::vector<QPointF> pts;
        pts.reserve(static_cast<size_t>(xMid1 - xMid0 + 1));
        for (int x = xMid0; x <= xMid1; ++x) {
            for (int y = ySearch0; y <= maxY; ++y) {
                if (mask[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)]) {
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

    if (maxY < h - edgeSkip - 4 && xMid1 - xMid0 >= 24) {
        std::vector<QPointF> pts;
        pts.reserve(static_cast<size_t>(xMid1 - xMid0 + 1));
        for (int x = xMid0; x <= xMid1; ++x) {
            for (int y = ySearch1; y >= minY; --y) {
                if (mask[static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)]) {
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

    if (minX > edgeSkip + 4 && yMid1 - yMid0 >= 24) {
        std::vector<QPointF> pts;
        pts.reserve(static_cast<size_t>(yMid1 - yMid0 + 1));
        for (int y = yMid0; y <= yMid1; ++y) {
            const size_t rowOff = static_cast<size_t>(y) * static_cast<size_t>(w);
            for (int x = xSearch0; x <= maxX; ++x) {
                if (mask[rowOff + static_cast<size_t>(x)]) {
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

    if (maxX < w - edgeSkip - 4 && yMid1 - yMid0 >= 24) {
        std::vector<QPointF> pts;
        pts.reserve(static_cast<size_t>(yMid1 - yMid0 + 1));
        for (int y = yMid0; y <= yMid1; ++y) {
            const size_t rowOff = static_cast<size_t>(y) * static_cast<size_t>(w);
            for (int x = xSearch1; x >= minX; --x) {
                if (mask[rowOff + static_cast<size_t>(x)]) {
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

    const double clamped = PageEnhancer::clampFineAngle(sumWeighted / sumWeights);
    return (std::abs(clamped) < 0.2) ? 0.0 : clamped;
}

QImage ensureWritableRedactImage(const QImage &img) {
    if (img.isNull())
        return {};
    const QImage::Format fmt = img.format();
    if (fmt == QImage::Format_RGB32 || fmt == QImage::Format_ARGB32 || fmt == QImage::Format_ARGB32_Premultiplied)
        return img.copy();
    return img.convertToFormat(QImage::Format_RGB32);
}

QRectF rotateNormalizedRect(const QRectF &r, int deltaDegrees) {
    const int d = ((deltaDegrees % 360) + 360) % 360;
    if (d == 0)
        return r;
    if (d == 90)
        return QRectF(1.0 - r.bottom(), r.left(), r.height(), r.width());
    if (d == 180)
        return QRectF(1.0 - r.right(), 1.0 - r.bottom(), r.width(), r.height());
    if (d == 270)
        return QRectF(r.top(), 1.0 - r.right(), r.height(), r.width());
    return r;
}

QImage loadSpreadForDetection(const QString &imagePath, int baseRotation,
                              double fineAngle, const QRectF &cropRect,
                              double *scaleOut = nullptr) {
    if (scaleOut)
        *scaleOut = 1.0;
    if (imagePath.isEmpty())
        return {};
    QImageReader reader(imagePath);
    reader.setAutoTransform(true);
    const QSize nat = reader.size();
    if (nat.isValid() && (nat.width() > 1600 || nat.height() > 1600))
        reader.setScaledSize(nat.scaled(1600, 1600, Qt::KeepAspectRatio));
    const QImage raw = reader.read();
    if (raw.isNull())
        return {};
    if (scaleOut && nat.isValid() && qMax(nat.width(), nat.height()) > 0)
        *scaleOut = static_cast<double>(qMax(raw.width(), raw.height())) / qMax(nat.width(), nat.height());
    return PageEnhancer::applyEnhancements(raw, baseRotation, fineAngle,
                                           QStringLiteral("none"), cropRect, {});
}

bool detectOsdRotation(const QString &tesseractExe, const QImage &img, int *rotOut, double *confOut) {
    if (tesseractExe.isEmpty() || img.isNull())
        return false;

    QTemporaryFile tmp(QDir::tempPath() + QStringLiteral("/papertray_osd_XXXXXX.png"));
    if (!tmp.open())
        return false;
    const QString tmpPath = tmp.fileName();
    tmp.close();

    QImage toSave = img;
    if (qMax(toSave.width(), toSave.height()) > 1400)
        toSave = toSave.scaled(1400, 1400, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    if (!toSave.save(tmpPath, "PNG"))
        return false;

    QProcess proc;
    proc.start(tesseractExe, {tmpPath, QStringLiteral("stdout"), QStringLiteral("--psm"), QStringLiteral("0")});
    if (!proc.waitForFinished(2500)) {
        proc.kill();
        proc.waitForFinished(500);
        return false;
    }
    if (proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0)
        return false;

    const QString out = QString::fromUtf8(proc.readAllStandardOutput());
    const QRegularExpression rotRe(QStringLiteral(R"re(Rotate:\s*(\d+))re"));
    const QRegularExpression confRe(QStringLiteral(R"re(Orientation confidence:\s*([0-9]+(?:\.[0-9]+)?))re"));
    const auto rotMatch = rotRe.match(out);
    const auto confMatch = confRe.match(out);
    if (!rotMatch.hasMatch() || !confMatch.hasMatch())
        return false;

    const int rot = ((rotMatch.captured(1).toInt() % 360) + 360) % 360;
    const double conf = confMatch.captured(1).toDouble();
    if ((rot % 90) != 0 || conf < 1.5)
        return false;

    if (rotOut)
        *rotOut = rot;
    if (confOut)
        *confOut = conf;
    return true;
}

struct TextAxisMetrics {
    double horizEnergy = 0.0;
    double vertEnergy = 0.0;
    int horizBands = 0;
    int vertBands = 0;
};

void computeProfileHighPassStats(const std::vector<double> &prof, int radius,
                                 double *energyOut, int *bandsOut) {
    const int n = static_cast<int>(prof.size());
    if (n <= 0) {
        if (energyOut)
            *energyOut = 0.0;
        if (bandsOut)
            *bandsOut = 0;
        return;
    }

    std::vector<double> pref(static_cast<size_t>(n) + 1, 0.0);
    for (int i = 0; i < n; ++i)
        pref[static_cast<size_t>(i) + 1] = pref[static_cast<size_t>(i)] + prof[static_cast<size_t>(i)];

    double sumSq = 0.0;
    int bands = 0;
    int runLen = 0;
    for (int i = 0; i < n; ++i) {
        const int lo = qMax(0, i - radius);
        const int hi = qMin(n - 1, i + radius);
        const double mean = (pref[static_cast<size_t>(hi) + 1] - pref[static_cast<size_t>(lo)]) /
                            qMax(1, hi - lo + 1);
        const double diff = prof[static_cast<size_t>(i)] - mean;
        sumSq += diff * diff;

        if (prof[static_cast<size_t>(i)] > 0.01 && diff > 0.012) {
            ++runLen;
            if (runLen == 2)
                ++bands;
        } else {
            runLen = 0;
        }
    }

    if (energyOut)
        *energyOut = sumSq / n;
    if (bandsOut)
        *bandsOut = bands;
}

TextAxisMetrics measureSpreadTextAxis(const QImage &img) {
    TextAxisMetrics out;
    if (img.isNull())
        return out;

    QImage work = img;
    const int maxDim = qMax(work.width(), work.height());
    if (maxDim > 600)
        work = work.scaled(600, 600, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    if (work.format() != QImage::Format_Grayscale8)
        work = work.convertToFormat(QImage::Format_Grayscale8);

    const int w = work.width();
    const int h = work.height();
    const int mx = qMax(2, w / 20);
    const int my = qMax(2, h / 20);
    const int cw = w - 2 * mx;
    const int ch = h - 2 * my;
    if (cw < 40 || ch < 40)
        return out;

    std::array<int, 256> hist{};
    const int totalPixels = cw * ch;
    for (int y = my; y < my + ch; ++y) {
        const uint8_t *line = work.constScanLine(y);
        for (int x = mx; x < mx + cw; ++x)
            ++hist[line[x]];
    }

    const int bg = percentileFromHist(hist, totalPixels, 0.85);
    const int p5 = percentileFromHist(hist, totalPixels, 0.05);
    if (bg < 130 || (bg - p5) < 24)
        return out;

    const int thr = bg - qMax(24, static_cast<int>((bg - p5) * 0.35));
    std::vector<int> rowInk(static_cast<size_t>(ch), 0);
    std::vector<int> colInk(static_cast<size_t>(cw), 0);
    int totalInk = 0;

    for (int y = 0; y < ch; ++y) {
        const uint8_t *line = work.constScanLine(my + y);
        int rCount = 0;
        for (int x = 0; x < cw; ++x) {
            if (line[mx + x] < thr) {
                ++rCount;
                ++colInk[static_cast<size_t>(x)];
            }
        }
        rowInk[static_cast<size_t>(y)] = rCount;
        totalInk += rCount;
    }

    const double inkRatio = static_cast<double>(totalInk) / qMax(1, totalPixels);
    if (inkRatio < 0.003 || inkRatio > 0.65)
        return out;

    std::vector<double> rProf(static_cast<size_t>(ch), 0.0);
    std::vector<double> cProf(static_cast<size_t>(cw), 0.0);
    for (int y = 0; y < ch; ++y) {
        const double v = static_cast<double>(rowInk[static_cast<size_t>(y)]) / cw;
        rProf[static_cast<size_t>(y)] = (v > 0.72) ? 0.0 : v;
    }
    for (int x = 0; x < cw; ++x) {
        const double v = static_cast<double>(colInk[static_cast<size_t>(x)]) / ch;
        cProf[static_cast<size_t>(x)] = (v > 0.72) ? 0.0 : v;
    }

    const int radius = qBound(18, qMin(cw, ch) / 14, 34);
    computeProfileHighPassStats(rProf, radius, &out.horizEnergy, &out.horizBands);
    computeProfileHighPassStats(cProf, radius, &out.vertEnergy, &out.vertBands);
    return out;
}

struct LoadedBookletSample {
    QImage img;
    bool isBack = false;
    int dpi = 300;
    bool isBlank = true;
    TextAxisMetrics axis;
};

QList<LoadedBookletSample> loadBookletSamples(const QList<BookletSampleSide> &specs, bool isBack) {
    QList<LoadedBookletSample> out;
    out.reserve(specs.size());
    for (const BookletSampleSide &s : specs) {
        if (s.imagePath.isEmpty())
            continue;
        double scale = 1.0;
        const QImage img = loadSpreadForDetection(s.imagePath, s.baseRotation, s.fineAngle, s.cropRect, &scale);
        if (img.isNull())
            continue;
        const bool blank = PageEnhancer::isBlankImage(img);
        const TextAxisMetrics axis = blank ? TextAxisMetrics{} : measureSpreadTextAxis(img);
        const int effDpi = qMax(24, static_cast<int>(std::lround((s.dpi > 0 ? s.dpi : 300) * scale)));
        out.append(LoadedBookletSample{img, isBack, effDpi, blank, axis});
    }
    return out;
}

QRectF detectBookletOuterCropFromLoaded(const QList<LoadedBookletSample> &loadedFronts,
                                        const QList<LoadedBookletSample> &loadedBacks,
                                        int frontRotation, int backRotation) {
    auto mirrorX = [](const QRectF &r) {
        return QRectF(1.0 - r.right(), r.top(), r.width(), r.height());
    };
    const bool mirrorBack = PageEnhancer::shouldMirrorBookletBackCrop(frontRotation, backRotation);

    QList<LoadedBookletSample> allSamples = loadedFronts;
    allSamples.append(loadedBacks);

    bool hasBedCrop = false;
    double bedL = 1.0, bedT = 1.0, bedR = 0.0, bedB = 0.0;

    bool hasInkBox = false;
    double inkL = 1.0, inkT = 1.0, inkR = 0.0, inkB = 0.0;
    double refPadX = 0.04;
    double refPadY = 0.04;

    for (const LoadedBookletSample &s : allSamples) {
        if (s.isBlank)
            continue;
        const int extraRot = s.isBack ? backRotation : frontRotation;
        const QImage upright = applyCoarseRotation(s.img, extraRot);
        if (upright.isNull() || upright.width() < 32 || upright.height() < 32)
            continue;

        const QRectF bedCrop = PageEnhancer::normalizeCropRect(
            PageEnhancer::detectAutoCropRect(upright, 0, 0.0, s.dpi));
        if (!bedCrop.isNull()) {
            const QRectF aligned = (s.isBack && mirrorBack) ? mirrorX(bedCrop) : bedCrop;
            bedL = qMin(bedL, aligned.left());
            bedT = qMin(bedT, aligned.top());
            bedR = qMax(bedR, aligned.right());
            bedB = qMax(bedB, aligned.bottom());
            hasBedCrop = true;
            continue;
        }

        QImage work = upright;
        const int maxDim = qMax(work.width(), work.height());
        if (maxDim > 600)
            work = work.scaled(600, 600, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        if (work.format() != QImage::Format_Grayscale8)
            work = work.convertToFormat(QImage::Format_Grayscale8);

        const int w = work.width();
        const int h = work.height();
        std::array<int, 256> hist{};
        for (int y = 0; y < h; ++y) {
            const uint8_t *line = work.constScanLine(y);
            for (int x = 0; x < w; ++x)
                ++hist[line[x]];
        }
        const int bg = percentileFromHist(hist, w * h, 0.85);
        const int thr = qMax(0, bg - 28);
        if (bg < 150)
            continue;

        int minY = h, maxY = -1, minX = w, maxX = -1;
        std::vector<int> colCounts(static_cast<size_t>(w), 0);
        for (int y = 0; y < h; ++y) {
            const uint8_t *line = work.constScanLine(y);
            int rowInk = 0;
            for (int x = 0; x < w; ++x) {
                if (line[x] < thr) {
                    ++rowInk;
                    ++colCounts[static_cast<size_t>(x)];
                }
            }
            if (rowInk >= 2) {
                minY = qMin(minY, y);
                maxY = qMax(maxY, y);
            }
        }
        for (int x = 0; x < w; ++x) {
            if (colCounts[static_cast<size_t>(x)] >= 2) {
                minX = qMin(minX, x);
                maxX = qMax(maxX, x);
            }
        }

        if (maxX > minX && maxY > minY) {
            QRectF box(static_cast<double>(minX) / w,
                       static_cast<double>(minY) / h,
                       static_cast<double>(maxX - minX + 1) / w,
                       static_cast<double>(maxY - minY + 1) / h);
            if (s.isBack && mirrorBack)
                box = mirrorX(box);
            inkL = qMin(inkL, box.left());
            inkT = qMin(inkT, box.top());
            inkR = qMax(inkR, box.right());
            inkB = qMax(inkB, box.bottom());

            const double scale = static_cast<double>(work.width()) / upright.width();
            const double effDpi = qMax(24.0, s.dpi * scale);
            refPadX = qBound(0.015, (15.0 * effDpi / 25.4) / w, 0.12);
            refPadY = qBound(0.015, (15.0 * effDpi / 25.4) / h, 0.12);
            hasInkBox = true;
        }
    }

    if (hasBedCrop && bedR > bedL && bedB > bedT) {
        if (hasInkBox && inkR > inkL && inkB > inkT) {
            bedL = qMin(bedL, qMax(0.0, inkL - refPadX));
            bedT = qMin(bedT, qMax(0.0, inkT - refPadY));
            bedR = qMax(bedR, qMin(1.0, inkR + refPadX));
            bedB = qMax(bedB, qMin(1.0, inkB + refPadY));
        }
        const double l = qMax(0.0, bedL - 0.004);
        const double t = qMax(0.0, bedT - 0.004);
        const double r = qMin(1.0, bedR + 0.004);
        const double b = qMin(1.0, bedB + 0.004);
        const QRectF cand = PageEnhancer::normalizeCropRect(QRectF(l, t, r - l, b - t));
        if (!cand.isNull() && (cand.width() * cand.height()) < 0.94)
            return cand;
    }

    if (hasInkBox && inkR > inkL && inkB > inkT) {
        const double pL = qMax(0.0, inkL - refPadX);
        const double pR = qMin(1.0, inkR + refPadX);
        const double pT = qMax(0.0, inkT - refPadY);
        const double pB = qMin(1.0, inkB + refPadY);

        const double symMarginX = qMax(0.0, qMin(pL, 1.0 - pR));
        const double symW = 1.0 - 2.0 * symMarginX;
        double finalL = 0.0;
        double finalW = 1.0;
        if (symW <= 0.82 && symW >= 0.35) {
            finalL = symMarginX;
            finalW = symW;
        }

        double finalT = 0.0;
        double finalH = 1.0;
        const double spanH = pB - pT;
        if (spanH <= 0.82 && spanH >= 0.35) {
            finalT = pT;
            finalH = spanH;
        }

        if (finalW < 0.995 || finalH < 0.995)
            return PageEnhancer::normalizeCropRect(QRectF(finalL, finalT, finalW, finalH));
    }

    return {};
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

QList<CropSizePreset> PageEnhancer::standardCropPresets() {
    static const QList<CropSizePreset> presets = {
        {QStringLiteral("id1"), QStringLiteral("cards"), QStringLiteral("ID / Driver's License / Bank & Medical Card"),
         QStringLiteral("ISO/IEC 7810 ID-1"), 85.6, 54.0},
        {QStringLiteral("id2"), QStringLiteral("cards"), QStringLiteral("ID-2 Card / Visa"),
         QStringLiteral("ISO/IEC 7810 ID-2"), 105.0, 74.0},
        {QStringLiteral("biz_us"), QStringLiteral("cards"), QStringLiteral("Business Card (US)"),
         QStringLiteral("3.5×2 in"), 88.9, 50.8},
        {QStringLiteral("biz_iso"), QStringLiteral("cards"), QStringLiteral("Business Card (EU / ISO)"),
         QStringLiteral("EU 85×55 mm"), 85.0, 55.0},
        {QStringLiteral("biz_cn"), QStringLiteral("cards"), QStringLiteral("Business Card (CN / JP)"),
         QStringLiteral("90×54 mm"), 90.0, 54.0},

        {QStringLiteral("passport_page"), QStringLiteral("passports"), QStringLiteral("Passport (Single Page)"),
         QStringLiteral("ICAO 9303 TD3"), 125.0, 88.0},
        {QStringLiteral("passport_spread"), QStringLiteral("passports"), QStringLiteral("Passport (2-Page Spread)"),
         QStringLiteral("ICAO 9303 TD3 ×2"), 125.0, 176.0},

        {QStringLiteral("check_personal"), QStringLiteral("checks"), QStringLiteral("Personal Check (US)"),
         QStringLiteral("ANSI X9.100"), 152.4, 69.9},
        {QStringLiteral("check_business"), QStringLiteral("checks"), QStringLiteral("Business Check (US)"),
         QStringLiteral("ANSI X9.100"), 209.6, 88.9},
        {QStringLiteral("receipt_80"), QStringLiteral("checks"), QStringLiteral("Receipt (80 mm)"),
         QStringLiteral("POS 80 mm"), 80.0, 200.0},
        {QStringLiteral("receipt_58"), QStringLiteral("checks"), QStringLiteral("Receipt (58 mm)"),
         QStringLiteral("POS 58 mm"), 58.0, 150.0},

        {QStringLiteral("env10"), QStringLiteral("envelopes"), QStringLiteral("#10 Envelope (US)"),
         QStringLiteral("USPS #10 / 9.5×4.125 in"), 241.3, 104.8},
        {QStringLiteral("env9"), QStringLiteral("envelopes"), QStringLiteral("#9 Envelope (US)"),
         QStringLiteral("USPS #9 / 8.875×3.875 in"), 225.4, 98.4},
        {QStringLiteral("env6_75"), QStringLiteral("envelopes"), QStringLiteral("#6¾ Envelope (US)"),
         QStringLiteral("USPS #6¾ / 6.5×3.625 in"), 165.1, 92.1},
        {QStringLiteral("env_monarch"), QStringLiteral("envelopes"), QStringLiteral("Monarch Envelope (US)"),
         QStringLiteral("7.5×3.875 in"), 190.5, 98.4},
        {QStringLiteral("env_6x9"), QStringLiteral("envelopes"), QStringLiteral("6×9\" Booklet Envelope"),
         QStringLiteral("USPS 6×9 in"), 228.6, 152.4},
        {QStringLiteral("env_9x12"), QStringLiteral("envelopes"), QStringLiteral("9×12\" Catalog Envelope"),
         QStringLiteral("USPS 9×12 in"), 304.8, 228.6},
        {QStringLiteral("env_a7"), QStringLiteral("envelopes"), QStringLiteral("A7 Invitation Envelope"),
         QStringLiteral("5.25×7.25 in"), 184.2, 133.4},
        {QStringLiteral("env_a2"), QStringLiteral("envelopes"), QStringLiteral("A2 Invitation Envelope"),
         QStringLiteral("4.375×5.75 in"), 146.1, 111.1},
        {QStringLiteral("dl"), QStringLiteral("envelopes"), QStringLiteral("DL Envelope"),
         QStringLiteral("ISO 269 DL / GB ZL"), 220.0, 110.0},
        {QStringLiteral("c4"), QStringLiteral("envelopes"), QStringLiteral("C4 Envelope"),
         QStringLiteral("ISO 269 C4"), 324.0, 229.0},
        {QStringLiteral("c5"), QStringLiteral("envelopes"), QStringLiteral("C5 Envelope"),
         QStringLiteral("ISO 269 C5"), 229.0, 162.0},
        {QStringLiteral("c65"), QStringLiteral("envelopes"), QStringLiteral("C6/C5 Envelope"),
         QStringLiteral("ISO 269 C6/C5"), 229.0, 114.0},
        {QStringLiteral("c6"), QStringLiteral("envelopes"), QStringLiteral("C6 Envelope"),
         QStringLiteral("ISO 269 C6"), 162.0, 114.0},
        {QStringLiteral("b6_env"), QStringLiteral("envelopes"), QStringLiteral("B6 Envelope"),
         QStringLiteral("ISO 269 B6 / GB #2"), 176.0, 125.0},
        {QStringLiteral("env_chou3"), QStringLiteral("envelopes"), QStringLiteral("Chou 3 Envelope (JP)"),
         QStringLiteral("JIS 長形3号"), 235.0, 120.0},

        {QStringLiteral("photo_4x6"), QStringLiteral("photos"), QStringLiteral("4×6\" Photo / Postcard"),
         QStringLiteral("4R / 4×6 in"), 152.4, 101.6},
        {QStringLiteral("photo_5x7"), QStringLiteral("photos"), QStringLiteral("5×7\" Photo"),
         QStringLiteral("5R / 5×7 in"), 177.8, 127.0},
        {QStringLiteral("photo_passport_us"), QStringLiteral("photos"), QStringLiteral("Passport Photo (US 2×2\")"),
         QStringLiteral("2×2 in"), 50.8, 50.8},
        {QStringLiteral("photo_passport_iso"), QStringLiteral("photos"), QStringLiteral("Passport Photo (35×45 mm)"),
         QStringLiteral("ICAO / EU / CN"), 35.0, 45.0},
        {QStringLiteral("index_3x5"), QStringLiteral("photos"), QStringLiteral("3×5\" Index Card"),
         QStringLiteral("3×5 in"), 127.0, 76.2},

        {QStringLiteral("letter"), QStringLiteral("paper"), QStringLiteral("US Letter"),
         QStringLiteral("ANSI A / 8.5×11 in"), 215.9, 279.4},
        {QStringLiteral("a4"), QStringLiteral("paper"), QStringLiteral("A4"),
         QStringLiteral("ISO 216"), 210.0, 297.0},
        {QStringLiteral("legal"), QStringLiteral("paper"), QStringLiteral("US Legal"),
         QStringLiteral("8.5×14 in"), 215.9, 355.6},
        {QStringLiteral("a3"), QStringLiteral("paper"), QStringLiteral("A3"),
         QStringLiteral("ISO 216"), 297.0, 420.0},
        {QStringLiteral("a5"), QStringLiteral("paper"), QStringLiteral("A5"),
         QStringLiteral("ISO 216"), 148.0, 210.0},
        {QStringLiteral("a6"), QStringLiteral("paper"), QStringLiteral("A6"),
         QStringLiteral("ISO 216"), 105.0, 148.0},
        {QStringLiteral("b4"), QStringLiteral("paper"), QStringLiteral("B4"),
         QStringLiteral("ISO 216"), 250.0, 353.0},
        {QStringLiteral("b5"), QStringLiteral("paper"), QStringLiteral("B5"),
         QStringLiteral("ISO 216"), 176.0, 250.0},
        {QStringLiteral("b6"), QStringLiteral("paper"), QStringLiteral("B6"),
         QStringLiteral("ISO 216"), 125.0, 176.0},
        {QStringLiteral("statement"), QStringLiteral("paper"), QStringLiteral("Half Letter (Statement)"),
         QStringLiteral("ANSI A/2"), 139.7, 215.9},
    };
    return presets;
}

CropSizePreset PageEnhancer::findCropPreset(const QString &key) {
    QString norm = key.trimmed().toLower();
    if (norm == QStringLiteral("check"))
        norm = QStringLiteral("check_personal");
    else if (norm == QStringLiteral("photo4x6"))
        norm = QStringLiteral("photo_4x6");
    else if (norm == QStringLiteral("us_letter") || norm == QStringLiteral("us-letter"))
        norm = QStringLiteral("letter");
    else if (norm == QStringLiteral("us_legal") || norm == QStringLiteral("us-legal"))
        norm = QStringLiteral("legal");
    else if (norm == QStringLiteral("env6x9") || norm == QStringLiteral("6x9"))
        norm = QStringLiteral("env_6x9");
    else if (norm == QStringLiteral("env9x12") || norm == QStringLiteral("9x12"))
        norm = QStringLiteral("env_9x12");
    else if (norm == QStringLiteral("monarch"))
        norm = QStringLiteral("env_monarch");
    else if (norm == QStringLiteral("chou3"))
        norm = QStringLiteral("env_chou3");
    else if (norm == QStringLiteral("c6_c5") || norm == QStringLiteral("c6-c5"))
        norm = QStringLiteral("c65");
    else if (norm == QStringLiteral("b6-env") || norm == QStringLiteral("env_b6"))
        norm = QStringLiteral("b6_env");

    for (const CropSizePreset &p : standardCropPresets()) {
        if (p.key == norm)
            return p;
    }
    return {};
}

QList<BookletSizePreset> PageEnhancer::standardBookletPresets() {
    static const QList<BookletSizePreset> presets = {
        {QStringLiteral("half_letter"), QStringLiteral("Half Letter (Statement)"),
         QStringLiteral("US 5.5 × 8.5 in"), 139.7, 215.9},
        {QStringLiteral("a5_booklet"), QStringLiteral("A5 Booklet (from A4)"),
         QStringLiteral("ISO 216 A5"), 148.0, 210.0},
        {QStringLiteral("us_slim_mailer"), QStringLiteral("US #10 Slim Mailer"),
         QStringLiteral("Policy / #10 Envelope"), 98.425, 215.9},
        {QStringLiteral("dl_booklet"), QStringLiteral("DL Mailer Booklet"),
         QStringLiteral("ISO 269 DL"), 99.0, 210.0},
        {QStringLiteral("quarter_letter"), QStringLiteral("Quarter Letter"),
         QStringLiteral("US 4.25 × 5.5 in"), 107.95, 139.7},
        {QStringLiteral("a6_pocket"), QStringLiteral("A6 Pocket (from A5)"),
         QStringLiteral("ISO 216 A6"), 105.0, 148.0},
        {QStringLiteral("b6_booklet"), QStringLiteral("B6 Booklet (from B5)"),
         QStringLiteral("ISO 216 B6"), 125.0, 176.0},
    };
    return presets;
}

BookletSizePreset PageEnhancer::findBookletPreset(const QString &key) {
    QString norm = key.trimmed().toLower();
    norm.replace(QLatin1Char('-'), QLatin1Char('_'));
    for (const BookletSizePreset &p : standardBookletPresets()) {
        if (p.key == norm)
            return p;
    }
    return {};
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
    if (r.isNull())
        return {};
    return normalizeCropRect(rotateNormalizedRect(r, deltaDegrees));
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

QRectF PageEnhancer::normalizeRedactRect(const QRectF &rect) {
    if (!rect.isValid() || rect.width() <= 0.0 || rect.height() <= 0.0)
        return {};

    double l = qBound(0.0, rect.left(), 1.0);
    double t = qBound(0.0, rect.top(), 1.0);
    double r = qBound(0.0, rect.right(), 1.0);
    double b = qBound(0.0, rect.bottom(), 1.0);
    if ((r - l) < kMinRedactSpan || (b - t) < kMinRedactSpan)
        return {};

    auto round4 = [](double v) { return std::round(v * 10000.0) / 10000.0; };
    l = round4(l);
    t = round4(t);
    r = round4(r);
    b = round4(b);
    if (r <= l || b <= t || (r - l) < kMinRedactSpan || (b - t) < kMinRedactSpan)
        return {};

    return QRectF(l, t, r - l, b - t);
}

QList<QRectF> PageEnhancer::normalizeRedactions(const QList<QRectF> &rects) {
    QList<QRectF> out;
    out.reserve(rects.size());
    for (const QRectF &raw : rects) {
        const QRectF norm = normalizeRedactRect(raw);
        if (!norm.isNull())
            out.append(norm);
    }
    return out;
}

QList<QRectF> PageEnhancer::rotateRedactions(const QList<QRectF> &rects, int deltaDegrees) {
    QList<QRectF> out;
    out.reserve(rects.size());
    for (const QRectF &raw : rects) {
        const QRectF r = normalizeRedactRect(raw);
        if (r.isNull())
            continue;
        const QRectF rot = normalizeRedactRect(rotateNormalizedRect(r, deltaDegrees));
        if (!rot.isNull())
            out.append(rot);
    }
    return out;
}

QString PageEnhancer::formatRedactionsQuery(const QList<QRectF> &rects) {
    const QList<QRectF> norm = normalizeRedactions(rects);
    if (norm.isEmpty())
        return {};
    QStringList parts;
    parts.reserve(norm.size());
    for (const QRectF &r : norm) {
        parts.append(QStringLiteral("%1,%2,%3,%4")
                         .arg(r.x(), 0, 'f', 4)
                         .arg(r.y(), 0, 'f', 4)
                         .arg(r.width(), 0, 'f', 4)
                         .arg(r.height(), 0, 'f', 4));
    }
    return parts.join(QLatin1Char(';'));
}

QList<QRectF> PageEnhancer::parseRedactionsQuery(const QString &query) {
    const QString clean = query.trimmed();
    if (clean.isEmpty() || clean == QStringLiteral("none"))
        return {};
    const QStringList entries = clean.split(QLatin1Char(';'), Qt::SkipEmptyParts);
    QList<QRectF> out;
    out.reserve(entries.size());
    for (const QString &entry : entries) {
        const QStringList parts = entry.split(QLatin1Char(','));
        if (parts.size() != 4)
            continue;
        bool okX = false, okY = false, okW = false, okH = false;
        const double x = parts.at(0).toDouble(&okX);
        const double y = parts.at(1).toDouble(&okY);
        const double w = parts.at(2).toDouble(&okW);
        const double h = parts.at(3).toDouble(&okH);
        if (!okX || !okY || !okW || !okH)
            continue;
        const QRectF norm = normalizeRedactRect(QRectF(x, y, w, h));
        if (!norm.isNull())
            out.append(norm);
    }
    return out;
}

QImage PageEnhancer::applyRedactions(const QImage &img, const QList<QRectF> &redactions) {
    const QList<QRectF> norm = normalizeRedactions(redactions);
    if (img.isNull() || norm.isEmpty())
        return img;

    QImage out = ensureWritableRedactImage(img);
    if (out.isNull())
        return img;

    const int w = out.width();
    const int h = out.height();
    QPainter painter(&out);
    if (!painter.isActive())
        return out;

    for (const QRectF &r : norm) {
        const int x1 = qBound(0, static_cast<int>(std::floor(r.left() * w)), qMax(0, w - 1));
        const int y1 = qBound(0, static_cast<int>(std::floor(r.top() * h)), qMax(0, h - 1));
        const int x2 = qBound(x1 + 1, static_cast<int>(std::ceil(r.right() * w)), w);
        const int y2 = qBound(y1 + 1, static_cast<int>(std::ceil(r.bottom() * h)), h);
        painter.fillRect(QRect(x1, y1, x2 - x1, y2 - y1), Qt::black);
    }
    painter.end();
    return out;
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
                                       const QRectF &cropRect,
                                       const QList<QRectF> &redactions) {
    if (source.isNull())
        return {};

    QImage img = applyCoarseRotation(source, rotationDeg);
    const QString mode = normalizeEnhanceMode(enhanceMode);
    const QRectF normCrop = normalizeCropRect(cropRect);
    const QList<QRectF> normRedacts = normalizeRedactions(redactions);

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
        if (!normRedacts.isEmpty())
            img = applyRedactions(img, normRedacts);
        return img;
    }

    img = rotateFine(img, fineAngleDeg, mode != QStringLiteral("none"));
    const int preCropW = img.width();
    const int preCropH = img.height();
    const int cx1 = qBound(0, static_cast<int>(std::floor(normCrop.left() * preCropW)), qMax(0, preCropW - 1));
    const int cy1 = qBound(0, static_cast<int>(std::floor(normCrop.top() * preCropH)), qMax(0, preCropH - 1));
    const int cx2 = qBound(cx1 + 1, static_cast<int>(std::ceil(normCrop.right() * preCropW)), preCropW);
    const int cy2 = qBound(cy1 + 1, static_cast<int>(std::ceil(normCrop.bottom() * preCropH)), preCropH);
    img = img.copy(QRect(cx1, cy1, cx2 - cx1, cy2 - cy1));
    img = applyTone(img);

    if (!normRedacts.isEmpty() && !img.isNull()) {
        const int cw = img.width();
        const int ch = img.height();
        QImage out = ensureWritableRedactImage(img);
        QPainter painter(&out);
        bool drewAny = false;
        if (painter.isActive()) {
            for (const QRectF &r : normRedacts) {
                const int rx1 = qBound(0, static_cast<int>(std::floor(r.left() * preCropW)) - cx1, cw);
                const int ry1 = qBound(0, static_cast<int>(std::floor(r.top() * preCropH)) - cy1, ch);
                const int rx2 = qBound(0, static_cast<int>(std::ceil(r.right() * preCropW)) - cx1, cw);
                const int ry2 = qBound(0, static_cast<int>(std::ceil(r.bottom() * preCropH)) - cy1, ch);
                if (rx2 > rx1 && ry2 > ry1) {
                    painter.fillRect(QRect(rx1, ry1, rx2 - rx1, ry2 - ry1), Qt::black);
                    drewAny = true;
                }
            }
            painter.end();
        }
        if (drewAny)
            img = out;
    }

    return img;
}

QImage PageEnhancer::mergePagesTwoUp(const QImage &topImg, int topDpi,
                                     const QImage &bottomImg, int bottomDpi,
                                     int outputDpi, bool useLetter) {
    const int outDpi = qBound(72, outputDpi > 0 ? outputDpi : 300, 1200);
    const double pageWidthMm = useLetter ? 215.9 : 210.0;
    const double pageHeightMm = useLetter ? 279.4 : 297.0;
    const int canvasW = qMax(100, static_cast<int>(std::lround(pageWidthMm * outDpi / 25.4)));
    const int canvasH = qMax(100, static_cast<int>(std::lround(pageHeightMm * outDpi / 25.4)));

    const int marginPx = static_cast<int>(std::lround(18.0 * outDpi / 25.4));
    const int gapPx = static_cast<int>(std::lround(14.0 * outDpi / 25.4));
    const int slotW = qMax(16, canvasW - 2 * marginPx);
    const int slotH = qMax(16, (canvasH - 2 * marginPx - gapPx) / 2);

    const QRect topSlot(marginPx, marginPx, slotW, slotH);
    const QRect bottomSlot(marginPx, marginPx + slotH + gapPx, slotW, slotH);

    QImage canvas(canvasW, canvasH, QImage::Format_RGB32);
    canvas.fill(Qt::white);

    QPainter painter(&canvas);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);

    auto drawIntoSlot = [&](const QImage &src, int srcDpi, const QRect &slot) {
        if (src.isNull())
            return;
        const int effSrcDpi = srcDpi > 0 ? srcDpi : outDpi;
        const double scaleRatio = static_cast<double>(outDpi) / static_cast<double>(effSrcDpi);
        QSize targetSize(qMax(1, static_cast<int>(std::lround(src.width() * scaleRatio))),
                         qMax(1, static_cast<int>(std::lround(src.height() * scaleRatio))));
        if (targetSize.width() > slot.width() || targetSize.height() > slot.height())
            targetSize.scale(slot.size(), Qt::KeepAspectRatio);

        const int dx = slot.x() + (slot.width() - targetSize.width()) / 2;
        const int dy = slot.y() + (slot.height() - targetSize.height()) / 2;
        painter.drawImage(QRect(dx, dy, targetSize.width(), targetSize.height()), src);
    };

    drawIntoSlot(topImg, topDpi, topSlot);
    drawIntoSlot(bottomImg, bottomDpi, bottomSlot);
    painter.end();
    return canvas;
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

    return estimateEdgeSkewForBox(sheet.mask, sheet.w, sheet.h, sheet.edgeSkip,
                                  sheet.minX, sheet.maxX, sheet.minY, sheet.maxY);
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

QList<MultiItemDetection> PageEnhancer::detectMultiItemCropRects(const QImage &img,
                                                                 int coarseRotation,
                                                                 int dpi) {
    const SegmentedSheet sheet = segmentSheetForCrop(img, coarseRotation, 0.0, dpi, false);
    if (!sheet.valid || sheet.mask.empty())
        return {};

    const int w = sheet.w;
    const int h = sheet.h;
    const double downScale = qMin(1.0, 220.0 / qMax(w, h));
    const int sw = qMax(16, static_cast<int>(std::lround(w * downScale)));
    const int sh = qMax(16, static_cast<int>(std::lround(h * downScale)));

    std::vector<uint8_t> smallMask(static_cast<size_t>(sw) * static_cast<size_t>(sh), 0);
    for (int y = sheet.edgeSkip; y < h - sheet.edgeSkip; ++y) {
        const int sy = qBound(0, (y * sh) / h, sh - 1);
        const size_t srcOff = static_cast<size_t>(y) * static_cast<size_t>(w);
        const size_t dstOff = static_cast<size_t>(sy) * static_cast<size_t>(sw);
        for (int x = sheet.edgeSkip; x < w - sheet.edgeSkip; ++x) {
            if (sheet.mask[srcOff + static_cast<size_t>(x)]) {
                const int sx = qBound(0, (x * sw) / w, sw - 1);
                smallMask[dstOff + static_cast<size_t>(sx)] = 1;
            }
        }
    }

    const int dilateRad = qBound(2, static_cast<int>(std::lround(sheet.pxPerMm * downScale * 2.0)), 5);
    std::vector<uint8_t> dilateH(static_cast<size_t>(sw) * static_cast<size_t>(sh), 0);
    std::vector<uint8_t> dilated(static_cast<size_t>(sw) * static_cast<size_t>(sh), 0);

    for (int y = 0; y < sh; ++y) {
        const size_t off = static_cast<size_t>(y) * static_cast<size_t>(sw);
        for (int x = 0; x < sw; ++x) {
            uint8_t hit = 0;
            for (int dx = -dilateRad; dx <= dilateRad; ++dx) {
                const int nx = x + dx;
                if (nx >= 0 && nx < sw && smallMask[off + static_cast<size_t>(nx)]) {
                    hit = 1;
                    break;
                }
            }
            dilateH[off + static_cast<size_t>(x)] = hit;
        }
    }
    for (int y = 0; y < sh; ++y) {
        const size_t off = static_cast<size_t>(y) * static_cast<size_t>(sw);
        for (int x = 0; x < sw; ++x) {
            uint8_t hit = 0;
            for (int dy = -dilateRad; dy <= dilateRad; ++dy) {
                const int ny = y + dy;
                if (ny >= 0 && ny < sh && dilateH[static_cast<size_t>(ny) * static_cast<size_t>(sw) + static_cast<size_t>(x)]) {
                    hit = 1;
                    break;
                }
            }
            dilated[off + static_cast<size_t>(x)] = hit;
        }
    }

    struct PixelBox {
        int x0 = 0;
        int y0 = 0;
        int x1 = -1;
        int y1 = -1;
    };

    std::vector<uint8_t> visited(static_cast<size_t>(sw) * static_cast<size_t>(sh), 0);
    std::vector<PixelBox> boxes;
    std::deque<int> bfsQueue;

    const double minSidePx = qMax(18.0, sheet.pxPerMm * 20.0);
    const double frameArea = static_cast<double>(w) * static_cast<double>(h);

    for (int sy = 0; sy < sh; ++sy) {
        for (int sx = 0; sx < sw; ++sx) {
            const size_t startIdx = static_cast<size_t>(sy) * static_cast<size_t>(sw) + static_cast<size_t>(sx);
            if (!dilated[startIdx] || visited[startIdx])
                continue;

            visited[startIdx] = 1;
            bfsQueue.push_back(sy * sw + sx);

            int sMinX = sw, sMaxX = -1, sMinY = sh, sMaxY = -1;
            int rawSmallCount = 0;

            while (!bfsQueue.empty()) {
                const int cur = bfsQueue.front();
                bfsQueue.pop_front();
                const int cy = cur / sw;
                const int cx = cur % sw;
                if (smallMask[static_cast<size_t>(cur)]) {
                    sMinX = qMin(sMinX, cx);
                    sMaxX = qMax(sMaxX, cx);
                    sMinY = qMin(sMinY, cy);
                    sMaxY = qMax(sMaxY, cy);
                    ++rawSmallCount;
                }

                for (int dy = -1; dy <= 1; ++dy) {
                    const int ny = cy + dy;
                    if (ny < 0 || ny >= sh)
                        continue;
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int nx = cx + dx;
                        if (nx < 0 || nx >= sw)
                            continue;
                        const size_t nIdx = static_cast<size_t>(ny) * static_cast<size_t>(sw) + static_cast<size_t>(nx);
                        if (dilated[nIdx] && !visited[nIdx]) {
                            visited[nIdx] = 1;
                            bfsQueue.push_back(ny * sw + nx);
                        }
                    }
                }
            }

            if (rawSmallCount <= 0 || sMaxX < sMinX || sMaxY < sMinY)
                continue;

            const int x0 = qMax(sheet.edgeSkip, (sMinX * w) / sw);
            const int x1 = qMin(w - sheet.edgeSkip - 1, ((sMaxX + 1) * w) / sw - 1);
            const int y0 = qMax(sheet.edgeSkip, (sMinY * h) / sh);
            const int y1 = qMin(h - sheet.edgeSkip - 1, ((sMaxY + 1) * h) / sh - 1);
            const int bw = x1 - x0 + 1;
            const int bh = y1 - y0 + 1;
            if (bw < minSidePx || bh < minSidePx || (static_cast<double>(bw) * bh) < 0.015 * frameArea)
                continue;

            boxes.push_back({x0, y0, x1, y1});
        }
    }

    const int mergeGap = qMax(2, static_cast<int>(std::lround(sheet.pxPerMm * 4.0)));
    bool mergedAny = true;
    while (mergedAny && boxes.size() > 1) {
        mergedAny = false;
        for (size_t i = 0; i < boxes.size() && !mergedAny; ++i) {
            for (size_t j = i + 1; j < boxes.size(); ++j) {
                const PixelBox &a = boxes[i];
                const PixelBox &b = boxes[j];
                const bool touches = !(a.x1 + mergeGap < b.x0 || b.x1 + mergeGap < a.x0 ||
                                       a.y1 + mergeGap < b.y0 || b.y1 + mergeGap < a.y0);
                if (touches) {
                    boxes[i].x0 = qMin(a.x0, b.x0);
                    boxes[i].y0 = qMin(a.y0, b.y0);
                    boxes[i].x1 = qMax(a.x1, b.x1);
                    boxes[i].y1 = qMax(a.y1, b.y1);
                    boxes.erase(boxes.begin() + static_cast<ptrdiff_t>(j));
                    mergedAny = true;
                    break;
                }
            }
        }
    }

    if (boxes.size() < 2 || boxes.size() > 8)
        return {};

    QList<MultiItemDetection> detections;
    detections.reserve(static_cast<int>(boxes.size()));

    for (PixelBox b : boxes) {
        const PixelBox origBox = b;
        long long insideFg = 0;
        for (int y = b.y0; y <= b.y1; ++y) {
            const size_t rowOff = static_cast<size_t>(y) * static_cast<size_t>(w);
            for (int x = b.x0; x <= b.x1; ++x)
                insideFg += sheet.mask[rowOff + static_cast<size_t>(x)];
        }
        const double area = qMax(1.0, static_cast<double>(b.x1 - b.x0 + 1) * (b.y1 - b.y0 + 1));
        const bool isSolid = (static_cast<double>(insideFg) / area) >= 0.45;

        double itemSkew = 0.0;
        if (isSolid) {
            refineSolidSheetBounds(sheet.mask, w, h, sheet.edgeSkip, &b.x0, &b.x1, &b.y0, &b.y1);
            itemSkew = clampFineAngle(
                estimateEdgeSkewForBox(sheet.mask, w, h, sheet.edgeSkip, b.x0, b.x1, b.y0, b.y1));
        }

        int px0 = 0, py0 = 0, px1 = w, py1 = h;
        bool boundsComputed = false;
        if (isSolid && std::abs(itemSkew) >= 0.2) {
            // Project solid item pixels through the same center rotation that rotateFine applies,
            // then refine bounds on the un-tilted local raster so crop tracks shifted item centers accurately.
            const double rad = itemSkew * kPi / 180.0;
            const double cosA = std::cos(rad);
            const double sinA = std::sin(rad);
            const double cx = w * 0.5;
            const double cy = h * 0.5;

            int rOutX0 = w, rOutX1 = -1, rOutY0 = h, rOutY1 = -1;
            const std::array<QPointF, 4> corners{
                QPointF(origBox.x0, origBox.y0),
                QPointF(origBox.x1, origBox.y0),
                QPointF(origBox.x0, origBox.y1),
                QPointF(origBox.x1, origBox.y1),
            };
            for (const QPointF &pt : corners) {
                const double dx = pt.x() - cx;
                const double dy = pt.y() - cy;
                const int rx = qBound(0, static_cast<int>(std::lround(dx * cosA - dy * sinA + cx)), w - 1);
                const int ry = qBound(0, static_cast<int>(std::lround(dx * sinA + dy * cosA + cy)), h - 1);
                rOutX0 = qMin(rOutX0, rx);
                rOutX1 = qMax(rOutX1, rx);
                rOutY0 = qMin(rOutY0, ry);
                rOutY1 = qMax(rOutY1, ry);
            }
            const int rw = rOutX1 - rOutX0 + 1;
            const int rh = rOutY1 - rOutY0 + 1;
            if (rw >= 16 && rh >= 16) {
                std::vector<uint8_t> rotMask(static_cast<size_t>(rw) * static_cast<size_t>(rh), 0);
                for (int y = origBox.y0; y <= origBox.y1; ++y) {
                    const size_t rowOff = static_cast<size_t>(y) * static_cast<size_t>(w);
                    for (int x = origBox.x0; x <= origBox.x1; ++x) {
                        if (!sheet.mask[rowOff + static_cast<size_t>(x)])
                            continue;
                        const double dx = x - cx;
                        const double dy = y - cy;
                        const int rx = qBound(rOutX0, static_cast<int>(std::lround(dx * cosA - dy * sinA + cx)), rOutX1);
                        const int ry = qBound(rOutY0, static_cast<int>(std::lround(dx * sinA + dy * cosA + cy)), rOutY1);
                        rotMask[static_cast<size_t>(ry - rOutY0) * static_cast<size_t>(rw) +
                                static_cast<size_t>(rx - rOutX0)] = 1;
                    }
                }
                int lx0 = 0, lx1 = rw - 1, ly0 = 0, ly1 = rh - 1;
                refineSolidSheetBounds(rotMask, rw, rh, -10, &lx0, &lx1, &ly0, &ly1);
                const double insetMm = sheet.fromDarkBed ? 0.3 : 0.4;
                const int inset = qMax(1, static_cast<int>(std::lround(sheet.pxPerMm * insetMm)));
                px0 = qMax(0, rOutX0 + lx0 + inset);
                py0 = qMax(0, rOutY0 + ly0 + inset);
                px1 = qMin(w, rOutX0 + lx1 + 1 - inset);
                py1 = qMin(h, rOutY0 + ly1 + 1 - inset);
                boundsComputed = true;
            }
        }
        if (!boundsComputed) {
            if (isSolid) {
                const double insetMm = sheet.fromDarkBed ? 0.3 : 0.4;
                const int inset = qMax(1, static_cast<int>(std::lround(sheet.pxPerMm * insetMm)));
                px0 = (b.x0 <= sheet.edgeSkip + 2) ? 0 : qMin(b.x1, b.x0 + inset);
                py0 = (b.y0 <= sheet.edgeSkip + 2) ? 0 : qMin(b.y1, b.y0 + inset);
                px1 = (b.x1 >= w - sheet.edgeSkip - 3) ? w : qMax(px0 + 1, b.x1 + 1 - inset);
                py1 = (b.y1 >= h - sheet.edgeSkip - 3) ? h : qMax(py0 + 1, b.y1 + 1 - inset);
            } else {
                const int pad = qMax(6, static_cast<int>(std::lround(sheet.pxPerMm * 4.0)));
                px0 = (b.x0 <= sheet.edgeSkip + 2) ? 0 : qMax(0, b.x0 - pad);
                py0 = (b.y0 <= sheet.edgeSkip + 2) ? 0 : qMax(0, b.y0 - pad);
                px1 = (b.x1 >= w - sheet.edgeSkip - 3) ? w : qMin(w, b.x1 + 1 + pad);
                py1 = (b.y1 >= h - sheet.edgeSkip - 3) ? h : qMin(h, b.y1 + 1 + pad);
            }
        }

        if (px1 <= px0 || py1 <= py0)
            continue;

        const QRectF crop = normalizeCropRect(QRectF(static_cast<double>(px0) / w,
                                                     static_cast<double>(py0) / h,
                                                     static_cast<double>(px1 - px0) / w,
                                                     static_cast<double>(py1 - py0) / h));
        if (!crop.isNull())
            detections.append(MultiItemDetection{crop, itemSkew});
    }

    if (detections.size() < 2)
        return {};

    // Sort in reading order: group into visual rows (vertical overlap >= 40%), left-to-right within rows.
    std::sort(detections.begin(), detections.end(), [](const MultiItemDetection &a, const MultiItemDetection &b) {
        return a.cropRect.top() < b.cropRect.top();
    });

    QList<QList<MultiItemDetection>> rows;
    for (const MultiItemDetection &det : detections) {
        bool placed = false;
        for (QList<MultiItemDetection> &row : rows) {
            const QRectF &anchor = row.first().cropRect;
            const double overlap = qMin(anchor.bottom(), det.cropRect.bottom()) -
                                   qMax(anchor.top(), det.cropRect.top());
            const double minH = qMin(anchor.height(), det.cropRect.height());
            if (minH > 0.0 && overlap >= 0.40 * minH) {
                row.append(det);
                placed = true;
                break;
            }
        }
        if (!placed)
            rows.append({det});
    }

    QList<MultiItemDetection> ordered;
    ordered.reserve(detections.size());
    for (QList<MultiItemDetection> &row : rows) {
        std::sort(row.begin(), row.end(), [](const MultiItemDetection &a, const MultiItemDetection &b) {
            return a.cropRect.left() < b.cropRect.left();
        });
        for (const MultiItemDetection &det : row)
            ordered.append(det);
    }

    return ordered;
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

bool PageEnhancer::shouldMirrorBookletBackCrop(int frontRotation, int backRotation) {
    const int f = ((frontRotation % 360) + 360) % 360;
    const int b = ((backRotation % 360) + 360) % 360;
    return ((f - b + 360) % 360) == 180;
}

QList<BookletHalfSpec> PageEnhancer::computeBookletPlan(int sideCount, const BookletOptions &options) {
    if (sideCount < 2 || (sideCount % 2) != 0)
        return {};

    const int sheetCount = sideCount / 2;
    const int totalPages = sheetCount * 4;
    const double fSplit = qBound(0.30, options.splitRatio, 0.70);
    const double bSplit = 1.0 - fSplit;
    const int fRot = ((options.frontRotation % 360) + 360) % 360;
    const int bRot = ((options.backRotation % 360) + 360) % 360;
    const bool mirrorBack = (options.mirrorBackCrop < 0)
                                ? shouldMirrorBookletBackCrop(fRot, bRot)
                                : (options.mirrorBackCrop != 0);

    QList<BookletHalfSpec> plan(totalPages);
    for (int i = 0; i < sheetCount; ++i) {
        const int scanSheet = options.outerFirst ? i : (sheetCount - 1 - i);
        const int sideA = options.duplex ? (2 * scanSheet) : scanSheet;
        const int sideB = options.duplex
                              ? (2 * scanSheet + 1)
                              : (options.reverseBackPass ? (sideCount - 1 - scanSheet) : (sheetCount + scanSheet));
        const int frontSrc = options.swapFrontBack ? sideB : sideA;
        const int backSrc = options.swapFrontBack ? sideA : sideB;

        const int pFrontRight = 2 * i + 1;
        const int pFrontLeft = totalPages - 2 * i;
        const int pBackLeft = 2 * i + 2;
        const int pBackRight = totalPages - 2 * i - 1;
        const QRectF frontCrop = normalizeCropRect(options.spreadCropRect);
        const QRectF backCrop = frontCrop.isNull()
                                    ? QRectF()
                                    : (mirrorBack
                                           ? normalizeCropRect(QRectF(1.0 - frontCrop.right(), frontCrop.top(),
                                                                      frontCrop.width(), frontCrop.height()))
                                           : frontCrop);

        plan[pFrontRight - 1] = BookletHalfSpec{pFrontRight, frontSrc, i, false, !options.rtl, fRot, fSplit, frontCrop};
        plan[pFrontLeft - 1] = BookletHalfSpec{pFrontLeft, frontSrc, i, false, options.rtl, fRot, fSplit, frontCrop};
        plan[pBackLeft - 1] = BookletHalfSpec{pBackLeft, backSrc, i, true, options.rtl, bRot, bSplit, backCrop};
        plan[pBackRight - 1] = BookletHalfSpec{pBackRight, backSrc, i, true, !options.rtl, bRot, bSplit, backCrop};
    }
    return plan;
}

QImage PageEnhancer::rotateBookletSpread(const QImage &spreadImg, int extraRotationDeg) {
    return applyCoarseRotation(spreadImg, extraRotationDeg);
}

QImage PageEnhancer::prepareBookletSpread(const QImage &spreadImg, int extraRotationDeg,
                                          const QRectF &spreadCropRect) {
    QImage out = applyCoarseRotation(spreadImg, extraRotationDeg);
    if (hasCrop(spreadCropRect))
        out = applyCrop(out, spreadCropRect);
    return out;
}

QImage PageEnhancer::splitBookletHalfImage(const QImage &spreadImg, int extraRotationDeg,
                                           bool rightHalf, double splitRatio,
                                           double gutterTrimMm, int dpi,
                                           const QRectF &spreadCropRect) {
    if (spreadImg.isNull())
        return {};

    const QImage rotated = prepareBookletSpread(spreadImg, extraRotationDeg, spreadCropRect);
    const int rw = rotated.width();
    const int rh = rotated.height();
    if (rw < 2 || rh < 1)
        return rotated;

    const double ratio = qBound(0.30, splitRatio, 0.70);
    const double gutterMm = qBound(0.0, gutterTrimMm, 15.0);
    const int splitX = qBound(1, static_cast<int>(std::lround(rw * ratio)), rw - 1);
    const double pxPerMm = (dpi > 0 ? dpi : 300) / 25.4;
    const int maxHalfGutter = qMax(0, qMin(splitX, rw - splitX) - 8);
    const int halfGutterPx = qBound(0, static_cast<int>(std::lround(gutterMm * 0.5 * pxPerMm)), maxHalfGutter);

    if (!rightHalf) {
        const int width = qMax(1, splitX - halfGutterPx);
        return rotated.copy(QRect(0, 0, width, rh));
    }

    const int startX = qMin(rw - 1, splitX + halfGutterPx);
    const int width = qMax(1, rw - startX);
    return rotated.copy(QRect(startX, 0, width, rh));
}

BookletDetectionResult PageEnhancer::detectBookletOptions(const QString &frontImagePath, int frontBaseRotation,
                                                          double frontFineAngle, const QRectF &frontCropRect,
                                                          const QString &backImagePath, int backBaseRotation,
                                                          double backFineAngle, const QRectF &backCropRect,
                                                          bool allowOsd) {
    const BookletSampleSide frontSample{frontImagePath, frontBaseRotation, frontFineAngle, frontCropRect, 300};
    QList<BookletSampleSide> backList;
    if (!backImagePath.isEmpty())
        backList.append(BookletSampleSide{backImagePath, backBaseRotation, backFineAngle, backCropRect, 300});
    return detectBookletMultiSheet({frontSample}, backList, allowOsd, false);
}

BookletDetectionResult PageEnhancer::detectBookletMultiSheet(const QList<BookletSampleSide> &frontSamples,
                                                             const QList<BookletSampleSide> &backSamples,
                                                             bool allowOsd,
                                                             bool detectOuterBorders) {
    BookletDetectionResult res;

    const QList<LoadedBookletSample> loadedFronts = loadBookletSamples(frontSamples, false);
    const QList<LoadedBookletSample> loadedBacks = loadBookletSamples(backSamples, true);
    if (loadedFronts.isEmpty() && loadedBacks.isEmpty())
        return res;

    const QImage &refImg = !loadedFronts.isEmpty() ? loadedFronts.first().img : loadedBacks.first().img;
    res.isPortraitSource = refImg.height() > refImg.width();

    enum class TextAxis { Unknown, Horizontal, Vertical };
    double totalHoriz = 0.0;
    double totalVert = 0.0;
    int maxHBands = 0;
    int maxVBands = 0;
    auto accumulateAxis = [&](const QList<LoadedBookletSample> &samples) {
        for (const LoadedBookletSample &s : samples) {
            if (s.isBlank)
                continue;
            totalHoriz += s.axis.horizEnergy;
            totalVert += s.axis.vertEnergy;
            maxHBands = qMax(maxHBands, s.axis.horizBands);
            maxVBands = qMax(maxVBands, s.axis.vertBands);
        }
    };
    accumulateAxis(loadedFronts);
    accumulateAxis(loadedBacks);

    TextAxis axis = TextAxis::Unknown;
    if (maxHBands >= 3 && totalHoriz > 1e-4 && totalHoriz > totalVert * 1.35) {
        axis = TextAxis::Horizontal;
        res.confidentAxis = true;
        res.frontRotation = 0;
        res.backRotation = 0;
    } else if (maxVBands >= 3 && totalVert > 1e-4 && totalVert > totalHoriz * 1.35) {
        axis = TextAxis::Vertical;
        res.confidentAxis = true;
        res.frontRotation = 90;
        res.backRotation = 270;
    } else {
        res.confidentAxis = false;
        res.frontRotation = res.isPortraitSource ? 90 : 0;
        res.backRotation = res.isPortraitSource ? 270 : 0;
    }

    if (allowOsd) {
        const QString tesseractExe = QStandardPaths::findExecutable(QStringLiteral("tesseract"));
        if (!tesseractExe.isEmpty()) {
            auto acceptOsd = [axis](int rot, double conf) {
                if (axis == TextAxis::Horizontal) {
                    if (rot == 0)
                        return conf >= 1.5;
                    if (rot == 180)
                        return conf >= 4.0;
                    return false;
                }
                if (axis == TextAxis::Vertical)
                    return (rot == 90 || rot == 270) && conf >= 1.5;
                if (rot == 180)
                    return conf >= 4.0;
                return conf >= 2.0;
            };

            auto orderedNonBlankIndices = [](const QList<LoadedBookletSample> &samples) {
                QList<int> idxs;
                for (int i = 0; i < samples.size(); ++i) {
                    if (!samples.at(i).isBlank)
                        idxs.append(i);
                }
                std::stable_sort(idxs.begin(), idxs.end(), [&](int a, int b) {
                    const double ea = qMax(samples.at(a).axis.horizEnergy, samples.at(a).axis.vertEnergy);
                    const double eb = qMax(samples.at(b).axis.horizEnergy, samples.at(b).axis.vertEnergy);
                    return ea > eb;
                });
                return idxs;
            };

            auto runSideOsd = [&](const QList<LoadedBookletSample> &samples, int *rotOut) {
                const QList<int> order = orderedNonBlankIndices(samples);
                const int tries = qMin(2, order.size());
                for (int k = 0; k < tries; ++k) {
                    int osdRot = 0;
                    double conf = 0.0;
                    if (detectOsdRotation(tesseractExe, samples.at(order.at(k)).img, &osdRot, &conf) &&
                        acceptOsd(osdRot, conf)) {
                        *rotOut = osdRot;
                        return true;
                    }
                }
                return false;
            };

            int fOsd = 0;
            const bool fOk = runSideOsd(loadedFronts, &fOsd);
            int bOsd = 0;
            const bool bOk = runSideOsd(loadedBacks, &bOsd);

            if (fOk) {
                res.frontRotation = fOsd;
                res.usedOsd = true;
            }
            if (bOk) {
                res.backRotation = bOsd;
                res.usedOsd = true;
            }
            if (fOk && !bOk) {
                res.backRotation = (res.frontRotation == 90 || res.frontRotation == 270)
                                       ? ((res.frontRotation == 90) ? 270 : 90)
                                       : res.frontRotation;
            } else if (!fOk && bOk) {
                res.frontRotation = (res.backRotation == 90 || res.backRotation == 270)
                                        ? ((res.backRotation == 90) ? 270 : 90)
                                        : res.backRotation;
            }
        }
    }

    if (detectOuterBorders)
        res.spreadCropRect = detectBookletOuterCropFromLoaded(
            loadedFronts, loadedBacks, res.frontRotation, res.backRotation);

    return res;
}

QRectF PageEnhancer::detectBookletOuterCrop(const QList<BookletSampleSide> &frontSamples,
                                            const QList<BookletSampleSide> &backSamples,
                                            int frontRotation, int backRotation) {
    const QList<LoadedBookletSample> loadedFronts = loadBookletSamples(frontSamples, false);
    const QList<LoadedBookletSample> loadedBacks = loadBookletSamples(backSamples, true);
    if (loadedFronts.isEmpty() && loadedBacks.isEmpty())
        return {};

    const int fRot = ((frontRotation % 360) + 360) % 360;
    const int bRot = ((backRotation % 360) + 360) % 360;
    return detectBookletOuterCropFromLoaded(loadedFronts, loadedBacks, fRot, bRot);
}
