#include "archiver.h"
#include "enhancer.h"

#include <QDateTime>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPageLayout>
#include <QPageSize>
#include <QPainter>
#include <QPdfWriter>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QTimer>
#include <QTransform>
#include <QUrl>
#include <QUuid>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstring>
#include <deque>
#ifdef Q_OS_UNIX
#include <unistd.h>
#endif

namespace {

bool runCommand(const QString &program, const QStringList &args, int timeoutMs,
                QString *stdoutOut, QString *stderrOut, int *exitCodeOut = nullptr,
                const QProcessEnvironment *customEnv = nullptr,
                const QByteArray &stdinData = {}) {
    QProcess proc;
    proc.setProcessEnvironment(customEnv ? *customEnv : Archiver::enrichedEnvironment());
    proc.start(program, args);
    if (!proc.waitForStarted(5000)) {
        if (stderrOut)
            *stderrOut = proc.errorString();
        return false;
    }
    if (!stdinData.isEmpty())
        proc.write(stdinData);
    proc.closeWriteChannel();
    if (!proc.waitForFinished(timeoutMs)) {
        proc.kill();
        proc.waitForFinished(1000);
        if (stderrOut)
            *stderrOut = QObject::tr("Operation timed out.");
        return false;
    }
    if (stdoutOut)
        *stdoutOut = QString::fromUtf8(proc.readAllStandardOutput());
    if (stderrOut)
        *stderrOut = QString::fromUtf8(proc.readAllStandardError()).trimmed();
    if (exitCodeOut)
        *exitCodeOut = proc.exitCode();
    return proc.exitStatus() == QProcess::NormalExit && proc.exitCode() == 0;
}

bool looksLikeSmbAuthError(const QString &err) {
    const QString lower = err.toLower();
    return lower.contains(QStringLiteral("permission denied")) ||
           lower.contains(QStringLiteral("authentication")) ||
           lower.contains(QStringLiteral("password")) ||
           lower.contains(QStringLiteral("login")) ||
           lower.contains(QStringLiteral("not authorized")) ||
           lower.contains(QStringLiteral("failed to mount windows share"));
}

QString encodedSmbUrl(const QUrl &url) {
    return QString::fromUtf8(url.toEncoded());
}

bool gvfsPathToUrl(const QString &rawPath, QUrl *urlOut) {
    const QString cleaned = QDir::cleanPath(rawPath.trimmed());
    int idx = cleaned.indexOf(QStringLiteral("/gvfs/smb-share:"));
    int prefixLen = 16;
    if (idx < 0) {
        idx = cleaned.indexOf(QStringLiteral("/.gvfs/smb-share:"));
        prefixLen = 17;
    }
    if (idx < 0)
        return false;

    const QString remainder = cleaned.mid(idx + prefixLen);
    const int slashIdx = remainder.indexOf(QLatin1Char('/'));
    const QString mountToken = (slashIdx >= 0) ? remainder.left(slashIdx) : remainder;
    const QString subPath = (slashIdx >= 0) ? remainder.mid(slashIdx + 1) : QString();

    QString server;
    QString share;
    QString user;
    QString domain;
    int port = 0;

    for (const QString &kv : mountToken.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const int eqIdx = kv.indexOf(QLatin1Char('='));
        if (eqIdx <= 0)
            continue;
        const QString key = kv.left(eqIdx).trimmed().toLower();
        const QString val = QUrl::fromPercentEncoding(kv.mid(eqIdx + 1).trimmed().toUtf8());
        if (key == QStringLiteral("server"))
            server = val;
        else if (key == QStringLiteral("share"))
            share = val;
        else if (key == QStringLiteral("user"))
            user = val;
        else if (key == QStringLiteral("domain"))
            domain = val;
        else if (key == QStringLiteral("port"))
            port = val.toInt();
    }

    if (server.isEmpty() || share.isEmpty())
        return false;

    QUrl url;
    url.setScheme(QStringLiteral("smb"));
    url.setHost(server);
    if (port > 0)
        url.setPort(port);
    if (!user.isEmpty())
        url.setUserName(domain.isEmpty() ? user : (domain + QLatin1Char(';') + user));

    QString fullPath = QLatin1Char('/') + share;
    if (!subPath.isEmpty()) {
        if (!fullPath.endsWith(QLatin1Char('/')))
            fullPath += QLatin1Char('/');
        fullPath += subPath;
    }
    url.setPath(fullPath);
    if (!url.isValid())
        return false;

    if (urlOut)
        *urlOut = url;
    return true;
}

bool parseSmbUrl(const QString &raw, QUrl *urlOut) {
    const QString trimmed = raw.trimmed();
    if (trimmed.startsWith(QStringLiteral("smb://"), Qt::CaseInsensitive)) {
        const QUrl url(trimmed, QUrl::TolerantMode);
        if (url.isValid() && url.scheme().compare(QStringLiteral("smb"), Qt::CaseInsensitive) == 0) {
            if (urlOut)
                *urlOut = url;
            return true;
        }
        return false;
    }
    return gvfsPathToUrl(trimmed, urlOut);
}

bool ensureSmbMounted(const QString &smbUri, QString *errorOut, bool *authNeededOut) {
    const QString gio = Archiver::findExecutable(QStringLiteral("gio"));
    if (gio.isEmpty()) {
        if (errorOut)
            *errorOut = QObject::tr("gio command not found. Install glib2 and gvfs-smb for SMB support.");
        return false;
    }

    const QString rootUri = Archiver::smbShareRoot(smbUri);
    if (rootUri.isEmpty()) {
        if (errorOut)
            *errorOut = QObject::tr("Invalid SMB address. Expected smb://server/share[/folder]");
        return false;
    }

    QString out, err;
    if (runCommand(gio, {QStringLiteral("info"), rootUri}, 10000, &out, &err))
        return true;

    // Attempt silent mount reusing saved GNOME Keyring / GVFS credentials.
    if (runCommand(gio, {QStringLiteral("mount"), rootUri}, 10000, &out, &err)) {
        if (runCommand(gio, {QStringLiteral("info"), rootUri}, 10000, &out, &err))
            return true;
    }

    if (authNeededOut) {
        const QString lower = err.toLower();
        *authNeededOut = looksLikeSmbAuthError(err) ||
                         lower.contains(QStringLiteral("operation not supported")) ||
                         lower.contains(QStringLiteral("not mounted")) ||
                         lower.contains(QStringLiteral("isn't mounted")) ||
                         lower.contains(QStringLiteral("timed out")) ||
                         err.isEmpty();
    }
    if (errorOut) {
        const QString baseMsg = err.isEmpty()
                                    ? QObject::tr("Unable to connect to SMB share %1.").arg(Archiver::displayDestination(rootUri))
                                    : err;
        *errorOut = QObject::tr("%1 If this share is not mounted yet, click \"Open in Files to Sign In\" and try again.")
                        .arg(baseMsg);
    }
    return false;
}

bool gioPathExists(const QString &gio, const QString &uri, bool *isDirOut = nullptr) {
    QString out, err;
    if (!runCommand(gio, {QStringLiteral("info"), QStringLiteral("-a"), QStringLiteral("standard::type"), uri},
                    10000, &out, &err)) {
        return false;
    }
    if (isDirOut)
        *isDirOut = out.contains(QStringLiteral("type: directory"));
    return true;
}

qint64 gioFileSize(const QString &gio, const QString &uri) {
    QString out, err;
    if (!runCommand(gio, {QStringLiteral("info"), QStringLiteral("-a"), QStringLiteral("standard::size"), uri},
                    10000, &out, &err)) {
        return -1;
    }
    static const QRegularExpression re(QStringLiteral(R"re(standard::size:\s*(\d+))re"));
    const auto m = re.match(out);
    return m.hasMatch() ? m.captured(1).toLongLong() : -1;
}

bool ensureSmbDirectory(const QString &gio, const QString &dirUri, QString *errorOut) {
    bool isDir = false;
    if (gioPathExists(gio, dirUri, &isDir)) {
        if (isDir)
            return true;
        if (errorOut)
            *errorOut = QObject::tr("Target path exists on SMB share and is not a folder.");
        return false;
    }

    const QUrl fullUrl(dirUri);
    const QString shareRoot = Archiver::smbShareRoot(dirUri);
    const QUrl rootUrl(shareRoot);

    QStringList rootSegs = rootUrl.path().split('/', Qt::SkipEmptyParts);
    QStringList allSegs = fullUrl.path().split('/', Qt::SkipEmptyParts);
    QString current = shareRoot;

    for (int i = rootSegs.size(); i < allSegs.size(); ++i) {
        current = Archiver::joinDestination(current, allSegs.at(i));
        if (!gioPathExists(gio, current)) {
            QString out, err;
            if (!runCommand(gio, {QStringLiteral("mkdir"), current}, 10000, &out, &err)) {
                if (errorOut)
                    *errorOut = err.isEmpty() ? QObject::tr("Failed to create folder on SMB share.") : err;
                return false;
            }
        }
    }
    return true;
}

QString splitStem(const QString &filename, QString *extOut) {
    const int dot = filename.lastIndexOf(QLatin1Char('.'));
    if (dot > 0) {
        if (extOut)
            *extOut = filename.mid(dot);
        return filename.left(dot);
    }
    if (extOut)
        *extOut = QString();
    return filename;
}

} // namespace

QProcessEnvironment Archiver::enrichedEnvironment() {
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    const QString home = QDir::homePath();
    const QStringList extra{
        home + QStringLiteral("/.local/share/mise/command-wrappers/bin"),
        home + QStringLiteral("/.local/share/mise/shims"),
        home + QStringLiteral("/.local/bin"),
        QStringLiteral("/usr/local/bin"),
        QStringLiteral("/usr/bin"),
        QStringLiteral("/bin"),
        QStringLiteral("/usr/share/omarchy/bin"),
    };
    const QString current = env.value(QStringLiteral("PATH"));
    QStringList parts = current.split(QLatin1Char(':'), Qt::SkipEmptyParts);
    for (const QString &p : extra) {
        if (!parts.contains(p))
            parts.append(p);
    }
    env.insert(QStringLiteral("PATH"), parts.join(QLatin1Char(':')));
    if (!userInstalledOcrLangs().isEmpty()) {
        const QString userDir = userTessdataDir();
        syncUserTessdataDir(userDir);
        env.insert(QStringLiteral("TESSDATA_PREFIX"), userDir);
    }
    return env;
}

QString Archiver::findExecutable(const QString &name) {
    const QString path = enrichedEnvironment().value(QStringLiteral("PATH"));
    return QStandardPaths::findExecutable(name, path.split(QLatin1Char(':'), Qt::SkipEmptyParts));
}

QString Archiver::sanitizeSegment(const QString &text) {
    static const QRegularExpression illegalRe(QStringLiteral(R"re([\\/:*?"<>|\x00-\x1F])re"));
    static const QRegularExpression wsRe(QStringLiteral(R"re(\s+)re"));

    QString clean = text;
    clean.remove(illegalRe);
    clean.replace(wsRe, QStringLiteral(" "));
    clean = clean.trimmed();
    while (clean.startsWith(QLatin1Char('.')))
        clean.remove(0, 1);
    while (clean.endsWith(QLatin1Char('.')))
        clean.chop(1);
    return clean.trimmed();
}

QString Archiver::sanitizeSubfolderPath(const QString &rawPath) {
    QString normalized = rawPath;
    normalized.replace(QLatin1Char('\\'), QLatin1Char('/'));
    QStringList parts;
    for (const QString &rawPart : normalized.split(QLatin1Char('/'), Qt::SkipEmptyParts)) {
        const QString trimmed = rawPart.trimmed();
        if (trimmed.isEmpty() || trimmed == QStringLiteral(".") || trimmed == QStringLiteral(".."))
            continue;
        const QString seg = sanitizeSegment(trimmed);
        if (!seg.isEmpty() && seg != QStringLiteral(".") && seg != QStringLiteral(".."))
            parts.append(seg);
    }
    return parts.join(QLatin1Char('/'));
}

