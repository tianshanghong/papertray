#include "workspace.h"
#include "enhancer.h"

#include <QDate>
#include <algorithm>
#include <cmath>

Workspace::Workspace() {
    m_emptyDocMeta.date = QDate::currentDate().toString(QStringLiteral("yyyy-MM-dd"));
}

void Workspace::setSelectedPageIndex(int index) {
    m_selectedPageIndex = m_pages.isEmpty() ? -1 : qBound(0, index, m_pages.size() - 1);
}

void Workspace::pushUndoSnapshot() {
    m_undoStack.append(WorkspaceSnapshot{m_pages, m_docMeta});
    if (m_undoStack.size() > 30)
        m_undoStack.removeFirst();
    m_redoStack.clear();
}

bool Workspace::undo() {
    if (m_undoStack.isEmpty())
        return false;
    m_redoStack.append(WorkspaceSnapshot{m_pages, m_docMeta});
    const WorkspaceSnapshot snap = m_undoStack.takeLast();
    m_pages = snap.pages;
    m_docMeta = snap.docMeta;
    normalizeDocumentBreaks();
    ++m_revision;
    m_archivedCleanly = false;
    m_unmodifiedSourcePdf.clear();
    m_selectedPageIndex = m_pages.isEmpty() ? -1 : qBound(0, m_selectedPageIndex, m_pages.size() - 1);
    return true;
}

bool Workspace::redo() {
    if (m_redoStack.isEmpty())
        return false;
    m_undoStack.append(WorkspaceSnapshot{m_pages, m_docMeta});
    const WorkspaceSnapshot snap = m_redoStack.takeLast();
    m_pages = snap.pages;
    m_docMeta = snap.docMeta;
    normalizeDocumentBreaks();
    ++m_revision;
    m_archivedCleanly = false;
    m_unmodifiedSourcePdf.clear();
    m_selectedPageIndex = m_pages.isEmpty() ? -1 : qBound(0, m_selectedPageIndex, m_pages.size() - 1);
    return true;
}

int Workspace::indexOfPageId(int pageId) const {
    for (int i = 0; i < m_pages.size(); ++i) {
        if (m_pages.at(i).id == pageId)
            return i;
    }
    return -1;
}

PageItem Workspace::createPageItem(const QString &imagePath, int dpi, const QString &enhanceMode) {
    PageItem item;
    item.id = m_nextPageId++;
    item.imagePath = imagePath;
    item.rotation = 0;
    item.dpi = dpi > 0 ? dpi : 300;
    item.startsNewDoc = false;
    item.enhanceMode = enhanceMode.isEmpty()
                           ? QString()
                           : PageEnhancer::normalizeEnhanceMode(enhanceMode);
    return item;
}

QList<PageItem> Workspace::appendImagePaths(const QStringList &imagePaths, int dpi,
                                            const QString &sourcePdfPath, const QString &enhanceMode,
                                            bool pushSnapshot) {
    QList<PageItem> added;
    if (imagePaths.isEmpty())
        return added;

    const bool wasEmpty = m_pages.isEmpty();
    if (pushSnapshot)
        pushUndoSnapshot();

    added.reserve(imagePaths.size());
    for (const QString &path : imagePaths) {
        const PageItem item = createPageItem(path, dpi, enhanceMode);
        m_pages.append(item);
        added.append(item);
    }

    if (wasEmpty && !m_pages.isEmpty())
        m_docMeta.insert(m_pages.first().id, m_emptyDocMeta);

    normalizeDocumentBreaks();
    m_archivedCleanly = false;
    m_unmodifiedSourcePdf = (wasEmpty && !sourcePdfPath.isEmpty()) ? sourcePdfPath : QString();
    return added;
}

QList<DocRange> Workspace::computeDocumentRanges() const {
    QList<DocRange> ranges;
    if (m_pages.isEmpty())
        return ranges;

    DocRange cur;
    cur.docIndex = 0;
    cur.startPage = 0;
    cur.endPage = 0;
    cur.anchorPageId = m_pages.first().id;

    for (int i = 1; i < m_pages.size(); ++i) {
        if (m_pages.at(i).startsNewDoc) {
            ranges.append(cur);
            cur.docIndex = ranges.size();
            cur.startPage = i;
            cur.endPage = i;
            cur.anchorPageId = m_pages.at(i).id;
        } else {
            cur.endPage = i;
        }
    }
    ranges.append(cur);
    return ranges;
}

