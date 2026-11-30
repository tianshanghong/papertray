#include "ainamer.h"

#include <QDir>
#include <QEventLoop>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QObject>
#include <QProcess>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QTimer>
#include <QTransform>
#include <QUrl>

namespace {

bool runTextProcess(const QString &program, const QStringList &args, const QByteArray &stdinData,
                    int timeoutMs, QString *stdoutOut, QString *stderrOut) {
    QProcess proc;
    proc.setProcessEnvironment(Archiver::enrichedEnvironment());
    proc.start(program, args);
    if (!proc.waitForStarted(5000)) {
        if (stderrOut)
            *stderrOut = proc.errorString();
        return false;
    }
    if (!stdinData.isEmpty()) {
        proc.write(stdinData);
    }
    proc.closeWriteChannel();

    if (!proc.waitForFinished(timeoutMs)) {
        proc.kill();
        proc.waitForFinished(1000);
        if (stderrOut)
            *stderrOut = QObject::tr("AI command timed out.");
        return false;
    }

    if (stdoutOut)
        *stdoutOut = QString::fromUtf8(proc.readAllStandardOutput());
    if (stderrOut)
        *stderrOut = QString::fromUtf8(proc.readAllStandardError()).trimmed();
    return proc.exitStatus() == QProcess::NormalExit && proc.exitCode() == 0;
}

QString buildPrompt(const QString &docText) {
    return QStringLiteral(
               "Extract filing metadata from the scanned letter or contract text below.\n"
               "Return ONLY a single JSON object with these exact keys:\n"
               "{\n"
               "  \"date\": \"YYYY-MM-DD or empty string if unclear\",\n"
               "  \"title\": \"concise 2-6 word document title in the document's primary language\",\n"
               "  \"party\": \"organization, sender, or counterparty name in the document's primary language\"\n"
               "}\n"
               "Rules:\n"
               "- No markdown code fences, no explanation, no file extension, no underscores.\n"
               "- Prefer the document/issue/effective date over unrelated historical dates.\n"
               "- Keep title and party concise and suitable for a filename.\n\n"
               "Document text:\n---\n%1\n---")
        .arg(docText.left(3000));
}

QString normalizeChatCompletionsUrl(const QString &rawEndpoint) {
    QString base = rawEndpoint.trimmed();
    while (base.endsWith(QLatin1Char('/')))
        base.chop(1);
    if (base.endsWith(QStringLiteral("/chat/completions")))
        return base;
    if (base.endsWith(QStringLiteral("/v1")))
        return base + QStringLiteral("/chat/completions");
    return base + QStringLiteral("/v1/chat/completions");
}

bool httpGetJson(const QString &urlStr, int timeoutMs, QJsonDocument *docOut, QString *errorOut) {
    QNetworkAccessManager nam;
    QNetworkRequest req((QUrl(urlStr)));
    QNetworkReply *reply = nam.get(req);

    QEventLoop loop;
    QTimer timer;
    timer.setSingleShot(true);
    timer.setInterval(timeoutMs);
    bool timedOut = false;

    QObject::connect(&timer, &QTimer::timeout, &loop, [&]() {
        timedOut = true;
        reply->abort();
        loop.quit();
    });
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);

    timer.start();
    loop.exec();
    timer.stop();

    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QByteArray payload = reply->readAll();
    const auto netErr = reply->error();
    const QString errStr = reply->errorString();
    reply->deleteLater();

    if (timedOut) {
        if (errorOut) *errorOut = QObject::tr("Timed out contacting %1").arg(urlStr);
        return false;
    }
    if (netErr != QNetworkReply::NoError || status < 200 || status >= 300) {
        if (errorOut) *errorOut = errStr;
        return false;
    }
    if (docOut)
        *docOut = QJsonDocument::fromJson(payload);
    return true;
}