QString Archiver::formatFilename(const QString &templateStr, const QString &date,
                                 const QString &subject, const QString &sender) {
    static const QRegularExpression multiUnderRe(QStringLiteral(R"re(_{2,})re"));
    static const QRegularExpression multiDashRe(QStringLiteral(R"re((\s*-\s*){2,})re"));
    static const QRegularExpression trimEdgeRe(QStringLiteral(R"re(^[\s_-]+|[\s_-]+$)re"));
    static const QRegularExpression trimTailRe(QStringLiteral(R"re([\s_-]+$)re"));

    QString tpl = templateStr.trimmed();
    if (tpl.isEmpty())
        tpl = QStringLiteral("{date}_{subject}_{sender}");
    if (tpl.endsWith(QStringLiteral(".pdf"), Qt::CaseInsensitive))
        tpl.chop(4);

    const QString sDate = sanitizeSegment(date);
    const QString sSubject = sanitizeSegment(subject);
    const QString sSender = sanitizeSegment(sender);

    QString out = tpl;
    out.replace(QStringLiteral("{date}"), sDate);
    out.replace(QStringLiteral("{subject}"), sSubject);
    out.replace(QStringLiteral("{title}"), sSubject);
    out.replace(QStringLiteral("{sender}"), sSender);
    out.replace(QStringLiteral("{party}"), sSender);

    // Collapse separators left behind when optional placeholders are empty.
    out.replace(multiUnderRe, QStringLiteral("_"));
    out.replace(multiDashRe, QStringLiteral(" - "));
    out.replace(trimEdgeRe, QString());

    // Keep total filename comfortably under NAME_MAX (255 bytes) even with collision suffixes.
    constexpr int kMaxStemUtf8Bytes = 180;
    if (out.toUtf8().size() > kMaxStemUtf8Bytes) {
        while (!out.isEmpty() && out.toUtf8().size() > kMaxStemUtf8Bytes) {
            out.chop(1);
            while (!out.isEmpty() && out.at(out.size() - 1).isHighSurrogate())
                out.chop(1);
        }
        out.replace(trimTailRe, QString());
    }

    // If both subject and sender are blank and only date remains, give a clean fallback word.
    if (out.isEmpty()) {
        out = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd")) + QStringLiteral("_Document");
    } else if (out == sDate && !sDate.isEmpty() && sSubject.isEmpty() && sSender.isEmpty()) {
        out += QStringLiteral("_Document");
    }

    return out + QStringLiteral(".pdf");
}

bool Archiver::isSmbDestination(const QString &dest) {
    const QString trimmed = dest.trimmed();
    return trimmed.startsWith(QStringLiteral("smb://"), Qt::CaseInsensitive) ||
           gvfsPathToUrl(trimmed, nullptr);
}

QString Archiver::gvfsPathToSmbUri(const QString &path) {
    QUrl url;
    return gvfsPathToUrl(path, &url) ? url.toDisplayString() : QString();
}

QString Archiver::normalizeDestination(const QString &dest) {
    const QString trimmed = dest.trimmed();
    if (trimmed.isEmpty())
        return {};
    const QString smbUri = gvfsPathToSmbUri(trimmed);
    return smbUri.isEmpty() ? trimmed : smbUri;
}

QString Archiver::normalizeSmbUri(const QString &rawUri) {
    QUrl url;
    return parseSmbUrl(rawUri, &url) ? encodedSmbUrl(url) : QString();
}

QString Archiver::smbShareRoot(const QString &smbUri) {
    QUrl url;
    if (!parseSmbUrl(smbUri, &url) || url.host().isEmpty())
        return {};

    const QStringList segs = url.path().split('/', Qt::SkipEmptyParts);
    if (segs.isEmpty())
        return {};

    QUrl root;
    root.setScheme(QStringLiteral("smb"));
    if (!url.userName().isEmpty())
        root.setUserName(url.userName());
    root.setHost(url.host());
    if (url.port() > 0)
        root.setPort(url.port());
    root.setPath(QLatin1Char('/') + segs.first());
    return encodedSmbUrl(root);
}

QString Archiver::displayDestination(const QString &dest) {
    if (!isSmbDestination(dest)) {
        const QString home = QDir::cleanPath(QDir::homePath());
        const QString cleaned = QDir::cleanPath(dest);
        if (!home.isEmpty()) {
            if (cleaned == home)
                return QStringLiteral("~");
            if (cleaned.startsWith(home + QLatin1Char('/')))
                return QStringLiteral("~/") + cleaned.mid(home.size() + 1);
        }
        return dest;
    }
    QUrl url;
    return parseSmbUrl(dest, &url) ? url.toDisplayString() : dest;
}

QString Archiver::joinDestination(const QString &base, const QString &subfolder, const QString &filename) {
    if (isSmbDestination(base)) {
        QUrl url;
        if (!parseSmbUrl(base, &url))
            return {};
        QStringList segs = url.path().split('/', Qt::SkipEmptyParts);
        for (const QString &part : subfolder.split('/', Qt::SkipEmptyParts)) {
            if (!part.trimmed().isEmpty())
                segs.append(part.trimmed());
        }
        if (!filename.trimmed().isEmpty())
            segs.append(filename.trimmed());
        url.setPath(QLatin1Char('/') + segs.join(QLatin1Char('/')));
        return encodedSmbUrl(url);
    }

    QString path = QDir::cleanPath(base);
    if (!subfolder.trimmed().isEmpty())
        path = QDir(path).filePath(subfolder.trimmed());
    if (!filename.trimmed().isEmpty())
        path = QDir(path).filePath(filename.trimmed());
    return QDir::cleanPath(path);
}

QList<OcrLanguageInfo> Archiver::ocrLanguageCatalog() {
    static const QList<OcrLanguageInfo> catalog = {
        {QStringLiteral("eng"), QStringLiteral("English"), QStringLiteral("English")},
        {QStringLiteral("chi_sim"), QStringLiteral("简体中文"), QStringLiteral("Chinese (Simplified)")},
        {QStringLiteral("chi_tra"), QStringLiteral("繁體中文"), QStringLiteral("Chinese (Traditional)")},
        {QStringLiteral("jpn"), QStringLiteral("日本語"), QStringLiteral("Japanese")},
        {QStringLiteral("kor"), QStringLiteral("한국어"), QStringLiteral("Korean")},
        {QStringLiteral("deu"), QStringLiteral("Deutsch"), QStringLiteral("German")},
        {QStringLiteral("fra"), QStringLiteral("Français"), QStringLiteral("French")},
        {QStringLiteral("spa"), QStringLiteral("Español"), QStringLiteral("Spanish")},
        {QStringLiteral("por"), QStringLiteral("Português"), QStringLiteral("Portuguese")},
        {QStringLiteral("ita"), QStringLiteral("Italiano"), QStringLiteral("Italian")},
        {QStringLiteral("nld"), QStringLiteral("Nederlands"), QStringLiteral("Dutch")},
        {QStringLiteral("dan"), QStringLiteral("Dansk"), QStringLiteral("Danish")},
        {QStringLiteral("swe"), QStringLiteral("Svenska"), QStringLiteral("Swedish")},
        {QStringLiteral("nor"), QStringLiteral("Norsk"), QStringLiteral("Norwegian")},
        {QStringLiteral("fin"), QStringLiteral("Suomi"), QStringLiteral("Finnish")},
        {QStringLiteral("pol"), QStringLiteral("Polski"), QStringLiteral("Polish")},
        {QStringLiteral("rus"), QStringLiteral("Русский"), QStringLiteral("Russian")},
        {QStringLiteral("ukr"), QStringLiteral("Українська"), QStringLiteral("Ukrainian")},
        {QStringLiteral("ara"), QStringLiteral("العربية"), QStringLiteral("Arabic")},
        {QStringLiteral("heb"), QStringLiteral("עברית"), QStringLiteral("Hebrew")},
        {QStringLiteral("tur"), QStringLiteral("Türkçe"), QStringLiteral("Turkish")},
        {QStringLiteral("vie"), QStringLiteral("Tiếng Việt"), QStringLiteral("Vietnamese")},
        {QStringLiteral("tha"), QStringLiteral("ไทย"), QStringLiteral("Thai")},
        {QStringLiteral("hin"), QStringLiteral("हिन्दी"), QStringLiteral("Hindi")},
    };
    return catalog;
}

QString Archiver::ocrLanguageDisplayName(const QString &code) {
    const QString trimmed = code.trimmed();
    for (const OcrLanguageInfo &info : ocrLanguageCatalog()) {
        if (info.code == trimmed)
            return info.nativeName;
    }
    return trimmed;
}

QString Archiver::userTessdataDir() {
    QString base = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    if (base.trimmed().isEmpty())
        base = QDir::homePath() + QStringLiteral("/.local/share");
    return QDir::cleanPath(QDir(base).filePath(QStringLiteral("papertray/tessdata")));
}

QString Archiver::findSystemTessdataDir() {
    const QString userDir = QFileInfo(userTessdataDir()).canonicalFilePath();
    QStringList candidates;
    const QString envPrefix = qEnvironmentVariable("TESSDATA_PREFIX").trimmed();
    if (!envPrefix.isEmpty())
        candidates.append(envPrefix);
    candidates << QStringLiteral("/usr/share/tessdata")
               << QStringLiteral("/usr/share/tesseract-ocr/5/tessdata")
               << QStringLiteral("/usr/share/tesseract-ocr/4.00/tessdata")
               << QStringLiteral("/usr/share/tesseract/tessdata")
               << QStringLiteral("/usr/local/share/tessdata");

    for (const QString &cand : candidates) {
        const QFileInfo dirInfo(cand);
        if (!dirInfo.exists() || !dirInfo.isDir())
            continue;
        if (!userDir.isEmpty() && dirInfo.canonicalFilePath() == userDir)
            continue;
        if (QFileInfo::exists(QDir(cand).filePath(QStringLiteral("eng.traineddata"))) ||
            !QDir(cand).entryList({QStringLiteral("*.traineddata")}, QDir::Files).isEmpty()) {
            return QDir::cleanPath(cand);
        }
    }
    return {};
}

QStringList Archiver::userInstalledOcrLangs(const QString &userDir) {
    const QString effectiveDir = userDir.trimmed().isEmpty() ? userTessdataDir() : QDir::cleanPath(userDir);
    const QDir dir(effectiveDir);
    if (!dir.exists())
        return {};

    QStringList langs;
    const QFileInfoList entries = dir.entryInfoList(
        {QStringLiteral("*.traineddata")},
        QDir::Files | QDir::NoDotAndDotDot,
        QDir::Name | QDir::IgnoreCase);
    for (const QFileInfo &fi : entries) {
        if (fi.isSymLink())
            continue;
        const QString base = fi.completeBaseName();
        if (!base.isEmpty() && base != QStringLiteral("osd"))
            langs.append(base);
    }
    return langs;
}

bool Archiver::syncUserTessdataDir(const QString &userDir, const QString &systemDir) {
    const QString uDir = userDir.trimmed().isEmpty() ? userTessdataDir() : QDir::cleanPath(userDir);
    if (!QDir().mkpath(uDir))
        return false;

    const QDir u(uDir);
    // Remove dangling symlinks first (for example if system packages changed).
    const QFileInfoList existing = u.entryInfoList(
        QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot | QDir::System);
    for (const QFileInfo &fi : existing) {
        if (fi.isSymLink() && !fi.exists())
            QFile::remove(fi.filePath());
    }

    const QString sysDir = systemDir.trimmed().isEmpty() ? findSystemTessdataDir() : QDir::cleanPath(systemDir);
    if (sysDir.isEmpty() || !QFileInfo::exists(sysDir))
        return true;

    const QString canonUser = QFileInfo(uDir).canonicalFilePath();
    const QString canonSys = QFileInfo(sysDir).canonicalFilePath();
    if (!canonUser.isEmpty() && canonUser == canonSys)
        return true;

    const QFileInfoList sysEntries = QDir(sysDir).entryInfoList(
        QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QFileInfo &entry : sysEntries) {
        const QString dstPath = u.filePath(entry.fileName());
        const QFileInfo dstInfo(dstPath);
        if (dstInfo.exists() || dstInfo.isSymLink())
            continue;
        QFile::link(entry.absoluteFilePath(), dstPath);
    }
    return true;
}

bool Archiver::isValidOcrLangCode(const QString &code) {
    static const QRegularExpression codeRe(QStringLiteral(R"re(^[a-z]{3}(_[a-z]+)?$)re"));
    return codeRe.match(code.trimmed()).hasMatch();
}

