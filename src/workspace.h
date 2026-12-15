#pragma once

#include "ainamer.h"
#include "archiver.h"
#include "enhancer.h"

#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QSet>
#include <QString>
#include <QVariantList>

struct DocMeta {
    QString date;
    QString title;
    QString party;
    QString subfolder;
    bool hasCustomSubfolder = false;
    bool dateEdited = false;
};

struct DocRange {
    int docIndex = 0;
    int startPage = 0;
    int endPage = 0;
    int anchorPageId = 0;
};

struct WorkspaceSnapshot {
    QList<PageItem> pages;
    QHash<int, DocMeta> docMeta;
    QString editableSourcePdf;
    QString editableSourcePdfSnapshot;
    bool editableSourceTransformed = false;
};

// Manages page sequence, multi-document split anchors, per-doc naming metadata, and undo/redo history.
class Workspace {
public:
    Workspace();

    const QList<PageItem> &pages() const { return m_pages; }
    QList<PageItem> &pagesMutable() { return m_pages; }
    int pageCount() const { return m_pages.size(); }
    bool isEmpty() const { return m_pages.isEmpty(); }

    int selectedPageIndex() const { return m_selectedPageIndex; }
    void setSelectedPageIndex(int index);

    int revision() const { return m_revision; }
    void bumpRevision() { ++m_revision; }

    bool archivedCleanly() const { return m_archivedCleanly; }
    void setArchivedCleanly(bool clean) { m_archivedCleanly = clean; }
    bool hasUnsavedWork() const { return !m_pages.isEmpty() && !m_archivedCleanly; }

    QString unmodifiedSourcePdf() const { return m_unmodifiedSourcePdf; }
    void setUnmodifiedSourcePdf(const QString &path) { m_unmodifiedSourcePdf = path; }
    void clearUnmodifiedSourcePdf() { m_unmodifiedSourcePdf.clear(); }

    QString editableSourcePdf() const { return m_editableSourcePdf; }
    QString editableSourcePdfSnapshot() const { return m_editableSourcePdfSnapshot; }
    void setEditableSourcePdf(const QString &path, const QString &snapshotPath = {}) {
        m_editableSourcePdf = path;
        m_editableSourcePdfSnapshot = snapshotPath;
        m_editableSourceTransformed = false;
    }
    void clearEditableSourcePdf() {
        m_editableSourcePdf.clear();
        m_editableSourcePdfSnapshot.clear();
        m_editableSourceTransformed = false;
    }

    bool canUndo() const { return !m_undoStack.isEmpty(); }
    bool canRedo() const { return !m_redoStack.isEmpty(); }
    void pushUndoSnapshot();
    bool undo();
    bool redo();

    int indexOfPageId(int pageId) const;
    PageItem createPageItem(const QString &imagePath, int dpi, const QString &enhanceMode = {},
                            const QString &sourcePdfPath = {}, int sourcePdfPage = 0,
                            bool sourcePdfHasText = false);
    QList<PageItem> insertImagePaths(int insertIndex, const QStringList &imagePaths, int dpi,
                                     const QString &sourcePdfPath = {}, const QString &enhanceMode = {},
                                     bool pushSnapshot = true,
                                     const QHash<int, bool> &pdfPagesWithText = {},
                                     bool attachToFollowingDoc = false);
    QList<PageItem> appendImagePaths(const QStringList &imagePaths, int dpi,
                                     const QString &sourcePdfPath, const QString &enhanceMode = {},
                                     bool pushSnapshot = true,
                                     const QHash<int, bool> &pdfPagesWithText = {});
    bool replacePageAt(int index, const QString &imagePath, int dpi, const QString &enhanceMode = {},
                       bool pushSnapshot = true, PageItem *outItem = nullptr);

    QList<DocRange> computeDocumentRanges() const;
    int docIndexForPage(int pageIndex, const QList<DocRange> &ranges) const;
    int documentCount() const { return computeDocumentRanges().size(); }
    int activeDocumentIndex() const;
    int activeDocAnchorId() const;