bool callOpenAiApi(const QString &prompt, const QString &endpoint, const QString &model,
                   const QString &apiKey, AiSuggestion *out, QString *errorOut) {
    const QString urlStr = normalizeChatCompletionsUrl(endpoint);
    const QUrl url(urlStr);
    if (!url.isValid() || url.scheme().isEmpty()) {
        if (errorOut)
            *errorOut = QObject::tr("Invalid AI API endpoint: %1").arg(endpoint);
        return false;
    }

    QJsonObject body;
    body.insert(QStringLiteral("model"), model.trimmed().isEmpty() ? QStringLiteral("gpt-4o-mini") : model.trimmed());
    body.insert(QStringLiteral("temperature"), 0.1);
    QJsonArray messages;
    QJsonObject msg;
    msg.insert(QStringLiteral("role"), QStringLiteral("user"));
    msg.insert(QStringLiteral("content"), prompt);
    messages.append(msg);
    body.insert(QStringLiteral("messages"), messages);

    QNetworkAccessManager nam;
    QNetworkRequest req(url);
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    if (!apiKey.trimmed().isEmpty())
        req.setRawHeader("Authorization", "Bearer " + apiKey.trimmed().toUtf8());

    QNetworkReply *reply = nam.post(req, QJsonDocument(body).toJson(QJsonDocument::Compact));

    QEventLoop loop;
    QTimer timer;
    timer.setSingleShot(true);
    timer.setInterval(35000);
    bool timedOut = false;

    QObject::connect(&timer, &QTimer::timeout, &loop, [&]() {
        timedOut = true;
        reply->abort();
        loop.quit();
    });
    QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);

    timer.start();
    loop.exec();
    timer.stop();

    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QByteArray payload = reply->readAll();
    const auto netErr = reply->error();
    const QString errStr = reply->errorString();
    reply->deleteLater();

    if (timedOut) {
        if (errorOut) *errorOut = QObject::tr("AI API request timed out.");
        return false;
    }
    if (netErr != QNetworkReply::NoError || status < 200 || status >= 300) {
        const QJsonObject errObj = QJsonDocument::fromJson(payload).object();
        const QString apiMsg = errObj.value(QStringLiteral("error")).toObject().value(QStringLiteral("message")).toString();
        if (errorOut)
            *errorOut = !apiMsg.isEmpty() ? apiMsg : errStr;
        return false;
    }

    const QJsonObject root = QJsonDocument::fromJson(payload).object();
    const QJsonArray choices = root.value(QStringLiteral("choices")).toArray();
    if (choices.isEmpty()) {
        if (errorOut) *errorOut = QObject::tr("AI API returned no choices.");
        return false;
    }
    const QString content = choices.first().toObject()
                                .value(QStringLiteral("message")).toObject()
                                .value(QStringLiteral("content")).toString();
    if (!AiNamer::parseAiJson(content, out)) {
        if (errorOut) *errorOut = QObject::tr("Could not parse AI metadata JSON from API response.");
        return false;
    }
    return true;
}

bool callClaudeCli(const QString &prompt, const QString &model, AiSuggestion *out, QString *errorOut) {
    const QString claude = Archiver::findExecutable(QStringLiteral("claude"));
    if (claude.isEmpty()) {
        if (errorOut) *errorOut = QObject::tr("claude CLI not found.");
        return false;
    }
    QStringList args{
        QStringLiteral("-p"),
        QStringLiteral("--output-format"), QStringLiteral("text"),
        QStringLiteral("--no-session-persistence"),
        QStringLiteral("--tools"), QString(),
    };
    if (!model.trimmed().isEmpty())
        args << QStringLiteral("--model") << model.trimmed();

    QString stdoutStr, stderrStr;
    if (!runTextProcess(claude, args, prompt.toUtf8(), 45000, &stdoutStr, &stderrStr)) {
        if (errorOut)
            *errorOut = stderrStr.isEmpty() ? QObject::tr("claude CLI failed.") : stderrStr;
        return false;
    }
    if (!AiNamer::parseAiJson(stdoutStr, out)) {
        if (errorOut) *errorOut = QObject::tr("Could not parse AI JSON returned by claude.");
        return false;
    }
    out->usedProvider = QStringLiteral("Claude CLI");
    return true;
}