bool Archiver::downloadOcrLanguage(const QString &langCode, QString *errorOut,
                                   const QString &targetDir, const QString &customUrl) {
    const QString code = langCode.trimmed();
    if (!isValidOcrLangCode(code)) {
        if (errorOut)
            *errorOut = QObject::tr("Invalid OCR language code: %1").arg(langCode);
        return false;
    }

    const QString dirPath = targetDir.trimmed().isEmpty() ? userTessdataDir() : QDir::cleanPath(targetDir);
    if (!QDir().mkpath(dirPath)) {
        if (errorOut)
            *errorOut = QObject::tr("Unable to create tessdata directory: %1").arg(dirPath);
        return false;
    }

    const QUrl url(customUrl.trimmed().isEmpty()
                       ? QStringLiteral("https://raw.githubusercontent.com/tesseract-ocr/tessdata_fast/main/%1.traineddata").arg(code)
                       : customUrl.trimmed());
    if (!url.isValid()) {
        if (errorOut)
            *errorOut = QObject::tr("Invalid download URL for language %1.").arg(code);
        return false;
    }

    QNetworkAccessManager nam;
    QNetworkRequest req(url);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("Papertray"));

    QNetworkReply *reply = nam.get(req);
    QEventLoop loop;
    QTimer timer;
    timer.setSingleShot(true);
    timer.setInterval(90000);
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
    const auto netErr = reply->error();
    const QString errStr = reply->errorString();
    const QByteArray payload = reply->readAll();
    reply->deleteLater();

    if (timedOut) {
        if (errorOut)
            *errorOut = QObject::tr("Timed out downloading %1 language pack.").arg(ocrLanguageDisplayName(code));
        return false;
    }

    const bool isHttp = url.scheme().startsWith(QStringLiteral("http"), Qt::CaseInsensitive);
    if (netErr != QNetworkReply::NoError || (isHttp && (status < 200 || status >= 300))) {
        if (errorOut) {
            *errorOut = QObject::tr("Failed to download %1 (%2).")
                            .arg(ocrLanguageDisplayName(code), errStr.isEmpty() ? QString::number(status) : errStr);
        }
        return false;
    }

    constexpr qint64 kMinTrainedDataBytes = 64 * 1024;
    if (payload.size() < kMinTrainedDataBytes) {
        if (errorOut)
            *errorOut = QObject::tr("Downloaded %1 language pack is incomplete or invalid.")
                            .arg(ocrLanguageDisplayName(code));
        return false;
    }

    const QString finalPath = QDir(dirPath).filePath(code + QStringLiteral(".traineddata"));
    const QString tmpPath = finalPath + QStringLiteral(".%1.tmp").arg(QDateTime::currentMSecsSinceEpoch());
    QFile out(tmpPath);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate) || out.write(payload) != payload.size() || !out.flush()) {
        out.close();
        QFile::remove(tmpPath);
        if (errorOut)
            *errorOut = QObject::tr("Failed to write language pack to %1").arg(dirPath);
        return false;
    }
    out.close();

    QFile::remove(finalPath);
    if (!QFile::rename(tmpPath, finalPath)) {
        QFile::remove(tmpPath);
        if (errorOut)
            *errorOut = QObject::tr("Unable to install downloaded language pack: %1").arg(finalPath);
        return false;
    }

    syncUserTessdataDir(dirPath);
    return true;
}

bool Archiver::removeOcrLanguage(const QString &langCode, QString *errorOut,
                                 const QString &targetDir, const QString &systemDir) {
    const QString code = langCode.trimmed();
    if (!isValidOcrLangCode(code)) {
        if (errorOut)
            *errorOut = QObject::tr("Invalid OCR language code: %1").arg(langCode);
        return false;
    }

    const QString dirPath = targetDir.trimmed().isEmpty() ? userTessdataDir() : QDir::cleanPath(targetDir);
    const QString targetPath = QDir(dirPath).filePath(code + QStringLiteral(".traineddata"));
    const QFileInfo fi(targetPath);

    if (!fi.exists() && !fi.isSymLink()) {
        if (errorOut)
            *errorOut = QObject::tr("Language %1 is not installed in your user library.").arg(code);
        return false;
    }
    if (fi.isSymLink()) {
        if (errorOut)
            *errorOut = QObject::tr("System-installed language %1 cannot be removed here.").arg(ocrLanguageDisplayName(code));
        return false;
    }
    if (!QFile::remove(targetPath)) {
        if (errorOut)
            *errorOut = QObject::tr("Failed to remove language pack %1.").arg(targetPath);
        return false;
    }

    syncUserTessdataDir(dirPath, systemDir);
    return true;
}

QStringList Archiver::availableOcrLangs() {
    const QString tesseract = findExecutable(QStringLiteral("tesseract"));
    if (tesseract.isEmpty())
        return {};
    QString out, err;
    if (!runCommand(tesseract, {QStringLiteral("--list-langs")}, 5000, &out, &err))
        return {};
    QStringList langs;
    for (const QString &line : out.split('\n', Qt::SkipEmptyParts)) {
        const QString trimmed = line.trimmed();
        if (trimmed.isEmpty() || trimmed.startsWith(QStringLiteral("List of available"), Qt::CaseInsensitive))
            continue;
        if (trimmed != QStringLiteral("osd"))
            langs.append(trimmed);
    }
    return langs;
}

QString Archiver::detectDefaultOcrLangForLocale(const QString &localeName,
                                                const QStringList &installedLangs) {
    if (installedLangs.isEmpty())
        return QStringLiteral("eng");

    QString norm = localeName.trimmed().toLower();
    norm.replace(QLatin1Char('-'), QLatin1Char('_'));
    const int dotIdx = norm.indexOf(QLatin1Char('.'));
    if (dotIdx >= 0)
        norm.truncate(dotIdx);
    const int atIdx = norm.indexOf(QLatin1Char('@'));
    if (atIdx >= 0)
        norm.truncate(atIdx);

    struct LocaleLangMap {
        const char *prefix;
        const char *tessLang;
    };
    static constexpr LocaleLangMap kLocaleMap[] = {
        {"zh_hant", "chi_tra"},
        {"zh_tw", "chi_tra"},
        {"zh_hk", "chi_tra"},
        {"zh_mo", "chi_tra"},
        {"zh", "chi_sim"},
        {"ja", "jpn"},
        {"ko", "kor"},
        {"de", "deu"},
        {"fr", "fra"},
        {"es", "spa"},
        {"pt", "por"},
        {"da", "dan"},
        {"ar", "ara"},
        {"it", "ita"},
        {"nl", "nld"},
        {"ru", "rus"},
        {"pl", "pol"},
    };

    QString primary;
    for (const auto &entry : kLocaleMap) {
        const QString p = QString::fromLatin1(entry.prefix);
        if (norm == p || norm.startsWith(p + QLatin1Char('_'))) {
            primary = QString::fromLatin1(entry.tessLang);
            break;
        }
    }

    if (!primary.isEmpty() && installedLangs.contains(primary)) {
        return installedLangs.contains(QStringLiteral("eng"))
                   ? primary + QStringLiteral("+eng")
                   : primary;
    }
    if (installedLangs.contains(QStringLiteral("eng")))
        return QStringLiteral("eng");
    return installedLangs.first();
}

QString Archiver::detectDefaultOcrLang() {
    return detectDefaultOcrLangForLocale(QLocale::system().name(), availableOcrLangs());
}

bool Archiver::ensureDestinationReady(const QString &dest, QString *errorOut, bool *authNeededOut) {
    if (authNeededOut)
        *authNeededOut = false;

    const QString trimmed = dest.trimmed();
    if (trimmed.isEmpty()) {
        if (errorOut)
            *errorOut = QObject::tr("Archive destination is empty.");
        return false;
    }

    if (isSmbDestination(trimmed)) {
        const QString normalized = normalizeSmbUri(trimmed);
        if (!ensureSmbMounted(normalized, errorOut, authNeededOut))
            return false;
        const QString gio = findExecutable(QStringLiteral("gio"));
        return ensureSmbDirectory(gio, normalized, errorOut);
    }

    QDir dir(trimmed);
    if (!dir.exists() && !dir.mkpath(QStringLiteral("."))) {
        if (errorOut)
            *errorOut = QObject::tr("Unable to create archive directory: %1").arg(trimmed);
        return false;
    }
    if (!QFileInfo(trimmed).isWritable()) {
        if (errorOut)
            *errorOut = QObject::tr("Archive directory is not writable: %1").arg(trimmed);
        return false;
    }
    return true;
}

namespace {

void sortSubfolderTree(QStringList &folders) {
    std::sort(folders.begin(), folders.end(), [](const QString &a, const QString &b) {
        const QStringList pa = a.split(QLatin1Char('/'), Qt::SkipEmptyParts);
        const QStringList pb = b.split(QLatin1Char('/'), Qt::SkipEmptyParts);
        const int shared = qMin(pa.size(), pb.size());
        for (int i = 0; i < shared; ++i) {
            const int cmp = pa.at(i).compare(pb.at(i), Qt::CaseInsensitive);
            if (cmp != 0)
                return cmp < 0;
            if (pa.at(i) != pb.at(i))
                return pa.at(i) < pb.at(i);
        }
        return pa.size() < pb.size();
    });
}

} // namespace

QStringList Archiver::listSubfolders(const QString &dest, QString *errorOut, bool *authNeededOut,
                                     int maxDepth, int maxFolders) {
    if (authNeededOut)
        *authNeededOut = false;

    const QString trimmed = dest.trimmed();
    if (trimmed.isEmpty())
        return {};

    const int depthLimit = qBound(1, maxDepth, 6);
    const int folderCap = qBound(1, maxFolders, 500);

    if (isSmbDestination(trimmed)) {
        const QString normalized = normalizeSmbUri(trimmed);
        if (!ensureSmbMounted(normalized, errorOut, authNeededOut))
            return {};

        const QString gio = findExecutable(QStringLiteral("gio"));
        if (!ensureSmbDirectory(gio, normalized, errorOut))
            return {};

        const int smbDepthLimit = qMin(depthLimit, 3);
        const int smbFolderCap = qMin(folderCap, 150);
        struct SmbNode {
            QString uri;
            QString rel;
            int depth = 0;
        };
        QElapsedTimer wallClock;
        wallClock.start();
        std::deque<SmbNode> queue;
        queue.push_back({normalized, {}, 0});
        QStringList folders;

        while (!queue.empty() && folders.size() < smbFolderCap) {
            const SmbNode cur = queue.front();
            queue.pop_front();
            if (cur.depth > 0 && wallClock.elapsed() > 4000)
                break;

            QString out, err;
            const int timeoutMs = (cur.depth == 0) ? 10000 : 4000;
            if (!runCommand(gio, {QStringLiteral("list"), QStringLiteral("-a"), QStringLiteral("standard::type"), cur.uri},
                            timeoutMs, &out, &err)) {
                if (cur.depth == 0) {
                    if (errorOut)
                        *errorOut = err.isEmpty() ? QObject::tr("Could not list SMB subfolders.") : err;
                    return {};
                }
                continue;
            }

            QStringList levelNames;
            for (const QString &line : out.split('\n', Qt::SkipEmptyParts)) {
                const QStringList cols = line.split('\t');
                if (cols.size() < 3)
                    continue;
                const QString name = cols.at(0).trimmed();
                const QString attrs = cols.mid(2).join(QStringLiteral("\t"));
                if (!name.isEmpty() && !name.startsWith(QLatin1Char('.')) &&
                    attrs.contains(QStringLiteral("(directory)"), Qt::CaseInsensitive)) {
                    levelNames.append(name);
                }
            }
            levelNames.sort(Qt::CaseInsensitive);
            for (const QString &name : levelNames) {
                const QString rel = cur.rel.isEmpty() ? name : (cur.rel + QLatin1Char('/') + name);
                folders.append(rel);
                if (folders.size() >= smbFolderCap)
                    break;
                if (cur.depth + 1 < smbDepthLimit)
                    queue.push_back({joinDestination(cur.uri, name), rel, cur.depth + 1});
            }
        }
        sortSubfolderTree(folders);
        return folders;
    }

    QDir rootDir(trimmed);
    if (!rootDir.exists())
        return {};

    struct LocalNode {
        QString absPath;
        QString rel;
        int depth = 0;
    };
    QSet<QString> visitedCanonical;
    const QString rootCanon = QFileInfo(trimmed).canonicalFilePath();
    if (!rootCanon.isEmpty())
        visitedCanonical.insert(rootCanon);

    std::deque<LocalNode> queue;
    queue.push_back({QDir::cleanPath(trimmed), {}, 0});
    QStringList folders;

    while (!queue.empty() && folders.size() < folderCap) {
        const LocalNode cur = queue.front();
        queue.pop_front();

        QDir dir(cur.absPath);
        const QStringList names = dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name | QDir::IgnoreCase);
        for (const QString &name : names) {
            if (name.startsWith(QLatin1Char('.')))
                continue;
            const QString childAbs = dir.filePath(name);
            QString canon = QFileInfo(childAbs).canonicalFilePath();
            if (canon.isEmpty())
                canon = QDir::cleanPath(childAbs);
            if (visitedCanonical.contains(canon))
                continue;
            visitedCanonical.insert(canon);

            const QString rel = cur.rel.isEmpty() ? name : (cur.rel + QLatin1Char('/') + name);
            folders.append(rel);
            if (folders.size() >= folderCap)
                break;
            if (cur.depth + 1 < depthLimit)
                queue.push_back({childAbs, rel, cur.depth + 1});
        }
    }

    sortSubfolderTree(folders);
    return folders;
}

