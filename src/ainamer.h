#pragma once

#include "archiver.h"

#include <QHash>
#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>

struct AiConfig {
    QString provider = QStringLiteral("auto"); // "auto", "agy", "claude", "codex", "openai"
    QString endpoint;
    QString model;
    QString apiKey;
};

struct OmarchyAgentContext {
    QString defaultAgent;           // normalized from ~/.config/omarchy/defaults/agent
    QStringList panelOrder;         // normalized IDs from ${XDG_STATE_HOME:-~/.local/state}/omarchy/agents/order.json
    QMap<QString, bool> readyState; // optional ready flags from .../omarchy/agents/usage/<id>.json
};

struct AiSuggestion {
    QString date;
    QString title;
    QString party;
    QString subfolder;
    QString usedProvider;
};

struct AiDocSplit {
    int startPage = 1; // 1-based page index
    QString date;
    QString title;
    QString party;
    QString subfolder;
};

// Extracts document text (pdftotext or fast downscaled Tesseract) and infers filename / split metadata via AI.
class AiNamer {
public:
    static QString pageOcrCacheKey(const PageItem &page, const QString &ocrLang);

    static QString extractPageText(const PageItem &page, const QString &ocrLang, QString *errorOut = nullptr);

    static QString extractDocumentText(const QList<PageItem> &pages, const QString &unmodifiedPdf,
                                       const QString &ocrLang, QString *errorOut,
                                       const QHash<QString, QString> *cache = nullptr,
                                       QHash<QString, QString> *newCacheEntriesOut = nullptr);

    static QStringList extractPagesTextParallel(const QList<PageItem> &pages, const QString &unmodifiedPdf,
                                                const QString &ocrLang,
                                                const QHash<QString, QString> *cache = nullptr,
                                                QHash<QString, QString> *newCacheEntriesOut = nullptr);

    static QString pickFastAgyModel(const QString &modelsOutput);

    static QString shortenPartyName(const QString &raw);

    static QString matchKnownParty(const QString &candidate, const QStringList &knownParties);

    static QString matchSubfolder(const QString &candidate, const QStringList &availableSubfolders);

    static QString buildMetadataPrompt(const QString &docText,
                                       const QStringList &availableSubfolders = {},
                                       const QStringList &knownParties = {});

    static QString buildSplitPrompt(const QStringList &pageTexts,
                                    const QStringList &availableSubfolders = {},
                                    const QStringList &knownParties = {});

    static bool parseAiJson(const QString &raw, AiSuggestion *out);

    static bool parseAgyEnvelope(const QString &raw, AiSuggestion *out, QString *errorOut = nullptr);

    static bool parseSplitJson(const QString &raw, int totalPages, QList<AiDocSplit> *out);

    static bool parseAgySplitEnvelope(const QString &raw, int totalPages,
                                      QList<AiDocSplit> *out, QString *errorOut = nullptr);

    static QString normalizeAgentId(const QString &raw);

    static OmarchyAgentContext readOmarchyContext(const QString &defaultsAgentFile = {},
                                                  const QString &omarchyAgentsStateDir = {});

    static QStringList autoProviderOrder(const AiConfig &cfg, const OmarchyAgentContext &ctx);

    static bool suggestMetadata(const QString &docText, const AiConfig &cfg,
                                AiSuggestion *out, QString *errorOut,
                                const QStringList &availableSubfolders = {},
                                const QStringList &knownParties = {});

    static bool suggestDocumentSplits(const QStringList &pageTexts, const AiConfig &cfg,
                                      QList<AiDocSplit> *out, QString *usedProviderOut, QString *errorOut,
                                      const QStringList &availableSubfolders = {},
                                      const QStringList &knownParties = {});
};
