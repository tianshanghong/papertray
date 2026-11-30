#include <QDir>
#include <QFile>
#include <QImage>
#include <QPainter>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include "ainamer.h"
#include "archiver.h"
#include "backend.h"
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

        QList<PageItem> pages{{1, img1, 0, 300}, {2, img2, 90, 300}};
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
            backend.saveSettings("/tmp/my-archive", "Contracts", "{date} - {sender} - {subject}", false, "eng", false,
                                 QStringLiteral("agy"));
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