bool callCodexCli(const QString &prompt, const QString &model, AiSuggestion *out, QString *errorOut) {
    const QString codex = Archiver::findExecutable(QStringLiteral("codex"));
    if (codex.isEmpty()) {
        if (errorOut) *errorOut = QObject::tr("codex CLI not found.");
        return false;
    }
    QStringList args{
        QStringLiteral("exec"),
        QStringLiteral("--ephemeral"),
        QStringLiteral("--skip-git-repo-check"),
    };
    if (!model.trimmed().isEmpty())
        args << QStringLiteral("-m") << model.trimmed();
    args << QStringLiteral("-");

    QString stdoutStr, stderrStr;
    if (!runTextProcess(codex, args, prompt.toUtf8(), 45000, &stdoutStr, &stderrStr)) {
        if (errorOut)
            *errorOut = stderrStr.isEmpty() ? QObject::tr("codex CLI failed.") : stderrStr;
        return false;
    }
    if (!AiNamer::parseAiJson(stdoutStr, out)) {
        if (errorOut) *errorOut = QObject::tr("Could not parse AI JSON returned by codex.");
        return false;
    }
    out->usedProvider = QStringLiteral("Codex CLI");
    return true;
}

QString firstLocalOllamaModel() {
    QJsonDocument doc;
    QString err;
    if (!httpGetJson(QStringLiteral("http://127.0.0.1:11434/api/tags"), 1500, &doc, &err))
        return {};
    const QJsonArray models = doc.object().value(QStringLiteral("models")).toArray();
    if (models.isEmpty())
        return {};
    return models.first().toObject().value(QStringLiteral("name")).toString().trimmed();
}

} // namespace

QString AiNamer::extractDocumentText(const QList<PageItem> &pages, const QString &unmodifiedPdf,
                                     const QString &ocrLang, QString *errorOut) {
    if (pages.isEmpty()) {
        if (errorOut) *errorOut = QObject::tr("No pages available for AI analysis.");
        return {};
    }

    if (!unmodifiedPdf.isEmpty() && QFileInfo::exists(unmodifiedPdf)) {
        const QString pdftotext = Archiver::findExecutable(QStringLiteral("pdftotext"));
        if (!pdftotext.isEmpty()) {
            QString out, err;
            if (runTextProcess(pdftotext, {QStringLiteral("-f"), QStringLiteral("1"),
                                           QStringLiteral("-l"), QStringLiteral("2"),
                                           unmodifiedPdf, QStringLiteral("-")},
                               {}, 15000, &out, &err)) {
                const QString trimmed = out.trimmed();
                if (trimmed.size() >= 40)
                    return trimmed.left(3000);
            }
        }
    }

    const QString tesseract = Archiver::findExecutable(QStringLiteral("tesseract"));
    if (tesseract.isEmpty()) {
        if (errorOut) *errorOut = QObject::tr("tesseract was not found to read scanned text.");
        return {};
    }

    const QString lang = ocrLang.trimmed().isEmpty() ? Archiver::detectDefaultOcrLang() : ocrLang.trimmed();
    QTemporaryDir tempDir;
    QStringList collected;

    const int maxPages = qMin(pages.size(), 2);
    for (int i = 0; i < maxPages; ++i) {
        const PageItem &page = pages.at(i);
        QString imgPath = page.imagePath;
        const int normRot = ((page.rotation % 360) + 360) % 360;
        if (normRot != 0) {
            QImage img(page.imagePath);
            if (!img.isNull()) {
                QTransform tr;
                tr.rotate(normRot);
                img = img.transformed(tr, Qt::SmoothTransformation);
                const QString rotatedPath = tempDir.filePath(QStringLiteral("rot_%1.png").arg(i));
                if (img.save(rotatedPath, "PNG"))
                    imgPath = rotatedPath;
            }
        }

        QString out, err;
        if (runTextProcess(tesseract, {imgPath, QStringLiteral("stdout"), QStringLiteral("-l"), lang},
                           {}, 30000, &out, &err)) {
            const QString trimmed = out.trimmed();
            if (!trimmed.isEmpty())
                collected.append(trimmed);
        }

        if (collected.join(QLatin1Char('\n')).size() >= 300)
            break;
    }

    const QString combined = collected.join(QStringLiteral("\n\n")).trimmed().left(3000);
    if (combined.isEmpty() && errorOut)
        *errorOut = QObject::tr("Could not extract readable text from the document.");
    return combined;
}

