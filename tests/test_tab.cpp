// A tab over a real temp folder, offscreen: the marks of a folder
// survive a round trip into a subfolder or an archive and act only
// where they live.
#include "attributesedit.h"
#include "core/dirsize.h"
#include "core/thumbnails.h"
#include "core/unixattrs.h"
#include "menu.h"
#include "ownercompletion.h"
#include "pane/listmodel.h"
#include "pane/listview.h"
#include "pane/tab.h"
#include "services.h"

#include <QDir>
#include <QFile>
#include <QHeaderView>
#include <QCheckBox>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QProcess>
#include <QScrollBar>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <sys/stat.h>
#include <unistd.h>

namespace {

void write(const QString& path, const QByteArray& content)
{
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(content);
}

core::Location loc(const QString& path)
{
    return core::Location::fromPath(QFile::encodeName(path));
}

quint32 modeOf(const QString& path)
{
    struct stat st {};
    return ::stat(QFile::encodeName(path).constData(), &st) == 0 ? quint32(st.st_mode & 07777) : ~0u;
}

QStringList markedNames(const Tab& tab)
{
    QStringList out;
    if (tab.markedCount() == 0)
        return out;
    for (const core::Location& l : tab.selectedLocations())
        out << l.displayName();
    out.sort();
    return out;
}

} // namespace

class TabTest : public QObject {
    Q_OBJECT
private Q_SLOTS:
    void initTestCase();
    void init();
    void createdWhileLoading();
    void usedWhileLoading();
    void marksComeBack();
    void marksActOnlyWhereTheyLive();
    void vanishedNamesAreNotRestored();
    void finishedJobClearsWhileAway();
    void marksAcrossAnArchive();
    void findResultsAreRealPaths();
    void reloadDuringALoad();
    void filterSurvivesAReload();
    void totalsAreWalkedAnewWhenAsked();
    void cursorNameIsKeptAndSpent();
    void aVisitIsOneThatGotThere();
    void backAndForward();
    void theTrailSkipsWhatIsGone();
    void marksUnderAFilter();
    void marksOnHiddenFilesStayCounted();
    void cursorRowSpansTheList();
    void columnsHideAndMove();
    void nameKeepsAFloor();
    void cutNamesSitOnTheirLine();
    void attributeCells();
    void extensionColumn();
    void foldersExpandInPlace();
    void tabWalksTheRow();
    void ownerCompletion();
    void attributesEditor();
    void contextMenus();
    void archiveMenu();

private:
    // Runs go() and waits for the load it starts.
    template <typename F>
    void load(Tab& tab, F go)
    {
        QSignalSpy loaded(&tab, &Tab::loaded);
        go();
        QTRY_VERIFY(!loaded.isEmpty());
    }
    void markFirstRows(Tab& tab, int n)
    {
        for (int i = 0; i < n; ++i)
            tab.execute(keymap::Command::Mark);
    }

    QTemporaryDir tmp_;
    QString root_;
    core::DirSizePool* pool_ = nullptr;
    core::Thumbnailer* thumbs_ = nullptr;
    Services services_;
};

void TabTest::initTestCase()
{
    QVERIFY(tmp_.isValid());
    pool_ = new core::DirSizePool(this);
    thumbs_ = new core::Thumbnailer(this);
    services_ = {pool_, thumbs_, nullptr};
}

void TabTest::init()
{
    // A fresh tree per case: sub/ first in the list, then a.txt, b.txt.
    root_ = tmp_.path() + QStringLiteral("/") + QString::fromLatin1(QTest::currentTestFunction());
    QVERIFY(QDir().mkpath(root_ + "/sub"));
    write(root_ + "/sub/inner.txt", "in");
    write(root_ + "/a.txt", "a");
    write(root_ + "/b.txt", "b");
}

void TabTest::createdWhileLoading()
{
    // The status line speaks while the folder is read and once more
    // when it has been, before the load is over: a file made at each of
    // these moments shows up, the last one too (#133).
    Tab tab(services_);
    QStringList made;
    auto writer = connect(&tab, &Tab::statusChanged, &tab, [&] {
        made << QStringLiteral("new%1").arg(made.size());
        write(root_ + '/' + made.last(), "x");
    });
    connect(&tab, &Tab::loaded, &tab, [&] { disconnect(writer); });
    load(tab, [&] { tab.navigate(loc(root_)); });
    QVERIFY(made.size() >= 2);
    QTRY_COMPARE(tab.entryNames().size(), 3 + made.size());

    // Not a folder, so not watched; and the next load is.
    load(tab, [&] { tab.navigate(loc(root_ + "/a.txt")); });  // lands in its folder
    QVERIFY(tab.monitoring());
    write(root_ + "/last", "x");
    QTRY_VERIFY(tab.entryNames().contains(QStringLiteral("last")));
}

void TabTest::usedWhileLoading()
{
    // The rows can be used from the first batch on, and the end of the
    // load takes nothing back: not the cursor, not the marks (#136).
    Tab tab(services_);
    load(tab, [&] { tab.navigate(loc(root_)); });
    tab.view()->setCurrentIndex(tab.view()->model()->index(1, 0));
    QCOMPARE(tab.currentName(), QByteArray("a.txt"));
    tab.execute(keymap::Command::Mark);  // a.txt, marked before the reload
    tab.view()->setCurrentIndex(tab.view()->model()->index(0, 0));

    bool used = false;
    // The first batch puts the cursor on the first row: from there on.
    auto use = connect(tab.view()->selectionModel(), &QItemSelectionModel::currentChanged, &tab, [&](const QModelIndex& now) {
        if (used || !now.isValid())
            return;
        used = true;
        QCOMPARE(now.row(), 0);
        tab.execute(keymap::Command::Mark);
        tab.view()->setCurrentIndex(tab.view()->model()->index(2, 0));
    });
    load(tab, [&] { tab.reload(); });
    disconnect(use);
    QVERIFY(used);
    QCOMPARE(tab.currentName(), QByteArray("b.txt"));
    QCOMPARE(markedNames(tab), QStringList({"a.txt", "sub"}));

    // Left alone, a reload puts the cursor back as ever.
    load(tab, [&] { tab.reload(); });
    QCOMPARE(tab.currentName(), QByteArray("b.txt"));
}

void TabTest::marksComeBack()
{
    Tab tab(services_);
    load(tab, [&] { tab.navigate(loc(root_)); });
    markFirstRows(tab, 2);
    QCOMPARE(markedNames(tab), QStringList({"a.txt", "sub"}));

    load(tab, [&] { tab.navigate(loc(root_ + "/sub")); });
    QCOMPARE(tab.markedCount(), 0);
    load(tab, [&] { tab.goUp(); });
    QCOMPARE(markedNames(tab), QStringList({"a.txt", "sub"}));
    QCOMPARE(tab.currentName(), QByteArray("sub"));  // rule 3 for the cursor too
}

void TabTest::marksActOnlyWhereTheyLive()
{
    Tab tab(services_);
    load(tab, [&] { tab.navigate(loc(root_)); });
    markFirstRows(tab, 2);
    load(tab, [&] { tab.navigate(loc(root_ + "/sub")); });
    // F5 here copies the cursor item, never the parent's marks.
    const auto items = tab.selectedLocations();
    QCOMPARE(items.size(), 1u);
    QCOMPARE(items.front().displayName(), QStringLiteral("inner.txt"));
}

void TabTest::vanishedNamesAreNotRestored()
{
    Tab tab(services_);
    load(tab, [&] { tab.navigate(loc(root_)); });
    tab.view()->setCurrentIndex(tab.view()->model()->index(1, 0));  // a.txt
    markFirstRows(tab, 2);
    QCOMPARE(markedNames(tab), QStringList({"a.txt", "b.txt"}));
    load(tab, [&] { tab.navigate(loc(root_ + "/sub")); });
    QVERIFY(QFile::remove(root_ + "/b.txt"));
    load(tab, [&] { tab.goUp(); });
    QCOMPARE(markedNames(tab), QStringList({"a.txt"}));
}

void TabTest::finishedJobClearsWhileAway()
{
    Tab tab(services_);
    load(tab, [&] { tab.navigate(loc(root_)); });
    markFirstRows(tab, 2);
    load(tab, [&] { tab.navigate(loc(root_ + "/sub")); });
    tab.clearMarks(Tab::folderKey(loc(root_)));  // the copy of those two items ended
    load(tab, [&] { tab.goUp(); });
    QCOMPARE(tab.markedCount(), 0);
    // While the tab shows the folder, the same call clears the live marks.
    markFirstRows(tab, 1);
    tab.clearMarks(Tab::folderKey(loc(root_)));
    QCOMPARE(tab.markedCount(), 0);
}

