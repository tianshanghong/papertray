#include "ainamer.h"

#include <QDir>
#include <QEventLoop>
#include <QFile>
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
                    int timeoutMs, QString *stdoutOut, QString *stderrOut,
                    const QProcessEnvironment *customEnv = nullptr) {
    QProcess proc;
    proc.setProcessEnvironment(customEnv ? *customEnv : Archiver::enrichedEnvironment());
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

// Omarchy declares agent CLIs as lazy mise shims in /etc/mise/conf.d/omarchy-tools.toml,
// so shims exist on PATH even for tools not installed. Resolve through `mise which`
// to confirm an actual binary exists without triggering surprise installs or updates.
QString resolveAgentExecutable(const QString &name) {
    const QString found = Archiver::findExecutable(name);
    if (found.isEmpty())
        return {};

    const QString canonical = QFileInfo(found).canonicalFilePath();
    const bool isMiseShim = canonical.endsWith(QStringLiteral("/mise"))
                         || found.contains(QStringLiteral("/mise/shims/"))
                         || found.contains(QStringLiteral("/mise/command-wrappers/"));
    if (!isMiseShim)
        return found;

    const QString mise = Archiver::findExecutable(QStringLiteral("mise"));
    if (mise.isEmpty())
        return {};

    QString out, err;
    if (!runTextProcess(mise, {QStringLiteral("which"), name}, {}, 3000, &out, &err))
        return {};

    const QString resolved = out.trimmed().split(QLatin1Char('\n'), Qt::SkipEmptyParts).value(0).trimmed();
    if (resolved.isEmpty())
        return {};

    const QFileInfo info(resolved);
    return (info.exists() && info.isExecutable()) ? resolved : QString();
}

void applyOmarchyAccountHome(QProcessEnvironment &env, const QString &agent) {
    QString envVar;
    if (agent == QStringLiteral("claude"))
        envVar = QStringLiteral("CLAUDE_CONFIG_DIR");
    else if (agent == QStringLiteral("codex"))
        envVar = QStringLiteral("CODEX_HOME");
    else
        return;

    if (!env.value(envVar).trimmed().isEmpty())
        return;

    const QString helper = Archiver::findExecutable(QStringLiteral("omarchy-agent-account-home"));
    if (helper.isEmpty())
        return;

    QString out, err;
    if (runTextProcess(helper, {agent}, {}, 3000, &out, &err, &env)) {
        const QString homeDir = out.trimmed();
        if (!homeDir.isEmpty())
            env.insert(envVar, homeDir);
    }
}

bool extractSuggestionFromObject(const QJsonObject &obj, AiSuggestion *out) {
    if (!out)
        return false;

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

bool callAgyCli(const QString &prompt, const QString &model, AiSuggestion *out, QString *errorOut) {
    const QString agy = resolveAgentExecutable(QStringLiteral("agy"));
    if (agy.isEmpty()) {
        if (errorOut) *errorOut = QObject::tr("agy CLI not found or not installed.");
        return false;
    }

    static const QString kSchema = QStringLiteral(
        R"({"type":"object","properties":{"date":{"type":"string"},"title":{"type":"string"},"party":{"type":"string"}},"required":["date","title","party"]})");
    QStringList args{
        QStringLiteral("--output-format"), QStringLiteral("json"),
        QStringLiteral("--disable-slash-commands"),
        QStringLiteral("--print-timeout"), QStringLiteral("75s"),
        QStringLiteral("--json-schema"), kSchema,
    };
    if (!model.trimmed().isEmpty())
        args << QStringLiteral("--model") << model.trimmed();
    args << (QStringLiteral("--print=") + prompt);

    QString stdoutStr, stderrStr;
    if (!runTextProcess(agy, args, {}, 90000, &stdoutStr, &stderrStr)) {
        AiSuggestion dummy;
        QString parsedErr;
        if (!stdoutStr.trimmed().isEmpty() && !AiNamer::parseAgyEnvelope(stdoutStr, &dummy, &parsedErr) && !parsedErr.isEmpty()) {
            if (errorOut) *errorOut = parsedErr;
        } else if (errorOut) {
            *errorOut = stderrStr.isEmpty() ? QObject::tr("agy CLI failed.") : stderrStr;
        }
        return false;
    }

    if (!AiNamer::parseAgyEnvelope(stdoutStr, out, errorOut))
        return false;
    out->usedProvider = QStringLiteral("Antigravity CLI (agy)");
    return true;
}

bool callClaudeCli(const QString &prompt, const QString &model, AiSuggestion *out, QString *errorOut) {
    const QString claude = resolveAgentExecutable(QStringLiteral("claude"));
    if (claude.isEmpty()) {
        if (errorOut) *errorOut = QObject::tr("claude CLI not found or not installed.");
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

    QProcessEnvironment env = Archiver::enrichedEnvironment();
    applyOmarchyAccountHome(env, QStringLiteral("claude"));

    QString stdoutStr, stderrStr;
    if (!runTextProcess(claude, args, prompt.toUtf8(), 45000, &stdoutStr, &stderrStr, &env)) {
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
    const QString codex = resolveAgentExecutable(QStringLiteral("codex"));
    if (codex.isEmpty()) {
        if (errorOut) *errorOut = QObject::tr("codex CLI not found or not installed.");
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

    QProcessEnvironment env = Archiver::enrichedEnvironment();
    applyOmarchyAccountHome(env, QStringLiteral("codex"));

    QString stdoutStr, stderrStr;
    if (!runTextProcess(codex, args, prompt.toUtf8(), 45000, &stdoutStr, &stderrStr, &env)) {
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

    return extractSuggestionFromObject(doc.object(), out);
}

bool AiNamer::parseAgyEnvelope(const QString &raw, AiSuggestion *out, QString *errorOut) {
    if (!out)
        return false;

    const QString trimmed = raw.trimmed();
    const int start = trimmed.indexOf(QLatin1Char('{'));
    const int end = trimmed.lastIndexOf(QLatin1Char('}'));
    if (start < 0 || end <= start) {
        if (errorOut) *errorOut = QObject::tr("Could not parse AI metadata returned by agy.");
        return false;
    }

    const QJsonDocument doc = QJsonDocument::fromJson(trimmed.mid(start, end - start + 1).toUtf8());
    if (!doc.isObject()) {
        if (errorOut) *errorOut = QObject::tr("Could not parse AI metadata returned by agy.");
        return false;
    }

    const QJsonObject root = doc.object();
    const QString status = root.value(QStringLiteral("status")).toString().trimmed();
    QString errMsg;
    const QJsonValue errVal = root.value(QStringLiteral("error"));
    if (errVal.isString())
        errMsg = errVal.toString().trimmed();
    else if (errVal.isObject())
        errMsg = errVal.toObject().value(QStringLiteral("message")).toString().trimmed();

    if (!errMsg.isEmpty() || (!status.isEmpty() && status.compare(QStringLiteral("SUCCESS"), Qt::CaseInsensitive) != 0)) {
        if (errorOut) {
            *errorOut = !errMsg.isEmpty()
                            ? errMsg
                            : QObject::tr("agy returned status: %1").arg(status);
        }
        return false;
    }

    if (root.value(QStringLiteral("structured_output")).isObject()) {
        if (extractSuggestionFromObject(root.value(QStringLiteral("structured_output")).toObject(), out))
            return true;
    }

    if (root.value(QStringLiteral("response")).isString()) {
        if (AiNamer::parseAiJson(root.value(QStringLiteral("response")).toString(), out))
            return true;
    }

    if (extractSuggestionFromObject(root, out))
        return true;

    if (errorOut) *errorOut = QObject::tr("Could not parse AI metadata returned by agy.");
    return false;
}

QString AiNamer::normalizeAgentId(const QString &raw) {
    const QString token = raw.trimmed().toLower();
    if (token == QStringLiteral("agy") || token == QStringLiteral("antigravity") ||
        token == QStringLiteral("antigravity-cli") || token == QStringLiteral("gemini") ||
        token == QStringLiteral("gemini-cli")) {
        return QStringLiteral("agy");
    }
    if (token == QStringLiteral("claude") || token == QStringLiteral("claude-code"))
        return QStringLiteral("claude");
    if (token == QStringLiteral("codex"))
        return QStringLiteral("codex");
    if (token == QStringLiteral("local"))
        return QStringLiteral("ollama");
    return token;
}

OmarchyAgentContext AiNamer::readOmarchyContext(const QString &defaultsAgentFile,
                                                const QString &omarchyAgentsStateDir) {
    OmarchyAgentContext ctx;

    const QString defaultsPath = defaultsAgentFile.trimmed().isEmpty()
                                     ? QDir::homePath() + QStringLiteral("/.config/omarchy/defaults/agent")
                                     : defaultsAgentFile.trimmed();
    QFile defFile(defaultsPath);
    if (defFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
        while (!defFile.atEnd()) {
            const QString line = QString::fromUtf8(defFile.readLine()).trimmed();
            if (!line.isEmpty()) {
                ctx.defaultAgent = normalizeAgentId(line);
                break;
            }
        }
    }

    QString stateDir = omarchyAgentsStateDir.trimmed();
    if (stateDir.isEmpty()) {
        const QString xdgState = qEnvironmentVariable("XDG_STATE_HOME").trimmed();
        const QString baseState = xdgState.isEmpty() ? QDir::homePath() + QStringLiteral("/.local/state") : xdgState;
        stateDir = baseState + QStringLiteral("/omarchy/agents");
    }

    QFile orderFile(QDir(stateDir).filePath(QStringLiteral("order.json")));
    if (orderFile.open(QIODevice::ReadOnly)) {
        const QJsonDocument doc = QJsonDocument::fromJson(orderFile.readAll());
        if (doc.isArray()) {
            for (const QJsonValue &val : doc.array()) {
                const QString normalized = normalizeAgentId(val.toString());
                if (!normalized.isEmpty() && !ctx.panelOrder.contains(normalized))
                    ctx.panelOrder.append(normalized);
            }
        }
    }

    static const QStringList cliIds{
        QStringLiteral("agy"),
        QStringLiteral("claude"),
        QStringLiteral("codex"),
    };
    const QDir usageDir(QDir(stateDir).filePath(QStringLiteral("usage")));
    for (const QString &id : cliIds) {
        QFile usageFile(usageDir.filePath(id + QStringLiteral(".json")));
        if (usageFile.open(QIODevice::ReadOnly)) {
            const QJsonDocument doc = QJsonDocument::fromJson(usageFile.readAll());
            if (doc.isObject()) {
                const QJsonValue readyVal = doc.object().value(QStringLiteral("ready"));
                if (readyVal.isBool())
                    ctx.readyState.insert(id, readyVal.toBool());
            }
        }
    }

    return ctx;
}

QStringList AiNamer::autoProviderOrder(const AiConfig &cfg, const OmarchyAgentContext &ctx) {
    auto isSupportedCli = [](const QString &id) {
        return id == QStringLiteral("agy") || id == QStringLiteral("claude") || id == QStringLiteral("codex");
    };

    QStringList order;
    auto appendUnique = [&](const QString &id) {
        if (!id.isEmpty() && !order.contains(id))
            order.append(id);
    };

    const bool hasExplicitEndpoint = !cfg.endpoint.trimmed().isEmpty();
    if (hasExplicitEndpoint)
        appendUnique(QStringLiteral("openai"));

    for (const QString &rawId : ctx.panelOrder) {
        const QString id = normalizeAgentId(rawId);
        if (isSupportedCli(id) || (id == QStringLiteral("ollama") && !hasExplicitEndpoint))
            appendUnique(id);
    }

    const QString defId = normalizeAgentId(ctx.defaultAgent);
    if (isSupportedCli(defId))
        appendUnique(defId);

    if (!hasExplicitEndpoint)
        appendUnique(QStringLiteral("ollama"));

    static const QStringList fallbackClis{
        QStringLiteral("agy"),
        QStringLiteral("claude"),
        QStringLiteral("codex"),
    };
    QStringList readyBucket;
    QStringList unknownBucket;
    QStringList unreadyBucket;
    for (const QString &id : fallbackClis) {
        if (order.contains(id))
            continue;
        if (!ctx.readyState.contains(id))
            unknownBucket.append(id);
        else if (ctx.readyState.value(id))
            readyBucket.append(id);
        else
            unreadyBucket.append(id);
    }

    for (const QString &id : readyBucket)
        appendUnique(id);
    for (const QString &id : unknownBucket)
        appendUnique(id);
    for (const QString &id : unreadyBucket)
        appendUnique(id);

    return order;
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
    if (provider == QStringLiteral("agy"))
        return callAgyCli(prompt, cfg.model, out, errorOut);
    if (provider == QStringLiteral("claude"))
        return callClaudeCli(prompt, cfg.model, out, errorOut);
    if (provider == QStringLiteral("codex"))
        return callCodexCli(prompt, cfg.model, out, errorOut);

    // Auto mode: explicit API endpoint (if any) -> Omarchy order/default/ready CLIs & local Ollama.
    QStringList failures;
    const QStringList order = autoProviderOrder(cfg, readOmarchyContext());
    for (const QString &step : order) {
        if (step == QStringLiteral("openai")) {
            QString err;
            if (callOpenAiApi(prompt, cfg.endpoint, cfg.model, cfg.apiKey, out, &err)) {
                out->usedProvider = QStringLiteral("OpenAI API");
                return true;
            }
            failures.append(QStringLiteral("API: %1").arg(err));
        } else if (step == QStringLiteral("ollama")) {
            const QString detectedModel = firstLocalOllamaModel();
            if (!detectedModel.isEmpty()) {
                const QString ollamaModel = cfg.model.trimmed().isEmpty() ? detectedModel : cfg.model.trimmed();
                QString err;
                if (callOpenAiApi(prompt, QStringLiteral("http://127.0.0.1:11434/v1"), ollamaModel, {}, out, &err)) {
                    out->usedProvider = QStringLiteral("Ollama (%1)").arg(ollamaModel);
                    return true;
                }
                failures.append(QStringLiteral("Ollama: %1").arg(err));
            }
        } else if (step == QStringLiteral("agy")) {
            QString err;
            if (callAgyCli(prompt, cfg.model, out, &err))
                return true;
            failures.append(QStringLiteral("agy: %1").arg(err));
        } else if (step == QStringLiteral("claude")) {
            QString err;
            if (callClaudeCli(prompt, cfg.model, out, &err))
                return true;
            failures.append(QStringLiteral("Claude: %1").arg(err));
        } else if (step == QStringLiteral("codex")) {
            QString err;
            if (callCodexCli(prompt, cfg.model, out, &err))
                return true;
            failures.append(QStringLiteral("Codex: %1").arg(err));
        }
    }

    if (errorOut) {
        *errorOut = QObject::tr("No AI provider succeeded (%1). Configure an AI provider or API endpoint in Settings.")
                        .arg(failures.join(QStringLiteral("; ")));
    }
    return false;
}
