// The config file: key bindings, session round trip, frecency ranking.
#include "config.h"
#include "core/match.h"

#include <QElapsedTimer>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

namespace {
QByteArray slurp(const QString& path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}
} // namespace

class ConfigTest : public QObject {
    Q_OBJECT
private Q_SLOTS:
    void sessionRoundTrip();
    void keysWrittenOnce();
    void oldDefaultsMigrateOnce();
    void theFileKeepsItsText();
    void historyRanking();
    void columns();
    void handWrittenLists();
    void columnLayout();
    void damagedState();
    void keyLinesWithSeveralKeys();
    void stateSeparate();
    void abbreviationMatch();
};

void ConfigTest::sessionRoundTrip()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString path = tmp.path() + "/superfar.ini";
    {
        Config c(path);
        QVERIFY(!c.session().valid);
        Config::Session s;
        s.left = {{QStringLiteral("file:///usr"), false, true, false, false, {}, {}, false},
                  {QStringLiteral("file:///etc"), true, false, true, false, {}, QStringLiteral("modified"), true}};
        s.right = {{QStringLiteral("file:///tmp"), false, false, false, false, {}, {}, false}};
        s.leftActive = 1;
        s.activePane = QStringLiteral("right");
        s.tree = false;
        c.saveSession(s);
        c.setWindowSize(QSize(1200, 800));
        c.sync();
    }
    Config c(path);
    const Config::Session s = c.session();
    QVERIFY(s.valid);
    QCOMPARE(s.left.size(), 2);
    QCOMPARE(s.left[0].uri, QStringLiteral("file:///usr"));
    QVERIFY(s.left[0].locked);
    QVERIFY(s.left[1].hidden);
    QVERIFY(s.left[1].sizes);
    QVERIFY(s.left[0].sort.isEmpty());
    QVERIFY(!s.left[0].descending);
    QCOMPARE(s.left[1].sort, QStringLiteral("modified"));
    QVERIFY(s.left[1].descending);
    QVERIFY(!s.tree);
    QCOMPARE(s.right.size(), 1);
    QCOMPARE(s.leftActive, 1);
    QCOMPARE(s.activePane, QStringLiteral("right"));
    QCOMPARE(c.windowSize(), QSize(1200, 800));
}

void ConfigTest::keysWrittenOnce()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString path = tmp.path() + "/superfar.ini";
    Config c(path);
    c.writeDefaultKeys({{QStringLiteral("Copy"), {QStringLiteral("F5")}},
                        {QStringLiteral("GoUp"), {QStringLiteral("Backspace"), QStringLiteral("Left")}}});
    c.sync();
    auto keys = c.keyBindings();
    QCOMPARE(keys.value(QStringLiteral("GoUp")), QStringList({QStringLiteral("Backspace"), QStringLiteral("Left")}));

    // The user edits one; defaults are not rewritten over it.
    QSettings edit(path, QSettings::IniFormat);
    edit.setValue(QStringLiteral("keys/Copy"), QStringLiteral("Ctrl+F5"));
    edit.setValue(QStringLiteral("keys/Move"), QString());
    edit.sync();
    Config again(path);
    again.writeDefaultKeys({{QStringLiteral("Copy"), {QStringLiteral("F5")}}, {QStringLiteral("MarkUp"), {QStringLiteral("Shift+Up")}}});
    keys = again.keyBindings();
    QCOMPARE(keys.value(QStringLiteral("Copy")), QStringList({QStringLiteral("Ctrl+F5")}));
    QCOMPARE(keys.value(QStringLiteral("MarkUp")), QStringList({QStringLiteral("Shift+Up")}));  // new command, new line

    // A line still at an older default takes the new one; an edited line stays.
    edit.setValue(QStringLiteral("keys/Mark"), QStringLiteral("Insert"));
    edit.setValue(QStringLiteral("keys/Rename"), QStringLiteral("Ctrl+R"));
    edit.sync();
    Config third(path);
    third.writeDefaultKeys({{QStringLiteral("Mark"), {QStringLiteral("Insert"), QStringLiteral("Shift+Down")}},
                            {QStringLiteral("Rename"), {QStringLiteral("F2")}}},
                           {{QStringLiteral("Mark"), QStringLiteral("Insert"), QStringLiteral("0.5")},
                            {QStringLiteral("Rename"), QStringLiteral("F2"), QStringLiteral("0.5")}});
    keys = third.keyBindings();
    QCOMPARE(keys.value(QStringLiteral("Mark")), QStringList({QStringLiteral("Insert"), QStringLiteral("Shift+Down")}));
    QCOMPARE(keys.value(QStringLiteral("Rename")), QStringList({QStringLiteral("Ctrl+R")}));
    QVERIFY(keys.contains(QStringLiteral("Move")));
    QVERIFY(keys.value(QStringLiteral("Move")).isEmpty());  // unbound
}

