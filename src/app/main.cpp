#include "bench.h"
#include "config.h"
#include "core/location.h"
#include "fm1.h"
#include "keymap.h"
#include "mainwindow.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QFile>
#include <QIcon>
#include <QLoggingCategory>
#include <cstdio>

int main(int argc, char** argv)
{
    bench::init();
    // Qt's text-input-v3 client logs "Trying to disable ... but 0x0 is
    // focused" on every focus change under wlroots compositors; it is
    // Qt's own bookkeeping, nothing the app can act on.
    QLoggingCategory::setFilterRules(QStringLiteral("qt.qpa.wayland.textinput.warning=false"));
    QApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("superfar"));
    QCoreApplication::setApplicationVersion(QStringLiteral(SUPERFAR_VERSION));
    QGuiApplication::setDesktopFileName(QStringLiteral("superfar"));
    // Installed: the hicolor set. Run from the build tree: the embedded copies.
    QIcon icon = QIcon::fromTheme(QStringLiteral("superfar"));
    if (icon.isNull())
        for (int size : {16, 22, 24, 32, 48, 64, 128, 256})
            icon.addFile(QStringLiteral(":/icons/%1x%1/apps/superfar.png").arg(size));
    QGuiApplication::setWindowIcon(icon);

    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Dual-pane file manager"));
    parser.addHelpOption();
    parser.addVersionOption();
    // Both optional: without them the session comes back.
    parser.addPositionalArgument(QStringLiteral("left"), QStringLiteral("Folder for the left pane"), QStringLiteral("[left"));
    parser.addPositionalArgument(QStringLiteral("right"), QStringLiteral("Folder for the right pane"), QStringLiteral("[right]]"));
    // For tools/bench.sh, not for the help: an empty window to measure against.
    QCommandLineOption baseline(QStringLiteral("baseline"), QStringLiteral("Open an empty window"));
    baseline.setFlags(QCommandLineOption::HiddenFromHelp);
    parser.addOption(baseline);
    parser.process(app);

    if (parser.isSet(baseline)) {
        QMainWindow empty;
        empty.setWindowTitle(QStringLiteral("superfar"));
        empty.resize(1100, 700);
        empty.show();
        return app.exec();
    }

    Config config;
    // What QSettings drops from a line (the keys after an unquoted
    // semicolon) only the file's text still shows.
    const QStringList unquoted = config.unquotedKeyLines();
    config.writeDefaultKeys(keymap::defaults(), keymap::retiredDefaults(), QStringLiteral(SUPERFAR_VERSION));
    const QStringList problems = keymap::applyBindings(config.keyBindings()) + unquoted;
    for (const QString& problem : problems)
        fprintf(stderr, "superfar: config [keys]: %s\n", qPrintable(problem));

    const QStringList args = parser.positionalArguments();
    auto at = [&](int i) {
        return args.size() > i ? core::Location::fromCommandLine(QFile::encodeName(args[i])) : core::Location();
    };
    MainWindow window(&config, at(0), at(1));
    FileManager1::publish(&window);  // another instance may own the name; that is fine
    window.show();
    // A line of the config that did not get what it asks for is said in
    // the window too: stderr is nowhere when the app starts from a menu.
    if (!problems.isEmpty())
        window.showMessage(problems.size() == 1
                               ? QStringLiteral("superfar.ini [keys]: %1").arg(problems.first())
                               : QStringLiteral("superfar.ini [keys]: %1 (and %2 more, on stderr)")
                                     .arg(problems.first())
                                     .arg(problems.size() - 1));
    return app.exec();
}
