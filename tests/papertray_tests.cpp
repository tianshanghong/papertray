#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QImage>
#include <QMimeData>
#include <QPainter>
#include <QPdfWriter>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QtTest>

#include "ainamer.h"
#include "archiver.h"
#include "backend.h"
#include "enhancer.h"
#include "filepicker.h"
#include "scanner.h"
#include "settings.h"
#include "theme.h"
#include "translator.h"
#include "workspace.h"

class FakeFilePicker : public FilePicker {
    Q_OBJECT

public:
    using FilePicker::FilePicker;
    QStringList nextFiles;
    QString nextFolder;
    QString nextSaveFile;
    int saveFileCallCount = 0;

    void pickImportFiles(const QString &) override {
        if (nextFiles.isEmpty())
            emit cancelled();
        else
            emit filesPicked(nextFiles);
    }

    void pickFolder(const QString &) override {
        if (nextFolder.isEmpty())
            emit cancelled();
        else
            emit folderPicked(nextFolder);
    }

    void pickSaveFile(const QString &, const QString &) override {
        ++saveFileCallCount;
        if (nextSaveFile.isEmpty())
            emit cancelled();
        else
            emit saveFilePicked(nextSaveFile);
    }
};

class PapertrayTests : public QObject {
    Q_OBJECT

private slots:
    void namingFormatsAndSanitizes()
    {
        QCOMPARE(Archiver::formatFilename("{date}_{subject}_{sender}", "2026-11-29", "Lease", "Northwind"),
                 QString("2026-11-29_Lease_Northwind.pdf"));
        QCOMPARE(Archiver::formatFilename("{date}_{subject}_{sender}", "2026-11-29", "Rental Contract", ""),
                 QString("2026-11-29_Rental Contract.pdf"));
        QCOMPARE(Archiver::formatFilename("{date}_{subject}_{sender}", "2026-11-29", "", ""),
                 QString("2026-11-29_Document.pdf"));
        QCOMPARE(Archiver::formatFilename("{date}_{subject}_{sender}", "2026-11-29", "租赁合同/第1期:账单?", "银行*总行"),
                 QString("2026-11-29_租赁合同第1期账单_银行总行.pdf"));
        QCOMPARE(Archiver::formatFilename("{date} - {sender} - {subject}", "2026-11-29", "Tax Return", "IRS"),
                 QString("2026-11-29 - IRS - Tax Return.pdf"));
    }

    void smbUriParsingAndJoining()
    {
        const QString uri = QStringLiteral("smb://fileserver.local/shared/Archive - 存档");
        QCOMPARE(Archiver::isSmbDestination(uri), true);
        QCOMPARE(Archiver::smbShareRoot(uri), QStringLiteral("smb://fileserver.local/shared"));
        QCOMPARE(Archiver::joinDestination(uri, QStringLiteral("Mail & Bills"), QStringLiteral("2026-11-29_Bill_Co.pdf")),
                 QStringLiteral("smb://fileserver.local/shared/Archive%20-%20%E5%AD%98%E6%A1%A3/Mail%20&%20Bills/2026-11-29_Bill_Co.pdf"));
        QCOMPARE(Archiver::isSmbDestination(QStringLiteral("/home/user/Archive")), false);
        QCOMPARE(Archiver::joinDestination(QStringLiteral("/tmp/archive"), QStringLiteral("Letters"), QStringLiteral("a.pdf")),
                 QStringLiteral("/tmp/archive/Letters/a.pdf"));
    }

    void scannerListAndOptionParsing()
    {
        const QString rawList = QStringLiteral(
            "v4l:/dev/video1|Noname|FaceTime HD Camera|virtual device\n"
            "escl:http://192.0.2.10:80|Acme|MFP-2500 series|eSCL scanner\n"
            "airscan:e0:Acme MFP-2500 series|eSCL|Acme MFP-2500 series|ip=192.0.2.10\n");
        const auto filtered = Scanner::parseDeviceList(rawList, false);
        QCOMPARE(filtered.size(), 2);
        QCOMPARE(filtered.at(0).id, QStringLiteral("escl:http://192.0.2.10:80"));
        QCOMPARE(filtered.at(1).id, QStringLiteral("airscan:e0:Acme MFP-2500 series"));
        QCOMPARE(filtered.at(0).displayLabel, QStringLiteral("Acme MFP-2500 series (escl)"));
        QCOMPARE(filtered.at(1).displayLabel, QStringLiteral("Acme MFP-2500 series (airscan)"));

        const auto all = Scanner::parseDeviceList(rawList, true);
        QCOMPARE(all.size(), 3);

        const QString rawOpts = QStringLiteral(
            "  Standard:\n"
            "    --resolution 100|200|300|600dpi [300]\n"
            "    --mode Color|Gray [Color]\n"
            "    --source Flatbed|ADF [Flatbed]\n");
        const auto opts = Scanner::parseDeviceOptions(rawOpts);
        QVERIFY(opts.hasFlatbed);
        QVERIFY(opts.hasAdf);
        QCOMPARE(opts.flatbedOption, QStringLiteral("Flatbed"));
        QCOMPARE(opts.adfOption, QStringLiteral("ADF"));
        QVERIFY(opts.supportsColor);
        QVERIFY(opts.supportsGray);
        QCOMPARE(opts.resolutions, (QList<int>{100, 200, 300, 600}));
        QCOMPARE(opts.defaultResolution, 300);
    }

    void pageManipulationCombineSidesAndUndoRedo()
    {
        QTemporaryDir cfgDir;
        QTemporaryDir imgDir;
        FakeFilePicker picker;
        Backend backend(cfgDir.path(), &picker);

        QStringList imgs;
        for (int i = 1; i <= 6; ++i)
            imgs.append(createSampleImage(imgDir.filePath(QString("p%1.png").arg(i)), QString("Page %1").arg(i)));

        backend.addPageImagesForTesting(imgs, 300);
        QCOMPARE(backend.pageCount(), 6);
        QVERIFY(backend.canCombineSides());
        QVERIFY(backend.hasUnsavedWork());

        // [F1, F2, F3, B3, B2, B1] -> [F1, B1, F2, B2, F3, B3]
        backend.combineSides();
        QCOMPARE(backend.pageCount(), 6);
        const auto combined = backend.pagesModel();
        QCOMPARE(combined.at(0).toMap().value("id").toInt(), 1);
        QCOMPARE(combined.at(1).toMap().value("id").toInt(), 6);
        QCOMPARE(combined.at(2).toMap().value("id").toInt(), 2);
        QCOMPARE(combined.at(3).toMap().value("id").toInt(), 5);
        QCOMPARE(combined.at(4).toMap().value("id").toInt(), 3);
        QCOMPARE(combined.at(5).toMap().value("id").toInt(), 4);

        backend.rotatePage(0, 90);
        QCOMPARE(backend.pagesModel().at(0).toMap().value("rotation").toInt(), 90);

        backend.movePage(0, 1);
        QCOMPARE(backend.pagesModel().at(1).toMap().value("id").toInt(), 1);

        backend.deletePage(5);
        QCOMPARE(backend.pageCount(), 5);

        QVERIFY(backend.canUndo());
        backend.undo();
        QCOMPARE(backend.pageCount(), 6);
        QVERIFY(backend.canRedo());
        backend.redo();
        QCOMPARE(backend.pageCount(), 5);
    }

    void localArchiveAndCollisionAvoidance()
    {
        QTemporaryDir cfgDir;
        QTemporaryDir destDir;
        QTemporaryDir imgDir;
        FakeFilePicker picker;
        Backend backend(cfgDir.path(), &picker);

        // General default is ~/Documents/Archive before user saves custom destination.
        QCOMPARE(backend.archiveDestination(), Backend::defaultArchivePath());

        const QString img1 = createSampleImage(imgDir.filePath("scan1.png"), "Contract");
        const QString img2 = createSampleImage(imgDir.filePath("scan2.png"), "Signature");

        QList<PageItem> pages{
            {1, img1, 0, 300, false, 0.0, {}, {}, {}},
            {2, img2, 90, 300, false, 0.0, {}, {}, {}},
        };
        const QString assembledPdf = imgDir.filePath("assembled.pdf");
        QString err;
        QVERIFY2(Archiver::assemblePdf(pages, assembledPdf, &err), qPrintable(err));
        QVERIFY(QFileInfo(assembledPdf).size() > 1000);

        const QString desired = Archiver::formatFilename("{date}_{subject}_{sender}", "2026-11-29", "Contract", "Acme");
        QString firstLoc;
        QVERIFY2(Archiver::archiveFile(assembledPdf, destDir.path(), desired, &firstLoc, &err), qPrintable(err));
        QCOMPARE(QFileInfo(firstLoc).fileName(), QString("2026-11-29_Contract_Acme.pdf"));
        QVERIFY(QFileInfo(firstLoc).size() == QFileInfo(assembledPdf).size());

        // Second archive with identical filename must not overwrite first.
        QString secondLoc;
        QVERIFY2(Archiver::archiveFile(assembledPdf, destDir.path(), desired, &secondLoc, &err), qPrintable(err));
        QVERIFY(secondLoc != firstLoc);
        QVERIFY(QFileInfo(firstLoc).exists());
        QVERIFY(QFileInfo(secondLoc).exists());
    }

    void settingsPersistInConfigDir()
    {
        QTemporaryDir cfgDir;
        {
            FakeFilePicker picker;
            Backend backend(cfgDir.path(), &picker);
            QCOMPARE(backend.aiAutoFillOnScan(), true);
            backend.saveSettings("/tmp/my-archive", "Contracts", "{date} - {sender} - {subject}", false, "eng", false,
                                 QStringLiteral("agy"), {}, {}, {}, false);
        }
        {
            FakeFilePicker picker;
            Backend reloaded(cfgDir.path(), &picker);
            QCOMPARE(reloaded.archiveDestination(), QString("/tmp/my-archive"));
            QCOMPARE(reloaded.defaultSubfolder(), QString("Contracts"));
            QCOMPARE(reloaded.selectedSubfolder(), QString("Contracts"));
            QCOMPARE(reloaded.namingTemplate(), QString("{date} - {sender} - {subject}"));
            QCOMPARE(reloaded.ocrEnabled(), false);
            QCOMPARE(reloaded.ocrLanguage(), QString("eng"));
            QCOMPARE(reloaded.ocrClean(), false);
            QCOMPARE(reloaded.aiProvider(), QString("agy"));
            QCOMPARE(reloaded.aiAutoFillOnScan(), false);
        }
    }

    void themeFallsBackAndReadsAccentAndRounding()
    {
        QTemporaryDir dir;
        Theme fallback(dir.path());
        QCOMPARE(fallback.accent(), QString("#FFD60A"));
        QCOMPARE(fallback.accentForeground(), QString("black"));

        QDir(dir.path()).mkpath("theme");
        write(dir.path() + "/theme/colors.toml", "accent = \"#112233\"\n");
        Theme colored(dir.path());
        QCOMPARE(colored.accent(), QString("#112233"));
        QCOMPARE(colored.accentForeground(), QString("white"));

        const QString response = dir.filePath("response.json");
        const QString cmd = dir.filePath("hyprctl");
        write(cmd, "#!/bin/sh\ncat '" + response.toUtf8() + "'\n");
        QVERIFY(QFile::setPermissions(cmd, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        write(response, "{\"int\":0}");

        Theme rounded(dir.path(), nullptr, cmd);
        QCOMPARE(rounded.radius(), 0);
        write(response, "{\"int\":8}");
        QTRY_COMPARE(rounded.radius(), 8);
    }

    void translatorFollowsLanguageAndPlurals()
    {
        QTemporaryDir dir;
        Translator enFallback(dir.path() + "/language", dir.path());
        QCOMPARE(enFallback.language(), QString("en"));
        QVERIFY(enFallback.translate("Main", "Save").isNull());

        write(dir.path() + "/language", "pt-BR\n");
        write(dir.path() + "/pt.json", R"({"Save": "Guardar", "Import": "Importar"})");
        write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})");
        Translator pt(dir.path() + "/language", dir.path());
        QCOMPARE(pt.language(), QString("pt-BR"));
        QCOMPARE(pt.translate("Main", "Save"), QString("Salvar"));
        QCOMPARE(pt.translate("Main", "Import"), QString("Importar"));

        QCOMPARE(Translator::pluralCategory("zh-CN", 1), QString("other"));
        QCOMPARE(Translator::pluralCategory("zh-CN", 5), QString("other"));
        QCOMPARE(Translator::pluralCategory("ru", 21), QString("one"));
        QCOMPARE(Translator::pluralCategory("ru", 22), QString("few"));
        QCOMPARE(Translator::pluralCategory("ru", 25), QString("many"));
        QCOMPARE(Translator::pluralCategory("ar", 2), QString("two"));
        QCOMPARE(Translator::pluralCategory("ja", 1), QString("other"));
    }