void ConfigTest::oldDefaultsMigrateOnce()
{
    // A line that reads as an old default was rewritten on every start,
    // also when the user had set it so (About= to unbind, as the README
    // says; Preview=Ctrl+Q) (#159).
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString path = tmp.path() + "/superfar.ini";
    const QList<QPair<QString, QStringList>> defaults = {{QStringLiteral("About"), {QStringLiteral("Shift+F1")}},
                                                         {QStringLiteral("Preview"), {QStringLiteral("Ctrl+F4"), QStringLiteral("Ctrl+Q")}},
                                                         {QStringLiteral("Copy"), {QStringLiteral("F5")}}};
    const QList<Config::RetiredKey> retired = {{QStringLiteral("About"), QString(), QStringLiteral("0.7")},
                                               {QStringLiteral("Preview"), QStringLiteral("Ctrl+Q"), QStringLiteral("0.8")},
                                               {QStringLiteral("Preview"), QStringLiteral("Ctrl+F8;Ctrl+Q"), QStringLiteral("0.9.5")}};
    auto start = [&](const QString& version) {
        Config c(path);
        c.writeDefaultKeys(defaults, retired, version);
        c.sync();
        return c.keyBindings();
    };
    auto set = [&](const QString& key, const QString& value) {
        QSettings edit(path, QSettings::IniFormat);
        edit.setValue(QStringLiteral("keys/") + key, value);
    };

    // A config as 0.6 wrote it, with no record of what it has seen:
    // every old default in it goes.
    set(QStringLiteral("About"), QString());
    set(QStringLiteral("Preview"), QStringLiteral("Ctrl+Q"));
    auto keys = start(QStringLiteral("0.9.9"));
    QCOMPARE(keys.value(QStringLiteral("About")), QStringList({QStringLiteral("Shift+F1")}));
    QCOMPARE(keys.value(QStringLiteral("Preview")), QStringList({QStringLiteral("Ctrl+F4"), QStringLiteral("Ctrl+Q")}));

    // The user sets both back. They stay, on this version and the next.
    set(QStringLiteral("About"), QString());
    set(QStringLiteral("Preview"), QStringLiteral("Ctrl+Q"));
    for (const char* version : {"0.9.9", "0.9.9", "1.0.0"}) {
        keys = start(QString::fromLatin1(version));
        QVERIFY(keys.contains(QStringLiteral("About")));
        QVERIFY(keys.value(QStringLiteral("About")).isEmpty());
        QCOMPARE(keys.value(QStringLiteral("Preview")), QStringList({QStringLiteral("Ctrl+Q")}));
    }

    // A later version retires a default: a line still at it moves, once.
    const QList<Config::RetiredKey> more = retired + QList<Config::RetiredKey>{{QStringLiteral("Copy"), QStringLiteral("F5"), QStringLiteral("1.1")}};
    const QList<QPair<QString, QStringList>> next = {{QStringLiteral("Copy"), {QStringLiteral("F5"), QStringLiteral("Ctrl+F5")}}};
    {
        Config c(path);
        c.writeDefaultKeys(next, more, QStringLiteral("1.1.0"));
        QCOMPARE(c.keyBindings().value(QStringLiteral("Copy")), QStringList({QStringLiteral("F5"), QStringLiteral("Ctrl+F5")}));
        QVERIFY(c.keyBindings().value(QStringLiteral("About")).isEmpty());
    }
    set(QStringLiteral("Copy"), QStringLiteral("F5"));
    {
        Config c(path);
        c.writeDefaultKeys(next, more, QStringLiteral("1.1.0"));
        QCOMPARE(c.keyBindings().value(QStringLiteral("Copy")), QStringList({QStringLiteral("F5")}));
    }

    // A state from a version that kept no record: the last version run
    // is what the config has seen.
    QTemporaryDir other;
    const QString path2 = other.path() + "/superfar.ini";
    {
        Config c(path2);
        c.setLastVersion(QStringLiteral("0.9.9"));
        c.sync();
        QSettings edit(path2, QSettings::IniFormat);
        edit.setValue(QStringLiteral("keys/About"), QString());
    }
    Config c(path2);
    c.writeDefaultKeys(defaults, retired, QStringLiteral("1.0.0"));
    QVERIFY(c.keyBindings().value(QStringLiteral("About")).isEmpty());
}