bool Archiver::createSubfolder(const QString &dest, const QString &name, QString *errorOut, bool *authNeededOut) {
    const QString cleanName = sanitizeSubfolderPath(name);
    if (cleanName.isEmpty()) {
        if (errorOut)
            *errorOut = QObject::tr("Folder name cannot be empty.");
        return false;
    }
    if (!ensureDestinationReady(dest, errorOut, authNeededOut))
        return false;

    const QString full = joinDestination(dest, cleanName);
    if (isSmbDestination(dest)) {
        const QString gio = findExecutable(QStringLiteral("gio"));
        return ensureSmbDirectory(gio, full, errorOut);
    }

    if (!QDir().mkpath(full)) {
        if (errorOut)
            *errorOut = QObject::tr("Unable to create subfolder: %1").arg(full);
        return false;
    }
    return true;
}

bool Archiver::assemblePdf(const QList<PageItem> &pages, const QString &outputPath,
                           QString *errorOut, const PdfMetadata &meta) {
    if (pages.isEmpty()) {
        if (errorOut)
            *errorOut = QObject::tr("There are no pages to archive.");
        return false;
    }

    const QString tempPath = outputPath + QStringLiteral(".part");
    QFile::remove(tempPath);

    QPdfWriter writer(tempPath);
    writer.setCreator(QStringLiteral("Papertray"));
    if (!meta.title.trimmed().isEmpty())
        writer.setTitle(meta.title.trimmed());
    writer.setResolution(300);

    QPainter painter;
    for (int i = 0; i < pages.size(); ++i) {
        const PageItem &page = pages.at(i);
        QImage img(page.imagePath);
        if (img.isNull()) {
            if (errorOut)
                *errorOut = QObject::tr("Failed to read page image: %1").arg(page.imagePath);
            QFile::remove(tempPath);
            return false;
        }

        img = PageEnhancer::applyEnhancements(img, page.rotation, page.fineAngle,
                                              page.enhanceMode, page.cropRect, page.redactions);

        const int dpi = page.dpi > 0 ? page.dpi : 300;
        const QSizeF pts(img.width() * 72.0 / dpi, img.height() * 72.0 / dpi);
        const QPageLayout layout(QPageSize(pts, QPageSize::Point), QPageLayout::Portrait, QMarginsF(0, 0, 0, 0));

        if (!writer.setPageLayout(layout)) {
            if (errorOut)
                *errorOut = QObject::tr("Failed to set PDF page layout.");
            QFile::remove(tempPath);
            return false;
        }

        if (i == 0) {
            if (!painter.begin(&writer)) {
                if (errorOut)
                    *errorOut = QObject::tr("Failed to create PDF file: %1").arg(outputPath);
                QFile::remove(tempPath);
                return false;
            }
        } else {
            if (!writer.newPage()) {
                if (errorOut)
                    *errorOut = QObject::tr("Failed to add page %1 to PDF.").arg(i + 1);
                painter.end();
                QFile::remove(tempPath);
                return false;
            }
        }

        painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
        painter.drawImage(QRect(0, 0, writer.width(), writer.height()), img);
    }

    painter.end();

    if (QFileInfo(tempPath).size() <= 0) {
        if (errorOut)
            *errorOut = QObject::tr("Generated PDF is empty.");
        QFile::remove(tempPath);
        return false;
    }

    QFile::remove(outputPath);
    if (!QFile::rename(tempPath, outputPath)) {
        if (errorOut)
            *errorOut = QObject::tr("Unable to finalize PDF file: %1").arg(outputPath);
        QFile::remove(tempPath);
        return false;
    }
    return true;
}

QString Archiver::preOcrCacheKey(const PageItem &page, const OcrOptions &opts) {
    const QString lang = opts.language.trimmed().isEmpty() ? QStringLiteral("default") : opts.language.trimmed();
    const int angleTenths = qRound(PageEnhancer::clampFineAngle(page.fineAngle) * 10.0);
    const QString enh = PageEnhancer::normalizeEnhanceMode(page.enhanceMode);
    const QString cropQuery = PageEnhancer::formatCropQuery(page.cropRect);
    const QString cropTag = cropQuery.isEmpty() ? QStringLiteral("full") : cropQuery;
    const QString redactQuery = PageEnhancer::formatRedactionsQuery(page.redactions);
    const QString redactTag = redactQuery.isEmpty() ? QStringLiteral("none") : redactQuery;
    const QString clean = opts.cleanMode.trimmed().toLower();
    const QString cleanNorm = (clean == QStringLiteral("off") || clean == QStringLiteral("none") ||
                               clean == QStringLiteral("false"))
                                  ? QStringLiteral("off")
                                  : ((clean == QStringLiteral("final") || clean == QStringLiteral("clean-final"))
                                         ? QStringLiteral("final")
                                         : QStringLiteral("ocr"));
    return QStringLiteral("%1:%2:%3:%4:%5:%6:%7:%8:%9:%10:%11")
        .arg(page.id)
        .arg(page.rotation)
        .arg(angleTenths)
        .arg(enh, lang)
        .arg(opts.autoRotate ? 1 : 0)
        .arg(opts.deskew ? 1 : 0)
        .arg(cleanNorm)
        .arg(qBound(0, opts.optimizeLevel, 3))
        .arg(cropTag, redactTag);
}

bool Archiver::isPageLosslessNativePdf(const PageItem &page) {
    const QString src = page.sourcePdfPath.trimmed();
    if (src.isEmpty() || page.sourcePdfPage <= 0)
        return false;
    const QFileInfo fi(src);
    if (!fi.exists() || fi.size() <= 0)
        return false;
    return std::abs(PageEnhancer::clampFineAngle(page.fineAngle)) < 0.05 &&
           PageEnhancer::normalizeEnhanceMode(page.enhanceMode) == QStringLiteral("none") &&
           !PageEnhancer::hasCrop(page.cropRect) &&
           PageEnhancer::normalizeRedactions(page.redactions).isEmpty();
}

QHash<int, QString> Archiver::extractPdfPagesText(const QString &pdfPath, int expectedPages) {
    QHash<int, QString> result;
    const QString cleanPath = pdfPath.trimmed();
    if (cleanPath.isEmpty() || !QFileInfo::exists(cleanPath) || QFileInfo(cleanPath).size() <= 0)
        return result;

    const QString pdftotext = findExecutable(QStringLiteral("pdftotext"));
    if (pdftotext.isEmpty())
        return result;

    QString out, err;
    if (!runCommand(pdftotext, {cleanPath, QStringLiteral("-")}, 30000, &out, &err))
        return result;

    QStringList chunks = out.split(QLatin1Char('\f'));
    if (!chunks.isEmpty() && chunks.last().isEmpty())
        chunks.removeLast();
    const int count = (expectedPages > 0) ? qMin(expectedPages, chunks.size()) : chunks.size();
    for (int i = 0; i < count; ++i)
        result.insert(i + 1, chunks.at(i).trimmed());
    return result;
}

bool Archiver::extractPdfPage(const QString &sourcePdfPath, int oneBasedPage, int rotationDegrees,
                              const QString &outputPath, QString *errorOut) {
    if (sourcePdfPath.trimmed().isEmpty() || oneBasedPage <= 0 ||
        !QFileInfo::exists(sourcePdfPath) || QFileInfo(sourcePdfPath).size() <= 0) {
        if (errorOut)
            *errorOut = QObject::tr("Source PDF page is missing.");
        return false;
    }

    const QString qpdf = findExecutable(QStringLiteral("qpdf"));
    if (qpdf.isEmpty()) {
        if (errorOut)
            *errorOut = QObject::tr("qpdf was not found to extract PDF pages.");
        return false;
    }

    QDir().mkpath(QFileInfo(outputPath).absolutePath());
    const QString tempOut = outputPath + QStringLiteral(".extract.tmp");
    QFile::remove(tempOut);

    QStringList args{
        QStringLiteral("--empty"),
        QStringLiteral("--pages"),
        sourcePdfPath,
        QString::number(oneBasedPage),
        QStringLiteral("--"),
    };
    const int rot = ((rotationDegrees % 360) + 360) % 360;
    if (rot != 0)
        args << QStringLiteral("--rotate=+%1:1").arg(rot);
    args << tempOut;

    QString out, err;
    int exitCode = -1;
    bool ok = runCommand(qpdf, args, 30000, &out, &err, &exitCode);
    if (!ok && exitCode == 3 && QFileInfo::exists(tempOut) && QFileInfo(tempOut).size() > 0)
        ok = true;
    if (!ok || QFileInfo(tempOut).size() <= 0) {
        QFile::remove(tempOut);
        if (errorOut)
            *errorOut = err.isEmpty() ? QObject::tr("Failed to extract PDF page.") : err;
        return false;
    }

    QFile::remove(outputPath);
    if (!QFile::rename(tempOut, outputPath)) {
        QFile::remove(tempOut);
        if (errorOut)
            *errorOut = QObject::tr("Unable to finalize extracted PDF page: %1").arg(outputPath);
        return false;
    }
    return true;
}

bool Archiver::mergePdfSpecs(const QList<PdfPageSpec> &specs, const QString &outputPath, QString *errorOut) {
    if (specs.isEmpty()) {
        if (errorOut)
            *errorOut = QObject::tr("No PDF pages to merge.");
        return false;
    }

    QDir().mkpath(QFileInfo(outputPath).absolutePath());
    if (specs.size() == 1 && specs.first().startPage <= 1 && specs.first().endPage <= 0) {
        return copyFileAtomically(specs.first().pdfPath, outputPath, true, errorOut);
    }

    const QString qpdf = findExecutable(QStringLiteral("qpdf"));
    if (qpdf.isEmpty()) {
        if (errorOut)
            *errorOut = QObject::tr("qpdf was not found to merge PDF pages.");
        return false;
    }

    const QString tempOut = outputPath + QStringLiteral(".merge.tmp");
    QFile::remove(tempOut);

    QStringList args{QStringLiteral("--empty"), QStringLiteral("--pages")};
    for (const PdfPageSpec &spec : specs) {
        if (spec.pdfPath.trimmed().isEmpty() || !QFileInfo::exists(spec.pdfPath) ||
            QFileInfo(spec.pdfPath).size() <= 0) {
            if (errorOut)
                *errorOut = QObject::tr("Source PDF is missing: %1").arg(spec.pdfPath);
            return false;
        }
        args << spec.pdfPath;
        if (spec.endPage <= 0) {
            args << QStringLiteral("1-z");
        } else {
            const int start = qMax(1, spec.startPage);
            const int end = qMax(start, spec.endPage);
            args << (start == end ? QString::number(start) : QStringLiteral("%1-%2").arg(start).arg(end));
        }
    }
    args << QStringLiteral("--") << tempOut;

    QString out, err;
    int exitCode = -1;
    bool ok = runCommand(qpdf, args, 60000, &out, &err, &exitCode);
    // qpdf exits 3 on non-fatal warnings while still producing a complete valid output file.
    if (!ok && exitCode == 3 && QFileInfo::exists(tempOut) && QFileInfo(tempOut).size() > 0)
        ok = true;
    if (!ok || QFileInfo(tempOut).size() <= 0) {
        QFile::remove(tempOut);
        if (errorOut)
            *errorOut = err.isEmpty() ? QObject::tr("Failed to merge PDF pages.") : err;
        return false;
    }

    QFile::remove(outputPath);
    if (!QFile::rename(tempOut, outputPath)) {
        QFile::remove(tempOut);
        if (errorOut)
            *errorOut = QObject::tr("Unable to finalize merged PDF file: %1").arg(outputPath);
        return false;
    }
    return true;
}

