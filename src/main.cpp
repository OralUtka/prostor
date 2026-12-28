// prostor — see what takes up the disks and what can be cleaned.

#include <QDateTime>
#include <QDir>
#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QTextStream>

#include "backend.h"
#include "health.h"
#include "theme.h"
#include "treemap.h"
#include "translator.h"
#include "updates.h"

int main(int argc, char *argv[]) {
    // "prostor suggest" prints the cleanup list without opening a window.
    const bool headless = argc > 1 && QByteArray(argv[1]) == "suggest";
    if (headless) qputenv("QT_QPA_PLATFORM", "offscreen");

    QGuiApplication app(argc, argv);
    app.setApplicationName("prostor");
    app.setApplicationVersion("0.3.0");
    app.setDesktopFileName("prostor");
    app.setWindowIcon(QIcon::fromTheme("prostor"));
    QQuickStyle::setStyle("Material");

    Translator translator;
    app.installTranslator(&translator);
    Theme theme;
    Backend backend;

    if (headless) {
        Environment env;
        env.home = QDir::homePath();
        for (const auto &m : readMounts())
            if (m.point.startsWith("/mnt/") || m.point.startsWith("/run/media/")) env.dataMounts << m.point;
        env.now = QDateTime::currentSecsSinceEpoch();
        ScanStats stats;
        QTextStream out(stdout);
        for (const auto &s : Rules::fixed(env, stats)) {
            out << backend.formatSize(double(s.size)) << "  " << s.title << '\n';
            for (const auto &item : s.items.mid(0, 5))
                out << "    " << backend.formatSize(double(item.size)) << "  " << item.path << '\n';
        }
        return 0;
    }

    qmlRegisterType<Treemap>("Prostor", 1, 0, "Treemap");
    qmlRegisterUncreatableType<Backend>("Prostor", 1, 0, "Backend", "from C++");

    Health health;
    QObject::connect(&backend, &Backend::busyChanged, &health, [&] { if (backend.busy()) health.refresh(); });
    Updates updates;
    updates.check();
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("updates", &updates);
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    engine.rootContext()->setContextProperty("translator", &translator);
    engine.rootContext()->setContextProperty("theme", &theme);
    engine.rootContext()->setContextProperty("backend", &backend);
    engine.rootContext()->setContextProperty("health", &health);
    QString shown = translator.language();
    QObject::connect(&translator, &Translator::changed, &backend, [&] {
        if (translator.language() == shown) return;
        shown = translator.language();
        backend.rescan();
        health.refresh();
    });
    engine.load(QUrl("qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty()) return 1;

    const QStringList args = app.arguments();
    backend.scan(args.size() > 1 ? QDir(args[1]).absolutePath() : QString());
    return app.exec();
}
