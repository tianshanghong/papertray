// Papertray — scan, OCR, name, and archive letters and contracts.

#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QUrl>

#include "backend.h"
#include "cli.h"
#include "theme.h"
#include "translator.h"

int main(int argc, char *argv[]) {
    const bool headless = shouldRunHeadless(argc, argv);
    if (headless) {
        qputenv("QT_QPA_PLATFORM", "offscreen");
        qunsetenv("QT_QPA_PLATFORMTHEME");
    }

    QGuiApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("papertray"));
    app.setApplicationVersion(QStringLiteral("0.6.0"));

    if (headless)
        return runHeadlessCli(app);

    // Matches the window to papertray.desktop so the compositor and launcher apply its icon.
    app.setDesktopFileName(QStringLiteral("papertray"));
    app.setWindowIcon(QIcon::fromTheme(QStringLiteral("papertray")));

    QQuickStyle::setStyle(QStringLiteral("Material"));

    Translator translator;
    app.installTranslator(&translator);

    Theme theme;
    Backend backend;

    QQmlApplicationEngine engine;
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    engine.addImageProvider(QStringLiteral("page"), backend.imageProvider());
    backend.setImageProviderOwned();
    engine.rootContext()->setContextProperty(QStringLiteral("translator"), &translator);
    engine.rootContext()->setContextProperty(QStringLiteral("theme"), &theme);
    engine.rootContext()->setContextProperty(QStringLiteral("backend"), &backend);
    engine.load(QUrl(QStringLiteral("qrc:/Main.qml")));
    if (engine.rootObjects().isEmpty())
        return 1;

    backend.initialize();

    const QString openPath = initialOpenFileArg(argc, argv);
    if (!openPath.isEmpty())
        backend.importLocalFiles({openPath});

    return app.exec();
}