int Workspace::docIndexForPage(int pageIndex, const QList<DocRange> &ranges) const {
    if (ranges.isEmpty() || pageIndex < 0)
        return -1;
    for (const DocRange &r : ranges) {
        if (pageIndex >= r.startPage && pageIndex <= r.endPage)
            return r.docIndex;
    }
    return 0;
}

int Workspace::activeDocumentIndex() const {
    const QList<DocRange> ranges = computeDocumentRanges();
    if (ranges.isEmpty())
        return -1;
    const int pageIdx = qBound(0, m_selectedPageIndex, m_pages.size() - 1);
    return docIndexForPage(pageIdx, ranges);
}

int Workspace::activeDocAnchorId() const {
    if (m_pages.isEmpty())
        return 0;
    const QList<DocRange> ranges = computeDocumentRanges();
    const int pageIdx = qBound(0, m_selectedPageIndex, m_pages.size() - 1);
    const int docIdx = qBound(0, docIndexForPage(pageIdx, ranges), ranges.size() - 1);
    return ranges.at(docIdx).anchorPageId;
}

DocMeta &Workspace::activeDocMeta() {
    if (m_pages.isEmpty())
        return m_emptyDocMeta;
    const int anchorId = activeDocAnchorId();
    if (!m_docMeta.contains(anchorId)) {
        DocMeta meta;
        meta.date = QDate::currentDate().toString(QStringLiteral("yyyy-MM-dd"));
        m_docMeta.insert(anchorId, meta);
    }
    return m_docMeta[anchorId];
}

const DocMeta &Workspace::activeDocMeta() const {
    if (m_pages.isEmpty())
        return m_emptyDocMeta;
    const int anchorId = activeDocAnchorId();
    auto it = m_docMeta.constFind(anchorId);
    if (it != m_docMeta.constEnd())
        return it.value();
    return m_emptyDocMeta;
}

DocMeta Workspace::metaForAnchor(int anchorPageId) const {
    return m_docMeta.value(anchorPageId, m_emptyDocMeta);
}

void Workspace::insertDocMetaIfMissing(int anchorPageId, const DocMeta &meta) {
    if (!m_docMeta.contains(anchorPageId))
        m_docMeta.insert(anchorPageId, meta);
}

QString Workspace::effectiveSubfolder(const DocMeta &meta, const QString &fallbackSubfolder) {
    return meta.hasCustomSubfolder ? meta.subfolder : fallbackSubfolder;
}

void Workspace::normalizeDocumentBreaks() {
    if (m_pages.isEmpty()) {
        m_docMeta.clear();
        return;
    }

    m_pages[0].startsNewDoc = false;
    const QList<DocRange> ranges = computeDocumentRanges();
    const QString today = QDate::currentDate().toString(QStringLiteral("yyyy-MM-dd"));

    QSet<int> validAnchors;
    for (const DocRange &r : ranges) {
        validAnchors.insert(r.anchorPageId);
        if (!m_docMeta.contains(r.anchorPageId)) {
            DocMeta meta;
            meta.date = today;
            m_docMeta.insert(r.anchorPageId, meta);
        } else if (m_docMeta[r.anchorPageId].date.isEmpty()) {
            m_docMeta[r.anchorPageId].date = today;
        }
    }

    auto it = m_docMeta.begin();
    while (it != m_docMeta.end()) {
        if (!validAnchors.contains(it.key()))
            it = m_docMeta.erase(it);
        else
            ++it;
    }
}

bool Workspace::toggleSplitAtPage(int index) {
    if (index <= 0 || index >= m_pages.size())
        return false;
    pushUndoSnapshot();
    m_pages[index].startsNewDoc = !m_pages[index].startsNewDoc;
    normalizeDocumentBreaks();
    m_archivedCleanly = false;
    return true;
}