bool AiNamer::parseAiJson(const QString &raw, AiSuggestion *out) {
    if (!out)
        return false;

    QString text = raw.trimmed();
    // Strip optional ```json ... ``` fences.
    text.remove(QRegularExpression(QStringLiteral(R"re(^```(?:json)?\s*)re"), QRegularExpression::CaseInsensitiveOption));
    text.remove(QRegularExpression(QStringLiteral(R"re(\s*```$)re")));

    const int start = text.indexOf(QLatin1Char('{'));
    const int end = text.lastIndexOf(QLatin1Char('}'));
    if (start < 0 || end <= start)
        return false;

    const QByteArray jsonBytes = text.mid(start, end - start + 1).toUtf8();
    const QJsonDocument doc = QJsonDocument::fromJson(jsonBytes);
    if (!doc.isObject())
        return false;

    const QJsonObject obj = doc.object();
    QString date = obj.value(QStringLiteral("date")).toString().trimmed();
    static const QRegularExpression dateRe(QStringLiteral(R"re(^\d{4}-\d{2}-\d{2}$)re"));
    if (!dateRe.match(date).hasMatch())
        date.clear();

    QString title = obj.value(QStringLiteral("title")).toString();
    if (title.trimmed().isEmpty())
        title = obj.value(QStringLiteral("subject")).toString();
    title = Archiver::sanitizeSegment(title);

    QString party = obj.value(QStringLiteral("party")).toString();
    if (party.trimmed().isEmpty())
        party = obj.value(QStringLiteral("sender")).toString();
    party = Archiver::sanitizeSegment(party);

    if (date.isEmpty() && title.isEmpty() && party.isEmpty())
        return false;

    out->date = date;
    out->title = title;
    out->party = party;
    return true;
}

bool AiNamer::suggestMetadata(const QString &docText, const AiConfig &cfg,
                              AiSuggestion *out, QString *errorOut) {
    if (!out)
        return false;

    const QString prompt = buildPrompt(docText);
    const QString provider = cfg.provider.trimmed().isEmpty() ? QStringLiteral("auto") : cfg.provider.trimmed();

    if (provider == QStringLiteral("openai")) {
        const QString endpoint = cfg.endpoint.trimmed().isEmpty()
                                     ? QStringLiteral("http://127.0.0.1:11434/v1")
                                     : cfg.endpoint.trimmed();
        if (callOpenAiApi(prompt, endpoint, cfg.model, cfg.apiKey, out, errorOut)) {
            out->usedProvider = endpoint.contains(QStringLiteral("11434"))
                                    ? QStringLiteral("Ollama")
                                    : QStringLiteral("OpenAI API");
            return true;
        }
        return false;
    }
    if (provider == QStringLiteral("claude"))
        return callClaudeCli(prompt, cfg.model, out, errorOut);
    if (provider == QStringLiteral("codex"))
        return callCodexCli(prompt, cfg.model, out, errorOut);

    // Auto mode: configured HTTP endpoint -> local Ollama -> claude CLI -> codex CLI.
    QStringList failures;
    if (!cfg.endpoint.trimmed().isEmpty()) {
        QString err;
        if (callOpenAiApi(prompt, cfg.endpoint, cfg.model, cfg.apiKey, out, &err)) {
            out->usedProvider = QStringLiteral("OpenAI API");
            return true;
        }
        failures.append(QStringLiteral("API: %1").arg(err));
    } else {
        const QString ollamaModel = cfg.model.trimmed().isEmpty() ? firstLocalOllamaModel() : cfg.model.trimmed();
        if (!ollamaModel.isEmpty()) {
            QString err;
            if (callOpenAiApi(prompt, QStringLiteral("http://127.0.0.1:11434/v1"), ollamaModel, {}, out, &err)) {
                out->usedProvider = QStringLiteral("Ollama (%1)").arg(ollamaModel);
                return true;
            }
            failures.append(QStringLiteral("Ollama: %1").arg(err));
        }
    }

    {
        QString err;
        if (callClaudeCli(prompt, cfg.model, out, &err))
            return true;
        failures.append(QStringLiteral("Claude: %1").arg(err));
    }
    {
        QString err;
        if (callCodexCli(prompt, cfg.model, out, &err))
            return true;
        failures.append(QStringLiteral("Codex: %1").arg(err));
    }

    if (errorOut) {
        *errorOut = QObject::tr("No AI provider succeeded (%1). Configure an AI provider or API endpoint in Settings.")
                        .arg(failures.join(QStringLiteral("; ")));
    }
    return false;
}