void ConfigTest::theFileKeepsItsText()
{
    // The config is the user's file. A line added for a new command went
    // in through QSettings, which wrote the whole file anew: no comments,
    // keys sorted, [columns/left] turned into [columns] (#160).
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString real = tmp.path() + "/dotfiles/superfar.ini";
    const QString path = tmp.path() + "/superfar.ini";
    QVERIFY(QDir().mkpath(tmp.path() + "/dotfiles"));
    const QByteArray before = "; mine, kept in a dotfiles repository\n"
                              "[layout]\n"
                              "split=stacked\n"
                              "\n"
                              "[keys]\n"
                              "; the two I use most, the other way round\n"
                              "Move=F5\n"
                              "Copy=\"F6;Ctrl+F6\"\n"
                              "Preview=Ctrl+Q\n"
                              "this line is not one\n"
                              "\n"
                              "[columns/left]\n"
                              "order=name, size\n"
                              "; the end";  // and no newline after it
    auto text = [&] {
        QFile f(real);
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    };
    {
        QFile f(real);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(before);
    }
    QVERIFY(QFile::link(real, path));  // as a dotfile manager places it
    const QList<QPair<QString, QStringList>> defaults = {
        {QStringLiteral("Copy"), {QStringLiteral("F5")}},
        {QStringLiteral("Move"), {QStringLiteral("F6")}},
        {QStringLiteral("Mkdir"), {QStringLiteral("F7")}},
        {QStringLiteral("Preview"), {QStringLiteral("Ctrl+F4"), QStringLiteral("Ctrl+Q")}},
        {QStringLiteral("GoUp"), {QStringLiteral("Backspace"), QStringLiteral("Left")}},
        {QStringLiteral("About"), {}}};
    const QList<Config::RetiredKey> retired = {{QStringLiteral("Preview"), QStringLiteral("Ctrl+Q"), QStringLiteral("0.8")}};
    QByteArray after = before;
    after.replace("Preview=Ctrl+Q\n", "Preview=\"Ctrl+F4;Ctrl+Q\"\n");
    after.replace("this line is not one\n", "this line is not one\nMkdir=F7\nGoUp=\"Backspace;Left\"\nAbout=\n");
    after += '\n';
    for (int start = 0; start < 2; ++start) {
        Config c(path);
        c.writeDefaultKeys(defaults, retired, QStringLiteral("0.9.9"));
        c.sync();
        QCOMPARE(text(), after);  // the new lines and the old default's, nothing else; then nothing at all
        QVERIFY(QFileInfo(path).isSymLink());
        const auto keys = c.keyBindings();
        QCOMPARE(keys.value(QStringLiteral("Copy")), QStringList({QStringLiteral("F6"), QStringLiteral("Ctrl+F6")}));
        QCOMPARE(keys.value(QStringLiteral("GoUp")), QStringList({QStringLiteral("Backspace"), QStringLiteral("Left")}));
        QCOMPARE(keys.value(QStringLiteral("Preview")), QStringList({QStringLiteral("Ctrl+F4"), QStringLiteral("Ctrl+Q")}));
        QVERIFY(keys.contains(QStringLiteral("About")) && keys.value(QStringLiteral("About")).isEmpty());
        QVERIFY(c.stackedSplit());
        QCOMPARE(c.columns(QStringLiteral("left")).order, QStringList({QStringLiteral("name"), QStringLiteral("size")}));
    }

    // No file: one is made, in the order of the commands, saying what it is.
    const QString fresh = tmp.path() + "/new/superfar.ini";
    {
        Config c(fresh);
        c.writeDefaultKeys(defaults);
        QCOMPARE(c.keyBindings().size(), 6);
        QCOMPARE(c.keyBindings().value(QStringLiteral("GoUp")), QStringList({QStringLiteral("Backspace"), QStringLiteral("Left")}));
    }
    QFile made(fresh);
    QVERIFY(made.open(QIODevice::ReadOnly));
    const QList<QByteArray> lines = made.readAll().split('\n');
    QVERIFY(lines.value(0).startsWith(';'));
    QCOMPARE(lines.mid(1), QList<QByteArray>({"[keys]", "Copy=F5", "Move=F6", "Mkdir=F7", "Preview=\"Ctrl+F4;Ctrl+Q\"",
                                              "GoUp=\"Backspace;Left\"", "About=", ""}));

    // A file with no [keys] gets the section at its end; keys that need
    // more than quotes come back as they went.
    const QString bare = tmp.path() + "/bare.ini";
    {
        QFile f(bare);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("[layout]\r\npreview=third\r\n");
    }
    Config c(bare);
    c.writeDefaultKeys({{QStringLiteral("A"), {QStringLiteral("Ctrl+\\"), QStringLiteral("Ctrl+,")}},
                        {QStringLiteral("B"), {QStringLiteral("Ctrl+\"")}},
                        {QStringLiteral("C"), {QStringLiteral("@")}}});
    QVERIFY(c.previewThirdSlot());
    QCOMPARE(c.keyBindings().value(QStringLiteral("A")), QStringList({QStringLiteral("Ctrl+\\"), QStringLiteral("Ctrl+,")}));
    QCOMPARE(c.keyBindings().value(QStringLiteral("B")), QStringList({QStringLiteral("Ctrl+\"")}));
    QCOMPARE(c.keyBindings().value(QStringLiteral("C")), QStringList({QStringLiteral("@")}));
    QFile b(bare);
    QVERIFY(b.open(QIODevice::ReadOnly));
    QVERIFY(b.readAll().startsWith("[layout]\r\npreview=third\r\n\n[keys]\n"));
}