void TabTest::findResultsAreRealPaths()
{
    // A Find row is a path below the root; what acts on it must not take
    // it for a name in the root (#153).
    write(root_ + "/inner.txt", "the root's own");
    Tab tab(services_);
    load(tab, [&] { tab.search(loc(root_), QStringLiteral("inn")); });
    QCOMPARE(tab.entryNames(), QStringList({"inner.txt", "sub/inner.txt"}));
    ListModel* model = qobject_cast<ListModel*>(tab.view()->model());
    const int row = model->rowOf("sub/inner.txt");
    QVERIFY(row >= 0);
    tab.view()->setCurrentIndex(model->index(row, 0));
    const core::Location item = loc(root_ + "/sub/inner.txt");
    QCOMPARE(tab.selectedLocations(), std::vector<core::Location>{item});
    QCOMPARE(tab.selectedNames(), std::vector<QByteArray>{"sub/inner.txt"});
    QCOMPARE(tab.nameOf(item), QByteArray("sub/inner.txt"));
    QCOMPARE(tab.nameOf(loc(tmp_.path())), QByteArray());

    // F2 edits the name, not the path, and says why a path is refused.
    const QModelIndex cell = model->index(row, ListModel::NameColumn);
    QCOMPARE(model->data(cell, Qt::EditRole).toString(), QStringLiteral("inner.txt"));
    QSignalSpy refused(&tab, &Tab::message);
    QVERIFY(!model->setData(cell, QStringLiteral("sub/x.txt"), Qt::EditRole));
    QCOMPARE(refused.count(), 1);
    QVERIFY(!model->setData(cell, QStringLiteral("inner.txt"), Qt::EditRole));  // unchanged: nothing to do

    // The rename happens in the item's own folder, the undo item names
    // the two real paths, and the tab still shows the results.
    QSignalSpy undo(&tab, &Tab::undoable);
    load(tab, [&] { QVERIFY(model->setData(cell, QStringLiteral("winner.txt"), Qt::EditRole)); });
    QVERIFY(QFile::exists(root_ + "/sub/winner.txt"));
    QVERIFY(!QFile::exists(root_ + "/winner.txt"));
    QCOMPARE(QFile(root_ + "/inner.txt").size(), 14);
    QCOMPARE(undo.count(), 1);
    const auto moved = undo.first().at(1).value<core::UndoItem>();
    QCOMPARE(moved.other, item);
    QCOMPARE(moved.at, loc(root_ + "/sub/winner.txt"));
    QCOMPARE(tab.searchPattern(), QStringLiteral("inn"));
    QCOMPARE(tab.entryNames(), QStringList({"inner.txt", "sub/winner.txt"}));
    QCOMPARE(tab.currentName(), QByteArray("sub/winner.txt"));

    // A job on the marks of the results spends them, here and from afar.
    tab.execute(keymap::Command::MarkAll);
    QCOMPARE(tab.markedCount(), 2);
    const QByteArray results = tab.viewKey();
    tab.clearMarks(results);
    QCOMPARE(tab.markedCount(), 0);
    tab.execute(keymap::Command::MarkAll);
    load(tab, [&] { tab.navigate(loc(root_)); });
    markFirstRows(tab, 1);
    tab.clearMarks(results);  // not this folder's
    QCOMPARE(tab.markedCount(), 1);
}

void TabTest::reloadDuringALoad()
{
    // A second reload on the heels of the first met a model that had just
    // been emptied, and saved that: no cursor, no marks (#154).
    for (const char* name : {"c.txt", "d.txt", "e.txt"})
        write(root_ + '/' + name, "x");
    Tab tab(services_);
    tab.resize(600, 400);
    load(tab, [&] { tab.navigate(loc(root_)); });
    auto* model = qobject_cast<ListModel*>(tab.view()->model());
    tab.view()->setCurrentIndex(model->index(model->rowOf("b.txt"), 0));
    tab.execute(keymap::Command::Mark);  // b.txt, and on to c.txt
    tab.execute(keymap::Command::Mark);
    QCOMPARE(tab.currentName(), QByteArray("d.txt"));
    load(tab, [&] {
        tab.reload();
        tab.reload();
    });
    QCOMPARE(tab.currentName(), QByteArray("d.txt"));
    QCOMPARE(markedNames(tab), QStringList({"b.txt", "c.txt"}));

    // The cursor's item is gone meanwhile: the same row, not the top (#54).
    const int row = tab.view()->currentIndex().row();
    QVERIFY(QFile::remove(root_ + "/d.txt"));
    load(tab, [&] {
        tab.reload();
        tab.reload();
        tab.reload();
    });
    QCOMPARE(tab.view()->currentIndex().row(), row);
    QCOMPARE(tab.currentName(), QByteArray("e.txt"));
    QCOMPARE(markedNames(tab), QStringList({"b.txt", "c.txt"}));

    // The results of a search are reloaded the same way.
    load(tab, [&] { tab.search(loc(root_), QStringLiteral("txt")); });
    tab.view()->setCurrentIndex(model->index(model->rowOf("c.txt"), 0));
    tab.execute(keymap::Command::Mark);
    load(tab, [&] {
        tab.reload();
        tab.reload();
    });
    QCOMPARE(tab.currentName(), QByteArray("e.txt"));
    QCOMPARE(markedNames(tab), QStringList({"c.txt"}));
}

void TabTest::filterSurvivesAReload()
{
    // The quick filter went with every reload: a file made by anyone, a
    // job, a rename; and Ctrl+A then marked the whole folder (#155).
    Tab tab(services_);
    tab.resize(600, 400);
    tab.show();
    load(tab, [&] { tab.navigate(loc(root_)); });
    QVERIFY(tab.monitoring());
    auto* model = qobject_cast<ListModel*>(tab.view()->model());
    QTest::keyClick(tab.view(), Qt::Key_B);
    QCOMPARE(model->filter(), QStringLiteral("b"));
    QCOMPARE(model->rowCount(), 2);  // b.txt, sub
    tab.view()->setCurrentIndex(model->index(model->rowOf("b.txt"), 0));

    // Another party writes two files: the listing comes again, no row
    // shows that the filter does not let through, at any moment.
    bool leaked = false;
    connect(model, &QAbstractItemModel::rowsInserted, &tab, [&] {
        for (int row = 0; row < model->rowCount(); ++row)
            leaked = leaked || !model->entryAt(row).display.contains(QLatin1Char('b'));
    });
    load(tab, [&] {
        write(root_ + "/other.txt", "x");
        write(root_ + "/bb.txt", "x");
    });
    QCOMPARE(model->filter(), QStringLiteral("b"));
    QCOMPARE(model->rowCount(), 3);
    QVERIFY(!leaked);
    QCOMPARE(tab.currentName(), QByteArray("b.txt"));
    tab.execute(keymap::Command::MarkAll);
    QCOMPARE(markedNames(tab), QStringList({"b.txt", "bb.txt", "sub"}));
    load(tab, [&] { tab.reload(); });
    QCOMPARE(model->filter(), QStringLiteral("b"));
    QCOMPARE(markedNames(tab), QStringList({"b.txt", "bb.txt", "sub"}));

    // A reload told to show one item (a folder just made) does show it.
    load(tab, [&] { tab.reloadWithCursor("a.txt"); });
    QVERIFY(model->filter().isEmpty());
    QCOMPARE(tab.currentName(), QByteArray("a.txt"));
    QCOMPARE(markedNames(tab), QStringList({"b.txt", "bb.txt", "sub"}));
    QTest::keyClick(tab.view(), Qt::Key_B);

    // Another folder is another list: the filter goes, there and back.
    load(tab, [&] { tab.navigate(loc(root_ + "/sub")); });
    QVERIFY(model->filter().isEmpty());
    load(tab, [&] { tab.goUp(); });
    QVERIFY(model->filter().isEmpty());
    // So does a search from a filtered folder, and its results keep one
    // of their own over a reload.
    QTest::keyClick(tab.view(), Qt::Key_A);
    load(tab, [&] { tab.search(loc(root_), QStringLiteral("txt")); });
    QVERIFY(model->filter().isEmpty());
    QTest::keyClick(tab.view(), Qt::Key_I);
    load(tab, [&] { tab.reload(); });
    QCOMPARE(model->filter(), QStringLiteral("i"));
    QCOMPARE(tab.entryNames().size(), 5);
    QCOMPARE(model->rowCount(), 1);  // sub/inner.txt
    load(tab, [&] { tab.navigate(loc(root_)); });
    QVERIFY(model->filter().isEmpty());
}