bool Workspace::clearAllSplits() {
    bool anySplit = false;
    for (int i = 1; i < m_pages.size(); ++i) {
        if (m_pages.at(i).startsNewDoc) {
            anySplit = true;
            break;
        }
    }
    if (!anySplit)
        return false;

    pushUndoSnapshot();
    for (PageItem &p : m_pages)
        p.startsNewDoc = false;
    normalizeDocumentBreaks();
    m_archivedCleanly = false;
    return true;
}

void Workspace::applyDocumentSplits(const QList<AiDocSplit> &splits) {
    if (m_pages.isEmpty() || splits.isEmpty())
        return;

    pushUndoSnapshot();
    for (PageItem &p : m_pages)
        p.startsNewDoc = false;

    for (const AiDocSplit &sp : splits) {
        const int idx = sp.startPage - 1;
        if (idx > 0 && idx < m_pages.size())
            m_pages[idx].startsNewDoc = true;
    }

    normalizeDocumentBreaks();
    for (const AiDocSplit &sp : splits) {
        const int idx = sp.startPage - 1;
        if (idx < 0 || idx >= m_pages.size())
            continue;
        DocMeta &meta = m_docMeta[m_pages.at(idx).id];
        if (!sp.date.isEmpty())
            meta.date = sp.date;
        if (!sp.title.isEmpty())
            meta.title = sp.title;
        if (!sp.party.isEmpty())
            meta.party = sp.party;
    }
    m_archivedCleanly = false;
}

bool Workspace::rotatePage(int index, int deltaDegrees) {
    if (index < 0 || index >= m_pages.size())
        return false;
    pushUndoSnapshot();
    m_pages[index].rotation = ((m_pages[index].rotation + deltaDegrees) % 360 + 360) % 360;
    m_pages[index].cropRect = PageEnhancer::rotateCropRect(m_pages[index].cropRect, deltaDegrees);
    ++m_revision;
    m_archivedCleanly = false;
    m_unmodifiedSourcePdf.clear();
    return true;
}

bool Workspace::setPageFineAngle(int index, double degrees) {
    if (index < 0 || index >= m_pages.size())
        return false;
    const double clamped = PageEnhancer::clampFineAngle(degrees);
    if (std::abs(m_pages.at(index).fineAngle - clamped) < 0.05)
        return false;
    pushUndoSnapshot();
    m_pages[index].fineAngle = clamped;
    ++m_revision;
    m_archivedCleanly = false;
    m_unmodifiedSourcePdf.clear();
    return true;
}

bool Workspace::setPageEnhanceMode(int index, const QString &mode) {
    if (index < 0 || index >= m_pages.size())
        return false;
    const QString norm = PageEnhancer::normalizeEnhanceMode(mode);
    if (PageEnhancer::normalizeEnhanceMode(m_pages.at(index).enhanceMode) == norm)
        return false;
    pushUndoSnapshot();
    m_pages[index].enhanceMode = norm;
    ++m_revision;
    m_archivedCleanly = false;
    m_unmodifiedSourcePdf.clear();
    return true;
}

bool Workspace::setPageCropRect(int index, const QRectF &cropRect) {
    if (index < 0 || index >= m_pages.size())
        return false;
    const QRectF norm = PageEnhancer::normalizeCropRect(cropRect);
    if (PageEnhancer::formatCropQuery(m_pages.at(index).cropRect) == PageEnhancer::formatCropQuery(norm))
        return false;
    pushUndoSnapshot();
    m_pages[index].cropRect = norm;
    ++m_revision;
    m_archivedCleanly = false;
    m_unmodifiedSourcePdf.clear();
    return true;
}

bool Workspace::setPageCropAndAngle(int index, const QRectF &cropRect, double fineAngle) {
    if (index < 0 || index >= m_pages.size())
        return false;
    const QRectF normCrop = PageEnhancer::normalizeCropRect(cropRect);
    const double clampedAngle = PageEnhancer::clampFineAngle(fineAngle);
    const bool cropChanged =
        PageEnhancer::formatCropQuery(m_pages.at(index).cropRect) != PageEnhancer::formatCropQuery(normCrop);
    const bool angleChanged = std::abs(m_pages.at(index).fineAngle - clampedAngle) >= 0.05;
    if (!cropChanged && !angleChanged)
        return false;
    pushUndoSnapshot();
    m_pages[index].cropRect = normCrop;
    m_pages[index].fineAngle = clampedAngle;
    ++m_revision;
    m_archivedCleanly = false;
    m_unmodifiedSourcePdf.clear();
    return true;
}