bool Archiver::buildDocumentPdf(const QList<PageItem> &pages, const QString &directSourcePdf,
                                bool doOcr, const OcrOptions &baseOcrOpts,
                                const QHash<QString, QString> &preOcrCache,
                                const QString &workPath, const QString &fileTag,
                                const std::function<void(const QString &)> &reportProgress,
                                QString *outPdfPath, bool *outIsOwnedTemp, QString *errorOut,
                                const PdfMetadata &meta, const QString &pdfPassword) {
    if (pages.isEmpty()) {
        if (errorOut)
            *errorOut = QObject::tr("There are no pages to archive.");
        return false;
    }

    auto notify = [&](const QString &msg) {
        if (reportProgress)
            reportProgress(msg);
    };

    const bool hasVisualEdits = std::any_of(pages.cbegin(), pages.cend(), [](const PageItem &p) {
        return ((p.rotation % 360) + 360) % 360 != 0 ||
               std::abs(PageEnhancer::clampFineAngle(p.fineAngle)) >= 0.05 ||
               PageEnhancer::normalizeEnhanceMode(p.enhanceMode) != QStringLiteral("none") ||
               PageEnhancer::hasCrop(p.cropRect) ||
               !PageEnhancer::normalizeRedactions(p.redactions).isEmpty();
    });

    const bool hasQpdf = !findExecutable(QStringLiteral("qpdf")).isEmpty();
    const bool anyLosslessNative = hasQpdf && std::any_of(pages.cbegin(), pages.cend(), isPageLosslessNativePdf);

    QString workingPdf;
    bool workingOwned = false;

    if (!doOcr && !hasVisualEdits && !directSourcePdf.isEmpty() && QFileInfo::exists(directSourcePdf)) {
        workingPdf = directSourcePdf;
        workingOwned = false;
    } else if (anyLosslessNative) {
        QList<PdfPageSpec> specs;
        QStringList ownedTemps;
        auto cleanupTemps = [&]() {
            for (const QString &tmp : ownedTemps)
                QFile::remove(tmp);
            ownedTemps.clear();
        };

        auto pageOcrOpts = [&](const PageItem &pg) {
            OcrOptions opts = baseOcrOpts;
            opts.deskew = baseOcrOpts.deskew && !pg.autoDeskewChecked &&
                          (std::abs(PageEnhancer::clampFineAngle(pg.fineAngle)) < 0.05);
            opts.jobs = 0;
            return opts;
        };

        for (int i = 0; i < pages.size(); ++i) {
            const PageItem &pg = pages.at(i);
            const int rot = ((pg.rotation % 360) + 360) % 360;

            if (isPageLosslessNativePdf(pg) && (!doOcr || pg.sourcePdfHasText)) {
                if (rot == 0 && !specs.isEmpty() && specs.last().pdfPath == pg.sourcePdfPath &&
                    specs.last().endPage > 0 && specs.last().endPage + 1 == pg.sourcePdfPage) {
                    specs.last().endPage = pg.sourcePdfPage;
                } else if (rot == 0) {
                    specs.append(PdfPageSpec{pg.sourcePdfPath, pg.sourcePdfPage, pg.sourcePdfPage});
                } else {
                    const QString rotPdf = workPath + QStringLiteral("/native_rot_%1_%2.pdf").arg(fileTag).arg(i);
                    if (!extractPdfPage(pg.sourcePdfPath, pg.sourcePdfPage, rot, rotPdf, errorOut)) {
                        cleanupTemps();
                        return false;
                    }
                    ownedTemps.append(rotPdf);
                    specs.append(PdfPageSpec{rotPdf, 1, 1});
                }
            } else if (isPageLosslessNativePdf(pg) && doOcr && !pg.sourcePdfHasText) {
                const OcrOptions opts = pageOcrOpts(pg);
                const QString cached = preOcrCache.value(preOcrCacheKey(pg, opts));
                if (!cached.isEmpty() && QFileInfo::exists(cached) && QFileInfo(cached).size() > 0) {
                    specs.append(PdfPageSpec{cached, 1, 1});
                } else {
                    const QString pRaw = workPath + QStringLiteral("/part_native_%1_%2.pdf").arg(fileTag).arg(i);
                    const QString pOcr = workPath + QStringLiteral("/part_ocr_%1_%2.pdf").arg(fileTag).arg(i);
                    if (!extractPdfPage(pg.sourcePdfPath, pg.sourcePdfPage, rot, pRaw, errorOut)) {
                        cleanupTemps();
                        return false;
                    }
                    notify(QObject::tr("Running OCR..."));
                    const bool ocrOk = runOcr(pRaw, pOcr, opts, errorOut, meta);
                    QFile::remove(pRaw);
                    if (!ocrOk) {
                        QFile::remove(pOcr);
                        cleanupTemps();
                        return false;
                    }
                    ownedTemps.append(pOcr);
                    specs.append(PdfPageSpec{pOcr, 1, 1});
                }
            } else if (!doOcr) {
                int j = i + 1;
                while (j < pages.size() && !isPageLosslessNativePdf(pages.at(j)))
                    ++j;
                const QString pRaw = workPath + QStringLiteral("/part_raster_%1_%2.pdf").arg(fileTag).arg(i);
                if (!assemblePdf(pages.mid(i, j - i), pRaw, errorOut, meta)) {
                    cleanupTemps();
                    return false;
                }
                ownedTemps.append(pRaw);
                specs.append(PdfPageSpec{pRaw, 1, j - i});
                i = j - 1;
            } else {
                const OcrOptions opts = pageOcrOpts(pg);
                const QString cached = preOcrCache.value(preOcrCacheKey(pg, opts));
                if (!cached.isEmpty() && QFileInfo::exists(cached) && QFileInfo(cached).size() > 0) {
                    specs.append(PdfPageSpec{cached, 1, 1});
                } else {
                    notify(QObject::tr("Running OCR..."));
                    const QString pRaw = workPath + QStringLiteral("/part_raw_%1_%2.pdf").arg(fileTag).arg(i);
                    const QString pOcr = workPath + QStringLiteral("/part_ocr_%1_%2.pdf").arg(fileTag).arg(i);
                    if (!assemblePdf({pg}, pRaw, errorOut, meta)) {
                        cleanupTemps();
                        return false;
                    }
                    const bool ocrOk = runOcr(pRaw, pOcr, opts, errorOut, meta);
                    QFile::remove(pRaw);
                    if (!ocrOk) {
                        QFile::remove(pOcr);
                        cleanupTemps();
                        return false;
                    }
                    ownedTemps.append(pOcr);
                    specs.append(PdfPageSpec{pOcr, 1, 1});
                }
            }
        }

        notify(QObject::tr("Merging PDF pages..."));
        const QString mergedPdf = workPath + QStringLiteral("/merged_%1.pdf").arg(fileTag);
        const bool merged = mergePdfSpecs(specs, mergedPdf, errorOut);
        cleanupTemps();
        if (!merged) {
            QFile::remove(mergedPdf);
            return false;
        }
        workingPdf = mergedPdf;
        workingOwned = true;
    } else if (!doOcr) {
        const QString rawPdf = workPath + QStringLiteral("/assembled_%1.pdf").arg(fileTag);
        if (!assemblePdf(pages, rawPdf, errorOut, meta))
            return false;
        workingPdf = rawPdf;
        workingOwned = true;
    } else {
        QStringList pageOcrPdfs;
        QList<int> missingIndices;
        pageOcrPdfs.reserve(pages.size());
        for (int i = 0; i < pages.size(); ++i) {
            OcrOptions pageOpts = baseOcrOpts;
            pageOpts.deskew = baseOcrOpts.deskew && !pages.at(i).autoDeskewChecked &&
                              (std::abs(PageEnhancer::clampFineAngle(pages.at(i).fineAngle)) < 0.05);
            const QString key = preOcrCacheKey(pages.at(i), pageOpts);
            const QString cached = preOcrCache.value(key);
            if (!cached.isEmpty() && QFileInfo::exists(cached) && QFileInfo(cached).size() > 0) {
                pageOcrPdfs.append(cached);
            } else {
                pageOcrPdfs.append(QString());
                missingIndices.append(i);
            }
        }

        if (missingIndices.isEmpty()) {
            notify(QObject::tr("Merging pre-OCR pages..."));
            const QString mergedPdf = workPath + QStringLiteral("/merged_%1.pdf").arg(fileTag);
            if (!mergePdfs(pageOcrPdfs, mergedPdf, errorOut))
                return false;
            workingPdf = mergedPdf;
            workingOwned = true;
        } else if (missingIndices.size() < pages.size()) {
            notify(QObject::tr("Running OCR (%n pages)...", "", missingIndices.size()));
            const QString mergedPdf = workPath + QStringLiteral("/merged_%1.pdf").arg(fileTag);
            if (hasQpdf) {
                QList<int> noDeskewIdxs;
                QList<int> deskewIdxs;
                for (int idx : missingIndices) {
                    const PageItem &pg = pages.at(idx);
                    const bool wantDeskew = baseOcrOpts.deskew && !pg.autoDeskewChecked &&
                                            (std::abs(PageEnhancer::clampFineAngle(pg.fineAngle)) < 0.05);
                    if (wantDeskew)
                        deskewIdxs.append(idx);
                    else
                        noDeskewIdxs.append(idx);
                }

                QHash<int, PdfPageSpec> missingSpecs;
                QStringList ownedBatchPdfs;
                auto cleanupBatches = [&]() {
                    for (const QString &tmp : ownedBatchPdfs)
                        QFile::remove(tmp);
                    ownedBatchPdfs.clear();
                };

                const QList<QPair<bool, QList<int>>> batches{
                    {false, noDeskewIdxs},
                    {true, deskewIdxs},
                };
                for (int batchId = 0; batchId < batches.size(); ++batchId) {
                    const QList<int> &batchIdxs = batches.at(batchId).second;
                    if (batchIdxs.isEmpty())
                        continue;

                    QList<PageItem> batchPages;
                    batchPages.reserve(batchIdxs.size());
                    for (int idx : batchIdxs)
                        batchPages.append(pages.at(idx));

                    const QString batchRaw = workPath + QStringLiteral("/part_batch_raw_%1_%2.pdf")
                                                            .arg(fileTag)
                                                            .arg(batchId);
                    const QString batchOcr = workPath + QStringLiteral("/part_batch_ocr_%1_%2.pdf")
                                                            .arg(fileTag)
                                                            .arg(batchId);
                    if (!assemblePdf(batchPages, batchRaw, errorOut, meta)) {
                        cleanupBatches();
                        return false;
                    }
                    OcrOptions batchOpts = baseOcrOpts;
                    batchOpts.deskew = batches.at(batchId).first;
                    batchOpts.jobs = 0;
                    const bool ocrOk = runOcr(batchRaw, batchOcr, batchOpts, errorOut, meta);
                    QFile::remove(batchRaw);
                    if (!ocrOk) {
                        QFile::remove(batchOcr);
                        cleanupBatches();
                        return false;
                    }
                    ownedBatchPdfs.append(batchOcr);
                    for (int k = 0; k < batchIdxs.size(); ++k)
                        missingSpecs.insert(batchIdxs.at(k), PdfPageSpec{batchOcr, k + 1, k + 1});
                }

                QList<PdfPageSpec> finalSpecs;
                finalSpecs.reserve(pages.size());
                for (int i = 0; i < pages.size(); ++i) {
                    const PdfPageSpec spec = missingSpecs.contains(i)
                                                 ? missingSpecs.value(i)
                                                 : PdfPageSpec{pageOcrPdfs.at(i), 1, 1};
                    if (!finalSpecs.isEmpty() && finalSpecs.last().pdfPath == spec.pdfPath &&
                        finalSpecs.last().endPage > 0 && finalSpecs.last().endPage + 1 == spec.startPage) {
                        finalSpecs.last().endPage = spec.endPage;
                    } else {
                        finalSpecs.append(spec);
                    }
                }

                notify(QObject::tr("Merging pre-OCR pages..."));
                const bool merged = mergePdfSpecs(finalSpecs, mergedPdf, errorOut);
                cleanupBatches();
                if (!merged) {
                    QFile::remove(mergedPdf);
                    return false;
                }
            } else {
                QStringList ownedSinglePdfs;
                for (int idx : missingIndices) {
                    const PageItem &pg = pages.at(idx);
                    const QString pRaw = workPath + QStringLiteral("/part_raw_%1_%2.pdf").arg(fileTag).arg(idx);
                    const QString pOcr = workPath + QStringLiteral("/part_ocr_%1_%2.pdf").arg(fileTag).arg(idx);
                    if (!assemblePdf({pg}, pRaw, errorOut, meta)) {
                        for (const QString &tmp : ownedSinglePdfs)
                            QFile::remove(tmp);
                        return false;
                    }
                    OcrOptions pageOpts = baseOcrOpts;
                    pageOpts.deskew = baseOcrOpts.deskew && !pg.autoDeskewChecked &&
                                      (std::abs(PageEnhancer::clampFineAngle(pg.fineAngle)) < 0.05);
                    pageOpts.jobs = 0;
                    const bool ocrOk = runOcr(pRaw, pOcr, pageOpts, errorOut, meta);
                    QFile::remove(pRaw);
                    if (!ocrOk) {
                        QFile::remove(pOcr);
                        for (const QString &tmp : ownedSinglePdfs)
                            QFile::remove(tmp);
                        return false;
                    }
                    ownedSinglePdfs.append(pOcr);
                    pageOcrPdfs[idx] = pOcr;
                }
                notify(QObject::tr("Merging pre-OCR pages..."));
                const bool merged = mergePdfs(pageOcrPdfs, mergedPdf, errorOut);
                for (const QString &tmp : ownedSinglePdfs)
                    QFile::remove(tmp);
                if (!merged)
                    return false;
            }
            workingPdf = mergedPdf;
            workingOwned = true;
        } else {
            // 0% pre-OCR cache hit: standard whole-document assemblePdf + runOcr.
            QString srcPdf;
            bool deleteSrc = false;
            if (!hasVisualEdits && !directSourcePdf.isEmpty() && QFileInfo::exists(directSourcePdf)) {
                srcPdf = directSourcePdf;
            } else {
                srcPdf = workPath + QStringLiteral("/assembled_%1.pdf").arg(fileTag);
                if (!assemblePdf(pages, srcPdf, errorOut, meta))
                    return false;
                deleteSrc = true;
            }

            notify(QObject::tr("Running OCR (%n pages)...", "", pages.size()));
            const QString ocrPdf = workPath + QStringLiteral("/ocr_%1.pdf").arg(fileTag);
            OcrOptions docOpts = baseOcrOpts;
            const bool anyHandled = std::any_of(pages.cbegin(), pages.cend(), [](const PageItem &p) {
                return p.autoDeskewChecked || std::abs(PageEnhancer::clampFineAngle(p.fineAngle)) >= 0.05;
            });
            docOpts.deskew = baseOcrOpts.deskew && !anyHandled;
            docOpts.jobs = 0;
            const bool ocrOk = runOcr(srcPdf, ocrPdf, docOpts, errorOut, meta);
            if (deleteSrc)
                QFile::remove(srcPdf);
            if (!ocrOk) {
                QFile::remove(ocrPdf);
                return false;
            }
            workingPdf = ocrPdf;
            workingOwned = true;
        }
    }

    if (!meta.isEmpty() && !findExecutable(QStringLiteral("qpdf")).isEmpty()) {
        const QString metaPdf = workPath + QStringLiteral("/meta_%1.pdf").arg(fileTag);
        QString metaErr;
        if (applyPdfMetadata(workingPdf, metaPdf, meta, &metaErr) &&
            QFileInfo::exists(metaPdf) && QFileInfo(metaPdf).size() > 0) {
            if (workingOwned)
                QFile::remove(workingPdf);
            workingPdf = metaPdf;
            workingOwned = true;
        } else {
            QFile::remove(metaPdf);
        }
    }

    if (!pdfPassword.isEmpty()) {
        notify(QObject::tr("Encrypting PDF..."));
        const QString encPdf = workPath + QStringLiteral("/enc_%1.pdf").arg(fileTag);
        const bool encOk = encryptPdf(workingPdf, encPdf, pdfPassword, errorOut);
        if (workingOwned)
            QFile::remove(workingPdf);
        if (!encOk) {
            QFile::remove(encPdf);
            return false;
        }
        workingPdf = encPdf;
        workingOwned = true;
    }

    *outPdfPath = workingPdf;
    *outIsOwnedTemp = workingOwned;
    return true;
}