void ConfigTest::historyRanking()
{
    const qint64 now = 1'000'000'000;
    QList<Config::Visit> visits = {
        {QStringLiteral("file:///home/me/projects"), 3, now - 3600},         // recent, 3 visits
        {QStringLiteral("file:///home/me/Downloads"), 20, now - 30 * 86400},  // old, many visits
        {QStringLiteral("file:///usr/share/doc"), 1, now - 60},
        {QStringLiteral("file:///var/log"), 50, now - 2 * 86400},
    };
    QVERIFY(Config::frecency(visits[0], now) > Config::frecency(visits[1], now));

    auto all = Config::rank(visits, QString(), now);
    QCOMPARE(all.first().uri, QStringLiteral("file:///var/log"));  // 50 * 50

    // Prefix match beats a better frecency that only matches as a subsequence.
    auto pro = Config::rank(visits, QStringLiteral("file:///home/me/pro"), now);
    QCOMPARE(pro.first().uri, QStringLiteral("file:///home/me/projects"));
    auto dl = Config::rank(visits, QStringLiteral("downl"), now);
    QCOMPARE(dl.size(), 1);
    auto abbr = Config::rank(visits, QStringLiteral("h/me/d"), now);  // word starts
    QCOMPARE(abbr.size(), 1);
    QCOMPARE(abbr.first().uri, QStringLiteral("file:///home/me/Downloads"));
    auto none = Config::rank(visits, QStringLiteral("zzz"), now);
    QVERIFY(none.isEmpty());

    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    Config c(tmp.path() + "/superfar.ini");
    c.recordVisit(QStringLiteral("file:///home/me/a b"), now);
    c.recordVisit(QStringLiteral("file:///home/me/a b"), now + 1);
    c.recordVisit(QStringLiteral("file:///etc"), now);
    const auto h = c.history();
    QCOMPARE(h.size(), 2);
    for (const auto& v : h)
        if (v.uri == QStringLiteral("file:///home/me/a b"))
            QCOMPARE(v.count, 2);
}