bool Workspace::resetPageCrop(int index) {
    return setPageCropRect(index, QRectF());
}

QList<int> Workspace::applyFineAngles(const QHash<int, double> &anglesById) {
    QList<int> changedIndices;
    for (int i = 0; i < m_pages.size(); ++i) {
        const int id = m_pages.at(i).id;
        if (!anglesById.contains(id))
            continue;
        const double detected = PageEnhancer::clampFineAngle(anglesById.value(id));
        if (std::abs(m_pages.at(i).fineAngle - detected) >= 0.05)
            changedIndices.append(i);
    }
    if (changedIndices.isEmpty())
        return changedIndices;

    pushUndoSnapshot();
    for (int idx : changedIndices)
        m_pages[idx].fineAngle = PageEnhancer::clampFineAngle(anglesById.value(m_pages.at(idx).id));
    ++m_revision;
    m_archivedCleanly = false;
    m_unmodifiedSourcePdf.clear();
    return changedIndices;
}

QList<int> Workspace::applyCropRectToDocument(int docIndex, const QRectF &cropRect) {
    const QList<DocRange> ranges = computeDocumentRanges();
    if (docIndex < 0 || docIndex >= ranges.size())
        return {};
    const DocRange &range = ranges.at(docIndex);
    const QRectF norm = PageEnhancer::normalizeCropRect(cropRect);
    const QString targetQuery = PageEnhancer::formatCropQuery(norm);

    QList<int> changedIndices;
    for (int i = range.startPage; i <= range.endPage && i < m_pages.size(); ++i) {
        if (PageEnhancer::formatCropQuery(m_pages.at(i).cropRect) != targetQuery)
            changedIndices.append(i);
    }
    if (changedIndices.isEmpty())
        return changedIndices;

    pushUndoSnapshot();
    for (int idx : changedIndices)
        m_pages[idx].cropRect = norm;
    ++m_revision;
    m_archivedCleanly = false;
    m_unmodifiedSourcePdf.clear();
    return changedIndices;
}

QList<int> Workspace::applyCropRectToAll(const QRectF &cropRect) {
    const QRectF norm = PageEnhancer::normalizeCropRect(cropRect);
    const QString targetQuery = PageEnhancer::formatCropQuery(norm);

    QList<int> changedIndices;
    for (int i = 0; i < m_pages.size(); ++i) {
        if (PageEnhancer::formatCropQuery(m_pages.at(i).cropRect) != targetQuery)
            changedIndices.append(i);
    }
    if (changedIndices.isEmpty())
        return changedIndices;

    pushUndoSnapshot();
    for (int idx : changedIndices)
        m_pages[idx].cropRect = norm;
    ++m_revision;
    m_archivedCleanly = false;
    m_unmodifiedSourcePdf.clear();
    return changedIndices;
}

QList<int> Workspace::applyCropRects(const QHash<int, QRectF> &cropsById) {
    return applyCropAndAngles(cropsById, {});
}

QList<int> Workspace::applyCropAndAngles(const QHash<int, QRectF> &cropsById,
                                         const QHash<int, double> &anglesById) {
    QList<int> changedIndices;
    for (int i = 0; i < m_pages.size(); ++i) {
        const PageItem &page = m_pages.at(i);
        bool changed = false;
        if (cropsById.contains(page.id)) {
            const QRectF norm = PageEnhancer::normalizeCropRect(cropsById.value(page.id));
            if (PageEnhancer::formatCropQuery(page.cropRect) != PageEnhancer::formatCropQuery(norm))
                changed = true;
        }
        if (anglesById.contains(page.id)) {
            const double clamped = PageEnhancer::clampFineAngle(anglesById.value(page.id));
            if (std::abs(page.fineAngle - clamped) >= 0.05)
                changed = true;
        }
        if (changed)
            changedIndices.append(i);
    }
    if (changedIndices.isEmpty())
        return changedIndices;

    pushUndoSnapshot();
    for (int idx : changedIndices) {
        PageItem &page = m_pages[idx];
        if (cropsById.contains(page.id))
            page.cropRect = PageEnhancer::normalizeCropRect(cropsById.value(page.id));
        if (anglesById.contains(page.id))
            page.fineAngle = PageEnhancer::clampFineAngle(anglesById.value(page.id));
    }
    ++m_revision;
    m_archivedCleanly = false;
    m_unmodifiedSourcePdf.clear();
    return changedIndices;
}

