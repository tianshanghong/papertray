#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QImage>
#include <QMimeData>
#include <QPainter>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include "ainamer.h"
#include "archiver.h"
#include "backend.h"
#include "enhancer.h"
#include "filepicker.h"
#include "scanner.h"
#include "theme.h"
#include "translator.h"

class FakeFilePicker : public FilePicker {
    Q_OBJECT

public:
    using FilePicker::FilePicker;
    QStringList nextFiles;
    QString nextFolder;
    QString nextSaveFile;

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
        if (nextSaveFile.isEmpty())
            emit cancelled();
        else
            emit saveFilePicked(nextSaveFile);
    }
};

class FolioTests : public QObject {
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
        const QString uri = QStringLiteral("smb://fileserver.local/shared/999 - Archive - 存档");
        QCOMPARE(Archiver::isSmbDestination(uri), true);
        QCOMPARE(Archiver::smbShareRoot(uri), QStringLiteral("smb://fileserver.local/shared"));
        QCOMPARE(Archiver::joinDestination(uri, QStringLiteral("Mail & Bills"), QStringLiteral("2026-11-29_Bill_Co.pdf")),
                 QStringLiteral("smb://fileserver.local/shared/999%20-%20Archive%20-%20%E5%AD%98%E6%A1%A3/Mail%20&%20Bills/2026-11-29_Bill_Co.pdf"));
        QCOMPARE(Archiver::isSmbDestination(QStringLiteral("/home/user/Archive")), false);
        QCOMPARE(Archiver::joinDestination(QStringLiteral("/tmp/archive"), QStringLiteral("Letters"), QStringLiteral("a.pdf")),
                 QStringLiteral("/tmp/archive/Letters/a.pdf"));
    }

    void scannerListAndOptionParsing()
    {
        const QString rawList = QStringLiteral(
            "v4l:/dev/video1|Noname|FaceTime HD Camera|virtual device\n"
            "escl:http://192.168.1.73:80|Brother|DCP-L2550DW series|eSCL scanner\n"
            "airscan:e0:Brother DCP-L2550DW series|eSCL|Brother DCP-L2550DW series|ip=192.168.1.73\n");
        const auto filtered = Scanner::parseDeviceList(rawList, false);
        QCOMPARE(filtered.size(), 2);
        QCOMPARE(filtered.at(0).id, QStringLiteral("escl:http://192.168.1.73:80"));
        QCOMPARE(filtered.at(1).id, QStringLiteral("airscan:e0:Brother DCP-L2550DW series"));
        QCOMPARE(filtered.at(0).displayLabel, QStringLiteral("Brother DCP-L2550DW series (escl)"));
        QCOMPARE(filtered.at(1).displayLabel, QStringLiteral("Brother DCP-L2550DW series (airscan)"));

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
            {1, img1, 0, 300, false, 0.0, {}},
            {2, img2, 90, 300, false, 0.0, {}},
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
            {1, QStringLiteral("2026-11-01"), QStringLiteral("Tax Return"), QStringLiteral("IRS")},
            {3, QStringLiteral("2026-11-15"), QStringLiteral("Water Bill"), QStringLiteral("City Water")},
            {4, QStringLiteral("2026-11-20"), QStringLiteral("NDA"), QStringLiteral("Acme")},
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
        QVERIFY2(Archiver::assemblePdf({{1, img1, 0, 300, false, 0.0, {}}}, pdf1, &err), qPrintable(err));
        QVERIFY2(Archiver::assemblePdf({{2, img2, 0, 300, false, 0.0, {}}}, pdf2, &err), qPrintable(err));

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
        PageItem p{7, QStringLiteral("/tmp/p.png"), 0, 300, false, 0.0, {}};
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
        QVERIFY2(Archiver::assemblePdf({{id1, img1, 0, 300, false, 0.0, {}}}, cachedPdf1, &err), qPrintable(err));
        QVERIFY2(Archiver::assemblePdf({{id2, img2, 0, 300, false, 0.0, {}}}, cachedPdf2, &err), qPrintable(err));

        backend.setPreOcrPdfForTesting(id1, cachedPdf1);
        QCOMPARE(backend.preOcrReadyCount(), 1);
        backend.setPreOcrPdfForTesting(id2, cachedPdf2);
        QCOMPARE(backend.preOcrReadyCount(), 2);

        backend.setDateText(QStringLiteral("2026-11-29"));
        backend.setSubject(QStringLiteral("Merged OCR Test"));
        backend.setSender(QStringLiteral("Folio"));
        backend.archiveDocument();

        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 10000);
        QVERIFY2(backend.errorMessage().isEmpty(), qPrintable(backend.errorMessage()));

        const QString archived = destDir.filePath(QStringLiteral("2026-11-29_Merged OCR Test_Folio.pdf"));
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
                       QStringLiteral("Folio document scan line number %1 with sufficient horizontal span 2026").arg(row + 1));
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

        QVariantMap s;
        s.insert(QStringLiteral("archiveDestination"), imgDir.path());
        s.insert(QStringLiteral("defaultSubfolder"), QStringLiteral("Enhanced"));
        s.insert(QStringLiteral("namingTemplate"), QStringLiteral("{date}_{title}_{party}"));
        s.insert(QStringLiteral("autoDeskew"), false);
        s.insert(QStringLiteral("defaultEnhanceMode"), QStringLiteral("document"));
        s.insert(QStringLiteral("skipBlankPages"), true);
        s.insert(QStringLiteral("ocrEnabled"), true);
        s.insert(QStringLiteral("ocrLanguage"), QStringLiteral("eng"));
        s.insert(QStringLiteral("ocrAutoRotate"), false);
        s.insert(QStringLiteral("ocrDeskew"), false);
        s.insert(QStringLiteral("ocrCleanMode"), QStringLiteral("final"));
        s.insert(QStringLiteral("ocrOptimize"), 2);
        backend.saveAllSettings(s);
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 5000);

        Backend reloaded(cfgDir.path(), &picker);
        QCOMPARE(reloaded.autoDeskew(), false);
        QCOMPARE(reloaded.defaultEnhanceMode(), QStringLiteral("document"));
        QCOMPARE(reloaded.skipBlankPages(), true);
        QCOMPARE(reloaded.ocrAutoRotate(), false);
        QCOMPARE(reloaded.ocrDeskew(), false);
        QCOMPARE(reloaded.ocrCleanMode(), QStringLiteral("final"));
        QCOMPARE(reloaded.ocrClean(), true);
        QCOMPARE(reloaded.ocrOptimize(), 2);

        PageItem p{9, QStringLiteral("/tmp/p9.png"), 0, 300, false, 0.0, QStringLiteral("none")};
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
};

QTEST_MAIN(FolioTests)
#include "folio_tests.moc"