void ConfigTest::columns()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    Config c(tmp.path() + "/superfar.ini");
    c.setColumnWidth(QStringLiteral("left"), QStringLiteral("size"), 120);
    QSettings edit(tmp.path() + "/superfar.ini", QSettings::IniFormat);
    c.sync();
    edit.setValue(QStringLiteral("columns/right/hidden"), QStringLiteral("items,modified"));
    edit.sync();
    Config again(tmp.path() + "/superfar.ini");
    QCOMPARE(again.columns(QStringLiteral("left")).widths.value(QStringLiteral("size")), 120);
    QCOMPARE(again.columns(QStringLiteral("right")).hidden, QStringList({QStringLiteral("items"), QStringLiteral("modified")}));
}

void ConfigTest::handWrittenLists()
{
    // As a person types them: QSettings reads an unquoted a,b as a list.
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    {
        QFile f(tmp.path() + "/superfar.ini");
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("[columns/left]\nhidden=items,modified\n"
                "[columns/right]\nhidden=\"items, modified\"\n"
                "[keys]\nCopy=Ctrl+,\nMove=F6\n");
    }
    Config c(tmp.path() + "/superfar.ini");
    const QStringList both{QStringLiteral("items"), QStringLiteral("modified")};
    QCOMPARE(c.columns(QStringLiteral("left")).hidden, both);
    QCOMPARE(c.columns(QStringLiteral("right")).hidden, both);
    QCOMPARE(c.keyBindings().value(QStringLiteral("Copy")), QStringList{QStringLiteral("Ctrl+,")});
    QCOMPARE(c.keyBindings().value(QStringLiteral("Move")), QStringList{QStringLiteral("F6")});
}

void ConfigTest::columnLayout()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString path = tmp.path() + "/superfar.ini";
    const QString left = QStringLiteral("left"), right = QStringLiteral("right");
    {
        // The user's seed, typed by hand, and no state yet.
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("[columns/left]\norder=name,modified,size\nhidden=items\n");
    }
    const QByteArray seed = [&] { QFile f(path); return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray(); }();
    {
        Config c(path);
        QCOMPARE(c.columns(left).order, QStringList({"name", "modified", "size"}));
        QCOMPARE(c.columns(left).hidden, QStringList{"items"});
        QVERIFY(c.columns(right).order.isEmpty());
        // A change from the window goes to the state, both lists at once.
        c.setColumnLayout(left, {"name", "size", "items", "modified"}, {});
        c.setColumnLayout(right, {"name", "items", "size", "modified"}, {"size", "modified"});
        c.setColumnWidth(right, QStringLiteral("size"), 77);
        c.sync();
    }
    {
        Config c(path);
        // The state wins as a whole: its empty hidden set, not the seed's.
        QCOMPARE(c.columns(left).order, QStringList({"name", "size", "items", "modified"}));
        QCOMPARE(c.columns(left).hidden, QStringList());
        QCOMPARE(c.columns(right).order, QStringList({"name", "items", "size", "modified"}));
        QCOMPARE(c.columns(right).hidden, QStringList({"size", "modified"}));
        QCOMPARE(c.columns(right).widths.value(QStringLiteral("size")), 77);
        // Reset forgets the state's part: the seed again, widths gone.
        c.resetColumns(left);
        c.resetColumns(right);
        QCOMPARE(c.columns(left).order, QStringList({"name", "modified", "size"}));
        QCOMPARE(c.columns(left).hidden, QStringList{"items"});
        QVERIFY(c.columns(right).order.isEmpty());
        QVERIFY(c.columns(right).hidden.isEmpty());
        QVERIFY(c.columns(right).widths.isEmpty());
        c.sync();
    }
    // The config is the user's: none of this wrote to it, and its
    // order= did not migrate into the state as a width would.
    QFile f(path);
    QVERIFY(f.open(QIODevice::ReadOnly));
    QCOMPARE(f.readAll(), seed);
}