bool Workspace::applyEnhanceModeToAll(const QString &mode) {
    if (m_pages.isEmpty())
        return false;
    const QString norm = PageEnhancer::normalizeEnhanceMode(mode);
    const bool anyChanged = std::any_of(m_pages.cbegin(), m_pages.cend(), [&](const PageItem &p) {
        return PageEnhancer::normalizeEnhanceMode(p.enhanceMode) != norm;
    });
    if (!anyChanged)
        return false;

    pushUndoSnapshot();
    for (PageItem &p : m_pages)
        p.enhanceMode = norm;
    ++m_revision;
    m_archivedCleanly = false;
    m_unmodifiedSourcePdf.clear();
    return true;
}

bool Workspace::resetPageEnhancements(int index) {
    if (index < 0 || index >= m_pages.size())
        return false;
    const bool hasAngle = std::abs(m_pages.at(index).fineAngle) >= 0.05;
    const bool hasMode = PageEnhancer::normalizeEnhanceMode(m_pages.at(index).enhanceMode) != QStringLiteral("none");
    if (!hasAngle && !hasMode)
        return false;

    pushUndoSnapshot();
    m_pages[index].fineAngle = 0.0;
    m_pages[index].enhanceMode = QStringLiteral("none");
    ++m_revision;
    m_archivedCleanly = false;
    m_unmodifiedSourcePdf.clear();
    return true;
}

bool Workspace::movePage(int fromIndex, int toIndex) {
    if (fromIndex < 0 || fromIndex >= m_pages.size() || toIndex < 0 || toIndex >= m_pages.size() ||
        fromIndex == toIndex) {
        return false;
    }

    const int prevDoc0Anchor = m_pages.first().id;
    const bool movedWasAnchor = (fromIndex == 0 || m_pages.at(fromIndex).startsNewDoc);

    pushUndoSnapshot();
    m_pages.move(fromIndex, toIndex);

    if (toIndex == 0 && fromIndex > 0) {
        if (movedWasAnchor) {
            // Moving another document's first page to index 0 keeps the displaced old Doc 0 intact as Doc 2.
            if (m_pages.size() > 1)
                m_pages[1].startsNewDoc = true;
        } else if (!m_docMeta.contains(m_pages.first().id) && m_docMeta.contains(prevDoc0Anchor)) {
            m_docMeta.insert(m_pages.first().id, m_docMeta.value(prevDoc0Anchor));
        }
    } else if (!m_pages.isEmpty() && m_pages.first().id != prevDoc0Anchor && m_docMeta.contains(prevDoc0Anchor)) {
        // Moved page 0 away inside a single document: preserve its metadata on the new first page unless
        // the new first page already owns its own separate document break.
        if (!m_pages.first().startsNewDoc)
            m_docMeta.insert(m_pages.first().id, m_docMeta.value(prevDoc0Anchor));
    }

    normalizeDocumentBreaks();
    m_archivedCleanly = false;
    m_unmodifiedSourcePdf.clear();
    m_selectedPageIndex = toIndex;
    return true;
}

void Workspace::removePageAtInternal(int index) {
    if (index < 0 || index >= m_pages.size())
        return;
    const PageItem removed = m_pages.at(index);
    const bool wasAnchor = (index == 0 || removed.startsNewDoc);
    if (wasAnchor && index + 1 < m_pages.size() && !m_pages.at(index + 1).startsNewDoc) {
        if (m_docMeta.contains(removed.id))
            m_docMeta.insert(m_pages[index + 1].id, m_docMeta.value(removed.id));
        if (index > 0)
            m_pages[index + 1].startsNewDoc = true;
    }
    m_pages.removeAt(index);
}

