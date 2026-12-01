#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QImage>
#include <QMimeData>
#include <QPainter>
#include <QPdfWriter>
#include <QSignalSpy>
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
            {1, img1, 0, 300, false, 0.0, {}, {}},
            {2, img2, 90, 300, false, 0.0, {}, {}},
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
        QVERIFY2(Archiver::assemblePdf({{1, img1, 0, 300, false, 0.0, {}, {}}}, pdf1, &err), qPrintable(err));
        QVERIFY2(Archiver::assemblePdf({{2, img2, 0, 300, false, 0.0, {}, {}}}, pdf2, &err), qPrintable(err));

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
        PageItem p{7, QStringLiteral("/tmp/p.png"), 0, 300, false, 0.0, {}, {}};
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
        QVERIFY2(Archiver::assemblePdf({{id1, img1, 0, 300, false, 0.0, {}, {}}}, cachedPdf1, &err), qPrintable(err));
        QVERIFY2(Archiver::assemblePdf({{id2, img2, 0, 300, false, 0.0, {}, {}}}, cachedPdf2, &err), qPrintable(err));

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

        PageItem p{9, QStringLiteral("/tmp/p9.png"), 0, 300, false, 0.0, QStringLiteral("none"), {}};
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

        // Recent senders deduplicate, promote to front, and stay capped at 12.
        for (int i = 1; i <= 15; ++i)
            s.recordRecentSender(QStringLiteral("Vendor %1").arg(i));
        QCOMPARE(s.recentSenders.size(), 12);
        QCOMPARE(s.recentSenders.first(), QStringLiteral("Vendor 15"));
        s.recordRecentSender(QStringLiteral("  Vendor 10  "));
        QCOMPARE(s.recentSenders.size(), 12);
        QCOMPARE(s.recentSenders.first(), QStringLiteral("Vendor 10"));

        // Atomic save leaves no temporary residue and round-trips cleanly.
        s.ocrCleanMode = QStringLiteral("final");
        QVERIFY(s.saveToFile(path));
        QVERIFY(QDir(dir.path()).entryList({QStringLiteral("*.tmp")}, QDir::Files).isEmpty());
        AppSettings reloaded;
        QVERIFY(reloaded.loadFromFile(path));
        QCOMPARE(reloaded.ocrCleanMode, QStringLiteral("final"));
        QCOMPARE(reloaded.recentSenders, s.recentSenders);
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
            PageItem itemA{101, pA, 0, 300, false, 0.0, QStringLiteral("none"), {}};
            PageItem itemB{102, pB, 0, 300, false, 0.0, QStringLiteral("none"), {}};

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
            PageItem pg1{1, QString(), 0, 150, false, 0.0, QString(), {}};
            PageItem pg2{2, QString(), 0, 150, false, 0.0, QString(), {}};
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
        PageItem uncropped{7, p1, 0, 200, false, 0.0, QStringLiteral("none"), {}};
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

QTEST_MAIN(PapertrayTests)
#include "papertray_tests.moc"
