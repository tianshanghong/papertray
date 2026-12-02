#include "ainamer.h"
#include "enhancer.h"

#include <QDateTime>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QMutexLocker>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QObject>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <QTransform>
#include <QUrl>

#include <algorithm>
#include <atomic>
#include <thread>

namespace {

const QRegularExpression &dateRegex() {
    static const QRegularExpression re(QStringLiteral(R"re(^\d{4}-\d{2}-\d{2}$)re"));
    return re;
}

bool runTextProcess(const QString &program, const QStringList &args, const QByteArray &stdinData,
                    int timeoutMs, QString *stdoutOut, QString *stderrOut,
                    const QProcessEnvironment *customEnv = nullptr,
                    const QString &workingDir = {}) {
    QProcess proc;
    proc.setProcessEnvironment(customEnv ? *customEnv : Archiver::enrichedEnvironment());
    if (!workingDir.isEmpty())
        proc.setWorkingDirectory(workingDir);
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

QString subfolderPromptBlock(const QStringList &availableSubfolders) {
    QStringList clean;
    clean.reserve(qMin(200, availableSubfolders.size()));
    for (const QString &f : availableSubfolders) {
        const QString t = f.trimmed();
        if (!t.isEmpty() && !clean.contains(t)) {
            clean.append(t);
            if (clean.size() >= 200)
                break;
        }
    }
    if (clean.isEmpty())
        return {};
    return QStringLiteral("\nAvailable archive folders (exact relative paths):\n- %1\n")
        .arg(clean.join(QStringLiteral("\n- ")));
}

QString subfolderFieldPrompt(const QString &indent) {
    return QStringLiteral(",\n%1\"subfolder\": \"exact relative folder path from Available archive folders that best fits this document, else empty string\"")
        .arg(indent);
}

QString subfolderRoutingRules() {
    return QStringLiteral(
        "\n- For subfolder, choose the single MOST APPROPRIATE exact path from Available archive folders when confident; otherwise return empty string."
        "\n- Prefer a deeper child folder (e.g. \"Medical/Dental\" or \"Taxes/2025\") ONLY when the document specifically matches that child's topic, party, or year."
        "\n- Do NOT force a document into an ill-fitting leaf folder: if it fits a broader category (e.g. \"Medical\" or \"Taxes\") without clearly matching any child folder, choose that parent folder instead."
        "\n- Never invent folder paths that are not listed in Available archive folders.");
}

QString recentPartiesPromptBlock(const QStringList &knownParties) {
    QStringList clean;
    clean.reserve(qMin(20, knownParties.size()));
    for (const QString &raw : knownParties) {
        const QString sanitized = raw.simplified();
        if (sanitized.isEmpty())
            continue;
        const bool seen = std::any_of(clean.cbegin(), clean.cend(), [&](const QString &existing) {
            return existing.compare(sanitized, Qt::CaseInsensitive) == 0;
        });
        if (!seen) {
            clean.append(sanitized);
            if (clean.size() >= 20)
                break;
        }
    }
    if (clean.isEmpty())
        return {};
    return QStringLiteral(
        "\nPreviously used party names (reuse exact spelling ONLY when the document is from that same organization or person):\n- %1\n")
        .arg(clean.join(QStringLiteral("\n- ")));
}

QString recentPartiesRule() {
    return QStringLiteral(
        "\n- If the document is clearly from one of the Previously used party names (including abbreviations, variants, or branch names), "
        "reuse that exact spelling verbatim; otherwise extract the new party name normally and never force an unrelated name from the list.");
}

} // namespace

QString AiNamer::buildMetadataPrompt(const QString &docText, const QStringList &availableSubfolders,
                                     const QStringList &knownParties) {
    const QString folderBlock = subfolderPromptBlock(availableSubfolders);
    const QString folderField = folderBlock.isEmpty() ? QString() : subfolderFieldPrompt(QStringLiteral("  "));
    const QString folderRule = folderBlock.isEmpty() ? QString() : subfolderRoutingRules();
    const QString partyBlock = recentPartiesPromptBlock(knownParties);
    const QString partyRule = partyBlock.isEmpty() ? QString() : recentPartiesRule();
    const QString contextBlocks = partyBlock + folderBlock;
    return QStringLiteral(
               "Extract filing metadata from the scanned letter or contract text below.\n"
               "Return ONLY a single JSON object with these exact keys:\n"
               "{\n"
               "  \"date\": \"YYYY-MM-DD or empty string if unclear\",\n"
               "  \"title\": \"concise 2-5 word document title in the document's primary language\",\n"
               "  \"party\": \"short brand or organization name (1-3 words, no legal suffixes) in the document's primary language\"%1\n"
               "}\n"
               "Rules:\n"
               "- No markdown code fences, no explanation, no file extension, no underscores.\n"
               "- Prefer the document/issue/effective date over unrelated historical dates.\n"
               "- Keep title concise without repeating the party name or date.\n"
               "- For party, use the short common/brand name without legal suffixes, branch names, or addresses "
               "(e.g. \"Charles Schwab & Co., Inc.\" -> \"Charles Schwab\", \"JPMorgan Chase Bank, N.A.\" -> \"Chase\", "
               "\"招商银行股份有限公司北京分行\" -> \"招商银行\").%2%3\n%4\n"
               "Document text:\n---\n%5\n---")
        .arg(folderField, partyRule, folderRule, contextBlocks, docText.left(3000));
}

QString AiNamer::buildSplitPrompt(const QStringList &pageTexts, const QStringList &availableSubfolders,
                                  const QStringList &knownParties) {
    QStringList blocks;
    const int limit = qMin(pageTexts.size(), 30);
    for (int i = 0; i < limit; ++i) {
        const QString txt = pageTexts.at(i).trimmed().left(600);
        blocks.append(QStringLiteral("Page %1:\n%2")
                          .arg(i + 1)
                          .arg(txt.isEmpty() ? QStringLiteral("(blank or unreadable page)") : txt));
    }

    const QString folderBlock = subfolderPromptBlock(availableSubfolders);
    const QString folderField = folderBlock.isEmpty() ? QString() : subfolderFieldPrompt(QStringLiteral("      "));
    const QString folderRule = folderBlock.isEmpty() ? QString() : subfolderRoutingRules();
    const QString partyBlock = recentPartiesPromptBlock(knownParties);
    const QString partyRule = partyBlock.isEmpty() ? QString() : recentPartiesRule();
    const QString contextBlocks = partyBlock + folderBlock;

    return QStringLiteral(
               "You are given OCR text previews from %1 scanned pages stacked together.\n"
               "Group consecutive pages that belong to the same letter, bill, receipt, or contract, "
               "and start a new document ONLY where a clearly distinct document begins.\n"
               "Return ONLY a single JSON object:\n"
               "{\n"
               "  \"documents\": [\n"
               "    {\n"
               "      \"start_page\": 1,\n"
               "      \"date\": \"YYYY-MM-DD or empty string if unclear\",\n"
               "      \"title\": \"concise 2-5 word document title in that document's primary language\",\n"
               "      \"party\": \"short brand or organization name (1-3 words, no legal suffixes) in that document's primary language\"%2\n"
               "    }\n"
               "  ]\n"
               "}\n"
               "Rules:\n"
               "- Always start with start_page 1, strictly increasing.\n"
               "- Keep continuation pages in the same document when unsure.\n"
               "- For party, use the short common/brand name without legal suffixes, branch names, or addresses "
               "(e.g. \"Charles Schwab & Co., Inc.\" -> \"Charles Schwab\", \"JPMorgan Chase Bank, N.A.\" -> \"Chase\").%3%4\n"
               "- No markdown code fences, no explanation, no file extension, no underscores.\n%5\n"
               "%6")
        .arg(limit)
        .arg(folderField, partyRule, folderRule, contextBlocks, blocks.join(QStringLiteral("\n\n")));
}

namespace {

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

bool callOpenAiRaw(const QString &prompt, const QString &endpoint, const QString &model,
                   const QString &apiKey, QString *contentOut, QString *errorOut) {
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
    if (contentOut) {
        *contentOut = choices.first().toObject()
                          .value(QStringLiteral("message")).toObject()
                          .value(QStringLiteral("content")).toString();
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

QMutex g_agyModelMutex;
bool g_agyModelProbed = false;
QString g_agyFastModel;

QString agyFastModelCachePath() {
    QString cacheDir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    if (cacheDir.trimmed().isEmpty())
        cacheDir = QDir::homePath() + QStringLiteral("/.cache/papertray");
    return QDir(cacheDir).filePath(QStringLiteral("agy-fast-model.txt"));
}

void invalidateFastAgyModelCache() {
    QMutexLocker lock(&g_agyModelMutex);
    g_agyModelProbed = false;
    g_agyFastModel.clear();
    QFile::remove(agyFastModelCachePath());
}

QString cachedFastAgyModel(const QString &agyExe) {
    {
        QMutexLocker lock(&g_agyModelMutex);
        if (g_agyModelProbed)
            return g_agyFastModel;

        const QFileInfo info(agyFastModelCachePath());
        if (info.exists() && info.lastModified().secsTo(QDateTime::currentDateTime()) < 86400) {
            QFile f(info.filePath());
            if (f.open(QIODevice::ReadOnly | QIODevice::Text)) {
                const QString val = QString::fromUtf8(f.readAll()).trimmed();
                if (!val.isEmpty() && val != QStringLiteral("__none__")) {
                    g_agyFastModel = val;
                    g_agyModelProbed = true;
                    return g_agyFastModel;
                }
            }
        }
    }

    QString out, err;
    QString picked;
    if (runTextProcess(agyExe, {QStringLiteral("models")}, {}, 15000, &out, &err, nullptr, QDir::tempPath()))
        picked = AiNamer::pickFastAgyModel(out);

    const QString cacheFile = agyFastModelCachePath();
    if (!picked.isEmpty()) {
        QDir().mkpath(QFileInfo(cacheFile).absolutePath());
        const QString cacheTmp = cacheFile + QStringLiteral(".%1.tmp").arg(QDateTime::currentMSecsSinceEpoch());
        QFile f(cacheTmp);
        if (f.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
            const QByteArray data = picked.toUtf8();
            if (f.write(data) == data.size() && f.flush()) {
                f.close();
                QFile::remove(cacheFile);
                if (!QFile::rename(cacheTmp, cacheFile))
                    QFile::remove(cacheTmp);
            } else {
                f.close();
                QFile::remove(cacheTmp);
            }
        }
    }

    QMutexLocker lock(&g_agyModelMutex);
    g_agyFastModel = picked;
    g_agyModelProbed = !picked.isEmpty();
    return g_agyFastModel;
}

QString stripCodeFences(const QString &raw) {
    static const QRegularExpression openFenceRe(
        QStringLiteral(R"re(^```(?:json)?\s*)re"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression closeFenceRe(QStringLiteral(R"re(\s*```$)re"));
    QString text = raw.trimmed();
    text.remove(openFenceRe);
    text.remove(closeFenceRe);
    return text.trimmed();
}

bool extractJsonObject(const QString &raw, QJsonObject *objOut) {
    if (!objOut)
        return false;
    const QString text = stripCodeFences(raw);
    const QJsonDocument directDoc = QJsonDocument::fromJson(text.toUtf8());
    if (directDoc.isObject()) {
        *objOut = directDoc.object();
        return true;
    }

    int depth = 0;
    int start = -1;
    bool inString = false;
    bool escaped = false;
    for (int i = 0; i < text.size(); ++i) {
        const QChar ch = text.at(i);
        if (inString) {
            if (escaped) {
                escaped = false;
            } else if (ch == QLatin1Char('\\')) {
                escaped = true;
            } else if (ch == QLatin1Char('"')) {
                inString = false;
            }
            continue;
        }
        if (ch == QLatin1Char('"')) {
            if (depth > 0)
                inString = true;
        } else if (ch == QLatin1Char('{')) {
            if (depth == 0)
                start = i;
            ++depth;
        } else if (ch == QLatin1Char('}') && depth > 0) {
            --depth;
            if (depth == 0 && start >= 0) {
                const QJsonDocument doc = QJsonDocument::fromJson(text.mid(start, i - start + 1).toUtf8());
                if (doc.isObject()) {
                    *objOut = doc.object();
                    return true;
                }
                start = -1;
            }
        }
    }
    return false;
}

bool agyEnvelopeHasError(const QString &raw, QString *errorOut) {
    QJsonObject root;
    if (!extractJsonObject(raw, &root))
        return false;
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
        return true;
    }
    return false;
}

bool runAgyRaw(const QString &prompt, const QString &model,
               QString *stdoutOut, QString *errorOut) {
    const QString agy = resolveAgentExecutable(QStringLiteral("agy"));
    if (agy.isEmpty()) {
        if (errorOut) *errorOut = QObject::tr("agy CLI not found or not installed.");
        return false;
    }

    QString effectiveModel = model.trimmed();
    bool autoPicked = false;
    if (effectiveModel.isEmpty()) {
        effectiveModel = cachedFastAgyModel(agy);
        autoPicked = !effectiveModel.isEmpty();
    }

    auto execOnce = [&](const QString &m, QString *outStr, QString *errStr) {
        QStringList args{
            QStringLiteral("--output-format"), QStringLiteral("json"),
            QStringLiteral("--disable-slash-commands"),
            QStringLiteral("--print-timeout"), QStringLiteral("45s"),
        };
        if (!m.isEmpty())
            args << QStringLiteral("--model") << m;
        args << (QStringLiteral("--print=") + prompt);
        return runTextProcess(agy, args, {}, 60000, outStr, errStr, nullptr, QDir::tempPath());
    };

    QString outStr, stderrStr;
    const bool ok = execOnce(effectiveModel, &outStr, &stderrStr);
    QString envErr;
    const bool hasEnvErr = agyEnvelopeHasError(outStr, &envErr);

    if (autoPicked && (!ok || hasEnvErr)) {
        // Cached fast model may no longer exist or be allowed; invalidate and retry once with agy's default.
        invalidateFastAgyModelCache();
        QString retryOut, retryErr;
        if (execOnce({}, &retryOut, &retryErr)) {
            QString retryEnvErr;
            if (!agyEnvelopeHasError(retryOut, &retryEnvErr)) {
                if (stdoutOut) *stdoutOut = retryOut;
                return true;
            }
            if (errorOut) *errorOut = retryEnvErr;
            return false;
        }
        if (errorOut) {
            QString parsed;
            *errorOut = agyEnvelopeHasError(retryOut, &parsed)
                            ? parsed
                            : (retryErr.isEmpty() ? QObject::tr("agy CLI failed.") : retryErr);
        }
        return false;
    }

    if (!ok) {
        if (errorOut)
            *errorOut = hasEnvErr ? envErr : (stderrStr.isEmpty() ? QObject::tr("agy CLI failed.") : stderrStr);
        return false;
    }
    if (hasEnvErr) {
        if (errorOut) *errorOut = envErr;
        return false;
    }
    if (stdoutOut)
        *stdoutOut = outStr;
    return true;
}

bool runClaudeRaw(const QString &prompt, const QString &model, QString *stdoutOut, QString *errorOut) {
    const QString claude = resolveAgentExecutable(QStringLiteral("claude"));
    if (claude.isEmpty()) {
        if (errorOut) *errorOut = QObject::tr("claude CLI not found or not installed.");
        return false;
    }

    QProcessEnvironment env = Archiver::enrichedEnvironment();
    applyOmarchyAccountHome(env, QStringLiteral("claude"));

    auto execOnce = [&](const QString &m, QString *outStr, QString *errStr) {
        QStringList args{
            QStringLiteral("-p"),
            QStringLiteral("--output-format"), QStringLiteral("text"),
            QStringLiteral("--no-session-persistence"),
            QStringLiteral("--effort"), QStringLiteral("low"),
            QStringLiteral("--tools"), QString(),
        };
        if (!m.isEmpty())
            args << QStringLiteral("--model") << m;
        return runTextProcess(claude, args, prompt.toUtf8(), 45000, outStr, errStr, &env, QDir::tempPath());
    };

    const QString trimmedModel = model.trimmed();
    QString outStr, stderrStr;
    if (trimmedModel.isEmpty()) {
        if (execOnce(QStringLiteral("haiku"), &outStr, &stderrStr)) {
            if (stdoutOut) *stdoutOut = outStr;
            return true;
        }
        // Fallback to --effort low without --model in case account doesn't alias haiku.
        if (execOnce({}, &outStr, &stderrStr)) {
            if (stdoutOut) *stdoutOut = outStr;
            return true;
        }
    } else if (execOnce(trimmedModel, &outStr, &stderrStr)) {
        if (stdoutOut) *stdoutOut = outStr;
        return true;
    }

    if (errorOut)
        *errorOut = stderrStr.isEmpty() ? QObject::tr("claude CLI failed.") : stderrStr;
    return false;
}

bool runCodexRaw(const QString &prompt, const QString &model, QString *stdoutOut, QString *errorOut) {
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
    if (!model.trimmed().isEmpty()) {
        args << QStringLiteral("-m") << model.trimmed();
    } else {
        args << QStringLiteral("-c") << QStringLiteral("model_reasoning_effort=\"low\"");
    }
    args << QStringLiteral("-");

    QProcessEnvironment env = Archiver::enrichedEnvironment();
    applyOmarchyAccountHome(env, QStringLiteral("codex"));

    QString outStr, stderrStr;
    if (!runTextProcess(codex, args, prompt.toUtf8(), 45000, &outStr, &stderrStr, &env, QDir::tempPath())) {
        if (errorOut)
            *errorOut = stderrStr.isEmpty() ? QObject::tr("codex CLI failed.") : stderrStr;
        return false;
    }
    if (stdoutOut)
        *stdoutOut = outStr;
    return true;
}

bool extractSuggestionFromObject(const QJsonObject &obj, AiSuggestion *out) {
    if (!out)
        return false;

    QString date = obj.value(QStringLiteral("date")).toString().trimmed();
    if (!dateRegex().match(date).hasMatch())
        date.clear();

    QString title = obj.value(QStringLiteral("title")).toString();
    if (title.trimmed().isEmpty())
        title = obj.value(QStringLiteral("subject")).toString();
    title = Archiver::sanitizeSegment(title);

    QString party = obj.value(QStringLiteral("party")).toString();
    if (party.trimmed().isEmpty())
        party = obj.value(QStringLiteral("sender")).toString();
    party = AiNamer::shortenPartyName(party);

    QString subfolder = obj.value(QStringLiteral("subfolder")).toString().trimmed();
    if (subfolder.isEmpty())
        subfolder = obj.value(QStringLiteral("folder")).toString().trimmed();

    if (date.isEmpty() && title.isEmpty() && party.isEmpty())
        return false;

    out->date = date;
    out->title = title;
    out->party = party;
    out->subfolder = subfolder;
    return true;
}

bool extractSplitsFromArray(const QJsonArray &arr, int totalPages, QList<AiDocSplit> *out) {
    if (!out || totalPages <= 0)
        return false;

    QList<AiDocSplit> items;
    for (const QJsonValue &val : arr) {
        if (!val.isObject())
            continue;
        const QJsonObject item = val.toObject();
        int sp = item.value(QStringLiteral("start_page")).toInt(-1);
        if (sp <= 0)
            sp = item.value(QStringLiteral("startPage")).toInt(-1);
        if (sp <= 0)
            sp = item.value(QStringLiteral("page")).toInt(-1);
        if (sp < 1 || sp > totalPages)
            continue;

        AiDocSplit split;
        split.startPage = sp;
        QString date = item.value(QStringLiteral("date")).toString().trimmed();
        if (dateRegex().match(date).hasMatch())
            split.date = date;
        QString title = item.value(QStringLiteral("title")).toString();
        if (title.trimmed().isEmpty())
            title = item.value(QStringLiteral("subject")).toString();
        split.title = Archiver::sanitizeSegment(title);
        QString party = item.value(QStringLiteral("party")).toString();
        if (party.trimmed().isEmpty())
            party = item.value(QStringLiteral("sender")).toString();
        split.party = AiNamer::shortenPartyName(party);
        QString subfolder = item.value(QStringLiteral("subfolder")).toString().trimmed();
        if (subfolder.isEmpty())
            subfolder = item.value(QStringLiteral("folder")).toString().trimmed();
        split.subfolder = subfolder;
        items.append(split);
    }

    if (items.isEmpty())
        return false;

    std::stable_sort(items.begin(), items.end(), [](const AiDocSplit &a, const AiDocSplit &b) {
        return a.startPage < b.startPage;
    });

    QList<AiDocSplit> deduped;
    for (const AiDocSplit &it : items) {
        if (deduped.isEmpty() || deduped.last().startPage != it.startPage)
            deduped.append(it);
    }

    if (deduped.first().startPage != 1)
        deduped.prepend(AiDocSplit{1, {}, {}, {}, {}});

    *out = deduped;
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

template <typename ParseStandardFn, typename ParseAgyFn>
bool dispatchAiRequest(const QString &prompt, const AiConfig &cfg,
                       ParseStandardFn parseStandard, ParseAgyFn parseAgy,
                       QString *usedProviderOut, QString *errorOut) {
    const QString provider = cfg.provider.trimmed().isEmpty() ? QStringLiteral("auto") : cfg.provider.trimmed();

    auto tryAgy = [&](QString *err) {
        QString raw;
        if (!runAgyRaw(prompt, cfg.model, &raw, err))
            return false;
        if (!parseAgy(raw, err))
            return false;
        if (usedProviderOut) *usedProviderOut = QStringLiteral("Antigravity CLI (agy)");
        return true;
    };
    auto tryClaude = [&](QString *err) {
        QString raw;
        if (!runClaudeRaw(prompt, cfg.model, &raw, err))
            return false;
        if (!parseStandard(raw, QStringLiteral("claude"), err))
            return false;
        if (usedProviderOut) *usedProviderOut = QStringLiteral("Claude CLI");
        return true;
    };
    auto tryCodex = [&](QString *err) {
        QString raw;
        if (!runCodexRaw(prompt, cfg.model, &raw, err))
            return false;
        if (!parseStandard(raw, QStringLiteral("codex"), err))
            return false;
        if (usedProviderOut) *usedProviderOut = QStringLiteral("Codex CLI");
        return true;
    };

    if (provider == QStringLiteral("openai")) {
        const QString endpoint = cfg.endpoint.trimmed().isEmpty()
                                     ? QStringLiteral("http://127.0.0.1:11434/v1")
                                     : cfg.endpoint.trimmed();
        QString content;
        if (!callOpenAiRaw(prompt, endpoint, cfg.model, cfg.apiKey, &content, errorOut))
            return false;
        if (!parseStandard(content, QStringLiteral("api"), errorOut))
            return false;
        if (usedProviderOut) {
            *usedProviderOut = endpoint.contains(QStringLiteral("11434"))
                                   ? QStringLiteral("Ollama")
                                   : QStringLiteral("OpenAI API");
        }
        return true;
    }
    if (provider == QStringLiteral("agy"))
        return tryAgy(errorOut);
    if (provider == QStringLiteral("claude"))
        return tryClaude(errorOut);
    if (provider == QStringLiteral("codex"))
        return tryCodex(errorOut);

    QStringList failures;
    const QStringList order = AiNamer::autoProviderOrder(cfg, AiNamer::readOmarchyContext());
    for (const QString &step : order) {
        if (step == QStringLiteral("openai")) {
            QString content, err;
            if (callOpenAiRaw(prompt, cfg.endpoint, cfg.model, cfg.apiKey, &content, &err) &&
                parseStandard(content, QStringLiteral("api"), &err)) {
                if (usedProviderOut) *usedProviderOut = QStringLiteral("OpenAI API");
                return true;
            }
            failures.append(QStringLiteral("API: %1").arg(err.isEmpty() ? QObject::tr("invalid JSON") : err));
        } else if (step == QStringLiteral("ollama")) {
            const QString detectedModel = firstLocalOllamaModel();
            if (!detectedModel.isEmpty()) {
                const QString ollamaModel = cfg.model.trimmed().isEmpty() ? detectedModel : cfg.model.trimmed();
                QString content, err;
                if (callOpenAiRaw(prompt, QStringLiteral("http://127.0.0.1:11434/v1"), ollamaModel, {}, &content, &err) &&
                    parseStandard(content, QStringLiteral("ollama"), &err)) {
                    if (usedProviderOut) *usedProviderOut = QStringLiteral("Ollama (%1)").arg(ollamaModel);
                    return true;
                }
                failures.append(QStringLiteral("Ollama: %1").arg(err.isEmpty() ? QObject::tr("invalid JSON") : err));
            }
        } else if (step == QStringLiteral("agy")) {
            QString err;
            if (tryAgy(&err))
                return true;
            failures.append(QStringLiteral("agy: %1").arg(err));
        } else if (step == QStringLiteral("claude")) {
            QString err;
            if (tryClaude(&err))
                return true;
            failures.append(QStringLiteral("Claude: %1").arg(err));
        } else if (step == QStringLiteral("codex")) {
            QString err;
            if (tryCodex(&err))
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

} // namespace

QString AiNamer::pageOcrCacheKey(const PageItem &page, const QString &ocrLang) {
    const QString lang = ocrLang.trimmed().isEmpty() ? QStringLiteral("default") : ocrLang.trimmed();
    const int angleTenths = qRound(PageEnhancer::clampFineAngle(page.fineAngle) * 10.0);
    const QString enh = PageEnhancer::normalizeEnhanceMode(page.enhanceMode);
    const QString cropQuery = PageEnhancer::formatCropQuery(page.cropRect);
    const QString cropTag = cropQuery.isEmpty() ? QStringLiteral("full") : cropQuery;
    const QString redactQuery = PageEnhancer::formatRedactionsQuery(page.redactions);
    const QString redactTag = redactQuery.isEmpty() ? QStringLiteral("none") : redactQuery;
    return QStringLiteral("%1:%2:%3:%4:%5:%6:%7")
        .arg(page.id)
        .arg(page.rotation)
        .arg(angleTenths)
        .arg(enh, lang, cropTag, redactTag);
}

QString AiNamer::extractPageText(const PageItem &page, const QString &ocrLang, QString *errorOut) {
    const QString tesseract = Archiver::findExecutable(QStringLiteral("tesseract"));
    if (tesseract.isEmpty()) {
        if (errorOut) *errorOut = QObject::tr("tesseract was not found to read scanned text.");
        return {};
    }

    QImage img(page.imagePath);
    if (img.isNull()) {
        if (errorOut) *errorOut = QObject::tr("Could not read page image for OCR.");
        return {};
    }

    img = PageEnhancer::applyEnhancements(img, page.rotation, page.fineAngle, page.enhanceMode,
                                          page.cropRect, page.redactions);

    // Downscale high-DPI archival scans to ~150 DPI and convert to grayscale in memory for fast preview OCR.
    if (qMax(img.width(), img.height()) > 1600)
        img = img.scaled(1600, 1600, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    img = img.convertToFormat(QImage::Format_Grayscale8);

    QTemporaryDir tempDir;
    const QString ocrImgPath = tempDir.filePath(QStringLiteral("ocr.png"));
    if (!img.save(ocrImgPath, "PNG")) {
        if (errorOut) *errorOut = QObject::tr("Could not prepare image for preview OCR.");
        return {};
    }

    const QString lang = ocrLang.trimmed().isEmpty() ? Archiver::detectDefaultOcrLang() : ocrLang.trimmed();
    QProcessEnvironment env = Archiver::enrichedEnvironment();
    env.insert(QStringLiteral("OMP_THREAD_LIMIT"), QStringLiteral("1"));

    QString out, err;
    if (!runTextProcess(tesseract, {ocrImgPath, QStringLiteral("stdout"), QStringLiteral("-l"), lang},
                        {}, 25000, &out, &err, &env)) {
        if (errorOut && errorOut->isEmpty())
            *errorOut = err.isEmpty() ? QObject::tr("Preview OCR failed.") : err;
        return {};
    }
    return out.trimmed();
}

QString AiNamer::extractDocumentText(const QList<PageItem> &pages, const QString &unmodifiedPdf,
                                     const QString &ocrLang, QString *errorOut,
                                     const QHash<QString, QString> *cache,
                                     QHash<QString, QString> *newCacheEntriesOut) {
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

    const QString lang = ocrLang.trimmed().isEmpty() ? Archiver::detectDefaultOcrLang() : ocrLang.trimmed();
    auto fetchPage = [&](int idx, QString *errPtr) {
        const PageItem &page = pages.at(idx);
        const QString key = pageOcrCacheKey(page, lang);
        if (cache && cache->contains(key))
            return cache->value(key);
        const QString text = extractPageText(page, lang, errPtr);
        if (newCacheEntriesOut && !text.isEmpty())
            newCacheEntriesOut->insert(key, text);
        return text;
    };

    QStringList collected;
    const QString p0 = fetchPage(0, errorOut);
    if (!p0.isEmpty())
        collected.append(p0);

    if (pages.size() >= 2 && p0.size() < 150) {
        const QString p1 = fetchPage(1, nullptr);
        if (!p1.isEmpty())
            collected.append(p1);
    }

    const QString combined = collected.join(QStringLiteral("\n\n")).trimmed().left(3000);
    if (combined.isEmpty() && errorOut && errorOut->isEmpty())
        *errorOut = QObject::tr("Could not extract readable text from the document.");
    return combined;
}

QStringList AiNamer::extractPagesTextParallel(const QList<PageItem> &pages, const QString &unmodifiedPdf,
                                              const QString &ocrLang,
                                              const QHash<QString, QString> *cache,
                                              QHash<QString, QString> *newCacheEntriesOut) {
    QStringList results(pages.size());
    if (pages.isEmpty())
        return results;

    const QString lang = ocrLang.trimmed().isEmpty() ? Archiver::detectDefaultOcrLang() : ocrLang.trimmed();

    if (!unmodifiedPdf.isEmpty() && QFileInfo::exists(unmodifiedPdf)) {
        const QString pdftotext = Archiver::findExecutable(QStringLiteral("pdftotext"));
        if (!pdftotext.isEmpty()) {
            QString out, err;
            if (runTextProcess(pdftotext, {unmodifiedPdf, QStringLiteral("-")}, {}, 15000, &out, &err)) {
                QStringList pdfPages = out.split(QLatin1Char('\f'));
                if (pdfPages.size() > pages.size() && pdfPages.last().trimmed().isEmpty())
                    pdfPages.removeLast();
                const int n = qMin(pages.size(), pdfPages.size());
                for (int i = 0; i < n; ++i) {
                    const QString trimmed = pdfPages.at(i).trimmed();
                    if (trimmed.size() >= 30)
                        results[i] = trimmed.left(1200);
                }
            }
        }
    }

    QList<int> toOcr;
    for (int i = 0; i < pages.size(); ++i) {
        if (!results.at(i).isEmpty())
            continue;
        const QString key = pageOcrCacheKey(pages.at(i), lang);
        if (cache && cache->contains(key))
            results[i] = cache->value(key);
        else
            toOcr.append(i);
    }

    if (!toOcr.isEmpty()) {
        const int hw = qMax(1, static_cast<int>(std::thread::hardware_concurrency()));
        const int workerCount = qBound(1, qMin(toOcr.size(), hw), 6);
        std::atomic<int> cursor{0};
        QMutex outMutex;

        std::vector<std::thread> workers;
        workers.reserve(workerCount);
        for (int w = 0; w < workerCount; ++w) {
            workers.emplace_back([&]() {
                while (true) {
                    const int pos = cursor.fetch_add(1);
                    if (pos >= toOcr.size())
                        break;
                    const int pageIdx = toOcr.at(pos);
                    const PageItem &page = pages.at(pageIdx);
                    const QString text = extractPageText(page, lang, nullptr);
                    const QString key = pageOcrCacheKey(page, lang);
                    QMutexLocker lock(&outMutex);
                    results[pageIdx] = text;
                    if (newCacheEntriesOut && !text.isEmpty())
                        newCacheEntriesOut->insert(key, text);
                }
            });
        }
        for (std::thread &worker : workers)
            worker.join();
    }

    return results;
}

QString AiNamer::pickFastAgyModel(const QString &modelsOutput) {
    static const QRegularExpression ansiRe(QStringLiteral(R"re(\x1b\[[0-9;]*[A-Za-z])re"));
    static const QRegularExpression idRegex(QStringLiteral(R"re(^[a-z0-9][a-z0-9._-]+$)re"));
    static const QRegularExpression lineSplitRe(QStringLiteral("[\r\n]+"));
    static const QRegularExpression wsSplitRe(QStringLiteral(R"re(\s+)re"));

    QString clean = modelsOutput;
    clean.remove(ansiRe);

    QStringList flashLow, flashMedium, flashAny, otherLow, anyLow;

    const QStringList lines = clean.split(lineSplitRe, Qt::SkipEmptyParts);
    for (const QString &line : lines) {
        const QString trimmed = line.trimmed();
        if (trimmed.isEmpty())
            continue;
        const QString token = trimmed.split(wsSplitRe, Qt::SkipEmptyParts).value(0);
        if (!token.contains(QLatin1Char('-')) || !idRegex.match(token).hasMatch())
            continue;

        if (token.contains(QStringLiteral("flash")) && token.endsWith(QStringLiteral("-low")))
            flashLow.append(token);
        else if (token.contains(QStringLiteral("flash")) && token.endsWith(QStringLiteral("-medium")))
            flashMedium.append(token);
        else if (token.contains(QStringLiteral("flash")))
            flashAny.append(token);
        else if (token.endsWith(QStringLiteral("-low")) &&
                 !token.contains(QStringLiteral("opus")) &&
                 !token.contains(QStringLiteral("neon")))
            otherLow.append(token);
        else if (token.endsWith(QStringLiteral("-low")))
            anyLow.append(token);
    }

    for (const QStringList &bucket : {flashLow, flashMedium, flashAny, otherLow, anyLow}) {
        if (!bucket.isEmpty())
            return bucket.first();
    }
    return {};
}

QString AiNamer::shortenPartyName(const QString &raw) {
    static const QRegularExpression wsRe(QStringLiteral(R"re(\s+)re"));
    QString text = raw.trimmed();
    text.replace(wsRe, QStringLiteral(" "));
    if (text.isEmpty())
        return {};

    static const QRegularExpression latinSuffixRe(
        QStringLiteral(R"re((?:[,\s]+(?:&\s*Co\.?|and\s+Co\.?|Pte\.?\s*Ltd\.?|Pty\.?\s*Ltd\.?|Co\.?|Inc\.?|Incorporated|L\.?L\.?C\.?|L\.?L\.?P\.?|L\.?P\.?|Ltd\.?|Limited|Corp\.?|Corporation|N\.?A\.?|F\.?S\.?B\.?|P\.?L\.?C\.?|GmbH|AG|S\.?A\.?|B\.?V\.?|Company))[,.\s]*$)re"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression zhSuffixRe(
        QStringLiteral(R"re((?:股份有限公司|有限责任公司|有限公司|股份公司|[（(]中国[)）])[\s，。、]*$)re"));
    static const QRegularExpression trailingPunctRe(QStringLiteral(R"re([\s,;.\-，。、]+$)re"));

    for (int i = 0; i < 4; ++i) {
        QString next = text;
        next.remove(latinSuffixRe);
        next.remove(zhSuffixRe);
        next.remove(trailingPunctRe);
        next = next.trimmed();
        if (next == text || next.size() < 2)
            break;
        text = next;
    }

    return Archiver::sanitizeSegment(text);
}

QString AiNamer::matchKnownParty(const QString &candidate, const QStringList &knownParties) {
    const QString normCand = candidate.simplified();
    if (normCand.isEmpty())
        return {};
    if (knownParties.isEmpty())
        return shortenPartyName(normCand);

    // 1. Exact normalized match
    for (const QString &known : knownParties) {
        const QString t = known.simplified();
        if (!t.isEmpty() && t == normCand)
            return t;
    }

    // 2. Case-insensitive normalized match
    for (const QString &known : knownParties) {
        const QString t = known.simplified();
        if (!t.isEmpty() && t.compare(normCand, Qt::CaseInsensitive) == 0)
            return t;
    }

    // 3. Suffix-stripped canonical match
    const QString shortCand = shortenPartyName(normCand);
    if (!shortCand.isEmpty()) {
        for (const QString &known : knownParties) {
            const QString t = known.simplified();
            if (t.isEmpty())
                continue;
            const QString shortKnown = shortenPartyName(t);
            if (!shortKnown.isEmpty() && shortKnown.compare(shortCand, Qt::CaseInsensitive) == 0)
                return t;
        }
    }

    return shortCand;
}

QString AiNamer::matchSubfolder(const QString &candidate, const QStringList &availableSubfolders) {
    auto normalizeRelPath = [](const QString &raw) {
        QString s = raw;
        s.replace(QLatin1Char('\\'), QLatin1Char('/'));
        QStringList parts;
        for (const QString &part : s.split(QLatin1Char('/'), Qt::SkipEmptyParts)) {
            const QString t = part.trimmed();
            if (!t.isEmpty() && t != QStringLiteral(".") && t != QStringLiteral(".."))
                parts.append(t);
        }
        return parts.join(QLatin1Char('/'));
    };

    const QString clean = normalizeRelPath(candidate);
    if (clean.isEmpty() || availableSubfolders.isEmpty())
        return {};

    // 1. Exact normalized match
    for (const QString &folder : availableSubfolders) {
        if (normalizeRelPath(folder) == clean)
            return folder;
    }

    // 2. Case-insensitive normalized full-path match
    for (const QString &folder : availableSubfolders) {
        if (normalizeRelPath(folder).compare(clean, Qt::CaseInsensitive) == 0)
            return folder;
    }

    // 3. Unique leaf-segment match (only when candidate has no '/')
    if (!clean.contains(QLatin1Char('/'))) {
        QString uniqueMatch;
        int matchCount = 0;
        for (const QString &folder : availableSubfolders) {
            const QString norm = normalizeRelPath(folder);
            const QString leaf = norm.section(QLatin1Char('/'), -1);
            if (!leaf.isEmpty() && leaf.compare(clean, Qt::CaseInsensitive) == 0) {
                if (matchCount == 0)
                    uniqueMatch = folder;
                ++matchCount;
                if (matchCount > 1)
                    break;
            }
        }
        if (matchCount == 1)
            return uniqueMatch;
        return {};
    }

    // 4. Deepest existing ancestor fallback when nested candidate path doesn't exist verbatim
    QString probe = clean;
    while (true) {
        const int slash = probe.lastIndexOf(QLatin1Char('/'));
        if (slash <= 0)
            break;
        probe = probe.left(slash);
        for (const QString &folder : availableSubfolders) {
            if (normalizeRelPath(folder) == probe)
                return folder;
        }
        for (const QString &folder : availableSubfolders) {
            if (normalizeRelPath(folder).compare(probe, Qt::CaseInsensitive) == 0)
                return folder;
        }
    }
    return {};
}

bool AiNamer::parseAiJson(const QString &raw, AiSuggestion *out) {
    if (!out)
        return false;
    QJsonObject obj;
    if (!extractJsonObject(raw, &obj))
        return false;
    return extractSuggestionFromObject(obj, out);
}

bool AiNamer::parseAgyEnvelope(const QString &raw, AiSuggestion *out, QString *errorOut) {
    if (!out)
        return false;

    if (agyEnvelopeHasError(raw, errorOut))
        return false;

    QJsonObject root;
    if (!extractJsonObject(raw, &root)) {
        if (errorOut) *errorOut = QObject::tr("Could not parse AI metadata returned by agy.");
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

bool AiNamer::parseSplitJson(const QString &raw, int totalPages, QList<AiDocSplit> *out) {
    if (!out || totalPages <= 0)
        return false;

    const QString text = stripCodeFences(raw);
    const int objStart = text.indexOf(QLatin1Char('{'));
    const int objEnd = text.lastIndexOf(QLatin1Char('}'));
    const int arrStart = text.indexOf(QLatin1Char('['));
    const int arrEnd = text.lastIndexOf(QLatin1Char(']'));

    if (objStart >= 0 && objEnd > objStart && (arrStart < 0 || objStart < arrStart)) {
        const QJsonDocument doc = QJsonDocument::fromJson(text.mid(objStart, objEnd - objStart + 1).toUtf8());
        if (doc.isObject() && doc.object().value(QStringLiteral("documents")).isArray())
            return extractSplitsFromArray(doc.object().value(QStringLiteral("documents")).toArray(), totalPages, out);
    }

    if (arrStart >= 0 && arrEnd > arrStart) {
        const QJsonDocument doc = QJsonDocument::fromJson(text.mid(arrStart, arrEnd - arrStart + 1).toUtf8());
        if (doc.isArray())
            return extractSplitsFromArray(doc.array(), totalPages, out);
    }

    return false;
}

bool AiNamer::parseAgySplitEnvelope(const QString &raw, int totalPages,
                                    QList<AiDocSplit> *out, QString *errorOut) {
    if (!out || totalPages <= 0)
        return false;

    if (agyEnvelopeHasError(raw, errorOut))
        return false;

    QJsonObject root;
    if (!extractJsonObject(raw, &root)) {
        if (errorOut) *errorOut = QObject::tr("Could not parse document split JSON returned by agy.");
        return false;
    }

    if (root.value(QStringLiteral("structured_output")).isObject()) {
        const QJsonObject so = root.value(QStringLiteral("structured_output")).toObject();
        if (so.value(QStringLiteral("documents")).isArray() &&
            extractSplitsFromArray(so.value(QStringLiteral("documents")).toArray(), totalPages, out)) {
            return true;
        }
    }
    if (root.value(QStringLiteral("response")).isString()) {
        if (AiNamer::parseSplitJson(root.value(QStringLiteral("response")).toString(), totalPages, out))
            return true;
    }
    if (root.value(QStringLiteral("documents")).isArray()) {
        if (extractSplitsFromArray(root.value(QStringLiteral("documents")).toArray(), totalPages, out))
            return true;
    }

    if (errorOut) *errorOut = QObject::tr("Could not parse document split JSON returned by agy.");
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
                              AiSuggestion *out, QString *errorOut,
                              const QStringList &availableSubfolders,
                              const QStringList &knownParties) {
    if (!out)
        return false;

    const QString prompt = buildMetadataPrompt(docText, availableSubfolders, knownParties);
    const bool ok = dispatchAiRequest(
        prompt, cfg,
        [out](const QString &raw, const QString &src, QString *err) {
            if (parseAiJson(raw, out))
                return true;
            if (err)
                *err = QObject::tr("Could not parse AI metadata JSON from %1.").arg(src);
            return false;
        },
        [out](const QString &raw, QString *err) {
            return parseAgyEnvelope(raw, out, err);
        },
        &out->usedProvider, errorOut);
    if (ok) {
        out->party = matchKnownParty(out->party, knownParties);
        out->subfolder = matchSubfolder(out->subfolder, availableSubfolders);
    }
    return ok;
}

bool AiNamer::suggestDocumentSplits(const QStringList &pageTexts, const AiConfig &cfg,
                                    QList<AiDocSplit> *out, QString *usedProviderOut, QString *errorOut,
                                    const QStringList &availableSubfolders,
                                    const QStringList &knownParties) {
    if (!out || pageTexts.isEmpty()) {
        if (errorOut) *errorOut = QObject::tr("No pages available to split.");
        return false;
    }

    const int totalPages = pageTexts.size();
    const QString prompt = buildSplitPrompt(pageTexts, availableSubfolders, knownParties);
    const bool ok = dispatchAiRequest(
        prompt, cfg,
        [out, totalPages](const QString &raw, const QString &src, QString *err) {
            if (parseSplitJson(raw, totalPages, out))
                return true;
            if (err)
                *err = QObject::tr("Could not parse document split JSON from %1.").arg(src);
            return false;
        },
        [out, totalPages](const QString &raw, QString *err) {
            return parseAgySplitEnvelope(raw, totalPages, out, err);
        },
        usedProviderOut, errorOut);
    if (ok) {
        for (AiDocSplit &sp : *out) {
            sp.party = matchKnownParty(sp.party, knownParties);
            sp.subfolder = matchSubfolder(sp.subfolder, availableSubfolders);
        }
    }
    return ok;
}
