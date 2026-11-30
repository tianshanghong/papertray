#pragma once

#include "archiver.h"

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
    QString usedProvider;
};

// Extracts document text (pdftotext or Tesseract) and infers filename metadata via AI.
class AiNamer {
public:
    static QString extractDocumentText(const QList<PageItem> &pages, const QString &unmodifiedPdf,
                                       const QString &ocrLang, QString *errorOut);

    static bool parseAiJson(const QString &raw, AiSuggestion *out);

    static bool parseAgyEnvelope(const QString &raw, AiSuggestion *out, QString *errorOut = nullptr);

    static QString normalizeAgentId(const QString &raw);

    static OmarchyAgentContext readOmarchyContext(const QString &defaultsAgentFile = {},
                                                  const QString &omarchyAgentsStateDir = {});

    static QStringList autoProviderOrder(const AiConfig &cfg, const OmarchyAgentContext &ctx);

    static bool suggestMetadata(const QString &docText, const AiConfig &cfg,
                                AiSuggestion *out, QString *errorOut);
};