bool Workspace::deletePage(int index) {
    if (index < 0 || index >= m_pages.size())
        return false;
    pushUndoSnapshot();
    removePageAtInternal(index);
    normalizeDocumentBreaks();
    m_archivedCleanly = false;
    m_unmodifiedSourcePdf.clear();
    m_selectedPageIndex = m_pages.isEmpty() ? -1 : qMin(index, m_pages.size() - 1);
    return true;
}

int Workspace::removePagesByIds(const QSet<int> &pageIds, bool pushSnapshot) {
    QList<int> indicesToRemove;
    for (int i = 0; i < m_pages.size(); ++i) {
        if (pageIds.contains(m_pages.at(i).id))
            indicesToRemove.append(i);
    }
    if (indicesToRemove.isEmpty())
        return 0;

    if (pushSnapshot)
        pushUndoSnapshot();
    for (int i = indicesToRemove.size() - 1; i >= 0; --i)
        removePageAtInternal(indicesToRemove.at(i));

    normalizeDocumentBreaks();
    m_archivedCleanly = false;
    m_unmodifiedSourcePdf.clear();
    m_selectedPageIndex = m_pages.isEmpty() ? -1 : qBound(0, m_selectedPageIndex, m_pages.size() - 1);
    return indicesToRemove.size();
}

bool Workspace::removeAnchorIds(const QSet<int> &anchorIds) {
    if (anchorIds.isEmpty() || m_pages.isEmpty())
        return false;

    const QList<DocRange> ranges = computeDocumentRanges();
    QList<PageItem> remaining;
    for (const DocRange &r : ranges) {
        if (anchorIds.contains(r.anchorPageId))
            continue;
        for (int i = r.startPage; i <= r.endPage; ++i) {
            PageItem item = m_pages.at(i);
            if (remaining.isEmpty())
                item.startsNewDoc = false;
            remaining.append(item);
        }
    }

    pushUndoSnapshot();
    m_pages = remaining;
    for (int id : anchorIds)
        m_docMeta.remove(id);
    normalizeDocumentBreaks();
    m_archivedCleanly = false;
    m_unmodifiedSourcePdf.clear();
    m_selectedPageIndex = m_pages.isEmpty() ? -1 : 0;
    return true;
}

bool Workspace::interleaveBacks(int frontCount, bool reverseBacks) {
    if (frontCount <= 0 || frontCount >= m_pages.size())
        return false;
    const QList<PageItem> fronts = m_pages.mid(0, frontCount);
    QList<PageItem> backs = m_pages.mid(frontCount);
    if (reverseBacks)
        std::reverse(backs.begin(), backs.end());

    QList<PageItem> combined;
    combined.reserve(m_pages.size());
    const int maxLen = qMax(fronts.size(), backs.size());
    for (int i = 0; i < maxLen; ++i) {
        if (i < fronts.size()) {
            PageItem f = fronts.at(i);
            f.startsNewDoc = false;
            combined.append(f);
        }
        if (i < backs.size()) {
            PageItem b = backs.at(i);
            b.startsNewDoc = false;
            combined.append(b);
        }
    }
    m_pages = combined;
    normalizeDocumentBreaks();
    m_archivedCleanly = false;
    m_unmodifiedSourcePdf.clear();
    return true;
}

bool Workspace::combineSides(bool reverseBacks) {
    if (m_pages.size() < 2 || (m_pages.size() % 2) != 0)
        return false;
    pushUndoSnapshot();
    if (!interleaveBacks(m_pages.size() / 2, reverseBacks))
        return false;
    m_selectedPageIndex = 0;
    return true;
}

void Workspace::clear() {
    if (m_pages.isEmpty())
        return;
    pushUndoSnapshot();
    m_pages.clear();
    m_docMeta.clear();
    m_emptyDocMeta = DocMeta{};
    m_emptyDocMeta.date = QDate::currentDate().toString(QStringLiteral("yyyy-MM-dd"));
    m_archivedCleanly = false;
    m_unmodifiedSourcePdf.clear();
    m_selectedPageIndex = -1;
}