void ConfigTest::keyLinesWithSeveralKeys()
{
    // The form the docs give is the quoted one. Typed without quotes,
    // QSettings takes the semicolon for a comment: only the first key
    // arrives, and the start-up report says which line to quote.
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    {
        QFile f(tmp.path() + "/superfar.ini");
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("; a comment line\n[keys]\nGoUp=\"Backspace;Left\"\nMark=Ins;Shift+Down\nCopy=F5\nQuit=\n"
                "[layout]\nsplit=stacked;not a key line\n");
    }
    Config c(tmp.path() + "/superfar.ini");
    const auto keys = c.keyBindings();
    QCOMPARE(keys.value(QStringLiteral("GoUp")), QStringList({QStringLiteral("Backspace"), QStringLiteral("Left")}));
    QCOMPARE(keys.value(QStringLiteral("Mark")), QStringList{QStringLiteral("Ins")});
    const QStringList problems = c.unquotedKeyLines();
    QCOMPARE(problems.size(), 1);
    QVERIFY(problems.first().startsWith(QStringLiteral("Mark:")));
    QVERIFY(problems.first().contains(QStringLiteral("Mark=\"Ins;Shift+Down\"")));
    // A new command's line is added without touching the others (#160):
    // the line stays as typed, so the report is made until it is put
    // right. What the app writes itself is quoted and raises nothing.
    c.writeDefaultKeys({{QStringLiteral("Activate"), {QStringLiteral("Right"), QStringLiteral("Return")}}});
    c.sync();
    Config again(tmp.path() + "/superfar.ini");
    QCOMPARE(again.unquotedKeyLines(), problems);
    QCOMPARE(again.keyBindings().value(QStringLiteral("Activate")),
             QStringList({QStringLiteral("Right"), QStringLiteral("Return")}));
    QCOMPARE(again.keyBindings().value(QStringLiteral("GoUp")),
             QStringList({QStringLiteral("Backspace"), QStringLiteral("Left")}));
}

void ConfigTest::stateSeparate()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString ini = tmp.path() + "/superfar.ini";
    const QString state = tmp.path() + "/state.ini";
    {
        // A pre-0.6 config with the session and history inside.
        QSettings old(ini, QSettings::IniFormat);
        old.setValue(QStringLiteral("keys/Copy"), QStringLiteral("F5"));
        old.setValue(QStringLiteral("session/leftActive"), 1);
        old.setValue(QStringLiteral("session/left/size"), 1);
        old.setValue(QStringLiteral("session/left/1/uri"), QStringLiteral("file:///usr"));
        old.setValue(QStringLiteral("session/right/size"), 1);
        old.setValue(QStringLiteral("session/right/1/uri"), QStringLiteral("file:///etc"));
        old.setValue(QStringLiteral("history/file%3A%2F%2F%2Fetc"), QStringLiteral("3,100"));
        old.setValue(QStringLiteral("window/size"), QSize(800, 600));
        old.setValue(QStringLiteral("layout/split"), QStringLiteral("stacked"));
        old.setValue(QStringLiteral("layout/tree"), QStringLiteral("200,800"));
        old.setValue(QStringLiteral("columns/left/size"), 90);
        old.setValue(QStringLiteral("columns/left/hidden"), QStringLiteral("items"));
    }
    {
        Config c(ini);
        QCOMPARE(c.statePath(), state);
        const Config::Session s = c.session();
        QVERIFY(s.valid);
        QCOMPARE(s.leftActive, 1);
        QCOMPARE(s.left[0].uri, QStringLiteral("file:///usr"));
        QCOMPARE(c.history().size(), 1);
        QCOMPARE(c.windowSize(), QSize(800, 600));
        QVERIFY(c.stackedSplit());
        QCOMPARE(c.splitterSizes(QStringLiteral("tree")), QList<int>({200, 800}));
        QCOMPARE(c.columns(QStringLiteral("left")).widths.value(QStringLiteral("size")), 90);
        QCOMPARE(c.columns(QStringLiteral("left")).hidden, QStringList{QStringLiteral("items")});
    }
    // The config keeps what the user edits and nothing else.
    QSettings after(ini, QSettings::IniFormat);
    QCOMPARE(after.allKeys(), QStringList({QStringLiteral("columns/left/hidden"), QStringLiteral("keys/Copy"),
                                           QStringLiteral("layout/split")}));
    QSettings st(state, QSettings::IniFormat);
    QVERIFY(st.contains(QStringLiteral("session/leftActive")));
    QVERIFY(st.contains(QStringLiteral("columns/left/size")));

    // Later sessions, visits and drags leave the config alone.
    const QByteArray before = slurp(ini);
    {
        Config c(ini);
        Config::Session s = c.session();
        s.left[0].cursor = QStringLiteral("bin");
        c.saveSession(s);
        c.recordVisit(QStringLiteral("file:///tmp"), 200);
        c.setColumnWidth(QStringLiteral("left"), QStringLiteral("size"), 100);
        c.setWindowSize(QSize(1000, 700));
        c.setLastVersion(QStringLiteral("0.6.0"));
        c.sync();
        QCOMPARE(c.lastVersion(), QStringLiteral("0.6.0"));
        QCOMPARE(c.session().left[0].cursor, QStringLiteral("bin"));
    }
    QCOMPARE(slurp(ini), before);
}

