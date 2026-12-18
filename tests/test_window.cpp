// The whole window over temp folders, offscreen. These are the things
// that only work when the parts are wired together, and that broke
// unnoticed before: the tree's keys and drops reaching the window, the
// tab strip's and the tree's right-click menus, the column list driven
// from the keyboard, the function bar's layers.
#include "core/jobs/transfer.h"
#include "packpanel.h"
#include "syncpanel.h"
#include "attributesedit.h"
#include "config.h"
#include "fm1.h"
#include "funcbar.h"
#include "imageview.h"
#include "highlight.h"
#include "jobs/bars.h"
#include "jobs/strip.h"
#include "keymap.h"
#include "mainwindow.h"
#include "menu.h"
#include "multirename.h"
#include "openwith.h"
#include "pane/columns.h"
#include "pane/listview.h"
#include "pane/listmodel.h"
#include "pane/pane.h"
#include "pane/tabbar.h"
#include "preview.h"
#include "properties.h"
#include "tree.h"
#include "uris.h"
#include "videoplay.h"
#include "viewer.h"

#include <utime.h>
#include <QComboBox>
#include <QTreeWidget>
#include <QUrl>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QDir>
#include <QFile>
#include <QFontDatabase>
#include <QHeaderView>
#include <QLabel>
#include <QMenuBar>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMimeData>
#include <QPlainTextEdit>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QTextBlock>
#include <QTextLayout>
#include <QWheelEvent>
#include <QToolButton>
#include <csignal>
#include <memory>

#include <sys/stat.h>
#include <unistd.h>

using keymap::Command;

namespace {

// Apps, defaults and PATH of the test's own (set in main, before GLib
// reads them): a stand-in viewer registered for text, which writes down
// its arguments.
QString g_env;

QStringList viewerCall()
{
    QFile f(g_env + "/viewer-call");
    return f.open(QIODevice::ReadOnly)
        ? QString::fromUtf8(f.readAll()).split(QLatin1Char('\n'), Qt::SkipEmptyParts) : QStringList();
}

QByteArray read(const QString& path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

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

// A right click as the platform delivers it: the menu the widget puts up.
QMenu* rightClick(QWidget* owner, QWidget* target, const QPoint& at)
{
    QContextMenuEvent event(QContextMenuEvent::Mouse, at, target->mapToGlobal(at));
    QCoreApplication::sendEvent(target, &event);
    for (QMenu* menu : owner->findChildren<QMenu*>())
        if (menu->isVisible())
            return menu;
    return nullptr;
}

QList<int> commandsOf(const QMenu* menu)
{
    QList<int> out;
    for (const QAction* a : menu->actions())
        if (a->data().isValid())
            out << a->data().toInt();
    return out;
}

bool choose(QMenu* menu, Command command)
{
    for (QAction* a : menu->actions()) {
        if (a->data().isValid() && a->data().toInt() == int(command)) {
            a->trigger();
            menu->close();
            return true;
        }
    }
    return false;
}

} // namespace

class WindowTest : public QObject {
    Q_OBJECT
private Q_SLOTS:
    void init();
    void cleanup();
    void treeKeysReachTheWindow();
    void dropOnATreeFolderCopies();
    void dragCarriesMarksOrTheRow();
    void dropsOnTheList();
    void dropsFromAnotherProgram();
    void tabStripMenu();
    void treeMenu();
    void rightClickInTheOtherPane();
    void columnListFromTheKeyboard();
    void functionBarLayers();
    void keysOfAnOlderConfig();
    void propertiesGoDownAFolder();
    void promptOutlivesItsTab();
    void cursorStaysWhereItsItemWas();
    void openWith();
    void undoAndRedo();
    void warningsSayWhatCannotBeUndone();
    void queueBehindARunningJob();
    void extractAsksLikeACopy();
    void extractWholeArchives();
    void abortAtAQuestion();
    void findResultsPack();
    void deleteInResultsKeepsTheCursor();
    void oneKeyTwoLines();
    void viewerLoadsOnInAOneLineFile();
    void upFromALockedTab();
    void propertiesOverDBus();
    void revealFromALockedTab();
    void backAndForwardKeys();
    void restoreAndEmptyTheTrash();
    void pathAndNameAsText();
    void findTakesTerms();
    void linkIntoTheOtherPane();
    void panesSwapAndFollow();
    void tabsMoveAlongTheStrip();
    void newFoldersSeveralAndNested();
    void expandKeysAndArrow();
    void pasteFromElsewhereKeepsMarks();
    void archivesRefuseRenameAndProperties();
    void viewRefusesAFifo();
    void hiddenTreeNotesOnlyWhatItLoaded();
    void syncPanel();
    void packPanelEnterPacksOnce();
    void packPanelTakesAPassword();
    void aQuestionWaitsItsTurn();
    void promptFromTheMenuKeepsTheKeys();
    void treeNodeGoesWhileListed();
    void treeRowsGoUnderTheCursor();
    void answersAfterTheirAskerIsGone();
    void focusComesBackToTheList();
    void archivePasswords();
    void previewZoom();
    void audioPlaysOnTheKeyOnly();
    void videoHasSound();
    void syntaxColoursFromBat();
    void viewerFonts();
    void viewerFindsAndGoes();
    void terminalInTheTabsFolder();
    void growingFileUpdatesItsRow();
    void longPathsDoNotWidenTheWindow();
    void jobStripFitsANarrowWindow();
    void permissionDeniedOffersAdministrator();

private:
    // Shift+F8 on the left tab's selection, confirmed.
    void deleteSelection();
    Pane* left() const { return window_->leftPane(); }
    Pane* right() const
    {
        for (Pane* p : window_->findChildren<Pane*>())
            if (p != left())
                return p;
        return nullptr;
    }
    Tree* tree() const { return window_->findChild<Tree*>(); }
    // The index of a folder in the tree, loading the way down to it.
    QModelIndex treeIndex(const QString& path);
    QLineEdit* promptEdit() const
    {
        const auto* bar = window_->findChild<PromptBar*>();
        return bar ? bar->findChild<QLineEdit*>() : nullptr;
    }

    // The button of that text among w's, a shown one first; null when none.
    template <typename Button>
    static Button* buttonOf(const QWidget* w, const QString& text)
    {
        Button* hidden = nullptr;
        for (Button* b : w->findChildren<Button*>()) {
            if (b->text() == text && b->isVisible())
                return b;
            if (b->text() == text)
                hidden = b;
        }
        return hidden;
    }
    // The prompt that is up now: closed ones linger until they are deleted.
    PromptBar* openPrompt() const
    {
        for (PromptBar* bar : window_->findChildren<PromptBar*>())
            if (bar->isVisible())
                return bar;
        return nullptr;
    }
    // The row of the one job that waits in the queue.
    JobRow* queuedRow() const
    {
        for (JobRow* row : window_->findChildren<JobRow*>())
            if (row->isVisible() && !row->job()->hasStarted() && !row->job()->done())
                return row;
        return nullptr;
    }

    // The colour a highlighter gave the first character of a text
    // view; invalid while it is plain.
    static QColor firstColour(const QPlainTextEdit* edit)
    {
        const auto formats = edit->document()->firstBlock().layout()->formats();
        return formats.isEmpty() ? QColor() : formats.first().format.foreground().color();
    }

    // Every job has ended and been taken note of, and the keys are the list's again.
    void settle()
    {
        QTRY_VERIFY(window_->findChildren<core::Job*>().isEmpty());
        QTRY_VERIFY(left()->activeTab()->view()->hasFocus());
    }
    // Whether some label under w reads text (the status line, a bar).
    static bool shows(const QWidget* w, const QString& text)
    {
        for (const QLabel* label : w->findChildren<QLabel*>())
            if (label->isVisible() && label->text().contains(text))
                return true;
        return false;
    }