QVariantList Workspace::pagesModel() const {
    const QList<DocRange> ranges = computeDocumentRanges();
    int curDocIdx = 0;

    QVariantList list;
    for (int i = 0; i < m_pages.size(); ++i) {
        const PageItem &item = m_pages.at(i);
        while (curDocIdx + 1 < ranges.size() && i >= ranges.at(curDocIdx + 1).startPage)
            ++curDocIdx;

        const DocRange &r = ranges.at(curDocIdx);
        const double angle = PageEnhancer::clampFineAngle(item.fineAngle);
        const QString enh = PageEnhancer::normalizeEnhanceMode(item.enhanceMode);
        const QString cropQuery = PageEnhancer::formatCropQuery(item.cropRect);
        const QString cropParam = cropQuery.isEmpty() ? QStringLiteral("none") : cropQuery;
        QVariantMap map;
        map.insert(QStringLiteral("id"), item.id);
        map.insert(QStringLiteral("pageNumber"), i + 1);
        map.insert(QStringLiteral("rotation"), item.rotation);
        map.insert(QStringLiteral("fineAngle"), angle);
        map.insert(QStringLiteral("enhanceMode"), enh);
        map.insert(QStringLiteral("hasCrop"), !cropQuery.isEmpty());
        map.insert(QStringLiteral("dpi"), item.dpi);
        map.insert(QStringLiteral("startsNewDoc"), i > 0 && item.startsNewDoc);
        map.insert(QStringLiteral("docIndex"), r.docIndex);
        map.insert(QStringLiteral("docNumber"), r.docIndex + 1);
        map.insert(QStringLiteral("pageInDoc"), i - r.startPage + 1);
        map.insert(QStringLiteral("thumbUrl"),
                   QStringLiteral("image://page/%1?rot=%2&angle=%3&enh=%4&thumb=1&v=%5&crop=%6")
                       .arg(item.id)
                       .arg(item.rotation)
                       .arg(QString::number(angle, 'f', 1))
                       .arg(enh)
                       .arg(m_revision)
                       .arg(cropParam));
        map.insert(QStringLiteral("imageUrl"),
                   QStringLiteral("image://page/%1?rot=%2&angle=%3&enh=%4&thumb=0&v=%5&crop=%6")
                       .arg(item.id)
                       .arg(item.rotation)
                       .arg(QString::number(angle, 'f', 1))
                       .arg(enh)
                       .arg(m_revision)
                       .arg(cropParam));
        list.append(map);
    }
    return list;
}

QVariantList Workspace::documentsModel(const QString &namingTemplate) const {
    const QList<DocRange> ranges = computeDocumentRanges();
    const int activeDoc = activeDocumentIndex();
    QVariantList list;
    for (const DocRange &r : ranges) {
        const DocMeta meta = m_docMeta.value(r.anchorPageId, m_emptyDocMeta);
        const int count = r.endPage - r.startPage + 1;
        const QString rangeLabel = (r.startPage == r.endPage)
                                       ? QStringLiteral("p.%1").arg(r.startPage + 1)
                                       : QStringLiteral("p.%1-%2").arg(r.startPage + 1).arg(r.endPage + 1);
        QVariantMap map;
        map.insert(QStringLiteral("docIndex"), r.docIndex);
        map.insert(QStringLiteral("docNumber"), r.docIndex + 1);
        map.insert(QStringLiteral("startPage"), r.startPage);
        map.insert(QStringLiteral("endPage"), r.endPage);
        map.insert(QStringLiteral("pageCount"), count);
        map.insert(QStringLiteral("pageRangeLabel"), rangeLabel);
        map.insert(QStringLiteral("title"), meta.title);
        map.insert(QStringLiteral("party"), meta.party);
        map.insert(QStringLiteral("filename"), Archiver::formatFilename(namingTemplate, meta.date, meta.title, meta.party));
        map.insert(QStringLiteral("isActive"), r.docIndex == activeDoc);
        list.append(map);
    }
    return list;
}