void TabTest::totalsAreWalkedAnewWhenAsked()
{
    // F3 on a folder showed the size it had the first time, whatever
    // changed two levels down since (#164).
    QVERIFY(QDir().mkpath(root_ + "/sub/deep"));
    QVERIFY(QFile::link("sub", root_ + "/to-sub"));
    Tab tab(services_);
    tab.resize(600, 400);
    tab.show();
    load(tab, [&] { tab.navigate(loc(root_)); });
    auto* model = qobject_cast<ListModel*>(tab.view()->model());
    const QModelIndex size = model->index(model->rowOf("sub"), ListModel::SizeColumn);
    tab.view()->setCurrentIndex(size);
    tab.execute(keymap::Command::View);  // F3 on a folder
    QTRY_COMPARE(model->data(size, Qt::DisplayRole).toString(), QStringLiteral("2 bytes"));
    write(root_ + "/sub/deep/more.txt", "12345678");
    load(tab, [&] { tab.reload(); });
    tab.execute(keymap::Command::View);
    QTRY_COMPARE(model->data(size, Qt::DisplayRole).toString(), QStringLiteral("10 bytes"));

    // A link to a folder has its target's count and no total, and being
    // asked for one does not ask over and over.
    tab.setRecursiveSizes(true);
    const int row = model->rowOf("to-sub");
    QVERIFY(row >= 0);
    QTRY_COMPARE(model->data(model->index(row, ListModel::ItemsColumn), Qt::DisplayRole).toString(), QStringLiteral("2"));
    QVERIFY(model->data(model->index(row, ListModel::SizeColumn), Qt::DisplayRole).toString().isEmpty());
    QSignalSpy changed(model, &QAbstractItemModel::dataChanged);
    for (int i = 0; i < 5; ++i) {
        model->data(model->index(row, ListModel::ItemsColumn), Qt::DisplayRole);
        QTest::qWait(30);
    }
    QCOMPARE(changed.count(), 0);
}

void TabTest::aVisitIsOneThatGotThere()
{
    // navigated() feeds the Alt+F1 history. It came before the load, so
    // a mistyped path was remembered and offered ever after (#174).
    Tab tab(services_);
    QSignalSpy visits(&tab, &Tab::navigated);
    load(tab, [&] { tab.navigate(loc(root_)); });
    QCOMPARE(visits.count(), 1);
    QCOMPARE(visits.first().first().value<core::Location>(), loc(root_));

    QSignalSpy status(&tab, &Tab::statusChanged);
    tab.navigate(loc(root_ + "/no-such-folder"));
    QTRY_VERIFY(status.count() > 0);
    QTest::qWait(50);
    QCOMPARE(visits.count(), 1);

    // A reload is not a visit; the next real one counts again.
    load(tab, [&] { tab.navigate(loc(root_ + "/sub")); });
    QCOMPARE(visits.count(), 2);
    load(tab, [&] { tab.reload(); });
    QCOMPARE(visits.count(), 2);
}

void TabTest::backAndForward()
{
    // A tab had no way back to the folder it showed a moment ago (#216).
    QVERIFY(QDir().mkpath(root_ + "/other/deep"));
    Tab tab(services_);
    load(tab, [&] { tab.navigate(loc(root_)); });
    QVERIFY(!tab.canGoBack());
    QVERIFY(!tab.canGoForward());
    tab.goBack();  // nothing behind: nothing happens
    QCOMPARE(tab.location(), loc(root_));

    // Leave with the cursor on b.txt and a mark on a.txt.
    load(tab, [&] { tab.reloadWithCursor("a.txt"); });
    QCOMPARE(tab.currentName(), QByteArray("a.txt"));
    tab.execute(keymap::Command::Mark);
    QCOMPARE(tab.currentName(), QByteArray("b.txt"));
    QVERIFY(!tab.canGoBack());  // a reload is not a move

    load(tab, [&] { tab.navigate(loc(root_ + "/other/deep")); });
    load(tab, [&] { tab.goUp(); });
    QCOMPARE(tab.location(), loc(root_ + "/other"));
    QVERIFY(!tab.canGoForward());

    QSignalSpy visits(&tab, &Tab::navigated);
    load(tab, [&] { tab.execute(keymap::Command::Back); });
    QCOMPARE(tab.location(), loc(root_ + "/other/deep"));
    QCOMPARE(visits.count(), 1);
    load(tab, [&] { tab.execute(keymap::Command::Back); });
    QCOMPARE(tab.location(), loc(root_));
    QCOMPARE(tab.currentName(), QByteArray("b.txt"));
    QCOMPARE(tab.markedCount(), 1);
    QVERIFY(!tab.canGoBack());

    load(tab, [&] { tab.execute(keymap::Command::Forward); });
    QCOMPARE(tab.location(), loc(root_ + "/other/deep"));
    load(tab, [&] { tab.goForward(); });
    QCOMPARE(tab.location(), loc(root_ + "/other"));
    QCOMPARE(tab.currentName(), QByteArray("deep"));  // where going up had put it
    QVERIFY(!tab.canGoForward());

    // Somewhere else from the middle of the trail: what was ahead is dropped.
    load(tab, [&] { tab.goBack(); });
    QVERIFY(tab.canGoForward());
    load(tab, [&] { tab.navigate(loc(root_ + "/sub")); });
    QVERIFY(!tab.canGoForward());
    load(tab, [&] { tab.goBack(); });
    QCOMPARE(tab.location(), loc(root_ + "/other/deep"));

    // The same folder again is not a stop.
    load(tab, [&] { tab.navigate(loc(root_ + "/other/deep")); });
    load(tab, [&] { tab.goBack(); });
    QCOMPARE(tab.location(), loc(root_));

    // A locked tab stays, the stop opens beside it and the trail is kept.
    load(tab, [&] { tab.goForward(); });
    tab.setLocked(true);
    QSignalSpy elsewhere(&tab, &Tab::openInNewTab);
    tab.goBack();
    QCOMPARE(elsewhere.count(), 1);
    QCOMPARE(elsewhere.first().at(0).value<core::Location>(), loc(root_));
    QCOMPARE(elsewhere.first().at(1).toByteArray(), QByteArray("b.txt"));
    QCOMPARE(tab.location(), loc(root_ + "/other/deep"));
    QVERIFY(tab.canGoBack());
}

void TabTest::theTrailSkipsWhatIsGone()
{
    QVERIFY(QDir().mkpath(root_ + "/gone"));
    Tab tab(services_);
    load(tab, [&] { tab.navigate(loc(root_ + "/sub")); });
    load(tab, [&] { tab.navigate(loc(root_ + "/gone")); });
    load(tab, [&] { tab.navigate(loc(tmp_.path())); });

    // A path that is not there leaves no stop: the tab fell back to
    // where it was (the nearest folder that exists).
    load(tab, [&] { tab.navigate(loc(tmp_.path() + "/no-such-folder")); });
    QCOMPARE(tab.location(), loc(tmp_.path()));

    // Back to a folder deleted meanwhile: the tab falls back to its
    // parent, the dead stop is dropped and the next step is the one
    // before it.
    QVERIFY(QDir(root_ + "/gone").removeRecursively());
    load(tab, [&] { tab.goBack(); });
    QCOMPARE(tab.location(), loc(root_));
    load(tab, [&] { tab.goBack(); });
    QCOMPARE(tab.location(), loc(tmp_.path()));
    load(tab, [&] { tab.goBack(); });
    QCOMPARE(tab.location(), loc(root_ + "/sub"));
    QVERIFY(!tab.canGoBack());
}