    void chainedWorkerCallsDoNotCrash()
    {
        QTemporaryDir cfgDir;
        FakeFilePicker picker;
        Backend backend(cfgDir.path(), &picker);

        QSignalSpy statusSpy(&backend, &Backend::statusChanged);
        backend.runChainedWorkersForTesting();
        QTRY_COMPARE_WITH_TIMEOUT(backend.statusMessage(), QString("Chained OK"), 5000);
        QVERIFY(!backend.busy());
        QVERIFY(statusSpy.count() >= 1);

        // Also run testConnection twice back-to-back to mirror Settings Test button flow.
        QTemporaryDir destDir;
        backend.saveSettings(destDir.path(), "", "{date}_{subject}_{sender}", true, "eng", true);
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 5000);
        backend.testConnection(destDir.path());
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 5000);
        QVERIFY(backend.errorMessage().isEmpty());
    }

    void pageSizeGeometryClamping()
    {
        const QString rawOpts = QStringLiteral(
            "  Geometry:\n"
            "    -l 0..215.9mm [0]\n"
            "    -t 0..296.926mm [0]\n"
            "    -x 0..215.9mm [215.9]\n"
            "    -y 0..296.926mm [296.926]\n");
        const auto opts = Scanner::parseDeviceOptions(rawOpts);
        QVERIFY(opts.supportsGeometry);
        QCOMPARE(opts.maxWidthMm, 215.9);
        QCOMPARE(opts.maxHeightMm, 296.926);

        double w = 0.0, h = 0.0;
        QVERIFY(!Scanner::geometryForPageSize("Auto", opts, &w, &h));

        QVERIFY(Scanner::geometryForPageSize("Letter", opts, &w, &h));
        QCOMPARE(w, 215.9);
        QCOMPARE(h, 279.4);

        // A4 height 297.0mm must clamp safely to scanner's maxHeightMm (296.926mm).
        QVERIFY(Scanner::geometryForPageSize("A4", opts, &w, &h));
        QCOMPARE(w, 210.0);
        QCOMPARE(h, 296.926);

        QVERIFY(Scanner::geometryForPageSize("A5", opts, &w, &h));
        QCOMPARE(w, 148.0);
        QCOMPARE(h, 210.0);

        QVERIFY(Scanner::geometryForPageSize("A6", opts, &w, &h));
        QCOMPARE(w, 105.0);
        QCOMPARE(h, 148.0);

        QVERIFY(Scanner::geometryForPageSize("B5", opts, &w, &h));
        QCOMPARE(w, 176.0);
        QCOMPARE(h, 250.0);

        // A3 clamps to Letter/A4 feeder bounds on standard scanners, and keeps full size on A3 scanners.
        QVERIFY(Scanner::geometryForPageSize("A3", opts, &w, &h));
        QCOMPARE(w, 215.9);
        QCOMPARE(h, 296.926);

        ScannerOptions a3Opts = opts;
        a3Opts.maxWidthMm = 304.8;
        a3Opts.maxHeightMm = 431.8;
        QVERIFY(Scanner::geometryForPageSize("A3", a3Opts, &w, &h));
        QCOMPARE(w, 297.0);
        QCOMPARE(h, 420.0);

        struct EnvCase {
            const char *input;
            double w;
            double h;
        };
        static constexpr EnvCase kEnvCases[] = {
            {"Env10", 104.8, 241.3},
            {"#10", 104.8, 241.3},
            {"Env9", 98.4, 225.4},
            {"Env6_75", 92.1, 165.1},
            {"Env6x9", 152.4, 228.6},
            {"6x9", 152.4, 228.6},
            {"DL", 110.0, 220.0},
            {"env_dl", 110.0, 220.0},
            {"C5", 162.0, 229.0},
            {"C6", 114.0, 162.0},
        };
        for (const EnvCase &tc : kEnvCases) {
            QVERIFY2(Scanner::geometryForPageSize(QString::fromUtf8(tc.input), opts, &w, &h), tc.input);
            QCOMPARE(w, tc.w);
            QCOMPARE(h, tc.h);
        }

        // Clamps safely to small beds too
        ScannerOptions smallOpts = opts;
        smallOpts.maxHeightMm = 200.0;
        QVERIFY(Scanner::geometryForPageSize("Env10", smallOpts, &w, &h));
        QCOMPARE(w, 104.8);
        QCOMPARE(h, 200.0);
    }

    void manualDuplexReversedAndForward()
    {
        QTemporaryDir cfgDir;
        QTemporaryDir imgDir;
        FakeFilePicker picker;
        Backend backend(cfgDir.path(), &picker);

        QStringList imgs;
        for (int i = 1; i <= 4; ++i)
            imgs.append(createSampleImage(imgDir.filePath(QString("d%1.png").arg(i)), QString("P%1").arg(i)));

        // Reversed back stack [F1, F2, B2, B1] -> [F1, B1, F2, B2]
        backend.addPageImagesForTesting(imgs, 300);
        backend.interleaveBacksForTesting(2, true);
        auto m = backend.pagesModel();
        QCOMPARE(m.at(0).toMap().value("id").toInt(), 1);
        QCOMPARE(m.at(1).toMap().value("id").toInt(), 4);
        QCOMPARE(m.at(2).toMap().value("id").toInt(), 2);
        QCOMPARE(m.at(3).toMap().value("id").toInt(), 3);

        // Forward back stack [F1, F2, B1, B2] -> [F1, B1, F2, B2]
        backend.clearDocument();
        backend.addPageImagesForTesting(imgs, 300);
        backend.interleaveBacksForTesting(2, false);
        m = backend.pagesModel();
        QCOMPARE(m.at(0).toMap().value("id").toInt(), 5);
        QCOMPARE(m.at(1).toMap().value("id").toInt(), 7);
        QCOMPARE(m.at(2).toMap().value("id").toInt(), 6);
        QCOMPARE(m.at(3).toMap().value("id").toInt(), 8);
    }

    void aiJsonParsing()
    {
        AiSuggestion s;
        const QString wrapped = QStringLiteral(
            "Here is the extracted JSON:\n```json\n"
            "{\"date\": \"2026-11-29\", \"title\": \"房屋租赁合同/补充协议\", \"party\": \"链家地产\"}\n"
            "```");
        QVERIFY(AiNamer::parseAiJson(wrapped, &s));
        QCOMPARE(s.date, QString("2026-11-29"));
        QCOMPARE(s.title, QString("房屋租赁合同补充协议"));
        QCOMPARE(s.party, QString("链家地产"));

        AiSuggestion legacyKeys;
        QVERIFY(AiNamer::parseAiJson(R"({"date":"invalid","subject":"Utility Bill","sender":"City Water"})", &legacyKeys));
        QVERIFY(legacyKeys.date.isEmpty());
        QCOMPARE(legacyKeys.title, QString("Utility Bill"));
        QCOMPARE(legacyKeys.party, QString("City Water"));
    }

    void titleAndPartyNamingAliases()
    {
        QCOMPARE(Archiver::formatFilename("{date}_{title}_{party}", "2026-11-29", "NDA", "Acme Corp"),
                 QString("2026-11-29_NDA_Acme Corp.pdf"));
        QCOMPARE(Archiver::formatFilename("{date} - {party} - {title}", "2026-11-29", "Receipt", "Hardware Co"),
                 QString("2026-11-29 - Hardware Co - Receipt.pdf"));
    }

    void omarchyAgentContextAndAutoOrder()
    {
        QCOMPARE(AiNamer::normalizeAgentId(QStringLiteral("agy")), QStringLiteral("agy"));
        QCOMPARE(AiNamer::normalizeAgentId(QStringLiteral("antigravity-cli")), QStringLiteral("agy"));
        QCOMPARE(AiNamer::normalizeAgentId(QStringLiteral("gemini")), QStringLiteral("agy"));
        QCOMPARE(AiNamer::normalizeAgentId(QStringLiteral("claude-code")), QStringLiteral("claude"));
        QCOMPARE(AiNamer::normalizeAgentId(QStringLiteral("codex")), QStringLiteral("codex"));
        QCOMPARE(AiNamer::normalizeAgentId(QStringLiteral("local")), QStringLiteral("ollama"));
        QCOMPARE(AiNamer::normalizeAgentId(QStringLiteral("dsh")), QStringLiteral("dsh"));

        QTemporaryDir dir;
        QDir(dir.path()).mkpath(QStringLiteral("defaults"));
        QDir(dir.path()).mkpath(QStringLiteral("state/usage"));

        const QString defFile = dir.filePath(QStringLiteral("defaults/agent"));
        const QString stateDir = dir.filePath(QStringLiteral("state"));
        write(defFile, "antigravity-cli\n");
        write(stateDir + QStringLiteral("/order.json"), "[\"codex\", \"agy\", \"local\", \"claude\"]");
        write(stateDir + QStringLiteral("/usage/agy.json"), "{\"id\":\"agy\",\"ready\":true}");
        write(stateDir + QStringLiteral("/usage/claude.json"), "{\"id\":\"claude\",\"ready\":false}");
        write(stateDir + QStringLiteral("/usage/codex.json"), "{\"id\":\"codex\",\"ready\":true}");

        const OmarchyAgentContext loaded = AiNamer::readOmarchyContext(defFile, stateDir);
        QCOMPARE(loaded.defaultAgent, QStringLiteral("agy"));
        QCOMPARE(loaded.panelOrder, (QStringList{QStringLiteral("codex"), QStringLiteral("agy"), QStringLiteral("ollama"), QStringLiteral("claude")}));
        QCOMPARE(loaded.readyState.value(QStringLiteral("agy"), false), true);
        QCOMPARE(loaded.readyState.value(QStringLiteral("claude"), true), false);
        QCOMPARE(loaded.readyState.value(QStringLiteral("codex"), false), true);

        AiConfig baseCfg;

        // 1. No order.json, defaultAgent = "agy", agy & codex ready, claude not ready
        {
            OmarchyAgentContext ctx;
            ctx.defaultAgent = QStringLiteral("agy");
            ctx.readyState.insert(QStringLiteral("agy"), true);
            ctx.readyState.insert(QStringLiteral("codex"), true);
            ctx.readyState.insert(QStringLiteral("claude"), false);
            QCOMPARE(AiNamer::autoProviderOrder(baseCfg, ctx),
                     (QStringList{QStringLiteral("agy"), QStringLiteral("ollama"), QStringLiteral("codex"), QStringLiteral("claude")}));
        }

        // 2. Dragged order.json = ["codex", "agy", "claude"]
        {
            OmarchyAgentContext ctx;
            ctx.panelOrder = QStringList{QStringLiteral("codex"), QStringLiteral("agy"), QStringLiteral("claude")};
            QCOMPARE(AiNamer::autoProviderOrder(baseCfg, ctx),
                     (QStringList{QStringLiteral("codex"), QStringLiteral("agy"), QStringLiteral("claude"), QStringLiteral("ollama")}));
        }

        // 3. Dragged order.json = ["local", "agy"] with codex ready, claude not ready
        {
            OmarchyAgentContext ctx;
            ctx.panelOrder = QStringList{QStringLiteral("local"), QStringLiteral("agy")};
            ctx.readyState.insert(QStringLiteral("codex"), true);
            ctx.readyState.insert(QStringLiteral("claude"), false);
            QCOMPARE(AiNamer::autoProviderOrder(baseCfg, ctx),
                     (QStringList{QStringLiteral("ollama"), QStringLiteral("agy"), QStringLiteral("codex"), QStringLiteral("claude")}));
        }

        // 4. Interactive-only defaultAgent = "dsh", empty order.json, empty readyState
        {
            OmarchyAgentContext ctx;
            ctx.defaultAgent = QStringLiteral("dsh");
            QCOMPARE(AiNamer::autoProviderOrder(baseCfg, ctx),
                     (QStringList{QStringLiteral("ollama"), QStringLiteral("agy"), QStringLiteral("claude"), QStringLiteral("codex")}));
        }

        // 5. Explicit cfg.endpoint overrides local Ollama and precedes Omarchy agents
        {
            AiConfig apiCfg;
            apiCfg.endpoint = QStringLiteral("https://api.example.com/v1");
            OmarchyAgentContext ctx;
            ctx.defaultAgent = QStringLiteral("agy");
            ctx.readyState.insert(QStringLiteral("codex"), true);
            ctx.readyState.insert(QStringLiteral("claude"), false);
            QCOMPARE(AiNamer::autoProviderOrder(apiCfg, ctx),
                     (QStringList{QStringLiteral("openai"), QStringLiteral("agy"), QStringLiteral("codex"), QStringLiteral("claude")}));
        }
    }

    void agyEnvelopeParsing()
    {
        {
            const QByteArray payload =
                "{"
                "\"conversation_id\":\"abc-123\","
                "\"status\":\"SUCCESS\","
                "\"response\":\"{\\\"date\\\":\\\"2026-11-29\\\",\\\"title\\\":\\\"ignored\\\",\\\"party\\\":\\\"ignored\\\"}\","
                "\"structured_output\":{"
                    "\"date\":\"2026-11-29\","
                    "\"title\":\"房屋租赁合同/补充\","
                    "\"party\":\"海淀区房管\""
                "}"
                "}";
            AiSuggestion s;
            QString err;
            QVERIFY2(AiNamer::parseAgyEnvelope(QString::fromUtf8(payload), &s, &err), qPrintable(err));
            QCOMPARE(s.date, QStringLiteral("2026-11-29"));
            QCOMPARE(s.title, QStringLiteral("房屋租赁合同补充"));
            QCOMPARE(s.party, QStringLiteral("海淀区房管"));
        }

        {
            const QByteArray payload =
                "{"
                "\"status\":\"SUCCESS\","
                "\"response\":\"```json\\n{\\\"date\\\": \\\"2026-10-01\\\", \\\"title\\\": \\\"Lease Agreement\\\", \\\"party\\\": \\\"Northwind Properties\\\"}\\n```\""
                "}";
            AiSuggestion s;
            QString err;
            QVERIFY2(AiNamer::parseAgyEnvelope(QString::fromUtf8(payload), &s, &err), qPrintable(err));
            QCOMPARE(s.date, QStringLiteral("2026-10-01"));
            QCOMPARE(s.title, QStringLiteral("Lease Agreement"));
            QCOMPARE(s.party, QStringLiteral("Northwind Properties"));
        }

        {
            const QByteArray payload =
                "{"
                "\"status\":\"SUCCESS\","
                "\"response\":\"```json\\n{\\\"date\\\": \\\"2026-11-30\\\", \\\"title\\\": \\\"Monthly Statement\\\", \\\"party\\\": \\\"Harbor Bank\\\"}\\n```\\n{\\\"date\\\":\\\"2026-11-30\\\",\\\"title\\\":\\\"Monthly Statement\\\",\\\"party\\\":\\\"Harbor Bank\\\"}\\n\""
                "}";
            AiSuggestion s;
            QString err;
            QVERIFY2(AiNamer::parseAgyEnvelope(QString::fromUtf8(payload), &s, &err), qPrintable(err));
            QCOMPARE(s.date, QStringLiteral("2026-11-30"));
            QCOMPARE(s.title, QStringLiteral("Monthly Statement"));
            QCOMPARE(s.party, QStringLiteral("Harbor Bank"));
        }

        {
            const QByteArray payload = "{\"status\":\"ERROR\",\"error\":\"quota exceeded\"}";
            AiSuggestion s;
            QString err;
            QVERIFY(!AiNamer::parseAgyEnvelope(QString::fromUtf8(payload), &s, &err));
            QCOMPARE(err, QStringLiteral("quota exceeded"));
        }

        {
            AiSuggestion s;
            QString err;
            QVERIFY(!AiNamer::parseAgyEnvelope(QStringLiteral("not json at all"), &s, &err));
            QVERIFY(!err.isEmpty());
        }
    }

    void fastAgyModelSelection()
    {
        const QString agyList = QStringLiteral(
            "\x1b[2KFetching available models...\n"
            "gemini-4-neon-xhigh            Gemini 4 Neon (XHigh)\n"
            "gemini-4-hydrogen-low          Gemini 4 Hydrogen (Low)\n"
            "gemini-3.8-flash-high          Gemini 3.8 Flash (High)\n"
            "gemini-3.8-flash-medium        Gemini 3.8 Flash (Medium)\n"
            "gemini-3.8-flash-low           Gemini 3.8 Flash (Low)\n"
            "claude-opus-5-5-low            Claude Opus 5.5 (Low)\n");
        QCOMPARE(AiNamer::pickFastAgyModel(agyList), QStringLiteral("gemini-3.8-flash-low"));

        // Non-TTY stdout from `agy models` separates model ID and display label with TABs.
        const QString tsvList = QStringLiteral(
            "gemini-4-neon-high\tGemini 4 Neon (High)\n"
            "gemini-3.8-flash-high\tGemini 3.8 Flash (High)\n"
            "gemini-3.8-flash-low\tGemini 3.8 Flash (Low)\n"
            "claude-opus-5-5-low\tClaude Opus 5.5 (Low)\n");
        QCOMPARE(AiNamer::pickFastAgyModel(tsvList), QStringLiteral("gemini-3.8-flash-low"));

        const QString noFlash = QStringLiteral(
            "gemini-4-neon-high             Gemini 4 Neon (High)\n"
            "gemini-4-hydrogen-low          Gemini 4 Hydrogen (Low)\n");
        QCOMPARE(AiNamer::pickFastAgyModel(noFlash), QStringLiteral("gemini-4-hydrogen-low"));

        QVERIFY(AiNamer::pickFastAgyModel(QStringLiteral("Fetching available models...\n")).isEmpty());
    }

    void splitJsonAndAgyEnvelopeParsing()
    {
        {
            const QString raw = QStringLiteral(
                "```json\n"
                "{\"documents\":["
                "{\"start_page\":4,\"date\":\"2026-11-28\",\"title\":\"电费账单/11月\",\"party\":\"国家电网\"},"
                "{\"start_page\":2,\"date\":\"bad-date\",\"title\":\"Lease\",\"party\":\"Northwind\"},"
                "{\"start_page\":2,\"date\":\"2026-11-01\",\"title\":\"Duplicate\",\"party\":\"X\"},"
                "{\"start_page\":99,\"date\":\"2026-11-01\",\"title\":\"OutOfRange\",\"party\":\"Y\"}"
                "]}\n"
                "```");
            QList<AiDocSplit> splits;
            QVERIFY(AiNamer::parseSplitJson(raw, 5, &splits));
            QCOMPARE(splits.size(), 3);
            QCOMPARE(splits.at(0).startPage, 1); // Prepended automatically when page 1 was omitted
            QCOMPARE(splits.at(1).startPage, 2);
            QVERIFY(splits.at(1).date.isEmpty());
            QCOMPARE(splits.at(1).title, QStringLiteral("Lease"));
            QCOMPARE(splits.at(1).party, QStringLiteral("Northwind"));
            QCOMPARE(splits.at(2).startPage, 4);
            QCOMPARE(splits.at(2).title, QStringLiteral("电费账单11月"));
            QCOMPARE(splits.at(2).party, QStringLiteral("国家电网"));
        }

        {
            const QByteArray payload =
                "{"
                "\"status\":\"SUCCESS\","
                "\"structured_output\":{\"documents\":["
                "{\"start_page\":1,\"date\":\"2026-11-01\",\"title\":\"Tax Notice\",\"party\":\"City Revenue\"},"
                "{\"start_page\":3,\"date\":\"2026-11-15\",\"title\":\"Bank Statement\",\"party\":\"First Bank\"}"
                "]}"
                "}";
            QList<AiDocSplit> splits;
            QString err;
            QVERIFY2(AiNamer::parseAgySplitEnvelope(QString::fromUtf8(payload), 4, &splits, &err), qPrintable(err));
            QCOMPARE(splits.size(), 2);
            QCOMPARE(splits.at(0).title, QStringLiteral("Tax Notice"));
            QCOMPARE(splits.at(1).startPage, 3);
            QCOMPARE(splits.at(1).party, QStringLiteral("First Bank"));
        }

        {
            const QByteArray errPayload = "{\"status\":\"ERROR\",\"error\":\"rate limited\"}";
            QList<AiDocSplit> splits;
            QString err;
            QVERIFY(!AiNamer::parseAgySplitEnvelope(QString::fromUtf8(errPayload), 4, &splits, &err));
            QCOMPARE(err, QStringLiteral("rate limited"));
        }
    }

    void manualSplitPerDocMetadataUndoAndClear()
    {
        QTemporaryDir cfgDir;
        QTemporaryDir imgDir;
        FakeFilePicker picker;
        Backend backend(cfgDir.path(), &picker);

        QStringList imgs;
        for (int i = 1; i <= 5; ++i)
            imgs.append(createSampleImage(imgDir.filePath(QString("m%1.png").arg(i)), QString("Mail %1").arg(i)));

        backend.addPageImagesForTesting(imgs, 300);
        QCOMPARE(backend.documentCount(), 1);
        QVERIFY(!backend.canSplitAtSelected()); // Page 0 cannot split

        // Split at index 2 and 4 -> 3 documents: p.1-2, p.3-4, p.5
        backend.toggleSplitAtPage(2);
        backend.toggleSplitAtPage(4);
        QCOMPARE(backend.documentCount(), 3);

        backend.selectDocument(0);
        QCOMPARE(backend.selectedPageIndex(), 0);
        backend.setDateText(QStringLiteral("2026-11-01"));
        backend.setSubject(QStringLiteral("Lease"));
        backend.setSender(QStringLiteral("Northwind"));
        backend.setSelectedSubfolder(QStringLiteral("Contracts"));

        backend.selectDocument(1);
        QCOMPARE(backend.selectedPageIndex(), 2);
        QVERIFY(backend.canSplitAtSelected());
        QVERIFY(backend.selectedStartsNewDoc());
        backend.setDateText(QStringLiteral("2026-11-10"));
        backend.setSubject(QStringLiteral("Power Bill"));
        backend.setSender(QStringLiteral("Utility Co"));
        backend.setSelectedSubfolder(QStringLiteral("Bills"));

        backend.selectDocument(2);
        QCOMPARE(backend.selectedPageIndex(), 4);
        backend.setSubject(QStringLiteral("Receipt"));

        // Switching back updates fields and subfolder independently
        backend.selectDocument(0);
        QCOMPARE(backend.subject(), QStringLiteral("Lease"));
        QCOMPARE(backend.selectedSubfolder(), QStringLiteral("Contracts"));
        QCOMPARE(backend.previewFilename(), QStringLiteral("2026-11-01_Lease_Northwind.pdf"));

        backend.selectPage(3); // Page 4 is inside Doc 2
        QCOMPARE(backend.activeDocumentIndex(), 1);
        QCOMPARE(backend.subject(), QStringLiteral("Power Bill"));
        QCOMPARE(backend.selectedSubfolder(), QStringLiteral("Bills"));

        // Deleting Doc 2's anchor page (index 2) transfers its metadata to page index 3!
        backend.deletePage(2);
        QCOMPARE(backend.pageCount(), 4);
        QCOMPARE(backend.documentCount(), 3);
        backend.selectDocument(1);
        QCOMPARE(backend.subject(), QStringLiteral("Power Bill"));
        QCOMPARE(backend.selectedSubfolder(), QStringLiteral("Bills"));

        // Undo restores the deleted page and original 5-page layout
        backend.undo();
        QCOMPARE(backend.pageCount(), 5);
        QCOMPARE(backend.documentCount(), 3);
        backend.redo();
        QCOMPARE(backend.pageCount(), 4);

        // Merge All collapses back into 1 document
        backend.clearAllSplits();
        QCOMPARE(backend.documentCount(), 1);
    }

    void singleAndBatchArchiveSplitDocuments()
    {
        QTemporaryDir cfgDir;
        QTemporaryDir destDir;
        QTemporaryDir imgDir;
        FakeFilePicker picker;
        Backend backend(cfgDir.path(), &picker);
        backend.saveSettings(destDir.path(), "", "{date}_{title}_{party}", false, "eng", false,
                             QStringLiteral("auto"), {}, {}, {}, false);
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 5000);

        QStringList imgs;
        for (int i = 1; i <= 4; ++i)
            imgs.append(createSampleImage(imgDir.filePath(QString("s%1.png").arg(i)), QString("Sheet %1").arg(i)));

        backend.addPageImagesForTesting(imgs, 300);
        QList<AiDocSplit> splits{
            {1, QStringLiteral("2026-11-01"), QStringLiteral("Tax Return"), QStringLiteral("IRS"), {}},
            {3, QStringLiteral("2026-11-15"), QStringLiteral("Water Bill"), QStringLiteral("City Water"), {}},
            {4, QStringLiteral("2026-11-20"), QStringLiteral("NDA"), QStringLiteral("Acme"), {}},
        };
        backend.applySplitsForTesting(splits);
        QCOMPARE(backend.documentCount(), 3);

        backend.selectDocument(1);
        backend.setSelectedSubfolder(QStringLiteral("Bills"));
        backend.selectDocument(2);
        backend.setSelectedSubfolder(QStringLiteral("Contracts"));

        // Archive only Doc 2 (Water Bill)
        backend.selectDocument(1);
        backend.archiveDocument();
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 10000);
        QVERIFY2(backend.errorMessage().isEmpty(), qPrintable(backend.errorMessage()));
        QVERIFY(QFileInfo::exists(destDir.filePath(QStringLiteral("Bills/2026-11-15_Water Bill_City Water.pdf"))));
        QVERIFY(!QFileInfo::exists(destDir.filePath(QStringLiteral("2026-11-01_Tax Return_IRS.pdf"))));
        QCOMPARE(backend.documentCount(), 2);
        QCOMPARE(backend.pageCount(), 3);

        // Batch archive the remaining 2 PDFs at once
        backend.archiveAllDocuments();
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 10000);
        QVERIFY2(backend.errorMessage().isEmpty(), qPrintable(backend.errorMessage()));
        QVERIFY(QFileInfo::exists(destDir.filePath(QStringLiteral("2026-11-01_Tax Return_IRS.pdf"))));
        QVERIFY(QFileInfo::exists(destDir.filePath(QStringLiteral("Contracts/2026-11-20_NDA_Acme.pdf"))));
        QVERIFY(!backend.hasUnsavedWork());
    }

    void fastPreviewOcrDownscalesWithoutMutatingSource()
    {
        if (Archiver::findExecutable(QStringLiteral("tesseract")).isEmpty())
            QSKIP("tesseract not installed in test environment");

        QTemporaryDir imgDir;
        const QString bigPath = imgDir.filePath(QStringLiteral("large_scan.png"));
        QImage big(2400, 3200, QImage::Format_RGB32);
        big.fill(Qt::white);
        QPainter p(&big);
        p.setPen(Qt::black);
        QFont f = p.font();
        f.setPixelSize(72);
        p.setFont(f);
        p.drawText(200, 320, QStringLiteral("NORTHWIND LEASE AGREEMENT"));
        p.drawText(200, 440, QStringLiteral("DATED 2026-11-29"));
        p.end();
        QVERIFY(big.save(bigPath, "PNG"));

        PageItem item;
        item.id = 42;
        item.imagePath = bigPath;
        item.rotation = 0;
        item.dpi = 300;

        QString err;
        const QString extracted = AiNamer::extractPageText(item, QStringLiteral("eng"), &err);
        QVERIFY2(!extracted.isEmpty(), qPrintable(err));
        QVERIFY(extracted.contains(QStringLiteral("NORTHWIND"), Qt::CaseInsensitive));

        // Original high-resolution archival image must remain untouched.
        const QImage after(bigPath);
        QCOMPARE(after.size(), QSize(2400, 3200));
    }

    void mergePdfsSingleAndMultiPage()
    {
        QTemporaryDir dir;
        const QString img1 = createSampleImage(dir.filePath(QStringLiteral("m1.png")), QStringLiteral("First"));
        const QString img2 = createSampleImage(dir.filePath(QStringLiteral("m2.png")), QStringLiteral("Second"));
        const QString pdf1 = dir.filePath(QStringLiteral("p1.pdf"));
        const QString pdf2 = dir.filePath(QStringLiteral("p2.pdf"));

        QString err;
        QVERIFY2(Archiver::assemblePdf({{1, img1, 0, 300, false, 0.0, {}, {}, {}}}, pdf1, &err), qPrintable(err));
        QVERIFY2(Archiver::assemblePdf({{2, img2, 0, 300, false, 0.0, {}, {}, {}}}, pdf2, &err), qPrintable(err));

        const QString singleMerged = dir.filePath(QStringLiteral("single_out.pdf"));
        QVERIFY2(Archiver::mergePdfs({pdf1}, singleMerged, &err), qPrintable(err));
        QVERIFY(QFileInfo(singleMerged).size() > 100);

        const QString multiMerged = dir.filePath(QStringLiteral("multi_out.pdf"));
        QVERIFY2(Archiver::mergePdfs({pdf1, pdf2}, multiMerged, &err), qPrintable(err));
        QVERIFY(QFileInfo(multiMerged).size() > 100);

        QStringList rendered;
        QVERIFY2(Archiver::renderPdfPages(multiMerged, dir.filePath(QStringLiteral("rendered")), 72, &rendered, &err),
                 qPrintable(err));
        QCOMPARE(rendered.size(), 2);
    }

    void preOcrCacheKeyInvalidation()
    {
        PageItem p{7, QStringLiteral("/tmp/p.png"), 0, 300, false, 0.0, {}, {}, {}};
        const QString base = Backend::preOcrCacheKey(p, QStringLiteral("eng"), true);

        PageItem rotated = p;
        rotated.rotation = 90;
        QVERIFY(Backend::preOcrCacheKey(rotated, QStringLiteral("eng"), true) != base);
        QVERIFY(Backend::preOcrCacheKey(p, QStringLiteral("chi_sim+eng"), true) != base);
        QVERIFY(Backend::preOcrCacheKey(p, QStringLiteral("eng"), false) != base);
    }

    void streamedScanLiveAppearanceAndSingleUndo()
    {
        QTemporaryDir cfgDir;
        QTemporaryDir imgDir;
        FakeFilePicker picker;
        Backend backend(cfgDir.path(), &picker);

        QStringList imgs;
        for (int i = 1; i <= 3; ++i)
            imgs.append(createSampleImage(imgDir.filePath(QString("st%1.png").arg(i)), QString("Stream %1").arg(i)));

        // Calling twice with overlapping path must deduplicate cleanly.
        backend.simulateStreamedScanForTesting({imgs.at(0), imgs.at(1), imgs.at(1), imgs.at(2)});
        QCOMPARE(backend.pageCount(), 3);
        QCOMPARE(backend.preOcrReadyCount(), 0);
        QCOMPARE(backend.selectedPageIndex(), 0);

        QVERIFY(backend.canUndo());
        backend.undo();
        QCOMPARE(backend.pageCount(), 0);
    }

    void archiveReusesPreOcrSinglePagePdfs()
    {
        QTemporaryDir cfgDir;
        QTemporaryDir destDir;
        QTemporaryDir imgDir;
        QTemporaryDir preOcrDir;
        FakeFilePicker picker;
        Backend backend(cfgDir.path(), &picker);
        backend.saveSettings(destDir.path(), "", "{date}_{title}_{party}", true, "eng", true,
                             QStringLiteral("auto"), {}, {}, {}, false);
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 5000);

        const QString img1 = createSampleImage(imgDir.filePath(QStringLiteral("po1.png")), QStringLiteral("Page 1"));
        const QString img2 = createSampleImage(imgDir.filePath(QStringLiteral("po2.png")), QStringLiteral("Page 2"));
        backend.addPageImagesForTesting({img1, img2}, 300);

        const auto model = backend.pagesModel();
        QCOMPARE(model.size(), 2);
        const int id1 = model.at(0).toMap().value(QStringLiteral("id")).toInt();
        const int id2 = model.at(1).toMap().value(QStringLiteral("id")).toInt();

        const QString cachedPdf1 = preOcrDir.filePath(QStringLiteral("c1.pdf"));
        const QString cachedPdf2 = preOcrDir.filePath(QStringLiteral("c2.pdf"));
        QString err;
        QVERIFY2(Archiver::assemblePdf({{id1, img1, 0, 300, false, 0.0, {}, {}, {}}}, cachedPdf1, &err), qPrintable(err));
        QVERIFY2(Archiver::assemblePdf({{id2, img2, 0, 300, false, 0.0, {}, {}, {}}}, cachedPdf2, &err), qPrintable(err));

        backend.setPreOcrPdfForTesting(id1, cachedPdf1);
        QCOMPARE(backend.preOcrReadyCount(), 1);
        backend.setPreOcrPdfForTesting(id2, cachedPdf2);
        QCOMPARE(backend.preOcrReadyCount(), 2);

        backend.setDateText(QStringLiteral("2026-11-29"));
        backend.setSubject(QStringLiteral("Merged OCR Test"));
        backend.setSender(QStringLiteral("Papertray"));
        backend.archiveDocument();

        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 10000);
        QVERIFY2(backend.errorMessage().isEmpty(), qPrintable(backend.errorMessage()));

        const QString archived = destDir.filePath(QStringLiteral("2026-11-29_Merged OCR Test_Papertray.pdf"));
        QVERIFY(QFileInfo::exists(archived));

        // Archived PDF must have 2 pages, and cached single-page PDFs must stay untouched.
        QStringList rendered;
        QVERIFY2(Archiver::renderPdfPages(archived, imgDir.filePath(QStringLiteral("verify")), 72, &rendered, &err),
                 qPrintable(err));
        QCOMPARE(rendered.size(), 2);
        QVERIFY(QFileInfo::exists(cachedPdf1));
        QVERIFY(QFileInfo::exists(cachedPdf2));
    }

    void partyNameShortening()
    {
        QCOMPARE(AiNamer::shortenPartyName(QStringLiteral("Charles Schwab & Co., Inc.")), QStringLiteral("Charles Schwab"));
        QCOMPARE(AiNamer::shortenPartyName(QStringLiteral("Charles Schwab & Co., Inc")), QStringLiteral("Charles Schwab"));
        QCOMPARE(AiNamer::shortenPartyName(QStringLiteral("Northwind Properties, LLC")), QStringLiteral("Northwind Properties"));
        QCOMPARE(AiNamer::shortenPartyName(QStringLiteral("JPMorgan Chase Bank, N.A.")), QStringLiteral("JPMorgan Chase Bank"));
        QCOMPARE(AiNamer::shortenPartyName(QStringLiteral("Acme Holdings Corp.")), QStringLiteral("Acme Holdings"));
        QCOMPARE(AiNamer::shortenPartyName(QStringLiteral("招商银行股份有限公司")), QStringLiteral("招商银行"));
        QCOMPARE(AiNamer::shortenPartyName(QStringLiteral("星巴克（中国）有限公司")), QStringLiteral("星巴克"));
        QCOMPARE(AiNamer::shortenPartyName(QStringLiteral("Procter & Gamble")), QStringLiteral("Procter & Gamble"));
        QCOMPARE(AiNamer::shortenPartyName(QStringLiteral("AT&T")), QStringLiteral("AT&T"));

        AiSuggestion s;
        QVERIFY(AiNamer::parseAiJson(
            QStringLiteral("{\"date\":\"2026-11-29\",\"title\":\"Account Statement\",\"party\":\"Charles Schwab & Co., Inc\"}"),
            &s));
        QCOMPARE(s.party, QStringLiteral("Charles Schwab"));
    }

    void deskewDetectsTiltedText()
    {
        QImage base(800, 1050, QImage::Format_RGB32);
        base.fill(Qt::white);
        QPainter p(&base);
        p.setPen(QColor(25, 25, 25));
        QFont f(QStringLiteral("Sans Serif"), 15);
        p.setFont(f);
        for (int row = 0; row < 16; ++row) {
            p.drawText(80, 120 + row * 52,
                       QStringLiteral("Papertray document scan line number %1 with sufficient horizontal span 2026").arg(row + 1));
        }
        p.end();

        auto rotateDoc = [&](double deg) {
            QImage out(base.size(), QImage::Format_RGB32);
            out.fill(Qt::white);
            QPainter rp(&out);
            rp.setRenderHint(QPainter::Antialiasing, true);
            rp.setRenderHint(QPainter::SmoothPixmapTransform, true);
            rp.translate(base.width() * 0.5, base.height() * 0.5);
            rp.rotate(deg);
            rp.translate(-base.width() * 0.5, -base.height() * 0.5);
            rp.drawImage(0, 0, base);
            rp.end();
            return out;
        };

        QCOMPARE(PageEnhancer::detectSkewAngle(base), 0.0);

        const QImage tiltedPos = rotateDoc(2.5);
        const double corrNeg = PageEnhancer::detectSkewAngle(tiltedPos);
        QVERIFY2(qAbs(corrNeg - (-2.5)) <= 0.5,
                 qPrintable(QString("Expected near -2.5, got %1").arg(corrNeg)));

        const QImage tiltedNeg = rotateDoc(-3.5);
        const double corrPos = PageEnhancer::detectSkewAngle(tiltedNeg);
        QVERIFY2(qAbs(corrPos - 3.5) <= 0.5,
                 qPrintable(QString("Expected near +3.5, got %1").arg(corrPos)));

        QImage blank(600, 800, QImage::Format_RGB32);
        blank.fill(Qt::white);
        QCOMPARE(PageEnhancer::detectSkewAngle(blank), 0.0);
    }

    void blankPageDetection()
    {
        QImage plainWhite(500, 650, QImage::Format_RGB32);
        plainWhite.fill(Qt::white);
        QVERIFY(PageEnhancer::isBlankImage(plainWhite));

        // Edge border shadow only inside outer 4% should still count as blank.
        QImage edgeShadow(500, 650, QImage::Format_RGB32);
        edgeShadow.fill(QColor(242, 242, 240));
        QPainter sp(&edgeShadow);
        sp.fillRect(0, 0, 500, 10, QColor(40, 40, 40));
        sp.fillRect(0, 0, 10, 650, QColor(40, 40, 40));
        sp.end();
        QVERIFY(PageEnhancer::isBlankImage(edgeShadow));

        // Page with a localized short stamp/header block must NOT be marked blank.
        QImage nonBlank(500, 650, QImage::Format_RGB32);
        nonBlank.fill(Qt::white);
        QPainter np(&nonBlank);
        np.setPen(Qt::black);
        np.setFont(QFont(QStringLiteral("Sans Serif"), 18, QFont::Bold));
        np.drawText(140, 200, QStringLiteral("RECEIVED 2026-11-29"));
        np.fillRect(140, 210, 180, 18, Qt::black);
        np.end();
        QVERIFY(!PageEnhancer::isBlankImage(nonBlank));
    }

    void documentWhiteningAndBw()
    {
        QImage img(400, 500, QImage::Format_RGB32);
        img.fill(QColor(225, 220, 205));
        QPainter p(&img);
        p.fillRect(40, 80, 220, 30, QColor(35, 35, 35));
        p.fillRect(260, 320, 80, 80, QColor(210, 45, 45));
        p.end();

        const QImage whitened = PageEnhancer::whitenDocument(img);
        const QColor bgPx = whitened.pixelColor(20, 20);
        const QColor textPx = whitened.pixelColor(80, 95);
        const QColor stampPx = whitened.pixelColor(300, 360);
        QVERIFY2(bgPx.red() >= 250 && bgPx.green() >= 250 && bgPx.blue() >= 250,
                 qPrintable(QString("Paper pixel not whitened: %1,%2,%3").arg(bgPx.red()).arg(bgPx.green()).arg(bgPx.blue())));
        QVERIFY(textPx.red() <= 45 && textPx.green() <= 45 && textPx.blue() <= 45);
        QVERIFY(stampPx.red() - stampPx.green() >= 100);

        const QImage bw = PageEnhancer::crispBlackWhite(img);
        QVERIFY(bw.pixelColor(20, 20).red() >= 250);
        QVERIFY(bw.pixelColor(80, 95).red() <= 10);
    }

    void fineRotateNoBlackCorners()
    {
        QImage img(400, 500, QImage::Format_RGB32);
        img.fill(Qt::white);
        QPainter p(&img);
        p.fillRect(120, 150, 160, 200, Qt::black);
        p.end();

        const QImage rotated = PageEnhancer::rotateFine(img, 3.2);
        QCOMPARE(rotated.size(), QSize(400, 500));
        for (const QPoint &corner : {QPoint(0, 0), QPoint(399, 0), QPoint(0, 499), QPoint(399, 499)}) {
            const QColor c = rotated.pixelColor(corner);
            QVERIFY2(c.red() > 245 && c.green() > 245 && c.blue() > 245,
                     qPrintable(QString("Corner darkened at %1,%2").arg(corner.x()).arg(corner.y())));
        }
    }

    void enhancementUndoRedoAndCacheKey()
    {
        QTemporaryDir cfgDir;
        QTemporaryDir imgDir;
        FakeFilePicker picker;
        Backend backend(cfgDir.path(), &picker);

        const QString img1 = createSampleImage(imgDir.filePath(QStringLiteral("e1.png")), QStringLiteral("Enhancement 1"));
        const QString img2 = createSampleImage(imgDir.filePath(QStringLiteral("e2.png")), QStringLiteral("Enhancement 2"));
        backend.addPageImagesForTesting({img1, img2}, 300);

        backend.setPageFineAngle(0, 1.8);
        QCOMPARE(backend.selectedPageFineAngle(), 1.8);
        QVERIFY(backend.selectedPageHasEnhancement());

        backend.nudgePageFineAngle(0, -0.5);
        QCOMPARE(backend.selectedPageFineAngle(), 1.3);

        backend.setPageEnhanceMode(0, QStringLiteral("document"));
        QCOMPARE(backend.selectedPageEnhanceMode(), QStringLiteral("document"));
        QVERIFY(backend.selectedPreviewUrl().contains(QStringLiteral("angle=1.3")));
        QVERIFY(backend.selectedPreviewUrl().contains(QStringLiteral("enh=document")));

        backend.applyEnhanceModeToAll(QStringLiteral("bw"));
        QCOMPARE(backend.selectedPageEnhanceMode(), QStringLiteral("bw"));
        QCOMPARE(backend.pagesModel().at(1).toMap().value(QStringLiteral("enhanceMode")).toString(),
                 QStringLiteral("bw"));

        backend.undo();
        QCOMPARE(backend.selectedPageEnhanceMode(), QStringLiteral("document"));
        backend.redo();
        QCOMPARE(backend.selectedPageEnhanceMode(), QStringLiteral("bw"));

        backend.resetPageEnhancements(0);
        QCOMPARE(backend.selectedPageFineAngle(), 0.0);
        QCOMPARE(backend.selectedPageEnhanceMode(), QStringLiteral("none"));

        QCOMPARE(backend.ocrAutoRotate(), false);
        QCOMPARE(backend.ocrDeskew(), false);

        QVariantMap s;
        s.insert(QStringLiteral("archiveDestination"), imgDir.path());
        s.insert(QStringLiteral("defaultSubfolder"), QStringLiteral("Enhanced"));
        s.insert(QStringLiteral("namingTemplate"), QStringLiteral("{date}_{title}_{party}"));
        s.insert(QStringLiteral("autoDeskew"), false);
        s.insert(QStringLiteral("defaultEnhanceMode"), QStringLiteral("document"));
        s.insert(QStringLiteral("skipBlankPages"), true);
        s.insert(QStringLiteral("ocrEnabled"), true);
        s.insert(QStringLiteral("ocrLanguage"), QStringLiteral("eng"));
        s.insert(QStringLiteral("ocrAutoRotate"), true);
        s.insert(QStringLiteral("ocrDeskew"), true);
        s.insert(QStringLiteral("ocrCleanMode"), QStringLiteral("final"));
        s.insert(QStringLiteral("ocrOptimize"), 2);
        backend.saveAllSettings(s);
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 5000);

        Backend reloaded(cfgDir.path(), &picker);
        QCOMPARE(reloaded.autoDeskew(), false);
        QCOMPARE(reloaded.defaultEnhanceMode(), QStringLiteral("document"));
        QCOMPARE(reloaded.skipBlankPages(), true);
        QCOMPARE(reloaded.ocrAutoRotate(), true);
        QCOMPARE(reloaded.ocrDeskew(), true);
        QCOMPARE(reloaded.ocrCleanMode(), QStringLiteral("final"));
        QCOMPARE(reloaded.ocrClean(), true);
        QCOMPARE(reloaded.ocrOptimize(), 2);

        PageItem p{9, QStringLiteral("/tmp/p9.png"), 0, 300, false, 0.0, QStringLiteral("none"), {}, {}};
        OcrOptions opts;
        opts.language = QStringLiteral("eng");
        opts.autoRotate = true;
        opts.deskew = true;
        opts.cleanMode = QStringLiteral("ocr");
        opts.optimizeLevel = 1;
        const QString baseKey = Backend::preOcrCacheKey(p, opts);

        PageItem pAngle = p;
        pAngle.fineAngle = 1.5;
        QVERIFY(Backend::preOcrCacheKey(pAngle, opts) != baseKey);

        PageItem pEnh = p;
        pEnh.enhanceMode = QStringLiteral("document");
        QVERIFY(Backend::preOcrCacheKey(pEnh, opts) != baseKey);
        QVERIFY(AiNamer::pageOcrCacheKey(pEnh, QStringLiteral("eng")) != AiNamer::pageOcrCacheKey(p, QStringLiteral("eng")));

        OcrOptions opts2 = opts;
        opts2.autoRotate = false;
        QVERIFY(Backend::preOcrCacheKey(p, opts2) != baseKey);
        opts2 = opts;
        opts2.deskew = false;
        QVERIFY(Backend::preOcrCacheKey(p, opts2) != baseKey);
        opts2 = opts;
        opts2.cleanMode = QStringLiteral("final");
        QVERIFY(Backend::preOcrCacheKey(p, opts2) != baseKey);
        opts2 = opts;
        opts2.optimizeLevel = 3;
        QVERIFY(Backend::preOcrCacheKey(p, opts2) != baseKey);
    }

    void copyPdfToClipboardSetsMimeTypes()
    {
        QTemporaryDir cfgDir;
        QTemporaryDir imgDir;
        FakeFilePicker picker;
        Backend backend(cfgDir.path(), &picker);
        backend.saveSettings(imgDir.path(), "", "{date}_{title}_{party}", false, "eng", false,
                             QStringLiteral("auto"), {}, {}, {}, false);
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 5000);

        const QString img1 = createSampleImage(imgDir.filePath(QStringLiteral("c1.png")), QStringLiteral("Clip 1"));
        backend.addPageImagesForTesting({img1}, 300);
        backend.setDateText(QStringLiteral("2026-11-29"));
        backend.setSubject(QStringLiteral("Clip Test"));
        backend.setSender(QStringLiteral("Acme"));

        backend.copyDocumentPdfToClipboard();
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 10000);
        QVERIFY2(backend.errorMessage().isEmpty(), qPrintable(backend.errorMessage()));

        const QString expectedStaged = QDir(cfgDir.path()).filePath(
            QStringLiteral("clipboard/2026-11-29_Clip Test_Acme.pdf"));
        QVERIFY(QFileInfo::exists(expectedStaged));
        QCOMPARE(QFileInfo(backend.lastExportedPdfPath()).absoluteFilePath(),
                 QFileInfo(expectedStaged).absoluteFilePath());

        const QMimeData *mime = QGuiApplication::clipboard()->mimeData();
        QVERIFY(mime != nullptr);
        QVERIFY(mime->hasUrls());
        QCOMPARE(mime->urls().size(), 1);
        QCOMPARE(QFileInfo(mime->urls().first().toLocalFile()).absoluteFilePath(),
                 QFileInfo(expectedStaged).absoluteFilePath());
        const QByteArray gnomeData = mime->data(QStringLiteral("x-special/gnome-copied-files"));
        QVERIFY(gnomeData.startsWith(QByteArray("copy\nfile://")));
        QCOMPARE(mime->data(QStringLiteral("application/x-kde-cutselection")), QByteArray("0"));
        QCOMPARE(mime->text(), QFileInfo(expectedStaged).absoluteFilePath());

        backend.clearMessages();
        backend.copyLastArchivedPdf();
        QVERIFY2(backend.errorMessage().isEmpty(), qPrintable(backend.errorMessage()));
        QVERIFY(backend.statusMessage().contains(QStringLiteral("2026-11-29_Clip Test_Acme.pdf")));
    }

    void savePdfAsExportsWithoutChangingArchiveDestination()
    {
        QTemporaryDir cfgDir;
        QTemporaryDir destDir;
        QTemporaryDir exportDir;
        QTemporaryDir imgDir;
        FakeFilePicker picker;
        Backend backend(cfgDir.path(), &picker);
        backend.saveSettings(destDir.path(), "Tax", "{date}_{title}_{party}", false, "eng", false,
                             QStringLiteral("auto"), {}, {}, {}, false);
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 5000);

        const QString img1 = createSampleImage(imgDir.filePath(QStringLiteral("s1.png")), QStringLiteral("Save 1"));
        const QString img2 = createSampleImage(imgDir.filePath(QStringLiteral("s2.png")), QStringLiteral("Save 2"));
        backend.addPageImagesForTesting({img1, img2}, 300);

        const QString exportTarget = exportDir.filePath(QStringLiteral("Temp Copy.pdf"));
        picker.nextSaveFile = exportTarget;
        backend.saveDocumentPdfAs();

        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 10000);
        QVERIFY2(backend.errorMessage().isEmpty(), qPrintable(backend.errorMessage()));
        QVERIFY(QFileInfo::exists(exportTarget));
        QCOMPARE(QFileInfo(backend.lastExportedPdfPath()).absoluteFilePath(),
                 QFileInfo(exportTarget).absoluteFilePath());

        QStringList rendered;
        QString err;
        QVERIFY2(Archiver::renderPdfPages(exportTarget, imgDir.filePath(QStringLiteral("save_verify")), 72,
                                          &rendered, &err),
                 qPrintable(err));
        QCOMPARE(rendered.size(), 2);

        // Save As must NOT change the configured archive destination, subfolder, or unsaved status.
        QCOMPARE(backend.archiveDestination(), destDir.path());
        QCOMPARE(backend.selectedSubfolder(), QStringLiteral("Tax"));
        QVERIFY(backend.hasUnsavedWork());
    }

    void settingsMigrationClampingAndCorruptFallback()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath(QStringLiteral("settings.json"));

        // Corrupt JSON must fall back cleanly to valid defaults.
        write(path, "{ not valid json !!!");
        AppSettings s;
        QVERIFY(!s.loadFromFile(path));
        QCOMPARE(s.ocrEnabled, true);
        QCOMPARE(s.ocrCleanMode, QStringLiteral("ocr"));
        QCOMPARE(s.ocrOptimize, 1);
        QCOMPARE(s.pageSize, QStringLiteral("Auto"));
        QCOMPARE(s.scanDpi, 300);

        // Legacy ocrClean=false migrates to ocrCleanMode="off" when ocrCleanMode is absent.
        write(path, "{\"ocrClean\": false, \"ocrOptimize\": 99, \"defaultDpi\": -10, \"defaultEnhanceMode\": \"BW\"}");
        QVERIFY(s.loadFromFile(path));
        QCOMPARE(s.ocrCleanMode, QStringLiteral("off"));
        QCOMPARE(s.ocrClean(), false);
        QCOMPARE(s.ocrOptimize, 3);
        QCOMPARE(s.scanDpi, 300);
        QCOMPARE(s.defaultEnhanceMode, QStringLiteral("bw"));

        // Out-of-range low optimize & invalid clean mode / enhance mode clamp cleanly.
        write(path, "{\"ocrCleanMode\": \"bogus\", \"ocrOptimize\": -4, \"defaultEnhanceMode\": \"unknown\"}");
        QVERIFY(s.loadFromFile(path));
        QCOMPARE(s.ocrCleanMode, QStringLiteral("ocr"));
        QCOMPARE(s.ocrOptimize, 0);
        QCOMPARE(s.defaultEnhanceMode, QStringLiteral("none"));

        // Recent senders deduplicate, promote to front, and stay capped at 20.
        for (int i = 1; i <= 24; ++i)
            s.recordRecentSender(QStringLiteral("Vendor %1").arg(i));
        QCOMPARE(s.recentSenders.size(), 20);
        QCOMPARE(s.recentSenders.first(), QStringLiteral("Vendor 24"));
        s.recordRecentSender(QStringLiteral("  Vendor 10  "));
        QCOMPARE(s.recentSenders.size(), 20);
        QCOMPARE(s.recentSenders.first(), QStringLiteral("Vendor 10"));
        QVERIFY(s.removeRecentSender(QStringLiteral("Vendor 24")));
        QVERIFY(!s.recentSenders.contains(QStringLiteral("Vendor 24")));
        QCOMPARE(s.recentSenders.size(), 19);

        // Atomic save leaves no temporary residue and round-trips cleanly.
        s.ocrCleanMode = QStringLiteral("final");
        QVERIFY(s.saveToFile(path));
        QVERIFY(QDir(dir.path()).entryList({QStringLiteral("*.tmp")}, QDir::Files).isEmpty());
        AppSettings reloaded;
        QVERIFY(reloaded.loadFromFile(path));
        QCOMPARE(reloaded.ocrCleanMode, QStringLiteral("final"));
        QCOMPARE(reloaded.recentSenders, s.recentSenders);

        QVERIFY(reloaded.clearRecentSenders());
        QVERIFY(reloaded.recentSenders.isEmpty());
        QVERIFY(!reloaded.clearRecentSenders());

        // Backend::removeRecentSender and clearRecentSenders persist across reloads.
        QTemporaryDir senderCfgDir;
        FakeFilePicker senderPicker;
        {
            Backend sb(senderCfgDir.path(), &senderPicker);
            const QString img = createSampleImage(dir.filePath(QStringLiteral("s1.png")), QStringLiteral("Sender"));
            sb.addPageImagesForTesting({img}, 300);
            sb.setSender(QStringLiteral("Northwind Bank"));
            QVariantMap sm;
            sm.insert(QStringLiteral("archiveDestination"), dir.path());
            sm.insert(QStringLiteral("ocrEnabled"), false);
            sb.saveAllSettings(sm);
            QTRY_VERIFY_WITH_TIMEOUT(!sb.busy(), 5000);
            sb.archiveDocument();
            QTRY_VERIFY_WITH_TIMEOUT(!sb.busy(), 10000);
            sb.setSender(QStringLiteral("Pacific Health"));
            sb.archiveDocument();
            QTRY_VERIFY_WITH_TIMEOUT(!sb.busy(), 10000);
            QCOMPARE(sb.recentSenders().size(), 2);
            sb.removeRecentSender(QStringLiteral("Northwind Bank"));
            QCOMPARE(sb.recentSenders(), QStringList{QStringLiteral("Pacific Health")});
        }
        {
            Backend sb2(senderCfgDir.path(), &senderPicker);
            QCOMPARE(sb2.recentSenders(), QStringList{QStringLiteral("Pacific Health")});
            sb2.clearRecentSenders();
            QVERIFY(sb2.recentSenders().isEmpty());
        }
        {
            Backend sb3(senderCfgDir.path(), &senderPicker);
            QVERIFY(sb3.recentSenders().isEmpty());
        }
    }

    void workspaceAnchorDeletionMoveAndClearUndo()
    {
        QTemporaryDir dir;
        Workspace ws;
        const QString p1 = createSampleImage(dir.filePath(QStringLiteral("p1.png")), QStringLiteral("P1"));
        const QString p2 = createSampleImage(dir.filePath(QStringLiteral("p2.png")), QStringLiteral("P2"));
        const QString p3 = createSampleImage(dir.filePath(QStringLiteral("p3.png")), QStringLiteral("P3"));
        const QList<PageItem> added = ws.appendImagePaths({p1, p2, p3}, 300, {});
        QCOMPARE(added.size(), 3);

        // Split into 3 separate documents with distinct metadata.
        QVERIFY(ws.toggleSplitAtPage(1));
        QVERIFY(ws.toggleSplitAtPage(2));
        QCOMPARE(ws.documentCount(), 3);

        ws.setSelectedPageIndex(0);
        ws.activeDocMeta().title = QStringLiteral("First");
        ws.setSelectedPageIndex(1);
        ws.activeDocMeta().title = QStringLiteral("Second");
        ws.setSelectedPageIndex(2);
        ws.activeDocMeta().title = QStringLiteral("Third");

        // Moving Doc1's anchor page (index 1) to index 0 must keep First and Second split.
        QVERIFY(ws.movePage(1, 0));
        QCOMPARE(ws.documentCount(), 3);
        QCOMPARE(ws.pages().at(0).id, added.at(1).id);
        QCOMPARE(ws.pages().at(1).id, added.at(0).id);
        QVERIFY(ws.pages().at(1).startsNewDoc);
        ws.setSelectedPageIndex(0);
        QCOMPARE(ws.activeDocMeta().title, QStringLiteral("Second"));
        ws.setSelectedPageIndex(1);
        QCOMPARE(ws.activeDocMeta().title, QStringLiteral("First"));

        // Deleting all pages one by one leaves zero pages, zero docs, and no dangling meta.
        QVERIFY(ws.deletePage(0));
        QVERIFY(ws.deletePage(0));
        QVERIFY(ws.deletePage(0));
        QVERIFY(ws.isEmpty());
        QCOMPARE(ws.documentCount(), 0);
        QCOMPARE(ws.activeDocAnchorId(), 0);

        // Undo restores the last deleted page cleanly.
        QVERIFY(ws.undo());
        QCOMPARE(ws.pageCount(), 1);
        QCOMPARE(ws.documentCount(), 1);
        QCOMPARE(ws.activeDocMeta().title, QStringLiteral("Third"));
    }

    void scannerEmptyFeederVsJamAndErrorClassification()
    {
        QVERIFY(Scanner::isEmptyFeederExit(7, QString()));
        QVERIFY(Scanner::isEmptyFeederExit(1, QStringLiteral("scanimage: sane_start: Document feeder out of documents")));
        QVERIFY(Scanner::isEmptyFeederExit(7, QStringLiteral("scanimage: sane_start: ADF is empty")));

        // Hardware faults must NOT be misclassified as a normal empty feeder even on exit 7.
        QVERIFY(!Scanner::isEmptyFeederExit(7, QStringLiteral("scanimage: sane_start: Document feeder jammed")));
        QVERIFY(!Scanner::isEmptyFeederExit(7, QStringLiteral("scanimage: sane_start: Cover open")));
        QVERIFY(!Scanner::isEmptyFeederExit(7, QStringLiteral("scanimage: sane_start: Feeder is open")));
        QVERIFY(!Scanner::isEmptyFeederExit(1, QStringLiteral("scanimage: open of device failed: Device busy")));
    }

    void archiverFilenameLengthClampAndAtomicCopy()
    {
        // Multi-byte CJK subject (> 300 UTF-8 bytes) must clamp under NAME_MAX without splitting codepoints.
        const QString longCjkSubject = QString(90, QChar(0x6587)) + QString(30, QChar(0x6863));
        const QString filename = Archiver::formatFilename(
            QStringLiteral("{date}_{subject}_{sender}"),
            QStringLiteral("2026-11-29"),
            longCjkSubject,
            QStringLiteral("Example Sender Corp"));
        QVERIFY(filename.endsWith(QStringLiteral(".pdf")));
        const QByteArray utf8 = filename.toUtf8();
        QVERIFY(utf8.size() <= 200);
        QCOMPARE(QString::fromUtf8(utf8), filename);
        QVERIFY(!filename.contains(QChar::ReplacementCharacter));

        // copyFileAtomically respects overwrite=false and overwrite=true cleanly without temp residue.
        QTemporaryDir dir;
        const QString src = dir.filePath(QStringLiteral("source.bin"));
        const QString dst = dir.filePath(QStringLiteral("dest.bin"));
        write(src, "NEW_BYTES");
        write(dst, "OLD_BYTES");

        QString err;
        QVERIFY(!Archiver::copyFileAtomically(src, dst, false, &err));
        QFile dstCheck(dst);
        QVERIFY(dstCheck.open(QIODevice::ReadOnly));
        QCOMPARE(dstCheck.readAll(), QByteArray("OLD_BYTES"));
        dstCheck.close();

        err.clear();
        QVERIFY2(Archiver::copyFileAtomically(src, dst, true, &err), qPrintable(err));
        QVERIFY(dstCheck.open(QIODevice::ReadOnly));
        QCOMPARE(dstCheck.readAll(), QByteArray("NEW_BYTES"));
        QVERIFY(QDir(dir.path()).entryList({QStringLiteral("*.tmp")}, QDir::Files).isEmpty());
    }

    void deskewCjkAndCoarseRotationAndAsyncWorkers()
    {
        QTemporaryDir cfgDir;
        QTemporaryDir imgDir;

        // Render synthetic tilted document with dense horizontal bars (simulates tilted text/CJK lines).
        QImage base(700, 900, QImage::Format_RGB32);
        base.fill(Qt::white);
        {
            QPainter p(&base);
            p.translate(350, 450);
            p.rotate(3.5);
            p.setPen(Qt::NoPen);
            p.setBrush(Qt::black);
            for (int y = -300; y <= 300; y += 36)
                p.drawRect(-220, y, 440, 10);
            p.end();
        }
        const QString tiltedPath = imgDir.filePath(QStringLiteral("tilted.png"));
        QVERIFY(base.save(tiltedPath, "PNG"));

        // Coarse 90-degree rotated view (270 deg un-rotated buffer + 90 deg coarse rotation) should
        // detect the same skew angle as the upright page.
        const double angleBase = PageEnhancer::detectSkewAngle(base, 0);
        QVERIFY(std::abs(angleBase) >= 1.5);
        QImage rotated270 = base.transformed(QTransform().rotate(270));
        const double angle90 = PageEnhancer::detectSkewAngle(rotated270, 90);
        QVERIFY(std::abs(angle90) >= 1.5);
        QVERIFY(std::abs(angle90 - angleBase) <= 1.0);

        // Create a nearly blank page for removeBlankPages async test.
        QImage blank(400, 520, QImage::Format_RGB32);
        blank.fill(Qt::white);
        const QString blankPath = imgDir.filePath(QStringLiteral("blank.png"));
        QVERIFY(blank.save(blankPath, "PNG"));

        FakeFilePicker picker;
        Backend backend(cfgDir.path(), &picker);
        backend.addPageImagesForTesting({tiltedPath, blankPath}, 300);
        QCOMPARE(backend.pageCount(), 2);

        // Async autoDeskewPage worker updates fine angle and supports Undo.
        backend.autoDeskewPage(0);
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 10000);
        QVERIFY(std::abs(backend.selectedPageFineAngle()) >= 1.5);
        backend.undo();
        QVERIFY(std::abs(backend.selectedPageFineAngle()) < 0.05);

        // PageImageProvider renders enhanced thumbnails and rejects bad IDs safely.
        const int firstId = backend.pagesModel().first().toMap().value(QStringLiteral("id")).toInt();
        QSize thumbSize;
        const QImage renderedThumb = backend.imageProvider()->requestImage(
            QStringLiteral("%1?rot=90&angle=-2.0&enh=bw&thumb=1").arg(firstId), &thumbSize, QSize());
        QVERIFY(!renderedThumb.isNull());
        QVERIFY(thumbSize.width() <= 360 && thumbSize.height() <= 360);
        QVERIFY(backend.imageProvider()->requestImage(QStringLiteral("999999?rot=0"), nullptr, QSize()).isNull());
        QVERIFY(backend.imageProvider()->requestImage(QStringLiteral("invalid"), nullptr, QSize()).isNull());

        // Async removeBlankPages removes page 2 and supports Undo back to 2 pages.
        backend.removeBlankPages();
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 10000);
        QCOMPARE(backend.pageCount(), 1);
        backend.undo();
        QCOMPARE(backend.pageCount(), 2);
    }

    void archiveBatchPartialFailureAndPartialPreOcrHit()
    {
        QTemporaryDir cfgDir;
        QTemporaryDir destDir;
        QTemporaryDir imgDir;
        FakeFilePicker picker;
        Backend backend(cfgDir.path(), &picker);
        backend.saveSettings(destDir.path(), {}, "{date}_{title}", false, "eng", false,
                             QStringLiteral("auto"), {}, {}, {}, false);
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 5000);

        const QString img1 = createSampleImage(imgDir.filePath(QStringLiteral("ok.png")), QStringLiteral("Doc One"));
        const QString img2 = createSampleImage(imgDir.filePath(QStringLiteral("missing_later.png")), QStringLiteral("Doc Two"));
        backend.addPageImagesForTesting({img1, img2}, 300);
        backend.toggleSplitAtPage(1);

        backend.selectDocument(0);
        backend.setDateText(QStringLiteral("2026-11-29"));
        backend.setSubject(QStringLiteral("Good Doc"));

        backend.selectDocument(1);
        backend.setDateText(QStringLiteral("2026-11-29"));
        backend.setSubject(QStringLiteral("Broken Doc"));

        // Delete page 2's backing image so Doc 1 archives while Doc 2 fails mid-batch.
        QVERIFY(QFile::remove(img2));

        backend.archiveAllDocuments();
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 10000);

        QVERIFY(QFileInfo::exists(QDir(destDir.path()).filePath(QStringLiteral("2026-11-29_Good Doc.pdf"))));
        QVERIFY(!QFileInfo::exists(QDir(destDir.path()).filePath(QStringLiteral("2026-11-29_Broken Doc.pdf"))));
        QVERIFY(backend.errorMessage().contains(QStringLiteral("1/2")));
        QCOMPARE(backend.pageCount(), 1);
        QCOMPARE(backend.documentCount(), 1);
        QCOMPARE(backend.subject(), QStringLiteral("Broken Doc"));
        QVERIFY(backend.hasUnsavedWork());

        // Verify Archiver::buildDocumentPdf handles partial pre-OCR hit if ocrmypdf is installed.
        if (!Archiver::findExecutable(QStringLiteral("ocrmypdf")).isEmpty()) {
            const QString pA = createSampleImage(imgDir.filePath(QStringLiteral("preA.png")), QStringLiteral("Cached Page A"));
            const QString pB = createSampleImage(imgDir.filePath(QStringLiteral("preB.png")), QStringLiteral("Uncached Page B"));
            PageItem itemA{101, pA, 0, 300, false, 0.0, QStringLiteral("none"), {}, {}};
            PageItem itemB{102, pB, 0, 300, false, 0.0, QStringLiteral("none"), {}, {}};

            OcrOptions opts;
            opts.language = QStringLiteral("eng");
            opts.autoRotate = false;
            opts.deskew = true;
            opts.cleanMode = QStringLiteral("off");
            opts.optimizeLevel = 0;

            const QString cachedPdf = imgDir.filePath(QStringLiteral("cachedA.pdf"));
            QString err;
            QVERIFY2(Archiver::assemblePdf({itemA}, cachedPdf, &err), qPrintable(err));

            QHash<QString, QString> cache;
            cache.insert(Archiver::preOcrCacheKey(itemA, opts), cachedPdf);

            QString outPdf;
            bool owned = false;
            QVERIFY2(Archiver::buildDocumentPdf({itemA, itemB}, QString(), true, opts, cache,
                                                imgDir.path(), QStringLiteral("partial"), {},
                                                &outPdf, &owned, &err),
                     qPrintable(err));
            QVERIFY(owned);
            QVERIFY(QFileInfo(outPdf).size() > 0);
            QFile::remove(outPdf);
        }
    }

    void singlePassPdftotextSplitAndMalformedAiJson()
    {
        QTemporaryDir dir;
        const QString pdfPath = dir.filePath(QStringLiteral("two_pages.pdf"));
        {
            QPdfWriter writer(pdfPath);
            writer.setResolution(150);
            writer.setPageSize(QPageSize(QPageSize::Letter));
            QPainter p(&writer);
            p.setFont(QFont(QStringLiteral("Sans"), 18));
            p.drawText(QRect(80, 80, 1000, 200), Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap,
                       QStringLiteral("PAGE_ALPHA_01 Invoice statement for account holder verification summary"));
            QVERIFY(writer.newPage());
            p.drawText(QRect(80, 80, 1000, 200), Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap,
                       QStringLiteral("PAGE_BETA_02 Utility service billing statement for monthly electricity usage"));
            p.end();
        }

        if (!Archiver::findExecutable(QStringLiteral("pdftotext")).isEmpty()) {
            PageItem pg1{1, QString(), 0, 150, false, 0.0, QString(), {}, {}};
            PageItem pg2{2, QString(), 0, 150, false, 0.0, QString(), {}, {}};
            const QStringList texts = AiNamer::extractPagesTextParallel({pg1, pg2}, pdfPath, QStringLiteral("eng"));
            QCOMPARE(texts.size(), 2);
            QVERIFY(texts.at(0).contains(QStringLiteral("PAGE_ALPHA_01")));
            QVERIFY(!texts.at(0).contains(QStringLiteral("PAGE_BETA_02")));
            QVERIFY(texts.at(1).contains(QStringLiteral("PAGE_BETA_02")));
            QVERIFY(!texts.at(1).contains(QStringLiteral("PAGE_ALPHA_01")));
        }

        // Malformed AI outputs and out-of-range split payloads must fail cleanly.
        AiSuggestion s;
        QVERIFY(!AiNamer::parseAiJson(QStringLiteral("Here is the answer without braces"), &s));
        QVERIFY(!AiNamer::parseAiJson(QStringLiteral("```json\n{bad: json}\n```"), &s));
        QVERIFY(!AiNamer::parseAiJson(QStringLiteral("{\"unknown\": true}"), &s));

        QString err;
        QVERIFY(!AiNamer::parseAgyEnvelope(QStringLiteral("{\"response\": \"no json inside\"}"), &s, &err));
        QVERIFY(!err.isEmpty());

        QList<AiDocSplit> splits;
        QVERIFY(!AiNamer::parseSplitJson(QStringLiteral("[]"), 3, &splits));
        QVERIFY(!AiNamer::parseSplitJson(QStringLiteral("{\"documents\": [{\"startPage\": 99, \"title\": \"X\"}]}"), 3, &splits));
        QVERIFY(!AiNamer::parseSplitJson(QStringLiteral("{truncated"), 3, &splits));
    }

    void clipboardDotsInFilenameAndStagingPrune()
    {
        QTemporaryDir cfgDir;
        QTemporaryDir destDir;
        QTemporaryDir imgDir;
        FakeFilePicker picker;
        Backend backend(cfgDir.path(), &picker);
        backend.saveSettings(destDir.path(), {}, "{date}_{subject}_{sender}", false, "eng", false,
                             QStringLiteral("auto"), {}, {}, {}, false);
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 5000);

        // Pre-seed clipboard staging dir with 14 stale PDFs to verify 12-file pruning cap.
        const QString clipDirPath = cfgDir.filePath(QStringLiteral("clipboard"));
        QVERIFY(QDir().mkpath(clipDirPath));
        for (int i = 0; i < 14; ++i) {
            const QString f = QDir(clipDirPath).filePath(QStringLiteral("old_%1.pdf").arg(i, 2, 10, QLatin1Char('0')));
            write(f, "%PDF-1.4\n");
            QFile tf(f);
            QVERIFY(tf.open(QIODevice::ReadWrite));
            tf.setFileTime(QDateTime::currentDateTimeUtc().addSecs(-3600 + i * 10), QFileDevice::FileModificationTime);
            tf.close();
        }

        const QString img = createSampleImage(imgDir.filePath(QStringLiteral("dot.png")), QStringLiteral("Dot Filename"));
        backend.addPageImagesForTesting({img}, 300);
        backend.setDateText(QStringLiteral("2026-11-29"));
        backend.setSubject(QStringLiteral("v2.1 Statement"));
        backend.setSender(QStringLiteral("U.S. Bank"));

        backend.copyDocumentPdfToClipboard();
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 10000);
        QVERIFY2(backend.errorMessage().isEmpty(), qPrintable(backend.errorMessage()));

        const QString expectedPath = QDir(clipDirPath).filePath(QStringLiteral("2026-11-29_v2.1 Statement_U.S. Bank.pdf"));
        QVERIFY(QFileInfo::exists(expectedPath));
        const QMimeData *mime = QGuiApplication::clipboard()->mimeData();
        QVERIFY(mime != nullptr);
        QCOMPARE(mime->text(), QFileInfo(expectedPath).absoluteFilePath());

        // After keeping at most 12 previous files plus the newly staged file, <= 13 remain.
        const QStringList remaining = QDir(clipDirPath).entryList({QStringLiteral("*.pdf")}, QDir::Files);
        QVERIFY2(remaining.size() <= 13, qPrintable(QString::number(remaining.size())));
        QVERIFY(remaining.contains(QStringLiteral("2026-11-29_v2.1 Statement_U.S. Bank.pdf")));
        QVERIFY(!remaining.contains(QStringLiteral("old_00.pdf")));
    }

    void defaultOcrLangMatchesSystemLocale()
    {
        const QStringList chiAndEng{QStringLiteral("chi_sim"), QStringLiteral("eng")};
        QCOMPARE(Archiver::detectDefaultOcrLangForLocale(QStringLiteral("en_US"), chiAndEng),
                 QStringLiteral("eng"));
        QCOMPARE(Archiver::detectDefaultOcrLangForLocale(QStringLiteral("zh_CN"), chiAndEng),
                 QStringLiteral("chi_sim+eng"));
        QCOMPARE(Archiver::detectDefaultOcrLangForLocale(QStringLiteral("zh-CN.UTF-8"), chiAndEng),
                 QStringLiteral("chi_sim+eng"));
        QCOMPARE(Archiver::detectDefaultOcrLangForLocale(QStringLiteral("zh_TW"),
                                                        {QStringLiteral("chi_tra"), QStringLiteral("eng")}),
                 QStringLiteral("chi_tra+eng"));
        QCOMPARE(Archiver::detectDefaultOcrLangForLocale(QStringLiteral("ja_JP"),
                                                        {QStringLiteral("jpn"), QStringLiteral("eng")}),
                 QStringLiteral("jpn+eng"));
        QCOMPARE(Archiver::detectDefaultOcrLangForLocale(QStringLiteral("de_DE"),
                                                        {QStringLiteral("eng")}),
                 QStringLiteral("eng"));
        QCOMPARE(Archiver::detectDefaultOcrLangForLocale(QStringLiteral("fr_FR"),
                                                        {QStringLiteral("fra")}),
                 QStringLiteral("fra"));
        QCOMPARE(Archiver::detectDefaultOcrLangForLocale(QStringLiteral("en_US"),
                                                        {QStringLiteral("deu")}),
                 QStringLiteral("deu"));
        QCOMPARE(Archiver::detectDefaultOcrLangForLocale(QStringLiteral("en_US"), {}),
                 QStringLiteral("eng"));
    }

    void gvfsSmbPathNormalization()
    {
        const QString gvfsPath = QStringLiteral("/run/user/1000/gvfs/smb-share:server=nas.local,share=docs/Archive - 存档/Mail");
        QCOMPARE(Archiver::isSmbDestination(gvfsPath), true);
        QCOMPARE(Archiver::gvfsPathToSmbUri(gvfsPath),
                 QStringLiteral("smb://nas.local/docs/Archive - 存档/Mail"));
        QCOMPARE(Archiver::normalizeDestination(gvfsPath),
                 QStringLiteral("smb://nas.local/docs/Archive - 存档/Mail"));
        QCOMPARE(Archiver::smbShareRoot(gvfsPath),
                 QStringLiteral("smb://nas.local/docs"));
        QCOMPARE(Archiver::joinDestination(gvfsPath, QStringLiteral("Taxes"), QStringLiteral("doc.pdf")),
                 QStringLiteral("smb://nas.local/docs/Archive%20-%20%E5%AD%98%E6%A1%A3/Mail/Taxes/doc.pdf"));

        const QString gvfsAuthPath = QStringLiteral(
            "/run/user/1000/gvfs/smb-share:domain=WORK,port=4450,server=nas.local,share=docs,user=alice/Tax");
        QCOMPARE(Archiver::isSmbDestination(gvfsAuthPath), true);
        QCOMPARE(Archiver::gvfsPathToSmbUri(gvfsAuthPath),
                 QStringLiteral("smb://WORK;alice@nas.local:4450/docs/Tax"));

        const QString dotGvfsPath = QStringLiteral("/home/user/.gvfs/smb-share:server=nas.local,share=scans");
        QCOMPARE(Archiver::isSmbDestination(dotGvfsPath), true);
        QCOMPARE(Archiver::gvfsPathToSmbUri(dotGvfsPath),
                 QStringLiteral("smb://nas.local/scans"));

        const QString localPath = QStringLiteral("/home/user/Documents/Archive");
        QVERIFY(Archiver::gvfsPathToSmbUri(localPath).isEmpty());
        QCOMPARE(Archiver::normalizeDestination(localPath), localPath);
        QCOMPARE(Archiver::isSmbDestination(localPath), false);
    }

    void userTessdataSyncDownloadAndRemove()
    {
        // Validation rejects unsafe or malformed OCR language codes.
        QVERIFY(Archiver::isValidOcrLangCode(QStringLiteral("eng")));
        QVERIFY(Archiver::isValidOcrLangCode(QStringLiteral("chi_sim")));
        QVERIFY(Archiver::isValidOcrLangCode(QStringLiteral("chi_tra")));
        QVERIFY(!Archiver::isValidOcrLangCode(QStringLiteral("../etc/passwd")));
        QVERIFY(!Archiver::isValidOcrLangCode(QStringLiteral("EN")));
        QVERIFY(!Archiver::isValidOcrLangCode(QStringLiteral("a")));
        QVERIFY(!Archiver::isValidOcrLangCode(QStringLiteral("eng+deu")));

        QTemporaryDir root;
        const QString sysDir = root.filePath(QStringLiteral("sys_tessdata"));
        const QString userDir = root.filePath(QStringLiteral("user_tessdata"));
        QVERIFY(QDir().mkpath(sysDir + QStringLiteral("/configs")));
        QVERIFY(QDir().mkpath(userDir));

        write(sysDir + QStringLiteral("/eng.traineddata"), QByteArray(70000, 'E'));
        write(sysDir + QStringLiteral("/osd.traineddata"), QByteArray(70000, 'O'));
        write(sysDir + QStringLiteral("/pdf.ttf"), "TTF");
        write(sysDir + QStringLiteral("/configs/pdf"), "cfg");

        // Pre-create a broken symlink and a real user file to verify both are handled safely.
        QFile::link(sysDir + QStringLiteral("/nonexistent.traineddata"),
                    userDir + QStringLiteral("/stale.traineddata"));
        write(userDir + QStringLiteral("/chi_sim.traineddata"), QByteArray(70000, 'U'));

        QVERIFY(Archiver::syncUserTessdataDir(userDir, sysDir));
        QVERIFY(!QFileInfo(userDir + QStringLiteral("/stale.traineddata")).isSymLink());
        QVERIFY(QFileInfo(userDir + QStringLiteral("/eng.traineddata")).isSymLink());
        QVERIFY(QFileInfo(userDir + QStringLiteral("/osd.traineddata")).isSymLink());
        QVERIFY(QFileInfo(userDir + QStringLiteral("/pdf.ttf")).isSymLink());
        QVERIFY(QFileInfo(userDir + QStringLiteral("/configs")).isSymLink());
        QVERIFY(!QFileInfo(userDir + QStringLiteral("/chi_sim.traineddata")).isSymLink());

        // User-installed list returns only real user traineddata files (not symlinks or osd).
        QCOMPARE(Archiver::userInstalledOcrLangs(userDir), QStringList{QStringLiteral("chi_sim")});

        // Undersized payload must be rejected without writing to userDir.
        const QString tooSmallSrc = root.filePath(QStringLiteral("tiny.traineddata"));
        write(tooSmallSrc, "TINY");
        QString err;
        QVERIFY(!Archiver::downloadOcrLanguage(QStringLiteral("jpn"), &err, userDir,
                                               QUrl::fromLocalFile(tooSmallSrc).toString()));
        QVERIFY(!err.isEmpty());
        QVERIFY(!QFileInfo::exists(userDir + QStringLiteral("/jpn.traineddata")));

        // Valid >= 64 KiB payload downloads atomically and appears in userInstalledOcrLangs.
        const QString validSrc = root.filePath(QStringLiteral("valid_jpn.traineddata"));
        write(validSrc, QByteArray(80 * 1024, 'J'));
        err.clear();
        QVERIFY2(Archiver::downloadOcrLanguage(QStringLiteral("jpn"), &err, userDir,
                                              QUrl::fromLocalFile(validSrc).toString()),
                 qPrintable(err));
        QCOMPARE(Archiver::userInstalledOcrLangs(userDir),
                 (QStringList{QStringLiteral("chi_sim"), QStringLiteral("jpn")}));

        // System symlinked language cannot be removed; user language removes cleanly.
        QVERIFY(!Archiver::removeOcrLanguage(QStringLiteral("eng"), &err, userDir, sysDir));
        QVERIFY(!err.isEmpty());

        err.clear();
        QVERIFY2(Archiver::removeOcrLanguage(QStringLiteral("jpn"), &err, userDir, sysDir), qPrintable(err));
        QCOMPARE(Archiver::userInstalledOcrLangs(userDir), QStringList{QStringLiteral("chi_sim")});
        QVERIFY(!QFileInfo::exists(userDir + QStringLiteral("/jpn.traineddata")));
    }

    void ocrLanguageDisplayFormatsReadableNames()
    {
        QTemporaryDir cfgDir;
        QTemporaryDir destDir;
        FakeFilePicker picker;
        Backend backend(cfgDir.path(), &picker);

        backend.saveSettings(destDir.path(), QString(), QStringLiteral("{date}_{title}_{party}"),
                             true, QStringLiteral("chi_sim+eng"), false,
                             QStringLiteral("auto"), QString(), QString(), QString(), false);
        QCOMPARE(backend.ocrLanguageDisplay(), QStringLiteral("简体中文 + English"));

        backend.saveSettings(destDir.path(), QString(), QStringLiteral("{date}_{title}_{party}"),
                             true, QStringLiteral("deu"), false,
                             QStringLiteral("auto"), QString(), QString(), QString(), false);
        QCOMPARE(backend.ocrLanguageDisplay(), QStringLiteral("Deutsch"));

        backend.saveSettings(destDir.path(), QString(), QStringLiteral("{date}_{title}_{party}"),
                             true, QString(), false,
                             QStringLiteral("auto"), QString(), QString(), QString(), false);
        QCOMPARE(backend.ocrLanguageDisplay(), QStringLiteral("English"));
    }

    void displayDestinationShortensHomePath()
    {
        const QString home = QDir::cleanPath(QDir::homePath());
        QCOMPARE(Archiver::displayDestination(home), QStringLiteral("~"));
        QCOMPARE(Archiver::displayDestination(home + QStringLiteral("/Documents/Archive")),
                 QStringLiteral("~/Documents/Archive"));
        QCOMPARE(Archiver::displayDestination(QStringLiteral("/srv/archive")),
                 QStringLiteral("/srv/archive"));
    }

    void cropRectNormalizationAndRotation()
    {
        QVERIFY(!PageEnhancer::hasCrop(QRectF()));
        QVERIFY(!PageEnhancer::hasCrop(QRectF(0.0, 0.0, 1.0, 1.0)));
        QVERIFY(!PageEnhancer::hasCrop(QRectF(0.001, 0.001, 0.998, 0.998)));
        QVERIFY(!PageEnhancer::hasCrop(QRectF(0.2, 0.2, 0.0, 0.5)));

        const QRectF clamped = PageEnhancer::normalizeCropRect(QRectF(-0.2, -0.1, 0.5, 0.5));
        QCOMPARE(clamped, QRectF(0.0, 0.0, 0.3, 0.4));

        const QRectF minSpan = PageEnhancer::normalizeCropRect(QRectF(0.99, 0.5, 0.005, 0.01));
        QVERIFY(PageEnhancer::hasCrop(minSpan));
        QVERIFY(minSpan.width() >= 0.0299);
        QVERIFY(minSpan.height() >= 0.0299);
        QVERIFY(minSpan.right() <= 1.0001);

        const QString encoded = PageEnhancer::formatCropQuery(QRectF(0.125, 0.25, 0.5, 0.375));
        QCOMPARE(encoded, QStringLiteral("0.1250,0.2500,0.5000,0.3750"));
        QCOMPARE(PageEnhancer::parseCropQuery(encoded), QRectF(0.125, 0.25, 0.5, 0.375));
        QVERIFY(PageEnhancer::parseCropQuery(QStringLiteral("none")).isNull());
        QVERIFY(PageEnhancer::parseCropQuery(QStringLiteral("bad")).isNull());

        const QRectF orig(0.1, 0.2, 0.5, 0.3);
        const QRectF cw = PageEnhancer::rotateCropRect(orig, 90);
        QVERIFY(std::abs(cw.x() - 0.5) < 0.001);
        QVERIFY(std::abs(cw.y() - 0.1) < 0.001);
        QVERIFY(std::abs(cw.width() - 0.3) < 0.001);
        QVERIFY(std::abs(cw.height() - 0.5) < 0.001);

        const QRectF roundTrip = PageEnhancer::rotateCropRect(cw, -90);
        QVERIFY(std::abs(roundTrip.x() - orig.x()) < 0.001);
        QVERIFY(std::abs(roundTrip.y() - orig.y()) < 0.001);
        QVERIFY(std::abs(roundTrip.width() - orig.width()) < 0.001);
        QVERIFY(std::abs(roundTrip.height() - orig.height()) < 0.001);

        const QRectF rot180 = PageEnhancer::rotateCropRect(orig, 180);
        QVERIFY(std::abs(rot180.x() - 0.4) < 0.001);
        QVERIFY(std::abs(rot180.y() - 0.5) < 0.001);
        QCOMPARE(rot180.width(), 0.5);
        QCOMPARE(rot180.height(), 0.3);
    }

    void autoCropDarkAndWhiteBedAndFullPageGuard()
    {
        // Case 1: Envelope placed in top-left corner on a dark scanner lid.
        {
            QImage img(850, 1100, QImage::Format_RGB32);
            img.fill(QColor(38, 38, 38));
            QPainter p(&img);
            p.fillRect(0, 0, 450, 220, QColor(255, 252, 248));
            p.setPen(QColor(30, 30, 30));
            p.fillRect(140, 80, 180, 12, QColor(25, 25, 25));
            p.fillRect(140, 105, 140, 12, QColor(25, 25, 25));
            p.end();

            const QRectF crop = PageEnhancer::detectAutoCropRect(img, 0, 0.0, 100);
            QVERIFY2(!crop.isNull(), "Expected dark-bed envelope crop");
            QVERIFY(crop.x() <= 0.02);
            QVERIFY(crop.y() <= 0.02);
            QVERIFY2(crop.width() >= 0.50 && crop.width() <= 0.60, qPrintable(QString::number(crop.width())));
            QVERIFY2(crop.height() >= 0.19 && crop.height() <= 0.28, qPrintable(QString::number(crop.height())));
        }

        // Case 2a: Manila envelope on a bright white flatbed lid.
        {
            QImage img(850, 1100, QImage::Format_RGB32);
            img.fill(QColor(252, 252, 252));
            QPainter p(&img);
            p.fillRect(40, 50, 420, 230, QColor(232, 212, 172));
            p.fillRect(160, 130, 180, 14, QColor(30, 30, 30));
            p.end();

            const QRectF crop = PageEnhancer::detectAutoCropRect(img, 0, 0.0, 100);
            QVERIFY2(!crop.isNull(), "Expected white-bed manila envelope crop");
            QVERIFY(crop.x() <= 0.06);
            QVERIFY(crop.y() <= 0.06);
            QVERIFY(crop.right() <= 0.65);
            QVERIFY(crop.bottom() <= 0.40);
        }

        // Case 2b: White envelope with faint seam shadow + address on white flatbed lid.
        {
            QImage img(850, 1100, QImage::Format_RGB32);
            img.fill(QColor(252, 252, 252));
            QPainter p(&img);
            p.setPen(QPen(QColor(208, 208, 208), 4));
            p.drawRect(0, 0, 420, 200);
            p.fillRect(120, 75, 190, 12, QColor(25, 25, 25));
            p.fillRect(120, 98, 160, 12, QColor(25, 25, 25));
            p.end();

            const QRectF crop = PageEnhancer::detectAutoCropRect(img, 0, 0.0, 100);
            QVERIFY2(!crop.isNull(), "Expected white-bed seamed envelope crop");
            QVERIFY(crop.width() < 0.70);
            QVERIFY(crop.height() < 0.35);
        }

        // Case 2c: Colored envelope flush top-left on white flatbed with 2mm gray bezel & right-margin dust.
        {
            QImage img(850, 1169, QImage::Format_RGB32);
            img.fill(QColor(254, 254, 254));
            QPainter p(&img);
            p.fillRect(0, 0, 850, 8, QColor(136, 136, 136));
            p.fillRect(842, 0, 8, 1169, QColor(136, 136, 136));
            p.fillRect(0, 0, 630, 430, QColor(130, 184, 108));
            p.fillRect(520, 40, 70, 80, Qt::white);
            p.fillRect(180, 180, 220, 16, QColor(30, 30, 30));
            p.fillRect(740, 200, 4, 4, QColor(220, 220, 220));
            p.fillRect(780, 320, 4, 4, QColor(210, 210, 210));
            p.end();

            const QRectF crop = PageEnhancer::detectAutoCropRect(img, 0, 0.0, 100);
            QVERIFY2(!crop.isNull(), "Expected tight crop on colored envelope with bezel/dust");
            QVERIFY2(crop.x() <= 0.005 && crop.y() <= 0.005,
                     qPrintable(QString("Top-left flush broken: %1,%2").arg(crop.x()).arg(crop.y())));
            QVERIFY2(crop.width() >= 0.73 && crop.width() <= 0.79,
                     qPrintable(QString("Width wrong: %1").arg(crop.width())));
            QVERIFY2(crop.height() >= 0.36 && crop.height() <= 0.41,
                     qPrintable(QString("Height wrong: %1").arg(crop.height())));
        }

        // Case 3: Standard full-page Letter document with 1-inch margins must NOT over-crop.
        {
            QImage img(850, 1100, QImage::Format_RGB32);
            img.fill(QColor(252, 252, 252));
            QPainter p(&img);
            for (int y = 100; y <= 980; y += 36)
                p.fillRect(100, y, 650, 12, QColor(28, 28, 28));
            p.end();

            const QRectF crop = PageEnhancer::detectAutoCropRect(img, 0, 0.0, 100);
            QVERIFY2(crop.isNull(), qPrintable(QStringLiteral("Full page unexpectedly cropped: %1").arg(PageEnhancer::formatCropQuery(crop))));
        }
    }

    void cropPipelineEnhancementPdfSizeAndUndo()
    {
        QTemporaryDir cfgDir;
        QTemporaryDir workDir;

        // 1. Yellowed envelope on a dark scanner lid: crop before whitening must produce crisp white background.
        QImage darkLidScan(1000, 1200, QImage::Format_RGB32);
        darkLidScan.fill(QColor(20, 20, 20));
        {
            QPainter p(&darkLidScan);
            p.fillRect(0, 0, 500, 300, QColor(222, 215, 197));
            p.fillRect(120, 110, 200, 24, QColor(30, 30, 30));
            p.end();
        }
        const QRectF crop(0.0, 0.0, 0.5, 0.25);
        const QImage processed = PageEnhancer::applyEnhancements(darkLidScan, 0, 0.0, QStringLiteral("document"), crop);
        QCOMPARE(processed.size(), QSize(500, 300));
        const QColor bgPx = processed.pixelColor(20, 20);
        QVERIFY2(bgPx.red() >= 245 && bgPx.green() >= 245 && bgPx.blue() >= 245,
                 qPrintable(QString("Cropped whitened bg too dark: %1,%2,%3").arg(bgPx.red()).arg(bgPx.green()).arg(bgPx.blue())));

        // 2. Landscape #10 Envelope crop produces exact landscape PDF MediaBox (9.5 x 4.125 in -> 684 x 297 pt).
        const QString envSourcePath = workDir.filePath(QStringLiteral("env_bed.png"));
        QImage bed200dpi(2200, 2400, QImage::Format_RGB32);
        bed200dpi.fill(Qt::white);
        bed200dpi.save(envSourcePath, "PNG");

        PageItem envItem;
        envItem.id = 42;
        envItem.imagePath = envSourcePath;
        envItem.dpi = 200;
        envItem.cropRect = QRectF(0.0, 0.0, 1900.0 / 2200.0, 825.0 / 2400.0);

        const QString envPdfPath = workDir.filePath(QStringLiteral("envelope.pdf"));
        QString err;
        QVERIFY2(Archiver::assemblePdf({envItem}, envPdfPath, &err), qPrintable(err));

        QFile pdfFile(envPdfPath);
        QVERIFY(pdfFile.open(QIODevice::ReadOnly));
        const QString pdfAscii = QString::fromLatin1(pdfFile.readAll());
        const QRegularExpression mbRe(QStringLiteral(R"(/MediaBox\s*\[\s*0\s+0\s+([0-9.]+)\s+([0-9.]+)\s*\])"));
        const QRegularExpressionMatch mbMatch = mbRe.match(pdfAscii);
        QVERIFY2(mbMatch.hasMatch(), "MediaBox not found in generated PDF");
        const double ptW = mbMatch.captured(1).toDouble();
        const double ptH = mbMatch.captured(2).toDouble();
        QVERIFY2(ptW > ptH && std::abs(ptW - 684.0) < 3.0 && std::abs(ptH - 297.0) < 3.0,
                 qPrintable(QString("Unexpected MediaBox: %1 x %2").arg(ptW).arg(ptH)));

        // 3. buildDocumentPdf must NOT bypass cropping when directSourcePdf is present.
        const QString sourcePdf = workDir.filePath(QStringLiteral("src_letter.pdf"));
        {
            QPdfWriter writer(sourcePdf);
            writer.setPageSize(QPageSize(QPageSize::Letter));
            QPainter sp(&writer);
            sp.drawText(100, 100, QStringLiteral("Source Letter PDF"));
            sp.end();
        }
        QString builtPdf;
        bool isOwnedTemp = false;
        QVERIFY2(Archiver::buildDocumentPdf({envItem}, sourcePdf, false, OcrOptions{}, {}, workDir.path(),
                                            QStringLiteral("cropped"), nullptr, &builtPdf, &isOwnedTemp, &err),
                 qPrintable(err));
        QVERIFY(builtPdf != sourcePdf);
        QVERIFY(isOwnedTemp);

        // 4. Backend workflow: dimensions, crop, rotate+crop, undo/redo, active-doc crop, cache keys, settings.
        FakeFilePicker picker;
        Backend backend(cfgDir.path(), &picker);

        const QString p1 = workDir.filePath(QStringLiteral("p1.png"));
        const QString p2 = workDir.filePath(QStringLiteral("p2.png"));
        const QString p3 = workDir.filePath(QStringLiteral("p3.png"));
        QImage letter200(1700, 2200, QImage::Format_RGB32);
        letter200.fill(QColor(35, 35, 35));
        {
            QPainter lp(&letter200);
            lp.fillRect(0, 0, 850, 440, Qt::white);
            lp.fillRect(160, 160, 400, 24, Qt::black);
            lp.end();
        }
        letter200.save(p1, "PNG");
        letter200.save(p2, "PNG");
        letter200.save(p3, "PNG");

        backend.addPageImagesForTesting({p1, p2, p3}, 200);
        backend.toggleSplitAtPage(2); // Doc 1 = pages 0..1, Doc 2 = page 2
        QCOMPARE(backend.documentCount(), 2);
        QCOMPARE(backend.activeDocPageCount(), 2);

        QVERIFY(std::abs(backend.selectedPageWidthMm() - 215.9) < 0.2);
        QVERIFY(std::abs(backend.selectedPageHeightMm() - 279.4) < 0.2);

        backend.setPageCropRect(0, 0.0, 0.0, 0.5, 0.25);
        QVERIFY(backend.selectedPageHasCrop());
        QCOMPARE(backend.selectedPageCropRect(), QRectF(0.0, 0.0, 0.5, 0.25));
        QVERIFY(backend.selectedPreviewUrl().contains(QStringLiteral("crop=0.0000,0.0000,0.5000,0.2500")));
        QVERIFY(backend.selectedUncroppedPreviewUrl().contains(QStringLiteral("crop=none")));

        backend.rotatePage(0, 90);
        const QRectF rotatedCrop = backend.selectedPageCropRect();
        QVERIFY(std::abs(rotatedCrop.x() - 0.75) < 0.001);
        QVERIFY(std::abs(rotatedCrop.width() - 0.25) < 0.001);
        QVERIFY(std::abs(rotatedCrop.height() - 0.5) < 0.001);

        backend.undo();
        QCOMPARE(backend.selectedPageRotation(), 0);
        QCOMPARE(backend.selectedPageCropRect(), QRectF(0.0, 0.0, 0.5, 0.25));

        backend.applyCropRectToActiveDoc(0.1, 0.1, 0.5, 0.4);
        QCOMPARE(backend.pagesModel().at(0).toMap().value(QStringLiteral("hasCrop")).toBool(), true);
        QCOMPARE(backend.pagesModel().at(1).toMap().value(QStringLiteral("hasCrop")).toBool(), true);
        QCOMPARE(backend.pagesModel().at(2).toMap().value(QStringLiteral("hasCrop")).toBool(), false);

        backend.applyCropRectToAll(0.1, 0.2, 0.6, 0.3);
        QCOMPARE(backend.pagesModel().at(2).toMap().value(QStringLiteral("hasCrop")).toBool(), true);

        backend.resetPageCrop(0);
        QVERIFY(!backend.selectedPageHasCrop());
        backend.undo();
        QCOMPARE(backend.selectedPageCropRect(), QRectF(0.1, 0.2, 0.6, 0.3));
        backend.redo();
        QVERIFY(!backend.selectedPageHasCrop());

        // Async autoCropPage & autoCropAllPages
        backend.autoCropPage(0);
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 5000);
        QVERIFY(backend.selectedPageHasCrop());
        QVERIFY(backend.selectedPageCropRect().width() < 0.60);

        backend.resetPageCrop(0);
        backend.resetPageCrop(1);
        backend.resetPageCrop(2);
        backend.autoCropAllPages();
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 5000);
        QCOMPARE(backend.pagesModel().at(0).toMap().value(QStringLiteral("hasCrop")).toBool(), true);
        QCOMPARE(backend.pagesModel().at(1).toMap().value(QStringLiteral("hasCrop")).toBool(), true);
        QCOMPARE(backend.pagesModel().at(2).toMap().value(QStringLiteral("hasCrop")).toBool(), true);

        // Cache key invalidation
        PageItem uncropped{7, p1, 0, 200, false, 0.0, QStringLiteral("none"), {}, {}};
        PageItem cropped = uncropped;
        cropped.cropRect = QRectF(0.1, 0.1, 0.5, 0.5);
        OcrOptions opts;
        opts.language = QStringLiteral("eng");
        QVERIFY(Backend::preOcrCacheKey(uncropped, opts) != Backend::preOcrCacheKey(cropped, opts));
        QVERIFY(AiNamer::pageOcrCacheKey(uncropped, QStringLiteral("eng")) !=
                AiNamer::pageOcrCacheKey(cropped, QStringLiteral("eng")));

        // Settings persistence for autoCrop & cropUnit
        backend.setCropUnit(QStringLiteral("in"));
        QVariantMap settingsMap;
        settingsMap.insert(QStringLiteral("archiveDestination"), workDir.path());
        settingsMap.insert(QStringLiteral("autoCrop"), true);
        backend.saveAllSettings(settingsMap);
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 5000);

        Backend reloaded(cfgDir.path(), &picker);
        QCOMPARE(reloaded.autoCrop(), true);
        QCOMPARE(reloaded.cropUnit(), QStringLiteral("in"));
    }

    void tiltedEnvelopeAutoStraightenAndZeroBorderCrop()
    {
        // 1. Tilted +2.2 deg green envelope on bright white flatbed -> straightens and crops with 0 white wedges.
        QImage greenScan(1000, 1300, QImage::Format_RGB32);
        greenScan.fill(QColor(253, 253, 253));
        {
            QPainter p(&greenScan);
            p.setRenderHint(QPainter::Antialiasing, true);
            p.translate(440, 320);
            p.rotate(2.2);
            p.fillRect(-310, -180, 620, 360, QColor(130, 184, 108));
            p.fillRect(210, -155, 70, 85, Qt::white);
            p.fillRect(-140, -10, 260, 18, QColor(32, 32, 32));
            p.fillRect(-140, 22, 210, 18, QColor(32, 32, 32));
            p.end();
        }

        const double greenCorr = PageEnhancer::detectPaperEdgeSkewAngle(greenScan, 0, 120);
        QVERIFY2(std::abs(greenCorr - (-2.2)) <= 0.5,
                 qPrintable(QString("Expected near -2.2 deg, got %1").arg(greenCorr)));

        const QRectF greenCrop = PageEnhancer::detectAutoCropRect(greenScan, 0, greenCorr, 120);
        QVERIFY2(!greenCrop.isNull(), "Expected crop rect for tilted green envelope");

        const QImage greenOut =
            PageEnhancer::applyEnhancements(greenScan, 0, greenCorr, QStringLiteral("none"), greenCrop);
        QVERIFY(greenOut.width() > 500 && greenOut.height() > 280);
        int greenPixels = 0;
        const int totalGreenSampled = (greenOut.width() / 2) * (greenOut.height() / 2);
        for (int y = 0; y < greenOut.height() - 1; y += 2) {
            for (int x = 0; x < greenOut.width() - 1; x += 2) {
                const QColor c = greenOut.pixelColor(x, y);
                if (c.green() > c.red() + 20 && c.green() > c.blue() + 20)
                    ++greenPixels;
            }
        }
        const double greenCoverage = static_cast<double>(greenPixels) / qMax(1, totalGreenSampled);
        QVERIFY2(greenCoverage >= 0.93,
                 qPrintable(QString("White borders left in cropped envelope (green coverage=%1)").arg(greenCoverage)));

        // Corners inset by 2px must be inside the green envelope (no white corner wedges).
        for (const QPoint &pt : {QPoint(2, 2), QPoint(greenOut.width() - 3, 2),
                                 QPoint(2, greenOut.height() - 3),
                                 QPoint(greenOut.width() - 3, greenOut.height() - 3)}) {
            const QColor c = greenOut.pixelColor(pt);
            QVERIFY2(c.green() > c.red() + 15,
                     qPrintable(QString("White corner residue at (%1,%2): rgb=%3,%4,%5")
                                    .arg(pt.x()).arg(pt.y()).arg(c.red()).arg(c.green()).arg(c.blue())));
        }

        // 2. Tilted -1.8 deg white envelope on dark flatbed -> straightens +1.8 deg and crops cleanly.
        QImage darkScan(1000, 1300, QImage::Format_RGB32);
        darkScan.fill(QColor(34, 34, 38));
        {
            QPainter p(&darkScan);
            p.setRenderHint(QPainter::Antialiasing, true);
            p.translate(480, 420);
            p.rotate(-1.8);
            p.fillRect(-300, -170, 600, 340, QColor(252, 251, 248));
            p.fillRect(-120, -10, 220, 16, QColor(30, 30, 30));
            p.end();
        }
        const double darkCorr = PageEnhancer::detectPaperEdgeSkewAngle(darkScan, 0, 120);
        QVERIFY2(std::abs(darkCorr - 1.8) <= 0.5,
                 qPrintable(QString("Expected near +1.8 deg, got %1").arg(darkCorr)));
        const QRectF darkCrop = PageEnhancer::detectAutoCropRect(darkScan, 0, darkCorr, 120);
        QVERIFY(!darkCrop.isNull());
        const QImage darkOut =
            PageEnhancer::applyEnhancements(darkScan, 0, darkCorr, QStringLiteral("none"), darkCrop);
        for (const QPoint &pt : {QPoint(3, 3), QPoint(darkOut.width() - 4, 3),
                                 QPoint(3, darkOut.height() - 4),
                                 QPoint(darkOut.width() - 4, darkOut.height() - 4)}) {
            const QColor c = darkOut.pixelColor(pt);
            QVERIFY2(c.red() >= 210 && c.green() >= 210 && c.blue() >= 210,
                     qPrintable(QString("Dark corner residue at (%1,%2): rgb=%3,%4,%5")
                                    .arg(pt.x()).arg(pt.y()).arg(c.red()).arg(c.green()).arg(c.blue())));
        }

        // 3. Backend::autoCropPage atomically applies crop + straighten angle and reverts both on single undo.
        QTemporaryDir cfgDir;
        QTemporaryDir imgDir;
        FakeFilePicker picker;
        Backend backend(cfgDir.path(), &picker);
        const QString envPath = imgDir.filePath(QStringLiteral("tilted_env.png"));
        QVERIFY(greenScan.save(envPath, "PNG"));
        backend.addPageImagesForTesting({envPath}, 120);
        backend.autoCropPage(0);
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 5000);
        QVERIFY(backend.selectedPageHasCrop());
        QVERIFY2(std::abs(backend.selectedPageFineAngle() - (-2.2)) <= 0.5,
                 qPrintable(QString::number(backend.selectedPageFineAngle())));

        QVERIFY(backend.canUndo());
        backend.undo();
        QVERIFY(!backend.selectedPageHasCrop());
        QCOMPARE(backend.selectedPageFineAngle(), 0.0);
    }

    void standardSizePresetsAndHardwareDuplexParsing()
    {
        const QList<CropSizePreset> presets = PageEnhancer::standardCropPresets();
        QCOMPARE(presets.size(), 41);

        const CropSizePreset id1 = PageEnhancer::findCropPreset(QStringLiteral("id1"));
        QCOMPARE(id1.category, QStringLiteral("cards"));
        QCOMPARE(id1.widthMm, 85.6);
        QCOMPARE(id1.heightMm, 54.0);
        QCOMPARE(id1.standard, QStringLiteral("ISO/IEC 7810 ID-1"));

        const CropSizePreset bizIso = PageEnhancer::findCropPreset(QStringLiteral("biz_iso"));
        QCOMPARE(bizIso.category, QStringLiteral("cards"));
        QCOMPARE(bizIso.standard, QStringLiteral("EU 85×55 mm"));

        const CropSizePreset passport = PageEnhancer::findCropPreset(QStringLiteral("passport_page"));
        QCOMPARE(passport.category, QStringLiteral("passports"));
        QCOMPARE(passport.widthMm, 125.0);
        QCOMPARE(passport.heightMm, 88.0);

        const CropSizePreset dl = PageEnhancer::findCropPreset(QStringLiteral("dl"));
        QCOMPARE(dl.widthMm, 220.0);
        QCOMPARE(dl.heightMm, 110.0);

        int envelopeCount = 0;
        for (const CropSizePreset &p : presets) {
            if (p.category == QStringLiteral("envelopes"))
                ++envelopeCount;
        }
        QCOMPARE(envelopeCount, 15);
        QCOMPARE(PageEnhancer::findCropPreset(QStringLiteral("env9")).widthMm, 225.4);
        QCOMPARE(PageEnhancer::findCropPreset(QStringLiteral("env6_75")).widthMm, 165.1);
        QCOMPARE(PageEnhancer::findCropPreset(QStringLiteral("monarch")).key, QStringLiteral("env_monarch"));
        QCOMPARE(PageEnhancer::findCropPreset(QStringLiteral("6x9")).key, QStringLiteral("env_6x9"));
        QCOMPARE(PageEnhancer::findCropPreset(QStringLiteral("9x12")).key, QStringLiteral("env_9x12"));
        QCOMPARE(PageEnhancer::findCropPreset(QStringLiteral("c4")).widthMm, 324.0);
        QCOMPARE(PageEnhancer::findCropPreset(QStringLiteral("c6-c5")).key, QStringLiteral("c65"));
        QCOMPARE(PageEnhancer::findCropPreset(QStringLiteral("b6_env")).key, QStringLiteral("b6_env"));
        QCOMPARE(PageEnhancer::findCropPreset(QStringLiteral("env_b6")).key, QStringLiteral("b6_env"));
        QCOMPARE(PageEnhancer::findCropPreset(QStringLiteral("chou3")).key, QStringLiteral("env_chou3"));

        const CropSizePreset b6Env = PageEnhancer::findCropPreset(QStringLiteral("b6_env"));
        QCOMPARE(b6Env.category, QStringLiteral("envelopes"));
        QCOMPARE(b6Env.widthMm, 176.0);
        QCOMPARE(b6Env.heightMm, 125.0);

        const CropSizePreset letter = PageEnhancer::findCropPreset(QStringLiteral("letter"));
        QCOMPARE(letter.category, QStringLiteral("paper"));
        QCOMPARE(letter.widthMm, 215.9);
        QCOMPARE(letter.heightMm, 279.4);
        QCOMPARE(PageEnhancer::findCropPreset(QStringLiteral("us-letter")).key, QStringLiteral("letter"));
        QCOMPARE(PageEnhancer::findCropPreset(QStringLiteral("us_letter")).key, QStringLiteral("letter"));

        const CropSizePreset a4 = PageEnhancer::findCropPreset(QStringLiteral("a4"));
        QCOMPARE(a4.widthMm, 210.0);
        QCOMPARE(a4.heightMm, 297.0);

        const CropSizePreset a3 = PageEnhancer::findCropPreset(QStringLiteral("a3"));
        QCOMPARE(a3.category, QStringLiteral("paper"));
        QCOMPARE(a3.widthMm, 297.0);
        QCOMPARE(a3.heightMm, 420.0);

        const CropSizePreset b4 = PageEnhancer::findCropPreset(QStringLiteral("b4"));
        QCOMPARE(b4.category, QStringLiteral("paper"));
        QCOMPARE(b4.widthMm, 250.0);
        QCOMPARE(b4.heightMm, 353.0);

        const CropSizePreset b6 = PageEnhancer::findCropPreset(QStringLiteral("b6"));
        QCOMPARE(b6.category, QStringLiteral("paper"));
        QCOMPARE(b6.widthMm, 125.0);
        QCOMPARE(b6.heightMm, 176.0);

        const CropSizePreset legal = PageEnhancer::findCropPreset(QStringLiteral("legal"));
        QCOMPARE(legal.widthMm, 215.9);
        QCOMPARE(legal.heightMm, 355.6);
        QCOMPARE(PageEnhancer::findCropPreset(QStringLiteral("us-legal")).key, QStringLiteral("legal"));

        QCOMPARE(PageEnhancer::findCropPreset(QStringLiteral("check")).key, QStringLiteral("check_personal"));
        QVERIFY(PageEnhancer::findCropPreset(QStringLiteral("unknown_key")).key.isEmpty());

        // File manager reveal URI building (single local w/ spaces & Unicode, directory fallback, SMB, multi-folder batch)
        QTemporaryDir revealDir;
        const QString folderA = revealDir.filePath(QStringLiteral("Folder A"));
        const QString folderB = revealDir.filePath(QStringLiteral("Folder B"));
        QDir().mkpath(folderA);
        QDir().mkpath(folderB);
        const QString fileSpaced = QDir(folderA).filePath(QStringLiteral("2026-12-01_发票 & Receipt.pdf"));
        write(fileSpaced, "%PDF-1.4\n");
        const QString fileB1 = QDir(folderB).filePath(QStringLiteral("One.pdf"));
        const QString fileB2 = QDir(folderB).filePath(QStringLiteral("Two.pdf"));
        write(fileB1, "%PDF-1.4\n");
        write(fileB2, "%PDF-1.4\n");

        QString fallbackDir;
        const QStringList singleUris = Archiver::fileManagerRevealUris({fileSpaced}, &fallbackDir);
        QCOMPARE(QDir::cleanPath(fallbackDir), QDir::cleanPath(folderA));
        QCOMPARE(singleUris, QStringList{QUrl::fromLocalFile(QFileInfo(fileSpaced).absoluteFilePath()).toString()});

        const QStringList dirOnlyUris = Archiver::fileManagerRevealUris({folderA}, &fallbackDir);
        QCOMPARE(QDir::cleanPath(fallbackDir), QDir::cleanPath(folderA));
        QVERIFY(dirOnlyUris.isEmpty());

        const QString smbFile = QStringLiteral("smb://files.local/Scans/Invoices/My Receipt.pdf");
        const QStringList smbUris = Archiver::fileManagerRevealUris({smbFile}, &fallbackDir);
        QCOMPARE(fallbackDir, QStringLiteral("smb://files.local/Scans/Invoices"));
        QCOMPARE(smbUris, QStringList{QStringLiteral("smb://files.local/Scans/Invoices/My%20Receipt.pdf")});

        const QStringList batchUris = Archiver::fileManagerRevealUris({fileSpaced, fileB1, fileB2, fileB1}, &fallbackDir);
        QCOMPARE(QDir::cleanPath(fallbackDir), QDir::cleanPath(folderB));
        QCOMPARE(batchUris.size(), 2);
        QVERIFY(batchUris.contains(QUrl::fromLocalFile(QFileInfo(fileB1).absoluteFilePath()).toString()));
        QVERIFY(batchUris.contains(QUrl::fromLocalFile(QFileInfo(fileB2).absoluteFilePath()).toString()));

        QTemporaryDir cfgDir;
        FakeFilePicker picker;
        Backend backend(cfgDir.path(), &picker);
        QCOMPARE(backend.cropSizePresets().size(), presets.size());

        const QString duplexHelp = QStringLiteral(
            "All options specific to device `mock:dev':\n"
            "  Scan mode:\n"
            "    --mode Color|Gray [Color]\n"
            "    --resolution 150|300|600dpi [300]\n"
            "    --source Flatbed|ADF Front|ADF Duplex [Flatbed]\n");
        const ScannerOptions dupOpts = Scanner::parseDeviceOptions(duplexHelp);
        QVERIFY(dupOpts.hasFlatbed);
        QVERIFY(dupOpts.hasAdf);
        QVERIFY(dupOpts.hasHardwareDuplex);
        QCOMPARE(dupOpts.adfOption, QStringLiteral("ADF Front"));
        QCOMPARE(dupOpts.adfDuplexOption, QStringLiteral("ADF Duplex"));

        const QString simplexHelp = QStringLiteral(
            "  Scan mode:\n"
            "    --source Flatbed|ADF [Flatbed]\n");
        const ScannerOptions simOpts = Scanner::parseDeviceOptions(simplexHelp);
        QVERIFY(simOpts.hasAdf);
        QVERIFY(!simOpts.hasHardwareDuplex);
        QVERIFY(simOpts.adfDuplexOption.isEmpty());
    }

    void redactionPixelBurningCropRotationAndCache()
    {
        QTemporaryDir cfgDir;
        QTemporaryDir imgDir;

        // 1. Redactions burn pure black AFTER whitening and map accurately inside crop.
        QImage sheet(1000, 1200, QImage::Format_RGB32);
        sheet.fill(QColor(232, 226, 210));
        {
            QPainter p(&sheet);
            p.fillRect(100, 100, 800, 1000, QColor(240, 236, 225));
            p.fillRect(300, 400, 220, 40, QColor(25, 25, 25)); // sensitive line at x=0.3..0.52, y=0.333..0.366
            p.end();
        }
        const QRectF redactRect(0.28, 0.32, 0.26, 0.06);
        const QRectF cropRect(0.20, 0.20, 0.50, 0.50); // x: 200..700 (500w), y: 240..840 (600h)

        const QImage rendered = PageEnhancer::applyEnhancements(
            sheet, 0, 0.0, QStringLiteral("document"), cropRect, {redactRect});
        QCOMPARE(rendered.size(), QSize(500, 600));

        // Center of redaction inside cropped image: (0.41*1000 - 200, 0.35*1200 - 240) = (210, 180)
        const QColor redactedPx = rendered.pixelColor(210, 180);
        QCOMPARE(redactedPx.red(), 0);
        QCOMPARE(redactedPx.green(), 0);
        QCOMPARE(redactedPx.blue(), 0);

        // Background outside redaction must be whitened.
        const QColor paperPx = rendered.pixelColor(20, 20);
        QVERIFY(paperPx.red() >= 245 && paperPx.green() >= 245 && paperPx.blue() >= 245);

        // 2. Rotation transforms redactions identically to crop boxes.
        const QList<QRectF> rot90 = PageEnhancer::rotateRedactions({QRectF(0.1, 0.2, 0.3, 0.1)}, 90);
        QCOMPARE(rot90.size(), 1);
        QVERIFY(std::abs(rot90.first().x() - 0.7) < 0.001);
        QVERIFY(std::abs(rot90.first().y() - 0.1) < 0.001);
        QVERIFY(std::abs(rot90.first().width() - 0.1) < 0.001);
        QVERIFY(std::abs(rot90.first().height() - 0.3) < 0.001);

        // 3. Pre-OCR & preview OCR cache keys invalidate when redactions change.
        const QString imgPath = imgDir.filePath(QStringLiteral("red.png"));
        QVERIFY(sheet.save(imgPath, "PNG"));
        PageItem pClean{5, imgPath, 0, 300, false, 0.0, QStringLiteral("document"), {}, {}};
        PageItem pRed = pClean;
        pRed.redactions = {redactRect};
        OcrOptions ocrOpts;
        ocrOpts.language = QStringLiteral("eng");
        QVERIFY(Archiver::preOcrCacheKey(pClean, ocrOpts) != Archiver::preOcrCacheKey(pRed, ocrOpts));
        QVERIFY(AiNamer::pageOcrCacheKey(pClean, QStringLiteral("eng")) !=
                AiNamer::pageOcrCacheKey(pRed, QStringLiteral("eng")));

        // 4. buildDocumentPdf must NOT bypass rasterization when redactions exist on imported PDF.
        const QString directPdf = imgDir.filePath(QStringLiteral("direct.pdf"));
        {
            QPdfWriter w(directPdf);
            w.setPageSize(QPageSize(QPageSize::Letter));
            QPainter sp(&w);
            sp.drawText(100, 100, QStringLiteral("Top Secret 123-45-6789"));
            sp.end();
        }
        QString builtPdf;
        bool isTemp = false;
        QString err;
        QVERIFY2(Archiver::buildDocumentPdf({pRed}, directPdf, false, OcrOptions{}, {},
                                            imgDir.path(), QStringLiteral("red"), nullptr,
                                            &builtPdf, &isTemp, &err),
                 qPrintable(err));
        QVERIFY(builtPdf != directPdf);
        QVERIFY(isTemp);

        // 5. Backend redaction workflow + Undo/Redo.
        FakeFilePicker picker;
        Backend backend(cfgDir.path(), &picker);
        backend.addPageImagesForTesting({imgPath}, 300);
        backend.addPageRedaction(0, 0.28, 0.32, 0.26, 0.06);
        QVERIFY(backend.selectedPageHasRedactions());
        QCOMPARE(backend.selectedPageRedactions().size(), 1);
        QVERIFY(backend.selectedPreviewUrl().contains(QStringLiteral("redact=0.2800,0.3200,0.2600,0.0600")));
        QVERIFY(backend.selectedUnredactedPreviewUrl().contains(QStringLiteral("redact=none")));

        backend.undo();
        QVERIFY(!backend.selectedPageHasRedactions());
        backend.redo();
        QCOMPARE(backend.selectedPageRedactions().size(), 1);
        backend.clearPageRedactions(0);
        QVERIFY(!backend.selectedPageHasRedactions());
    }

    void twoUpIdCardMergeAndUndo()
    {
        QImage front(1011, 638, QImage::Format_RGB32); // 85.6 x 54 mm @ 300 DPI
        front.fill(QColor(210, 230, 245));
        QImage back(1011, 638, QImage::Format_RGB32);
        back.fill(QColor(235, 225, 200));

        const QImage a4Merged = PageEnhancer::mergePagesTwoUp(front, 300, back, 300, 300, false);
        QCOMPARE(a4Merged.width(), static_cast<int>(std::lround(210.0 * 300.0 / 25.4)));
        QCOMPARE(a4Merged.height(), static_cast<int>(std::lround(297.0 * 300.0 / 25.4)));
        QCOMPARE(a4Merged.pixelColor(a4Merged.width() / 2, a4Merged.height() / 2), QColor(Qt::white));
        const QColor topMid = a4Merged.pixelColor(a4Merged.width() / 2, a4Merged.height() / 4);
        const QColor botMid = a4Merged.pixelColor(a4Merged.width() / 2, (a4Merged.height() * 3) / 4);
        QVERIFY(topMid.blue() > topMid.red() + 15);
        QVERIFY(botMid.red() > botMid.blue() + 15);

        const QImage letterMerged = PageEnhancer::mergePagesTwoUp(front, 300, back, 300, 200, true);
        QCOMPARE(letterMerged.width(), static_cast<int>(std::lround(215.9 * 200.0 / 25.4)));
        QCOMPARE(letterMerged.height(), static_cast<int>(std::lround(279.4 * 200.0 / 25.4)));

        QTemporaryDir cfgDir;
        QTemporaryDir imgDir;
        FakeFilePicker picker;
        Backend backend(cfgDir.path(), &picker);
        const QString fPath = imgDir.filePath(QStringLiteral("id_front.png"));
        const QString bPath = imgDir.filePath(QStringLiteral("id_back.png"));
        const QString ePath = imgDir.filePath(QStringLiteral("extra.png"));
        QVERIFY(front.save(fPath, "PNG"));
        QVERIFY(back.save(bPath, "PNG"));
        QVERIFY(back.save(ePath, "PNG"));

        backend.addPageImagesForTesting({fPath, bPath, ePath}, 300);
        QVERIFY(backend.canMergeTwoUp());
        backend.selectPage(0);
        backend.mergeSelectedWithAdjacentTwoUp();
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 5000);
        QCOMPARE(backend.pageCount(), 2);

        backend.undo();
        QCOMPARE(backend.pageCount(), 3);
    }

    void multiItemFlatbedSplitWhiteAndDarkBed()
    {
        // 1. White flatbed with 3 cards in two visual rows (top-left, top-right, bottom-left)
        QImage whiteBed(1200, 1680, QImage::Format_RGB32); // ~A4 @ ~145 DPI
        whiteBed.fill(QColor(253, 253, 253));
        {
            QPainter p(&whiteBed);
            p.fillRect(100, 110, 420, 280, QColor(175, 212, 180)); // top-left
            p.fillRect(670, 130, 420, 280, QColor(185, 198, 224)); // top-right
            p.fillRect(140, 760, 440, 300, QColor(225, 200, 175)); // bottom-left
            p.fillRect(1020, 1520, 10, 10, QColor(120, 120, 120));  // tiny speck must be ignored
            p.end();
        }
        const QList<MultiItemDetection> whiteItems = PageEnhancer::detectMultiItemCropRects(whiteBed, 0, 145);
        QCOMPARE(whiteItems.size(), 3);
        QVERIFY(whiteItems.at(0).cropRect.left() < whiteItems.at(1).cropRect.left());
        QVERIFY(whiteItems.at(0).cropRect.top() < 0.30);
        QVERIFY(whiteItems.at(1).cropRect.top() < 0.30);
        QVERIFY(whiteItems.at(2).cropRect.top() > 0.40);

        // 2. Dark scanner lid with 2 bright cards
        QImage darkBed(1200, 1680, QImage::Format_RGB32);
        darkBed.fill(QColor(28, 28, 32));
        {
            QPainter p(&darkBed);
            p.fillRect(130, 140, 450, 290, QColor(248, 246, 240));
            p.fillRect(130, 820, 450, 290, QColor(246, 248, 250));
            p.end();
        }
        const QList<MultiItemDetection> darkItems = PageEnhancer::detectMultiItemCropRects(darkBed, 0, 145);
        QCOMPARE(darkItems.size(), 2);
        QVERIFY(darkItems.at(0).cropRect.top() < darkItems.at(1).cropRect.top());

        // 3. Single item returns empty (< 2)
        QImage singleItem(1200, 1680, QImage::Format_RGB32);
        singleItem.fill(QColor(252, 252, 252));
        {
            QPainter p(&singleItem);
            p.fillRect(180, 200, 500, 320, QColor(160, 200, 170));
            p.end();
        }
        QVERIFY(PageEnhancer::detectMultiItemCropRects(singleItem, 0, 145).isEmpty());

        // 4. Backend async split + Undo
        QTemporaryDir cfgDir;
        QTemporaryDir imgDir;
        FakeFilePicker picker;
        Backend backend(cfgDir.path(), &picker);
        const QString multiPath = imgDir.filePath(QStringLiteral("multi.png"));
        QVERIFY(whiteBed.save(multiPath, "PNG"));
        backend.addPageImagesForTesting({multiPath}, 145);
        backend.setSubject(QStringLiteral("Receipts"));

        backend.splitMultiItemsOnPage(0);
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 5000);
        QCOMPARE(backend.pageCount(), 3);
        QCOMPARE(backend.subject(), QStringLiteral("Receipts"));
        QVERIFY(backend.pagesModel().at(0).toMap().value(QStringLiteral("hasCrop")).toBool());
        QVERIFY(backend.pagesModel().at(1).toMap().value(QStringLiteral("hasCrop")).toBool());
        QVERIFY(backend.pagesModel().at(2).toMap().value(QStringLiteral("hasCrop")).toBool());

        backend.undo();
        QCOMPARE(backend.pageCount(), 1);
        QCOMPARE(backend.subject(), QStringLiteral("Receipts"));
    }

    void pdfMetadataAndAes256Encryption()
    {
        if (Archiver::findExecutable(QStringLiteral("qpdf")).isEmpty())
            QSKIP("qpdf is not installed in this environment.");

        QTemporaryDir dir;
        const QString imgPath = createSampleImage(dir.filePath(QStringLiteral("doc.png")), QStringLiteral("Statement 2026"));
        PageItem page{1, imgPath, 0, 150, false, 0.0, {}, {}, {}};

        PdfMetadata meta;
        meta.title = QStringLiteral("Monthly Statement 中文");
        meta.author = QStringLiteral("Northwind Bank");
        meta.subject = QStringLiteral("Monthly Statement 中文");
        meta.creationDate = QStringLiteral("2026-11-28");

        QString builtPdf;
        bool isTemp = false;
        QString err;
        QVERIFY2(Archiver::buildDocumentPdf({page}, {}, false, OcrOptions{}, {},
                                            dir.path(), QStringLiteral("meta_test"), nullptr,
                                            &builtPdf, &isTemp, &err, meta, QString()),
                 qPrintable(err));

        if (!Archiver::findExecutable(QStringLiteral("pdfinfo")).isEmpty()) {
            QProcess pi;
            pi.start(QStringLiteral("pdfinfo"), {builtPdf});
            QVERIFY(pi.waitForFinished(5000));
            QCOMPARE(pi.exitCode(), 0);
            const QString infoOut = QString::fromUtf8(pi.readAllStandardOutput());
            QVERIFY2(infoOut.contains(QStringLiteral("Monthly Statement")), qPrintable(infoOut));
            QVERIFY2(infoOut.contains(QStringLiteral("Northwind Bank")), qPrintable(infoOut));
            QVERIFY2(infoOut.contains(QStringLiteral("Papertray")), qPrintable(infoOut));
            QVERIFY2(infoOut.contains(QStringLiteral("2026")), qPrintable(infoOut));
        }

        // Encrypt PDF with AES-256 and verify qpdf password enforcement
        QString encPdf;
        bool encTemp = false;
        QVERIFY2(Archiver::buildDocumentPdf({page}, {}, false, OcrOptions{}, {},
                                            dir.path(), QStringLiteral("enc_test"), nullptr,
                                            &encPdf, &encTemp, &err, meta, QStringLiteral("S3cret#2026")),
                 qPrintable(err));

        QProcess qEnc;
        qEnc.start(QStringLiteral("qpdf"), {QStringLiteral("--show-encryption"), QStringLiteral("--password=S3cret#2026"), encPdf});
        QVERIFY(qEnc.waitForFinished(5000));
        const QString qEncOut = QString::fromUtf8(qEnc.readAllStandardOutput() + qEnc.readAllStandardError());
        QVERIFY2(qEnc.exitCode() == 0 || qEnc.exitCode() == 3, qPrintable(qEncOut));
        QVERIFY2(qEncOut.contains(QStringLiteral("AESv3")) && qEncOut.contains(QStringLiteral("R = 6")),
                 qPrintable(qEncOut));

        const QString decGoodPdf = dir.filePath(QStringLiteral("dec_good.pdf"));
        const QString decBadPdf = dir.filePath(QStringLiteral("dec_bad.pdf"));

        QProcess qGood;
        qGood.start(QStringLiteral("qpdf"),
                    {QStringLiteral("--decrypt"), QStringLiteral("--password=S3cret#2026"), encPdf, decGoodPdf});
        QVERIFY(qGood.waitForFinished(5000));
        QVERIFY2(qGood.exitCode() == 0 || qGood.exitCode() == 3, qPrintable(QString::fromUtf8(qGood.readAllStandardError())));
        QVERIFY(QFileInfo(decGoodPdf).size() > 500);

        QProcess qBad;
        qBad.start(QStringLiteral("qpdf"),
                   {QStringLiteral("--decrypt"), QStringLiteral("--password=wrong"), encPdf, decBadPdf});
        QVERIFY(qBad.waitForFinished(5000));
        QVERIFY(qBad.exitCode() != 0);

        // Encrypt via stdin pipe with leading dashes, spaces, and Unicode characters
        const QString trickyPw = QStringLiteral("--leading dash 中文!#");
        QString trickyPdf;
        bool trickyTemp = false;
        QVERIFY2(Archiver::buildDocumentPdf({page}, {}, false, OcrOptions{}, {},
                                            dir.path(), QStringLiteral("tricky_enc"), nullptr,
                                            &trickyPdf, &trickyTemp, &err, meta, trickyPw),
                 qPrintable(err));
        QProcess qTrickyShow;
        qTrickyShow.start(QStringLiteral("qpdf"),
                          {QStringLiteral("--show-encryption"), QStringLiteral("--password=") + trickyPw, trickyPdf});
        QVERIFY(qTrickyShow.waitForFinished(5000));
        const QString trickyOut = QString::fromUtf8(qTrickyShow.readAllStandardOutput() + qTrickyShow.readAllStandardError());
        QVERIFY2(qTrickyShow.exitCode() == 0 || qTrickyShow.exitCode() == 3, qPrintable(trickyOut));
        QVERIFY2(trickyOut.contains(QStringLiteral("AESv3")) && trickyOut.contains(QStringLiteral("R = 6")),
                 qPrintable(trickyOut));

        const QString trickyDecPdf = dir.filePath(QStringLiteral("tricky_dec.pdf"));
        QProcess qTrickyDec;
        qTrickyDec.start(QStringLiteral("qpdf"),
                         {QStringLiteral("--decrypt"), QStringLiteral("--password=") + trickyPw, trickyPdf, trickyDecPdf});
        QVERIFY(qTrickyDec.waitForFinished(5000));
        QVERIFY2(qTrickyDec.exitCode() == 0 || qTrickyDec.exitCode() == 3,
                 qPrintable(QString::fromUtf8(qTrickyDec.readAllStandardError())));
        QVERIFY(QFileInfo(trickyDecPdf).size() > 500);

        QProcess qTrickyBad;
        qTrickyBad.start(QStringLiteral("qpdf"),
                         {QStringLiteral("--decrypt"), QStringLiteral("--password=wrong"), trickyPdf,
                          dir.filePath(QStringLiteral("tricky_bad.pdf"))});
        QVERIFY(qTrickyBad.waitForFinished(5000));
        QVERIFY(qTrickyBad.exitCode() != 0);

        // Backend guard: enabled encryption with empty password fails cleanly and never persists password
        QTemporaryDir cfgDir;
        FakeFilePicker picker;
        Backend backend(cfgDir.path(), &picker);
        backend.addPageImagesForTesting({imgPath}, 150);
        backend.setPdfEncryptEnabled(true);
        backend.setPdfPassword(QString());
        backend.archiveDocument();
        QVERIFY(!backend.errorMessage().isEmpty());
        QVERIFY(!backend.busy());

        picker.nextSaveFile = dir.filePath(QStringLiteral("should_not_pick.pdf"));
        picker.saveFileCallCount = 0;
        backend.clearMessages();
        backend.saveDocumentPdfAs();
        QVERIFY(!backend.errorMessage().isEmpty());
        QCOMPARE(picker.saveFileCallCount, 0);

        backend.setPdfPassword(QStringLiteral("ShouldNeverSave"));
        QVariantMap sMap;
        sMap.insert(QStringLiteral("archiveDestination"), dir.path());
        backend.saveAllSettings(sMap);
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 5000);
        QFile cfgFile(backend.configFilePath());
        QVERIFY(cfgFile.open(QIODevice::ReadOnly));
        QVERIFY(!cfgFile.readAll().contains("ShouldNeverSave"));
    }

    void aiSubfolderMatchingAndScanProfiles()
    {
        // 1. Subfolder JSON parsing + strict canonical matching
        AiSuggestion sugg;
        const QByteArray jsonPayload = R"({"date":"2026-11-30","title":"Water Bill","party":"City Water","subfolder":"bills"})";
        QVERIFY(AiNamer::parseAiJson(QString::fromUtf8(jsonPayload), &sugg));
        QCOMPARE(sugg.subfolder, QStringLiteral("bills"));

        const QStringList avail{QStringLiteral("Bills"), QStringLiteral("Taxes"), QStringLiteral("Medical")};
        QCOMPARE(AiNamer::matchSubfolder(QStringLiteral("bills"), avail), QStringLiteral("Bills"));
        QCOMPARE(AiNamer::matchSubfolder(QStringLiteral("/Taxes/"), avail), QStringLiteral("Taxes"));
        QVERIFY(AiNamer::matchSubfolder(QStringLiteral("UnknownFolder"), avail).isEmpty());

        QList<AiDocSplit> splits;
        const QByteArray splitJson = R"({"documents":[{"start_page":1,"date":"2026-11-01","title":"Lab Report","party":"Quest","subfolder":"Medical"},{"start_page":2,"date":"2026-11-02","title":"Invoice","party":"PG&E","subfolder":"Bills"}]})";
        QVERIFY(AiNamer::parseSplitJson(QString::fromUtf8(splitJson), 3, &splits));
        QCOMPARE(splits.size(), 2);
        QCOMPARE(splits.at(0).subfolder, QStringLiteral("Medical"));
        QCOMPARE(splits.at(1).subfolder, QStringLiteral("Bills"));

        // 1b. Nested (parent/child/grandchild) subfolder sanitization, BFS discovery, best-fit matching & AI routing
        QCOMPARE(Archiver::sanitizeSubfolderPath(QStringLiteral("  Medical / Dental/2026 ")),
                 QStringLiteral("Medical/Dental/2026"));
        QCOMPARE(Archiver::sanitizeSubfolderPath(QStringLiteral("../secret/./sub\\child")),
                 QStringLiteral("secret/sub/child"));

        QTemporaryDir treeRoot;
        QDir(treeRoot.path()).mkpath(QStringLiteral("Medical/Dental/2026"));
        QDir(treeRoot.path()).mkpath(QStringLiteral("Medical/Vision"));
        QDir(treeRoot.path()).mkpath(QStringLiteral("Medical-Old"));
        QDir(treeRoot.path()).mkpath(QStringLiteral("Taxes/2025"));
        QDir(treeRoot.path()).mkpath(QStringLiteral("Taxes/2026"));
        QDir(treeRoot.path()).mkpath(QStringLiteral(".hidden/Nope"));
        QFile::link(treeRoot.path(), QDir(treeRoot.path()).filePath(QStringLiteral("Medical/LoopToRoot")));

        const QStringList discoveredTree = Archiver::listSubfolders(treeRoot.path(), nullptr, nullptr);
        QCOMPARE(discoveredTree, (QStringList{
            QStringLiteral("Medical"),
            QStringLiteral("Medical/Dental"),
            QStringLiteral("Medical/Dental/2026"),
            QStringLiteral("Medical/Vision"),
            QStringLiteral("Medical-Old"),
            QStringLiteral("Taxes"),
            QStringLiteral("Taxes/2025"),
            QStringLiteral("Taxes/2026")
        }));

        // Bounded BFS prevents one wide parent folder from starving sibling top-level folders
        QTemporaryDir capRoot;
        for (int i = 0; i < 10; ++i)
            QDir(capRoot.path()).mkpath(QStringLiteral("A/Sub%1").arg(i));
        QDir(capRoot.path()).mkpath(QStringLiteral("Z"));
        const QStringList capped = Archiver::listSubfolders(capRoot.path(), nullptr, nullptr, 4, 4);
        QCOMPARE(capped.size(), 4);
        QVERIFY(capped.contains(QStringLiteral("A")));
        QVERIFY(capped.contains(QStringLiteral("Z")));

        // Nested subfolder creation ("Taxes/2026/Q1")
        QVERIFY(Archiver::createSubfolder(treeRoot.path(), QStringLiteral("Taxes/2026/Q1"), nullptr, nullptr));
        QVERIFY(QFileInfo::exists(QDir(treeRoot.path()).filePath(QStringLiteral("Taxes/2026/Q1"))));

        // Nested path canonical matching, unique leaf shortcut, ambiguity guard, and parent fallback
        const QStringList nestedAvail{
            QStringLiteral("Medical"),
            QStringLiteral("Medical/Dental"),
            QStringLiteral("Medical/Dental/2026"),
            QStringLiteral("Personal/Receipts"),
            QStringLiteral("Work/Receipts")
        };
        QCOMPARE(AiNamer::matchSubfolder(QStringLiteral("/medical / dental/"), nestedAvail),
                 QStringLiteral("Medical/Dental"));
        QCOMPARE(AiNamer::matchSubfolder(QStringLiteral("Medical\\Dental"), nestedAvail),
                 QStringLiteral("Medical/Dental"));
        QCOMPARE(AiNamer::matchSubfolder(QStringLiteral("Dental"), nestedAvail),
                 QStringLiteral("Medical/Dental"));
        QVERIFY(AiNamer::matchSubfolder(QStringLiteral("Receipts"), nestedAvail).isEmpty()); // Ambiguous leaf
        QCOMPARE(AiNamer::matchSubfolder(QStringLiteral("Medical/Cardiology"), nestedAvail),
                 QStringLiteral("Medical")); // Deepest existing ancestor fallback
        QVERIFY(AiNamer::matchSubfolder(QStringLiteral("Unknown/Sub"), nestedAvail).isEmpty());

        // Mock OpenAI server confirming nested paths in prompt & best-fit (child vs. parent) routing
        QTcpServer mockAiServer;
        QVERIFY(mockAiServer.listen(QHostAddress::LocalHost, 0));
        QStringList capturedPrompts;
        const QStringList replySubfolders{QStringLiteral("Medical/Dental"), QStringLiteral("Medical")};
        int replyIdx = 0;
        QObject::connect(&mockAiServer, &QTcpServer::newConnection, &mockAiServer, [&]() {
            QTcpSocket *sock = mockAiServer.nextPendingConnection();
            auto buf = std::make_shared<QByteArray>();
            QObject::connect(sock, &QTcpSocket::readyRead, sock,
                             [sock, buf, &capturedPrompts, &replySubfolders, &replyIdx]() {
                buf->append(sock->readAll());
                const int hdrEnd = buf->indexOf("\r\n\r\n");
                if (hdrEnd < 0)
                    return;
                int contentLen = 0;
                for (const QByteArray &line : buf->left(hdrEnd).split('\n')) {
                    if (line.trimmed().toLower().startsWith("content-length:"))
                        contentLen = line.mid(line.indexOf(':') + 1).trimmed().toInt();
                }
                if (buf->size() < hdrEnd + 4 + contentLen)
                    return;
                const QByteArray body = buf->mid(hdrEnd + 4, contentLen);
                const QJsonObject reqObj = QJsonDocument::fromJson(body).object();
                const QString prompt = reqObj.value(QStringLiteral("messages")).toArray()
                                           .first().toObject().value(QStringLiteral("content")).toString();
                capturedPrompts.append(prompt);

                const QString picked = replySubfolders.value(replyIdx++);
                QJsonObject contentObj;
                contentObj.insert(QStringLiteral("date"), QStringLiteral("2026-11-30"));
                contentObj.insert(QStringLiteral("title"), picked == QStringLiteral("Medical/Dental")
                                                               ? QStringLiteral("Root Canal Invoice")
                                                               : QStringLiteral("Annual Physical Summary"));
                contentObj.insert(QStringLiteral("party"), QStringLiteral("Pacific Care"));
                contentObj.insert(QStringLiteral("subfolder"), picked);

                QJsonObject msgObj;
                msgObj.insert(QStringLiteral("content"),
                              QString::fromUtf8(QJsonDocument(contentObj).toJson(QJsonDocument::Compact)));
                QJsonObject choice;
                choice.insert(QStringLiteral("message"), msgObj);
                QJsonObject respObj;
                respObj.insert(QStringLiteral("choices"), QJsonArray{choice});
                const QByteArray payload = QJsonDocument(respObj).toJson(QJsonDocument::Compact);

                const QByteArray httpResp =
                    "HTTP/1.1 200 OK\r\n"
                    "Content-Type: application/json\r\n"
                    "Content-Length: " + QByteArray::number(payload.size()) + "\r\n"
                    "Connection: close\r\n\r\n" + payload;
                sock->write(httpResp);
                sock->disconnectFromHost();
                QObject::connect(sock, &QTcpSocket::disconnected, sock, &QObject::deleteLater);
            });
        });

        AiConfig aiCfg;
        aiCfg.provider = QStringLiteral("openai");
        aiCfg.endpoint = QStringLiteral("http://127.0.0.1:%1/v1").arg(mockAiServer.serverPort());
        aiCfg.model = QStringLiteral("mock-model");
        aiCfg.apiKey = QStringLiteral("test-key");

        AiSuggestion dentalSugg;
        QString aiErr;
        QVERIFY(AiNamer::suggestMetadata(QStringLiteral("Bright Smile Dental Cleaning $180"), aiCfg,
                                         &dentalSugg, &aiErr, discoveredTree));
        QCOMPARE(dentalSugg.subfolder, QStringLiteral("Medical/Dental"));

        AiSuggestion generalMedicalSugg;
        QVERIFY(AiNamer::suggestMetadata(QStringLiteral("Annual Primary Care Checkup Labs"), aiCfg,
                                         &generalMedicalSugg, &aiErr, discoveredTree));
        QCOMPARE(generalMedicalSugg.subfolder, QStringLiteral("Medical"));
        QCOMPARE(capturedPrompts.size(), 2);
        QVERIFY(capturedPrompts.first().contains(QStringLiteral("Medical/Dental")));
        QVERIFY(capturedPrompts.first().contains(QStringLiteral("Taxes/2025")));
        QVERIFY(capturedPrompts.first().contains(QStringLiteral("broader category")));

        // 2. Scan profiles built-in orthogonal pipelines, capability clamping, custom persistence, & legacy migration
        QTemporaryDir cfgDir;
        FakeFilePicker picker;
        Backend backend(cfgDir.path(), &picker);
        ScannerDevice dev;
        dev.id = QStringLiteral("mock:1");
        dev.name = QStringLiteral("MockScan");
        dev.displayLabel = QStringLiteral("MockScan");
        ScannerOptions opts;
        opts.hasFlatbed = true;
        opts.hasAdf = false; // No ADF on this scanner
        opts.supportsColor = true;
        opts.supportsGray = true;
        opts.resolutions = {150, 300}; // No 600 DPI
        backend.setScannersForTesting({dev}, opts);

        QCOMPARE(backend.scanProfiles().size(), 3);
        for (const ScanProfile &p : AppSettings::builtInScanProfiles())
            QVERIFY(p.id != QStringLiteral("booklet"));

        // "document" sets 300 DPI + Whiten + Deskew + Skip Blanks without locking Flatbed/Gray/Duplex/PageSize
        backend.applyScanProfile(QStringLiteral("document"));
        QCOMPARE(backend.activeScanProfileId(), QStringLiteral("document"));
        QCOMPARE(backend.scanDpi(), 300);
        QCOMPARE(backend.defaultEnhanceMode(), QStringLiteral("document"));
        QCOMPARE(backend.skipBlankPages(), true);
        QCOMPARE(backend.autoCrop(), false);
        backend.setScanSource(QStringLiteral("Flatbed"));
        backend.setScanMode(QStringLiteral("Gray"));
        backend.setManualDuplexMode(true);
        backend.setPageSize(QStringLiteral("Letter"));
        QCOMPARE(backend.activeScanProfileId(), QStringLiteral("document"));
        backend.setScanDpi(150);
        QCOMPARE(backend.activeScanProfileId(), QString());

        // "card_receipt" sets Flatbed, Color, 300 DPI, autoCrop=true, autoDeskew=true, enhanceMode="none"
        backend.applyScanProfile(QStringLiteral("card_receipt"));
        QCOMPARE(backend.activeScanProfileId(), QStringLiteral("card_receipt"));
        QCOMPARE(backend.scanSource(), QStringLiteral("Flatbed"));
        QCOMPARE(backend.scanMode(), QStringLiteral("Color"));
        QCOMPARE(backend.scanDpi(), 300);
        QCOMPARE(backend.autoCrop(), true);
        QCOMPARE(backend.autoDeskew(), true);
        QCOMPARE(backend.defaultEnhanceMode(), QStringLiteral("none"));

        // "photo" wants 600 DPI (clamped to 300), autoCrop=true, autoDeskew=false
        backend.applyScanProfile(QStringLiteral("photo"));
        QCOMPARE(backend.activeScanProfileId(), QStringLiteral("photo"));
        QCOMPARE(backend.scanDpi(), 300);
        QCOMPARE(backend.autoCrop(), true);
        QCOMPARE(backend.autoDeskew(), false);

        backend.setScanDpi(150);
        QCOMPARE(backend.activeScanProfileId(), QString());

        backend.saveCurrentAsScanProfile(QStringLiteral("My Office"));
        const QString customId = backend.activeScanProfileId();
        QVERIFY(customId.startsWith(QStringLiteral("custom_")));

        Backend reloaded(cfgDir.path(), &picker);
        QCOMPARE(reloaded.activeScanProfileId(), customId);
        bool foundCustom = false;
        for (const QVariant &v : reloaded.scanProfiles()) {
            if (v.toMap().value(QStringLiteral("id")).toString() == customId)
                foundCustom = true;
        }
        QVERIFY(foundCustom);

        const int countBefore = reloaded.scanProfiles().size();
        reloaded.deleteScanProfile(QStringLiteral("document")); // Built-in must not be deleted
        QCOMPARE(reloaded.scanProfiles().size(), countBefore);
        reloaded.deleteScanProfile(customId);
        QCOMPARE(reloaded.scanProfiles().size(), countBefore - 1);

        // Live Auto-Process setters & orthogonal active-preset clearing
        reloaded.applyScanProfile(QStringLiteral("card_receipt"));
        QCOMPARE(reloaded.activeScanProfileId(), QStringLiteral("card_receipt"));
        reloaded.setManualDuplexMode(true); // duplexMode == -1 on card_receipt -> stays active
        QCOMPARE(reloaded.activeScanProfileId(), QStringLiteral("card_receipt"));
        reloaded.setAutoCrop(false); // card_receipt constrains autoCrop == 1 -> clears
        QCOMPARE(reloaded.activeScanProfileId(), QString());

        // Reject invalid specs (empty name or all 9 parameters unchanged)
        QVariantMap badNameSpec;
        badNameSpec.insert(QStringLiteral("name"), QStringLiteral("   "));
        badNameSpec.insert(QStringLiteral("autoCrop"), 1);
        QVERIFY(!reloaded.saveScanProfile(badNameSpec));
        QVariantMap noParamSpec;
        noParamSpec.insert(QStringLiteral("name"), QStringLiteral("EmptyPreset"));
        QVERIFY(!reloaded.saveScanProfile(noParamSpec));

        // Partial preset: only constrain enhanceMode="bw" and autoCrop=1; other 7 settings remain untouched
        reloaded.setScanSource(QStringLiteral("Flatbed"));
        reloaded.setScanMode(QStringLiteral("Gray"));
        reloaded.setScanDpi(150);
        reloaded.setPageSize(QStringLiteral("Letter"));
        reloaded.setManualDuplexMode(false);
        reloaded.setAutoDeskew(true);
        reloaded.setAutoCrop(false);
        reloaded.setSkipBlankPages(true);
        reloaded.setDefaultEnhanceMode(QStringLiteral("document"));

        QVariantMap partialSpec;
        partialSpec.insert(QStringLiteral("name"), QStringLiteral("Ink Saver Crop"));
        partialSpec.insert(QStringLiteral("enhanceMode"), QStringLiteral("bw"));
        partialSpec.insert(QStringLiteral("autoCrop"), 1);
        QVERIFY(reloaded.saveScanProfile(partialSpec));
        const QString partialId = reloaded.activeScanProfileId();
        QVERIFY(partialId.startsWith(QStringLiteral("custom_")));
        QCOMPARE(reloaded.defaultEnhanceMode(), QStringLiteral("bw"));
        QCOMPARE(reloaded.autoCrop(), true);
        QCOMPARE(reloaded.scanSource(), QStringLiteral("Flatbed"));
        QCOMPARE(reloaded.scanMode(), QStringLiteral("Gray"));
        QCOMPARE(reloaded.scanDpi(), 150);
        QCOMPARE(reloaded.pageSize(), QStringLiteral("Letter"));
        QCOMPARE(reloaded.autoDeskew(), true);
        QCOMPARE(reloaded.skipBlankPages(), true);

        // Changing unconstrained fields preserves active partial preset; changing autoCrop clears it
        reloaded.setScanMode(QStringLiteral("Color"));
        reloaded.setScanDpi(300);
        reloaded.setAutoDeskew(false);
        QCOMPARE(reloaded.activeScanProfileId(), partialId);
        reloaded.setAutoCrop(false);
        QCOMPARE(reloaded.activeScanProfileId(), QString());

        // Edit existing custom preset in-place via saveScanProfile and verify persistence on reload
        QVariantMap editSpec;
        editSpec.insert(QStringLiteral("id"), partialId);
        editSpec.insert(QStringLiteral("name"), QStringLiteral("Receipts B&W"));
        editSpec.insert(QStringLiteral("scanDpi"), 300);
        editSpec.insert(QStringLiteral("enhanceMode"), QStringLiteral("bw"));
        editSpec.insert(QStringLiteral("autoCrop"), 1);
        editSpec.insert(QStringLiteral("skipBlankPages"), 0);
        QVERIFY(reloaded.saveScanProfile(editSpec));

        Backend reloadedAfterEdit(cfgDir.path(), &picker);
        QVariantMap editedProfileMap;
        for (const QVariant &v : reloadedAfterEdit.scanProfiles()) {
            const QVariantMap m = v.toMap();
            if (m.value(QStringLiteral("id")).toString() == partialId)
                editedProfileMap = m;
        }
        QCOMPARE(editedProfileMap.value(QStringLiteral("name")).toString(), QStringLiteral("Receipts B&W"));
        QCOMPARE(editedProfileMap.value(QStringLiteral("scanDpi")).toInt(), 300);
        QCOMPARE(editedProfileMap.value(QStringLiteral("scanSource")).toString(), QString());
        QCOMPARE(editedProfileMap.value(QStringLiteral("duplexMode")).toInt(), -1);
        QCOMPARE(editedProfileMap.value(QStringLiteral("autoDeskew")).toInt(), -1);
        QCOMPARE(editedProfileMap.value(QStringLiteral("autoCrop")).toInt(), 1);
        QCOMPARE(editedProfileMap.value(QStringLiteral("skipBlankPages")).toInt(), 0);
        QCOMPARE(editedProfileMap.value(QStringLiteral("enhanceMode")).toString(), QStringLiteral("bw"));

        // Verify legacy boolean & missing fields load accurately as tri-state values
        const QString legacyProfPath = cfgDir.filePath(QStringLiteral("legacy_profiles.json"));
        write(legacyProfPath, R"({
            "scanProfiles": [
                {"id": "custom_old", "name": "Legacy", "autoDeskew": true, "autoCrop": false}
            ]
        })");
        AppSettings legacyCfg;
        QVERIFY(legacyCfg.loadFromFile(legacyProfPath));
        QCOMPARE(legacyCfg.customScanProfiles.size(), 1);
        QCOMPARE(legacyCfg.customScanProfiles.first().autoDeskew, 1);
        QCOMPARE(legacyCfg.customScanProfiles.first().autoCrop, 0);
        QCOMPARE(legacyCfg.customScanProfiles.first().skipBlankPages, -1);
        QCOMPARE(legacyCfg.customScanProfiles.first().enhanceMode, QString());

        // Verify legacy activeScanProfileId migration in settings.json
        for (const auto &pair : QList<QPair<QString, QString>>{
                 {QStringLiteral("mail_adf"), QStringLiteral("document")},
                 {QStringLiteral("contract_duplex"), QStringLiteral("document")},
                 {QStringLiteral("envelope_receipt"), QStringLiteral("card_receipt")},
                 {QStringLiteral("photo_id"), QStringLiteral("photo")}}) {
            const QString migPath = cfgDir.filePath(QStringLiteral("mig_%1.json").arg(pair.first));
            write(migPath, QStringLiteral(R"({"activeScanProfileId":"%1"})").arg(pair.first).toUtf8());
            AppSettings mig;
            QVERIFY(mig.loadFromFile(migPath));
            QCOMPARE(mig.activeScanProfileId, pair.second);
        }
    }

    void sessionRecoveryAndPageImageExport()
    {
        QTemporaryDir cfgDir;
        QTemporaryDir destDir;
        QTemporaryDir imgDir;
        FakeFilePicker picker;

        const QString srcImg = createSampleImage(imgDir.filePath(QStringLiteral("draft.png")), QStringLiteral("Draft Lease"));
        {
            Backend b1(cfgDir.path(), &picker);
            b1.setSubfoldersForTesting({QStringLiteral("Housing")});
            QVariantMap sMap;
            sMap.insert(QStringLiteral("archiveDestination"), destDir.path());
            sMap.insert(QStringLiteral("ocrEnabled"), false);
            b1.saveAllSettings(sMap);
            QTRY_VERIFY_WITH_TIMEOUT(!b1.busy(), 5000);

            b1.addPageImagesForTesting({srcImg}, 300);
            b1.setPageCropRect(0, 0.1, 0.1, 0.6, 0.5);
            b1.addPageRedaction(0, 0.2, 0.2, 0.2, 0.1);
            b1.setDateText(QStringLiteral("2026-12-01"));
            b1.setSubject(QStringLiteral("Lease"));
            b1.setSender(QStringLiteral("Oakridge"));
            b1.setSelectedSubfolder(QStringLiteral("Housing"));
            b1.saveSessionNowForTesting();
        }

        // Remove original work image source to prove session/pages copied it durably
        QFile::remove(srcImg);

        Backend b2(cfgDir.path(), &picker);
        QVERIFY(b2.hasRecoverableSession());
        QCOMPARE(b2.recoverablePageCount(), 1);
        b2.restoreRecoverableSession();
        QVERIFY(!b2.hasRecoverableSession());
        QCOMPARE(b2.pageCount(), 1);
        QCOMPARE(b2.subject(), QStringLiteral("Lease"));
        QCOMPARE(b2.sender(), QStringLiteral("Oakridge"));
        QCOMPARE(b2.selectedSubfolder(), QStringLiteral("Housing"));
        QVERIFY(b2.selectedPageHasCrop());
        QCOMPARE(b2.selectedPageRedactions().size(), 1);

        // Export PNG & JPG with crop + burned redaction applied
        const QString outPng = imgDir.filePath(QStringLiteral("export.png"));
        const QString outJpg = imgDir.filePath(QStringLiteral("export.jpg"));
        QString exportErr;
        PageItem expPage;
        expPage.id = 1;
        expPage.imagePath = b2.selectedPageHasCrop() ? createSampleImage(imgDir.filePath(QStringLiteral("exp_src.png")), QStringLiteral("Export")) : QString();
        expPage.cropRect = QRectF(0.0, 0.0, 0.5, 0.5);
        expPage.redactions = {QRectF(0.1, 0.1, 0.2, 0.2)};
        QVERIFY2(Archiver::exportPageImage(expPage, outPng, &exportErr), qPrintable(exportErr));
        QVERIFY2(Archiver::exportPageImage(expPage, outJpg, &exportErr), qPrintable(exportErr));
        const QImage loadedPng(outPng);
        QCOMPARE(loadedPng.size(), QSize(200, 260));
        QCOMPARE(loadedPng.pixelColor(60, 80), QColor(Qt::black));
        QVERIFY(QFileInfo(outJpg).size() > 1000);

        // Undo after deleting a restored page + pruning session storage keeps restored image valid
        b2.deletePage(0);
        QCOMPARE(b2.pageCount(), 0);
        b2.saveSessionNowForTesting(); // Clear session storage
        QVERIFY(b2.canUndo());
        b2.undo();
        QCOMPARE(b2.pageCount(), 1);
        b2.saveSessionNowForTesting();

        // Deleting last page clears session storage so fresh start has no phantom recovery banner
        {
            QTemporaryDir emptyCfg;
            Backend bx(emptyCfg.path(), &picker);
            const QString tmpPage = createSampleImage(imgDir.filePath(QStringLiteral("ephemeral.png")), QStringLiteral("Temp"));
            bx.addPageImagesForTesting({tmpPage}, 300);
            bx.saveSessionNowForTesting();
            bx.deletePage(0);
            Backend bx2(emptyCfg.path(), &picker);
            QVERIFY(!bx2.hasRecoverableSession());
        }

        // Clean archive removes recoverable session storage
        b2.archiveDocument();
        QTRY_VERIFY_WITH_TIMEOUT(!b2.busy(), 5000);
        Backend b3(cfgDir.path(), &picker);
        QVERIFY(!b3.hasRecoverableSession());
    }

    void ocrDeskewRespectsAutoDeskewChecked()
    {
        AppSettings settings;
        settings.resetToDefaults();
        QCOMPARE(settings.ocrAutoRotate, false);
        QCOMPARE(settings.ocrDeskew, false);

        settings.ocrDeskew = true;
        PageItem pUnchecked;
        pUnchecked.id = 1;
        pUnchecked.fineAngle = 0.0;
        pUnchecked.autoDeskewChecked = false;
        QCOMPARE(settings.ocrOptionsForPage(pUnchecked).deskew, true);

        PageItem pChecked = pUnchecked;
        pChecked.id = 2;
        pChecked.autoDeskewChecked = true;
        QCOMPARE(settings.ocrOptionsForPage(pChecked).deskew, false);
        QCOMPARE(settings.ocrOptionsForPages({pUnchecked, pChecked}).deskew, false);

        // Verify Workspace::applyFineAngles marks analyzed pages checked even at 0.0 deg and persists via session JSON
        QTemporaryDir dir;
        const QString imgA = createSampleImage(dir.filePath(QStringLiteral("a.png")), QStringLiteral("Straight A"));
        const QString imgB = createSampleImage(dir.filePath(QStringLiteral("b.png")), QStringLiteral("Straight B"));

        Workspace ws;
        ws.appendImagePaths({imgA, imgB}, 300, {}, {}, false);
        QCOMPARE(ws.pageCount(), 2);
        QCOMPARE(ws.pages().at(0).autoDeskewChecked, false);
        QCOMPARE(ws.pages().at(1).autoDeskewChecked, false);

        QHash<int, double> zeroAngles;
        zeroAngles.insert(ws.pages().at(0).id, 0.0);
        zeroAngles.insert(ws.pages().at(1).id, 0.0);
        QCOMPARE(ws.applyFineAngles(zeroAngles).size(), 0);
        QCOMPARE(ws.pages().at(0).autoDeskewChecked, true);
        QCOMPARE(ws.pages().at(1).autoDeskewChecked, true);
        QCOMPARE(settings.ocrOptionsForPages(ws.pages()).deskew, false);

        QHash<int, QString> relFiles;
        relFiles.insert(ws.pages().at(0).id, QStringLiteral("a.png"));
        relFiles.insert(ws.pages().at(1).id, QStringLiteral("b.png"));
        const QJsonObject sessionJson = ws.toSessionJson(relFiles, QString());

        Workspace wsLoaded;
        QString outSub;
        QVERIFY(wsLoaded.loadFromSessionJson(sessionJson, dir.path(), &outSub));
        QCOMPARE(wsLoaded.pageCount(), 2);
        QCOMPARE(wsLoaded.pages().at(0).autoDeskewChecked, true);
        QCOMPARE(wsLoaded.pages().at(1).autoDeskewChecked, true);
    }

    void clearResetsSubfolderAndReEnablesAutoAiRouting()
    {
        QTemporaryDir cfgDir;
        QTemporaryDir imgDir;
        FakeFilePicker picker;
        Backend backend(cfgDir.path(), &picker);
        backend.setSubfoldersForTesting({
            QStringLiteral("Medical/Dental"),
            QStringLiteral("Taxes/2026"),
            QStringLiteral("Housing/Leases"),
            QStringLiteral("Bills"),
        });

        const QString img1 = createSampleImage(imgDir.filePath(QStringLiteral("doc1.png")), QStringLiteral("Doc 1"));
        const QString img2 = createSampleImage(imgDir.filePath(QStringLiteral("doc2.png")), QStringLiteral("Doc 2"));
        const QString img3 = createSampleImage(imgDir.filePath(QStringLiteral("doc3.png")), QStringLiteral("Doc 3"));

        // 1. Doc #1 receives automatic AI subfolder -> selectedSubfolder becomes Medical/Dental
        backend.addPageImagesForTesting({img1}, 300);
        AiSuggestion sug1{QStringLiteral("2026-12-01"), QStringLiteral("Cleaning"), QStringLiteral("Bright Smile"),
                          QStringLiteral("Medical/Dental"), QStringLiteral("test")};
        QVERIFY(backend.applyAiSuggestionForTesting(sug1, true));
        QCOMPARE(backend.selectedSubfolder(), QStringLiteral("Medical/Dental"));

        // 2. clearDocument() resets selectedSubfolder to defaultSubfolder ("") and clears statusMessage
        backend.clearDocument();
        QCOMPARE(backend.pageCount(), 0);
        QCOMPARE(backend.selectedSubfolder(), QString());
        QCOMPARE(backend.statusMessage(), QString());

        // 3. undo() restores Doc #1 WITH selectedSubfolder == "Medical/Dental"
        backend.undo();
        QCOMPARE(backend.pageCount(), 1);
        QCOMPARE(backend.selectedSubfolder(), QStringLiteral("Medical/Dental"));

        // 4. clearDocument(), add Doc #2, automatic AI suggestion updates subfolder to Taxes/2026
        backend.clearDocument();
        backend.addPageImagesForTesting({img2}, 300);
        AiSuggestion sug2{QStringLiteral("2026-12-02"), QStringLiteral("W-2"), QStringLiteral("IRS"),
                          QStringLiteral("Taxes/2026"), QStringLiteral("test")};
        QVERIFY(backend.applyAiSuggestionForTesting(sug2, true));
        QCOMPARE(backend.selectedSubfolder(), QStringLiteral("Taxes/2026"));

        // 5. Explicit pre-scan selection while empty stays pinned for auto AI, but manual AI overrides it
        backend.clearDocument();
        backend.setSelectedSubfolder(QStringLiteral("Housing/Leases"));
        backend.addPageImagesForTesting({img3}, 300);
        QVERIFY(backend.applyAiSuggestionForTesting(sug2, true));
        QCOMPARE(backend.selectedSubfolder(), QStringLiteral("Housing/Leases"));
        QVERIFY(backend.applyAiSuggestionForTesting(sug2, false));
        QCOMPARE(backend.selectedSubfolder(), QStringLiteral("Taxes/2026"));

        // 6. Per-doc manual selection on a 1-doc workspace does NOT leak after deleting the last page
        backend.clearDocument();
        backend.addPageImagesForTesting({img1}, 300);
        backend.setSelectedSubfolder(QStringLiteral("Bills"));
        QCOMPARE(backend.selectedSubfolder(), QStringLiteral("Bills"));
        backend.deletePage(0);
        QCOMPARE(backend.pageCount(), 0);
        QCOMPARE(backend.selectedSubfolder(), QString());
        backend.addPageImagesForTesting({img2}, 300);
        QVERIFY(backend.applyAiSuggestionForTesting(sug2, true));
        QCOMPARE(backend.selectedSubfolder(), QStringLiteral("Taxes/2026"));
    }

    void aiKnownPartyPromptAndMatching()
    {
        // Empty knownParties omits history prompt block
        const QString emptyMetaPrompt = AiNamer::buildMetadataPrompt(QStringLiteral("Invoice body"));
        QVERIFY(!emptyMetaPrompt.contains(QStringLiteral("Previously used party names")));
        const QString emptySplitPrompt = AiNamer::buildSplitPrompt({QStringLiteral("Page 1 text")});
        QVERIFY(!emptySplitPrompt.contains(QStringLiteral("Previously used party names")));

        // Provided knownParties sanitizes newlines, deduplicates case-insensitively, and caps at 20
        QStringList rawParties;
        rawParties.append(QStringLiteral("Bank of America\nInjected"));
        rawParties.append(QStringLiteral("Bank  of  America\r\ninjected"));
        rawParties.append(QStringLiteral("Acme Corp"));
        for (int i = 1; i <= 25; ++i)
            rawParties.append(QStringLiteral("KnownOrg %1").arg(i));

        const QString metaPrompt = AiNamer::buildMetadataPrompt(
            QStringLiteral("Statement"), {QStringLiteral("Banking")}, rawParties);
        QVERIFY(metaPrompt.contains(QStringLiteral("Previously used party names")));
        QVERIFY(metaPrompt.contains(QStringLiteral("- Bank of America Injected")));
        QCOMPARE(metaPrompt.count(QStringLiteral("KnownOrg ")), 18); // 2 unique + 18 = 20 max
        QVERIFY(metaPrompt.contains(QStringLiteral("never force an unrelated name")));

        const QString splitPrompt = AiNamer::buildSplitPrompt(
            {QStringLiteral("Page 1"), QStringLiteral("Page 2")}, {QStringLiteral("Banking")}, rawParties);
        QVERIFY(splitPrompt.contains(QStringLiteral("Previously used party names")));
        QVERIFY(splitPrompt.contains(QStringLiteral("- Acme Corp")));
        QCOMPARE(splitPrompt.count(QStringLiteral("KnownOrg ")), 18);

        // Canonical party matching
        const QStringList known{QStringLiteral("Bank of America"), QStringLiteral("Acme Corp"), QStringLiteral("招商银行")};
        QCOMPARE(AiNamer::matchKnownParty(QStringLiteral("Bank of America"), known), QStringLiteral("Bank of America"));
        QCOMPARE(AiNamer::matchKnownParty(QStringLiteral("bank  of\tamerica"), known), QStringLiteral("Bank of America"));
        QCOMPARE(AiNamer::matchKnownParty(QStringLiteral("Bank of America, N.A."), known), QStringLiteral("Bank of America"));
        QCOMPARE(AiNamer::matchKnownParty(QStringLiteral("Acme"), known), QStringLiteral("Acme Corp"));
        QCOMPARE(AiNamer::matchKnownParty(QStringLiteral("招商银行股份有限公司"), known), QStringLiteral("招商银行"));
        // Unrelated new organization is never forced to any known party
        QCOMPARE(AiNamer::matchKnownParty(QStringLiteral("Blue Shield Inc."), known), QStringLiteral("Blue Shield"));
        QCOMPARE(AiNamer::matchKnownParty(QString(), known), QString());
    }

    void workspaceInsertAndReplacePages()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString p1 = createSampleImage(dir.filePath(QStringLiteral("p1.png")), QStringLiteral("P1"));
        const QString p2 = createSampleImage(dir.filePath(QStringLiteral("p2.png")), QStringLiteral("P2"));
        const QString insA = createSampleImage(dir.filePath(QStringLiteral("insA.png")), QStringLiteral("InsA"));
        const QString insB = createSampleImage(dir.filePath(QStringLiteral("insB.png")), QStringLiteral("InsB"));
        const QString rep1 = createSampleImage(dir.filePath(QStringLiteral("rep1.png")), QStringLiteral("Rep1"));

        Workspace ws;
        ws.appendImagePaths({p1, p2}, 300, {}, {}, false);
        QVERIFY(ws.toggleSplitAtPage(1));
        ws.setSelectedPageIndex(0);
        ws.activeDocMeta().title = QStringLiteral("DocOneTitle");
        ws.setSelectedPageIndex(1);
        ws.activeDocMeta().title = QStringLiteral("DocTwoTitle");

        // Insert insA before index 1 attached to following Doc 2 -> insA becomes Doc 2 anchor & keeps DocTwoTitle
        const QList<PageItem> addedBefore = ws.insertImagePaths(1, {insA}, 300, {}, {}, true, {}, true);
        QCOMPARE(addedBefore.size(), 1);
        QCOMPARE(ws.pageCount(), 3);
        QCOMPARE(ws.pages().at(1).imagePath, insA);
        QVERIFY(ws.pages().at(1).startsNewDoc);
        QVERIFY(!ws.pages().at(2).startsNewDoc);
        QCOMPARE(ws.documentCount(), 2);
        ws.setSelectedPageIndex(1);
        QCOMPARE(ws.activeDocMeta().title, QStringLiteral("DocTwoTitle"));

        QVERIFY(ws.undo());
        QCOMPARE(ws.pageCount(), 2);
        ws.setSelectedPageIndex(1);
        QCOMPARE(ws.activeDocMeta().title, QStringLiteral("DocTwoTitle"));

        QVERIFY(ws.redo());
        QCOMPARE(ws.pageCount(), 3);
        ws.setSelectedPageIndex(1);
        QCOMPARE(ws.activeDocMeta().title, QStringLiteral("DocTwoTitle"));

        // Insert insB after index 0 (at index 1, attachToFollowing=false) -> stays in Doc 1 before Doc 2 break
        ws.insertImagePaths(1, {insB}, 300, {}, {}, true, {}, false);
        QCOMPARE(ws.pageCount(), 4);
        QCOMPARE(ws.pages().at(1).imagePath, insB);
        QVERIFY(!ws.pages().at(1).startsNewDoc);
        QVERIFY(ws.pages().at(2).startsNewDoc);
        QCOMPARE(ws.pages().at(2).imagePath, insA);

        // Replace Doc 2 anchor insA (now index 2) with rep1 -> preserves startsNewDoc & DocTwoTitle
        QVERIFY(ws.replacePageAt(2, rep1, 300, QStringLiteral("document"), true));
        QCOMPARE(ws.pageCount(), 4);
        QCOMPARE(ws.pages().at(2).imagePath, rep1);
        QVERIFY(ws.pages().at(2).startsNewDoc);
        ws.setSelectedPageIndex(2);
        QCOMPARE(ws.activeDocMeta().title, QStringLiteral("DocTwoTitle"));

        QVERIFY(ws.undo());
        QCOMPARE(ws.pages().at(2).imagePath, insA);
        QVERIFY(ws.redo());
        QCOMPARE(ws.pages().at(2).imagePath, rep1);
    }

    void losslessPdfPassthroughMixedBuild()
    {
        QVERIFY(!Archiver::findExecutable(QStringLiteral("qpdf")).isEmpty());
        QVERIFY(!Archiver::findExecutable(QStringLiteral("pdftoppm")).isEmpty());
        QVERIFY(!Archiver::findExecutable(QStringLiteral("pdftotext")).isEmpty());
        QVERIFY(!Archiver::findExecutable(QStringLiteral("pdfinfo")).isEmpty());

        QTemporaryDir cfgDir;
        QTemporaryDir imgDir;
        QVERIFY(cfgDir.isValid() && imgDir.isValid());

        const QString vectorPdf = createVectorPdf(
            imgDir.filePath(QStringLiteral("vector3.pdf")),
            {QStringLiteral("VECTOR_PAGE_ONE"), QStringLiteral("VECTOR_PAGE_TWO"), QStringLiteral("VECTOR_PAGE_THREE")});
        const QString scanPage = createSampleImage(imgDir.filePath(QStringLiteral("inserted.png")),
                                                   QStringLiteral("SCANNED_INSERT"));

        FakeFilePicker picker;
        Backend backend(cfgDir.path(), &picker);
        backend.saveSettings(imgDir.filePath(QStringLiteral("archive")), QString(),
                             QStringLiteral("{date}_{subject}"), false, QStringLiteral("eng"), false,
                             QStringLiteral("auto"), {}, {}, {}, false);
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 5000);
        backend.setScannersForTesting({ScannerDevice{QStringLiteral("mock:1"), QStringLiteral("Mock"),
                                                     QStringLiteral("flatbed scanner"), QStringLiteral("Mock")}},
                                      ScannerOptions{});

        backend.importLocalFiles({vectorPdf});
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 5000);
        QCOMPARE(backend.pageCount(), 3);
        QCOMPARE(backend.editableSourcePdf(), QFileInfo(vectorPdf).absoluteFilePath());
        QVERIFY(backend.canOverwriteSourcePdf());

        const QVariantList model0 = backend.pagesModel();
        QCOMPARE(model0.size(), 3);
        for (const QVariant &v : model0) {
            QVERIFY(v.toMap().value(QStringLiteral("fromPdf")).toBool());
            QVERIFY(v.toMap().value(QStringLiteral("isLosslessPdf")).toBool());
        }

        // With OCR enabled, unmodified vector PDF pages with existing text are ready without running ocrmypdf
        backend.setOcrEnabled(true);
        QCOMPARE(backend.preOcrReadyCount(), 3);
        QVERIFY(!backend.preOcrBusy());
        const QString ocrPassthroughOut = imgDir.filePath(QStringLiteral("ocr_passthrough.pdf"));
        picker.nextSaveFile = ocrPassthroughOut;
        backend.saveDocumentPdfAs();
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 10000);
        QCOMPARE(pdfPageCount(ocrPassthroughOut), 3);
        const QHash<int, QString> ocrOutTexts = Archiver::extractPdfPagesText(ocrPassthroughOut, 3);
        QVERIFY(ocrOutTexts.value(1).contains(QStringLiteral("VECTOR_PAGE_ONE")));
        QVERIFY(ocrOutTexts.value(2).contains(QStringLiteral("VECTOR_PAGE_TWO")));
        QVERIFY(ocrOutTexts.value(3).contains(QStringLiteral("VECTOR_PAGE_THREE")));
        backend.setOcrEnabled(false);

        // Multi-document split preserves lossless vector passthrough for each split document
        backend.toggleSplitAtPage(1);
        QCOMPARE(backend.documentCount(), 2);
        backend.selectDocument(0);
        backend.setSubject(QStringLiteral("SplitOne"));
        backend.selectDocument(1);
        backend.setSubject(QStringLiteral("SplitTwo"));
        backend.archiveAllDocuments();
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 10000);
        QVERIFY2(backend.errorMessage().isEmpty(), qPrintable(backend.errorMessage()));
        const QDir archDir(imgDir.filePath(QStringLiteral("archive")));
        const QStringList splitPdfs = archDir.entryList({QStringLiteral("*.pdf")}, QDir::Files, QDir::Name);
        QCOMPARE(splitPdfs.size(), 2);
        QString splitPdf1, splitPdf2;
        for (const QString &f : splitPdfs) {
            if (f.contains(QStringLiteral("SplitOne")))
                splitPdf1 = archDir.filePath(f);
            else if (f.contains(QStringLiteral("SplitTwo")))
                splitPdf2 = archDir.filePath(f);
        }
        QVERIFY(!splitPdf1.isEmpty() && !splitPdf2.isEmpty());
        QCOMPARE(pdfPageCount(splitPdf1), 1);
        QCOMPARE(pdfPageCount(splitPdf2), 2);
        QVERIFY(Archiver::extractPdfPagesText(splitPdf1, 1).value(1).contains(QStringLiteral("VECTOR_PAGE_ONE")));
        QVERIFY(Archiver::extractPdfPagesText(splitPdf2, 2).value(1).contains(QStringLiteral("VECTOR_PAGE_TWO")));
        QVERIFY(Archiver::extractPdfPagesText(splitPdf2, 2).value(2).contains(QStringLiteral("VECTOR_PAGE_THREE")));
        backend.clearAllSplits();
        backend.selectPage(0);

        // Insert a scanned raster page after page 1 (becomes [V1, scanPage, V2, V3]) and rotate V3 by 90 deg
        backend.simulateTargetedScanForTesting({scanPage}, 2, 0);
        QCOMPARE(backend.pageCount(), 4);
        backend.rotatePage(3, 90);
        QCOMPARE(backend.pagesModel().at(3).toMap().value(QStringLiteral("isLosslessPdf")).toBool(), true);
        QCOMPARE(backend.pagesModel().at(1).toMap().value(QStringLiteral("isLosslessPdf")).toBool(), false);

        const QString mixedOut = imgDir.filePath(QStringLiteral("mixed_out.pdf"));
        picker.nextSaveFile = mixedOut;
        backend.saveDocumentPdfAs();
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 5000);
        QVERIFY2(QFileInfo::exists(mixedOut) && QFileInfo(mixedOut).size() > 0, qPrintable(backend.errorMessage()));
        QCOMPARE(pdfPageCount(mixedOut), 4);
        QCOMPARE(pdfPageRotation(mixedOut, 4), 90);

        const QHash<int, QString> outTexts = Archiver::extractPdfPagesText(mixedOut, 4);
        QVERIFY(outTexts.value(1).contains(QStringLiteral("VECTOR_PAGE_ONE")));
        QVERIFY(!outTexts.value(2).contains(QStringLiteral("VECTOR_PAGE_TWO")));
        QVERIFY(outTexts.value(3).contains(QStringLiteral("VECTOR_PAGE_TWO")));
        QVERIFY(outTexts.value(4).contains(QStringLiteral("VECTOR_PAGE_THREE")));

        // Cropping and enhancing also drop isLosslessPdf until undone
        backend.setPageCropRect(2, 0.1, 0.1, 0.8, 0.8);
        QCOMPARE(backend.pagesModel().at(2).toMap().value(QStringLiteral("isLosslessPdf")).toBool(), false);
        backend.undo();
        QCOMPARE(backend.pagesModel().at(2).toMap().value(QStringLiteral("isLosslessPdf")).toBool(), true);
        backend.setPageEnhanceMode(2, QStringLiteral("document"));
        QCOMPARE(backend.pagesModel().at(2).toMap().value(QStringLiteral("isLosslessPdf")).toBool(), false);
        backend.undo();
        QCOMPARE(backend.pagesModel().at(2).toMap().value(QStringLiteral("isLosslessPdf")).toBool(), true);

        // Redacting page 1 MUST burn black pixels into rasterized PDF (no hidden vector text remains on page 1)
        backend.addPageRedaction(0, 0.02, 0.02, 0.96, 0.96);
        QCOMPARE(backend.pagesModel().at(0).toMap().value(QStringLiteral("isLosslessPdf")).toBool(), false);
        QCOMPARE(backend.pagesModel().at(2).toMap().value(QStringLiteral("isLosslessPdf")).toBool(), true);

        const QString redactedOut = imgDir.filePath(QStringLiteral("redacted_out.pdf"));
        picker.nextSaveFile = redactedOut;
        backend.saveDocumentPdfAs();
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 5000);
        QCOMPARE(pdfPageCount(redactedOut), 4);
        const QHash<int, QString> redTexts = Archiver::extractPdfPagesText(redactedOut, 4);
        QVERIFY(!redTexts.value(1).contains(QStringLiteral("VECTOR_PAGE_ONE")));
        QVERIFY(redTexts.value(3).contains(QStringLiteral("VECTOR_PAGE_TWO")));
        QVERIFY(redTexts.value(4).contains(QStringLiteral("VECTOR_PAGE_THREE")));
    }

    void targetedScanModesAndOverwriteSourcePdf()
    {
        QVERIFY(!Archiver::findExecutable(QStringLiteral("qpdf")).isEmpty());
        QVERIFY(!Archiver::findExecutable(QStringLiteral("pdftotext")).isEmpty());
        QVERIFY(!Archiver::findExecutable(QStringLiteral("pdfinfo")).isEmpty());

        QTemporaryDir cfgDir;
        QTemporaryDir imgDir;
        QVERIFY(cfgDir.isValid() && imgDir.isValid());

        const QString origPdf = createVectorPdf(
            imgDir.filePath(QStringLiteral("contract.pdf")),
            {QStringLiteral("ORIG_PAGE_ALPHA"), QStringLiteral("ORIG_PAGE_BETA")});
        const QString coverScan = createSampleImage(imgDir.filePath(QStringLiteral("cover.png")), QStringLiteral("Cover"));
        const QString rep1 = createSampleImage(imgDir.filePath(QStringLiteral("rep1.png")), QStringLiteral("Rep1"));
        const QString rep2 = createSampleImage(imgDir.filePath(QStringLiteral("rep2.png")), QStringLiteral("Rep2"));
        const QString impBefore = createSampleImage(imgDir.filePath(QStringLiteral("imp_before.png")), QStringLiteral("ImpBefore"));
        const QString impAfter = createSampleImage(imgDir.filePath(QStringLiteral("imp_after.png")), QStringLiteral("ImpAfter"));
        const QString impTail = createSampleImage(imgDir.filePath(QStringLiteral("imp_tail.png")), QStringLiteral("ImpTail"));

        FakeFilePicker picker;
        Backend backend(cfgDir.path(), &picker);
        backend.saveSettings(imgDir.filePath(QStringLiteral("archive")), QString(),
                             QStringLiteral("{date}_{subject}"), false, QStringLiteral("eng"), false,
                             QStringLiteral("auto"), {}, {}, {}, false);
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 5000);
        backend.importLocalFiles({origPdf});
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 5000);
        QCOMPARE(backend.pageCount(), 2);

        // Targeted file import (before & after) + cancelled targeted import must not leak insert index
        picker.nextFiles = {impBefore};
        backend.openImportInsertBefore(1);
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 5000);
        QCOMPARE(backend.pageCount(), 3);
        QCOMPARE(backend.pagesModel().at(1).toMap().value(QStringLiteral("fromPdf")).toBool(), false);
        QCOMPARE(backend.pagesModel().at(2).toMap().value(QStringLiteral("fromPdf")).toBool(), true);

        picker.nextFiles = {impAfter};
        backend.openImportInsertAfter(0);
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 5000);
        QCOMPARE(backend.pageCount(), 4);
        QCOMPARE(backend.pagesModel().at(1).toMap().value(QStringLiteral("fromPdf")).toBool(), false);

        picker.nextFiles.clear();
        backend.openImportInsertBefore(0); // emits cancelled()
        backend.importLocalFiles({impTail});
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 5000);
        QCOMPARE(backend.pageCount(), 5);
        QCOMPARE(backend.pagesModel().at(0).toMap().value(QStringLiteral("fromPdf")).toBool(), true);
        QCOMPARE(backend.pagesModel().at(4).toMap().value(QStringLiteral("fromPdf")).toBool(), false);

        // Undo back to original 2 PDF pages cleanly
        backend.undo();
        backend.undo();
        backend.undo();
        QCOMPARE(backend.pageCount(), 2);

        // Splitting into >1 document disables direct Overwrite Original guard
        QVERIFY(backend.canOverwriteSourcePdf());
        backend.toggleSplitAtPage(1);
        QVERIFY(!backend.canOverwriteSourcePdf());
        backend.clearAllSplits();
        QVERIFY(backend.canOverwriteSourcePdf());

        // Mode 1: InsertBefore index 0 -> [coverScan, ORIG_P1, ORIG_P2]
        backend.simulateTargetedScanForTesting({coverScan}, 1, 0);
        QCOMPARE(backend.pageCount(), 3);
        QCOMPARE(backend.pagesModel().at(0).toMap().value(QStringLiteral("fromPdf")).toBool(), false);
        QCOMPARE(backend.pagesModel().at(1).toMap().value(QStringLiteral("fromPdf")).toBool(), true);

        // Mode 3: ReplacePage index 1 with 2 ADF pages -> [coverScan, rep1, rep2, ORIG_P2]; 1 undo restores 3 pages
        backend.simulateTargetedScanForTesting({rep1, rep2}, 3, 1);
        QCOMPARE(backend.pageCount(), 4);
        QCOMPARE(backend.pagesModel().at(1).toMap().value(QStringLiteral("fromPdf")).toBool(), false);
        QCOMPARE(backend.pagesModel().at(2).toMap().value(QStringLiteral("fromPdf")).toBool(), false);
        QCOMPARE(backend.pagesModel().at(3).toMap().value(QStringLiteral("fromPdf")).toBool(), true);

        backend.undo();
        QCOMPARE(backend.pageCount(), 3);
        QCOMPARE(backend.pagesModel().at(1).toMap().value(QStringLiteral("fromPdf")).toBool(), true);

        // Overwrite original PDF on disk with 3 pages
        backend.overwriteSourcePdf();
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 5000);
        QVERIFY2(backend.errorMessage().isEmpty(), qPrintable(backend.errorMessage()));
        QVERIFY(!backend.hasUnsavedWork());
        QCOMPARE(pdfPageCount(origPdf), 3);
        const QHash<int, QString> savedTexts3 = Archiver::extractPdfPagesText(origPdf, 3);
        QVERIFY(savedTexts3.value(2).contains(QStringLiteral("ORIG_PAGE_ALPHA")));
        QVERIFY(savedTexts3.value(3).contains(QStringLiteral("ORIG_PAGE_BETA")));

        // Undo removing coverScan and overwrite original again -> immutable snapshot keeps ORIG_P1/P2 intact!
        backend.undo();
        QCOMPARE(backend.pageCount(), 2);
        backend.overwriteSourcePdf();
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 5000);
        QCOMPARE(pdfPageCount(origPdf), 2);
        const QHash<int, QString> savedTexts2 = Archiver::extractPdfPagesText(origPdf, 2);
        QVERIFY(savedTexts2.value(1).contains(QStringLiteral("ORIG_PAGE_ALPHA")));
        QVERIFY(savedTexts2.value(2).contains(QStringLiteral("ORIG_PAGE_BETA")));
    }

    void sessionRecoveryPreservesPdfProvenance()
    {
        QVERIFY(!Archiver::findExecutable(QStringLiteral("qpdf")).isEmpty());
        QVERIFY(!Archiver::findExecutable(QStringLiteral("pdftotext")).isEmpty());

        QTemporaryDir cfgDir;
        QTemporaryDir imgDir;
        QVERIFY(cfgDir.isValid() && imgDir.isValid());

        const QString origPdf = createVectorPdf(
            imgDir.filePath(QStringLiteral("session_orig.pdf")),
            {QStringLiteral("SESSION_VEC_ONE"), QStringLiteral("SESSION_VEC_TWO")});
        const QString midScan = createSampleImage(imgDir.filePath(QStringLiteral("mid.png")), QStringLiteral("Mid"));

        FakeFilePicker picker;
        {
            Backend b1(cfgDir.path(), &picker);
            b1.saveSettings(imgDir.filePath(QStringLiteral("archive")), QString(),
                            QStringLiteral("{date}_{subject}"), false, QStringLiteral("eng"), false,
                            QStringLiteral("auto"), {}, {}, {}, false);
            QTRY_VERIFY_WITH_TIMEOUT(!b1.busy(), 5000);
            b1.importLocalFiles({origPdf});
            QTRY_VERIFY_WITH_TIMEOUT(!b1.busy(), 5000);
            b1.simulateTargetedScanForTesting({midScan}, 2, 0);
            QCOMPARE(b1.pageCount(), 3);
            QVERIFY(b1.hasUnsavedWork());
            b1.saveSessionNowForTesting();
        }

        Backend b2(cfgDir.path(), &picker);
        QVERIFY(b2.hasRecoverableSession());
        QCOMPARE(b2.recoverablePageCount(), 3);
        b2.restoreRecoverableSession();
        QVERIFY(!b2.hasRecoverableSession());
        QCOMPARE(b2.pageCount(), 3);
        QCOMPARE(b2.editableSourcePdf(), QFileInfo(origPdf).absoluteFilePath());
        QVERIFY(b2.canOverwriteSourcePdf());

        const QVariantList m = b2.pagesModel();
        QVERIFY(m.at(0).toMap().value(QStringLiteral("fromPdf")).toBool());
        QVERIFY(m.at(0).toMap().value(QStringLiteral("isLosslessPdf")).toBool());
        QVERIFY(!m.at(1).toMap().value(QStringLiteral("fromPdf")).toBool());
        QVERIFY(m.at(2).toMap().value(QStringLiteral("fromPdf")).toBool());
        QVERIFY(m.at(2).toMap().value(QStringLiteral("isLosslessPdf")).toBool());

        const QString recoveredOut = imgDir.filePath(QStringLiteral("recovered_out.pdf"));
        picker.nextSaveFile = recoveredOut;
        b2.saveDocumentPdfAs();
        QTRY_VERIFY_WITH_TIMEOUT(!b2.busy(), 5000);
        QCOMPARE(pdfPageCount(recoveredOut), 3);
        const QHash<int, QString> recTexts = Archiver::extractPdfPagesText(recoveredOut, 3);
        QVERIFY(recTexts.value(1).contains(QStringLiteral("SESSION_VEC_ONE")));
        QVERIFY(recTexts.value(3).contains(QStringLiteral("SESSION_VEC_TWO")));
    }

    void bookletOneShotScanDoesNotPolluteSettings()
    {
        const QList<ScanProfile> builtins = AppSettings::builtInScanProfiles();
        QCOMPARE(builtins.size(), 3);
        for (const ScanProfile &p : builtins)
            QVERIFY(p.id != QStringLiteral("booklet"));

        QTemporaryDir cfgDir;
        QTemporaryDir imgDir;
        QVERIFY(cfgDir.isValid() && imgDir.isValid());
        FakeFilePicker picker;
        Backend backend(cfgDir.path(), &picker);
        backend.saveSettings(imgDir.filePath(QStringLiteral("archive")), QString(),
                             QStringLiteral("{date}_{subject}"), false, QStringLiteral("eng"), false,
                             QStringLiteral("auto"), {}, {}, {}, false);
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 5000);

        ScannerDevice dev;
        dev.id = QStringLiteral("mock:adf");
        dev.name = QStringLiteral("MockADF");
        dev.displayLabel = QStringLiteral("MockADF");

        // 1. Hardware Duplex ADF (picks ADF + hw duplex + 300 DPI + safe processing overrides)
        ScannerOptions hwDupOpts;
        hwDupOpts.hasFlatbed = true;
        hwDupOpts.hasAdf = true;
        hwDupOpts.hasHardwareDuplex = true;
        hwDupOpts.adfOption = QStringLiteral("ADF Front");
        hwDupOpts.adfDuplexOption = QStringLiteral("ADF Duplex");
        hwDupOpts.flatbedOption = QStringLiteral("Flatbed");
        hwDupOpts.supportsColor = true;
        hwDupOpts.supportsGray = true;
        hwDupOpts.resolutions = {150, 300, 600};
        backend.setScannersForTesting({dev}, hwDupOpts);

        // Configure user settings with Document profile + customized options that MUST remain untouched
        backend.applyScanProfile(QStringLiteral("document"));
        backend.setScanSource(QStringLiteral("Flatbed"));
        backend.setScanDpi(150);
        backend.setAutoCrop(true);
        backend.setSkipBlankPages(true);
        backend.setDefaultEnhanceMode(QStringLiteral("document"));
        backend.setManualDuplexMode(false);
        const QString savedProfile = backend.activeScanProfileId();

        const QVariantMap hwSpec = backend.resolveBookletScanParamsForTesting();
        QCOMPARE(hwSpec.value(QStringLiteral("useAdf")).toBool(), true);
        QCOMPARE(hwSpec.value(QStringLiteral("useHwDuplex")).toBool(), true);
        QCOMPARE(hwSpec.value(QStringLiteral("scanningDuplexFronts")).toBool(), false);
        QCOMPARE(hwSpec.value(QStringLiteral("dpi")).toInt(), 300);
        QCOMPARE(hwSpec.value(QStringLiteral("autoDeskew")).toBool(), true);
        QCOMPARE(hwSpec.value(QStringLiteral("autoCrop")).toBool(), false);
        QCOMPARE(hwSpec.value(QStringLiteral("skipBlankPages")).toBool(), false);
        QCOMPARE(hwSpec.value(QStringLiteral("enhanceMode")).toString(), QStringLiteral("none"));

        // 2. Simplex ADF with non-300 resolutions (clamps to nearest -> 200 DPI, 2-step manual duplex)
        ScannerOptions simplexAdfOpts = hwDupOpts;
        simplexAdfOpts.hasHardwareDuplex = false;
        simplexAdfOpts.adfDuplexOption.clear();
        simplexAdfOpts.resolutions = {200, 600};
        backend.setScannersForTesting({dev}, simplexAdfOpts);
        const QVariantMap simSpec = backend.resolveBookletScanParamsForTesting();
        QCOMPARE(simSpec.value(QStringLiteral("useAdf")).toBool(), true);
        QCOMPARE(simSpec.value(QStringLiteral("useHwDuplex")).toBool(), false);
        QCOMPARE(simSpec.value(QStringLiteral("scanningDuplexFronts")).toBool(), true);
        QCOMPARE(simSpec.value(QStringLiteral("dpi")).toInt(), 200);

        // 3. Flatbed-only fallback
        ScannerOptions fbOnlyOpts = hwDupOpts;
        fbOnlyOpts.hasAdf = false;
        backend.setScannersForTesting({dev}, fbOnlyOpts);
        const QVariantMap fbSpec = backend.resolveBookletScanParamsForTesting();
        QCOMPARE(fbSpec.value(QStringLiteral("useAdf")).toBool(), false);
        QCOMPARE(fbSpec.value(QStringLiteral("useHwDuplex")).toBool(), false);
        QCOMPARE(fbSpec.value(QStringLiteral("scanningDuplexFronts")).toBool(), false);

        // 4. Simulate one-shot booklet scan with a blank back side & small inner box on front:
        //    must keep the blank back, use "none" enhance mode, emit bookletScanReady, and never mutate m_settings.
        QImage sheetFront(1100, 850, QImage::Format_RGB32);
        sheetFront.fill(QColor(25, 25, 28));
        {
            QPainter p(&sheetFront);
            p.fillRect(100, 80, 900, 690, Qt::white);
            p.setPen(Qt::black);
            p.setFont(QFont(QStringLiteral("Sans"), 22));
            for (int r = 0; r < 6; ++r)
                p.drawText(600, 180 + r * 70, QStringLiteral("BOOKLET COVER LINE %1").arg(r + 1));
            p.end();
        }
        QImage blankBack(1100, 850, QImage::Format_RGB32);
        blankBack.fill(Qt::white);

        const QString frontPath = imgDir.filePath(QStringLiteral("booklet_scan_f.png"));
        const QString blankPath = imgDir.filePath(QStringLiteral("booklet_scan_b.png"));
        QVERIFY(sheetFront.save(frontPath, "PNG"));
        QVERIFY(blankBack.save(blankPath, "PNG"));

        QSignalSpy readySpy(&backend, &Backend::bookletScanReady);
        backend.simulateBookletScanForTesting({frontPath, blankPath});
        QTRY_VERIFY_WITH_TIMEOUT(readySpy.count() == 1, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 5000);

        QCOMPARE(backend.pageCount(), 2);
        QCOMPARE(backend.bookletScanActive(), false);
        QCOMPARE(backend.preOcrReadyCount(), 0);
        QCOMPARE(backend.preOcrBusy(), false);
        for (int i = 0; i < 2; ++i) {
            backend.selectPage(i);
            QCOMPARE(backend.selectedPageEnhanceMode(), QStringLiteral("none"));
            QCOMPARE(backend.selectedPageHasCrop(), false);
        }

        // Verify user's persisted scan settings stayed 100% untouched
        QCOMPARE(backend.activeScanProfileId(), savedProfile);
        QCOMPARE(backend.scanSource(), QStringLiteral("Flatbed"));
        QCOMPARE(backend.scanDpi(), 150);
        QCOMPARE(backend.autoCrop(), true);
        QCOMPARE(backend.skipBlankPages(), true);
        QCOMPARE(backend.defaultEnhanceMode(), QStringLiteral("document"));
        QCOMPARE(backend.manualDuplexMode(), false);
    }

    void bookletImpositionMathAndEdgeCases()
    {
        BookletOptions opts;
        for (int badCount : {0, 1, 3, -2, 5})
            QVERIFY(PageEnhancer::computeBookletPlan(badCount, opts).isEmpty());

        struct ExpectedHalf {
            int sourceIndex;
            bool rightHalf;
            bool isBackSide;
        };
        auto verifyPlan = [](const QList<BookletHalfSpec> &plan, const QList<ExpectedHalf> &expected) {
            QCOMPARE(plan.size(), expected.size());
            for (int i = 0; i < expected.size(); ++i) {
                QCOMPARE(plan.at(i).outputPageNumber, i + 1);
                QCOMPARE(plan.at(i).sourceIndex, expected.at(i).sourceIndex);
                QCOMPARE(plan.at(i).rightHalf, expected.at(i).rightHalf);
                QCOMPARE(plan.at(i).isBackSide, expected.at(i).isBackSide);
            }
        };

        // N=1 (2 sides -> 4 pages), Duplex LTR
        verifyPlan(PageEnhancer::computeBookletPlan(2, opts), {
            {0, true, false}, {1, false, true}, {1, true, true}, {0, false, false}
        });

        // N=2 (4 sides -> 8 pages), Duplex LTR
        verifyPlan(PageEnhancer::computeBookletPlan(4, opts), {
            {0, true, false}, {1, false, true},
            {2, true, false}, {3, false, true},
            {3, true, true},  {2, false, false},
            {1, true, true},  {0, false, false}
        });

        // N=3 (6 sides -> 12 pages), Duplex LTR
        verifyPlan(PageEnhancer::computeBookletPlan(6, opts), {
            {0, true, false}, {1, false, true},
            {2, true, false}, {3, false, true},
            {4, true, false}, {5, false, true},
            {5, true, true},  {4, false, false},
            {3, true, true},  {2, false, false},
            {1, true, true},  {0, false, false}
        });

        // N=2 Duplex RTL
        BookletOptions rtlOpts = opts;
        rtlOpts.rtl = true;
        verifyPlan(PageEnhancer::computeBookletPlan(4, rtlOpts), {
            {0, false, false}, {1, true, true},
            {2, false, false}, {3, true, true},
            {3, false, true},  {2, true, false},
            {1, false, true},  {0, true, false}
        });

        // N=2 Center -> Outer
        BookletOptions centerFirst = opts;
        centerFirst.outerFirst = false;
        verifyPlan(PageEnhancer::computeBookletPlan(4, centerFirst), {
            {2, true, false}, {3, false, true},
            {0, true, false}, {1, false, true},
            {1, true, true},  {0, false, false},
            {3, true, true},  {2, false, false}
        });

        // N=1 Swap Front / Back
        BookletOptions swapped = opts;
        swapped.swapFrontBack = true;
        verifyPlan(PageEnhancer::computeBookletPlan(2, swapped), {
            {1, true, false}, {0, false, true}, {0, true, true}, {1, false, false}
        });

        // N=3 Two-Pass Simplex (reverseBackPass = true)
        BookletOptions simplexRev = opts;
        simplexRev.duplex = false;
        simplexRev.reverseBackPass = true;
        verifyPlan(PageEnhancer::computeBookletPlan(6, simplexRev), {
            {0, true, false}, {5, false, true},
            {1, true, false}, {4, false, true},
            {2, true, false}, {3, false, true},
            {3, true, true},  {2, false, false},
            {4, true, true},  {1, false, false},
            {5, true, true},  {0, false, false}
        });

        // N=3 Two-Pass Simplex (reverseBackPass = false)
        BookletOptions simplexFwd = simplexRev;
        simplexFwd.reverseBackPass = false;
        verifyPlan(PageEnhancer::computeBookletPlan(6, simplexFwd), {
            {0, true, false}, {3, false, true},
            {1, true, false}, {4, false, true},
            {2, true, false}, {5, false, true},
            {5, true, true},  {2, false, false},
            {4, true, true},  {1, false, false},
            {3, true, true},  {0, false, false}
        });

        // Off-center splitRatio mirrors on back side; front/back rotations preserved
        BookletOptions offsetOpts = opts;
        offsetOpts.splitRatio = 0.54;
        offsetOpts.frontRotation = 90;
        offsetOpts.backRotation = 270;
        const QList<BookletHalfSpec> offsetPlan = PageEnhancer::computeBookletPlan(4, offsetOpts);
        QCOMPARE(offsetPlan.size(), 8);
        for (const BookletHalfSpec &spec : offsetPlan) {
            if (spec.isBackSide) {
                QCOMPARE(spec.extraRotation, 270);
                QVERIFY(qAbs(spec.splitRatio - 0.46) < 1e-6);
            } else {
                QCOMPARE(spec.extraRotation, 90);
                QVERIFY(qAbs(spec.splitRatio - 0.54) < 1e-6);
            }
        }

        // Pixel-level splitting, gutter trim, short-edge 90/270 rotation & off-center crease
        auto makeUprightSpread = [](int width, int height, int creaseX, int creaseWidth,
                                    const QColor &leftMarker, const QColor &rightMarker) {
            QImage img(width, height, QImage::Format_RGB32);
            img.fill(Qt::white);
            QPainter p(&img);
            p.fillRect(40, 20, 40, 40, leftMarker);
            p.fillRect(creaseX + 40, 20, 40, 40, rightMarker);
            p.fillRect(creaseX - creaseWidth / 2, 0, creaseWidth, height, QColor(240, 20, 20));
            p.end();
            return img;
        };
        auto hasRedCrease = [](const QImage &img) {
            for (int y = 0; y < img.height(); y += 4) {
                for (int x = 0; x < img.width(); ++x) {
                    const QColor c = img.pixelColor(x, y);
                    if (c.red() > 200 && c.green() < 60 && c.blue() < 60)
                        return true;
                }
            }
            return false;
        };

        const QImage frontUpright = makeUprightSpread(1100, 850, 550, 16, QColor(0, 0, 220), QColor(0, 180, 0));
        const QImage backUpright = makeUprightSpread(1100, 850, 550, 16, QColor(220, 140, 0), QColor(140, 0, 200));
        // Short-edge duplex feed at 100 DPI (850x1100): Front needs +90 CW, Back needs +270 CW
        QTransform rot270;
        rot270.rotate(270);
        QTransform rot90;
        rot90.rotate(90);
        const QImage frontPortrait = frontUpright.transformed(rot270);
        const QImage backPortrait = backUpright.transformed(rot90);
        QCOMPARE(frontPortrait.size(), QSize(850, 1100));
        QCOMPARE(backPortrait.size(), QSize(850, 1100));

        const QImage fLeft = PageEnhancer::splitBookletHalfImage(frontPortrait, 90, false, 0.5, 6.0, 100);
        const QImage fRight = PageEnhancer::splitBookletHalfImage(frontPortrait, 90, true, 0.5, 6.0, 100);
        const QImage bLeft = PageEnhancer::splitBookletHalfImage(backPortrait, 270, false, 0.5, 6.0, 100);
        const QImage bRight = PageEnhancer::splitBookletHalfImage(backPortrait, 270, true, 0.5, 6.0, 100);
        for (const QImage &half : {fLeft, fRight, bLeft, bRight}) {
            QVERIFY(!half.isNull());
            QVERIFY(half.width() < half.height());
            QCOMPARE(half.height(), 850);
            QVERIFY(qAbs(half.width() - 538) <= 2);
            QVERIFY(!hasRedCrease(half));
        }
        QVERIFY(fLeft.pixelColor(55, 40).blue() > 180 && fLeft.pixelColor(55, 40).red() < 40);
        QVERIFY(fRight.pixelColor(35, 40).green() > 140 && fRight.pixelColor(35, 40).red() < 40);
        QVERIFY(bLeft.pixelColor(55, 40).red() > 180 && bLeft.pixelColor(55, 40).green() > 100);
        QVERIFY(bRight.pixelColor(35, 40).red() > 100 && bRight.pixelColor(35, 40).blue() > 160);

        // Off-center split (0.54 on Front -> x=594, mirrored 0.46 on Back -> x=506)
        const QImage frontOff = makeUprightSpread(1100, 850, 594, 16, QColor(0, 0, 220), QColor(0, 180, 0)).transformed(rot270);
        const QImage backOff = makeUprightSpread(1100, 850, 506, 16, QColor(220, 140, 0), QColor(140, 0, 200)).transformed(rot90);
        const QImage fOffL = PageEnhancer::splitBookletHalfImage(frontOff, 90, false, 0.54, 6.0, 100);
        const QImage fOffR = PageEnhancer::splitBookletHalfImage(frontOff, 90, true, 0.54, 6.0, 100);
        const QImage bOffL = PageEnhancer::splitBookletHalfImage(backOff, 270, false, 0.46, 6.0, 100);
        const QImage bOffR = PageEnhancer::splitBookletHalfImage(backOff, 270, true, 0.46, 6.0, 100);
        QVERIFY(fOffL.width() > fOffR.width());
        QVERIFY(bOffL.width() < bOffR.width());
        QVERIFY(!hasRedCrease(fOffL) && !hasRedCrease(fOffR));
        QVERIFY(!hasRedCrease(bOffL) && !hasRedCrease(bOffR));

        // Orientation detection heuristic + optional Tesseract OSD
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString pFront = dir.filePath(QStringLiteral("p_front.png"));
        const QString pBack = dir.filePath(QStringLiteral("p_back.png"));
        const QString lFront = dir.filePath(QStringLiteral("l_front.png"));
        const QString lBack = dir.filePath(QStringLiteral("l_back.png"));
        QVERIFY(frontPortrait.save(pFront, "PNG"));
        QVERIFY(backPortrait.save(pBack, "PNG"));
        QVERIFY(frontUpright.save(lFront, "PNG"));
        QVERIFY(backUpright.save(lBack, "PNG"));

        const BookletDetectionResult heurPort =
            PageEnhancer::detectBookletOptions(pFront, 0, 0.0, {}, pBack, 0, 0.0, {}, false);
        QVERIFY(heurPort.isPortraitSource);
        QVERIFY(!heurPort.usedOsd);
        QCOMPARE(heurPort.frontRotation, 90);
        QCOMPARE(heurPort.backRotation, 270);

        const BookletDetectionResult heurLand =
            PageEnhancer::detectBookletOptions(lFront, 0, 0.0, {}, lBack, 0, 0.0, {}, false);
        QVERIFY(!heurLand.isPortraitSource);
        QVERIFY(!heurLand.usedOsd);
        QCOMPARE(heurLand.frontRotation, 0);
        QCOMPARE(heurLand.backRotation, 0);

        if (!Archiver::findExecutable(QStringLiteral("tesseract")).isEmpty() &&
            QFileInfo::exists(QStringLiteral("/usr/share/tessdata/osd.traineddata"))) {
            auto makeTextSpread = [](const QString &headline) {
                QImage img(1100, 850, QImage::Format_RGB32);
                img.fill(Qt::white);
                QPainter p(&img);
                p.setPen(Qt::black);
                p.setFont(QFont(QStringLiteral("Sans"), 26));
                for (int r = 0; r < 11; ++r) {
                    p.drawText(60, 75 + r * 65,
                               QStringLiteral("%1 CREDIT CARD BENEFITS POLICY TERMS %2").arg(headline).arg(r + 1));
                }
                p.end();
                return img;
            };
            const QString osdFront = dir.filePath(QStringLiteral("osd_front.png"));
            const QString osdBack = dir.filePath(QStringLiteral("osd_back.png"));
            QVERIFY(makeTextSpread(QStringLiteral("OUTER")).transformed(rot90).save(osdFront, "PNG"));
            QVERIFY(makeTextSpread(QStringLiteral("INNER")).transformed(rot270).save(osdBack, "PNG"));

            const BookletDetectionResult osdRes =
                PageEnhancer::detectBookletOptions(osdFront, 0, 0.0, {}, osdBack, 0, 0.0, {}, true);
            QVERIFY(osdRes.isPortraitSource);
            QVERIFY(osdRes.usedOsd);
            QCOMPARE(osdRes.frontRotation, 270);
            QCOMPARE(osdRes.backRotation, 90);
        }
    }

    void backendBookletUnfoldUndoAndDocScoping()
    {
        QTemporaryDir cfgDir;
        QTemporaryDir imgDir;
        QVERIFY(cfgDir.isValid() && imgDir.isValid());

        FakeFilePicker picker;
        Backend backend(cfgDir.path(), &picker);
        backend.saveSettings(imgDir.filePath(QStringLiteral("archive")), QString(),
                             QStringLiteral("{date}_{subject}"), false, QStringLiteral("eng"), false,
                             QStringLiteral("auto"), {}, {}, {}, false);
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 5000);

        auto drawHalfContent = [](QPainter &p, int xOff, const QColor &marker, bool blank, const QString &label) {
            if (blank)
                return;
            p.fillRect(xOff + 40, 40, 60, 60, marker);
            p.setPen(Qt::black);
            p.setFont(QFont(QStringLiteral("Sans"), 22));
            for (int i = 0; i < 6; ++i)
                p.drawText(xOff + 60, 200 + i * 70, QStringLiteral("%1 Policy Clause %2").arg(label).arg(i + 1));
        };

        auto saveSpread = [&](const QString &name, const QColor &leftC, bool leftBlank, const QString &leftLbl,
                              const QColor &rightC, bool rightBlank, const QString &rightLbl, int needsRotCW) {
            QImage img(1100, 850, QImage::Format_RGB32);
            img.fill(Qt::white);
            QPainter p(&img);
            drawHalfContent(p, 0, leftC, leftBlank, leftLbl);
            drawHalfContent(p, 550, rightC, rightBlank, rightLbl);
            p.end();
            // Rotate the opposite way so applying needsRotCW restores upright orientation
            const int prepRot = (360 - needsRotCW) % 360;
            QTransform tr;
            tr.rotate(prepRot);
            const QString outPath = imgDir.filePath(name);
            return img.transformed(tr).save(outPath, "PNG") ? outPath : QString();
        };

        auto saveSingle = [&](const QString &name, const QColor &marker, const QString &label) {
            QImage img(850, 1100, QImage::Format_RGB32);
            img.fill(Qt::white);
            QPainter p(&img);
            p.fillRect(40, 40, 60, 60, marker);
            p.setPen(Qt::black);
            p.setFont(QFont(QStringLiteral("Sans"), 22));
            p.drawText(60, 220, label);
            p.end();
            const QString outPath = imgDir.filePath(name);
            return img.save(outPath, "PNG") ? outPath : QString();
        };

        const QColor cCover(0, 200, 220);
        const QColor cP1(220, 30, 30);
        const QColor cP3(30, 180, 30);
        const QColor cP4(30, 60, 220);
        const QColor cP5(0, 170, 170);
        const QColor cP6(160, 40, 200);
        const QColor cP7(220, 140, 0);
        const QColor cReceipt(210, 40, 160);

        const QString pCover = saveSingle(QStringLiteral("cover.png"), cCover, QStringLiteral("Cover"));
        // Sheet 0 Outer (Front): Left=P8(blank), Right=P1(red); needs +90 CW
        const QString s0Front = saveSpread(QStringLiteral("s0_f.png"), Qt::white, true, QStringLiteral("P8"),
                                           cP1, false, QStringLiteral("P1"), 90);
        // Sheet 0 Inner (Back): Left=P2(blank, preserved!), Right=P7(orange); needs +270 CW
        const QString s0Back = saveSpread(QStringLiteral("s0_b.png"), Qt::white, true, QStringLiteral("P2"),
                                          cP7, false, QStringLiteral("P7"), 270);
        // Sheet 1 Outer (Front): Left=P6(purple), Right=P3(green); needs +90 CW
        const QString s1Front = saveSpread(QStringLiteral("s1_f.png"), cP6, false, QStringLiteral("P6"),
                                           cP3, false, QStringLiteral("P3"), 90);
        // Sheet 1 Inner (Back): Left=P4(blue), Right=P5(teal); needs +270 CW
        const QString s1Back = saveSpread(QStringLiteral("s1_b.png"), cP4, false, QStringLiteral("P4"),
                                          cP5, false, QStringLiteral("P5"), 270);
        const QString pReceipt = saveSingle(QStringLiteral("receipt.png"), cReceipt, QStringLiteral("Receipt"));
        QVERIFY(!pCover.isEmpty() && !s0Front.isEmpty() && !s0Back.isEmpty() &&
                !s1Front.isEmpty() && !s1Back.isEmpty() && !pReceipt.isEmpty());

        backend.addPageImagesForTesting({pCover, s0Front, s0Back, s1Front, s1Back, pReceipt}, 100);
        backend.toggleSplitAtPage(1);
        backend.toggleSplitAtPage(5);
        QCOMPARE(backend.documentCount(), 3);

        // Odd / single-page doc cannot unfold
        backend.selectPage(0);
        QCOMPARE(backend.canUnfoldBooklet(), false);
        QCOMPARE(backend.bookletPreviewState({}).value(QStringLiteral("valid")).toBool(), false);

        // Active booklet document (Doc 1, pages 1..4)
        backend.selectPage(1);
        backend.setSubject(QStringLiteral("Auto Policy"));
        QCOMPARE(backend.activeDocumentIndex(), 1);
        QCOMPARE(backend.activeDocPageCount(), 4);
        QCOMPARE(backend.canUnfoldBooklet(), true);

        const QVariantMap defaults = backend.detectBookletDefaults(false);
        QCOMPARE(defaults.value(QStringLiteral("duplex")).toBool(), true);
        QCOMPARE(defaults.value(QStringLiteral("outerFirst")).toBool(), true);
        QCOMPARE(defaults.value(QStringLiteral("rtl")).toBool(), false);
        QCOMPARE(defaults.value(QStringLiteral("removeTrailingBlanks")).toBool(), true);
        QCOMPARE(defaults.value(QStringLiteral("frontRotation")).toInt(), 90);
        QCOMPARE(defaults.value(QStringLiteral("backRotation")).toInt(), 270);

        const QVariantMap prev = backend.bookletPreviewState(defaults);
        QVERIFY(prev.value(QStringLiteral("valid")).toBool());
        QCOMPARE(prev.value(QStringLiteral("sheetCount")).toInt(), 2);
        QCOMPARE(prev.value(QStringLiteral("outputPageCount")).toInt(), 8);
        const QString sheet1FrontUrl = prev.value(QStringLiteral("sheet1FrontUrl")).toString();
        const QString sheet1BackUrl = prev.value(QStringLiteral("sheet1BackUrl")).toString();
        QVERIFY(sheet1FrontUrl.startsWith(QStringLiteral("image://page/")));
        QVERIFY(sheet1BackUrl.startsWith(QStringLiteral("image://page/")));

        auto requestProviderImg = [&](const QString &url, const QSize &req = {}) {
            QSize sz;
            return backend.imageProvider()->requestImage(url.mid(QStringLiteral("image://page/").size()), &sz, req);
        };
        const QImage spreadPrevImg = requestProviderImg(sheet1FrontUrl);
        QVERIFY(!spreadPrevImg.isNull());
        QCOMPARE(spreadPrevImg.size(), QSize(1100, 850));

        const QVariantList corners = prev.value(QStringLiteral("cornerPages")).toList();
        QCOMPARE(corners.size(), 4);
        QCOMPARE(corners.at(0).toMap().value(QStringLiteral("pageNumber")).toInt(), 1);
        QCOMPARE(corners.at(1).toMap().value(QStringLiteral("pageNumber")).toInt(), 2);
        QCOMPARE(corners.at(2).toMap().value(QStringLiteral("pageNumber")).toInt(), 7);
        QCOMPARE(corners.at(3).toMap().value(QStringLiteral("pageNumber")).toInt(), 8);
        const QImage cornerP1 = requestProviderImg(corners.at(0).toMap().value(QStringLiteral("url")).toString(), QSize(640, 640));
        const QImage cornerP7 = requestProviderImg(corners.at(2).toMap().value(QStringLiteral("url")).toString(), QSize(640, 640));
        QVERIFY(!cornerP1.isNull() && !cornerP7.isNull());
        QVERIFY(cornerP1.width() < cornerP1.height());
        QVERIFY(cornerP7.width() < cornerP7.height());

        // Execute Unfold & Reorder (re-arms background OCR / AI prefetch pipeline for unfolded pages)
        QSignalSpy preOcrSpy(&backend, &Backend::preOcrChanged);
        backend.unfoldBooklet(defaults);
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 10000);
        QVERIFY(preOcrSpy.count() >= 1);

        // Doc 0 (1 page) + Doc 1 (7 pages: P1..P7, blank P2 kept, blank P8 trimmed) + Doc 2 (1 page) = 9
        QCOMPARE(backend.documentCount(), 3);
        QCOMPARE(backend.pageCount(), 9);
        QCOMPARE(backend.activeDocumentIndex(), 1);
        QCOMPARE(backend.activeDocPageCount(), 7);
        QCOMPARE(backend.subject(), QStringLiteral("Auto Policy"));

        auto checkPageColor = [&](int pageIdx, const QColor &expected, int minSize) {
            const QVariantMap row = backend.pagesModel().at(pageIdx).toMap();
            const QImage img = requestProviderImg(row.value(QStringLiteral("imageUrl")).toString());
            QVERIFY(!img.isNull());
            QVERIFY(img.width() < img.height());
            QVERIFY(img.width() >= minSize);
            const QColor c = img.pixelColor(60, 60);
            QVERIFY2(qAbs(c.red() - expected.red()) < 25 &&
                     qAbs(c.green() - expected.green()) < 25 &&
                     qAbs(c.blue() - expected.blue()) < 25,
                     qPrintable(QStringLiteral("Page %1 got rgb(%2,%3,%4)")
                                    .arg(pageIdx).arg(c.red()).arg(c.green()).arg(c.blue())));
        };

        checkPageColor(0, cCover, 800);
        checkPageColor(1, cP1, 500);
        // Page index 2 is blank inside front cover P2 (must be white!)
        checkPageColor(2, Qt::white, 500);
        checkPageColor(3, cP3, 500);
        checkPageColor(4, cP4, 500);
        checkPageColor(5, cP5, 500);
        checkPageColor(6, cP6, 500);
        checkPageColor(7, cP7, 500);
        checkPageColor(8, cReceipt, 800);

        // Verify exported PDF preserves half-sheet physical dimensions (~396x612 pts = 5.5x8.5 in at 100 DPI)
        backend.selectPage(1);
        const QString exportedPdf = imgDir.filePath(QStringLiteral("booklet_out.pdf"));
        picker.nextSaveFile = exportedPdf;
        backend.saveDocumentPdfAs();
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 10000);
        QVERIFY2(backend.errorMessage().isEmpty(), qPrintable(backend.errorMessage()));
        QVERIFY(QFileInfo::exists(exportedPdf));
        QCOMPARE(pdfPageCount(exportedPdf), 7);
        const QSizeF pagePts = pdfPageSizePts(exportedPdf);
        QVERIFY2(pagePts.width() > 385.0 && pagePts.width() < 410.0 &&
                 pagePts.height() > 600.0 && pagePts.height() < 625.0,
                 qPrintable(QStringLiteral("Unexpected PDF size %1x%2 pts").arg(pagePts.width()).arg(pagePts.height())));

        // Atomic single-step Undo / Redo
        backend.undo();
        QCOMPARE(backend.documentCount(), 3);
        QCOMPARE(backend.pageCount(), 6);
        QCOMPARE(backend.activeDocumentIndex(), 1);
        QCOMPARE(backend.activeDocPageCount(), 4);
        QCOMPARE(backend.subject(), QStringLiteral("Auto Policy"));

        backend.redo();
        QCOMPARE(backend.documentCount(), 3);
        QCOMPARE(backend.pageCount(), 9);
        QCOMPARE(backend.activeDocumentIndex(), 1);
        QCOMPARE(backend.activeDocPageCount(), 7);
    }

    void bookletUprightOsdMultiSheetFallbackAndOuterCrop()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        auto makeTextSpread = [](int width, int height, const QString &leftTitle, const QString &rightTitle,
                                 bool topHalfOnly = false) {
            QImage img(width, height, QImage::Format_RGB32);
            img.fill(Qt::white);
            QPainter p(&img);
            p.setPen(Qt::black);
            p.setFont(QFont(QStringLiteral("Sans"), width >= 1000 ? 24 : 20));
            const int rows = topHalfOnly ? 5 : 10;
            const int rowH = topHalfOnly ? 55 : (height - 140) / rows;
            for (int r = 0; r < rows; ++r) {
                p.drawText(30, 75 + r * rowH, QStringLiteral("%1 POLICY TERMS %2").arg(leftTitle).arg(r + 1));
                p.drawText(width / 2 + 30, 75 + r * rowH, QStringLiteral("%1 CLAUSE SECTION %2").arg(rightTitle).arg(r + 1));
            }
            p.end();
            return img;
        };

        const bool hasOsd = !Archiver::findExecutable(QStringLiteral("tesseract")).isEmpty() &&
                            QFileInfo::exists(QStringLiteral("/usr/share/tessdata/osd.traineddata"));

        // 1. Portrait 0-degree upright booklet (short half-letter/A5 booklet standing upright)
        //    Pure-C++ projection axis detector must identify 0/0 EVEN WITHOUT OSD (allowOsd=false)!
        const QImage portraitUpright = makeTextSpread(850, 1100, QStringLiteral("COVER"), QStringLiteral("RIGHT"));
        const QString pPath = dir.filePath(QStringLiteral("portrait_upright.png"));
        QVERIFY(portraitUpright.save(pPath, "PNG"));

        const BookletDetectionResult axisUprightDet =
            PageEnhancer::detectBookletOptions(pPath, 0, 0.0, {}, pPath, 0, 0.0, {}, false);
        QVERIFY(axisUprightDet.isPortraitSource);
        QVERIFY(axisUprightDet.confidentAxis);
        QVERIFY(!axisUprightDet.usedOsd);
        QCOMPARE(axisUprightDet.frontRotation, 0);
        QCOMPARE(axisUprightDet.backRotation, 0);

        // Sideways Portrait (Landscape 1100x850 text rotated 270/90) with allowOsd=false
        QTransform rot270;
        rot270.rotate(270);
        QTransform rot90;
        rot90.rotate(90);
        const QString pSidewaysF = dir.filePath(QStringLiteral("portrait_sideways_f.png"));
        const QString pSidewaysB = dir.filePath(QStringLiteral("portrait_sideways_b.png"));
        QVERIFY(makeTextSpread(1100, 850, QStringLiteral("OUTER"), QStringLiteral("COVER")).transformed(rot270).save(pSidewaysF, "PNG"));
        QVERIFY(makeTextSpread(1100, 850, QStringLiteral("INNER"), QStringLiteral("COVER")).transformed(rot90).save(pSidewaysB, "PNG"));
        const BookletDetectionResult axisSidewaysDet =
            PageEnhancer::detectBookletOptions(pSidewaysF, 0, 0.0, {}, pSidewaysB, 0, 0.0, {}, false);
        QVERIFY(axisSidewaysDet.isPortraitSource);
        QVERIFY(axisSidewaysDet.confidentAxis);
        QCOMPARE(axisSidewaysDet.frontRotation, 90);
        QCOMPARE(axisSidewaysDet.backRotation, 270);

        // 2. Multi-sheet fallback when Sheet 0 cover/back is blank and Sheet 1 has text
        QImage blankImg(850, 1100, QImage::Format_RGB32);
        blankImg.fill(Qt::white);
        const QString blankCover = dir.filePath(QStringLiteral("blank_cover.png"));
        const QString blankBack = dir.filePath(QStringLiteral("blank_back.png"));
        QVERIFY(blankImg.save(blankCover, "PNG"));
        QVERIFY(blankImg.save(blankBack, "PNG"));

        const QString innerFront = dir.filePath(QStringLiteral("inner_f.png"));
        const QString innerBack = dir.filePath(QStringLiteral("inner_b.png"));
        QVERIFY(makeTextSpread(850, 1100, QStringLiteral("INNER_A"), QStringLiteral("INNER_B")).save(innerFront, "PNG"));
        QVERIFY(makeTextSpread(850, 1100, QStringLiteral("INNER_C"), QStringLiteral("INNER_D")).save(innerBack, "PNG"));

        const BookletDetectionResult multiAxisNoOsd = PageEnhancer::detectBookletMultiSheet(
            {BookletSampleSide{blankCover, 0, 0.0, {}, 100}, BookletSampleSide{innerFront, 0, 0.0, {}, 100}},
            {BookletSampleSide{blankBack, 0, 0.0, {}, 100}, BookletSampleSide{innerBack, 0, 0.0, {}, 100}},
            false, false);
        QVERIFY(multiAxisNoOsd.isPortraitSource);
        QVERIFY(multiAxisNoOsd.confidentAxis);
        QCOMPARE(multiAxisNoOsd.frontRotation, 0);
        QCOMPARE(multiAxisNoOsd.backRotation, 0);

        if (hasOsd) {
            const BookletDetectionResult uprightDet =
                PageEnhancer::detectBookletOptions(pPath, 0, 0.0, {}, pPath, 0, 0.0, {}, true);
            QVERIFY(uprightDet.isPortraitSource);
            QCOMPARE(uprightDet.frontRotation, 0);
            QCOMPARE(uprightDet.backRotation, 0);

            // Even with allowOsd=true, low-confidence OSD 180 flip on upright text must be rejected!
            const BookletDetectionResult multiDet = PageEnhancer::detectBookletMultiSheet(
                {BookletSampleSide{blankCover, 0, 0.0, {}, 100}, BookletSampleSide{innerFront, 0, 0.0, {}, 100}},
                {BookletSampleSide{blankBack, 0, 0.0, {}, 100}, BookletSampleSide{innerBack, 0, 0.0, {}, 100}},
                true, false);
            QVERIFY(multiDet.isPortraitSource);
            QVERIFY(multiDet.confidentAxis);
            QCOMPARE(multiDet.frontRotation, 0);
            QCOMPARE(multiDet.backRotation, 0);
        }

        // 3a. Explicit manual-rotation outer border auto-crop (detectBookletOuterCrop)
        QImage darkSheet(1100, 850, QImage::Format_RGB32);
        darkSheet.fill(QColor(30, 30, 34));
        {
            QPainter p(&darkSheet);
            p.fillRect(QRect(90, 60, 920, 680), Qt::white);
            p.setPen(Qt::black);
            p.setFont(QFont(QStringLiteral("Sans"), 22));
            for (int r = 0; r < 6; ++r) {
                p.drawText(130, 130 + r * 80, QStringLiteral("LEFT DARK BORDER TEST %1").arg(r + 1));
                p.drawText(600, 130 + r * 80, QStringLiteral("RIGHT DARK BORDER TEST %1").arg(r + 1));
            }
            p.end();
        }
        const QString darkPath = dir.filePath(QStringLiteral("dark_border.png"));
        QVERIFY(darkSheet.save(darkPath, "PNG"));

        const QRectF darkCrop = PageEnhancer::detectBookletOuterCrop(
            {BookletSampleSide{darkPath, 0, 0.0, {}, 100}},
            {BookletSampleSide{darkPath, 0, 0.0, {}, 100}},
            0, 0);
        QVERIFY(PageEnhancer::hasCrop(darkCrop));
        const QImage croppedLeft = PageEnhancer::splitBookletHalfImage(
            darkSheet, 0, false, 0.5, 0.0, 100, darkCrop);
        QVERIFY(!croppedLeft.isNull());
        const QColor topLeftPx = croppedLeft.pixelColor(20, 20);
        QVERIFY2(topLeftPx.red() > 210 && topLeftPx.green() > 210 && topLeftPx.blue() > 210,
                 qPrintable(QStringLiteral("Expected white paper corner after outer trim, got rgb(%1,%2,%3)")
                                .arg(topLeftPx.red()).arg(topLeftPx.green()).arg(topLeftPx.blue())));

        // 3b. Half-height booklet on pure white scanner bed (dead bottom padding removed)
        const QString halfHeightPath = dir.filePath(QStringLiteral("half_height.png"));
        QVERIFY(makeTextSpread(1100, 850, QStringLiteral("SMALL"), QStringLiteral("BOOKLET"), true)
                    .save(halfHeightPath, "PNG"));

        const QRectF padCrop = PageEnhancer::detectBookletOuterCrop(
            {BookletSampleSide{halfHeightPath, 0, 0.0, {}, 100}},
            {BookletSampleSide{halfHeightPath, 0, 0.0, {}, 100}},
            0, 0);
        QVERIFY(PageEnhancer::hasCrop(padCrop));
        QVERIFY2(padCrop.height() < 0.72,
                 qPrintable(QStringLiteral("Expected cropped height < 0.72, got %1").arg(padCrop.height())));

        // 3c. Full-page guard: full-bleed content stays uncropped
        const QString fullSpreadPath = dir.filePath(QStringLiteral("full_spread.png"));
        QVERIFY(makeTextSpread(1100, 850, QStringLiteral("FULL"), QStringLiteral("SHEET"), false)
                    .save(fullSpreadPath, "PNG"));

        const QRectF fullCrop = PageEnhancer::detectBookletOuterCrop(
            {BookletSampleSide{fullSpreadPath, 0, 0.0, {}, 100}},
            {BookletSampleSide{fullSpreadPath, 0, 0.0, {}, 100}},
            0, 0);
        QVERIFY(!PageEnhancer::hasCrop(fullCrop));

        // 4. Multi-sheet Step-1 preview selection & uncropped Step-1 spread vs cropped Step-2 corners
        QTemporaryDir cfgDir;
        QVERIFY(cfgDir.isValid());
        FakeFilePicker picker;
        Backend backend(cfgDir.path(), &picker);
        backend.addPageImagesForTesting({blankCover, blankBack, innerFront, innerBack}, 100);
        QCOMPARE(backend.pageCount(), 4);

        QVariantMap sheet2Opts = backend.detectBookletDefaults(false);
        sheet2Opts.insert(QStringLiteral("previewSheetIndex"), 1);
        sheet2Opts.insert(QStringLiteral("spreadCropRect"), QRectF(0.08, 0.10, 0.84, 0.80));
        sheet2Opts.insert(QStringLiteral("autoCropBorders"), true);

        const QVariantMap prev2 = backend.bookletPreviewState(sheet2Opts);
        QVERIFY(prev2.value(QStringLiteral("valid")).toBool());
        QCOMPARE(prev2.value(QStringLiteral("sheetIndex")).toInt(), 1);
        QCOMPARE(prev2.value(QStringLiteral("sheetCount")).toInt(), 2);
        QCOMPARE(prev2.value(QStringLiteral("sheetFrontLeftPage")).toInt(), 6);
        QCOMPARE(prev2.value(QStringLiteral("sheetFrontRightPage")).toInt(), 3);
        QCOMPARE(prev2.value(QStringLiteral("sheetBackLeftPage")).toInt(), 4);
        QCOMPARE(prev2.value(QStringLiteral("sheetBackRightPage")).toInt(), 5);
        const QString step1FrontUrl = prev2.value(QStringLiteral("sheetFrontUrl")).toString();
        const QString step1BackUrl = prev2.value(QStringLiteral("sheetBackUrl")).toString();
        QVERIFY(step1FrontUrl.contains(QStringLiteral("spreadCrop=none")));
        QVERIFY(step1BackUrl.contains(QStringLiteral("spreadCrop=none")));
        const QVariantList cornerList = prev2.value(QStringLiteral("cornerPages")).toList();
        QCOMPARE(cornerList.size(), 4);
        QVERIFY(!cornerList.first().toMap().value(QStringLiteral("url")).toString().contains(QStringLiteral("spreadCrop=none")));

        // 5. Physical Width x Height (mm) exposed for upright (0 deg) and sideways (90 deg) spreads at 100 DPI
        QVariantMap rot0Opts = sheet2Opts;
        rot0Opts.insert(QStringLiteral("frontRotation"), 0);
        rot0Opts.insert(QStringLiteral("backRotation"), 0);
        const QVariantMap prevRot0 = backend.bookletPreviewState(rot0Opts);
        QVERIFY(qAbs(prevRot0.value(QStringLiteral("sheetFrontWidthMm")).toDouble() - 215.9) < 0.5);
        QVERIFY(qAbs(prevRot0.value(QStringLiteral("sheetFrontHeightMm")).toDouble() - 279.4) < 0.5);
        QVERIFY(qAbs(prevRot0.value(QStringLiteral("sheetBackWidthMm")).toDouble() - 215.9) < 0.5);
        QVERIFY(qAbs(prevRot0.value(QStringLiteral("sheetBackHeightMm")).toDouble() - 279.4) < 0.5);

        QVariantMap rot90Opts = sheet2Opts;
        rot90Opts.insert(QStringLiteral("frontRotation"), 90);
        const QVariantMap prevRot90 = backend.bookletPreviewState(rot90Opts);
        QVERIFY(qAbs(prevRot90.value(QStringLiteral("sheetFrontWidthMm")).toDouble() - 279.4) < 0.5);
        QCOMPARE(qAbs(prevRot90.value(QStringLiteral("sheetFrontHeightMm")).toDouble() - 215.9) < 0.5, true);
    }

    void testBookletSizePresets()
    {
        const QList<BookletSizePreset> presets = PageEnhancer::standardBookletPresets();
        QCOMPARE(presets.size(), 7);

        const QStringList expectedKeys = {
            QStringLiteral("half_letter"),
            QStringLiteral("a5_booklet"),
            QStringLiteral("us_slim_mailer"),
            QStringLiteral("dl_booklet"),
            QStringLiteral("quarter_letter"),
            QStringLiteral("a6_pocket"),
            QStringLiteral("b6_booklet"),
        };
        QSet<QString> seenKeys;
        for (int i = 0; i < presets.size(); ++i) {
            const BookletSizePreset &p = presets.at(i);
            QCOMPARE(p.key, expectedKeys.at(i));
            QVERIFY(!seenKeys.contains(p.key));
            seenKeys.insert(p.key);
            QVERIFY(!p.name.trimmed().isEmpty());
            QVERIFY(!p.standard.trimmed().isEmpty());
            QVERIFY(p.pageWidthMm > 50.0);
            QVERIFY(p.pageHeightMm > 50.0);
            QVERIFY(qAbs(p.spreadWidthMm() - p.pageWidthMm * 2.0) < 0.001);
            QVERIFY(qAbs(p.spreadHeightMm() - p.pageHeightMm) < 0.001);
        }

        const BookletSizePreset halfLetter = PageEnhancer::findBookletPreset(QStringLiteral("half_letter"));
        QCOMPARE(halfLetter.key, QStringLiteral("half_letter"));
        QVERIFY(qAbs(halfLetter.pageWidthMm - 139.7) < 0.05);
        QVERIFY(qAbs(halfLetter.pageHeightMm - 215.9) < 0.05);
        QVERIFY(qAbs(halfLetter.spreadWidthMm() - 279.4) < 0.05);
        QVERIFY(qAbs(halfLetter.spreadHeightMm() - 215.9) < 0.05);

        const BookletSizePreset slim = PageEnhancer::findBookletPreset(QStringLiteral(" US-SLIM-MAILER "));
        QCOMPARE(slim.key, QStringLiteral("us_slim_mailer"));
        QVERIFY(qAbs(slim.pageWidthMm - 98.425) < 0.05);
        QVERIFY(qAbs(slim.pageHeightMm - 215.9) < 0.05);
        QVERIFY(qAbs(slim.spreadWidthMm() - 196.85) < 0.05);
        QVERIFY(qAbs(slim.spreadHeightMm() - 215.9) < 0.05);

        const BookletSizePreset a5 = PageEnhancer::findBookletPreset(QStringLiteral("a5_booklet"));
        QCOMPARE(a5.key, QStringLiteral("a5_booklet"));
        QVERIFY(qAbs(a5.pageWidthMm - 148.0) < 0.05);
        QVERIFY(qAbs(a5.pageHeightMm - 210.0) < 0.05);
        QVERIFY(qAbs(a5.spreadWidthMm() - 296.0) < 0.05);

        const BookletSizePreset dl = PageEnhancer::findBookletPreset(QStringLiteral("dl-booklet"));
        QCOMPARE(dl.key, QStringLiteral("dl_booklet"));
        QVERIFY(qAbs(dl.pageWidthMm - 99.0) < 0.05);
        QVERIFY(qAbs(dl.pageHeightMm - 210.0) < 0.05);

        const BookletSizePreset quarter = PageEnhancer::findBookletPreset(QStringLiteral("quarter_letter"));
        QCOMPARE(quarter.key, QStringLiteral("quarter_letter"));
        QVERIFY(qAbs(quarter.pageWidthMm - 107.95) < 0.05);
        QVERIFY(qAbs(quarter.pageHeightMm - 139.7) < 0.05);

        const BookletSizePreset a6 = PageEnhancer::findBookletPreset(QStringLiteral("a6_pocket"));
        QCOMPARE(a6.key, QStringLiteral("a6_pocket"));
        QVERIFY(qAbs(a6.pageWidthMm - 105.0) < 0.05);
        QVERIFY(qAbs(a6.pageHeightMm - 148.0) < 0.05);

        const BookletSizePreset b6 = PageEnhancer::findBookletPreset(QStringLiteral("b6_booklet"));
        QCOMPARE(b6.key, QStringLiteral("b6_booklet"));
        QVERIFY(qAbs(b6.pageWidthMm - 125.0) < 0.05);
        QVERIFY(qAbs(b6.pageHeightMm - 176.0) < 0.05);

        QVERIFY(PageEnhancer::findBookletPreset(QStringLiteral("nonexistent")).key.isEmpty());

        QTemporaryDir cfgDir;
        QVERIFY(cfgDir.isValid());
        FakeFilePicker picker;
        Backend backend(cfgDir.path(), &picker);
        const QVariantList qmlPresets = backend.bookletSizePresets();
        QCOMPARE(qmlPresets.size(), 7);
        for (int i = 0; i < qmlPresets.size(); ++i) {
            const QVariantMap m = qmlPresets.at(i).toMap();
            QCOMPARE(m.value(QStringLiteral("key")).toString(), expectedKeys.at(i));
            QVERIFY(!m.value(QStringLiteral("name")).toString().isEmpty());
            QVERIFY(!m.value(QStringLiteral("standard")).toString().isEmpty());
            QVERIFY(m.value(QStringLiteral("pageWidthMm")).toDouble() > 50.0);
            QVERIFY(m.value(QStringLiteral("pageHeightMm")).toDouble() > 50.0);
            QVERIFY(qAbs(m.value(QStringLiteral("spreadWidthMm")).toDouble() -
                         m.value(QStringLiteral("pageWidthMm")).toDouble() * 2.0) < 0.001);
            QVERIFY(qAbs(m.value(QStringLiteral("spreadHeightMm")).toDouble() -
                         m.value(QStringLiteral("pageHeightMm")).toDouble()) < 0.001);
        }
    }

    void scopedDuplexAndBookletStateMachine()
    {
        QTemporaryDir cfgDir;
        QTemporaryDir imgDir;
        QVERIFY(cfgDir.isValid() && imgDir.isValid());

        FakeFilePicker picker;
        Backend backend(cfgDir.path(), &picker);
        backend.saveSettings(imgDir.filePath(QStringLiteral("archive")), QString(),
                             QStringLiteral("{date}_{subject}"), false, QStringLiteral("eng"), false,
                             QStringLiteral("auto"), {}, {}, {}, false);
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 5000);
        backend.setReverseBackOrder(true);
        backend.setAutoDeskew(false);
        backend.setSkipBlankPages(false);

        const QString d1p1 = createSampleImage(imgDir.filePath(QStringLiteral("d1_p1.png")), QStringLiteral("Doc1 P1"));
        const QString d1p2 = createSampleImage(imgDir.filePath(QStringLiteral("d1_p2.png")), QStringLiteral("Doc1 P2"));
        const QString f1 = createSampleImage(imgDir.filePath(QStringLiteral("f1.png")), QStringLiteral("Front 1"));
        const QString f2 = createSampleImage(imgDir.filePath(QStringLiteral("f2.png")), QStringLiteral("Front 2"));
        const QString b2 = createSampleImage(imgDir.filePath(QStringLiteral("b2.png")), QStringLiteral("Back 2"));
        const QString b1 = createSampleImage(imgDir.filePath(QStringLiteral("b1.png")), QStringLiteral("Back 1"));
        const QString bPartial = createSampleImage(imgDir.filePath(QStringLiteral("b_partial.png")), QStringLiteral("Partial"));

        backend.addPageImagesForTesting({d1p1, d1p2}, 300);
        const int d1Id0 = backend.pagesModel().at(0).toMap().value(QStringLiteral("id")).toInt();
        const int d1Id1 = backend.pagesModel().at(1).toMap().value(QStringLiteral("id")).toInt();
        backend.selectPage(0);
        backend.setSubject(QStringLiteral("Existing Doc"));
        QCOMPARE(backend.documentCount(), 1);
        QCOMPARE(backend.pageCount(), 2);

        // Pass 1: 2-pass booklet fronts on a non-empty workspace -> auto-split into Doc 2
        backend.setScanPassStateForTesting(true, true, false);
        backend.simulateScannerPageForTesting(f1, 300, false);
        backend.simulateScannerPageForTesting(f2, 300, false);
        backend.simulateScannerCompletedForTesting({f1, f2});

        QCOMPARE(backend.pageCount(), 4);
        QCOMPARE(backend.documentCount(), 2);
        QCOMPARE(backend.awaitingBackSides(), true);
        QCOMPARE(backend.bookletScanActive(), true);
        QCOMPARE(backend.duplexFrontCount(), 2);
        QCOMPARE(backend.pagesModel().at(2).toMap().value(QStringLiteral("startsNewDoc")).toBool(), true);
        backend.selectPage(0);
        QCOMPARE(backend.subject(), QStringLiteral("Existing Doc"));

        // combineSides() must be blocked while awaiting back sides
        const int idBeforeCombine2 = backend.pagesModel().at(2).toMap().value(QStringLiteral("id")).toInt();
        const int idBeforeCombine3 = backend.pagesModel().at(3).toMap().value(QStringLiteral("id")).toInt();
        backend.combineSides();
        QCOMPARE(backend.pagesModel().at(2).toMap().value(QStringLiteral("id")).toInt(), idBeforeCombine2);
        QCOMPARE(backend.pagesModel().at(3).toMap().value(QStringLiteral("id")).toInt(), idBeforeCombine3);

        // Delete & Undo reconcile duplexFrontCount while awaitingBackSides
        backend.deletePage(3);
        QCOMPARE(backend.pageCount(), 3);
        QCOMPARE(backend.awaitingBackSides(), true);
        QCOMPARE(backend.duplexFrontCount(), 1);
        backend.undo();
        QCOMPARE(backend.pageCount(), 4);
        QCOMPARE(backend.awaitingBackSides(), true);
        QCOMPARE(backend.duplexFrontCount(), 2);

        // Pass 2 FAIL with 1 partial streamed back page -> rollback partial, keep wait state
        backend.setScanPassStateForTesting(true, false, true);
        backend.simulateScannerPageForTesting(bPartial, 300, false);
        QCOMPARE(backend.pageCount(), 5);
        backend.simulateScannerFailedForTesting(QStringLiteral("Feeder jam"));
        QCOMPARE(backend.pageCount(), 4);
        QCOMPARE(backend.awaitingBackSides(), true);
        QCOMPARE(backend.bookletScanActive(), true);
        QVERIFY(!backend.errorMessage().isEmpty());

        // Pass 2 CANCEL with 1 partial streamed back page -> rollback partial, keep wait state
        backend.setScanPassStateForTesting(true, false, true);
        backend.simulateScannerPageForTesting(bPartial, 300, false);
        QCOMPARE(backend.pageCount(), 5);
        backend.simulateScannerCancelledForTesting();
        QCOMPARE(backend.pageCount(), 4);
        QCOMPARE(backend.awaitingBackSides(), true);
        QCOMPARE(backend.bookletScanActive(), true);
        QVERIFY(backend.statusMessage().contains(QStringLiteral("Scan Backs"), Qt::CaseInsensitive));

        // Pass 2 completes with 0 back pages -> keep wait state & show retry error
        backend.setScanPassStateForTesting(true, false, true);
        backend.simulateScannerCompletedForTesting({});
        QCOMPARE(backend.pageCount(), 4);
        QCOMPARE(backend.awaitingBackSides(), true);
        QCOMPARE(backend.bookletScanActive(), true);
        QVERIFY(!backend.errorMessage().isEmpty());

        // Pass 2 succeeds with 2 backs (reversed [b2, b1]) -> interleave ONLY Doc 2
        QSignalSpy readySpy(&backend, &Backend::bookletScanReady);
        backend.setScanPassStateForTesting(true, false, true);
        backend.simulateScannerPageForTesting(b2, 300, false);
        const int b2Id = backend.pagesModel().at(4).toMap().value(QStringLiteral("id")).toInt();
        backend.simulateScannerPageForTesting(b1, 300, false);
        const int b1Id = backend.pagesModel().at(5).toMap().value(QStringLiteral("id")).toInt();
        backend.simulateScannerCompletedForTesting({b2, b1});
        QTRY_VERIFY_WITH_TIMEOUT(readySpy.count() == 1, 5000);

        QCOMPARE(backend.pageCount(), 6);
        QCOMPARE(backend.documentCount(), 2);
        QCOMPARE(backend.awaitingBackSides(), false);
        QCOMPARE(backend.bookletScanActive(), false);
        backend.selectPage(0);
        QCOMPARE(backend.subject(), QStringLiteral("Existing Doc"));
        const QVariantList rows = backend.pagesModel();
        QCOMPARE(rows.at(0).toMap().value(QStringLiteral("id")).toInt(), d1Id0);
        QCOMPARE(rows.at(1).toMap().value(QStringLiteral("id")).toInt(), d1Id1);
        QCOMPARE(rows.at(1).toMap().value(QStringLiteral("startsNewDoc")).toBool(), false);
        QCOMPARE(rows.at(2).toMap().value(QStringLiteral("startsNewDoc")).toBool(), true);
        QCOMPARE(rows.at(2).toMap().value(QStringLiteral("id")).toInt(), idBeforeCombine2);
        QCOMPARE(rows.at(3).toMap().value(QStringLiteral("id")).toInt(), b1Id);
        QCOMPARE(rows.at(4).toMap().value(QStringLiteral("id")).toInt(), idBeforeCombine3);
        QCOMPARE(rows.at(5).toMap().value(QStringLiteral("id")).toInt(), b2Id);

        // Deleting all pages when bookletScanActive is true clears activeBookletScan (ResetDuplexIfEmpty)
        backend.clearDocument();
        backend.setScanPassStateForTesting(true, true, false);
        backend.simulateScannerPageForTesting(f1, 300, false);
        backend.simulateScannerCompletedForTesting({f1});
        QCOMPARE(backend.bookletScanActive(), true);
        QCOMPARE(backend.awaitingBackSides(), true);
        backend.deletePage(0);
        QCOMPARE(backend.pageCount(), 0);
        QCOMPARE(backend.awaitingBackSides(), false);
        QCOMPARE(backend.bookletScanActive(), false);
    }

    void atomicOverwriteSafety()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        const QString src1 = dir.filePath(QStringLiteral("src1.bin"));
        const QString src2 = dir.filePath(QStringLiteral("src2.bin"));
        const QString dst = dir.filePath(QStringLiteral("dst.pdf"));
        write(src1, QByteArrayLiteral("new-atomic-payload-001"));
        write(src2, QByteArrayLiteral("new-symlink-payload-002"));
        write(dst, QByteArrayLiteral("original-content"));

        QFile dstFile(dst);
        const QFileDevice::Permissions customPerms =
            QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ReadGroup;
        QVERIFY(dstFile.setPermissions(customPerms));

        QString err;
        QVERIFY2(Archiver::copyFileAtomically(src1, dst, true, &err), qPrintable(err));
        QFile checkDst(dst);
        QVERIFY(checkDst.open(QIODevice::ReadOnly));
        QCOMPARE(checkDst.readAll(), QByteArrayLiteral("new-atomic-payload-001"));
        checkDst.close();
        QCOMPARE(QFileInfo(dst).permissions() & (QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ReadGroup | QFileDevice::WriteOther),
                 customPerms);

        // Overwrite via symlink: must preserve symlink node and update symlink target atomically
        const QString realTarget = dir.filePath(QStringLiteral("real_target.pdf"));
        const QString linkPath = dir.filePath(QStringLiteral("link_to_target.pdf"));
        write(realTarget, QByteArrayLiteral("old-target-content"));
        QVERIFY(QFile::link(realTarget, linkPath));

        err.clear();
        QVERIFY2(Archiver::copyFileAtomically(src2, linkPath, true, &err), qPrintable(err));
        QVERIFY(QFileInfo(linkPath).isSymLink());
        QCOMPARE(QFileInfo(linkPath).symLinkTarget(), QFileInfo(realTarget).canonicalFilePath());
        QFile checkTarget(realTarget);
        QVERIFY(checkTarget.open(QIODevice::ReadOnly));
        QCOMPARE(checkTarget.readAll(), QByteArrayLiteral("new-symlink-payload-002"));
        checkTarget.close();

        // Failed copy (missing source) must leave existing destination completely intact
        err.clear();
        QCOMPARE(Archiver::copyFileAtomically(dir.filePath(QStringLiteral("missing.bin")), dst, true, &err), false);
        QVERIFY(!err.isEmpty());
        QFile checkIntact(dst);
        QVERIFY(checkIntact.open(QIODevice::ReadOnly));
        QCOMPARE(checkIntact.readAll(), QByteArrayLiteral("new-atomic-payload-001"));
    }

    void workspaceMovePageMultiDocIntegrity()
    {
        QTemporaryDir imgDir;
        QVERIFY(imgDir.isValid());
        const QString p0 = createSampleImage(imgDir.filePath(QStringLiteral("p0.png")), QStringLiteral("P0"));
        const QString p1 = createSampleImage(imgDir.filePath(QStringLiteral("p1.png")), QStringLiteral("P1"));
        const QString p2 = createSampleImage(imgDir.filePath(QStringLiteral("p2.png")), QStringLiteral("P2"));
        const QString p3 = createSampleImage(imgDir.filePath(QStringLiteral("p3.png")), QStringLiteral("P3"));

        Workspace ws;
        ws.appendImagePaths({p0, p1, p2, p3}, 300, {}, {});
        QCOMPARE(ws.pageCount(), 4);
        QVERIFY(ws.toggleSplitAtPage(2));
        QCOMPARE(ws.documentCount(), 2);

        const int id0 = ws.pages().at(0).id;
        const int id1 = ws.pages().at(1).id;
        const int id2 = ws.pages().at(2).id;
        const int id3 = ws.pages().at(3).id;

        ws.setSelectedPageIndex(0);
        ws.activeDocMeta().title = QStringLiteral("Doc A");
        ws.setSelectedPageIndex(2);
        ws.activeDocMeta().title = QStringLiteral("Doc B");

        // Move Doc 1 anchor (idx 2 -> idx 3): sibling id3 becomes anchor keeping "Doc B"
        QVERIFY(ws.movePage(2, 3));
        QCOMPARE(ws.documentCount(), 2);
        QCOMPARE(ws.pages().at(0).id, id0);
        QCOMPARE(ws.pages().at(1).id, id1);
        QCOMPARE(ws.pages().at(2).id, id3);
        QCOMPARE(ws.pages().at(3).id, id2);
        QCOMPARE(ws.pages().at(2).startsNewDoc, true);
        QCOMPARE(ws.metaForAnchor(id0).title, QStringLiteral("Doc A"));
        QCOMPARE(ws.metaForAnchor(id3).title, QStringLiteral("Doc B"));

        // Promote sibling back to front of Doc 1 (idx 3 -> idx 2): id2 becomes anchor again with "Doc B"
        QVERIFY(ws.movePage(3, 2));
        QCOMPARE(ws.documentCount(), 2);
        QCOMPARE(ws.pages().at(2).id, id2);
        QCOMPARE(ws.pages().at(3).id, id3);
        QCOMPARE(ws.pages().at(2).startsNewDoc, true);
        QCOMPARE(ws.metaForAnchor(id2).title, QStringLiteral("Doc B"));

        // Move Doc 1 anchor across boundary to idx 0: Doc 0 -> [id2, id0, id1], Doc 1 -> [id3]
        QVERIFY(ws.movePage(2, 0));
        QCOMPARE(ws.documentCount(), 2);
        QCOMPARE(ws.pages().at(0).id, id2);
        QCOMPARE(ws.pages().at(1).id, id0);
        QCOMPARE(ws.pages().at(2).id, id1);
        QCOMPARE(ws.pages().at(3).id, id3);
        QCOMPARE(ws.pages().at(3).startsNewDoc, true);
        QCOMPARE(ws.metaForAnchor(id2).title, QStringLiteral("Doc A"));
        QCOMPARE(ws.metaForAnchor(id3).title, QStringLiteral("Doc B"));

        QVERIFY(ws.undo());
        QCOMPARE(ws.documentCount(), 2);
        QCOMPARE(ws.pages().at(0).id, id0);
        QCOMPARE(ws.pages().at(2).id, id2);
        QCOMPARE(ws.pages().at(2).startsNewDoc, true);
        QCOMPARE(ws.metaForAnchor(id0).title, QStringLiteral("Doc A"));
        QCOMPARE(ws.metaForAnchor(id2).title, QStringLiteral("Doc B"));

        QVERIFY(ws.redo());
        QCOMPARE(ws.documentCount(), 2);
        QCOMPARE(ws.pages().at(0).id, id2);
        QCOMPARE(ws.pages().at(3).id, id3);
        QCOMPARE(ws.pages().at(3).startsNewDoc, true);

        // Standalone Doc 0 [P0 | P1, P2] movePage(0, 1) -> [P1 | P0, P2], 2 docs preserved
        Workspace ws2;
        ws2.appendImagePaths({p0, p1, p2}, 300, {}, {});
        QVERIFY(ws2.toggleSplitAtPage(1));
        QCOMPARE(ws2.documentCount(), 2);
        const int a0 = ws2.pages().at(0).id;
        const int a1 = ws2.pages().at(1).id;
        const int a2 = ws2.pages().at(2).id;
        ws2.setSelectedPageIndex(0);
        ws2.activeDocMeta().title = QStringLiteral("Single A");
        ws2.setSelectedPageIndex(1);
        ws2.activeDocMeta().title = QStringLiteral("Pair B");

        QVERIFY(ws2.movePage(0, 1));
        QCOMPARE(ws2.documentCount(), 2);
        QCOMPARE(ws2.pages().at(0).id, a1);
        QCOMPARE(ws2.pages().at(1).id, a0);
        QCOMPARE(ws2.pages().at(2).id, a2);
        QCOMPARE(ws2.pages().at(1).startsNewDoc, true);
        QCOMPARE(ws2.metaForAnchor(a1).title, QStringLiteral("Pair B"));
        QCOMPARE(ws2.metaForAnchor(a0).title, QStringLiteral("Single A"));
    }

    void bookletBackCropMirrorAndUnpairedSampling()
    {
        QCOMPARE(PageEnhancer::shouldMirrorBookletBackCrop(90, 270), true);
        QCOMPARE(PageEnhancer::shouldMirrorBookletBackCrop(270, 90), true);
        QCOMPARE(PageEnhancer::shouldMirrorBookletBackCrop(0, 180), true);
        QCOMPARE(PageEnhancer::shouldMirrorBookletBackCrop(180, 0), true);
        QCOMPARE(PageEnhancer::shouldMirrorBookletBackCrop(90, 90), false);
        QCOMPARE(PageEnhancer::shouldMirrorBookletBackCrop(0, 0), false);
        QCOMPARE(PageEnhancer::shouldMirrorBookletBackCrop(90, 0), false);

        BookletOptions opts90_270;
        opts90_270.frontRotation = 90;
        opts90_270.backRotation = 270;
        opts90_270.splitRatio = 0.45;
        opts90_270.spreadCropRect = QRectF(0.30, 0.05, 0.65, 0.90);
        const QList<BookletHalfSpec> planMirrored = PageEnhancer::computeBookletPlan(2, opts90_270);
        QCOMPARE(planMirrored.size(), 4);
        for (const BookletHalfSpec &spec : planMirrored) {
            if (spec.isBackSide) {
                QVERIFY(qAbs(spec.spreadCropRect.x() - 0.05) < 1e-6);
                QVERIFY(qAbs(spec.spreadCropRect.width() - 0.65) < 1e-6);
                QVERIFY(qAbs(spec.splitRatio - 0.55) < 1e-6);
            } else {
                QVERIFY(qAbs(spec.spreadCropRect.x() - 0.30) < 1e-6);
                QVERIFY(qAbs(spec.splitRatio - 0.45) < 1e-6);
            }
        }

        BookletOptions opts90_90 = opts90_270;
        opts90_90.backRotation = 90;
        const QList<BookletHalfSpec> planUnmirrored = PageEnhancer::computeBookletPlan(2, opts90_90);
        QCOMPARE(planUnmirrored.size(), 4);
        for (const BookletHalfSpec &spec : planUnmirrored) {
            QVERIFY(qAbs(spec.spreadCropRect.x() - 0.30) < 1e-6);
            QVERIFY(qAbs(spec.spreadCropRect.width() - 0.65) < 1e-6);
            if (spec.isBackSide)
                QVERIFY(qAbs(spec.splitRatio - 0.55) < 1e-6);
            else
                QVERIFY(qAbs(spec.splitRatio - 0.45) < 1e-6);
        }

        // Right-anchored spread on white bed where BOTH Front and Back need 90 CW:
        // upright has dark content in [420..1080] -> rotated by 270 so +90 CW restores upright.
        QTemporaryDir dir;
        QTemporaryDir cfgDir1;
        QTemporaryDir cfgDir2;
        QVERIFY(dir.isValid() && cfgDir1.isValid() && cfgDir2.isValid());

        auto makeRightAnchoredSpread = [&](const QString &fileName, const QString &tag) {
            QImage img(1100, 850, QImage::Format_RGB32);
            img.fill(Qt::white);
            QPainter p(&img);
            p.setPen(Qt::black);
            p.setFont(QFont(QStringLiteral("Sans"), 22));
            for (int r = 0; r < 8; ++r) {
                p.drawText(430, 100 + r * 85, QStringLiteral("%1 RIGHT SPREAD CONTENT %2").arg(tag).arg(r + 1));
            }
            p.end();
            QTransform tr;
            tr.rotate(270);
            const QString out = dir.filePath(fileName);
            QFile::remove(out);
            const bool saved = img.transformed(tr).save(out, "PNG");
            return saved ? out : QString();
        };

        const QString f0 = makeRightAnchoredSpread(QStringLiteral("ra_f0.png"), QStringLiteral("F0"));
        const QString b0 = makeRightAnchoredSpread(QStringLiteral("ra_b0.png"), QStringLiteral("B0"));
        const QString f1 = makeRightAnchoredSpread(QStringLiteral("ra_f1.png"), QStringLiteral("F1"));
        const QString b1 = makeRightAnchoredSpread(QStringLiteral("ra_b1.png"), QStringLiteral("B1"));
        QVERIFY(!f0.isEmpty() && !b0.isEmpty() && !f1.isEmpty() && !b1.isEmpty());

        const QRectF rightCrop90_90 = PageEnhancer::detectBookletOuterCrop(
            {BookletSampleSide{f0, 0, 0.0, {}, 100}},
            {BookletSampleSide{b0, 0, 0.0, {}, 100}},
            90, 90);
        QVERIFY(PageEnhancer::hasCrop(rightCrop90_90));
        QVERIFY2(rightCrop90_90.left() > 0.25,
                 qPrintable(QStringLiteral("Expected right-anchored crop left > 0.25, got %1").arg(rightCrop90_90.left())));

        // Verify Backend::requestBookletAutoCrop with unpaired simplex ordering (duplex=false, swapFrontBack=true)
        // [b1, b0, f0, f1] -> Front pass indices [2,3], Back pass indices [1,0] (when reverseBackPass=true)
        FakeFilePicker picker;
        Backend backendA(cfgDir1.path(), &picker);
        backendA.addPageImagesForTesting({b1, b0, f0, f1}, 100);
        QVariantMap cropOpts;
        cropOpts.insert(QStringLiteral("duplex"), false);
        cropOpts.insert(QStringLiteral("reverseBackPass"), true);
        cropOpts.insert(QStringLiteral("swapFrontBack"), true);
        cropOpts.insert(QStringLiteral("outerFirst"), true);

        QSignalSpy cropSpy(&backendA, &Backend::bookletOuterCropDetected);
        backendA.requestBookletAutoCrop(90, 90, cropOpts);
        QTRY_VERIFY_WITH_TIMEOUT(cropSpy.count() == 1, 5000);
        QVERIFY(cropSpy.at(0).at(1).toBool());
        const QRectF detRect = cropSpy.at(0).at(0).toRectF();
        QVERIFY2(detRect.left() > 0.25,
                 qPrintable(QStringLiteral("Expected requestBookletAutoCrop left > 0.25, got %1").arg(detRect.left())));

        // Distinct equal-length documents yield distinct activeDocFingerprint values
        Backend backendB(cfgDir2.path(), &picker);
        backendB.addPageImagesForTesting({f0, b0, f1, b1}, 100);
        const QString fpA = backendA.activeDocFingerprint();
        backendA.addPageImagesForTesting({f0, b0, f1, b1}, 100);
        backendA.toggleSplitAtPage(4);
        backendA.selectPage(0);
        const QString fpDoc0 = backendA.activeDocFingerprint();
        backendA.selectPage(4);
        const QString fpDoc1 = backendA.activeDocFingerprint();
        QVERIFY(!fpA.isEmpty() && !fpDoc0.isEmpty() && !fpDoc1.isEmpty());
        QCOMPARE(fpDoc0, fpA);
        QVERIFY(fpDoc0 != fpDoc1);
        QVERIFY(!backendB.activeDocFingerprint().isEmpty());
    }

    void editableSourcePdfUnbindOnDeleteAllSourcePages()
    {
        QTemporaryDir cfgDir;
        QTemporaryDir workDir;
        QVERIFY(cfgDir.isValid() && workDir.isValid());

        const QString srcPdf = createVectorPdf(workDir.filePath(QStringLiteral("editable_source.pdf")),
                                               {QStringLiteral("Page One Text"), QStringLiteral("Page Two Text")});
        QVERIFY(QFileInfo::exists(srcPdf));
        const QString extraImg = createSampleImage(workDir.filePath(QStringLiteral("extra.png")), QStringLiteral("Extra"));

        FakeFilePicker picker;
        Backend backend(cfgDir.path(), &picker);
        backend.setAutoDeskew(false);
        backend.setSkipBlankPages(false);

        backend.importLocalFiles({srcPdf});
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 10000);
        QCOMPARE(backend.pageCount(), 2);
        QVERIFY(backend.canOverwriteSourcePdf());

        // Appending a scanned/imported image preserves editableSourcePdf link
        backend.addPageImagesForTesting({extraImg}, 300);
        QCOMPARE(backend.pageCount(), 3);
        QVERIFY(backend.canOverwriteSourcePdf());

        // Deleting all pages originating from the PDF unbinds editableSourcePdf
        backend.deletePage(0);
        QVERIFY(backend.canOverwriteSourcePdf()); // one PDF page still remains
        backend.deletePage(0);
        QCOMPARE(backend.pageCount(), 1);
        QCOMPARE(backend.canOverwriteSourcePdf(), false);

        // Undo restores the deleted PDF page AND re-binds editableSourcePdf
        backend.undo();
        QCOMPARE(backend.pageCount(), 2);
        QCOMPARE(backend.canOverwriteSourcePdf(), true);
    }

    void partialPreOcrBatchesMissingPagesInOrder()
    {
        if (Archiver::findExecutable(QStringLiteral("ocrmypdf")).isEmpty() ||
            Archiver::findExecutable(QStringLiteral("qpdf")).isEmpty()) {
            QSKIP("ocrmypdf and qpdf are required for partial pre-OCR batching verification.");
        }

        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        auto makeClearTextPage = [&](const QString &fileName, const QString &headline) {
            QImage img(1000, 360, QImage::Format_RGB32);
            img.fill(Qt::white);
            QPainter p(&img);
            p.setPen(Qt::black);
            p.setFont(QFont(QStringLiteral("Sans"), 28, QFont::Bold));
            p.drawText(60, 140, headline);
            p.drawText(60, 230, QStringLiteral("DOCUMENT VERIFICATION LINE %1").arg(headline));
            p.end();
            const QString out = dir.filePath(fileName);
            return img.save(out, "PNG") ? out : QString();
        };

        const QString img1 = makeClearTextPage(QStringLiteral("p1.png"), QStringLiteral("CACHED ONE"));
        const QString img2 = makeClearTextPage(QStringLiteral("p2.png"), QStringLiteral("MISSING TWO"));
        const QString img3 = makeClearTextPage(QStringLiteral("p3.png"), QStringLiteral("CACHED THREE"));
        const QString img4 = makeClearTextPage(QStringLiteral("p4.png"), QStringLiteral("MISSING FOUR"));
        QVERIFY(!img1.isEmpty() && !img2.isEmpty() && !img3.isEmpty() && !img4.isEmpty());

        PageItem item1;
        item1.id = 201;
        item1.imagePath = img1;
        item1.dpi = 150;
        item1.enhanceMode = QStringLiteral("none");
        item1.autoDeskewChecked = false;

        PageItem item2;
        item2.id = 202;
        item2.imagePath = img2;
        item2.dpi = 150;
        item2.enhanceMode = QStringLiteral("none");
        item2.autoDeskewChecked = false;

        PageItem item3;
        item3.id = 203;
        item3.imagePath = img3;
        item3.dpi = 150;
        item3.enhanceMode = QStringLiteral("none");
        item3.autoDeskewChecked = true;

        PageItem item4;
        item4.id = 204;
        item4.imagePath = img4;
        item4.dpi = 150;
        item4.enhanceMode = QStringLiteral("none");
        item4.autoDeskewChecked = true;

        OcrOptions baseOpts;
        baseOpts.language = QStringLiteral("eng");
        baseOpts.autoRotate = false;
        baseOpts.deskew = true;
        baseOpts.cleanMode = QStringLiteral("off");
        baseOpts.optimizeLevel = 0;

        OcrOptions cached3Opts = baseOpts;
        cached3Opts.deskew = false;

        const QString cached1Pdf = dir.filePath(QStringLiteral("cached1.pdf"));
        const QString cached3Pdf = dir.filePath(QStringLiteral("cached3.pdf"));
        QString err;
        QVERIFY2(Archiver::assemblePdf({item1}, cached1Pdf, &err), qPrintable(err));
        QVERIFY2(Archiver::assemblePdf({item3}, cached3Pdf, &err), qPrintable(err));

        QHash<QString, QString> cache;
        cache.insert(Archiver::preOcrCacheKey(item1, baseOpts), cached1Pdf);
        cache.insert(Archiver::preOcrCacheKey(item3, cached3Opts), cached3Pdf);

        QString outPdf;
        bool owned = false;
        QStringList progressMsgs;
        QVERIFY2(Archiver::buildDocumentPdf({item1, item2, item3, item4}, QString(), true,
                                            baseOpts, cache, dir.path(), QStringLiteral("batch_partial"),
                                            [&](const QString &msg) { progressMsgs.append(msg); },
                                            &outPdf, &owned, &err),
                 qPrintable(err));
        QVERIFY(owned);
        QCOMPARE(pdfPageCount(outPdf), 4);
        QVERIFY(progressMsgs.contains(QStringLiteral("Running OCR (2 pages)...")));
        QVERIFY(progressMsgs.contains(QStringLiteral("Merging pre-OCR pages...")));

        if (!Archiver::findExecutable(QStringLiteral("pdftotext")).isEmpty()) {
            const QHash<int, QString> texts = Archiver::extractPdfPagesText(outPdf, 4);
            QVERIFY2(texts.value(2).contains(QStringLiteral("MISSING"), Qt::CaseInsensitive) &&
                     texts.value(2).contains(QStringLiteral("TWO"), Qt::CaseInsensitive),
                     qPrintable(QStringLiteral("Unexpected page 2 OCR text: %1").arg(texts.value(2))));
            QVERIFY2(texts.value(4).contains(QStringLiteral("MISSING"), Qt::CaseInsensitive) &&
                     texts.value(4).contains(QStringLiteral("FOUR"), Qt::CaseInsensitive),
                     qPrintable(QStringLiteral("Unexpected page 4 OCR text: %1").arg(texts.value(4))));
        }
        QFile::remove(outPdf);
    }

    void codeReviewRegressions()
    {
        QTemporaryDir dir;
        QTemporaryDir cfgDir;
        QTemporaryDir archDir;
        QVERIFY(dir.isValid() && cfgDir.isValid() && archDir.isValid());

        // 1. White-bed sparse cover + dense full-frame interior spread must NOT clip interior pages
        QImage sparseCover(1100, 850, QImage::Format_RGB32);
        sparseCover.fill(Qt::white);
        {
            QPainter p(&sparseCover);
            p.setPen(Qt::black);
            p.setFont(QFont(QStringLiteral("Sans"), 22, QFont::Bold));
            p.drawText(380, 260, QStringLiteral("COVER TITLE"));
            p.drawText(380, 320, QStringLiteral("BOOKLET LOGO"));
            p.end();
        }
        QImage denseInterior(1100, 850, QImage::Format_RGB32);
        denseInterior.fill(Qt::white);
        {
            QPainter p(&denseInterior);
            p.setPen(Qt::black);
            p.setFont(QFont(QStringLiteral("Sans"), 24));
            for (int r = 0; r < 11; ++r) {
                const int y = 65 + r * 72;
                p.drawText(30, y, QStringLiteral("LEFT PAGE POLICY CLAUSE SECTION %1").arg(r + 1));
                p.drawText(580, y, QStringLiteral("RIGHT PAGE POLICY CLAUSE SECTION %1").arg(r + 1));
            }
            p.end();
        }
        const QString coverPath = dir.filePath(QStringLiteral("sparse_cover.png"));
        const QString interiorPath = dir.filePath(QStringLiteral("dense_interior.png"));
        QVERIFY(sparseCover.save(coverPath, "PNG"));
        QVERIFY(denseInterior.save(interiorPath, "PNG"));

        const QRectF unionedCrop = PageEnhancer::detectBookletOuterCrop(
            {BookletSampleSide{coverPath, 0, 0.0, {}, 100}, BookletSampleSide{interiorPath, 0, 0.0, {}, 100}},
            {BookletSampleSide{interiorPath, 0, 0.0, {}, 100}, BookletSampleSide{interiorPath, 0, 0.0, {}, 100}},
            0, 0);
        QVERIFY2(!PageEnhancer::hasCrop(unionedCrop),
                 qPrintable(QStringLiteral("Expected full-frame interior to suppress sparse-cover crop, got (%1,%2 %3x%4)")
                                .arg(unionedCrop.x()).arg(unionedCrop.y()).arg(unionedCrop.width()).arg(unionedCrop.height())));

        // 2. Transforming unrelated scanned pages must NOT mark m_editableSourceTransformed = true
        const QString pdfImg1 = createSampleImage(dir.filePath(QStringLiteral("pdf1.png")), QStringLiteral("PDF1"));
        const QString pdfImg2 = createSampleImage(dir.filePath(QStringLiteral("pdf2.png")), QStringLiteral("PDF2"));
        const QString scanImg = createSampleImage(dir.filePath(QStringLiteral("scan1.png")), QStringLiteral("Scan1"));
        const QString replImg = createSampleImage(dir.filePath(QStringLiteral("repl1.png")), QStringLiteral("Repl1"));
        const QString snapPdf = createVectorPdf(dir.filePath(QStringLiteral("orig.pdf")),
                                                {QStringLiteral("One"), QStringLiteral("Two")});

        Workspace ws;
        ws.appendImagePaths({pdfImg1, pdfImg2}, 300, snapPdf, {});
        ws.setEditableSourcePdf(snapPdf, snapPdf);
        ws.appendImagePaths({scanImg}, 300, {}, {});
        QVERIFY(ws.replacePageAt(2, replImg, 300)); // unrelated page index 2
        QCOMPARE(ws.editableSourcePdf(), snapPdf);
        QVERIFY(ws.deletePage(0));
        QVERIFY(ws.deletePage(0));
        QCOMPARE(ws.editableSourcePdf(), QString()); // unbound cleanly once all PDF pages gone

        // 3. Archiving while bookletScanActive & awaitingBackSides clears state cleanly & emits bookletScanAborted
        FakeFilePicker picker;
        Backend backend(cfgDir.path(), &picker);
        backend.saveSettings(archDir.path(), QString(), QStringLiteral("{date}_{subject}"),
                             false, QStringLiteral("eng"), false, QStringLiteral("auto"), {}, {}, {}, false);
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 5000);
        backend.setAutoDeskew(false);
        backend.setSkipBlankPages(false);

        backend.setScanPassStateForTesting(true, true, false);
        backend.simulateScannerPageForTesting(pdfImg1, 300, false);
        backend.simulateScannerPageForTesting(pdfImg2, 300, false);
        backend.simulateScannerCompletedForTesting({pdfImg1, pdfImg2});
        QCOMPARE(backend.bookletScanActive(), true);
        QCOMPARE(backend.awaitingBackSides(), true);

        QSignalSpy abortedSpy(&backend, &Backend::bookletScanAborted);
        backend.setSubject(QStringLiteral("Early Archived Booklet Fronts"));
        backend.archiveDocument();
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 10000);
        QCOMPARE(abortedSpy.count(), 1);
        QCOMPARE(backend.bookletScanActive(), false);
        QCOMPARE(backend.awaitingBackSides(), false);
    }

    void multiDocSubfolderRevealAndBatchCopy()
    {
        QTemporaryDir cfgDir;
        QTemporaryDir imgDir;
        QTemporaryDir destDir;
        QVERIFY(cfgDir.isValid() && imgDir.isValid() && destDir.isValid());

        FakeFilePicker picker;
        Backend backend(cfgDir.path(), &picker);
        backend.saveSettings(destDir.path(), {}, QStringLiteral("{date}_{subject}_{sender}"),
                             false, QStringLiteral("eng"), false, QStringLiteral("auto"),
                             {}, {}, {}, false);
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 5000);

        const QString p1 = createSampleImage(imgDir.filePath(QStringLiteral("m1.png")), QStringLiteral("Doc1 P1"));
        const QString p2 = createSampleImage(imgDir.filePath(QStringLiteral("m2.png")), QStringLiteral("Doc1 P2"));
        const QString p3 = createSampleImage(imgDir.filePath(QStringLiteral("m3.png")), QStringLiteral("Doc2 P1"));
        const QString p4 = createSampleImage(imgDir.filePath(QStringLiteral("m4.png")), QStringLiteral("Doc2 P2"));

        // 1. Manual split inherits parent doc's custom subfolder; mixed flag stays false
        backend.addPageImagesForTesting({p1, p2, p3, p4}, 300);
        backend.setSelectedSubfolder(QStringLiteral("Archive/Mail"));
        QCOMPARE(backend.documentsHaveMixedSubfolders(), false);
        backend.toggleSplitAtPage(2);
        QCOMPARE(backend.documentCount(), 2);
        QCOMPARE(backend.documentsHaveMixedSubfolders(), false);
        backend.selectDocument(1);
        QCOMPARE(backend.selectedSubfolder(), QStringLiteral("Archive/Mail"));

        // 2. Diverging Doc 2 subfolder turns documentsHaveMixedSubfolders() true + models expose subfolders
        backend.setSelectedSubfolder(QStringLiteral("Tax/2026"));
        QCOMPARE(backend.documentsHaveMixedSubfolders(), true);
        const QVariantList docModels = backend.documentsModel();
        QCOMPARE(docModels.size(), 2);
        QCOMPARE(docModels.at(0).toMap().value(QStringLiteral("subfolder")).toString(),
                 QStringLiteral("Archive/Mail"));
        QCOMPARE(docModels.at(1).toMap().value(QStringLiteral("subfolder")).toString(),
                 QStringLiteral("Tax/2026"));

        // 3. applySubfolderToAllDocuments() syncs all docs to active doc's subfolder and clears mixed flag
        backend.selectDocument(0); // Archive/Mail
        backend.applySubfolderToAllDocuments();
        QCOMPARE(backend.documentsHaveMixedSubfolders(), false);
        QVERIFY(backend.statusMessage().contains(QStringLiteral("Archive/Mail")));
        backend.selectDocument(1);
        QCOMPARE(backend.selectedSubfolder(), QStringLiteral("Archive/Mail"));

        // 4. AI split inherits single pre-split custom subfolder when sp.subfolder is empty, honors explicit
        backend.clearAllSplits();
        QCOMPARE(backend.documentCount(), 1);
        backend.setSelectedSubfolder(QStringLiteral("Archive/Mail"));
        QList<AiDocSplit> splits{
            {1, QStringLiteral("2026-12-07"), QStringLiteral("Trade Confirmation"), QStringLiteral("Broker A"), {}},
            {3, QStringLiteral("2026-11-30"), QStringLiteral("Account Statement"), QStringLiteral("Bank B"), QStringLiteral("Tax/2026")},
        };
        backend.applySplitsForTesting(splits);
        QCOMPARE(backend.documentCount(), 2);
        backend.selectDocument(0);
        QCOMPARE(backend.selectedSubfolder(), QStringLiteral("Archive/Mail"));
        backend.selectDocument(1);
        QCOMPARE(backend.selectedSubfolder(), QStringLiteral("Tax/2026"));
        QCOMPARE(backend.documentsHaveMixedSubfolders(), true);

        // 5. archiveAllDocuments() across root + Archive/Mail reports both folders accurately and copies both
        backend.selectDocument(0);
        backend.setSelectedSubfolder(QString()); // root
        backend.selectDocument(1);
        backend.setSelectedSubfolder(QStringLiteral("Archive/Mail"));
        QCOMPARE(backend.documentsHaveMixedSubfolders(), true);

        backend.archiveAllDocuments();
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 10000);
        QVERIFY2(backend.errorMessage().isEmpty(), qPrintable(backend.errorMessage()));

        const QString pdfRoot = destDir.filePath(QStringLiteral("2026-12-07_Trade Confirmation_Broker A.pdf"));
        const QString pdfSub = destDir.filePath(QStringLiteral("Archive/Mail/2026-11-30_Account Statement_Bank B.pdf"));
        QVERIFY(QFileInfo::exists(pdfRoot));
        QVERIFY(QFileInfo::exists(pdfSub));
        QVERIFY(backend.statusMessage().contains(QStringLiteral("across 2 folders")));
        QVERIFY(backend.statusMessage().contains(QStringLiteral("Archive root")));
        QVERIFY(backend.statusMessage().contains(QStringLiteral("Archive/Mail")));
        QCOMPARE(backend.lastExportedPdfCount(), 2);

        backend.copyLastArchivedPdf();
        QCOMPARE(backend.statusMessage(), QStringLiteral("Copied 2 PDFs to clipboard."));
        const QClipboard *cb = QGuiApplication::clipboard();
        QVERIFY(cb != nullptr);
        const QMimeData *mime = cb->mimeData();
        QVERIFY(mime != nullptr);
        const QList<QUrl> clipUrls = mime->urls();
        QCOMPARE(clipUrls.size(), 2);
        QVERIFY(clipUrls.contains(QUrl::fromLocalFile(QFileInfo(pdfRoot).absoluteFilePath())));
        QVERIFY(clipUrls.contains(QUrl::fromLocalFile(QFileInfo(pdfSub).absoluteFilePath())));

        // 6. Same-folder archiveAllDocuments() uses clean single-folder message
        backend.clearDocument();
        backend.addPageImagesForTesting({p1, p2, p3, p4}, 300);
        backend.setSelectedSubfolder(QStringLiteral("Archive/Mail"));
        backend.toggleSplitAtPage(2);
        backend.selectDocument(0);
        backend.setSubject(QStringLiteral("FirstDoc"));
        backend.selectDocument(1);
        backend.setSubject(QStringLiteral("SecondDoc"));
        QCOMPARE(backend.documentsHaveMixedSubfolders(), false);
        backend.archiveAllDocuments();
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 10000);
        QVERIFY2(backend.errorMessage().isEmpty(), qPrintable(backend.errorMessage()));
        QVERIFY(backend.statusMessage().startsWith(QStringLiteral("Archived 2 PDFs to ")));
        QVERIFY(!backend.statusMessage().contains(QStringLiteral("across")));

        // 7. Archiver::fileManagerRevealGroups() handles multi-folder local & SMB sets cleanly
        const QString rootDoc = destDir.filePath(QStringLiteral("One.pdf"));
        const QString subDoc = destDir.filePath(QStringLiteral("Archive/Mail/Two.pdf"));
        QDir().mkpath(destDir.filePath(QStringLiteral("Archive/Mail")));
        write(rootDoc, "%PDF-1.4\n");
        write(subDoc, "%PDF-1.4\n");
        QString commonLocal;
        const QList<Archiver::RevealGroup> localGroups = Archiver::fileManagerRevealGroups({rootDoc, subDoc}, &commonLocal);
        QCOMPARE(localGroups.size(), 2);
        QCOMPARE(QDir::cleanPath(commonLocal), QDir::cleanPath(destDir.path()));

        QString commonSmb;
        const QList<Archiver::RevealGroup> smbGroups = Archiver::fileManagerRevealGroups({
            QStringLiteral("smb://files.local/Documents/One.pdf"),
            QStringLiteral("smb://files.local/Documents/999/999.3/Two.pdf"),
        }, &commonSmb);
        QCOMPARE(smbGroups.size(), 2);
        QCOMPARE(commonSmb, QStringLiteral("smb://files.local/Documents"));
    }