    QTemporaryDir tmp_;
    QString a_, b_;
    std::unique_ptr<Config> config_;
    std::unique_ptr<MainWindow> window_;
};

void WindowTest::init()
{
    // Per case: a/ (sub/, one.txt, two.txt) on the left, b/ (from-b.txt)
    // on the right, a config and a state of their own.
    QVERIFY(tmp_.isValid());
    const QString root = tmp_.path() + QLatin1Char('/') + QString::fromLatin1(QTest::currentTestFunction());
    a_ = root + "/a";
    b_ = root + "/b";
    QVERIFY(QDir().mkpath(a_ + "/sub"));
    QVERIFY(QDir().mkpath(b_));
    write(a_ + "/one.txt", "1");
    write(a_ + "/two.txt", "2");
    write(b_ + "/from-b.txt", "b");
    config_ = std::make_unique<Config>(root + "/superfar.ini");
    config_->setLastVersion(QStringLiteral(SUPERFAR_VERSION));  // no about note over the pane
    window_ = std::make_unique<MainWindow>(config_.get(), loc(a_), loc(b_));
    window_->resize(1200, 800);
    window_->show();
    QVERIFY(QTest::qWaitForWindowActive(window_.get()));
    QTRY_COMPARE(left()->activeTab()->entryNames().size(), 3);
    QTRY_COMPARE(right()->activeTab()->entryNames().size(), 1);
    QTRY_VERIFY(left()->activeTab()->view()->hasFocus());
}

void WindowTest::cleanup()
{
    window_.reset();
    config_.reset();
}

QModelIndex WindowTest::treeIndex(const QString& path)
{
    auto* model = qobject_cast<TreeModel*>(tree()->model());
    const core::Location target = loc(path);
    QModelIndex found;
    // The tree reveals the active tab's folder on its own; anything
    // below it loads when asked.
    [&] {
        QTRY_VERIFY(model->indexFor(loc(a_)).isValid());
        const QModelIndex a = model->indexFor(loc(a_));
        if (target == loc(a_)) {
            found = a;
            return;
        }
        model->load(a);
        QTRY_VERIFY(model->indexFor(target).isValid());
        found = model->indexFor(target);
    }();
    return found;
}

void WindowTest::treeKeysReachTheWindow()
{
    // Tab comes back from the tree to the pane.
    window_->execute(Command::FocusTree);
    QTRY_VERIFY(tree()->hasFocus());
    QTest::keyClick(tree(), Qt::Key_Tab);
    QTRY_VERIFY(left()->activeTab()->view()->hasFocus());

    // A function key pressed in the tree acts on the active tab: F7
    // asks for a folder name and makes it there.
    window_->execute(Command::FocusTree);
    QTRY_VERIFY(tree()->hasFocus());
    QTest::keyClick(tree(), Qt::Key_F7);
    QTRY_VERIFY(promptEdit());
    promptEdit()->setText(QStringLiteral("made-from-the-tree"));
    QTest::keyClick(promptEdit(), Qt::Key_Return);
    QTRY_VERIFY(QDir(a_ + "/made-from-the-tree").exists());

    // The tree's own keys stay its own: Down moves in the tree.
    const QModelIndex before = tree()->currentIndex();
    tree()->setFocus();
    QTest::keyClick(tree(), Qt::Key_Down);
    QVERIFY(tree()->currentIndex() != before);
}

void WindowTest::dropOnATreeFolderCopies()
{
    auto* model = qobject_cast<TreeModel*>(tree()->model());
    const QModelIndex sub = treeIndex(a_ + "/sub");
    QVERIFY(sub.isValid());
    const std::unique_ptr<QMimeData> files(uris::make({loc(b_ + "/from-b.txt")}, false));
    QVERIFY(model->canDropMimeData(files.get(), Qt::CopyAction, -1, -1, sub));
    QVERIFY(model->dropMimeData(files.get(), Qt::CopyAction, -1, -1, sub));
    // The drop is a copy job in the window, not a signal into nowhere.
    QTRY_VERIFY(QFile::exists(a_ + "/sub/from-b.txt"));
    QVERIFY(QFile::exists(b_ + "/from-b.txt"));

    // And a move takes the file with it.
    write(b_ + "/moved.txt", "m");
    const std::unique_ptr<QMimeData> more(uris::make({loc(b_ + "/moved.txt")}, false));
    QVERIFY(model->dropMimeData(more.get(), Qt::MoveAction, -1, -1, sub));
    QTRY_VERIFY(QFile::exists(a_ + "/sub/moved.txt"));
    QTRY_VERIFY(!QFile::exists(b_ + "/moved.txt"));
}

void WindowTest::dragCarriesMarksOrTheRow()
{
    // What leaves the window in a drag (#242).
    write(a_ + "/sp ace #1 100%.txt", "s");
    write(a_ + "/za\xc5\xbc\xc3\xb3\xc5\x82\xc4\x87.txt", "u");
    write(a_ + "/sub/inner.txt", "i");
    Tab* tab = left()->activeTab();
    tab->reloadWithCursor("one.txt");
    QTRY_COMPARE(tab->currentName(), QByteArray("one.txt"));
    auto* model = qobject_cast<ListModel*>(tab->view()->model());
    auto carried = [&](const QByteArray& row) {
        const std::unique_ptr<QMimeData> data(model->mimeData({model->index(model->rowOf(row), 0)}));
        // Both forms other file managers read, saying the same.
        [&] {
            QVERIFY(data->hasUrls());
            QVERIFY(data->hasFormat(QStringLiteral("x-special/gnome-copied-files")));
            QVERIFY(data->data(QStringLiteral("x-special/gnome-copied-files")).startsWith("copy\n"));
        }();
        std::vector<core::Location> files, plain;
        bool cut = true;
        [&] {
            QVERIFY(uris::read(data.get(), &files, &cut));
            QVERIFY(!cut);
            // As a program that knows only text/uri-list sees it.
            QMimeData only;
            only.setUrls(data->urls());
            QVERIFY(uris::read(&only, &plain, &cut));
        }();
        [&] { QCOMPARE(plain, files); }();
        return files;
    };
    using Files = std::vector<core::Location>;
    QVERIFY(model->mimeTypes().contains(QStringLiteral("text/uri-list")));
    QVERIFY(model->flags(model->index(model->rowOf("one.txt"), 0)) & Qt::ItemIsDragEnabled);

    // Nothing marked: the row that is dragged, whatever the cursor is on.
    QCOMPARE(carried("two.txt"), Files({loc(a_ + "/two.txt")}));
    // Names that a URI has to escape come back as they are.
    QCOMPARE(carried("sp ace #1 100%.txt"), Files({loc(a_ + "/sp ace #1 100%.txt")}));
    const QByteArray polish = "za\xc5\xbc\xc3\xb3\xc5\x82\xc4\x87.txt";
    QCOMPARE(carried(polish), Files({loc(a_ + '/' + QString::fromUtf8(polish))}));

    // Marks: all of them, in list order, and not the row under the pointer.
    tab->view()->setCurrentIndex(model->index(model->rowOf("two.txt"), 0));
    tab->execute(Command::Mark);
    tab->view()->setCurrentIndex(model->index(model->rowOf("one.txt"), 0));
    tab->execute(Command::Mark);
    QCOMPARE(carried("sub"), Files({loc(a_ + "/one.txt"), loc(a_ + "/two.txt")}));
    tab->clearMarks();

    // A row inside an expanded folder is the file where it is.
    tab->view()->setCurrentIndex(model->index(model->rowOf("sub"), 0));
    window_->execute(Command::Expand);
    QTRY_VERIFY(model->rowOf("sub/inner.txt") >= 0);
    QCOMPARE(carried("sub/inner.txt"), Files({loc(a_ + "/sub/inner.txt")}));

    // So is a row of Find results.
    Tab* found = left()->newSearchTab(loc(a_), QStringLiteral("inner"));
    QTRY_COMPARE(found->entryNames(), QStringList({"sub/inner.txt"}));
    auto* results = qobject_cast<ListModel*>(found->view()->model());
    const std::unique_ptr<QMimeData> data(results->mimeData({results->index(0, 0)}));
    QCOMPARE(data->urls(), QList<QUrl>({QUrl::fromLocalFile(a_ + "/sub/inner.txt")}));

    // A real drag would start from a press and a move past the threshold;
    // what it would carry is the model's answer for the pressed row.
    QCOMPARE(model->dragLocations(model->rowOf("two.txt")), Files({loc(a_ + "/two.txt")}));
    QVERIFY(model->dragLocations(-1).empty());
}

void WindowTest::dropsOnTheList()
{
    // Drops delivered as events: where they land is the view's answer (#242).
    write(b_ + "/x.txt", "x");
    write(b_ + "/y.txt", "y");
    QVERIFY(QDir().mkpath(b_ + "/folder/inside"));
    Tab* tab = left()->activeTab();
    QTRY_VERIFY(tab->entryNames().contains(QStringLiteral("sub")));
    ListView* view = tab->view();
    auto* model = qobject_cast<ListModel*>(view->model());
    auto rowCentre = [&](const QByteArray& name) { return view->visualRect(model->index(model->rowOf(name), 0)).center(); };
    // Enter, move and drop, as the platform sends them. False: turned down.
    auto drop = [&](const QPoint& at, const std::vector<core::Location>& files, Qt::DropAction action) {
        const std::unique_ptr<QMimeData> data(uris::make(files, false));
        QDragEnterEvent enter(QPointF(at), Qt::CopyAction | Qt::MoveAction, data.get(), Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(view->viewport(), &enter);
        QDragMoveEvent move(QPointF(at), Qt::CopyAction | Qt::MoveAction, data.get(), Qt::LeftButton, Qt::NoModifier);
        move.setDropAction(action);
        QCoreApplication::sendEvent(view->viewport(), &move);
        QDropEvent event(QPointF(at), Qt::CopyAction | Qt::MoveAction, data.get(), Qt::LeftButton, Qt::NoModifier);
        event.setDropAction(action);
        QCoreApplication::sendEvent(view->viewport(), &event);
        return event.isAccepted() && move.isAccepted();
    };
    auto idle = [&] { QTRY_VERIFY(window_->findChildren<core::Job*>().isEmpty()); };

    // On a folder row: into that folder, a copy.
    QVERIFY(drop(rowCentre("sub"), {loc(b_ + "/x.txt")}, Qt::CopyAction));
    QTRY_VERIFY(QFile::exists(a_ + "/sub/x.txt"));
    QVERIFY(QFile::exists(b_ + "/x.txt"));
    QVERIFY(!QFile::exists(a_ + "/x.txt"));
    idle();

    // On a file row: into the folder the list shows, not "into the file".
    QVERIFY(drop(rowCentre("one.txt"), {loc(b_ + "/y.txt")}, Qt::CopyAction));
    QTRY_VERIFY(QFile::exists(a_ + "/y.txt"));
    idle();

    // On the empty space below the rows: the same, and a move takes it along.
    const QPoint below(view->viewport()->width() / 2, view->viewport()->height() - 4);
    QVERIFY(!view->indexAt(below).isValid());
    QVERIFY(drop(below, {loc(b_ + "/folder")}, Qt::MoveAction));
    QTRY_VERIFY(QDir(a_ + "/folder/inside").exists());
    QTRY_VERIFY(!QFile::exists(b_ + "/folder"));
    idle();
    // The list shows what came, the other pane that it went.
    QTRY_VERIFY(tab->entryNames().contains(QStringLiteral("folder")));
    QTRY_VERIFY(!right()->activeTab()->entryNames().contains(QStringLiteral("folder")));

    // What must do nothing. Where it already is:
    QVERIFY(!drop(below, {loc(a_ + "/one.txt")}, Qt::MoveAction));
    QVERIFY(!drop(rowCentre("two.txt"), {loc(a_ + "/one.txt")}, Qt::CopyAction));
    // A folder onto itself:
    QVERIFY(!drop(rowCentre("sub"), {loc(a_ + "/sub")}, Qt::MoveAction));
    QVERIFY(window_->findChildren<core::Job*>().isEmpty());
    QVERIFY(QFile::exists(a_ + "/one.txt") && QDir(a_ + "/sub").exists());

    // A folder into one of its own: the job says it cannot, nothing moves.
    QVERIFY(QDir().mkpath(a_ + "/folder/inside/deeper"));
    tab->reloadWithCursor("folder");
    QTRY_COMPARE(tab->currentName(), QByteArray("folder"));
    QVERIFY(model->dropMimeData(std::unique_ptr<QMimeData>(uris::make({loc(a_ + "/folder")}, false)).get(), Qt::MoveAction, -1, -1,
                                model->index(model->rowOf("folder"), 0)) == false);
    Q_EMIT tab->dropRequested({loc(a_ + "/folder")}, loc(a_ + "/folder/inside"), true);
    QTRY_VERIFY(window_->findChild<ErrorBar*>());
    QVERIFY(shows(window_->findChild<ErrorBar*>(), QStringLiteral("cannot copy a folder into itself")));
    buttonOf<QPushButton>(window_->findChild<ErrorBar*>(), QStringLiteral("&Skip"))->click();
    QTRY_VERIFY(window_->findChild<LogBar*>());
    QTest::keyClick(QApplication::focusWidget(), Qt::Key_Escape);
    idle();
    QVERIFY(QDir(a_ + "/folder/inside/deeper").exists());
    QVERIFY(!QFile::exists(a_ + "/folder/inside/folder"));

    // Data that holds no files is not for the list.
    {
        QMimeData text;
        text.setText(QStringLiteral("just words"));
        QDragEnterEvent enter(QPointF(below), Qt::CopyAction, &text, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(view->viewport(), &enter);
        QDropEvent event(QPointF(below), Qt::CopyAction, &text, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(view->viewport(), &event);
        QVERIFY(window_->findChildren<core::Job*>().isEmpty());
    }
}

void WindowTest::dropsFromAnotherProgram()
{
    // Files dragged in from elsewhere, and what moves the marks (#242).
    QTemporaryDir elsewhere;
    write(elsewhere.path() + "/from far.txt", "far");
    write(elsewhere.path() + "/cut me.txt", "cut");
    Tab* tab = left()->activeTab();
    QTRY_VERIFY(tab->entryNames().contains(QStringLiteral("sub")));
    auto* model = qobject_cast<ListModel*>(tab->view()->model());
    std::vector<core::Location> files;
    bool cut = false;

    // Plain text/uri-list, as a browser or another file manager sends it.
    QMimeData plain;
    plain.setData(QStringLiteral("text/uri-list"),
                  QUrl::fromLocalFile(elsewhere.path() + "/from far.txt").toEncoded() + "\r\n");
    QVERIFY(uris::holdsFiles(&plain));
    QVERIFY(uris::read(&plain, &files, &cut));
    QCOMPARE(files, std::vector<core::Location>({loc(elsewhere.path() + "/from far.txt")}));
    QVERIFY(!cut);
    QVERIFY(model->canDropMimeData(&plain, Qt::CopyAction, -1, -1, {}));
    QVERIFY(model->dropMimeData(&plain, Qt::CopyAction, -1, -1, {}));
    QTRY_VERIFY(QFile::exists(a_ + "/from far.txt"));
    QVERIFY(QFile::exists(elsewhere.path() + "/from far.txt"));
    QTRY_VERIFY(window_->findChildren<core::Job*>().isEmpty());

    // The GNOME form says cut or copy; the list reads the files from it
    // and the drop's own action decides.
    QMimeData gnome;
    gnome.setData(QStringLiteral("x-special/gnome-copied-files"),
                  "cut\n" + QUrl::fromLocalFile(elsewhere.path() + "/cut me.txt").toEncoded() + "\n");
    QVERIFY(uris::read(&gnome, &files, &cut));
    QVERIFY(cut);
    QCOMPARE(files.size(), 1u);
    QVERIFY(model->dropMimeData(&gnome, Qt::MoveAction, -1, -1, model->index(model->rowOf("sub"), 0)));
    QTRY_VERIFY(QFile::exists(a_ + "/sub/cut me.txt"));
    QTRY_VERIFY(!QFile::exists(elsewhere.path() + "/cut me.txt"));
    QTRY_VERIFY(window_->findChildren<core::Job*>().isEmpty());

    // Nothing in it: turned down, by the check and by the drop.
    QMimeData empty;
    QVERIFY(!uris::holdsFiles(&empty));
    QVERIFY(!uris::read(&empty, &files, &cut));
    QVERIFY(!model->canDropMimeData(&empty, Qt::CopyAction, -1, -1, {}));
    QVERIFY(!model->dropMimeData(&empty, Qt::CopyAction, -1, -1, {}));
    QVERIFY(!uris::holdsFiles(nullptr));
    QMimeData blank;
    blank.setData(QStringLiteral("x-special/gnome-copied-files"), "copy\n\n");
    QVERIFY(!uris::read(&blank, &files, &cut));
    QVERIFY(!model->dropMimeData(&blank, Qt::CopyAction, -1, -1, {}));

    // Between the panes: the marks that were dragged are spent when the
    // job ends, and the cursor of the source stays in the list.
    Tab* other = right()->activeTab();
    QTRY_VERIFY(other->entryNames().contains(QStringLiteral("from-b.txt")));
    tab->reloadWithCursor("one.txt");
    QTRY_COMPARE(tab->currentName(), QByteArray("one.txt"));
    tab->execute(Command::Mark);
    tab->execute(Command::Mark);
    QCOMPARE(tab->markedCount(), 2);
    auto* target = qobject_cast<ListModel*>(other->view()->model());
    const std::unique_ptr<QMimeData> dragged(model->mimeData({model->index(model->rowOf("one.txt"), 0)}));
    QVERIFY(target->dropMimeData(dragged.get(), Qt::MoveAction, -1, -1, {}));
    QTRY_VERIFY(QFile::exists(b_ + "/one.txt") && QFile::exists(b_ + "/two.txt"));
    QTRY_VERIFY(!QFile::exists(a_ + "/one.txt") && !QFile::exists(a_ + "/two.txt"));
    QTRY_VERIFY(window_->findChildren<core::Job*>().isEmpty());
    QTRY_COMPARE(tab->markedCount(), 0);
    QTRY_VERIFY(!tab->entryNames().contains(QStringLiteral("one.txt")));
    QTRY_VERIFY(!tab->currentName().isEmpty());
    QTRY_VERIFY(other->entryNames().contains(QStringLiteral("two.txt")));
    // And one undo takes the move back.
    window_->execute(Command::Undo);
    QTRY_VERIFY(QFile::exists(a_ + "/one.txt") && QFile::exists(a_ + "/two.txt"));
}

void WindowTest::tabStripMenu()
{
    // The right pane's strip while the left pane is the active one: the
    // commands are for the pane whose strip was clicked.
    auto* strip = right()->findChild<TabBar*>();
    QVERIFY(strip);
    QCOMPARE(right()->tabCount(), 1);
    QMenu* menu = rightClick(strip, strip, strip->tabRect(0).center());
    QVERIFY(menu);
    QList<int> expected;
    for (const menu::Entry& e : menu::contextEntries(menu::Context::Tabs))
        if (e.command != Command::None)  // a separator
            expected << int(e.command);
    QCOMPARE(commandsOf(menu), expected);
    QVERIFY(choose(menu, Command::NewTab));
    QCOMPARE(right()->tabCount(), 2);
    QCOMPARE(left()->tabCount(), 1);
    QCOMPARE(right()->activeIndex(), 1);

    // A right click on a tab makes it the current one; Lock locks it,
    // Close closes it.
    menu = rightClick(strip, strip, strip->tabRect(0).center());
    QVERIFY(menu);
    QCOMPARE(right()->activeIndex(), 0);
    QVERIFY(choose(menu, Command::LockTab));
    QVERIFY(right()->activeTab()->isLocked());
    menu = rightClick(strip, strip, strip->tabRect(1).center());
    QVERIFY(menu);
    QCOMPARE(right()->activeIndex(), 1);
    QVERIFY(choose(menu, Command::CloseTab));
    QCOMPARE(right()->tabCount(), 1);
    QVERIFY(right()->activeTab()->isLocked());  // the one that was left
}

void WindowTest::treeMenu()
{
    const QModelIndex sub = treeIndex(a_ + "/sub");
    QVERIFY(sub.isValid());
    tree()->expand(sub.parent());
    tree()->scrollTo(sub);
    QMenu* menu = rightClick(tree(), tree()->viewport(), tree()->visualRect(sub).center());
    QVERIFY(menu);
    // A plain folder: the tree's menu, nothing about unmounting.
    QList<int> expected;
    for (const menu::Entry& e : menu::contextEntries(menu::Context::Tree))
        if (e.command != Command::None)
            expected << int(e.command);
    QCOMPARE(commandsOf(menu), expected);
    QVERIFY(!commandsOf(menu).contains(int(Command::Trash)));
    // The click chose the folder, as a left click does: the active tab
    // went there, and "open in a new tab" opens a second one on it.
    QTRY_COMPARE(left()->activeTab()->location(), loc(a_ + "/sub"));
    QVERIFY(choose(menu, Command::NewTab));
    QCOMPARE(left()->tabCount(), 2);
    QTRY_COMPARE(left()->activeTab()->location(), loc(a_ + "/sub"));
}

void WindowTest::rightClickInTheOtherPane()
{
    // The press of a right click takes the focus, so the pane under the
    // pointer becomes the active one and its menu acts there: Copy
    // offers the other pane as the target.
    ListView* view = right()->activeTab()->view();
    const QPoint at = view->visualRect(view->model()->index(0, 0)).center();
    QTest::mouseClick(view->viewport(), Qt::RightButton, Qt::NoModifier, at);
    QTRY_VERIFY(right()->isActive());
    QMenu* menu = rightClick(view, view->viewport(), at);
    QVERIFY(menu);
    QCOMPARE(menu->actions().first()->text(), QStringLiteral("from-b.txt"));
    QVERIFY(choose(menu, Command::Copy));
    QTRY_VERIFY(promptEdit());
    QCOMPARE(promptEdit()->text(), loc(a_).displayPath());
    QTest::keyClick(promptEdit(), Qt::Key_Return);
    QTRY_VERIFY(QFile::exists(a_ + "/from-b.txt"));
}

void WindowTest::columnListFromTheKeyboard()
{
    using namespace columns;
    ListView* view = left()->activeTab()->view();
    window_->execute(Command::Columns);
    auto* bar = window_->findChild<CheckBar*>();
    QVERIFY(bar);
    auto* list = bar->findChild<QListWidget*>();
    QVERIFY(list);
    QCOMPARE(list->item(0)->text(), label(SizeColumn));
    QCOMPARE(list->item(list->count() - 1)->text(), QStringLiteral("Reset columns"));

    // Space hides the column under the cursor, in this pane only, and
    // the state file has it.
    QTest::keyClick(list, Qt::Key_Space);
    QVERIFY(view->isColumnHidden(SizeColumn));
    QVERIFY(!right()->activeTab()->view()->isColumnHidden(SizeColumn));
    QVERIFY(config_->columns(QStringLiteral("left")).hidden.contains(QStringLiteral("size")));
    QVERIFY(config_->columns(QStringLiteral("right")).order.isEmpty());

    // Shift+Down moves it one place right, and the cursor with it.
    QTest::keyClick(list, Qt::Key_Down, Qt::ShiftModifier);
    QCOMPARE(view->columnLayout().orderNames().mid(0, 3), QStringList({"name", "items", "size"}));
    QCOMPARE(list->currentRow(), 1);
    QCOMPARE(list->item(1)->text(), label(SizeColumn));
    QCOMPARE(config_->columns(QStringLiteral("left")).order.mid(0, 3), QStringList({"name", "items", "size"}));
    // Shift+Up at the top is a no-op, not a wrap.
    list->setCurrentRow(0);
    QTest::keyClick(list, Qt::Key_Up, Qt::ShiftModifier);
    QCOMPARE(view->columnLayout().orderNames().mid(0, 3), QStringList({"name", "items", "size"}));

    // A new tab in the pane takes the pane's columns.
    left()->execute(Command::NewTab);
    QVERIFY(left()->activeTab()->view()->isColumnHidden(SizeColumn));
    left()->execute(Command::CloseTab);

    // The last row puts everything back.
    list->setCurrentRow(list->count() - 1);
    QTest::keyClick(list, Qt::Key_Return);
    QVERIFY(!view->isColumnHidden(SizeColumn));
    QCOMPARE(view->columnLayout().orderNames().mid(0, 3), QStringList({"name", "size", "items"}));
    QVERIFY(config_->columns(QStringLiteral("left")).hidden.isEmpty());

    QTest::keyClick(list, Qt::Key_Escape);
    QTRY_VERIFY(!window_->findChild<CheckBar*>());
    QTRY_VERIFY(left()->activeTab()->view()->hasFocus());  // focus comes back to the list
}

void WindowTest::keysOfAnOlderConfig()
{
    // A config a 0.9 first run wrote follows the keys that moved within
    // the Ctrl layer (#85); a line the user changed is theirs and stays.
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("superfar.ini"));
    {
        QSettings old(path, QSettings::IniFormat);
        old.setValue(QStringLiteral("keys/ToggleTree"), QStringLiteral("Ctrl+F5"));
        old.setValue(QStringLiteral("keys/Preview"), QStringLiteral("Ctrl+F8;Ctrl+Q"));
        old.setValue(QStringLiteral("keys/ToggleSizes"), QStringLiteral("Ctrl+F3"));
        old.setValue(QStringLiteral("keys/Columns"), QStringLiteral("Ctrl+F6"));
        old.setValue(QStringLiteral("keys/LockTab"), QStringLiteral("Ctrl+Shift+L"));
        old.setValue(QStringLiteral("keys/ToggleThumbnails"), QStringLiteral("Ctrl+T;Ctrl+F4"));  // edited
    }
    Config config(path);
    config.writeDefaultKeys(keymap::defaults(), keymap::retiredDefaults());
    const auto keys = config.keyBindings();
    QCOMPARE(keys.value(QStringLiteral("ToggleTree")), QStringList({"Ctrl+F3"}));
    QCOMPARE(keys.value(QStringLiteral("Preview")), QStringList({"Ctrl+F4", "Ctrl+Q"}));
    QCOMPARE(keys.value(QStringLiteral("ToggleSizes")), QStringList({"Ctrl+F5"}));
    QCOMPARE(keys.value(QStringLiteral("Columns")), QStringList({"Ctrl+F8"}));
    QCOMPARE(keys.value(QStringLiteral("LockTab")), QStringList({"Ctrl+F10", "Ctrl+Shift+L"}));
    QCOMPARE(keys.value(QStringLiteral("ToggleThumbnails")), QStringList({"Ctrl+T", "Ctrl+F4"}));
}

void WindowTest::functionBarLayers()
{
    // What the bar reads with a modifier held is what the keys do.
    auto* bar = window_->findChild<FuncBar*>();
    QVERIFY(bar);
    const auto buttons = bar->findChildren<QToolButton*>();
    QCOMPARE(buttons.size(), 10);
    QWidget* focus = left()->activeTab()->view();
    auto row = [&] {
        QStringList out;
        for (const QToolButton* b : buttons)
            out << b->text();
        return out;
    };
    QCOMPARE(row().mid(0, 3), QStringList({"F1 Help", "F2 Rename", "F3 View"}));

    QTest::keyPress(focus, Qt::Key_Alt);
    QCOMPARE(row().value(0), QStringLiteral("F1 Go to"));
    QCOMPARE(row().value(1), QStringLiteral("F2 Properties"));
    QCOMPARE(row().value(5), QStringLiteral("F6 Bookmark"));
    QCOMPARE(row().value(2), QStringLiteral("F3 Terminal"));
    QVERIFY(!buttons[3]->isEnabled());  // Alt+F4 is the window manager's
    QTest::keyRelease(focus, Qt::Key_Alt);

    QTest::keyPress(focus, Qt::Key_Control);
    QCOMPARE(row().mid(0, 4), QStringList({"F1 Left", "F2 Right", "F3 Tree", "F4 Preview"}));  // the window
    QCOMPARE(row().mid(4, 6), QStringList({"F5 Sizes", "F6 Thumbs", "F7 Hidden", "F8 Columns", "F9 Syntax", "F10 Lock"}));  // the tab
    // The bar shares the room there is and never asks for more (#91):
    // its widest layer does not set the least the window may be.
    int labels = 0;
    for (const QToolButton* b : buttons)
        labels += b->fontMetrics().horizontalAdvance(b->text());
    QVERIFY(bar->minimumSizeHint().width() < labels);
    const QSize before = window_->size();
    window_->resize(window_->minimumSizeHint().width(), before.height());
    const int narrow = window_->width();
    QTest::keyRelease(focus, Qt::Key_Control);
    QTest::keyPress(focus, Qt::Key_Control);
    QCOMPARE(window_->width(), narrow);
    // Where the widest layer does not fit one row the bar takes two,
    // F1 to F5 over F6 to F10, and every label is whole (#108). The
    // window is given three quarters of what one row asks for.
    const int oneRow = bar->sizeHint().width();
    const int rowHeight = buttons[0]->sizeHint().height();
    const int tight = oneRow * 3 / 4;
    QVERIFY(window_->minimumSizeHint().width() <= tight);
    window_->resize(tight, before.height());
    QTRY_COMPARE(bar->height(), 2 * rowHeight);
    auto whole = [&] {
        for (int i = 0; i < buttons.size(); ++i)
            if (bar->shownLabel(i) != buttons[i]->text())
                return false;
        return true;
    };
    QVERIFY(whole());  // the Ctrl layer
    for (int i = 0; i < 5; ++i) {
        QCOMPARE(buttons[i]->y(), 0);
        QCOMPARE(buttons[i + 5]->y(), rowHeight);
        QCOMPARE(buttons[i + 5]->x(), buttons[i]->x());  // the keys in columns
    }
    // The height is the widest layer's, not the held one's: letting go
    // of the modifier does not move what is above the bar.
    QTest::keyRelease(focus, Qt::Key_Control);
    QTest::qWait(50);
    QCOMPARE(bar->height(), 2 * rowHeight);
    QVERIFY(whole());
    QTest::keyPress(focus, Qt::Key_Control);
    window_->resize(oneRow + 20, before.height());
    QTRY_COMPARE(bar->height(), rowHeight);
    QVERIFY(whole());
    window_->resize(before);
    QTRY_COMPARE(window_->size(), before);
    // Too narrow even for two rows, what does not fit is cut at the
    // end: the key and the start of the word stay (#104).
    // One row is the widest layer's and this bar shows the plain one,
    // so how narrow it must be for a cut depends on the font and on what
    // the other layers hold: narrower by steps until one is seen.
    {
        FuncBar narrow;
        narrow.show();
        const auto own = narrow.findChildren<QToolButton*>();
        bool cut = false;
        for (int width = oneRow * 2 / 5; !cut && width > oneRow / 6; width = width * 9 / 10) {
            narrow.resize(width, 2 * rowHeight);
            QCoreApplication::processEvents();
            for (int i = 0; i < own.size(); ++i) {
                const QString shown = narrow.shownLabel(i);
                QVERIFY2(shown.startsWith(QStringLiteral("F%1").arg(i + 1)), qPrintable(shown));
                QString head = shown;
                if (head.endsWith(QChar(0x2026))) {
                    head.chop(1);
                    cut = true;
                }
                QVERIFY2(own[i]->text().startsWith(head), qPrintable(shown));
            }
        }
        QVERIFY(cut);
    }
    QTest::keyRelease(focus, Qt::Key_Control);

    QTest::keyPress(focus, Qt::Key_Shift);
    QCOMPARE(row().value(2), QStringLiteral("F3 Open with"));
    QTest::keyRelease(focus, Qt::Key_Shift);
    QCOMPARE(row().value(1), QStringLiteral("F2 Rename"));

    // A click on the bar runs what it shows: F7 asks for a folder name.
    buttons[6]->click();
    QTRY_VERIFY(promptEdit());
    QTest::keyClick(promptEdit(), Qt::Key_Escape);
}

void WindowTest::propertiesGoDownAFolder()
{
    // Alt+F2 on a folder, one box changed, "the contents too" checked,
    // Apply: the job strip runs it and the tree below has the bit.
    auto mode = [&](const QString& path) {
        struct stat st {};
        return ::stat(QFile::encodeName(path).constData(), &st) == 0 ? quint32(st.st_mode & 07777) : ~0u;
    };
    write(a_ + "/sub/inner.txt", "i");
    write(a_ + "/sub/run.sh", "#!/bin/sh\n");
    QCOMPARE(::chmod(QFile::encodeName(a_ + "/sub").constData(), 0755), 0);
    QCOMPARE(::chmod(QFile::encodeName(a_ + "/sub/inner.txt").constData(), 0644), 0);
    QCOMPARE(::chmod(QFile::encodeName(a_ + "/sub/run.sh").constData(), 0755), 0);
    QCOMPARE(left()->activeTab()->currentName(), QByteArray("sub"));  // folders first

    QTest::keyClick(left()->activeTab()->view(), Qt::Key_F2, Qt::AltModifier);
    auto* editor = window_->findChild<AttributesEditor*>();
    QVERIFY(editor);
    QList<QCheckBox*> bits;
    QCheckBox* contents = nullptr;
    for (QCheckBox* box : editor->findChildren<QCheckBox*>()) {
        if (box->text().isEmpty())
            bits.append(box);
        else
            contents = box;
    }
    QCOMPARE(bits.size(), 9);
    QVERIFY(contents);
    // The boxes show the folder once its details have come in.
    QTRY_COMPARE(bits[6]->checkState(), Qt::Checked);
    QVERIFY(contents->isVisible());

    bits[6]->click();  // others lose read
    contents->click();
    editor->findChildren<QPushButton*>().value(0)->click();  // Apply
    QTRY_COMPARE(mode(a_ + "/sub"), 0751u);
    QTRY_COMPARE(mode(a_ + "/sub/inner.txt"), 0640u);
    QTRY_COMPARE(mode(a_ + "/sub/run.sh"), 0751u);  // execute stays where it was
    QCOMPARE(mode(a_ + "/one.txt") & 0004u, 0004u);  // not below the folder

    // The panel reads the items again when the job ends, and Esc closes it.
    QTRY_COMPARE(bits[6]->checkState(), Qt::Unchecked);
    QTest::keyClick(editor, Qt::Key_Escape);
    QTRY_VERIFY(left()->activeTab()->view()->hasFocus());
}

void WindowTest::promptOutlivesItsTab()
{
    // F7 in a second tab, the tab closed while the prompt is open, then
    // Enter: nothing is made anywhere and nothing dangles (#50).
    left()->execute(Command::NewTab);
    QCOMPARE(left()->tabCount(), 2);
    QTRY_COMPARE(left()->activeTab()->entryNames().size(), 3);
    window_->execute(Command::Mkdir);
    QTRY_VERIFY(promptEdit());
    left()->execute(Command::CloseTab);
    QCOMPARE(left()->tabCount(), 1);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);  // the tab is really gone
    promptEdit()->setText(QStringLiteral("orphan"));
    QTest::keyClick(promptEdit(), Qt::Key_Return);
    QTest::qWait(200);
    QVERIFY(!QDir(a_ + "/orphan").exists());

    // A delete confirmed after its tab closed still deletes what was
    // asked about: the job has the items, it does not need the tab.
    left()->execute(Command::NewTab);
    QTRY_COMPARE(left()->activeTab()->entryNames().size(), 3);
    ListView* view = left()->activeTab()->view();
    view->setCurrentIndex(view->model()->index(1, 0));  // one.txt
    QCOMPARE(left()->activeTab()->currentName(), QByteArray("one.txt"));
    window_->execute(Command::DeletePermanent);
    QTRY_VERIFY(window_->findChild<PromptBar*>());
    PromptBar* bar = window_->findChild<PromptBar*>();
    left()->execute(Command::CloseTab);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    Q_EMIT bar->accepted(QString());
    QTRY_VERIFY(!QFile::exists(a_ + "/one.txt"));
    QVERIFY(QFile::exists(a_ + "/two.txt"));
}

void WindowTest::deleteSelection()
{
    window_->execute(Command::DeletePermanent);
    QTRY_VERIFY(window_->findChild<PromptBar*>());
    Q_EMIT window_->findChild<PromptBar*>()->accepted(QString());
}

void WindowTest::cursorStaysWhereItsItemWas()
{
    // Deleting the item under the cursor leaves the cursor on the next
    // one, not on the first row (#54).
    for (int i = 0; i < 8; ++i)
        write(a_ + QStringLiteral("/f%1.txt").arg(i), "x");
    Tab* tab = left()->activeTab();
    QTRY_COMPARE(tab->entryNames().size(), 11);  // sub, f0..f7, one, two
    ListView* view = tab->view();
    auto putCursorOn = [&](const QByteArray& name) {
        for (int row = 0; row < view->model()->rowCount(); ++row) {
            view->setCurrentIndex(view->model()->index(row, 0));
            if (tab->currentName() == name)
                return;
        }
        QFAIL("no such row");
    };
    putCursorOn("f3.txt");
    deleteSelection();
    QTRY_VERIFY(!QFile::exists(a_ + "/f3.txt"));
    QTRY_COMPARE(tab->entryNames().size(), 10);
    QCOMPARE(tab->currentName(), QByteArray("f4.txt"));

    // A marked block with the cursor inside it: the first item after
    // the block.
    putCursorOn("f4.txt");
    QTest::keyClick(view, Qt::Key_Insert);
    QTest::keyClick(view, Qt::Key_Insert);
    QTest::keyClick(view, Qt::Key_Insert);  // f4, f5, f6 marked, cursor on f7
    putCursorOn("f5.txt");
    QCOMPARE(tab->markedCount(), 3);
    deleteSelection();
    QTRY_COMPARE(tab->entryNames().size(), 7);
    QCOMPARE(tab->currentName(), QByteArray("f7.txt"));

    // The last row: the one before it.
    putCursorOn("two.txt");
    deleteSelection();
    QTRY_COMPARE(tab->entryNames().size(), 6);
    QCOMPARE(tab->currentName(), QByteArray("one.txt"));

    // An item removed by something else: the same row, not the top.
    putCursorOn("f1.txt");
    QVERIFY(QFile::remove(a_ + "/f1.txt"));
    QTRY_COMPARE(tab->entryNames().size(), 5);
    QCOMPARE(tab->currentName(), QByteArray("f2.txt"));
}

void WindowTest::openWith()
{
    Tab* tab = left()->activeTab();
    ListView* view = tab->view();
    view->setCurrentIndex(view->model()->index(1, 0));
    QCOMPARE(tab->currentName(), QByteArray("one.txt"));
    auto bar = [&]() -> OpenWithBar* {
        window_->execute(Command::OpenWith);
        OpenWithBar* found = nullptr;
        [&] {
            QTRY_VERIFY(window_->findChild<OpenWithBar*>());
            found = window_->findChild<OpenWithBar*>();
            QTRY_VERIFY(found->findChild<QLineEdit*>()->hasFocus());
        }();
        return found;
    };
    // Typing narrows the list to the one app, Enter opens with it (#57).
    OpenWithBar* b = bar();
    QVERIFY(b);
    auto* list = b->findChild<QListWidget*>();
    QVERIFY(list->count() >= 1);
    QTest::keyClicks(b->findChild<QLineEdit*>(), QStringLiteral("zzq"));
    QCOMPARE(list->count(), 1);
    QVERIFY(list->item(0)->text().startsWith(QStringLiteral("Zzq Stub View")));
    QTest::keyClick(b->findChild<QLineEdit*>(), Qt::Key_Return);
    QTRY_VERIFY(viewerCall().contains(QStringLiteral("END")));
    QCOMPARE(viewerCall(), QStringList({a_ + "/one.txt", "END"}));
    QFile::remove(g_env + "/viewer-call");
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QTRY_VERIFY(!window_->findChild<OpenWithBar*>());
    QTRY_VERIFY(view->hasFocus());

    // Marked items all open, and text that names no app is a command
    // run on them.
    QTest::keyClick(view, Qt::Key_Insert);
    QTest::keyClick(view, Qt::Key_Insert);
    QCOMPARE(tab->markedCount(), 2);
    b = bar();
    QVERIFY(b);
    bool titled = false;
    for (const QLabel* label : b->findChildren<QLabel*>())
        titled = titled || label->text() == QLatin1String("Open 2 items with");
    QVERIFY(titled);
    QTest::keyClicks(b->findChild<QLineEdit*>(), QStringLiteral("zzqview --typed"));
    QCOMPARE(b->findChild<QListWidget*>()->count(), 0);
    QTest::keyClick(b->findChild<QLineEdit*>(), Qt::Key_Return);
    QTRY_VERIFY(viewerCall().contains(QStringLiteral("END")));
    QCOMPARE(viewerCall(), QStringList({"--typed", a_ + "/one.txt", a_ + "/two.txt", "END"}));
    QFile::remove(g_env + "/viewer-call");
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QCOMPARE(tab->markedCount(), 2);  // opening spends nothing

    // A folder gets the bar too; Esc closes it.
    tab->clearMarks();
    view->setCurrentIndex(view->model()->index(0, 0));
    QVERIFY(tab->cursorIsDir());
    b = bar();
    QVERIFY(b);
    QTest::keyClick(b->findChild<QLineEdit*>(), Qt::Key_Escape);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QTRY_VERIFY(!window_->findChild<OpenWithBar*>());
}

void WindowTest::undoAndRedo()
{
    ListView* view = left()->activeTab()->view();
    view->setCurrentIndex(view->model()->index(1, 0));
    QCOMPARE(left()->activeTab()->currentName(), QByteArray("one.txt"));
    QTest::keyClick(view, Qt::Key_Z, Qt::ControlModifier);
    QTRY_VERIFY(shows(left(), QStringLiteral("Nothing to undo")));

    // F5 and Enter copy it across; Ctrl+Z takes the copy back (to the
    // trash), Ctrl+Shift+Z puts it there again.
    QTest::keyClick(view, Qt::Key_F5);
    QTRY_VERIFY(promptEdit());
    QTest::keyClick(promptEdit(), Qt::Key_Return);
    QTRY_VERIFY(QFile::exists(b_ + "/one.txt"));
    settle();
    QTest::keyClick(view, Qt::Key_Z, Qt::ControlModifier);
    QTRY_VERIFY(!QFile::exists(b_ + "/one.txt"));
    QTRY_VERIFY(shows(left(), QStringLiteral("Undid: copy of one.txt")));
    QVERIFY(QFile::exists(a_ + "/one.txt"));
    settle();
    QTest::keyClick(view, Qt::Key_Z, Qt::ControlModifier | Qt::ShiftModifier);
    QTRY_VERIFY(QFile::exists(b_ + "/one.txt"));
    QTRY_VERIFY(shows(left(), QStringLiteral("Redid: copy of one.txt")));

    // F8 and Enter trash it; Ctrl+Z brings it back from the trash.
    settle();
    QTRY_COMPARE(left()->activeTab()->currentName(), QByteArray("one.txt"));
    QTest::keyClick(view, Qt::Key_F8);
    QTRY_VERIFY(window_->findChild<PromptBar*>());
    QVERIFY(shows(window_.get(), QStringLiteral("Move one.txt to the trash?")));
    QTest::keyClick(QApplication::focusWidget(), Qt::Key_Return);
    QTRY_VERIFY(!QFile::exists(a_ + "/one.txt"));
    settle();
    QTest::keyClick(view, Qt::Key_Z, Qt::ControlModifier);
    QTRY_VERIFY(QFile::exists(a_ + "/one.txt"));
    QTRY_VERIFY(shows(left(), QStringLiteral("Undid: trash of one.txt")));
    QTRY_VERIFY(left()->activeTab()->entryNames().contains(QStringLiteral("one.txt")));

    // F7 makes a folder, F2 would rename: both are on the stack too.
    // The last operation goes first.
    window_->execute(Command::Mkdir);
    QTRY_VERIFY(promptEdit());
    promptEdit()->setText(QStringLiteral("made"));
    QTest::keyClick(promptEdit(), Qt::Key_Return);
    QTRY_VERIFY(left()->activeTab()->entryNames().contains(QStringLiteral("made")));  // made, and noted
    window_->execute(Command::Undo);
    QTRY_VERIFY(!QDir(a_ + "/made").exists());
    QTRY_VERIFY(shows(left(), QStringLiteral("Undid: new folder made")));
    // The menu has both, with their keys.
    bool undo = false, redo = false;
    for (const QAction* a : window_->findChildren<QAction*>()) {
        undo = undo || a->text().startsWith(QStringLiteral("&Undo"));
        redo = redo || a->text().startsWith(QStringLiteral("Redo"));
    }
    QVERIFY(undo && redo);
}

void WindowTest::warningsSayWhatCannotBeUndone()
{
    // Shift+F8 says so before it deletes.
    ListView* view = left()->activeTab()->view();
    view->setCurrentIndex(view->model()->index(1, 0));
    window_->execute(Command::DeletePermanent);
    QTRY_VERIFY(window_->findChild<PromptBar*>());
    QVERIFY(shows(window_.get(), QStringLiteral("Delete one.txt permanently? This cannot be undone.")));
    QTest::keyClick(QApplication::focusWidget(), Qt::Key_Escape);
    QVERIFY(QFile::exists(a_ + "/one.txt"));

    // So does the choice offered when the trash refuses an item, and
    // the conflict question where what is replaced cannot be kept.
    core::Failure failure;
    failure.offerDelete = true;
    ErrorBar error(QStringLiteral("trash"), failure);
    bool said = false;
    for (const QPushButton* b : error.findChildren<QPushButton*>())
        said = said || b->text() == QLatin1String("Delete &permanently (cannot be undone)");
    QVERIFY(said);
    core::Conflict conflict;
    ConflictBar plain(conflict);
    conflict.cannotUndo = true;
    ConflictBar warned(conflict);
    plain.show();
    warned.show();
    QVERIFY(!shows(&plain, QStringLiteral("cannot be undone")));
    QVERIFY(shows(&warned, QStringLiteral("overwriting cannot be undone")));
}

void WindowTest::queueBehindARunningJob()
{
    Tab* tab = left()->activeTab();
    ListView* view = tab->view();
    auto startCopy = [&](int row) {
        view->setCurrentIndex(view->model()->index(row, 0));
        window_->execute(Command::Copy);
        QTRY_VERIFY(openPrompt());
    };
    // Nothing runs: the copy prompt has its one button.
    write(b_ + "/two.txt", "there already");
    startCopy(2);
    QCOMPARE(tab->currentName(), QByteArray("two.txt"));
    QVERIFY(!buttonOf<QPushButton>(openPrompt(), QStringLiteral("&Queue")));
    // The copy asks about two.txt and waits for an answer: a running job.
    QTest::keyClick(openPrompt()->findChild<QLineEdit*>(), Qt::Key_Return);
    QTRY_VERIFY(window_->findChild<ConflictBar*>());

    // Now the prompt asks which it is to be: Queue or Run now. Queued,
    // the job gets a row below the running one that says what it will
    // do, with Start now, Unattended and Remove, and waits.
    startCopy(1);
    QVERIFY(buttonOf<QPushButton>(openPrompt(), QStringLiteral("&Queue")));
    QVERIFY(buttonOf<QPushButton>(openPrompt(), QStringLiteral("Run &now")));
    QVERIFY(!buttonOf<QPushButton>(openPrompt(), QStringLiteral("Copy")));
    buttonOf<QPushButton>(openPrompt(), QStringLiteral("&Queue"))->click();
    QTRY_VERIFY(queuedRow());
    JobRow* row = queuedRow();
    QVERIFY(shows(row, QStringLiteral("Queued: one.txt from %1 to %2").arg(a_, b_)));
    for (const char* text : {"Start now", "Unattended", "Remove"})
        QVERIFY2(buttonOf<QToolButton>(row, QString::fromLatin1(text))->isVisible(), text);
    QVERIFY(!buttonOf<QToolButton>(row, QStringLiteral("Pause"))->isVisible());
    QTest::qWait(100);
    QVERIFY(!QFile::exists(b_ + "/one.txt"));

    // Remove takes it out of the queue: it never runs.
    buttonOf<QToolButton>(row, QStringLiteral("Remove"))->click();
    QTRY_VERIFY(!queuedRow());
    QVERIFY(!QFile::exists(b_ + "/one.txt"));

    // Enter queues from the keyboard; Unattended can be set ahead.
    // When the job before it ends, it runs.
    startCopy(1);
    QTest::keyClick(openPrompt()->findChild<QLineEdit*>(), Qt::Key_Return);
    QTRY_VERIFY(queuedRow());
    row = queuedRow();
    buttonOf<QToolButton>(row, QStringLiteral("Unattended"))->click();
    QVERIFY(row->job()->unattended());
    // Quitting now would drop both: the window asks first.
    window_->close();
    QVERIFY(window_->isVisible());
    QTRY_VERIFY(openPrompt());
    QVERIFY(shows(openPrompt(), QStringLiteral("2 jobs are running or queued. Abort and quit?")));
    QTest::keyClick(QApplication::focusWidget(), Qt::Key_Escape);
    QVERIFY(window_->isVisible());
    QVERIFY(!QFile::exists(b_ + "/one.txt"));
    buttonOf<QPushButton>(window_->findChild<ConflictBar*>(), QStringLiteral("&Skip"))->click();
    QTRY_VERIFY(QFile::exists(b_ + "/one.txt"));
    // The first job's log (two.txt was skipped) is up; Esc closes it.
    QTRY_VERIFY(window_->findChild<LogBar*>());
    QTest::keyClick(QApplication::focusWidget(), Qt::Key_Escape);
    settle();

    // Start now: the queued job runs beside the one it waited for.
    QFile::remove(b_ + "/one.txt");
    startCopy(2);
    QVERIFY(!buttonOf<QPushButton>(openPrompt(), QStringLiteral("&Queue")));  // the queue is empty again
    QTest::keyClick(openPrompt()->findChild<QLineEdit*>(), Qt::Key_Return);
    QTRY_VERIFY(window_->findChild<ConflictBar*>() && window_->findChild<ConflictBar*>()->isVisible());
    startCopy(1);
    buttonOf<QPushButton>(openPrompt(), QStringLiteral("&Queue"))->click();
    QTRY_VERIFY(queuedRow());
    // Shift+Enter is Run now: that job starts beside the first, and
    // its row goes above the one that waits, not under it.
    startCopy(0);
    QCOMPARE(tab->currentName(), QByteArray("sub"));
    QTest::keyClick(openPrompt()->findChild<QLineEdit*>(), Qt::Key_Return, Qt::ShiftModifier);
    QTRY_VERIFY(QDir(b_ + "/sub").exists());
    QVERIFY(queuedRow());
    QVERIFY(!QFile::exists(b_ + "/one.txt"));
    {
        const QList<JobRow*> rows = window_->findChildren<JobRow*>();
        int lowest = 0;
        for (const JobRow* r : rows)
            if (r->isVisible())
                lowest = std::max(lowest, r->mapTo(window_.get(), QPoint(0, 0)).y());
        QCOMPARE(queuedRow()->mapTo(window_.get(), QPoint(0, 0)).y(), lowest);
    }
    buttonOf<QToolButton>(queuedRow(), QStringLiteral("Start now"))->click();
    QTRY_VERIFY(QFile::exists(b_ + "/one.txt"));
    QVERIFY(window_->findChild<ConflictBar*>()->isVisible());  // the first still waits

    // The trash prompt offers it too; confirmed, the window closes
    // with jobs still there.
    window_->execute(Command::Trash);
    QTRY_VERIFY(openPrompt());
    QVERIFY(buttonOf<QPushButton>(openPrompt(), QStringLiteral("&Queue")));
    QTest::keyClick(QApplication::focusWidget(), Qt::Key_Escape);
    window_->close();
    QTRY_VERIFY(openPrompt());
    QTest::keyClick(QApplication::focusWidget(), Qt::Key_Return);
    QTRY_VERIFY(!window_->isVisible());
}

void WindowTest::extractAsksLikeACopy()
{
    // F5 inside an archive, onto a folder that has both members already
    // (#116): the conflict bar of a copy, naming the member by its
    // place in the archive. Unattended from there on, the answer
    // covers the first, the second is skipped without a question and
    // the list of what was left out is up when the job ends.
    if (QProcess::execute(QStringLiteral("bsdtar"), {QStringLiteral("-cf"), a_ + "/t.tar", QStringLiteral("-C"), a_,
                                                     QStringLiteral("one.txt"), QStringLiteral("two.txt")}) != 0)
        QSKIP("needs bsdtar");
    write(b_ + "/one.txt", "old one");
    write(b_ + "/two.txt", "old two");
    const auto read = [](const QString& path) {
        QFile f(path);
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    };
    Tab* tab = left()->activeTab();
    tab->navigate(loc(a_ + "/t.tar"));
    QTRY_VERIFY(tab->isArchive());
    QTRY_COMPARE(tab->entryNames().size(), 2);
    window_->execute(Command::MarkAll);
    window_->execute(Command::Copy);
    QTRY_VERIFY(openPrompt());
    QTest::keyClick(openPrompt()->findChild<QLineEdit*>(), Qt::Key_Return);
    QTRY_VERIFY(window_->findChild<ConflictBar*>());
    auto* conflict = window_->findChild<ConflictBar*>();
    QVERIFY(shows(conflict, QStringLiteral("one.txt")));
    QCOMPARE(read(b_ + "/one.txt"), QByteArray("old one"));  // nothing replaced before the answer
    JobRow* row = window_->findChild<JobRow*>();
    QVERIFY(row && row->job()->kind() == core::JobKind::Extract);
    buttonOf<QToolButton>(row, QStringLiteral("Unattended"))->click();
    QVERIFY(row->job()->unattended());
    buttonOf<QPushButton>(conflict, QStringLiteral("&Overwrite"))->click();
    QTRY_VERIFY(window_->findChild<LogBar*>());
    QCOMPARE(read(b_ + "/one.txt"), QByteArray("1"));
    QCOMPARE(read(b_ + "/two.txt"), QByteArray("old two"));
    QVERIFY(QDir(b_).entryList({QStringLiteral(".superfar-extract-*")}, QDir::AllEntries | QDir::Hidden).isEmpty());
    QTest::keyClick(QApplication::focusWidget(), Qt::Key_Escape);
    settle();
    // Undo puts the replaced file back.
    window_->execute(Command::Undo);
    QTRY_COMPARE(read(b_ + "/one.txt"), QByteArray("old one"));
    settle();
}

void WindowTest::extractWholeArchives()
{
    // Shift+F6 (#127): every marked archive into the other pane, one
    // job each; on anything else it says so and asks nothing.
    const auto pack = [&](const QString& archive, const QString& name) {
        return QProcess::execute(QStringLiteral("bsdtar"), {QStringLiteral("-cf"), archive, QStringLiteral("-C"), a_, name}) == 0;
    };
    if (!pack(a_ + "/x.tar", QStringLiteral("one.txt")))
        QSKIP("needs bsdtar");
    QVERIFY(pack(a_ + "/y.tar", QStringLiteral("two.txt")));
    Tab* tab = left()->activeTab();
    QTRY_COMPARE(tab->entryNames().size(), 5);
    const auto press = [&] { QTest::keyClick(tab->view(), Qt::Key_F6, Qt::ShiftModifier); };
    press();  // the cursor is on sub/
    QVERIFY(!openPrompt());
    QVERIFY(shows(left(), QStringLiteral("Only local archives")));

    tab->markGlob(QStringLiteral("*.tar"), true);
    press();
    QTRY_VERIFY(openPrompt());
    QCOMPARE(promptEdit()->text(), b_);
    QTest::keyClick(promptEdit(), Qt::Key_Return);
    QTRY_VERIFY(QFile::exists(b_ + "/one.txt") && QFile::exists(b_ + "/two.txt"));
    settle();
    QCOMPARE(tab->markedCount(), 0);
    // One job each, so one undo each, the last first.
    window_->execute(Command::Undo);
    QTRY_VERIFY(!QFile::exists(b_ + "/two.txt"));
    settle();
    QVERIFY(QFile::exists(b_ + "/one.txt"));
}

void WindowTest::answersAfterTheirAskerIsGone()
{
    // Callbacks that held a raw pointer to a tab, a preview or a panel
    // (#158). What the old code did here is for the sanitizer to see.
    Tab* first = left()->activeTab();
    window_->execute(Command::NewTab);
    QTRY_VERIFY(left()->activeTab() != first);
    QPointer<Tab> second = left()->activeTab();
    window_->execute(Command::EditPath);
    QTRY_VERIFY(promptEdit());
    window_->execute(Command::CloseTab);  // as the mouse can, with the prompt still open
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QTRY_VERIFY(!second);
    promptEdit()->setText(b_);
    QTest::keyClick(promptEdit(), Qt::Key_Return);
    QTRY_VERIFY(!promptEdit());
    QCOMPARE(first->location(), loc(a_));  // it was for the tab that is gone

    // The details of a file are asked for and cannot be called off: the
    // preview and the properties panel go before the answer comes.
    first->view()->setCurrentIndex(first->view()->model()->index(static_cast<int>(first->entryNames().indexOf("one.txt")), 0));
    window_->execute(Command::Preview);
    window_->execute(Command::Properties);
    window_.reset();
    QTest::qWait(200);
}

void WindowTest::treeRowsGoUnderTheCursor()
{
    // The row under the tree's cursor is removed and Qt moves the cursor
    // to its neighbour: that navigated the tab, or mounted a volume
    // (#157). Only the user chooses.
    const auto root = [](const QString& key, const core::Location& location) {
        TreeModel::Root r;
        r.key = key;
        r.name = key;
        r.location = location;
        if (!location.isValid())
            r.placeId = QStringLiteral("volume");
        return r;
    };
    const TreeModel::Root all = root(QStringLiteral("all"), loc(QFileInfo(a_).path()));
    const TreeModel::Root a = root(QStringLiteral("a"), loc(a_));
    const TreeModel::Root b = root(QStringLiteral("b"), loc(b_));
    const TreeModel::Root volume = root(QStringLiteral("v"), {});
    Tree tree;
    auto* model = qobject_cast<TreeModel*>(tree.model());
    tree.resize(300, 400);
    tree.show();
    tree.setRoots({all, a, b, volume});
    tree.reveal(loc(a_));
    QTRY_COMPARE(tree.currentIndex().row(), 1);
    QSignalSpy folders(&tree, &Tree::folderChosen);
    QSignalSpy places(&tree, &Tree::placeChosen);
    tree.setRoots({all, b, volume});  // the bookmark is removed: Qt is on b now
    QTest::qWait(50);
    QCOMPARE(folders.count(), 0);
    // Back where the tab is, which is under the first root now.
    QTRY_COMPARE(model->locationAt(tree.currentIndex()), loc(a_));
    QVERIFY(tree.currentIndex().parent().isValid());
    tree.reveal(loc(b_));
    QTRY_COMPARE(tree.currentIndex().row(), 1);
    QVERIFY(!tree.currentIndex().parent().isValid());
    tree.setRoots({volume});  // the neighbour is an unmounted volume
    QTest::qWait(50);
    QCOMPARE(places.count(), 0);
    QCOMPARE(folders.count(), 0);

    // A folder chosen under the first root that is a root itself: the
    // cursor stays where the choice was made.
    tree.setRoots({all, a});
    const QModelIndex top = model->index(0, 0);
    model->load(top);
    QTRY_VERIFY(model->childNamed(top, QFile::encodeName(QFileInfo(a_).fileName())).isValid());
    const QModelIndex chosen = model->childNamed(top, QFile::encodeName(QFileInfo(a_).fileName()));
    tree.expand(top);
    tree.setCurrentIndex(chosen);  // as a click or an arrow does
    QCOMPARE(folders.count(), 1);
    tree.reveal(loc(a_));  // the tab went there, the window says so
    QTest::qWait(50);
    QCOMPARE(tree.currentIndex(), chosen);
}

void WindowTest::treeNodeGoesWhileListed()
{
    // A root or a folder that leaves the tree while it is being listed:
    // the listing used to report into the freed node (#156). What this
    // shows is for the sanitizer build to see.
    for (int i = 0; i < 40; ++i)
        QVERIFY(QDir().mkpath(a_ + QStringLiteral("/sub/d%1/deeper").arg(i)));
    for (int round = 0; round < 20; ++round) {
        TreeModel model;
        TreeModel::Root root;
        root.key = QStringLiteral("r");
        root.name = QStringLiteral("r");
        root.location = core::Location::fromPath(QFile::encodeName(a_ + "/sub"));
        model.setRoots({root});
        const QModelIndex top = model.index(0, 0);
        QSignalSpy loaded(&model, &TreeModel::loaded);
        if (round % 2 == 0) {
            // The root itself goes mid-listing.
            model.load(top);
            model.setRoots({});
        } else {
            // A folder is listed, deleted, and its parent refreshed.
            model.load(top);
            QVERIFY(loaded.wait(2000));
            const QModelIndex child = model.index(round % 40, 0, top);
            QVERIFY(child.isValid());
            const QString path = QFile::decodeName(model.locationAt(child).path());
            QVERIFY(QDir(path).removeRecursively());
            model.load(child);
            model.refresh(top);
        }
        QTest::qWait(30);
        QCOMPARE(model.rowCount(), round % 2 == 0 ? 0 : 1);
        if (round % 2)
            QVERIFY(QDir().mkpath(a_ + QStringLiteral("/sub/d%1/deeper").arg(round % 40)));
    }
}

void WindowTest::promptFromTheMenuKeepsTheKeys()
{
    // F9, New folder: the menu, as it hid, gave the keys to the list
    // after the prompt had opened, and the name went to the filter (#150).
    window_->execute(Command::Menu);
    QMenu* menu = nullptr;
    QAction* action = nullptr;
    for (QMenu* m : window_->menuBar()->findChildren<QMenu*>())
        for (QAction* a : m->actions())
            if (a->text().remove(QLatin1Char('&')).startsWith(QStringLiteral("New folder"))) {
                menu = m;
                action = a;
            }
    QVERIFY(menu && action);
    if (!menu->isVisible()) {
        for (QMenu* m : window_->menuBar()->findChildren<QMenu*>())
            m->hide();
        menu->popup(window_->mapToGlobal(QPoint(10, 10)));
    }
    QTRY_VERIFY(menu->isVisible());
    menu->setActiveAction(action);
    QTest::keyClick(menu, Qt::Key_Return);
    QTRY_VERIFY(promptEdit());
    QTRY_VERIFY(!window_->menuBar()->isVisible());
    QTest::qWait(50);
    QCOMPARE(window_->focusWidget(), promptEdit());
    window_->activateWindow();  // offscreen leaves the closed menu as the active window
    QTRY_VERIFY(promptEdit()->hasFocus());
    QTest::keyClicks(QApplication::focusWidget(), QStringLiteral("via menu"));
    QCOMPARE(promptEdit()->text(), QStringLiteral("via menu"));
    QTest::keyClick(promptEdit(), Qt::Key_Return);
    QTRY_VERIFY(QDir(a_ + "/via menu").exists());
    // Esc out of the menu still lands in the list.
    window_->execute(Command::Menu);
    QMenu* open = nullptr;
    for (QMenu* m : window_->menuBar()->findChildren<QMenu*>())
        if (m->isVisible())
            open = m;
    QVERIFY(open);
    QTest::keyClick(open, Qt::Key_Escape);
    QTRY_VERIFY(!window_->menuBar()->isVisible());
    QTRY_COMPARE(window_->focusWidget(), left()->activeTab()->view());
    window_->activateWindow();
    QTRY_VERIFY(left()->activeTab()->view()->hasFocus());
}

void WindowTest::aQuestionWaitsItsTurn()
{
    // A job's question that arrives while a prompt is typed in took the
    // keys: the next Space answered it (#149). It waits now, and has
    // them when the prompt is done.
    write(b_ + "/one.txt", "old one");
    write(b_ + "/two.txt", "old two");
    Tab* tab = left()->activeTab();
    window_->execute(Command::MarkAll);
    window_->execute(Command::Copy);
    QTRY_VERIFY(openPrompt());
    QTest::keyClick(promptEdit(), Qt::Key_Return);
    QTRY_VERIFY(window_->findChild<ConflictBar*>());
    auto* first = window_->findChild<ConflictBar*>();
    QVERIFY(first->isAncestorOf(QApplication::focusWidget()));  // from the list it takes them
    QCOMPARE(qobject_cast<QPushButton*>(QApplication::focusWidget())->text(), QStringLiteral("&Overwrite"));

    window_->execute(Command::Mkdir);
    QTRY_VERIFY(promptEdit());
    QTRY_VERIFY(promptEdit()->hasFocus());
    QTest::keyClicks(promptEdit(), QStringLiteral("my"));
    // The first question is answered with the mouse; the second arrives.
    buttonOf<QPushButton>(first, QStringLiteral("&Skip"))->click();
    const auto second = [&]() -> ConflictBar* {
        for (ConflictBar* bar : window_->findChildren<ConflictBar*>())
            if (bar != first && bar->isVisible())
                return bar;
        return nullptr;
    };
    QTRY_VERIFY(second());
    QTest::qWait(50);  // time for it to take the keys, if it would
    QVERIFY(promptEdit()->hasFocus());
    QTest::keyClicks(QApplication::focusWidget(), QStringLiteral(" folder"));
    QCOMPARE(promptEdit()->text(), QStringLiteral("my folder"));
    QCOMPARE(read(b_ + "/two.txt"), QByteArray("old two"));
    // The prompt is done: now it is the question's turn.
    QTest::keyClick(promptEdit(), Qt::Key_Return);
    QTRY_VERIFY(QDir(a_ + "/my folder").exists());
    QTRY_VERIFY(second() && second()->isAncestorOf(QApplication::focusWidget()));
    QTest::keyClick(QApplication::focusWidget(), Qt::Key_Escape);  // skip
    QTRY_VERIFY(window_->findChildren<core::Job*>().isEmpty());
    QCOMPARE(read(b_ + "/two.txt"), QByteArray("old two"));
    if (auto* log = window_->findChild<LogBar*>())
        QTest::keyClick(log, Qt::Key_Escape);
    QTRY_VERIFY(tab->view()->hasFocus());

    // The answer under Enter is never the one that loses something.
    core::Conflict c;
    c.name = QStringLiteral("x");
    c.targetPath = QStringLiteral("/somewhere/x");
    QCOMPARE(qobject_cast<QPushButton*>(ConflictBar(c).focusProxy())->text(), QStringLiteral("&Overwrite"));
    c.cannotUndo = true;
    QCOMPARE(qobject_cast<QPushButton*>(ConflictBar(c).focusProxy())->text(), QStringLiteral("&Skip"));
    core::Failure f;
    QCOMPARE(qobject_cast<QPushButton*>(ErrorBar(QStringLiteral("trash"), f).focusProxy())->text(), QStringLiteral("&Retry"));
    f.offerDelete = true;
    QCOMPARE(qobject_cast<QPushButton*>(ErrorBar(QStringLiteral("trash"), f).focusProxy())->text(), QStringLiteral("&Skip"));
}

void WindowTest::focusComesBackToTheList()
{
    // A question that came while another program was in front: once it
    // is answered the keys are in the active list, not somewhere along
    // the focus chain (#149).
    write(b_ + "/one.txt", "old one");
    Tab* tab = left()->activeTab();
    tab->view()->setCurrentIndex(tab->view()->model()->index(static_cast<int>(tab->entryNames().indexOf("one.txt")), 0));
    QWidget elsewhere;
    elsewhere.show();
    elsewhere.activateWindow();
    QTRY_VERIFY(!window_->isActiveWindow());
    QCOMPARE(QApplication::focusWidget(), nullptr);
    Q_EMIT left()->runJobs({new core::TransferJob({core::Location::fromPath(QFile::encodeName(a_ + "/one.txt"))},
                                                  core::Location::fromPath(QFile::encodeName(b_)), false)});
    QTRY_VERIFY(window_->findChild<ConflictBar*>());
    buttonOf<QPushButton>(window_->findChild<ConflictBar*>(), QStringLiteral("&Skip"))->click();
    QTRY_VERIFY(window_->findChildren<core::Job*>().isEmpty());
    if (auto* log = window_->findChild<LogBar*>())
        buttonOf<QPushButton>(log, QStringLiteral("&Close"))->click();
    QTest::qWait(50);
    elsewhere.hide();
    window_->activateWindow();
    QTRY_VERIFY(window_->isActiveWindow());
    QTRY_COMPARE(QApplication::focusWidget(), tab->view());
}

void WindowTest::packPanelEnterPacksOnce()
{
    // Enter in the name field reached the panel twice: two jobs writing
    // one archive (#146).
    window_->execute(Command::Pack);
    auto* panel = left()->findChild<PackPanel*>();
    QVERIFY(panel && panel->isVisible());
    QSignalSpy accepted(panel, &PackPanel::accepted);
    QVERIFY(qobject_cast<QLineEdit*>(QApplication::focusWidget()));
    QTest::keyClick(QApplication::focusWidget(), Qt::Key_Return);
    QCOMPARE(accepted.count(), 1);
    QTRY_VERIFY(window_->findChildren<core::Job*>().isEmpty());
    QTRY_VERIFY(!panel->isVisible());
    const QStringList made = QDir(b_).entryList({QStringLiteral("*.zip"), QStringLiteral("*.tar.*"), QStringLiteral("*.7z")});
    QCOMPARE(made.size(), 1);
    QVERIFY(QFile::remove(b_ + '/' + made.first()));
    // From a combo box as well.
    window_->execute(Command::Pack);
    QVERIFY(panel->isVisible());
    accepted.clear();
    auto* combo = panel->findChild<QComboBox*>();
    combo->setFocus();
    QTest::keyClick(combo, Qt::Key_Return);
    QCOMPARE(accepted.count(), 1);
    QTRY_VERIFY(window_->findChildren<core::Job*>().isEmpty());
}

void WindowTest::findResultsPack()
{
    // What a Find tab lists is acted on where it is: packed by its path
    // below the root, not as a name in the root (#153).
    write(a_ + "/sub/deep.txt", "deep");
    write(a_ + "/deep.txt", "the root's own, and longer");
    Tab* found = left()->newSearchTab(loc(a_), QStringLiteral("deep"));
    QTRY_COMPARE(found->entryNames().size(), 2);
    auto* model = qobject_cast<ListModel*>(found->view()->model());
    found->view()->setCurrentIndex(model->index(model->rowOf("sub/deep.txt"), 0));
    found->execute(Command::Mark);
    QCOMPARE(found->markedCount(), 1);
    window_->execute(Command::Pack);
    auto* panel = left()->findChild<PackPanel*>();
    QVERIFY(panel && panel->isVisible());
    QTest::keyClick(QApplication::focusWidget(), Qt::Key_Return);
    QTRY_VERIFY(window_->findChildren<core::Job*>().isEmpty());
    const QStringList made = QDir(b_).entryList({QStringLiteral("*.zip")});
    QCOMPARE(made.size(), 1);
    QProcess list;
    list.start(QStringLiteral("bsdtar"), {QStringLiteral("-tf"), b_ + '/' + made.first()});
    QVERIFY(list.waitForFinished(10000));
    QCOMPARE(list.readAllStandardOutput().trimmed(), QByteArray("sub/deep.txt"));
    // The job is over: its mark is spent, and the tab still shows results.
    QTRY_COMPARE(found->markedCount(), 0);
    QCOMPARE(found->searchPattern(), QStringLiteral("deep"));
    QTRY_COMPARE(found->entryNames().size(), 2);
}

void WindowTest::packPanelTakesAPassword()
{
    // The pack panel had no place for a password (#236).
    if (QStandardPaths::findExecutable(QStringLiteral("7z")).isEmpty())
        QSKIP("needs 7z");
    window_->execute(Command::Pack);
    auto* panel = left()->findChild<PackPanel*>();
    QVERIFY(panel && panel->isVisible());
    QLineEdit* password = nullptr;
    for (QLineEdit* edit : panel->findChildren<QLineEdit*>())
        if (edit->echoMode() == QLineEdit::Password)
            password = edit;
    QVERIFY(password);
    // The first combo box is the format: a tar has nowhere to keep one.
    auto* format = panel->findChild<QComboBox*>();
    format->setCurrentIndex(format->findText(QStringLiteral("tar.gz")));
    QVERIFY(!password->isEnabled());
    QCOMPARE(password->placeholderText(), QStringLiteral("zip and 7z only"));
    format->setCurrentIndex(format->findText(QStringLiteral("7z")));
    QVERIFY(password->isEnabled());

    QSignalSpy accepted(panel, &PackPanel::accepted);
    password->setFocus();
    QTest::keyClicks(password, QStringLiteral("hunter2"));
    QTest::keyClick(password, Qt::Key_Return);
    QCOMPARE(accepted.count(), 1);
    QCOMPARE(accepted.first().at(4).toByteArray(), QByteArray("hunter2"));
    QTRY_VERIFY(window_->findChildren<core::Job*>().isEmpty());
    const QStringList made = QDir(b_).entryList({QStringLiteral("*.7z")});
    QCOMPARE(made.size(), 1);
    // Its names are not to be read without the password.
    QProcess list;
    list.start(QStringLiteral("bsdtar"), {QStringLiteral("-tf"), b_ + '/' + made.first()});
    QVERIFY(list.waitForFinished(10000));
    QVERIFY(list.exitCode() != 0);
    QVERIFY(!list.readAllStandardOutput().contains(".txt"));

    // The next archive does not inherit it, and it is in no file.
    window_->execute(Command::Pack);
    QVERIFY(panel->isVisible());
    QVERIFY(password->text().isEmpty());
    QTest::keyClick(QApplication::focusWidget(), Qt::Key_Escape);
    window_->close();
    const QDir root(QFileInfo(a_).path());
    const QStringList kept = root.entryList({QStringLiteral("*.ini")});
    QVERIFY(!kept.isEmpty());
    for (const QString& name : kept) {
        QFile file(root.filePath(name));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY2(!file.readAll().contains("hunter2"), qPrintable(name));
    }
}

void WindowTest::deleteInResultsKeepsTheCursor()
{
    // A tab that is not watched (results here; any remote folder) is
    // reloaded by the job: once, and the cursor stays by its item (#154).
    write(a_ + "/three.txt", "3");
    Tab* found = left()->newSearchTab(loc(a_), QStringLiteral("txt"));
    QTRY_COMPARE(found->entryNames(), QStringList({"one.txt", "three.txt", "two.txt"}));
    auto* model = qobject_cast<ListModel*>(found->view()->model());
    found->view()->setCurrentIndex(model->index(1, 0));
    QSignalSpy loaded(found, &Tab::loaded);
    window_->execute(Command::DeletePermanent);
    QTRY_VERIFY(openPrompt());
    QTest::keyClick(QApplication::focusWidget(), Qt::Key_Return);
    QTRY_VERIFY(!QFile::exists(a_ + "/three.txt"));
    QTRY_VERIFY(window_->findChildren<core::Job*>().isEmpty());
    QTRY_COMPARE(found->entryNames(), QStringList({"one.txt", "two.txt"}));
    QTest::qWait(100);
    QCOMPARE(loaded.count(), 1);
    QCOMPARE(found->currentName(), QByteArray("two.txt"));
}

void WindowTest::oneKeyTwoLines()
{
    // Two lines of [keys] that name one key: who got it changed from
    // start to start, with the order of a hash (#159).
    using keymap::applyBindings;
    using keymap::lookup;
    const QKeySequence f5(Qt::Key_F5), f6(Qt::Key_F6), f7(Qt::Key_F7);
    struct Restore {
        ~Restore() { keymap::applyBindings({}); }
    } restore;
    for (int round = 0; round < 20; ++round) {
        // Move is given Copy's key; Copy's own line still says F5.
        QHash<QString, QStringList> lines;
        lines.reserve(round * 7 + 1);  // another bucket order each round
        lines.insert(QStringLiteral("Copy"), {QStringLiteral("F5")});
        lines.insert(QStringLiteral("Move"), {QStringLiteral("F5")});
        QStringList problems = applyBindings(lines);
        QCOMPARE(lookup(f5), Command::Move);
        QCOMPARE(problems, QStringList({QStringLiteral("Move takes F5 from Copy")}));
        QCOMPARE(lookup(f6), Command::None);

        // Two edited lines ask for F7: the first command of the table
        // keeps it, and the other is told. Mkdir, whose line was not
        // touched, loses it to both.
        lines.clear();
        lines.insert(QStringLiteral("Move"), {QStringLiteral("F7")});
        lines.insert(QStringLiteral("Copy"), {QStringLiteral("F7")});
        lines.insert(QStringLiteral("Mkdir"), {QStringLiteral("F7")});
        problems = applyBindings(lines);
        QCOMPARE(lookup(f7), Command::Copy);
        QCOMPARE(problems, QStringList({QStringLiteral("Copy takes F7 from Mkdir"), QStringLiteral("Move does not get F7: Copy has it")}));
        QCOMPARE(lookup(f5), Command::None);  // each call starts from the defaults
    }
    QVERIFY(applyBindings({{QStringLiteral("Nonsense"), {QStringLiteral("F5")}}}).contains(QStringLiteral("unknown command Nonsense")));
    QCOMPARE(lookup(f5), Command::Copy);
}

void WindowTest::viewerLoadsOnInAOneLineFile()
{
    // F3 loaded the next window when the vertical bar reached its end. A
    // file of one long line has no such bar: it stayed at the first 1 MiB
    // whatever was pressed. And a character cut by a window's end came
    // out as U+FFFD twice (#167).
    constexpr int kWindow = 1024 * 1024;
    QByteArray content(kWindow - 1, 'a');
    content += QByteArrayLiteral("\xc3\xa9");  // one character, half in each window
    content += QByteArray(kWindow + 1000, 'b');
    write(a_ + "/min.json", content);
    Tab* tab = left()->activeTab();
    QTRY_VERIFY(tab->entryNames().contains(QStringLiteral("min.json")));
    tab->view()->setCurrentIndex(tab->view()->model()->index(tab->entryNames().indexOf(QStringLiteral("min.json")), 0));
    QTest::keyClick(tab->view(), Qt::Key_F3);
    QTRY_VERIFY(left()->findChild<Viewer*>());
    auto* text = left()->findChild<Viewer*>()->findChild<QPlainTextEdit*>();
    QTRY_COMPARE(text->document()->characterCount() - 1, kWindow - 1);  // the cut character waits
    QTest::qWait(50);
    QCOMPARE(text->document()->characterCount() - 1, kWindow - 1);  // and nothing loads unasked
    QTest::keyClick(text, Qt::Key_PageDown);
    QTRY_COMPARE(text->document()->characterCount() - 1, 2 * kWindow - 1);
    QTest::keyClick(text, Qt::Key_End, Qt::ControlModifier);
    QTRY_COMPARE(text->document()->characterCount() - 1, int(content.size()) - 1);
    const QString shown = text->toPlainText();
    QCOMPARE(shown.count(QChar(0xfffd)), 0);
    QCOMPARE(shown.at(kWindow - 1), QChar(0xe9));
    QTest::keyClick(text, Qt::Key_Escape);
}

void WindowTest::pasteFromElsewhereKeepsMarks()
{
    // Files copied in another program come from a folder no tab shows.
    // The job took the active tab for its source and cleared its marks
    // when done: the tab pasted into (#174).
    QTemporaryDir elsewhere;
    write(elsewhere.path() + "/pasted.txt", "from another app");
    Tab* tab = left()->activeTab();
    window_->execute(Command::MarkAll);
    const int marked = tab->markedCount();
    QVERIFY(marked >= 3);
    QApplication::clipboard()->setMimeData(uris::make({loc(elsewhere.path() + "/pasted.txt")}, false));
    window_->execute(Command::Paste);
    QTRY_VERIFY(QFile::exists(a_ + "/pasted.txt"));
    QTRY_VERIFY(tab->entryNames().contains(QStringLiteral("pasted.txt")));
    QTest::qWait(100);  // the job's end is what cleared them
    QCOMPARE(tab->markedCount(), marked);

    // Copied here and pasted into the other pane, the marks still go.
    window_->execute(Command::CopyClip);
    window_->execute(Command::SwitchPane);
    window_->execute(Command::Paste);
    QTRY_VERIFY(QFile::exists(b_ + "/one.txt"));
    QTRY_COMPARE(tab->markedCount(), 0);
}

void WindowTest::archivesRefuseRenameAndProperties()
{
    // Shift+F2 and Alt+F2 opened their panels on members of an archive,
    // which are not files: paths that exist nowhere (#174).
    QCOMPARE(QProcess::execute("bsdtar", {"-a", "-cf", a_ + "/r.zip", "-C", a_, "one.txt", "two.txt"}), 0);
    Tab* tab = left()->activeTab();
    tab->navigate(loc(a_ + "/r.zip"));
    QTRY_VERIFY(tab->isArchive());
    QTRY_VERIFY(tab->entryNames().contains(QStringLiteral("one.txt")));
    window_->execute(Command::MarkAll);
    for (const Command command : {Command::MultiRename, Command::Properties}) {
        window_->execute(command);
        QVERIFY(!left()->findChild<MultiRenamePanel*>() || !left()->findChild<MultiRenamePanel*>()->isVisible());
        QVERIFY(!left()->findChild<PropertiesPanel*>() || !left()->findChild<PropertiesPanel*>()->isVisible());
        QVERIFY(tab->view()->hasFocus());
    }
}

void WindowTest::viewRefusesAFifo()
{
    // F3 opened it and a GIO thread sat in open() for good, waiting
    // for a writer (#174).
    QCOMPARE(::mkfifo(QFile::encodeName(a_ + "/pipe").constData(), 0600), 0);
    Tab* tab = left()->activeTab();
    QTRY_VERIFY(tab->entryNames().contains(QStringLiteral("pipe")));
    tab->reloadWithCursor("pipe");
    QTRY_COMPARE(tab->currentName(), QByteArray("pipe"));
    window_->execute(Command::View);
    QVERIFY(!left()->findChild<Viewer*>() || !left()->findChild<Viewer*>()->isVisible());
    QVERIFY(tab->view()->hasFocus());
    // A file beside it still opens.
    tab->reloadWithCursor("one.txt");
    QTRY_COMPARE(tab->currentName(), QByteArray("one.txt"));
    window_->execute(Command::View);
    QTRY_VERIFY(left()->findChild<Viewer*>() && left()->findChild<Viewer*>()->isVisible());
    QTest::keyClick(QApplication::focusWidget(), Qt::Key_Escape);
}

void WindowTest::hiddenTreeNotesOnlyWhatItLoaded()
{
    // Every folder that changed while the tree was hidden was noted for
    // its return, known to the tree or not: one URI each, without end
    // (#174).
    window_->execute(Command::ToggleTree);
    QTRY_VERIFY(!tree()->isVisible());
    for (int i = 0; i < 50; ++i)
        tree()->refresh(loc(QStringLiteral("/no/such/place/%1").arg(i)));
    QCOMPARE(tree()->notedWhileHidden(), 0);
    tree()->refresh(loc(QStringLiteral("/")));  // the root is always loaded
    QCOMPARE(tree()->notedWhileHidden(), 1);
    window_->execute(Command::ToggleTree);
    QTRY_VERIFY(tree()->isVisible());
    QCOMPARE(tree()->notedWhileHidden(), 0);
}

void WindowTest::backAndForwardKeys()
{
    // The trail of a tab, from the keys other managers have it on, from
    // the fifth layer of the bar and from a mouse's thumb buttons (#216).
    Tab* tab = left()->activeTab();
    tab->navigate(loc(a_ + "/sub"));
    QTRY_COMPARE(tab->location(), loc(a_ + "/sub"));
    QTRY_VERIFY(tab->view()->hasFocus());
    QTRY_VERIFY(tab->canGoBack());  // a stop is counted when the tab gets there
    QTest::keyClick(tab->view(), Qt::Key_Left, Qt::AltModifier);
    QTRY_COMPARE(tab->location(), loc(a_));
    QTRY_VERIFY(tab->canGoForward());
    QTest::keyClick(tab->view(), Qt::Key_F2, Qt::ControlModifier | Qt::ShiftModifier);
    QTRY_COMPARE(tab->location(), loc(a_ + "/sub"));
    QTRY_VERIFY(tab->canGoBack());
    QTest::mouseClick(tab->view()->viewport(), Qt::BackButton);
    QTRY_COMPARE(tab->location(), loc(a_));
    QTRY_VERIFY(tab->canGoForward());
    QTest::mouseClick(tab->view()->viewport(), Qt::ForwardButton);
    QTRY_COMPARE(tab->location(), loc(a_ + "/sub"));

    // The bar names the layer and what is on it.
    const auto* bar = window_->findChild<FuncBar*>();
    const QList<QToolButton*> buttons = bar->findChildren<QToolButton*>();
    QTest::keyPress(tab->view(), Qt::Key_Control);
    QTest::keyPress(tab->view(), Qt::Key_Shift, Qt::ControlModifier);
    QCOMPARE(bar->findChild<QLabel*>()->text(), QStringLiteral("Ctrl+Shift"));
    QCOMPARE(buttons[0]->text(), QStringLiteral("F1 Back"));
    QCOMPARE(buttons[1]->text(), QStringLiteral("F2 Forward"));
    QVERIFY(buttons[0]->isEnabled());
    QCOMPARE(buttons[9]->text(), QStringLiteral("F10 Tab right"));
    QTest::keyRelease(tab->view(), Qt::Key_Shift, Qt::ControlModifier);
    QTest::keyRelease(tab->view(), Qt::Key_Control);

    // The other pane's tab has a trail of its own.
    QVERIFY(!right()->activeTab()->canGoBack());
}

void WindowTest::restoreAndEmptyTheTrash()
{
    // The trash from the window (#220): F8, then the item is restored
    // from the trash folder (by its real path: trash:/// is GVfs's and
    // serves the user's trash, not the test's), and undo trashes it again.
    write(a_ + "/zz-restore.txt", "back");
    Tab* tab = left()->activeTab();
    QTRY_VERIFY(tab->entryNames().contains(QStringLiteral("zz-restore.txt")));
    // Outside the trash the command says where it works and does nothing.
    window_->execute(Command::Restore);
    QVERIFY(!window_->findChild<core::Job*>());

    tab->reloadWithCursor("zz-restore.txt");
    QTRY_COMPARE(tab->currentName(), QByteArray("zz-restore.txt"));
    window_->execute(Command::Trash);
    QTRY_VERIFY(window_->findChild<PromptBar*>());
    Q_EMIT window_->findChild<PromptBar*>()->accepted(QString());
    QTRY_VERIFY(!QFile::exists(a_ + "/zz-restore.txt"));

    const QString files = g_env + "/data/Trash/files";
    QTRY_VERIFY(QFile::exists(files + "/zz-restore.txt"));
    tab->navigate(loc(files));
    QTRY_VERIFY(tab->entryNames().contains(QStringLiteral("zz-restore.txt")));
    tab->reloadWithCursor("zz-restore.txt");
    QTRY_COMPARE(tab->currentName(), QByteArray("zz-restore.txt"));
    window_->execute(Command::Restore);
    QTRY_COMPARE(read(a_ + "/zz-restore.txt"), QByteArray("back"));
    QTRY_VERIFY(!QFile::exists(files + "/zz-restore.txt"));
    QTRY_VERIFY(!window_->findChild<core::Job*>());

    window_->execute(Command::Undo);
    QTRY_VERIFY(!QFile::exists(a_ + "/zz-restore.txt"));
    QTRY_VERIFY(QFile::exists(files + "/zz-restore.txt"));
    QTRY_VERIFY(!window_->findChild<core::Job*>());

    // Emptying asks first; Esc leaves the trash as it is.
    window_->execute(Command::EmptyTrash);
    QTRY_VERIFY(window_->findChild<PromptBar*>());
    bool asks = false;
    for (const QLabel* label : window_->findChild<PromptBar*>()->findChildren<QLabel*>())
        asks = asks || label->text().contains(QStringLiteral("Empty the trash?"));
    QVERIFY(asks);
    QTest::keyClick(QApplication::focusWidget(), Qt::Key_Escape);
    QTRY_VERIFY(!window_->findChild<PromptBar*>());
    QVERIFY(QFile::exists(files + "/zz-restore.txt"));
}

void WindowTest::viewerFindsAndGoes()
{
    // The viewer could only scroll (#222). A file of three windows: the
    // viewer has read the first when the search begins.
    QByteArray big;
    int lines = 0;
    while (big.size() < 2'500'000) {
        ++lines;
        big += "line " + QByteArray::number(lines) + " of the file, with words to fill it up to a length\n";
        if (lines == 5)
            big += "A Needle with a capital\n", ++lines;
        if (lines == 9)
            big += "a needle without\n", ++lines;
    }
    big += "the last needle, far down\n";
    ++lines;
    write(a_ + "/big.log", big);
    Tab* tab = left()->activeTab();
    ListView* view = tab->view();
    QTRY_VERIFY(tab->entryNames().contains(QStringLiteral("big.log")));
    view->setCurrentIndex(view->model()->index(tab->entryNames().indexOf(QStringLiteral("big.log")), 0));
    QTest::keyClick(view, Qt::Key_F3);
    QTRY_VERIFY(left()->findChild<Viewer*>());
    auto* viewer = left()->findChild<Viewer*>();
    auto* text = viewer->findChild<QPlainTextEdit*>();
    auto* ask = viewer->findChild<QLineEdit*>();
    QTRY_VERIFY(text->document()->blockCount() > 100);
    QVERIFY(text->document()->characterCount() < big.size());  // one window of it
    QVERIFY(shows(viewer, QStringLiteral("/ find")));
    auto line = [&] { return text->textCursor().block().text(); };

    // Small letters find either case; n goes on, into what is not read
    // yet, and N comes back.
    QTest::keyClick(text, Qt::Key_Slash);
    QTRY_VERIFY(ask->hasFocus());
    QTest::keyClicks(ask, QStringLiteral("needle"));
    QTest::keyClick(ask, Qt::Key_Return);
    QTRY_VERIFY(text->hasFocus());
    QVERIFY(!ask->isVisible());
    QCOMPARE(line(), QStringLiteral("A Needle with a capital"));
    QCOMPARE(text->textCursor().selectedText(), QStringLiteral("Needle"));
    QTest::keyClick(text, Qt::Key_N);
    QCOMPARE(line(), QStringLiteral("a needle without"));
    QTest::keyClick(text, Qt::Key_N);
    QVERIFY(viewer->isSeeking() || line() == QStringLiteral("the last needle, far down"));
    QTRY_COMPARE(line(), QStringLiteral("the last needle, far down"));
    QVERIFY(!viewer->isSeeking());
    QCOMPARE(text->document()->blockCount(), lines + 1);  // read to the end to get there
    // Past the end: the first again, and the status line says so.
    QTest::keyClick(text, Qt::Key_N);
    QCOMPARE(line(), QStringLiteral("A Needle with a capital"));
    QVERIFY(shows(viewer, QStringLiteral("Past the end")));
    QTest::keyClick(text, Qt::Key_N, Qt::ShiftModifier);
    QCOMPARE(line(), QStringLiteral("the last needle, far down"));
    // A capital makes case count.
    viewer->find(QStringLiteral("Needle"));
    QCOMPARE(line(), QStringLiteral("A Needle with a capital"));
    viewer->findNext(true);
    QCOMPARE(line(), QStringLiteral("A Needle with a capital"));
    viewer->find(QStringLiteral("no such thing"));
    QVERIFY(shows(viewer, QStringLiteral("Not found: no such thing")));
    QCOMPARE(line(), QStringLiteral("A Needle with a capital"));

    // A line by its number; one past the end is the last.
    QTest::keyClick(text, Qt::Key_Colon, Qt::ShiftModifier);
    QTRY_VERIFY(ask->hasFocus());
    QTest::keyClicks(ask, QStringLiteral("3"));
    QTest::keyClick(ask, Qt::Key_Return);
    QCOMPARE(line(), QStringLiteral("line 3 of the file, with words to fill it up to a length"));
    viewer->goToLine(lines + 500);
    QCOMPARE(line(), QStringLiteral(""));  // after the last line break
    QVERIFY(shows(viewer, QStringLiteral("at the last")));

    // w wraps and unwraps; Esc in the question keeps the viewer open.
    QCOMPARE(text->lineWrapMode(), QPlainTextEdit::NoWrap);
    QTest::keyClick(text, Qt::Key_W);
    QCOMPARE(text->lineWrapMode(), QPlainTextEdit::WidgetWidth);
    QTest::keyClick(text, Qt::Key_W);
    QCOMPARE(text->lineWrapMode(), QPlainTextEdit::NoWrap);
    QTest::keyClick(text, Qt::Key_F, Qt::ControlModifier);
    QTRY_VERIFY(ask->hasFocus());
    QTest::keyClick(ask, Qt::Key_Escape);
    QTRY_VERIFY(text->hasFocus());
    QVERIFY(viewer->isVisible());
    QTest::keyClick(text, Qt::Key_Escape);
    QTRY_VERIFY(view->hasFocus());

    // Opened afresh, a line far down is read up to; and the help is searched too.
    QTest::keyClick(view, Qt::Key_F3);
    QTRY_VERIFY(text->document()->blockCount() > 100);
    viewer->goToLine(lines - 1);
    QTRY_COMPARE(line(), QStringLiteral("line %1 of the file, with words to fill it up to a length").arg(lines - 1));
    QTest::keyClick(text, Qt::Key_Escape);
    QTRY_VERIFY(view->hasFocus());
    QTest::keyClick(view, Qt::Key_F1);
    QTRY_VERIFY(text->toPlainText().contains(QStringLiteral("this help")));
    viewer->find(QStringLiteral("frecency"));
    QVERIFY(line().contains(QStringLiteral("frecency")));
    QTest::keyClick(text, Qt::Key_Escape);
    QTRY_VERIFY(view->hasFocus());
}

void WindowTest::pathAndNameAsText()
{
    // Ctrl+C copies files; a path or a name as text had to be typed (#226).
    Tab* tab = left()->activeTab();
    QTRY_VERIFY(tab->entryNames().contains(QStringLiteral("two.txt")));
    tab->reloadWithCursor("one.txt");
    QTRY_COMPARE(tab->currentName(), QByteArray("one.txt"));
    QClipboard* clip = QApplication::clipboard();
    window_->execute(Command::CopyPath);
    QCOMPARE(clip->text(), a_ + "/one.txt");
    QVERIFY(!clip->mimeData()->hasUrls());  // text, not the file
    QVERIFY(shows(left(), QStringLiteral("Copied as text: ") + a_ + "/one.txt"));
    QTest::keyClick(tab->view(), Qt::Key_F6, Qt::ControlModifier | Qt::ShiftModifier);
    QCOMPARE(clip->text(), QStringLiteral("one.txt"));

    // The marks, a line each, in list order.
    tab->markGlob(QStringLiteral("*.txt"), true);
    QCOMPARE(tab->markedCount(), 2);
    QTest::keyClick(tab->view(), Qt::Key_C, Qt::ControlModifier | Qt::ShiftModifier);
    QCOMPARE(clip->text(), a_ + "/one.txt\n" + a_ + "/two.txt");
    QVERIFY(shows(left(), QStringLiteral("2 paths")));
    window_->execute(Command::CopyName);
    QCOMPARE(clip->text(), QStringLiteral("one.txt\ntwo.txt"));
    QCOMPARE(tab->markedCount(), 2);  // nothing was done to them
}

void WindowTest::findTakesTerms()
{
    // Find by content from the window (#228); a term that cannot be read
    // is said and no tab opens.
    write(a_ + "/sub/holds.txt", "the Word is in here");
    const int tabs = left()->tabCount();
    window_->execute(Command::Find);
    QTRY_VERIFY(window_->findChild<PromptBar*>());
    QVERIFY(shows(window_->findChild<PromptBar*>(), QStringLiteral("text:word")));
    Q_EMIT window_->findChild<PromptBar*>()->accepted(QStringLiteral("size>big"));
    QCOMPARE(left()->tabCount(), tabs);
    QVERIFY(shows(left(), QStringLiteral("Find cannot read size>big")));

    window_->execute(Command::Find);
    QTRY_VERIFY(window_->findChild<PromptBar*>());
    Q_EMIT window_->findChild<PromptBar*>()->accepted(QStringLiteral("text:word"));
    QCOMPARE(left()->tabCount(), tabs + 1);
    Tab* found = left()->activeTab();
    QTRY_COMPARE(found->entryNames(), QStringList({"sub/holds.txt"}));
    QTRY_VERIFY(shows(left(), QStringLiteral("1 match for text:word")));
}

void WindowTest::linkIntoTheOtherPane()
{
    // Shift+F7 asks where, the other pane's folder offered (#230).
    Tab* tab = left()->activeTab();
    QTRY_VERIFY(tab->entryNames().contains(QStringLiteral("one.txt")));
    tab->reloadWithCursor("one.txt");
    QTRY_COMPARE(tab->currentName(), QByteArray("one.txt"));
    QTest::keyClick(tab->view(), Qt::Key_F7, Qt::ShiftModifier);
    QTRY_VERIFY(window_->findChild<PromptBar*>());
    QVERIFY(shows(window_->findChild<PromptBar*>(), QStringLiteral("Link to one.txt in")));
    QCOMPARE(promptEdit()->text(), b_);
    QTest::keyClick(promptEdit(), Qt::Key_Return);
    QTRY_COMPARE(QFileInfo(b_ + "/one.txt").symLinkTarget(), a_ + "/one.txt");
    QTRY_VERIFY(!window_->findChild<core::Job*>());
    QTRY_VERIFY(right()->activeTab()->entryNames().contains(QStringLiteral("one.txt")));
    window_->execute(Command::Undo);
    QTRY_VERIFY(!QFileInfo(b_ + "/one.txt").isSymLink());
    QVERIFY(QFile::exists(a_ + "/one.txt"));
}

void WindowTest::panesSwapAndFollow()
{
    // One pane set from the other (#232).
    Tab* l = left()->activeTab();
    Tab* r = right()->activeTab();
    QTRY_VERIFY(l->entryNames().contains(QStringLiteral("two.txt")));
    l->reloadWithCursor("two.txt");
    QTRY_COMPARE(l->currentName(), QByteArray("two.txt"));
    QTRY_VERIFY(l->view()->hasFocus());
    const QByteArray atB = r->currentName();
    QVERIFY(!atB.isEmpty());

    // Swap: the folders change sides, each cursor with its folder, and
    // the active pane stays the active one.
    QTest::keyClick(l->view(), Qt::Key_U, Qt::ControlModifier);
    QTRY_COMPARE(l->location(), loc(b_));
    QTRY_COMPARE(r->location(), loc(a_));
    QTRY_COMPARE(l->currentName(), atB);
    QTRY_COMPARE(r->currentName(), QByteArray("two.txt"));
    QVERIFY(l->view()->hasFocus());
    // It is a navigation: Back in each tab undoes it.
    QTRY_VERIFY(l->canGoBack() && r->canGoBack());
    window_->execute(Command::SwapPanes);
    QTRY_COMPARE(l->location(), loc(a_));
    QTRY_COMPARE(r->location(), loc(b_));
    QTRY_COMPARE(l->currentName(), QByteArray("two.txt"));

    // Other pane here: the same folder on both sides, the cursor on the same item.
    QTest::keyClick(l->view(), Qt::Key_F4, Qt::ControlModifier | Qt::ShiftModifier);
    QTRY_COMPARE(r->location(), loc(a_));
    QTRY_COMPARE(r->currentName(), QByteArray("two.txt"));
    QCOMPARE(l->location(), loc(a_));
    // Again, with the cursor elsewhere: only the cursor moves.
    l->reloadWithCursor("one.txt");
    QTRY_COMPARE(l->currentName(), QByteArray("one.txt"));
    window_->execute(Command::OtherPaneHere);
    QTRY_COMPARE(r->currentName(), QByteArray("one.txt"));

    // A locked tab on the other side stays: the folder opens beside it.
    r->navigate(loc(b_));
    QTRY_COMPARE(r->location(), loc(b_));
    QTRY_VERIFY(!r->currentName().isEmpty());
    r->setLocked(true);
    const int tabs = right()->tabCount();
    window_->execute(Command::OtherPaneHere);
    QCOMPARE(right()->tabCount(), tabs + 1);
    QCOMPARE(r->location(), loc(b_));
    QTRY_COMPARE(right()->activeTab()->location(), loc(a_));
    QTRY_COMPARE(right()->activeTab()->currentName(), QByteArray("one.txt"));
}

void WindowTest::tabsMoveAlongTheStrip()
{
    // Tabs stayed in the order they were opened (#234).
    Pane* pane = left();
    Tab* first = pane->activeTab();
    Tab* second = pane->newTab(loc(a_ + "/sub"));
    Tab* third = pane->newTab(loc(b_));
    QTRY_COMPARE(third->location(), loc(b_));
    QTRY_VERIFY(third->view()->hasFocus());
    third->setLocked(true);
    auto* bar = pane->findChild<QTabBar*>();
    auto order = [&] { return pane->tabs(); };
    auto titles = [&] {
        QStringList t;
        for (int i = 0; i < bar->count(); ++i)
            t << bar->tabText(i);
        return t;
    };
    const QStringList before = titles();
    QCOMPARE(order(), QList<Tab*>({first, second, third}));

    // Left by the key: the tab and its title change place with the
    // neighbour, it stays the one shown and keeps its lock and focus.
    QTest::keyClick(third->view(), Qt::Key_PageUp, Qt::ControlModifier | Qt::ShiftModifier);
    QCOMPARE(order(), QList<Tab*>({first, third, second}));
    QCOMPARE(titles(), QStringList({before[0], before[2], before[1]}));
    QCOMPARE(pane->activeTab(), third);
    QCOMPARE(bar->currentIndex(), 1);
    QVERIFY(third->isLocked());
    QVERIFY(third->isVisible() && !second->isVisible());
    QVERIFY(third->view()->hasFocus());
    window_->execute(Command::MoveTabLeft);
    QCOMPARE(order(), QList<Tab*>({third, first, second}));
    window_->execute(Command::MoveTabLeft);  // at the end: stays
    QCOMPARE(order(), QList<Tab*>({third, first, second}));
    QTest::keyClick(third->view(), Qt::Key_F10, Qt::ControlModifier | Qt::ShiftModifier);
    QCOMPARE(order(), QList<Tab*>({first, third, second}));

    // Switching still shows the tab its title names.
    window_->execute(Command::NextTab);
    QCOMPARE(pane->activeTab(), second);
    QTRY_VERIFY(second->isVisible());
    window_->execute(Command::PrevTab);
    QCOMPARE(pane->activeTab(), third);

    // What a drag ends in: another tab than the current one moved.
    bar->moveTab(0, 2);
    QCOMPARE(order(), QList<Tab*>({third, second, first}));
    QCOMPARE(pane->activeTab(), third);
    QVERIFY(third->isVisible());

    // A drag with the mouse: the first tab pulled past the second.
    {
        const QPoint from = bar->tabRect(0).center();
        const QPoint to(bar->tabRect(1).right() - 2, from.y());
        QTest::mousePress(bar, Qt::LeftButton, {}, from);
        for (int x = from.x(); x <= to.x(); x += 8)
            QTest::mouseMove(bar, QPoint(x, from.y()));
        QTest::mouseMove(bar, to);
        QTest::mouseRelease(bar, Qt::LeftButton, {}, to);
        QCOMPARE(order(), QList<Tab*>({second, third, first}));
        QCOMPARE(pane->activeTab(), third);
        QTRY_VERIFY(third->isVisible());
        bar->moveTab(1, 0);  // back, for what follows
        QCOMPARE(order(), QList<Tab*>({third, second, first}));
    }

    // The session keeps the order.
    window_->close();
    const auto saved = config_->session().left;
    QCOMPARE(saved.size(), 3);
    QCOMPARE(saved[0].uri, loc(b_).uri());
    QVERIFY(saved[0].locked);
    QCOMPARE(saved[2].uri, loc(a_).uri());
}

void WindowTest::newFoldersSeveralAndNested()
{
    // F7 with several names and a path (#238).
    Tab* tab = left()->activeTab();
    QTRY_VERIFY(tab->entryNames().contains(QStringLiteral("one.txt")));
    window_->execute(Command::Mkdir);
    QTRY_VERIFY(promptEdit());
    QVERIFY(shows(window_->findChild<PromptBar*>(), QStringLiteral("a; b; c/d")));
    QTest::keyClicks(promptEdit(), QStringLiteral("y2026/m12/photos; docs; sub; ../out"));
    QTest::keyClick(promptEdit(), Qt::Key_Return);
    QTRY_VERIFY(QFileInfo(a_ + "/y2026/m12/photos").isDir());
    QTRY_VERIFY(QFileInfo(a_ + "/docs").isDir());
    // The cursor on the first, the list and the tree with the new ones.
    QTRY_COMPARE(tab->currentName(), QByteArray("y2026"));
    QVERIFY(tab->entryNames().contains(QStringLiteral("docs")));
    // What was there and what points outside are said; nothing left the folder.
    QTRY_VERIFY(shows(left(), QStringLiteral("sub: ")));
    QVERIFY(shows(left(), QStringLiteral("../out: not a name below this folder")));
    QVERIFY(!QFileInfo::exists(QFileInfo(a_).path() + "/out"));

    // One undo for all of it, and only for what was made.
    window_->execute(Command::Undo);
    QTRY_VERIFY(!QFileInfo::exists(a_ + "/y2026"));
    QTRY_VERIFY(!QFileInfo::exists(a_ + "/docs"));
    QVERIFY(QFileInfo(a_ + "/sub").isDir());

    // One plain name goes the old way.
    window_->execute(Command::Mkdir);
    QTRY_VERIFY(promptEdit());
    QTest::keyClicks(promptEdit(), QStringLiteral("plain"));
    QTest::keyClick(promptEdit(), Qt::Key_Return);
    QTRY_VERIFY(QFileInfo(a_ + "/plain").isDir());
    QTRY_COMPARE(tab->currentName(), QByteArray("plain"));
}

void WindowTest::expandKeysAndArrow()
{
    // A folder opened inside the list from the keyboard and the mouse (#240).
    write(a_ + "/sub/inner.txt", "inside");
    Tab* tab = left()->activeTab();
    QTRY_VERIFY(tab->entryNames().contains(QStringLiteral("sub")));
    tab->reloadWithCursor("sub");
    QTRY_COMPARE(tab->currentName(), QByteArray("sub"));
    auto* model = qobject_cast<ListModel*>(tab->view()->model());

    QTest::keyClick(tab->view(), Qt::Key_Right, Qt::ShiftModifier);
    QTRY_VERIFY(model->rowOf("sub/inner.txt") >= 0);
    QCOMPARE(tab->location(), loc(a_));  // opened in place, not gone into
    QVERIFY(shows(left(), QStringLiteral("4 items")));

    // A row inside is copied like any: F5 offers the other pane.
    tab->view()->setCurrentIndex(model->index(model->rowOf("sub/inner.txt"), 0));
    QTest::keyClick(tab->view(), Qt::Key_F5);
    QTRY_VERIFY(promptEdit());
    QVERIFY(shows(window_->findChild<PromptBar*>(), QStringLiteral("Copy inner.txt to")));
    QTest::keyClick(promptEdit(), Qt::Key_Return);
    QTRY_VERIFY(QFile::exists(b_ + "/inner.txt"));
    QTRY_VERIFY(!window_->findChild<core::Job*>());
    QTRY_VERIFY(model->rowOf("sub/inner.txt") >= 0);  // still open after the job

    // Shift+Left from inside closes the folder and lands on it.
    tab->view()->setCurrentIndex(model->index(model->rowOf("sub/inner.txt"), 0));
    QTest::keyClick(tab->view(), Qt::Key_Left, Qt::ShiftModifier);
    QCOMPARE(model->rowOf("sub/inner.txt"), -1);
    QCOMPARE(tab->currentName(), QByteArray("sub"));

    // The function keys of the sixth layer, which the bar names.
    QTest::keyClick(tab->view(), Qt::Key_F2, Qt::AltModifier | Qt::ShiftModifier);
    QTRY_VERIFY(model->rowOf("sub/inner.txt") >= 0);
    const auto* bar = window_->findChild<FuncBar*>();
    QTest::keyPress(tab->view(), Qt::Key_Alt);
    QTest::keyPress(tab->view(), Qt::Key_Shift, Qt::AltModifier);
    QCOMPARE(bar->findChild<QLabel*>()->text(), QStringLiteral("Alt+Shift"));
    QCOMPARE(bar->findChildren<QToolButton*>().value(0)->text(), QStringLiteral("F1 Collapse"));
    QCOMPARE(bar->findChildren<QToolButton*>().value(1)->text(), QStringLiteral("F2 Expand"));
    QTest::keyRelease(tab->view(), Qt::Key_Shift, Qt::AltModifier);
    QTest::keyRelease(tab->view(), Qt::Key_Alt);

    // The arrow before an open folder: a click closes it, one more opens
    // it; a click on the name beside it only moves the cursor.
    const QModelIndex sub = model->index(model->rowOf("sub"), 0);
    const QRect cell = tab->view()->visualRect(sub);
    const int step = tab->view()->style()->pixelMetric(QStyle::PM_TreeViewIndentation, nullptr, tab->view());
    const QPoint arrow(cell.left() + step / 2, cell.center().y());
    QTest::mouseClick(tab->view()->viewport(), Qt::LeftButton, {}, arrow);
    QCOMPARE(model->rowOf("sub/inner.txt"), -1);
    // Nothing is open now, so there is no arrow there: the same spot is the row.
    QTest::mouseClick(tab->view()->viewport(), Qt::LeftButton, {}, arrow);
    QCOMPARE(model->rowOf("sub/inner.txt"), -1);
    window_->execute(Command::Expand);
    QTRY_VERIFY(model->rowOf("sub/inner.txt") >= 0);
    const QRect inner = tab->view()->visualRect(model->index(model->rowOf("sub/inner.txt"), 0));
    QTest::mouseClick(tab->view()->viewport(), Qt::LeftButton, {}, QPoint(inner.left() + 3 * step, inner.center().y()));
    QCOMPARE(tab->currentName(), QByteArray("sub/inner.txt"));
    QVERIFY(model->rowOf("sub/inner.txt") >= 0);

    // In Find results there is nothing to open: said, and nothing happens.
    Tab* found = left()->newSearchTab(loc(a_), QStringLiteral("sub"));
    QTRY_COMPARE(found->entryNames(), QStringList({"sub"}));
    window_->execute(Command::Expand);
    QVERIFY(shows(left(), QStringLiteral("Folders expand in a folder's own list")));
    QCOMPARE(found->entryNames().size(), 1);
}

void WindowTest::revealFromALockedTab()
{
    // A browser asks to show a download while the active tab is locked:
    // the folder opens in a new tab, and the cursor belongs on the file
    // there. The name was set after the navigation had been handed on,
    // so it stayed in the locked tab for whatever that loaded next.
    Tab* locked = left()->activeTab();
    locked->setLocked(true);
    write(b_ + "/zz-download.bin", "x");
    window_->showItem(loc(b_ + "/zz-download.bin"));
    QCOMPARE(left()->tabCount(), 2);
    Tab* shown = left()->activeTab();
    QVERIFY(shown != locked);
    QTRY_COMPARE(shown->location(), loc(b_));
    QTRY_COMPARE(shown->currentName(), QByteArray("zz-download.bin"));
    // And the locked tab was left as it was.
    QCOMPARE(locked->location(), loc(a_));
    locked->setLocked(false);
    write(a_ + "/sub/aaa", "first");
    write(a_ + "/sub/zz-download.bin", "another of that name");
    locked->navigate(loc(a_ + "/sub"));
    QTRY_COMPARE(locked->location(), loc(a_ + "/sub"));
    QTRY_COMPARE(locked->entryNames().size(), 2);
    QTRY_COMPARE(locked->currentName(), QByteArray("aaa"));  // the first row, not the name left behind
}

void WindowTest::propertiesOverDBus()
{
    // org.freedesktop.FileManager1.ShowItemProperties only revealed the
    // item ("No properties panel yet"); the panel has been there since
    // 0.8 (#173). The adaptor is called as the bus would call it.
    auto* service = new FileManager1(window_.get());  // the window's child, as when published
    const QString uri = QUrl::fromLocalFile(a_ + "/two.txt").toString();
    QVERIFY(QMetaObject::invokeMethod(service, "ShowItemProperties", Q_ARG(QStringList, {uri}), Q_ARG(QString, QString())));
    auto* panel = left()->findChild<PropertiesPanel*>();
    QVERIFY(panel);
    QVERIFY(panel->isVisible());
    QTRY_COMPARE(left()->activeTab()->currentName(), QByteArray("two.txt"));  // and revealed behind it
    bool named = false;
    for (const QLabel* label : panel->findChildren<QLabel*>())
        named = named || label->text().contains(QStringLiteral("two.txt"));
    QVERIFY(named);
    QTest::keyClick(QApplication::focusWidget(), Qt::Key_Escape);
    QTRY_VERIFY(!panel->isVisible());
}

void WindowTest::upFromALockedTab()
{
    // The new tab opened the parent with the cursor on the first row,
    // not on the folder just left (rule 3, #168).
    Tab* locked = left()->activeTab();
    locked->navigate(loc(a_ + "/sub"));
    QTRY_COMPARE(locked->location(), loc(a_ + "/sub"));
    QTRY_VERIFY(locked->view()->hasFocus());
    locked->setLocked(true);
    QVERIFY(QDir().mkpath(a_ + "/0-before-sub"));  // else sub is the first row anyway
    window_->execute(Command::GoUp);
    QCOMPARE(left()->tabCount(), 2);
    Tab* up = left()->activeTab();
    QVERIFY(up != locked);
    QTRY_COMPARE(up->location(), loc(a_));
    QTRY_VERIFY(up->entryNames().contains(QStringLiteral("0-before-sub")));
    QTRY_COMPARE(up->currentName(), QByteArray("sub"));
    QCOMPARE(locked->location(), loc(a_ + "/sub"));
}

void WindowTest::syncPanel()
{
    // Left is the left pane from either side (#141).
    for (int round = 0; round < 2; ++round) {
        window_->execute(Command::Sync);
        auto* panel = (round == 0 ? left() : right())->findChild<SyncPanel*>();
        QVERIFY(panel && panel->isVisible());
        QCOMPARE(panel->left().displayPath(), a_);
        QCOMPARE(panel->right().displayPath(), b_);
        QTest::keyClick(QApplication::focusWidget(), Qt::Key_Escape);
        QTRY_VERIFY(!panel->isVisible());
        window_->execute(Command::SwitchPane);
    }

    // A copy that would put an older file over a newer one says so
    // first; the same button again does it (#142).
    write(a_ + "/both.txt", "old");
    write(b_ + "/both.txt", "newer");
    const QByteArray older = QFile::encodeName(a_ + "/both.txt");
    struct utimbuf then = {1000000000, 1000000000};
    QCOMPARE(::utime(older.constData(), &then), 0);
    window_->execute(Command::Sync);
    auto* panel = left()->findChild<SyncPanel*>();  // each pane has its own
    QVERIFY(panel && panel->isVisible());
    auto* table = panel->findChild<QTreeWidget*>();
    QTRY_VERIFY(table->topLevelItemCount() >= 3);  // both.txt, and what is on one side only
    auto* toRight = buttonOf<QPushButton>(panel, QStringLiteral("Copy to &right"));
    toRight->click();
    QVERIFY(window_->findChildren<core::Job*>().isEmpty());
    QVERIFY(shows(panel, QStringLiteral("would be replaced")));
    QCOMPARE(read(b_ + "/both.txt"), QByteArray("newer"));
    toRight->click();
    QTRY_COMPARE(read(b_ + "/both.txt"), QByteArray("old"));
    QTRY_VERIFY(window_->findChildren<core::Job*>().isEmpty());
    // The other way nothing is at risk: the newer one goes over at once.
    write(b_ + "/both.txt", "newest");
    panel->compare();
    QTRY_VERIFY(table->topLevelItemCount() >= 1);
    QTRY_VERIFY(shows(panel, QStringLiteral("differ")));
    buttonOf<QPushButton>(panel, QStringLiteral("Copy to &left"))->click();
    QTRY_COMPARE(read(a_ + "/both.txt"), QByteArray("newest"));
    QTRY_VERIFY(window_->findChildren<core::Job*>().isEmpty());
    QTest::keyClick(panel, Qt::Key_Escape);
}

void WindowTest::abortAtAQuestion()
{
    // Abort on the row while its question is open: the question goes
    // with the job and the strip with both.
    write(b_ + "/one.txt", "old");
    Tab* tab = left()->activeTab();
    tab->view()->setCurrentIndex(tab->view()->model()->index(static_cast<int>(tab->entryNames().indexOf("one.txt")), 0));
    window_->execute(Command::Copy);
    QTRY_VERIFY(openPrompt());
    QTest::keyClick(promptEdit(), Qt::Key_Return);
    QTRY_VERIFY(window_->findChild<ConflictBar*>());
    buttonOf<QToolButton>(window_->findChild<JobRow*>(), QStringLiteral("Abort"))->click();
    QTRY_VERIFY(window_->findChildren<core::Job*>().isEmpty());
    auto* log = window_->findChild<LogBar*>();  // what was skipped
    QVERIFY(log);
    QTRY_VERIFY(log->isVisible());
    QTest::keyClick(QApplication::focusWidget(), Qt::Key_Escape);
    QTRY_VERIFY(!window_->findChild<JobStrip*>()->isVisible());
    QTRY_VERIFY(tab->view()->hasFocus());
}

void WindowTest::archivePasswords()
{
    // An archive with its names encrypted asks before it opens (#126),
    // Esc goes back to the folder, and F5 inside does not ask again.
    QProcess make;
    make.setWorkingDirectory(a_);
    make.setStandardOutputFile(QProcess::nullDevice());
    make.start(QStringLiteral("7z"), {"a", "-ppw", "-mhe=on", "s.7z", "one.txt", "two.txt"});
    if (!make.waitForFinished() || make.exitCode() != 0 || QStandardPaths::findExecutable("bsdtar").isEmpty())
        QSKIP("needs bsdtar and 7z");
    Tab* tab = left()->activeTab();
    QTRY_COMPARE(tab->entryNames().size(), 4);
    const auto bar = [&]() -> AuthBar* {
        for (AuthBar* b : window_->findChildren<AuthBar*>())
            if (b->isVisible())
                return b;
        return nullptr;
    };
    const auto answer = [&](const char* password) {
        auto* edit = bar()->findChild<QLineEdit*>();
        QCOMPARE(edit->echoMode(), QLineEdit::Password);
        edit->setText(QString::fromLatin1(password));
        QTest::keyClick(edit, Qt::Key_Return);
    };
    tab->navigate(loc(a_ + "/s.7z"));
    QTRY_VERIFY(bar());
    QVERIFY(shows(bar(), QStringLiteral("s.7z")));
    // A session saved now brings the folder back, not the question.
    QCOMPARE(left()->tabStates().first().uri, loc(a_).uri());
    QCOMPARE(left()->tabStates().first().cursor, QStringLiteral("s.7z"));
    QTest::keyClick(bar()->findChild<QLineEdit*>(), Qt::Key_Escape);
    QTRY_COMPARE(tab->location(), loc(a_));
    QTRY_COMPARE(tab->currentName(), QByteArray("s.7z"));
    QVERIFY(!bar());

    tab->navigate(loc(a_ + "/s.7z"));
    QTRY_VERIFY(bar());
    answer("no");
    QTRY_VERIFY(bar() && shows(bar(), QStringLiteral("Wrong password")));
    answer("pw");
    QTRY_COMPARE(tab->entryNames().size(), 2);
    QTRY_VERIFY(tab->view()->hasFocus());
    window_->execute(Command::MarkAll);
    window_->execute(Command::Copy);
    QTRY_VERIFY(openPrompt());
    QTest::keyClick(promptEdit(), Qt::Key_Return);
    QTRY_VERIFY(QFile::exists(b_ + "/one.txt") && QFile::exists(b_ + "/two.txt"));
    settle();
    QVERIFY(!bar());

    // Contents only: it opens, the first F5 asks, the second does not.
    QVERIFY(QFile::remove(b_ + "/one.txt") && QFile::remove(b_ + "/two.txt"));
    QCOMPARE(QProcess::execute("bsdtar", {"-a", "-cf", a_ + "/z.zip", "--options", "zip:encryption=aes256", "--passphrase",
                                          "pw", "-C", a_, "one.txt"}), 0);
    tab->navigate(loc(a_ + "/z.zip"));
    QVERIFY(tab->archivePassword().isEmpty());
    QTRY_COMPARE(tab->entryNames().size(), 1);
    for (const bool asks : {true, false}) {
        window_->execute(Command::Copy);
        QTRY_VERIFY(openPrompt());
        QTest::keyClick(promptEdit(), Qt::Key_Return);
        if (asks) {
            QTRY_VERIFY(bar());
            answer("pw");
        }
        QTRY_VERIFY(QFile::exists(b_ + "/one.txt"));
        settle();
        QVERIFY(!bar());
        QVERIFY(QFile::remove(b_ + "/one.txt"));
    }
    tab->goUp();
    QVERIFY(tab->archivePassword().isEmpty());
}

void WindowTest::previewZoom()
{
    // Ctrl+0 on a previewed image (#114): fit and 100%, the file's own
    // pixels past the fitted frame, the zoom kept for the images that
    // follow and dropped for anything else.
    const auto png = [&](const char* name, int w, int h, Qt::GlobalColor colour) {
        QImage image(w, h, QImage::Format_RGB32);
        image.fill(colour);
        QVERIFY(image.save(a_ + QLatin1Char('/') + QLatin1String(name)));
    };
    png("p1.png", 6000, 4000, Qt::red);
    png("p2.png", 6000, 4000, Qt::blue);
    png("p3.png", 3000, 4000, Qt::green);
    Tab* tab = left()->activeTab();
    QTRY_COMPARE(tab->entryNames().size(), 6);
    const auto cursorOn = [&](const char* name) {
        tab->view()->setCurrentIndex(tab->view()->model()->index(static_cast<int>(tab->entryNames().indexOf(name)), 0));
    };
    cursorOn("p1.png");
    window_->execute(Command::Preview);
    QTRY_VERIFY(window_->findChild<Preview*>());
    auto* preview = window_->findChild<Preview*>();
    auto* view = preview->findChild<ImageView*>();
    QVERIFY(view);
    // The frame of the file whose name is up, decoded.
    const auto shown = [&](const char* name) {
        return shows(preview, QLatin1String(name)) && view->zoomable() && shows(preview, QStringLiteral("Dimensions"));
    };
    if (!QTest::qWaitFor([&] { return shown("p1.png"); }, 5000))
        QSKIP("needs glycin's loaders");
    const auto middle = [&] { return view->grab().toImage().pixelColor(view->width() / 2, view->height() / 2); };
    QCOMPARE(view->zoom(), 0.0);
    QVERIFY(view->scale() < 1);
    QVERIFY(!shows(preview, QStringLiteral("shown at")));

    // The key: 100%, said on the details, and the file's own pixels come.
    window_->execute(Command::PreviewZoom);
    QCOMPARE(view->zoom(), 1.0);
    QVERIFY(shows(preview, QStringLiteral("6000 × 4000, shown at 100%")));
    QTRY_VERIFY(view->hasFull());
    QCOMPARE(middle(), QColor(Qt::red));
    QVERIFY(tab->view()->hasFocus());  // the keys stay the list's

    // The next of the same size keeps zoom and place, and gets its own
    // pixels; the reply for the one before never shows.
    const QPointF at = view->centre();
    cursorOn("p2.png");
    QTRY_VERIFY(shown("p2.png"));
    QCOMPARE(view->zoom(), 1.0);
    QCOMPARE(view->centre(), at);
    QTRY_VERIFY(view->hasFull());
    QCOMPARE(middle(), QColor(Qt::blue));

    // Back and away again before the full frame is here: it is dropped.
    cursorOn("p1.png");
    cursorOn("p3.png");
    QTRY_VERIFY(shown("p3.png"));
    QCOMPARE(view->zoom(), 1.0);  // another size: the level stays, at the same part of the picture
    QCOMPARE(view->centre(), QPointF(at.x() / 6000 * 3000, at.y()));
    QTRY_VERIFY(view->hasFull());
    QTest::qWait(300);
    QCOMPARE(middle(), QColor(Qt::green));
    window_->execute(Command::PreviewZoom);  // the key: fit
    QCOMPARE(view->zoom(), 0.0);

    // The wheel zooms around the pointer, up to 400% and down to fit.
    const auto wheel = [&](int notches) {
        const QPointF pos(view->width() / 4.0, view->height() / 4.0);
        QWheelEvent event(pos, view->mapToGlobal(pos), QPoint(), QPoint(0, 120 * notches), Qt::NoButton, Qt::NoModifier,
                          Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(view, &event);
    };
    wheel(1);
    QVERIFY(view->zoom() > 0 && view->zoom() < 1);
    wheel(40);
    QCOMPARE(view->zoom(), ImageView::kMaxZoom);
    QVERIFY(shows(preview, QStringLiteral("shown at 400%")));
    wheel(-60);
    QCOMPARE(view->zoom(), 0.0);

    // Not an image: the zoom does not wait for the next one.
    window_->execute(Command::PreviewZoom);
    QCOMPARE(view->zoom(), 1.0);
    cursorOn("one.txt");
    QTRY_VERIFY(shows(preview, QStringLiteral("one.txt")) && preview->findChild<QPlainTextEdit*>()->isVisible());
    window_->execute(Command::PreviewZoom);  // nothing to zoom
    cursorOn("p3.png");
    QTRY_VERIFY(shown("p3.png"));
    QCOMPARE(view->zoom(), 0.0);
    // Fit chosen by the key is kept as well.
    window_->execute(Command::PreviewZoom);
    window_->execute(Command::PreviewZoom);
    QCOMPARE(view->zoom(), 0.0);
    cursorOn("p1.png");
    QTRY_VERIFY(shown("p1.png"));
    QCOMPARE(view->zoom(), 0.0);
    window_->execute(Command::Preview);
}

void WindowTest::audioPlaysOnTheKeyOnly()
{
    // An audio file in the preview (#115): what it is as sound, and
    // not a sound until Ctrl+P. The key again stops it, and so does
    // moving the cursor or closing the preview. The stand-in ffplay
    // (see main) writes down its pid and sleeps.
    write(a_ + "/tone.wav", "RIFF$\0\0\0WAVEfmt ");
    QFile::remove(g_env + "/ffplay-call");
    Tab* tab = left()->activeTab();
    QTRY_COMPARE(tab->entryNames().size(), 4);
    const auto cursorOn = [&](const char* name) {
        tab->view()->setCurrentIndex(tab->view()->model()->index(static_cast<int>(tab->entryNames().indexOf(name)), 0));
    };
    const auto player = [&]() -> pid_t {
        QFile f(g_env + "/ffplay-call");
        return f.open(QIODevice::ReadOnly) ? f.readAll().trimmed().split('\n').last().split(' ').first().toInt() : 0;
    };
    const auto alive = [](pid_t pid) { return pid > 0 && ::kill(pid, 0) == 0; };
    cursorOn("tone.wav");
    window_->execute(Command::Preview);
    QTRY_VERIFY(window_->findChild<Preview*>());
    auto* preview = window_->findChild<Preview*>();
    QTRY_VERIFY(shows(preview, QStringLiteral("Title: Stand-in")));
    QVERIFY(shows(preview, QStringLiteral("Length: 1:00")));
    QVERIFY(shows(preview, QStringLiteral("Sound: pcm_s16le, 8000 Hz, mono")));
    QVERIFY(shows(preview, QStringLiteral("0:00 / 1:00")));
    QTest::qWait(300);
    QCOMPARE(player(), 0);  // nothing by itself

    window_->execute(Command::PreviewPlay);
    QTRY_VERIFY(alive(player()));
    const pid_t first = player();
    QTRY_VERIFY(shows(preview, QStringLiteral("0:01 / 1:00")));  // the playhead moves
    window_->execute(Command::PreviewPlay);
    QTRY_VERIFY(!alive(first));
    QVERIFY(!shows(preview, QStringLiteral("0:00 / 1:00")));  // stopped where it was

    // Forward 10 s while stopped starts nothing; play goes on from there.
    window_->execute(Command::PreviewNext);
    QTest::qWait(100);
    QCOMPARE(player(), first);
    window_->execute(Command::PreviewPlay);
    QTRY_VERIFY(player() != first && alive(player()));
    const pid_t second = player();
    {
        QFile f(g_env + "/ffplay-call");
        QVERIFY(f.open(QIODevice::ReadOnly));
        QVERIFY2(f.readAll().trimmed().split('\n').last().contains("-ss 1"), "resumes past the seek");
    }
    // The cursor moves on: silence.
    cursorOn("one.txt");
    QTRY_VERIFY(!alive(second));
    QTRY_VERIFY(shows(preview, QStringLiteral("one.txt")));
    window_->execute(Command::PreviewPlay);  // not audio: nothing to play
    QTest::qWait(100);
    QCOMPARE(player(), second);

    // Closing the preview: silence.
    cursorOn("tone.wav");
    QTRY_VERIFY(shows(preview, QStringLiteral("Title: Stand-in")));
    window_->execute(Command::PreviewPlay);
    QTRY_VERIFY(player() != second && alive(player()));
    const pid_t third = player();
    window_->execute(Command::Preview);
    QTRY_VERIFY(!alive(third));
}

void WindowTest::videoHasSound()
{
    // A playing video has its sound (#121): a second child beside the
    // frames, started by Ctrl+P and stopped with the picture. Ctrl+M
    // switches it off while the picture goes on, and that is kept. A
    // video without an audio stream starts no player. Stand-ins for
    // ffprobe, ffmpeg and ffplay (see main).
    write(a_ + "/clip.mp4", "not really");
    write(a_ + "/silent.mp4", "not really");
    QFile::remove(g_env + "/ffplay-call");
    Tab* tab = left()->activeTab();
    QTRY_COMPARE(tab->entryNames().size(), 5);
    const auto cursorOn = [&](const char* name) {
        tab->view()->setCurrentIndex(tab->view()->model()->index(static_cast<int>(tab->entryNames().indexOf(name)), 0));
    };
    const auto lastCall = [&] {
        QFile f(g_env + "/ffplay-call");
        return f.open(QIODevice::ReadOnly) ? f.readAll().trimmed().split('\n').last() : QByteArray();
    };
    const auto player = [&]() -> pid_t { return lastCall().split(' ').first().toInt(); };
    const auto alive = [](pid_t pid) { return pid > 0 && ::kill(pid, 0) == 0; };
    cursorOn("clip.mp4");
    window_->execute(Command::Preview);
    QTRY_VERIFY(window_->findChild<Preview*>());
    auto* preview = window_->findChild<Preview*>();
    auto* video = preview->findChild<VideoPlayer*>();
    QVERIFY(video);
    QTRY_VERIFY(video->active() && video->hasSound());
    QVERIFY(video->soundOn());  // the default
    QTest::qWait(300);
    QCOMPARE(player(), 0);  // a still frame is silent

    window_->execute(Command::PreviewPlay);
    QTRY_VERIFY(alive(player()));
    const pid_t first = player();
    QVERIFY2(lastCall().endsWith("/clip.mp4") && lastCall().contains("-nodisp"), lastCall().constData());
    QVERIFY(video->playing());
    // Pause: silence. Play again: sound again.
    window_->execute(Command::PreviewPlay);
    QTRY_VERIFY(!alive(first));
    window_->execute(Command::PreviewPlay);
    QTRY_VERIFY(player() != first && alive(player()));
    const pid_t second = player();
    // A seek while playing: the sound from there.
    window_->execute(Command::PreviewNext);
    QTRY_VERIFY(player() != second && alive(player()));
    QTRY_VERIFY(!alive(second));
    const pid_t third = player();
    QVERIFY2(lastCall().contains("-ss 1"), lastCall().constData());

    // Mute: the player goes, the picture plays on; unmute brings it back.
    window_->execute(Command::PreviewMute);
    QTRY_VERIFY(!alive(third));
    QVERIFY(video->playing());
    QVERIFY(!video->soundOn());
    window_->execute(Command::PreviewMute);
    QTRY_VERIFY(player() != third && alive(player()));
    const pid_t fourth = player();

    // No audio stream: no player, whatever the key.
    cursorOn("silent.mp4");
    QTRY_VERIFY(!alive(fourth));
    QTRY_VERIFY(video->active() && shows(preview, QStringLiteral("silent.mp4")));
    QVERIFY(!video->hasSound());
    window_->execute(Command::PreviewPlay);
    QVERIFY(video->playing());
    QTest::qWait(300);
    QCOMPARE(player(), fourth);

    // Off is remembered: the next video plays without a player.
    window_->execute(Command::PreviewMute);
    cursorOn("clip.mp4");
    QTRY_VERIFY(video->active() && video->hasSound() && shows(preview, QStringLiteral("clip.mp4")));
    window_->execute(Command::PreviewPlay);
    QVERIFY(video->playing());
    QTest::qWait(300);
    QCOMPARE(player(), fourth);
    QCOMPARE(config_->choice(QStringLiteral("preview"), QStringLiteral("videoSound"), QStringLiteral("true")),
             QStringLiteral("false"));
    // On again, and closing the preview is silence.
    window_->execute(Command::PreviewMute);
    QTRY_VERIFY(player() != fourth && alive(player()));
    const pid_t fifth = player();
    window_->execute(Command::Preview);
    QTRY_VERIFY(!alive(fifth));
}

void WindowTest::syntaxColoursFromBat()
{
    // The bat on PATH is the test's own: it writes down its arguments
    // and colours whatever it is fed in one colour.
    write(a_ + "/code.c", "int main() { return 0; }\r\n// end\n");
    Tab* tab = left()->activeTab();
    QTRY_VERIFY(tab->entryNames().contains(QStringLiteral("code.c")));
    ListView* view = tab->view();
    view->setCurrentIndex(view->model()->index(tab->entryNames().indexOf(QStringLiteral("code.c")), 0));
    QCOMPARE(tab->currentName(), QByteArray("code.c"));
    auto batCall = [] {
        QFile f(g_env + "/bat-call");
        return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()).split(QLatin1Char('\n'), Qt::SkipEmptyParts)
                                           : QStringList();
    };

    // F3: the text is there at once, the colours when bat answers.
    QTest::keyClick(view, Qt::Key_F3);
    QTRY_VERIFY(left()->findChild<Viewer*>());
    auto* text = left()->findChild<Viewer*>()->findChild<QPlainTextEdit*>();
    QTRY_COMPARE(text->toPlainText(), QStringLiteral("int main() { return 0; }\n// end\n"));
    QTRY_COMPARE(firstColour(text), QColor(1, 2, 3));
    QVERIFY(batCall().contains(QStringLiteral("--file-name=code.c")));
    QVERIFY(batCall().contains(text->palette().color(QPalette::Base).lightness() < 128 ? QStringLiteral("--theme=dark")
                                                                                         : QStringLiteral("--theme=light")));
    QVERIFY(batCall().contains(QStringLiteral("--style=plain")));
    QCOMPARE(batCall().last(), QStringLiteral("-"));  // the text comes on stdin: bat opens nothing

    // Ctrl+F9 in the viewer switches them off, and on again; the
    // choice is kept in the state file.
    QTest::keyClick(text, Qt::Key_F9, Qt::ControlModifier);
    QTRY_VERIFY(!firstColour(text).isValid());
    QVERIFY(!Highlight::enabled(config_.get()));
    QCOMPARE(text->toPlainText(), QStringLiteral("int main() { return 0; }\n// end\n"));
    QTest::keyClick(text, Qt::Key_F9, Qt::ControlModifier);
    QTRY_COMPARE(firstColour(text), QColor(1, 2, 3));
    QVERIFY(Highlight::enabled(config_.get()));
    // The theme changes while the file is open: bat is asked again,
    // for the other kind of theme.
    const QPalette before = QApplication::palette();
    const bool wasDark = before.color(QPalette::Base).lightness() < 128;
    QPalette other = before;
    other.setColor(QPalette::Base, wasDark ? Qt::white : Qt::black);
    other.setColor(QPalette::Text, wasDark ? Qt::black : Qt::white);
    QFile::remove(g_env + "/bat-call");
    QApplication::setPalette(other);
    QTRY_VERIFY(batCall().contains(wasDark ? QStringLiteral("--theme=light") : QStringLiteral("--theme=dark")));
    QFile::remove(g_env + "/bat-call");
    QApplication::setPalette(before);
    QTRY_VERIFY(batCall().contains(wasDark ? QStringLiteral("--theme=dark") : QStringLiteral("--theme=light")));
    QTRY_COMPARE(firstColour(text), QColor(1, 2, 3));
    QTest::keyClick(text, Qt::Key_Escape);
    QTRY_VERIFY(view->hasFocus());

    // The preview's text gets them too.
    window_->execute(Command::Preview);
    QTRY_VERIFY(window_->findChild<Preview*>());
    auto* shown = window_->findChild<Preview*>()->findChild<QPlainTextEdit*>();
    QTRY_COMPARE(firstColour(shown), QColor(1, 2, 3));
    window_->execute(Command::Preview);

    // A bat that complains (one too old for --theme=dark does) is not
    // believed, and with none on PATH nothing happens either: the text
    // is shown plain, as it was before there were colours.
    write(g_env + "/bat-warns", "");
    QTest::keyClick(view, Qt::Key_F3);
    QTRY_COMPARE(text->toPlainText(), QStringLiteral("int main() { return 0; }\n// end\n"));
    QTest::qWait(300);
    QVERIFY(!firstColour(text).isValid());
    QTest::keyClick(text, Qt::Key_Escape);
    QFile::remove(g_env + "/bat-warns");
    const QByteArray path = qgetenv("PATH");
    qputenv("PATH", QFile::encodeName(g_env + "/data"));
    QTest::keyClick(view, Qt::Key_F3);
    QTRY_COMPARE(text->toPlainText(), QStringLiteral("int main() { return 0; }\n// end\n"));
    QTest::qWait(300);
    QVERIFY(!firstColour(text).isValid());
    qputenv("PATH", path);
}

void WindowTest::viewerFonts()
{
    // What the viewer lines up with spaces is set in the fixed font: the
    // help and the hex view (#86). A file shown as text keeps the
    // application's, also right after one of the others.
    Tab* tab = left()->activeTab();
    ListView* view = tab->view();
    const QFont fixed = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    QTest::keyClick(view, Qt::Key_F1);
    QTRY_VERIFY(left()->findChild<Viewer*>());
    auto* text = left()->findChild<Viewer*>()->findChild<QPlainTextEdit*>();
    QVERIFY(text->toPlainText().contains(QStringLiteral("this help")));
    QCOMPARE(text->font(), fixed);
    QTest::keyClick(text, Qt::Key_Escape);
    QTRY_VERIFY(view->hasFocus());

    write(a_ + "/blob.bin", QByteArray("\x7f" "ELF\0\1\2\3", 8));
    QTRY_VERIFY(tab->entryNames().contains(QStringLiteral("blob.bin")));
    auto open = [&](const QString& name) {
        view->setCurrentIndex(view->model()->index(tab->entryNames().indexOf(name), 0));
        QTest::keyClick(view, Qt::Key_F3);
    };
    open(QStringLiteral("blob.bin"));
    QTRY_VERIFY(text->toPlainText().startsWith(QStringLiteral("00000000  7f 45 4c 46")));
    QCOMPARE(text->font(), fixed);
    QTest::keyClick(text, Qt::Key_Escape);
    QTRY_VERIFY(view->hasFocus());

    open(QStringLiteral("one.txt"));
    QTRY_COMPARE(text->toPlainText(), QStringLiteral("1"));
    QCOMPARE(text->font(), QApplication::font(text));
    QTest::keyClick(text, Qt::Key_Escape);
}

void WindowTest::terminalInTheTabsFolder()
{
    // Alt+F3 starts the terminal in the active tab's folder with
    // nothing to run (#84). The one on PATH is the test's own.
    auto call = [] {
        QFile f(g_env + "/terminal-call");
        return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()).split(QLatin1Char('\n'), Qt::SkipEmptyParts)
                                           : QStringList();
    };
    QFile::remove(g_env + "/terminal-call");
    QTest::keyClick(left()->activeTab()->view(), Qt::Key_F3, Qt::AltModifier);
    QTRY_COMPARE(call(), QStringList({a_, "END"}));
    QFile::remove(g_env + "/terminal-call");
    // From the other pane it is that pane's folder.
    QTest::keyClick(left()->activeTab()->view(), Qt::Key_Tab);
    QTRY_VERIFY(right()->activeTab()->view()->hasFocus());
    window_->execute(Command::OpenTerminal);
    QTRY_COMPARE(call(), QStringList({b_, "END"}));
    QFile::remove(g_env + "/terminal-call");
    // It is on the menus that act on a folder.
    for (menu::Context context : {menu::Context::Folder, menu::Context::Tree}) {
        bool listed = false;
        for (const menu::Entry& entry : menu::contextEntries(context))
            listed = listed || entry.command == Command::OpenTerminal;
        QVERIFY(listed);
    }
}

void WindowTest::growingFileUpdatesItsRow()
{
    // A file being written in the open folder changes its Size cell and
    // nothing else: no reset of the list, so cursor, marks and scroll
    // stay (#83). The other pane shows the same folder in a tab that is
    // not sorted by name: the row keeps its place until the writer is done.
    Tab* tab = left()->activeTab();
    ListView* view = tab->view();
    auto* model = view->model();
    auto rowOf = [&](const QString& name) { return static_cast<int>(tab->entryNames().indexOf(name)); };
    auto sizeOf = [&](const QString& name) { return model->index(rowOf(name), columns::SizeColumn).data().toString(); };
    view->setCurrentIndex(model->index(rowOf(QStringLiteral("two.txt")), 0));
    QTest::keyClick(view, Qt::Key_Insert);  // marks two.txt; the cursor moves on
    const QByteArray cursor = tab->currentName();
    QCOMPARE(tab->markedCount(), 1);
    QCOMPARE(sizeOf(QStringLiteral("one.txt")), QStringLiteral("1 byte"));
    QTest::qWait(600);  // the monitor's word on what the test set up has passed

    QSignalSpy reset(model, &QAbstractItemModel::modelReset);
    QSignalSpy listed(tab, &Tab::folderChanged);
    QFile one(a_ + "/one.txt");
    QVERIFY(one.open(QIODevice::Append));
    one.write(QByteArray(4095, 'x'));
    one.flush();
    QTRY_COMPARE(sizeOf(QStringLiteral("one.txt")), QStringLiteral("4.0 KiB"));
    one.write(QByteArray(4096, 'x'));
    one.close();
    QTRY_COMPARE(sizeOf(QStringLiteral("one.txt")), QStringLiteral("8.0 KiB"));
    QTest::qWait(600);
    QCOMPARE(reset.size(), 0);
    QCOMPARE(listed.size(), 0);
    QCOMPARE(tab->currentName(), cursor);
    QCOMPARE(tab->markedCount(), 1);

    // Sorted by size, the row moves once the file is closed, and the
    // cursor and the mark go with their items.
    tab->setSort(core::SortBy::Size, true);
    QTRY_COMPARE(tab->entryNames().last(), QStringLiteral("one.txt"));
    QFile two(a_ + "/two.txt");
    QVERIFY(two.open(QIODevice::Append));
    two.write(QByteArray(20000, 'x'));
    two.flush();
    QTRY_COMPARE(sizeOf(QStringLiteral("two.txt")), QStringLiteral("19.5 KiB"));
    QCOMPARE(tab->entryNames().last(), QStringLiteral("one.txt"));  // still being written
    two.close();
    QTRY_COMPARE(tab->entryNames().last(), QStringLiteral("two.txt"));
    QCOMPARE(tab->currentName(), cursor);
    QCOMPARE(tab->markedCount(), 1);
    QCOMPARE(listed.size(), 0);
}

void WindowTest::longPathsDoNotWidenTheWindow()
{
    // Whatever names a folder or an item on screen elides; it never
    // sets the least the window may be (#93). Every panel and bar is
    // opened twice, in two short folders and in two some 230
    // characters deep around a file with a 120 character name: the
    // window asks for the same width both times.
    using Widths = QList<QPair<QString, int>>;
    auto measure = [&](const QString& l, const QString& r, const QString& name) {
        write(l + QLatin1Char('/') + name, "1");
        write(r + QLatin1Char('/') + name, "22");  // a conflict, and a difference to sync
        left()->activeTab()->navigate(loc(l));
        right()->activeTab()->navigate(loc(r));
        [&] { QTRY_VERIFY(left()->activeTab()->entryNames().contains(name)); }();
        [&] { QTRY_VERIFY(right()->activeTab()->entryNames().contains(name)); }();
        ListView* view = left()->activeTab()->view();
        view->setCurrentIndex(view->model()->index(static_cast<int>(left()->activeTab()->entryNames().indexOf(name)), 0));
        Widths out;
        auto note = [&](const char* what) {
            QTest::qWait(120);
            out.append({QLatin1String(what), window_->minimumSizeHint().width()});
        };
        auto escape = [&] {
            QTest::keyClick(QApplication::focusWidget(), Qt::Key_Escape);
            QTest::qWait(40);
        };
        note("the panes");
        for (const auto& [command, what] : std::initializer_list<std::pair<Command, const char*>>{
                 {Command::Pack, "pack"}, {Command::Sync, "sync"}, {Command::MultiRename, "multi-rename"},
                 {Command::Properties, "properties"}, {Command::Mkdir, "new folder"}, {Command::NewFile, "new file"},
                 {Command::DeletePermanent, "delete"}, {Command::Trash, "trash"}, {Command::Move, "move"},
                 {Command::Find, "find"}, {Command::GoTo, "go to"}, {Command::OpenWith, "open with"},
                 {Command::MarkGlob, "mark by pattern"}, {Command::Columns, "columns"}, {Command::Preview, "preview"},
                 {Command::View, "viewer"}, {Command::EditPath, "path"}}) {
            window_->execute(command);
            note(what);
            escape();
        }
        // A copy onto the same name: the prompt, then the conflict bar.
        window_->execute(Command::Copy);
        note("copy");
        QTest::keyClick(QApplication::focusWidget(), Qt::Key_Return);
        [&] { QTRY_VERIFY(window_->findChild<ConflictBar*>()); }();
        note("conflict");
        escape();
        [&] { QTRY_VERIFY(window_->findChildren<core::Job*>().isEmpty()); }();
        return out;
    };
    QString deepA = a_, deepB = b_;
    for (int i = 0; i < 4; ++i) {
        deepA += QStringLiteral("/a-folder-with-quite-a-long-name-to-fill-the-path-%1").arg(i);
        deepB += QStringLiteral("/b-folder-with-quite-a-long-name-to-fill-the-path-%1").arg(i);
    }
    QVERIFY(QDir().mkpath(deepA) && QDir().mkpath(deepB));
    const Widths plain = measure(a_, b_, QStringLiteral("n.txt"));
    const Widths deep = measure(deepA, deepB, QString(120, QLatin1Char('n')) + QStringLiteral(".txt"));
    QCOMPARE(deep.size(), plain.size());
    QStringList wider;
    for (qsizetype i = 0; i < deep.size(); ++i)
        if (deep[i].second > plain[i].second)
            wider << QStringLiteral("%1: %2, was %3").arg(deep[i].first).arg(deep[i].second).arg(plain[i].second);
    QVERIFY2(wider.isEmpty(), qPrintable(wider.join(QStringLiteral("; "))));
    // Nor do a panel's own rows of controls: they wrap (#96), and so
    // do the job's row and the answers under it (#109). No panel or
    // bar makes the window ask for more than this many average
    // characters; the sync and multi-rename panels asked for about 110.
    const int bound = 75 * window_->fontMetrics().averageCharWidth();
    QStringList wide;
    for (const auto& [what, width] : plain)
        if (width > bound)
            wide << QStringLiteral("%1: %2").arg(what).arg(width);
    QVERIFY2(wide.isEmpty(), qPrintable(QStringLiteral("over %1: ").arg(bound) + wide.join(QStringLiteral("; "))));
}

void WindowTest::jobStripFitsANarrowWindow()
{
    // The job's row, the question under it and the job's panel wrap
    // (#109). The strip sits in a splitter that only reads size hints,
    // so what is tested is what is on screen: in a window as narrow as
    // it may be, nothing in the strip lies over anything else or
    // outside it.
    write(b_ + "/one.txt", "22");  // a conflict holds the job where it is
    Tab* tab = left()->activeTab();
    tab->view()->setCurrentIndex(tab->view()->model()->index(static_cast<int>(tab->entryNames().indexOf("one.txt")), 0));
    window_->execute(Command::Copy);
    QTest::keyClick(QApplication::focusWidget(), Qt::Key_Return);
    QTRY_VERIFY(window_->findChild<ConflictBar*>());
    auto* strip = window_->findChild<JobStrip*>();
    QVERIFY(strip);
    auto placed = [&] {
        QList<QPair<QString, QRect>> out;
        for (const QWidget* w : strip->findChildren<QWidget*>()) {
            const bool leaf = qobject_cast<const QAbstractButton*>(w) || qobject_cast<const QLabel*>(w)
                              || qobject_cast<const QProgressBar*>(w) || qobject_cast<const ThroughputGraph*>(w);
            if (leaf && w->isVisible() && !w->size().isEmpty())
                out.append({QLatin1String(w->metaObject()->className()) + QLatin1Char(' ') + w->property("text").toString(),
                            QRect(w->mapTo(strip, QPoint(0, 0)), w->size())});
        }
        return out;
    };
    auto misplaced = [&] {
        QStringList out;
        const auto all = placed();
        for (qsizetype i = 0; i < all.size(); ++i) {
            if (!strip->rect().contains(all[i].second))
                out << QStringLiteral("%1 is outside the strip").arg(all[i].first);
            for (qsizetype j = i + 1; j < all.size(); ++j)
                if (all[i].second.intersects(all[j].second))
                    out << QStringLiteral("%1 over %2").arg(all[i].first, all[j].first);
        }
        return out.join(QStringLiteral("; "));
    };
    auto top = [&](const QWidget* w) { return w->mapTo(strip, QPoint(0, 0)).y(); };
    // The row's own line: its bar, not the ones of the job's panel.
    auto* details = buttonOf<QToolButton>(strip, QStringLiteral("Details"));
    QVERIFY(details);
    const QWidget* line = details->parentWidget()->parentWidget();
    auto* progress = line->findChild<QProgressBar*>();
    QVERIFY(progress && progress->isVisible());
    const int bound = 75 * window_->fontMetrics().averageCharWidth();

    // With room: one line for the row, one for the answers.
    QTest::qWait(100);
    QVERIFY2(misplaced().isEmpty(), qPrintable(misplaced()));
    QVERIFY(top(details) < top(progress) + progress->height());
    const int roomy = strip->height();

    // As narrow as the window may be: the buttons go under the bar
    // where the row does not fit one line.
    QVERIFY2(window_->minimumSizeHint().width() <= bound, qPrintable(QString::number(window_->minimumSizeHint().width())));
    window_->resize(window_->minimumSizeHint().width(), window_->height());
    QTest::qWait(150);
    QVERIFY2(misplaced().isEmpty(), qPrintable(misplaced()));
    // Whether the row needs its second line there is the font's to
    // say: a small one fits it in the least the panes allow.
    const bool wraps = line->sizeHint().width() > line->width();
    QCOMPARE(top(details) >= top(progress) + progress->height(), wraps);
    if (wraps)
        QVERIFY(strip->height() > roomy);

    // The job's panel open as well.
    details->click();
    QTest::qWait(150);
    QVERIFY(strip->findChild<ThroughputGraph*>()->isVisible());
    QVERIFY2(window_->minimumSizeHint().width() <= bound, qPrintable(QString::number(window_->minimumSizeHint().width())));
    window_->resize(window_->minimumSizeHint().width(), window_->height());
    QTest::qWait(150);
    QVERIFY2(misplaced().isEmpty(), qPrintable(misplaced()));
    details->click();

    // Wide again, the strip gives the second line back.
    window_->resize(1200, 800);
    QTRY_COMPARE(strip->height(), roomy);
    QVERIFY2(misplaced().isEmpty(), qPrintable(misplaced()));

    QTest::keyClick(QApplication::focusWidget(), Qt::Key_Escape);  // skip
    QTRY_VERIFY(window_->findChild<LogBar*>());                      // which the job's log tells of
    QTest::keyClick(QApplication::focusWidget(), Qt::Key_Escape);
    settle();
}

void WindowTest::permissionDeniedOffersAdministrator()
{
    if (::geteuid() == 0)
        QSKIP("root is never denied");
    // The offers are looked at and turned down, never taken: taking
    // one would ask the polkit agent of whoever runs the tests.
    QVERIFY(QDir().mkpath(a_ + "/locked"));
    QVERIFY(QDir().mkpath(b_ + "/ro"));
    QCOMPARE(::chmod(QFile::encodeName(a_ + "/locked").constData(), 0), 0);
    QCOMPARE(::chmod(QFile::encodeName(b_ + "/ro").constData(), 0555), 0);
    struct Unlock {
        QString a, b;
        ~Unlock()
        {
            ::chmod(QFile::encodeName(a).constData(), 0755);
            ::chmod(QFile::encodeName(b).constData(), 0755);
        }
    } unlock{a_ + "/locked", b_ + "/ro"};

    // A folder that cannot be read: a bar in the window, and the tab
    // stays where it is when the offer is turned down.
    Tab* tab = left()->activeTab();
    tab->navigate(loc(a_ + "/locked"));
    QTRY_VERIFY(openPrompt());
    QVERIFY(shows(openPrompt(), QStringLiteral("Permission denied: %1. Open as administrator?").arg(a_ + "/locked")));
    QVERIFY(buttonOf<QPushButton>(openPrompt(), QStringLiteral("As &administrator")));
    QTest::keyClick(QApplication::focusWidget(), Qt::Key_Escape);
    QTRY_VERIFY(!openPrompt());
    QCOMPARE(tab->location(), loc(a_ + "/locked"));
    QVERIFY(shows(left(), QStringLiteral("denied")) || shows(left(), QStringLiteral("Permission")));
    tab->navigate(loc(a_));
    QTRY_COMPARE(tab->entryNames().size(), 4);

    // A job item that is denied has one more choice on its error bar.
    right()->activeTab()->navigate(loc(b_ + "/ro"));
    QTRY_COMPARE(right()->activeTab()->location(), loc(b_ + "/ro"));
    ListView* view = tab->view();
    view->setFocus();
    view->setCurrentIndex(view->model()->index(tab->entryNames().indexOf(QStringLiteral("one.txt")), 0));
    QCOMPARE(tab->currentName(), QByteArray("one.txt"));
    window_->execute(Command::Copy);
    QTRY_VERIFY(openPrompt());
    QTest::keyClick(openPrompt()->findChild<QLineEdit*>(), Qt::Key_Return);
    QTRY_VERIFY(window_->findChild<ErrorBar*>());
    auto* error = window_->findChild<ErrorBar*>();
    QVERIFY(buttonOf<QPushButton>(error, QStringLiteral("As a&dministrator")));
    buttonOf<QPushButton>(error, QStringLiteral("&Skip"))->click();
    QTRY_VERIFY(window_->findChild<LogBar*>());
    QTest::keyClick(QApplication::focusWidget(), Qt::Key_Escape);
    settle();
    QVERIFY(!QFile::exists(b_ + "/ro/one.txt"));

    // A new folder where it may not be made: the same question, and
    // nothing made when it is turned down.
    right()->activeTab()->view()->setFocus();
    QTRY_VERIFY(right()->isActive());
    window_->execute(Command::Mkdir);
    QTRY_VERIFY(promptEdit() && openPrompt());
    openPrompt()->findChild<QLineEdit*>()->setText(QStringLiteral("made"));
    QTest::keyClick(openPrompt()->findChild<QLineEdit*>(), Qt::Key_Return);
    QTRY_VERIFY(openPrompt() && shows(openPrompt(), QStringLiteral("Create it as administrator? It will belong to root.")));
    QTest::keyClick(QApplication::focusWidget(), Qt::Key_Escape);
    QTRY_VERIFY(!openPrompt());
    QVERIFY(!QDir(b_ + "/ro/made").exists());
}

int main(int argc, char** argv)
{
    QTemporaryDir env;
    g_env = env.path();
    QDir().mkpath(g_env + "/bin");
    QDir().mkpath(g_env + "/data/applications");
    {
        QFile script(g_env + "/bin/zzqview");
        if (!script.open(QIODevice::WriteOnly))
            return 1;
        script.write("#!/bin/sh\n{ printf '%s\\n' \"$@\"; echo END; } >> '" + QFile::encodeName(g_env) + "/viewer-call'\n");
        script.close();
        script.setPermissions(script.permissions() | QFile::ExeOwner);
        // A stand-in for the terminal, ahead of any real one on PATH: a
        // test must never open a window on the developer's desktop.
        QFile term(g_env + "/bin/xdg-terminal-exec");
        if (!term.open(QIODevice::WriteOnly))
            return 1;
        term.write("#!/bin/sh\n{ pwd; printf '%s\\n' \"$@\"; echo END; } >> '" + QFile::encodeName(g_env) + "/terminal-call'\n");
        term.close();
        term.setPermissions(term.permissions() | QFile::ExeOwner);
        // A stand-in for bat: its arguments written down, its input
        // back in one colour; with bat-warns there, a warning as well.
        QFile bat(g_env + "/bin/bat");
        if (!bat.open(QIODevice::WriteOnly))
            return 1;
        bat.write("#!/bin/sh\nprintf '%s\\n' \"$@\" > '" + QFile::encodeName(g_env) + "/bat-call'\n"
                  "[ -e '" + QFile::encodeName(g_env) + "/bat-warns' ] && echo '[bat warning]: Unknown theme' >&2\n"
                  "printf '\\033[38;2;1;2;3m'; cat; printf '\\033[0m'\n");
        bat.close();
        bat.setPermissions(bat.permissions() | QFile::ExeOwner);
        // Stand-ins for ffprobe and ffplay: one audio file's facts, and
        // a player that writes down its pid and makes no sound.
        QFile probe(g_env + "/bin/ffprobe");
        if (!probe.open(QIODevice::WriteOnly))
            return 1;
        probe.write("#!/bin/sh\ncase \"$*\" in\n"
                    "*a:0*silent*) echo '{\"streams\":[]}'; exit 0;;\n"
                    "*a:0*) ;;\n"
                    "*v:0*.mp4) echo '{\"streams\":[{\"width\":320,\"height\":240,\"avg_frame_rate\":\"25/1\","
                    "\"duration\":\"60\"}]}'; exit 0;;\n"
                    "*) exit 1;;\nesac\n"
                    "echo '{\"streams\":[{\"codec_name\":\"pcm_s16le\",\"sample_rate\":\"8000\",\"channels\":1,"
                    "\"duration\":\"60\"}],\"format\":{\"tags\":{\"title\":\"Stand-in\"}}}'\n");
        // A stand-in for ffmpeg as the frame streamer calls it: black
        // frames of the size asked for, twenty seconds of them.
        QFile frames(g_env + "/bin/ffmpeg");
        if (!frames.open(QIODevice::WriteOnly))
            return 1;
        frames.write("#!/bin/sh\nwhile [ $# -gt 0 ]; do case \"$1\" in scale=*) s=${1#scale=};; esac; shift; done\n"
                     "w=${s%:*}; h=${s#*:}\nexec head -c $((w * h * 4 * 500)) /dev/zero\n");
        frames.setPermissions(QFile::Permissions(0x7755));
        probe.setPermissions(QFile::Permissions(0x7755));
        QFile play(g_env + "/bin/ffplay");
        if (!play.open(QIODevice::WriteOnly))
            return 1;
        play.write("#!/bin/sh\necho \"$$ $*\" >> '" + QFile::encodeName(g_env) + "/ffplay-call'\nexec sleep 30\n");
        play.setPermissions(QFile::Permissions(0x7755));
        QFile entry(g_env + "/data/applications/zzqview.desktop");
        if (!entry.open(QIODevice::WriteOnly))
            return 1;
        entry.write("[Desktop Entry]\nType=Application\nName=Zzq Stub View\nExec=zzqview %F\nMimeType=text/plain;\n");
        QFile cache(g_env + "/data/applications/mimeinfo.cache");
        if (!cache.open(QIODevice::WriteOnly))
            return 1;
        cache.write("[MIME Cache]\ntext/plain=zzqview.desktop;\n");
    }
    // The home trash serves the home's filesystem: with the home here,
    // beside the test folders, F8 has a trash wherever the temp dir is.
    qputenv("HOME", QFile::encodeName(g_env));
    qputenv("XDG_DATA_HOME", QFile::encodeName(g_env + "/data"));
    // GVfs's admin backend counts as installed wherever the tests run.
    QDir().mkpath(g_env + "/sys/gvfs/mounts");
    if (QFile backend(g_env + "/sys/gvfs/mounts/admin.mount"); !backend.open(QIODevice::WriteOnly))
        return 1;
    qputenv("XDG_DATA_DIRS", QFile::encodeName(g_env + "/sys") + ":/usr/local/share:/usr/share");
    qputenv("XDG_CONFIG_HOME", QFile::encodeName(g_env + "/config"));
    qputenv("PATH", QFile::encodeName(g_env + "/bin") + ':' + qgetenv("PATH"));
    QApplication app(argc, argv);
    QCoreApplication::setAttribute(Qt::AA_Use96Dpi, true);
    WindowTest test;
    QTEST_SET_MAIN_SOURCE_PATH
    return QTest::qExec(&test, argc, argv);
}
#include "test_window.moc"