    DocMeta &activeDocMeta();
    const DocMeta &activeDocMeta() const;
    DocMeta metaForAnchor(int anchorPageId) const;
    void insertDocMetaIfMissing(int anchorPageId, const DocMeta &meta);
    void setEmptyDocMeta(const DocMeta &meta) { m_emptyDocMeta = meta; }
    const DocMeta &emptyDocMeta() const { return m_emptyDocMeta; }
    static QString effectiveSubfolder(const DocMeta &meta, const QString &fallbackSubfolder);

    void normalizeDocumentBreaks();
    bool toggleSplitAtPage(int index);
    bool clearAllSplits();
    void applyDocumentSplits(const QList<AiDocSplit> &splits);
    bool applySubfolderToAll(const QString &subfolder);

    bool rotatePage(int index, int deltaDegrees);
    bool setPageFineAngle(int index, double degrees);
    bool setPageEnhanceMode(int index, const QString &mode);
    bool setPageCropRect(int index, const QRectF &cropRect);
    bool setPageCropAndAngle(int index, const QRectF &cropRect, double fineAngle);
    bool resetPageCrop(int index);
    QList<int> applyFineAngles(const QHash<int, double> &anglesById);
    QList<int> applyCropRectToDocument(int docIndex, const QRectF &cropRect);
    QList<int> applyCropRectToAll(const QRectF &cropRect);
    QList<int> applyCropRects(const QHash<int, QRectF> &cropsById);
    QList<int> applyCropAndAngles(const QHash<int, QRectF> &cropsById,
                                  const QHash<int, double> &anglesById);
    bool applyEnhanceModeToAll(const QString &mode);
    bool resetPageEnhancements(int index);

    bool addPageRedaction(int index, const QRectF &rect);
    bool removePageRedaction(int index, int redactIndex);
    bool clearPageRedactions(int index);
    bool setPageRedactions(int index, const QList<QRectF> &rects);

    bool replacePagesWithMerged(int firstIndex, int secondIndex, const QString &mergedImagePath, int dpi);
    bool splitPageIntoCroppedItems(int index, const QList<MultiItemDetection> &items);
    bool replaceRangeWithPages(int startIndex, int count, const QList<PageItem> &replacement,
                               bool pushSnapshot = true);

    QJsonObject toSessionJson(const QHash<int, QString> &relativeFilesByPageId,
                              const QString &selectedSubfolder,
                              const QHash<QString, QString> &relativeSourcePdfs = {}) const;
    bool loadFromSessionJson(const QJsonObject &root, const QString &pagesDir,
                             QString *selectedSubfolderOut = nullptr,
                             const QString &sourcesDir = {});

    bool movePage(int fromIndex, int toIndex);
    void removePageAtInternal(int index);
    bool deletePage(int index);
    int removePagesByIds(const QSet<int> &pageIds, bool pushSnapshot = true);
    bool removeAnchorIds(const QSet<int> &anchorIds);
    bool interleaveBacks(int frontCount, bool reverseBacks, int startIndex = 0);
    bool combineSides(bool reverseBacks);
    void clear();

    QVariantList pagesModel() const;
    QVariantList documentsModel(const QString &namingTemplate, const QString &fallbackSubfolder = {}) const;

private:
    void pruneEditableSourceIfOrphaned();

    QList<PageItem> m_pages;
    int m_selectedPageIndex = -1;
    int m_nextPageId = 1;
    int m_revision = 1;
    bool m_archivedCleanly = false;
    QString m_unmodifiedSourcePdf;
    QString m_editableSourcePdf;
    QString m_editableSourcePdfSnapshot;
    bool m_editableSourceTransformed = false;
    QHash<int, DocMeta> m_docMeta;
    DocMeta m_emptyDocMeta;
    QList<WorkspaceSnapshot> m_undoStack;
    QList<WorkspaceSnapshot> m_redoStack;
};