void ConfigTest::abbreviationMatch()
{
    QCOMPARE(core::matchRank(QStringLiteral("bandcamp-download"), QStringLiteral("band")), 0);
    QCOMPARE(core::matchRank(QStringLiteral("bandcamp-download"), QStringLiteral("down")), 1);
    QCOMPARE(core::matchRank(QStringLiteral("bandcamp-download"), QStringLiteral("bd")), 2);
    QCOMPARE(core::matchRank(QStringLiteral("bandcamp-download"), QStringLiteral("bdow")), 2);
    QCOMPARE(core::matchRank(QStringLiteral("bandcamp-download"), QStringLiteral("pl")), -1);
    QCOMPARE(core::matchRank(QStringLiteral("bandcamp-download"), QStringLiteral("dl")), -1);
    QCOMPARE(core::matchRank(QStringLiteral("img_2024.jpg"), QStringLiteral("i2j")), 2);
    QCOMPARE(core::matchRank(QStringLiteral("notes.txt"), QStringLiteral("nt")), 2);
    QCOMPARE(core::matchRank(QStringLiteral("notes.txt"), QStringLiteral("nx")), -1);
    QCOMPARE(core::matchRank(QStringLiteral("bandcamp-download"), QStringLiteral("b-d")), 2);
    QCOMPARE(core::matchRank(QStringLiteral("notes.txt"), QStringLiteral("s.t")), 1);
}

void ConfigTest::damagedState()
{
    // A state file nobody wrote: a tab count that took 40 seconds to
    // walk, a window larger than any screen (#161).
    QTemporaryDir tmp;
    const QString state = tmp.path() + "/state.ini";
    {
        QFile f(state);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("[session]\nleft\\size=300000000\nleft\\1\\uri=file:///tmp\nright\\size=-5\n"
                "leftActive=99999\n[window]\nsize=@Size(100000 100000)\n");
    }
    Config c(tmp.path() + "/superfar.ini", state);
    QElapsedTimer timer;
    timer.start();
    const Config::Session session = c.session();
    QVERIFY2(timer.elapsed() < 1000, qPrintable(QString::number(timer.elapsed())));
    QCOMPARE(session.left.size(), 1);
    QCOMPARE(session.left.first().uri, QStringLiteral("file:///tmp"));
    QVERIFY(session.right.isEmpty());
    QVERIFY(!session.valid);
    QVERIFY(c.windowSize().width() <= 16384 && c.windowSize().height() <= 16384);
    QVERIFY(c.windowSize().isValid());
}

QTEST_GUILESS_MAIN(ConfigTest)
#include "test_config.moc"