bool Archiver::mergePdfs(const QStringList &pdfPaths, const QString &outputPath, QString *errorOut) {
    if (pdfPaths.isEmpty()) {
        if (errorOut) *errorOut = QObject::tr("No PDF pages to merge.");
        return false;
    }

    QDir().mkpath(QFileInfo(outputPath).absolutePath());
    if (pdfPaths.size() == 1) {
        QFile::remove(outputPath);
        if (!QFile::copy(pdfPaths.first(), outputPath) || QFileInfo(outputPath).size() <= 0) {
            if (errorOut) *errorOut = QObject::tr("Unable to copy single-page OCR PDF.");
            return false;
        }
        return true;
    }

    const QString tempOut = outputPath + QStringLiteral(".merge.tmp");
    QFile::remove(tempOut);

    const QString qpdf = findExecutable(QStringLiteral("qpdf"));
    QString out, err;
    int exitCode = -1;
    bool ok = false;

    if (!qpdf.isEmpty()) {
        QStringList args{QStringLiteral("--empty"), QStringLiteral("--pages")};
        args << pdfPaths << QStringLiteral("--") << tempOut;
        ok = runCommand(qpdf, args, 60000, &out, &err, &exitCode);
        // qpdf exits 3 on non-fatal warnings while still producing a complete valid output file.
        if (!ok && exitCode == 3 && QFileInfo::exists(tempOut) && QFileInfo(tempOut).size() > 0)
            ok = true;
    } else {
        const QString pdfunite = findExecutable(QStringLiteral("pdfunite"));
        if (pdfunite.isEmpty()) {
            if (errorOut) *errorOut = QObject::tr("Neither qpdf nor pdfunite was found to merge PDF pages.");
            return false;
        }
        QStringList args = pdfPaths;
        args << tempOut;
        ok = runCommand(pdfunite, args, 60000, &out, &err, &exitCode);
    }

    if (!ok || QFileInfo(tempOut).size() <= 0) {
        QFile::remove(tempOut);
        if (errorOut) *errorOut = err.isEmpty() ? QObject::tr("Failed to merge PDF pages.") : err;
        return false;
    }

    QFile::remove(outputPath);
    if (!QFile::rename(tempOut, outputPath)) {
        QFile::remove(tempOut);
        if (errorOut) *errorOut = QObject::tr("Unable to finalize merged PDF file: %1").arg(outputPath);
        return false;
    }
    return true;
}

bool Archiver::renderPdfPages(const QString &pdfPath, const QString &outputDir, int dpi,
                              QStringList *imagePathsOut, QString *errorOut) {
    const QString pdftoppm = findExecutable(QStringLiteral("pdftoppm"));
    if (pdftoppm.isEmpty()) {
        if (errorOut)
            *errorOut = QObject::tr("pdftoppm was not found. Please install poppler.");
        return false;
    }

    QDir().mkpath(outputDir);
    const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss_zzz"));
    const QString prefix = outputDir + QStringLiteral("/import_%1").arg(stamp);

    QString out, err;
    if (!runCommand(pdftoppm,
                    {QStringLiteral("-png"), QStringLiteral("-r"), QString::number(dpi), pdfPath, prefix},
                    180000, &out, &err)) {
        if (errorOut)
            *errorOut = err.isEmpty() ? QObject::tr("Failed to render PDF pages.") : err;
        return false;
    }

    const QString basePrefix = QStringLiteral("import_%1-").arg(stamp);
    QDir dir(outputDir);
    const QStringList files = dir.entryList({basePrefix + QStringLiteral("*.png")}, QDir::Files, QDir::Name);
    if (files.isEmpty()) {
        if (errorOut)
            *errorOut = QObject::tr("The PDF contains no renderable pages.");
        return false;
    }

    if (imagePathsOut) {
        imagePathsOut->clear();
        for (const QString &f : files)
            imagePathsOut->append(dir.filePath(f));
    }
    return true;
}

bool Archiver::runOcr(const QString &inputPdf, const QString &outputPdf, const OcrOptions &opts,
                      QString *errorOut, const PdfMetadata &meta) {
    const QString ocrmypdf = findExecutable(QStringLiteral("ocrmypdf"));
    if (ocrmypdf.isEmpty()) {
        if (errorOut)
            *errorOut = QObject::tr("ocrmypdf was not found. Install it or disable OCR before archiving.");
        return false;
    }

    const int optimizeLevel = qBound(0, opts.optimizeLevel, 3);
    const QString cleanMode = opts.cleanMode.trimmed().toLower();
    QStringList args{
        QStringLiteral("-l"), opts.language.trimmed().isEmpty() ? detectDefaultOcrLang() : opts.language.trimmed(),
    };
    if (opts.autoRotate)
        args << QStringLiteral("--rotate-pages");
    if (opts.deskew)
        args << QStringLiteral("--deskew");
    if (!meta.title.trimmed().isEmpty())
        args << QStringLiteral("--title") << meta.title.trimmed();
    if (!meta.author.trimmed().isEmpty())
        args << QStringLiteral("--author") << meta.author.trimmed();
    if (!meta.subject.trimmed().isEmpty())
        args << QStringLiteral("--subject") << meta.subject.trimmed();
    args << QStringLiteral("--skip-text")
         << QStringLiteral("--optimize") << QString::number(optimizeLevel)
         << QStringLiteral("--output-type") << QStringLiteral("pdfa");

    if (cleanMode == QStringLiteral("final"))
        args << QStringLiteral("--clean-final");
    else if (cleanMode == QStringLiteral("ocr"))
        args << QStringLiteral("--clean");

    if (opts.jobs > 0)
        args << QStringLiteral("--jobs") << QString::number(opts.jobs);
    args << inputPdf << outputPdf;

    QProcessEnvironment env = enrichedEnvironment();
    if (opts.jobs == 1)
        env.insert(QStringLiteral("OMP_THREAD_LIMIT"), QStringLiteral("1"));

    QString out, err;
    if (!runCommand(ocrmypdf, args, 300000, &out, &err, nullptr, opts.jobs == 1 ? &env : nullptr)) {
        QFile::remove(outputPdf);
        if (errorOut)
            *errorOut = err.isEmpty() ? QObject::tr("OCR processing failed.") : err;
        return false;
    }

    if (QFileInfo(outputPdf).size() <= 0) {
        QFile::remove(outputPdf);
        if (errorOut)
            *errorOut = QObject::tr("OCR output file is empty.");
        return false;
    }
    return true;
}

bool Archiver::runOcr(const QString &inputPdf, const QString &outputPdf, const QString &lang,
                      bool clean, QString *errorOut, int jobs) {
    OcrOptions opts;
    opts.language = lang;
    opts.cleanMode = clean ? QStringLiteral("ocr") : QStringLiteral("off");
    opts.jobs = jobs;
    return runOcr(inputPdf, outputPdf, opts, errorOut);
}

bool Archiver::applyPdfMetadata(const QString &inputPdf, const QString &outputPdf,
                                const PdfMetadata &meta, QString *errorOut) {
    const QString qpdf = findExecutable(QStringLiteral("qpdf"));
    if (qpdf.isEmpty()) {
        if (errorOut)
            *errorOut = QObject::tr("qpdf was not found to write PDF metadata.");
        return false;
    }
    if (!QFileInfo::exists(inputPdf) || QFileInfo(inputPdf).size() <= 0) {
        if (errorOut)
            *errorOut = QObject::tr("Source PDF is missing or empty.");
        return false;
    }

    QString out, err;
    int exitCode = -1;
    bool ok = runCommand(qpdf,
                         {inputPdf, QStringLiteral("--json"), QStringLiteral("--json-key=qpdf"),
                          QStringLiteral("--json-object=trailer")},
                         20000, &out, &err, &exitCode);
    if (!ok && exitCode == 3 && !out.trimmed().isEmpty())
        ok = true;
    const QJsonDocument trailerDoc = QJsonDocument::fromJson(out.toUtf8());
    const QJsonArray qpdfArr = trailerDoc.object().value(QStringLiteral("qpdf")).toArray();
    if (!ok || qpdfArr.size() < 2) {
        if (errorOut)
            *errorOut = err.isEmpty() ? QObject::tr("Unable to inspect PDF trailer metadata.") : err;
        return false;
    }

    const int maxObjId = qpdfArr.at(0).toObject().value(QStringLiteral("maxobjectid")).toInt(0);
    QJsonObject trailerVal = qpdfArr.at(1).toObject().value(QStringLiteral("trailer")).toObject()
                                 .value(QStringLiteral("value")).toObject();
    if (maxObjId <= 0 || trailerVal.isEmpty()) {
        if (errorOut)
            *errorOut = QObject::tr("PDF trailer is invalid.");
        return false;
    }

    QJsonObject infoVal;
    const QString existingInfoRef = trailerVal.value(QStringLiteral("/Info")).toString().trimmed();
    if (!existingInfoRef.isEmpty()) {
        QString infoOut, infoErr;
        int infoCode = -1;
        bool infoOk = runCommand(qpdf,
                                 {inputPdf, QStringLiteral("--json"), QStringLiteral("--json-key=qpdf"),
                                  QStringLiteral("--json-object=") + existingInfoRef},
                                 20000, &infoOut, &infoErr, &infoCode);
        if (!infoOk && infoCode == 3 && !infoOut.trimmed().isEmpty())
            infoOk = true;
        if (infoOk) {
            const QJsonArray infoArr = QJsonDocument::fromJson(infoOut.toUtf8()).object()
                                           .value(QStringLiteral("qpdf")).toArray();
            if (infoArr.size() >= 2) {
                infoVal = infoArr.at(1).toObject()
                              .value(QStringLiteral("obj:") + existingInfoRef).toObject()
                              .value(QStringLiteral("value")).toObject();
            }
        }
    }

    if (!meta.title.trimmed().isEmpty())
        infoVal.insert(QStringLiteral("/Title"), QStringLiteral("u:") + meta.title.trimmed());
    if (!meta.author.trimmed().isEmpty())
        infoVal.insert(QStringLiteral("/Author"), QStringLiteral("u:") + meta.author.trimmed());
    if (!meta.subject.trimmed().isEmpty())
        infoVal.insert(QStringLiteral("/Subject"), QStringLiteral("u:") + meta.subject.trimmed());
    infoVal.insert(QStringLiteral("/Creator"), QStringLiteral("u:Papertray"));

    static const QRegularExpression ymdRe(QStringLiteral(R"re(^(\d{4})-(\d{2})-(\d{2})$)re"));
    const auto dateMatch = ymdRe.match(meta.creationDate.trimmed());
    if (dateMatch.hasMatch()) {
        infoVal.insert(QStringLiteral("/CreationDate"),
                       QStringLiteral("u:D:%1%2%3120000Z")
                           .arg(dateMatch.captured(1), dateMatch.captured(2), dateMatch.captured(3)));
    }

    const QString newInfoRef = QStringLiteral("%1 0 R").arg(maxObjId + 1);
    trailerVal.insert(QStringLiteral("/Info"), newInfoRef);

    QJsonObject metaHdr;
    metaHdr.insert(QStringLiteral("jsonversion"), 2);
    QJsonObject metaObjs;
    metaObjs.insert(QStringLiteral("trailer"), QJsonObject{{QStringLiteral("value"), trailerVal}});
    metaObjs.insert(QStringLiteral("obj:") + newInfoRef, QJsonObject{{QStringLiteral("value"), infoVal}});
    QJsonObject patchRoot;
    patchRoot.insert(QStringLiteral("qpdf"), QJsonArray{metaHdr, metaObjs});

    QDir().mkpath(QFileInfo(outputPdf).absolutePath());
    const QString jsonPath = outputPdf + QStringLiteral(".meta.json");
    const QString tempPdf = outputPdf + QStringLiteral(".meta.tmp");
    QFile::remove(jsonPath);
    QFile::remove(tempPdf);

    QFile jsonFile(jsonPath);
    if (!jsonFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (errorOut)
            *errorOut = QObject::tr("Failed to write temporary PDF metadata patch.");
        return false;
    }
    jsonFile.write(QJsonDocument(patchRoot).toJson(QJsonDocument::Compact));
    jsonFile.close();

    QString upOut, upErr;
    int upCode = -1;
    bool upOk = runCommand(qpdf,
                           {inputPdf, QStringLiteral("--update-from-json=") + jsonPath, tempPdf},
                           30000, &upOut, &upErr, &upCode);
    QFile::remove(jsonPath);
    if (!upOk && upCode == 3 && QFileInfo::exists(tempPdf) && QFileInfo(tempPdf).size() > 0)
        upOk = true;
    if (!upOk || QFileInfo(tempPdf).size() <= 0) {
        QFile::remove(tempPdf);
        if (errorOut)
            *errorOut = upErr.isEmpty() ? QObject::tr("Failed to write PDF metadata.") : upErr;
        return false;
    }

    QFile::remove(outputPdf);
    if (!QFile::rename(tempPdf, outputPdf)) {
        QFile::remove(tempPdf);
        if (errorOut)
            *errorOut = QObject::tr("Unable to finalize PDF file: %1").arg(outputPdf);
        return false;
    }
    return true;
}