void TabTest::cursorNameIsKeptAndSpent()
{
    // A tab restored with thumbnails on came back with the cursor on the
    // first row: switching them on before the load wiped the name the
    // session had just set (#168).
    {
        Tab tab(services_);
        load(tab, [&] {
            tab.navigate(loc(root_));
            tab.setCursorOnLoad("b.txt");
            tab.setShowHidden(true);
            tab.setThumbnails(true);
            tab.setSort(core::SortBy::Size, false);
        });
        QCOMPARE(tab.currentName(), QByteArray("b.txt"));
    }

    // Backspace in a locked tab hands the way up to a new tab, and the
    // folder just left with it; the name does not stay behind for
    // whatever this tab loads next.
    QVERIFY(QDir().mkpath(root_ + "/other/sub"));
    QVERIFY(QDir().mkpath(root_ + "/other/aaa"));
    Tab tab(services_);
    load(tab, [&] { tab.navigate(loc(root_ + "/sub")); });
    tab.setLocked(true);
    QSignalSpy elsewhere(&tab, &Tab::openInNewTab);
    tab.goUp();
    QCOMPARE(elsewhere.count(), 1);
    QCOMPARE(elsewhere.first().at(0).value<core::Location>(), loc(root_));
    QCOMPARE(elsewhere.first().at(1).toByteArray(), QByteArray("sub"));
    QCOMPARE(tab.location(), loc(root_ + "/sub"));
    tab.setLocked(false);
    load(tab, [&] { tab.navigate(loc(root_ + "/other")); });
    QCOMPARE(tab.currentName(), QByteArray("aaa"));  // the first row, not "sub"
}

void TabTest::marksUnderAFilter()
{
    // Invert and mark all act on the rows the filter shows; the marks it
    // hides stay, stay counted, and the prompt of a job names them (#55).
    Tab tab(services_);
    load(tab, [&] { tab.navigate(loc(root_)); });
    markFirstRows(tab, 1);
    QCOMPARE(tab.selectionText(), QStringLiteral("1 item"));  // not "1 items" (#64)
    markFirstRows(tab, 1);  // sub, a.txt
    QTest::keyClick(tab.view(), Qt::Key_B);
    QCOMPARE(tab.entryNames().size(), 3);
    QCOMPARE(tab.view()->model()->rowCount(), 2);  // sub, b.txt
    QCOMPARE(tab.markedCount(), 2);
    tab.execute(keymap::Command::InvertMarks);  // sub off, b.txt on; a.txt untouched
    QCOMPARE(tab.markedCount(), 2);
    QCOMPARE(tab.selectionText(), QStringLiteral("2 items (1 not shown)"));
    QCOMPARE(tab.selectedLocations().size(), size_t(2));
    tab.execute(keymap::Command::MarkAll);
    QCOMPARE(tab.markedCount(), 3);
    tab.execute(keymap::Command::Cancel);  // the filter goes, the marks stay
    QCOMPARE(tab.view()->model()->rowCount(), 3);
    QCOMPARE(markedNames(tab), QStringList({"a.txt", "b.txt", "sub"}));
    QCOMPARE(tab.selectionText(), QStringLiteral("3 items"));
    // Clearing takes the hidden ones too: nothing is left to surprise F8.
    QTest::keyClick(tab.view(), Qt::Key_B);
    tab.execute(keymap::Command::ClearMarks);
    tab.execute(keymap::Command::Cancel);
    QCOMPARE(tab.markedCount(), 0);
    QVERIFY(tab.selectedLocations().size() <= 1);
}

void TabTest::marksOnHiddenFilesStayCounted()
{
    // A marked dotfile, hidden afterwards: the count, the prompt and
    // what a job would take agree, before and after a reload (#62).
    write(root_ + "/.dot", "d");
    Tab tab(services_);
    tab.setShowHidden(true);
    load(tab, [&] { tab.navigate(loc(root_)); });
    QCOMPARE(tab.entryNames(), QStringList({"sub", ".dot", "a.txt", "b.txt"}));
    tab.view()->setCurrentIndex(tab.view()->model()->index(1, 0));
    markFirstRows(tab, 2);  // .dot, a.txt
    tab.setShowHidden(false);
    QCOMPARE(tab.markedCount(), 2);
    load(tab, [&] { tab.reload(); });
    QCOMPARE(tab.markedCount(), 2);
    QCOMPARE(tab.selectionText(), QStringLiteral("2 items (1 not shown)"));
    QCOMPARE(tab.selectedLocations().size(), size_t(2));
}

void TabTest::marksAcrossAnArchive()
{
    QProcess tar;
    tar.setWorkingDirectory(root_);
    tar.start(QStringLiteral("bsdtar"), {QStringLiteral("-cf"), QStringLiteral("demo.zip"), QStringLiteral("sub")});
    if (!tar.waitForFinished(10000) || tar.exitCode() != 0)
        QSKIP("bsdtar not available");

    Tab tab(services_);
    load(tab, [&] { tab.navigate(loc(root_)); });
    tab.view()->setCurrentIndex(tab.view()->model()->index(1, 0));  // a.txt
    markFirstRows(tab, 1);
    QCOMPARE(markedNames(tab), QStringList({"a.txt"}));

    // Into the archive (the failed listing turns it into a folder), mark
    // its one folder, step in and back: the marks inside come back too.
    load(tab, [&] { tab.navigate(loc(root_ + "/demo.zip")); });
    QVERIFY(tab.isArchive());
    QCOMPARE(tab.markedCount(), 0);
    markFirstRows(tab, 1);
    QCOMPARE(markedNames(tab), QStringList({"sub"}));
    load(tab, [&] { tab.execute(keymap::Command::Activate); });
    QCOMPARE(tab.archiveDepth(), 1);
    QCOMPARE(tab.markedCount(), 0);
    load(tab, [&] { tab.goUp(); });
    QCOMPARE(markedNames(tab), QStringList({"sub"}));

    // A job on marks made in there spends them (#153).
    tab.clearMarks(tab.viewKey());
    QCOMPARE(tab.markedCount(), 0);

    // Out of the archive: the folder's own marks.
    load(tab, [&] { tab.goUp(); });
    QVERIFY(!tab.isArchive());
    QCOMPARE(markedNames(tab), QStringList({"a.txt"}));
    QCOMPARE(tab.currentName(), QByteArray("demo.zip"));

    // The archive is a stop on the trail like a folder (#216).
    load(tab, [&] { tab.goBack(); });
    QVERIFY(tab.isArchive());
    QCOMPARE(tab.archiveDepth(), 0);
    load(tab, [&] { tab.goBack(); });
    QVERIFY(!tab.isArchive());
    QCOMPARE(tab.location(), loc(root_));
    QVERIFY(tab.canGoForward());
}

void TabTest::cursorRowSpansTheList()
{
    // The inactive pane outlines this rectangle; a hidden last column
    // must not shrink it to the Name cell.
    Tab tab(services_);
    tab.resize(600, 400);
    tab.show();
    load(tab, [&] { tab.navigate(loc(root_)); });
    ListView* view = tab.view();
    const QModelIndex first = view->model()->index(0, 0);
    QCOMPARE(view->rowRect(first).width(), view->viewport()->width());
    view->applyColumns(columns::Layout::from({}, {QStringLiteral("modified")}), {});
    QCOMPARE(view->rowRect(first).width(), view->viewport()->width());
    QCOMPARE(view->rowRect(first).height(), view->visualRect(first).height());
}