private:
    static void write(const QString &path, const QByteArray &contents)
    {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(contents), contents.size());
    }

    static QString createSampleImage(const QString &path, const QString &label)
    {
        QImage img(400, 520, QImage::Format_RGB32);
        img.fill(Qt::white);
        QPainter p(&img);
        p.setPen(Qt::black);
        p.drawText(40, 80, label);
        p.end();
        img.save(path, "PNG");
        return path;
    }

    static QString createVectorPdf(const QString &path, const QStringList &pageTexts)
    {
        QPdfWriter writer(path);
        writer.setPageSize(QPageSize(QPageSize::Letter));
        writer.setResolution(300);
        QPainter painter(&writer);
        painter.setFont(QFont(QStringLiteral("Sans"), 18));
        painter.setPen(Qt::black);
        for (int i = 0; i < pageTexts.size(); ++i) {
            if (i > 0)
                writer.newPage();
            painter.drawText(200, 300, pageTexts.at(i));
        }
        painter.end();
        return path;
    }

    static int pdfPageCount(const QString &path)
    {
        QProcess proc;
        proc.start(QStringLiteral("pdfinfo"), {path});
        if (!proc.waitForFinished(10000) || proc.exitCode() != 0)
            return -1;
        const QString out = QString::fromUtf8(proc.readAllStandardOutput());
        for (const QString &line : out.split(QLatin1Char('\n'))) {
            if (line.startsWith(QStringLiteral("Pages:")))
                return line.mid(6).trimmed().toInt();
        }
        return -1;
    }

    static int pdfPageRotation(const QString &path, int page)
    {
        QProcess proc;
        proc.start(QStringLiteral("pdfinfo"),
                   {QStringLiteral("-f"), QString::number(page), QStringLiteral("-l"), QString::number(page), path});
        if (!proc.waitForFinished(10000) || proc.exitCode() != 0)
            return -1;
        const QString out = QString::fromUtf8(proc.readAllStandardOutput());
        const QRegularExpression rotRe(QStringLiteral(R"re(^Page\s+\d+\s+rot:\s+(-?\d+))re"));
        for (const QString &line : out.split(QLatin1Char('\n'))) {
            const auto m = rotRe.match(line.trimmed());
            if (m.hasMatch())
                return m.captured(1).toInt();
        }
        return -1;
    }

    static QSizeF pdfPageSizePts(const QString &path)
    {
        QProcess proc;
        proc.start(QStringLiteral("pdfinfo"), {path});
        if (!proc.waitForFinished(10000) || proc.exitCode() != 0)
            return {};
        const QString out = QString::fromUtf8(proc.readAllStandardOutput());
        const QRegularExpression re(QStringLiteral(R"re(^Page\s+size:\s+([0-9.]+)\s+x\s+([0-9.]+)\s+pts)re"));
        for (const QString &line : out.split(QLatin1Char('\n'))) {
            const auto m = re.match(line.trimmed());
            if (m.hasMatch())
                return QSizeF(m.captured(1).toDouble(), m.captured(2).toDouble());
        }
        return {};
    }
};

QTEST_MAIN(PapertrayTests)
#include "papertray_tests.moc"