bool Archiver::encryptPdf(const QString &inputPdf, const QString &outputPdf,
                          const QString &userPassword, QString *errorOut) {
    if (userPassword.isEmpty()) {
        if (errorOut)
            *errorOut = QObject::tr("PDF password cannot be empty.");
        return false;
    }
    const QString qpdf = findExecutable(QStringLiteral("qpdf"));
    if (qpdf.isEmpty()) {
        if (errorOut)
            *errorOut = QObject::tr("qpdf is required for PDF encryption.");
        return false;
    }
    if (!QFileInfo::exists(inputPdf) || QFileInfo(inputPdf).size() <= 0) {
        if (errorOut)
            *errorOut = QObject::tr("Source PDF is missing or empty.");
        return false;
    }

    QDir().mkpath(QFileInfo(outputPdf).absolutePath());
    const QString tempPdf = outputPdf + QStringLiteral(".enc.tmp");
    QFile::remove(tempPdf);

    const QString ownerPassword = QUuid::createUuid().toString(QUuid::WithoutBraces);
    QString out, err;
    int exitCode = -1;
    bool ok = false;

    if (!userPassword.contains(QLatin1Char('\n')) && !userPassword.contains(QLatin1Char('\r'))) {
        // Feed password and flags via qpdf @- stdin pipe so /proc/<pid>/cmdline never exposes secrets.
        QByteArray stdinArgs = QStringLiteral("--encrypt\n--user-password=%1\n--owner-password=%2\n--bits=256\n--\n")
                                   .arg(userPassword, ownerPassword)
                                   .toUtf8();
        ok = runCommand(qpdf, {QStringLiteral("@-"), inputPdf, tempPdf}, 30000,
                        &out, &err, &exitCode, nullptr, stdinArgs);
        stdinArgs.fill('\0');
        if (!ok && exitCode == 3 && QFileInfo::exists(tempPdf) && QFileInfo(tempPdf).size() > 0)
            ok = true;

        if (!ok && !QFileInfo::exists(tempPdf) &&
            (err.contains(QStringLiteral("unknown option"), Qt::CaseInsensitive) ||
             err.contains(QStringLiteral("--user-password"), Qt::CaseInsensitive))) {
            QByteArray legacyArgs = QStringLiteral("--encrypt\n%1\n%2\n256\n--\n")
                                        .arg(userPassword, ownerPassword)
                                        .toUtf8();
            out.clear();
            err.clear();
            exitCode = -1;
            ok = runCommand(qpdf, {QStringLiteral("@-"), inputPdf, tempPdf}, 30000,
                            &out, &err, &exitCode, nullptr, legacyArgs);
            legacyArgs.fill('\0');
            if (!ok && exitCode == 3 && QFileInfo::exists(tempPdf) && QFileInfo(tempPdf).size() > 0)
                ok = true;
        }
    } else {
        const QString jobPath = outputPdf + QStringLiteral(".enc.job.json");
        QFile::remove(jobPath);
        QFile jobFile(jobPath);
        if (!jobFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            if (errorOut)
                *errorOut = QObject::tr("Failed to encrypt PDF.");
            return false;
        }
        jobFile.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
        const QJsonObject encryptObj{
            {QStringLiteral("userPassword"), userPassword},
            {QStringLiteral("ownerPassword"), ownerPassword},
            {QStringLiteral("256bit"), QJsonObject{}},
        };
        const QJsonObject jobRoot{
            {QStringLiteral("inputFile"), inputPdf},
            {QStringLiteral("outputFile"), tempPdf},
            {QStringLiteral("encrypt"), encryptObj},
        };
        QByteArray jobBytes = QJsonDocument(jobRoot).toJson(QJsonDocument::Compact);
        const bool wroteJob = (jobFile.write(jobBytes) == jobBytes.size()) && jobFile.flush();
        jobBytes.fill('\0');
        jobFile.close();
        if (!wroteJob) {
            QFile::remove(jobPath);
            if (errorOut)
                *errorOut = QObject::tr("Failed to encrypt PDF.");
            return false;
        }

        ok = runCommand(qpdf, {QStringLiteral("--job-json-file=") + jobPath}, 30000, &out, &err, &exitCode);
        QFile::remove(jobPath);
        if (!ok && exitCode == 3 && QFileInfo::exists(tempPdf) && QFileInfo(tempPdf).size() > 0)
            ok = true;
    }

    if (!ok || QFileInfo(tempPdf).size() <= 0) {
        QFile::remove(tempPdf);
        if (errorOut)
            *errorOut = err.isEmpty() ? QObject::tr("Failed to encrypt PDF.") : err;
        return false;
    }

    QFile::remove(outputPdf);
    if (!QFile::rename(tempPdf, outputPdf)) {
        QFile::remove(tempPdf);
        if (errorOut)
            *errorOut = QObject::tr("Unable to finalize encrypted PDF: %1").arg(outputPdf);
        return false;
    }
    return true;
}

bool Archiver::exportPageImage(const PageItem &page, const QString &outputPath, QString *errorOut) {
    if (page.imagePath.isEmpty()) {
        if (errorOut)
            *errorOut = QObject::tr("Source page image is missing.");
        return false;
    }
    QImage src(page.imagePath);
    if (src.isNull()) {
        if (errorOut)
            *errorOut = QObject::tr("Failed to read page image: %1").arg(page.imagePath);
        return false;
    }

    const QImage rendered = PageEnhancer::applyEnhancements(src, page.rotation, page.fineAngle,
                                                            page.enhanceMode, page.cropRect, page.redactions);
    if (rendered.isNull()) {
        if (errorOut)
            *errorOut = QObject::tr("Failed to render page image.");
        return false;
    }

    const QFileInfo outInfo(outputPath);
    QDir().mkpath(outInfo.absolutePath());
    const QString suffix = outInfo.suffix().toLower();
    const bool isJpg = (suffix == QStringLiteral("jpg") || suffix == QStringLiteral("jpeg"));
    const char *fmt = isJpg ? "JPEG" : "PNG";
    const int quality = isJpg ? 92 : -1;

    const QString tempOut = outputPath + QStringLiteral(".part.%1").arg(isJpg ? QStringLiteral("jpg") : QStringLiteral("png"));
    QFile::remove(tempOut);
    if (!rendered.save(tempOut, fmt, quality) || QFileInfo(tempOut).size() <= 0) {
        QFile::remove(tempOut);
        if (errorOut)
            *errorOut = QObject::tr("Failed to write image file: %1").arg(outputPath);
        return false;
    }

    QFile::remove(outputPath);
    if (!QFile::rename(tempOut, outputPath)) {
        QFile::remove(tempOut);
        if (errorOut)
            *errorOut = QObject::tr("Unable to finalize image file: %1").arg(outputPath);
        return false;
    }
    return true;
}

bool Archiver::copyFileAtomically(const QString &srcPath, const QString &dstPath, bool overwrite,
                                    QString *errorOut) {
    const QFileInfo srcInfo(srcPath);
    if (!srcInfo.exists() || srcInfo.size() <= 0) {
        if (errorOut)
            *errorOut = QObject::tr("Source PDF is missing or empty.");
        return false;
    }

    const QFileInfo origDstInfo(dstPath);
    if (!overwrite && (origDstInfo.exists() || origDstInfo.isSymLink())) {
        if (errorOut)
            *errorOut = QObject::tr("Target file already exists at %1").arg(dstPath);
        return false;
    }

    QString finalDst = dstPath;
    if (overwrite && origDstInfo.isSymLink()) {
        const QString canon = origDstInfo.canonicalFilePath();
        if (!canon.isEmpty()) {
            finalDst = canon;
        } else {
            const QString target = origDstInfo.symLinkTarget();
            if (!target.isEmpty())
                finalDst = target;
        }
    }

    const QFileInfo targetInfo(finalDst);
    if (!QDir().mkpath(targetInfo.absolutePath())) {
        if (errorOut)
            *errorOut = QObject::tr("Failed to create folder %1").arg(targetInfo.absolutePath());
        return false;
    }

    const QString nonce = QUuid::createUuid().toString(QUuid::Id128).left(8);
    const QString tempTarget = targetInfo.dir().filePath(QStringLiteral(".papertray.tmp.%1.%2.part")
                                                             .arg(QDateTime::currentMSecsSinceEpoch())
                                                             .arg(nonce));
    QFile::remove(tempTarget);

    QFile inFile(srcPath);
    if (!inFile.open(QIODevice::ReadOnly)) {
        if (errorOut)
            *errorOut = QObject::tr("Failed to write file to %1").arg(targetInfo.absolutePath());
        return false;
    }

    QFile outFile(tempTarget);
    if (!outFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        inFile.close();
        if (errorOut)
            *errorOut = QObject::tr("Failed to write file to %1").arg(targetInfo.absolutePath());
        return false;
    }

    bool writeOk = true;
    qint64 totalWritten = 0;
    QByteArray buf;
    buf.resize(64 * 1024);
    while (!inFile.atEnd()) {
        const qint64 n = inFile.read(buf.data(), buf.size());
        if (n < 0) {
            writeOk = false;
            break;
        }
        if (n == 0)
            continue;
        qint64 off = 0;
        while (off < n) {
            const qint64 w = outFile.write(buf.constData() + off, n - off);
            if (w <= 0) {
                writeOk = false;
                break;
            }
            off += w;
            totalWritten += w;
        }
        if (!writeOk)
            break;
    }
    inFile.close();

    if (writeOk)
        writeOk = outFile.flush();
#ifdef Q_OS_UNIX
    if (writeOk && outFile.handle() >= 0) {
        if (::fsync(outFile.handle()) != 0 && errno != EINVAL && errno != ENOTSUP)
            writeOk = false;
    }
#endif
    outFile.close();

    if (!writeOk || totalWritten != srcInfo.size() || QFileInfo(tempTarget).size() != srcInfo.size()) {
        QFile::remove(tempTarget);
        if (errorOut)
            *errorOut = writeOk
                            ? QObject::tr("Copied file size mismatch at %1").arg(finalDst)
                            : QObject::tr("Failed to write file to %1").arg(targetInfo.absolutePath());
        return false;
    }

    if (overwrite && targetInfo.exists())
        QFile::setPermissions(tempTarget, targetInfo.permissions());
    else
        QFile::setPermissions(tempTarget, srcInfo.permissions());

#ifdef Q_OS_UNIX
    if (overwrite) {
        if (::rename(QFile::encodeName(tempTarget).constData(),
                     QFile::encodeName(finalDst).constData()) != 0) {
            const int errNo = errno;
            QFile::remove(tempTarget);
            if (errorOut)
                *errorOut = QObject::tr("Unable to finalize file at %1 (%2)")
                                .arg(finalDst, QString::fromLocal8Bit(std::strerror(errNo)));
            return false;
        }
        return true;
    }
#endif

    if (overwrite)
        QFile::remove(finalDst);

    if (!QFile::rename(tempTarget, finalDst)) {
        QFile::remove(tempTarget);
        if (errorOut)
            *errorOut = QObject::tr("Unable to finalize file at %1").arg(finalDst);
        return false;
    }
    return true;
}

