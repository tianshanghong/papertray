#pragma once

#include "archiver.h"

#include <QList>
#include <QString>

struct AiConfig {
    QString provider = QStringLiteral("auto"); // "auto", "claude", "codex", "openai"
    QString endpoint;
    QString model;
    QString apiKey;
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

    static bool suggestMetadata(const QString &docText, const AiConfig &cfg,
                                AiSuggestion *out, QString *errorOut);
};