void TabTest::columnsHideAndMove()
{
    using namespace columns;
    Tab tab(services_);
    tab.resize(600, 400);
    tab.show();
    load(tab, [&] { tab.navigate(loc(root_)); });
    ListView* view = tab.view();
    QHeaderView* h = view->header();
    QSignalSpy changed(view, &ListView::columnsChanged);

    // A saved arrangement: Modified before Size, Items hidden.
    view->applyColumns(Layout::from({"name", "modified", "size"}, {"items"}), {{QStringLiteral("size"), 91}});
    QVERIFY(changed.isEmpty());  // applying is not a change by the user
    QCOMPARE(h->visualIndex(NameColumn), 0);
    QCOMPARE(h->visualIndex(ModifiedColumn), 1);
    QCOMPARE(h->visualIndex(SizeColumn), 2);
    QVERIFY(view->isColumnHidden(ItemsColumn));
    QVERIFY(!view->isColumnHidden(SizeColumn));
    QCOMPARE(h->sectionSize(SizeColumn), 91);
    QCOMPARE(view->columnLayout().orderNames().mid(0, 3), QStringList({"name", "modified", "size"}));
    // The shown columns fill the list exactly, Name taking the rest.
    QCOMPARE(h->sectionSize(NameColumn) + h->sectionSize(ModifiedColumn) + h->sectionSize(SizeColumn),
             view->viewport()->width());

    // From the header: hiding takes the column out of the view and
    // reports the new arrangement; it comes back at its width.
    view->setColumnShown(SizeColumn, false);
    QCOMPARE(changed.size(), 1);
    QVERIFY(view->isColumnHidden(SizeColumn));
    QCOMPARE(view->columnLayout().hiddenNames(), QStringList({"size", "items", "permissions", "owner", "ext"}));
    QCOMPARE(h->sectionSize(NameColumn) + h->sectionSize(ModifiedColumn), view->viewport()->width());
    view->setColumnShown(SizeColumn, true);
    QCOMPARE(changed.size(), 2);
    QCOMPARE(h->sectionSize(SizeColumn), 91);
    view->setColumnShown(SizeColumn, true);  // nothing to do, nothing said
    view->setColumnShown(NameColumn, false);  // Name stays
    QCOMPARE(changed.size(), 2);
    QVERIFY(!view->isColumnHidden(NameColumn));

    // A drag of a header section, as the header reports it.
    h->moveSection(h->visualIndex(SizeColumn), 1);
    QCOMPARE(changed.size(), 3);
    const auto layout = changed.last().first().value<columns::Layout>();
    QCOMPARE(layout.orderNames().mid(0, 3), QStringList({"name", "size", "modified"}));
    // Name cannot be dragged, and nothing can be dropped before it.
    QVERIFY(!h->isFirstSectionMovable());

    // The same one step at a time, as the column list's keys ask for it.
    view->moveColumn(SizeColumn, 1);
    QCOMPARE(changed.size(), 4);
    QCOMPARE(view->columnLayout().orderNames().mid(0, 3), QStringList({"name", "modified", "size"}));
    view->moveColumn(ModifiedColumn, -1);  // nothing goes before Name
    view->moveColumn(NameColumn, 1);       // and Name does not move
    QCOMPARE(changed.size(), 4);
    QCOMPARE(h->visualIndex(NameColumn), 0);

    // And with the mouse: a header section dragged past its neighbour.
    const auto centre = [&](int column) {
        return QPoint(h->sectionViewportPosition(column) + h->sectionSize(column) / 2, h->height() / 2);
    };
    const QPoint from = centre(ModifiedColumn), to = centre(SizeColumn) + QPoint(h->sectionSize(SizeColumn) / 3, 0);
    QTest::mousePress(h->viewport(), Qt::LeftButton, Qt::NoModifier, from);
    QTest::mouseMove(h->viewport(), (from + to) / 2);
    QTest::mouseMove(h->viewport(), to);
    QTest::mouseRelease(h->viewport(), Qt::LeftButton, Qt::NoModifier, to);
    QCOMPARE(changed.size(), 5);
    QCOMPARE(view->columnLayout().orderNames().mid(0, 3), QStringList({"name", "size", "modified"}));

    // The sort follows its column wherever the column sits.
    tab.setSort(core::SortBy::Modified, false);
    QCOMPARE(h->sortIndicatorSection(), int(ModifiedColumn));
    QCOMPARE(tab.sortBy(), core::SortBy::Modified);
}

void TabTest::foldersExpandInPlace()
{
    // A subfolder's entries could only be seen by going in (#240).
    QVERIFY(QDir().mkpath(root_ + "/sub/deep"));
    QVERIFY(QDir().mkpath(root_ + "/other"));
    write(root_ + "/sub/deep/leaf.txt", "leaf");
    write(root_ + "/sub/zz.txt", "the larger of the two");
    write(root_ + "/sub/.dot", "hidden");
    write(root_ + "/other/o.txt", "o");
    Tab tab(services_);
    tab.resize(900, 400);
    tab.show();
    load(tab, [&] { tab.navigate(loc(root_)); });
    ListView* view = tab.view();
    auto* model = qobject_cast<ListModel*>(view->model());
    auto names = [&] {
        QStringList out;
        for (int row = 0; row < model->rowCount(); ++row)
            out << QString::fromUtf8(model->entryAt(row).name);
        return out;
    };
    auto shown = [&](int row) { return model->index(row, 0).data().toString(); };
    auto depth = [&](int row) { return model->index(row, 0).data(ListModel::DepthRole).toInt(); };
    auto cursorOn = [&](const char* name) { view->setCurrentIndex(model->index(model->rowOf(name), 0)); };
    QCOMPARE(names(), QStringList({"other", "sub", "a.txt", "b.txt"}));
    QCOMPARE(depth(1), -1);  // flat: nothing is drawn differently

    // Expand: the folder's entries right below it, folders first, by
    // the tab's order; each shows its own name, a level in.
    cursorOn("sub");
    QVERIFY(tab.execute(keymap::Command::Expand));
    QTRY_COMPARE(names(), QStringList({"other", "sub", "sub/deep", "sub/inner.txt", "sub/zz.txt", "a.txt", "b.txt"}));
    QVERIFY(tab.isExpanded("sub"));
    QCOMPARE(tab.currentName(), QByteArray("sub"));  // the cursor stays with its item
    QCOMPARE(shown(3), QStringLiteral("inner.txt"));
    QCOMPARE(QList<int>({depth(0), depth(1), depth(2), depth(3), depth(5)}), QList<int>({0, 0, 1, 1, 0}));
    QVERIFY(model->index(1, 0).data(ListModel::ExpandedRole).toBool());
    QVERIFY(!model->index(0, 0).data(ListModel::ExpandedRole).toBool());

    // A folder inside opens the same way; a row inside is an item like any.
    cursorOn("sub/deep");
    tab.expand();
    QTRY_COMPARE(names(), QStringList({"other", "sub", "sub/deep", "sub/deep/leaf.txt", "sub/inner.txt", "sub/zz.txt", "a.txt", "b.txt"}));
    QCOMPARE(depth(3), 2);
    cursorOn("sub/deep/leaf.txt");
    QCOMPARE(tab.cursorLocation(), loc(root_ + "/sub/deep/leaf.txt"));
    tab.execute(keymap::Command::Mark);
    cursorOn("a.txt");
    tab.execute(keymap::Command::Mark);
    QCOMPARE(tab.selectedLocations(), std::vector<core::Location>({loc(root_ + "/sub/deep/leaf.txt"), loc(root_ + "/a.txt")}));

    // Another order sorts every folder's entries and keeps them under it.
    tab.setSort(core::SortBy::Size, false);
    {
        // Folders among themselves as the order has them; the rest is fixed.
        const QStringList now = names();
        const auto at = [&](const char* name) { return now.indexOf(QLatin1String(name)); };
        QCOMPARE(now.size(), 8);
        QCOMPARE(now.mid(at("sub"), 5), QStringList({"sub", "sub/deep", "sub/deep/leaf.txt", "sub/zz.txt", "sub/inner.txt"}));
        QVERIFY(at("other") == 0 || at("other") == 5);
        QCOMPARE(now.mid(6), QStringList({"b.txt", "a.txt"}) == now.mid(6) ? now.mid(6) : QStringList({"a.txt", "b.txt"}));
    }
    QCOMPARE(tab.markedCount(), 2);  // the marks went with their items
    tab.setSort(core::SortBy::Name, true);

    // Hidden files inside follow the tab's setting.
    tab.setShowHidden(true);
    QTRY_VERIFY(names().contains(QStringLiteral("sub/.dot")));
    tab.setShowHidden(false);
    QTRY_VERIFY(!names().contains(QStringLiteral("sub/.dot")));

    // What comes or goes inside is seen, as in the tab's own folder.
    write(root_ + "/sub/new.txt", "n");
    QTRY_VERIFY(names().contains(QStringLiteral("sub/new.txt")));
    QVERIFY(QFile::remove(root_ + "/sub/deep/leaf.txt"));
    QTRY_VERIFY(!names().contains(QStringLiteral("sub/deep/leaf.txt")));
    QVERIFY(tab.isExpanded("sub/deep"));
    QCOMPARE(tab.markedCount(), 1);

    // A reload brings the folders back open, the cursor on its row.
    cursorOn("sub/inner.txt");
    load(tab, [&] { tab.reload(); });
    QCOMPARE(names(), QStringList({"other", "sub", "sub/deep", "sub/inner.txt", "sub/new.txt", "sub/zz.txt", "a.txt", "b.txt"}));
    QCOMPARE(tab.currentName(), QByteArray("sub/inner.txt"));
    QCOMPARE(tab.markedCount(), 1);

    // The quick filter looks inside too and lists flat, by path.
    QTest::keyClicks(view, QStringLiteral("zz"));
    QCOMPARE(names(), QStringList({"sub/zz.txt"}));
    QCOMPARE(shown(0), QStringLiteral("sub/zz.txt"));
    QCOMPARE(depth(0), -1);
    QVERIFY(tab.execute(keymap::Command::Cancel));
    QCOMPARE(names().size(), 8);

    // Collapse from a row inside closes the folder that is in, and the
    // cursor goes to it; on an open folder, that one and all below.
    cursorOn("sub/deep");
    tab.expand();  // open already: nothing
    cursorOn("sub/inner.txt");
    QVERIFY(tab.execute(keymap::Command::Collapse));
    QCOMPARE(names(), QStringList({"other", "sub", "a.txt", "b.txt"}));
    QCOMPARE(tab.currentName(), QByteArray("sub"));
    QVERIFY(!tab.isExpanded("sub") && !tab.isExpanded("sub/deep"));
    QCOMPARE(depth(0), -1);
    tab.collapse();  // nothing open: nothing
    QCOMPARE(names().size(), 4);

    // A folder that goes while open takes its rows along.
    tab.expand();
    QTRY_VERIFY(names().contains(QStringLiteral("sub/inner.txt")));
    cursorOn("other");
    tab.expand();
    QTRY_VERIFY(names().contains(QStringLiteral("other/o.txt")));
    QVERIFY(QDir(root_ + "/other").removeRecursively());
    QTRY_COMPARE(names(), QStringList({"sub", "sub/deep", "sub/inner.txt", "sub/new.txt", "sub/zz.txt", "a.txt", "b.txt"}));
    QVERIFY(!tab.isExpanded("other"));

    // Leaving the folder ends it; a file does not expand.
    cursorOn("a.txt");
    tab.expand();
    QCOMPARE(names().size(), 7);
    load(tab, [&] { tab.navigate(loc(root_ + "/sub")); });
    QCOMPARE(names(), QStringList({"deep", "inner.txt", "new.txt", "zz.txt"}));
    load(tab, [&] { tab.goBack(); });
    QCOMPARE(names(), QStringList({"sub", "a.txt", "b.txt"}));
}