bool Archiver::archiveFile(const QString &localPdfPath, const QString &destDir,
                           const QString &desiredFilename, QString *archivedLocationOut,
                           QString *errorOut, bool *authNeededOut) {
    const QFileInfo srcInfo(localPdfPath);
    if (!srcInfo.exists() || srcInfo.size() <= 0) {
        if (errorOut)
            *errorOut = QObject::tr("Source PDF is missing or empty.");
        return false;
    }

    if (!ensureDestinationReady(destDir, errorOut, authNeededOut))
        return false;

    QString ext;
    const QString stem = splitStem(desiredFilename, &ext);
    if (ext.isEmpty())
        ext = QStringLiteral(".pdf");

    if (isSmbDestination(destDir)) {
        const QString gio = findExecutable(QStringLiteral("gio"));
        QString targetUri = joinDestination(destDir, {}, desiredFilename);
        if (gioPathExists(gio, targetUri)) {
            const QString ts = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"));
            targetUri = joinDestination(destDir, {}, QStringLiteral("%1_%2%3").arg(stem, ts, ext));
            int n = 2;
            while (gioPathExists(gio, targetUri)) {
                targetUri = joinDestination(destDir, {}, QStringLiteral("%1_%2_%3%4").arg(stem, ts).arg(n).arg(ext));
                ++n;
            }
        }

        QString out, err;
        if (!runCommand(gio, {QStringLiteral("copy"), localPdfPath, targetUri}, 120000, &out, &err)) {
            if (authNeededOut)
                *authNeededOut = looksLikeSmbAuthError(err);
            if (errorOut)
                *errorOut = err.isEmpty() ? QObject::tr("Failed to upload file to SMB share.") : err;
            return false;
        }

        const qint64 remoteSize = gioFileSize(gio, targetUri);
        if (remoteSize != srcInfo.size()) {
            runCommand(gio, {QStringLiteral("remove"), targetUri}, 10000, &out, &err);
            if (errorOut)
                *errorOut = QObject::tr("Upload size verification failed (expected %1 bytes, got %2).")
                                .arg(srcInfo.size())
                                .arg(remoteSize);
            return false;
        }

        if (archivedLocationOut)
            *archivedLocationOut = displayDestination(targetUri);
        return true;
    }

    QString targetPath = joinDestination(destDir, {}, desiredFilename);
    if (QFileInfo::exists(targetPath)) {
        const QString ts = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"));
        targetPath = joinDestination(destDir, {}, QStringLiteral("%1_%2%3").arg(stem, ts, ext));
        int n = 2;
        while (QFileInfo::exists(targetPath)) {
            targetPath = joinDestination(destDir, {}, QStringLiteral("%1_%2_%3%4").arg(stem, ts).arg(n).arg(ext));
            ++n;
        }
    }

    if (!copyFileAtomically(localPdfPath, targetPath, false, errorOut))
        return false;

    if (archivedLocationOut)
        *archivedLocationOut = targetPath;
    return true;
}

bool Archiver::openLocation(const QString &location, QString *errorOut) {
    const QString gio = findExecutable(QStringLiteral("gio"));
    if (!gio.isEmpty()) {
        const QString arg = isSmbDestination(location) ? normalizeSmbUri(location) : location;
        if (QProcess::startDetached(gio, {QStringLiteral("open"), arg}))
            return true;
    }
    const QString xdgOpen = findExecutable(QStringLiteral("xdg-open"));
    if (!xdgOpen.isEmpty() && QProcess::startDetached(xdgOpen, {location}))
        return true;

    if (errorOut)
        *errorOut = QObject::tr("No desktop opener (gio / xdg-open) is available.");
    return false;
}

namespace {

bool resolveParentFolderAndUri(const QString &location, QString *folderOut, QString *uriOut) {
    const QString clean = location.trimmed();
    if (clean.isEmpty())
        return false;

    if (Archiver::isSmbDestination(clean)) {
        QString uri = Archiver::normalizeSmbUri(clean);
        if (uri.isEmpty())
            return false;
        while (uri.size() > 7 && uri.endsWith(QLatin1Char('/')))
            uri.chop(1);
        if (clean.endsWith(QLatin1Char('/'))) {
            if (folderOut)
                *folderOut = uri;
            if (uriOut)
                uriOut->clear();
            return true;
        }
        const int slash = uri.lastIndexOf(QLatin1Char('/'));
        if (folderOut)
            *folderOut = (slash > 6) ? uri.left(slash) : uri;
        if (uriOut)
            *uriOut = uri;
        return true;
    }

    const QFileInfo fi(clean);
    if (fi.isDir() || clean.endsWith(QLatin1Char('/'))) {
        if (folderOut)
            *folderOut = QDir::cleanPath(fi.absoluteFilePath());
        if (uriOut)
            uriOut->clear();
        return true;
    }
    if (folderOut)
        *folderOut = QDir::cleanPath(fi.absolutePath());
    if (uriOut)
        *uriOut = QUrl::fromLocalFile(fi.absoluteFilePath()).toString();
    return true;
}

QString lowestCommonFolder(const QStringList &folders) {
    if (folders.isEmpty())
        return {};
    if (folders.size() == 1)
        return folders.first();

    const bool anySmb = std::any_of(folders.cbegin(), folders.cend(), [](const QString &f) {
        return Archiver::isSmbDestination(f);
    });
    if (anySmb) {
        QUrl baseUrl;
        if (!parseSmbUrl(folders.first(), &baseUrl))
            return folders.last();
        QStringList commonSegs = baseUrl.path().split(QLatin1Char('/'), Qt::SkipEmptyParts);
        if (commonSegs.isEmpty())
            return folders.last();

        for (int i = 1; i < folders.size(); ++i) {
            QUrl u;
            if (!parseSmbUrl(folders.at(i), &u) ||
                u.scheme().compare(baseUrl.scheme(), Qt::CaseInsensitive) != 0 ||
                u.host().compare(baseUrl.host(), Qt::CaseInsensitive) != 0 ||
                u.port() != baseUrl.port() ||
                u.userName() != baseUrl.userName()) {
                return folders.last();
            }
            const QStringList segs = u.path().split(QLatin1Char('/'), Qt::SkipEmptyParts);
            int k = 0;
            while (k < commonSegs.size() && k < segs.size() && commonSegs.at(k) == segs.at(k))
                ++k;
            commonSegs.resize(k);
            if (commonSegs.isEmpty())
                return folders.last();
        }

        QUrl commonUrl;
        commonUrl.setScheme(QStringLiteral("smb"));
        if (!baseUrl.userName().isEmpty())
            commonUrl.setUserName(baseUrl.userName());
        commonUrl.setHost(baseUrl.host());
        if (baseUrl.port() > 0)
            commonUrl.setPort(baseUrl.port());
        commonUrl.setPath(QLatin1Char('/') + commonSegs.join(QLatin1Char('/')));
        return encodedSmbUrl(commonUrl);
    }

    const QString firstClean = QDir::cleanPath(folders.first());
    const bool leadingSlash = firstClean.startsWith(QLatin1Char('/'));
    QStringList commonSegs = firstClean.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    for (int i = 1; i < folders.size(); ++i) {
        const QString clean = QDir::cleanPath(folders.at(i));
        if (clean.startsWith(QLatin1Char('/')) != leadingSlash)
            return folders.last();
        const QStringList segs = clean.split(QLatin1Char('/'), Qt::SkipEmptyParts);
        int k = 0;
        while (k < commonSegs.size() && k < segs.size() && commonSegs.at(k) == segs.at(k))
            ++k;
        commonSegs.resize(k);
        if (commonSegs.isEmpty())
            return leadingSlash ? QStringLiteral("/") : folders.last();
    }
    return leadingSlash
               ? (QLatin1Char('/') + commonSegs.join(QLatin1Char('/')))
               : commonSegs.join(QLatin1Char('/'));
}

} // namespace

QStringList Archiver::fileManagerRevealUris(const QStringList &locations, QString *fallbackFolderOut) {
    if (fallbackFolderOut)
        fallbackFolderOut->clear();

    QString targetFolder;
    for (int i = locations.size() - 1; i >= 0; --i) {
        QString folder;
        if (resolveParentFolderAndUri(locations.at(i), &folder, nullptr) && !folder.isEmpty()) {
            targetFolder = folder;
            break;
        }
    }
    if (targetFolder.isEmpty())
        return {};

    if (fallbackFolderOut)
        *fallbackFolderOut = targetFolder;

    QStringList uris;
    for (const QString &loc : locations) {
        QString folder;
        QString uri;
        if (!resolveParentFolderAndUri(loc, &folder, &uri))
            continue;
        if (folder == targetFolder && !uri.isEmpty() && !uris.contains(uri))
            uris.append(uri);
    }
    return uris;
}

QList<Archiver::RevealGroup> Archiver::fileManagerRevealGroups(const QStringList &locations,
                                                               QString *commonFolderOut) {
    if (commonFolderOut)
        commonFolderOut->clear();

    QList<RevealGroup> groups;
    QHash<QString, int> idxByFolder;
    QStringList folders;

    for (const QString &loc : locations) {
        QString folder;
        QString uri;
        if (!resolveParentFolderAndUri(loc, &folder, &uri) || folder.isEmpty())
            continue;
        auto it = idxByFolder.constFind(folder);
        if (it == idxByFolder.constEnd()) {
            idxByFolder.insert(folder, groups.size());
            RevealGroup g;
            g.folder = folder;
            if (!uri.isEmpty())
                g.uris.append(uri);
            groups.append(g);
            folders.append(folder);
        } else {
            RevealGroup &g = groups[it.value()];
            if (!uri.isEmpty() && !g.uris.contains(uri))
                g.uris.append(uri);
        }
    }

    if (commonFolderOut && !folders.isEmpty())
        *commonFolderOut = (folders.size() == 1) ? folders.first() : lowestCommonFolder(folders);

    return groups;
}

bool Archiver::revealInFileManager(const QStringList &locations, QString *errorOut) {
    QString commonFolder;
    const QList<RevealGroup> groups = fileManagerRevealGroups(locations, &commonFolder);
    if (groups.isEmpty() || commonFolder.isEmpty()) {
        if (errorOut)
            *errorOut = QObject::tr("No location to open.");
        return false;
    }

    QList<RevealGroup> uriGroups;
    for (const RevealGroup &g : groups) {
        if (!g.uris.isEmpty())
            uriGroups.append(g);
    }

    if (!uriGroups.isEmpty() && uriGroups.size() <= 4 && QDBusConnection::sessionBus().isConnected()) {
        bool allOk = true;
        for (const RevealGroup &g : uriGroups) {
            QDBusMessage msg = QDBusMessage::createMethodCall(
                QStringLiteral("org.freedesktop.FileManager1"),
                QStringLiteral("/org/freedesktop/FileManager1"),
                QStringLiteral("org.freedesktop.FileManager1"),
                QStringLiteral("ShowItems"));
            msg << g.uris << QString();
            const QDBusMessage reply = QDBusConnection::sessionBus().call(msg, QDBus::Block, 3000);
            if (reply.type() != QDBusMessage::ReplyMessage) {
                allOk = false;
                break;
            }
        }
        if (allOk)
            return true;
    }

    return openLocation(commonFolder, errorOut);
}