void TabTest::extensionColumn()
{
    // Files grouped by kind (#224): the Ext column, off by default,
    // shows what follows the last dot, and its header sorts by it.
    using namespace columns;
    write(root_ + "/z.c", "c");
    write(root_ + "/archive.tar.GZ", "g");
    write(root_ + "/readme", "r");
    Tab tab(services_);
    tab.resize(900, 400);
    tab.show();
    load(tab, [&] { tab.navigate(loc(root_)); });
    ListView* view = tab.view();
    view->applyColumns(Layout::from({}, {}), {});
    QVERIFY(view->isColumnHidden(ExtColumn));
    view->setColumnShown(ExtColumn, true);
    QVERIFY(!view->isColumnHidden(ExtColumn));
    QAbstractItemModel* m = view->model();
    auto column = [&](int c) {
        QStringList cells;
        for (int row = 0; row < m->rowCount(); ++row)
            cells << m->index(row, c).data().toString();
        return cells;
    };
    QCOMPARE(column(NameColumn), QStringList({"sub", "a.txt", "archive.tar.GZ", "b.txt", "readme", "z.c"}));
    QCOMPARE(column(ExtColumn), QStringList({"", "txt", "GZ", "txt", "", "c"}));

    view->header()->setSortIndicator(ExtColumn, Qt::AscendingOrder);  // what a click on the header does
    QCOMPARE(tab.sortBy(), core::SortBy::Extension);
    QCOMPARE(column(NameColumn), QStringList({"sub", "readme", "z.c", "archive.tar.GZ", "a.txt", "b.txt"}));
    view->header()->setSortIndicator(ExtColumn, Qt::DescendingOrder);
    QCOMPARE(column(NameColumn), QStringList({"sub", "b.txt", "a.txt", "archive.tar.GZ", "z.c", "readme"}));
    // And from the session, with the column hidden again.
    tab.setSort(core::SortBy::Name, true);
    view->setColumnShown(ExtColumn, false);
    tab.setSort(core::SortBy::Extension, true);
    QCOMPARE(column(NameColumn), QStringList({"sub", "readme", "z.c", "archive.tar.GZ", "a.txt", "b.txt"}));
}

void TabTest::attributeCells()
{
    using namespace columns;
    QVERIFY(QFile::setPermissions(root_ + "/a.txt", QFileDevice::ReadOwner | QFileDevice::WriteOwner
                                                        | QFileDevice::ReadGroup | QFileDevice::ReadOther));
    Tab tab(services_);
    tab.resize(900, 400);
    tab.show();
    load(tab, [&] { tab.navigate(loc(root_)); });
    ListView* view = tab.view();
    view->applyColumns(Layout::from({"name", "permissions", "owner"}, {}), {});
    QAbstractItemModel* m = view->model();
    auto cell = [&](int column) { return m->index(tab.view()->model()->match(m->index(0, 0), Qt::DisplayRole, QStringLiteral("a.txt")).value(0).row(), column); };
    QSignalSpy messages(&tab, &Tab::message);

    // What ls -l says, from the listing's own stat.
    QCOMPARE(cell(PermissionsColumn).data().toString(), QStringLiteral("-rw-r--r--"));
    struct stat st {};
    QCOMPARE(::stat(QFile::encodeName(root_ + "/a.txt").constData(), &st), 0);
    core::IdNames ids;
    QCOMPARE(cell(OwnerColumn).data().toString(), ids.owner(st.st_uid, st.st_gid));
    QVERIFY(m->index(0, PermissionsColumn).data().toString().startsWith(QLatin1Char('d')));  // sub/

    // The cell edits the nine letters; either spelling changes the file
    // and the row follows.
    QVERIFY(cell(PermissionsColumn).flags() & Qt::ItemIsEditable);
    QVERIFY(cell(OwnerColumn).flags() & Qt::ItemIsEditable);
    QVERIFY(!(cell(SizeColumn).flags() & Qt::ItemIsEditable));
    QCOMPARE(cell(PermissionsColumn).data(Qt::EditRole).toString(), QStringLiteral("rw-r--r--"));
    QVERIFY(m->setData(cell(PermissionsColumn), QStringLiteral("rwxr-x---"), Qt::EditRole));
    QTRY_COMPARE(modeOf(root_ + "/a.txt"), 0750u);
    QTRY_COMPARE(cell(PermissionsColumn).data().toString(), QStringLiteral("-rwxr-x---"));
    QVERIFY(m->setData(cell(PermissionsColumn), QStringLiteral("0604"), Qt::EditRole));
    QTRY_COMPARE(modeOf(root_ + "/a.txt"), 0604u);
    QVERIFY(messages.isEmpty());

    // Not a mode, nobody's name: a message, and the file as it was.
    QVERIFY(!m->setData(cell(PermissionsColumn), QStringLiteral("rwxrwxrwz"), Qt::EditRole));
    QCOMPARE(messages.size(), 1);
    QVERIFY(!m->setData(cell(OwnerColumn), QStringLiteral("no-such-user-zz"), Qt::EditRole));
    QCOMPARE(messages.size(), 2);
    QVERIFY(messages.last().first().toString().contains(QStringLiteral("no-such-user-zz")));
    QCOMPARE(modeOf(root_ + "/a.txt"), 0604u);
    // The text as it stands asks for nothing.
    QVERIFY(!m->setData(cell(OwnerColumn), cell(OwnerColumn).data(Qt::EditRole), Qt::EditRole));
    QVERIFY(!m->setData(cell(PermissionsColumn), QStringLiteral("rw----r--"), Qt::EditRole));
    QCOMPARE(messages.size(), 2);
    // The group alone, to another of this user's groups (any group for
    // root): typed as :group, the owner stays as it is.
    std::optional<quint32> other;
    if (::geteuid() == 0) {
        other = st.st_gid == 1 ? 2 : 1;
    } else {
        std::vector<gid_t> groups(static_cast<size_t>(std::max(0, ::getgroups(0, nullptr))));
        const int n = ::getgroups(static_cast<int>(groups.size()), groups.data());
        for (int i = 0; i < n; ++i)
            if (groups[static_cast<size_t>(i)] != st.st_gid)
                other = groups[static_cast<size_t>(i)];
    }
    if (other) {
        const int before = int(messages.size());
        QVERIFY(m->setData(cell(OwnerColumn), QStringLiteral(":%1").arg(*other), Qt::EditRole));
        struct stat now {};
        QTRY_VERIFY(::stat(QFile::encodeName(root_ + "/a.txt").constData(), &now) == 0 && now.st_gid == *other);
        QCOMPARE(now.st_uid, st.st_uid);
        QTRY_COMPARE(cell(OwnerColumn).data().toString(), ids.owner(st.st_uid, *other));
        QCOMPARE(int(messages.size()), before);
    }
    if (::geteuid() != 0) {
        // Giving the file to root is refused by the system: its words, in the pane.
        const int before = int(messages.size());
        QVERIFY(m->setData(cell(OwnerColumn), QStringLiteral("root"), Qt::EditRole));
        QTRY_COMPARE(int(messages.size()), before + 1);
    }

    // A header click on Permissions orders by the bits, folders first.
    QVERIFY(QFile::setPermissions(root_ + "/b.txt", QFileDevice::ReadOwner));
    load(tab, [&] { tab.reload(); });
    tab.setSort(core::SortBy::Permissions, true);
    QCOMPARE(tab.sortBy(), core::SortBy::Permissions);
    QCOMPARE(m->index(0, NameColumn).data().toString(), QStringLiteral("sub"));
    QCOMPARE(m->index(1, NameColumn).data().toString(), QStringLiteral("b.txt"));  // 0400 before 0604
}

void TabTest::tabWalksTheRow()
{
    using namespace columns;
    QVERIFY(QFile::setPermissions(root_ + "/a.txt", QFileDevice::ReadOwner | QFileDevice::WriteOwner));
    Tab tab(services_);
    tab.resize(900, 400);
    tab.show();
    load(tab, [&] { tab.navigate(loc(root_)); });
    ListView* view = tab.view();
    view->applyColumns(Layout::from({"name", "owner", "permissions"}, {}), {});
    view->setCurrentIndex(view->model()->index(1, 0));  // a.txt
    auto editor = [&] { return view->viewport()->findChild<QLineEdit*>(); };

    // F2 opens the name; Tab goes along the row in the order shown.
    tab.execute(keymap::Command::Rename);
    QVERIFY(view->isEditing());
    QCOMPARE(view->currentIndex().column(), int(NameColumn));
    QTest::keyClick(editor(), Qt::Key_Tab);
    QTRY_COMPARE(view->currentIndex().column(), int(OwnerColumn));
    QTRY_VERIFY(view->isEditing() && editor());
    QTest::keyClick(editor(), Qt::Key_Tab);
    QTRY_COMPARE(view->currentIndex().column(), int(PermissionsColumn));
    QTRY_VERIFY(view->isEditing() && editor() && editor()->text() == QLatin1String("rw-------"));
    QCOMPARE(tab.currentName(), QByteArray("a.txt"));  // still the same row, not renamed

    // Typed and entered: the file has the mode.
    editor()->setText(QStringLiteral("rwxr-xr-x"));
    QTest::keyClick(editor(), Qt::Key_Return);
    QTRY_COMPARE(modeOf(root_ + "/a.txt"), 0755u);
    QTRY_VERIFY(!view->isEditing());

    // Shift+Tab walks back, around the row's end.
    tab.execute(keymap::Command::Rename);
    QTest::keyClick(editor(), Qt::Key_Backtab);
    QTRY_COMPARE(view->currentIndex().column(), int(PermissionsColumn));
    QTRY_VERIFY(view->isEditing() && editor());
    QTest::keyClick(editor(), Qt::Key_Escape);
    QTRY_VERIFY(!view->isEditing());
    QVERIFY(QFile::exists(root_ + "/a.txt"));
}

void TabTest::ownerCompletion()
{
    // Users before the colon, groups after it, completed in the line.
    QLineEdit edit;
    completeOwners(&edit);
    edit.show();
    edit.activateWindow();
    edit.setFocus();
    if (!QTest::qWaitForWindowActive(&edit) || !edit.hasFocus())
        QSKIP("no window activation on this platform");
    QTest::keyClicks(&edit, QStringLiteral("roo"));
    QCOMPARE(edit.text(), QStringLiteral("root"));
    QCOMPARE(edit.selectedText(), QStringLiteral("t"));
    QTest::keyClick(&edit, Qt::Key_End);
    QTest::keyClicks(&edit, QStringLiteral(":roo"));
    QCOMPARE(edit.text(), QStringLiteral("root:root"));
}

void TabTest::attributesEditor()
{
    // The properties panel's editor over a file (rw-r--r--) and a folder
    // (rwxr-xr-x), both root's: it asks only for what was changed in it.
    qRegisterMetaType<core::AttributeChange>();
    AttributesEditor editor;
    QSignalSpy applied(&editor, &AttributesEditor::applyRequested);
    QSignalSpy said(&editor, &AttributesEditor::message);
    auto details = [](quint32 mode, bool dir) {
        core::Details d;
        d.ok = true;
        d.mode = mode;
        d.isDir = dir;
        d.owner = d.group = QStringLiteral("root");
        return d;
    };
    editor.clear();
    editor.add(details(0100644, false));
    editor.add(details(040755, true));
    editor.finish();
    // Nine bits in reading order, then "the contents too" (the one with a text).
    QList<QCheckBox*> boxes;
    QCheckBox* contents = nullptr;
    for (QCheckBox* box : editor.findChildren<QCheckBox*>()) {
        if (box->text().isEmpty())
            boxes.append(box);
        else
            contents = box;
    }
    QCOMPARE(boxes.size(), 9);
    QVERIFY(contents);
    boxes.append(contents);
    auto* apply = editor.findChildren<QPushButton*>().value(0);
    auto* owner = editor.findChild<QLineEdit*>();
    QVERIFY(apply && owner);
    QCOMPARE(owner->text(), QStringLiteral("root:root"));
    // Bits both have are checked, the execute bits only the folder has
    // are half checked.
    QCOMPARE(boxes[0]->checkState(), Qt::Checked);
    QCOMPARE(boxes[2]->checkState(), Qt::PartiallyChecked);
    QCOMPARE(boxes[6]->checkState(), Qt::Checked);
    QCOMPARE(boxes[8]->checkState(), Qt::PartiallyChecked);
    QCOMPARE(boxes[1]->isTristate(), false);

    // Nothing changed: nothing asked, and it says so.
    apply->click();
    QCOMPARE(applied.size(), 0);
    QCOMPARE(said.size(), 1);

    // Others lose read. The half-checked bits are not in the mask, so
    // the folder keeps its execute bits and the file gets none.
    boxes[6]->click();
    QCOMPARE(boxes[6]->checkState(), Qt::Unchecked);
    apply->click();
    QCOMPARE(applied.size(), 1);
    auto change = applied.last().first().value<core::AttributeChange>();
    QCOMPARE(change.mode, std::optional<quint32>(0640));
    QCOMPARE(change.modeMask, 0666u);
    QVERIFY(change.owner.isEmpty());  // the owner was not edited
    QVERIFY(!change.recursive);

    // The group alone, typed next to the owner as it is, down the tree:
    // no uid is asked for, and no mode once the items are read again.
    editor.clear();
    editor.add(details(0100644, false));
    editor.add(details(040755, true));
    editor.finish();
    owner->setText(QStringLiteral("root:54321"));
    boxes[9]->click();
    apply->click();
    QCOMPARE(applied.size(), 2);
    change = applied.last().first().value<core::AttributeChange>();
    QVERIFY(!change.mode);
    QVERIFY(!change.owner.uid);
    QCOMPARE(change.owner.gid, std::optional<quint32>(54321));
    QVERIFY(change.recursive);

    // A name nobody has: said, not asked for.
    owner->setText(QStringLiteral("no-such-user-zz:root"));
    apply->click();
    QCOMPARE(applied.size(), 2);
    QCOMPARE(said.size(), 2);
    QVERIFY(said.last().first().toString().contains(QStringLiteral("no-such-user-zz")));

    // Files only: there is no "contents" to offer.
    editor.clear();
    editor.add(details(0100600, false));
    editor.finish();
    QVERIFY(boxes[9]->isHidden());
    QCOMPARE(boxes[2]->isTristate(), false);
}

void TabTest::cutNamesSitOnTheirLine()
{
    // A name too long for its cell was laid out whole by the style: where
    // the part cut off held characters from another font (the fullwidth
    // forms yt-dlp writes), the line was taller and what showed of the
    // name sat higher than the rest of its row (#218). Two names alike
    // in all that shows are drawn alike.
    const QString head = QString(70, QLatin1Char('n')) + QLatin1Char(' ');
    const QString tail = QStringLiteral(" to the end.txt");
    const QString plain = head + QStringLiteral("plain") + tail;
    const QString wide = head + QString::fromUtf8("ｂ｜ｃ：？") + tail;
    write(root_ + '/' + plain, "x");
    write(root_ + '/' + wide, "x");
    Tab tab(services_);
    tab.show();
    load(tab, [&] { tab.navigate(loc(root_)); });
    ListView* view = tab.view();
    view->applyColumns(columns::Layout::from({}, {}), {});
    tab.resize(600, 300);
    QTRY_VERIFY(view->header()->sectionSize(ListModel::NameColumn) < view->fontMetrics().horizontalAdvance(head));
    auto cell = [&](const QString& name) {
        for (int row = 0; row < view->model()->rowCount(); ++row) {
            const QModelIndex index = view->model()->index(row, ListModel::NameColumn);
            if (index.data(Qt::DisplayRole).toString() == name)
                return view->viewport()->grab(view->visualRect(index)).toImage();
        }
        return QImage();
    };
    QVERIFY(view->currentIndex().data(Qt::DisplayRole).toString() == QStringLiteral("sub"));  // neither is the cursor row
    const QImage a = cell(plain);
    QVERIFY(!a.isNull());
    QCOMPARE(cell(wide), a);
}

void TabTest::nameKeepsAFloor()
{
    using namespace columns;
    Tab tab(services_);
    tab.show();
    load(tab, [&] { tab.navigate(loc(root_)); });
    ListView* view = tab.view();
    QHeaderView* h = view->header();
    view->applyColumns(Layout::from({}, {}), {});  // the default columns, as a pane applies them
    // Widths come from the font, which differs from machine to machine:
    // the test sizes the tab from what the columns ask for.
    int others = 0;
    for (int c = NameColumn + 1; c < ColumnCount; ++c)
        if (!view->isColumnHidden(c))
            others += h->sectionSize(c);
    const int roomy = others + view->nameFloor() + 300;

    // Room for everything: Name takes the rest, nothing to scroll.
    tab.resize(roomy, 400);
    QTRY_VERIFY(h->sectionSize(NameColumn) > view->nameFloor());
    QTRY_COMPARE(h->length(), view->viewport()->width());
    QTRY_COMPARE(view->horizontalScrollBar()->maximum(), 0);

    // A pane too narrow for its columns: Name keeps its floor and the
    // list scrolls sideways to the rest instead of cutting it off.
    tab.resize(others / 2 + view->nameFloor(), 400);
    QTRY_COMPARE(h->sectionSize(NameColumn), view->nameFloor());
    QVERIFY(h->length() > view->viewport()->width());
    QTRY_VERIFY(view->horizontalScrollBar()->maximum() > 0);
    // The cursor row is still outlined across what is in view.
    QCOMPARE(view->rowRect(view->model()->index(0, 0)).width(), view->viewport()->width());

    // Wide again: back to filling the pane exactly.
    tab.resize(roomy, 400);
    QTRY_COMPARE(h->length(), view->viewport()->width());
    QTRY_COMPARE(view->horizontalScrollBar()->maximum(), 0);
}

void TabTest::archiveMenu()
{
    // "Extract to" is on the menu when all it would act on is archives:
    // by name, so empty files do.
    using keymap::Command;
    write(root_ + "/x.zip", "");
    write(root_ + "/y.tar.gz", "");
    QVERIFY(QDir().mkpath(root_ + "/folder.zip"));
    Tab tab(services_);
    tab.resize(600, 400);
    tab.show();
    load(tab, [&] { tab.navigate(loc(root_)); });
    ListView* view = tab.view();
    auto rowOf = [&](const QString& name) {
        for (int i = 0; i < view->model()->rowCount(); ++i)
            if (view->model()->index(i, 0).data().toString() == name)
                return view->model()->index(i, 0);
        return QModelIndex();
    };
    auto offered = [&](const QString& name) {
        const QPoint at = view->visualRect(rowOf(name)).center();
        QContextMenuEvent event(QContextMenuEvent::Mouse, at, view->viewport()->mapToGlobal(at));
        QCoreApplication::sendEvent(view->viewport(), &event);
        bool found = false;
        for (QMenu* m : view->findChildren<QMenu*>()) {
            if (!m->isVisible())
                continue;
            for (const QAction* a : m->actions())
                found = found || (a->data().isValid() && a->data().toInt() == int(Command::Extract));
            m->close();
        }
        return found;
    };
    QVERIFY(offered("x.zip"));
    QVERIFY(!offered("a.txt"));
    QVERIFY(!offered("folder.zip"));
    QVERIFY(!offered("sub"));
    tab.markGlob(QStringLiteral("*.zip"), true);
    tab.markGlob(QStringLiteral("*.gz"), true);
    tab.markGlob(QStringLiteral("folder*"), false);
    QCOMPARE(tab.markedCount(), 2);
    QCOMPARE(tab.selectedArchives().size(), 2u);
    QVERIFY(offered("a.txt"));  // the marks are what it acts on
    tab.markGlob(QStringLiteral("a.txt"), true);
    QVERIFY(!offered("x.zip"));
}

void TabTest::contextMenus()
{
    using keymap::Command;
    // Every entry of every menu is a command with words to show, once.
    for (menu::Context context : {menu::Context::Item, menu::Context::Archive, menu::Context::Folder, menu::Context::Tabs,
                                  menu::Context::Tree, menu::Context::TreeMount, menu::Context::Trashed,
                                  menu::Context::TreeTrash}) {
        QSet<int> seen;
        const auto& entries = menu::contextEntries(context);
        QVERIFY(!entries.empty());
        QVERIFY(entries.front().command != Command::None && entries.back().command != Command::None);
        for (const menu::Entry& e : entries) {
            if (e.command == Command::None)
                continue;
            QVERIFY2(!menu::entryText(e).isEmpty(), qPrintable(keymap::name(e.command)));
            QVERIFY2(!seen.contains(int(e.command)), qPrintable(keymap::name(e.command)));
            seen.insert(int(e.command));
        }
    }

    Tab tab(services_);
    tab.resize(600, 400);
    tab.show();
    load(tab, [&] { tab.navigate(loc(root_)); });
    ListView* view = tab.view();
    QSignalSpy commands(&tab, &Tab::commandRequested);
    auto rightClick = [&](const QPoint& at) {
        QContextMenuEvent event(QContextMenuEvent::Mouse, at, view->viewport()->mapToGlobal(at));
        QCoreApplication::sendEvent(view->viewport(), &event);
        QMenu* menu = nullptr;
        for (QMenu* m : view->findChildren<QMenu*>())
            if (m->isVisible())
                menu = m;
        return menu;
    };
    auto commandsOf = [](QMenu* menu) {
        QList<int> out;
        for (QAction* a : menu->actions())
            if (a->data().isValid())
                out << a->data().toInt();
        return out;
    };

    // On a row: the cursor goes there, the first line names it, and a
    // choice comes out as the command the key would give.
    const QModelIndex b = view->model()->index(2, 0);  // b.txt
    QMenu* menu = rightClick(view->visualRect(b).center());
    QVERIFY(menu);
    QCOMPARE(tab.currentName(), QByteArray("b.txt"));
    QCOMPARE(menu->actions().first()->text(), QStringLiteral("b.txt"));
    QVERIFY(!menu->actions().first()->isEnabled());
    QVERIFY(commandsOf(menu).contains(int(Command::Properties)));
    QVERIFY(!commandsOf(menu).contains(int(Command::Mkdir)));
    // One key beside each entry, so the keys stay close to the words.
    for (QAction* a : menu->actions())
        if (a->data().isValid())
            QVERIFY2(!a->text().section(QLatin1Char('\t'), 1).contains(QLatin1Char(',')), qPrintable(a->text()));
    for (QAction* a : menu->actions())
        if (a->data().toInt() == int(Command::Copy))
            a->trigger();
    QCOMPARE(commands.size(), 1);
    QCOMPARE(commands.last().first().value<keymap::Command>(), Command::Copy);
    menu->close();

    // With marks, the commands are for them, and the menu says so even
    // when the click is on an unmarked row.
    view->setCurrentIndex(view->model()->index(0, 0));
    markFirstRows(tab, 2);
    menu = rightClick(view->visualRect(b).center());
    QVERIFY(menu);
    QVERIFY(menu->actions().first()->text().contains(QLatin1Char('2')));
    menu->close();

    // On empty space: the folder's own menu.
    menu = rightClick(QPoint(20, view->viewport()->height() - 5));
    QVERIFY(menu);
    QVERIFY(commandsOf(menu).contains(int(Command::Mkdir)));
    QVERIFY(!commandsOf(menu).contains(int(Command::Trash)));
    menu->close();
}

QTEST_MAIN(TabTest)
#include "test_tab.moc"
