#pragma once

#include "core/jobs/job.h"
#include "core/location.h"
#include "core/undo.h"
#include "keymap.h"
#include "services.h"

#include <QMainWindow>
#include <QPointer>

namespace core {
class DirSizePool;
class Thumbnailer;
}
class CommandLine;
class Config;
class FuncBar;
class JobStrip;
class Preview;
class Pane;
class Places;
class Tab;
class QSplitter;
class QTimer;
class Tree;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    // Invalid locations mean "not given": the session or home decides.
    MainWindow(Config* config, const core::Location& left, const core::Location& right,
               QWidget* parent = nullptr);

    void execute(keymap::Command command);
    // For org.freedesktop.FileManager1: open the folder, or the folder
    // holding the item with the cursor on it, and raise the window.
    void showFolder(const core::Location& dir);
    void showItem(const core::Location& item);
    void showItemProperties(const std::vector<core::Location>& items);
    // A line for the active pane's status, for a moment.
    void showMessage(const QString& text);
    // For the dev aids in devaids.cpp.
    Pane* leftPane() const { return left_; }

protected:
    void paintEvent(QPaintEvent* event) override;
    void closeEvent(QCloseEvent* event) override;

private:
    void setActivePane(Pane* pane);
    Pane* otherPane() const { return active_ == left_ ? right_ : left_; }
    void togglePane(Pane* pane);
    void swapPanes();      // the two active tabs exchange folders
    void otherPaneHere();  // the other pane's tab goes where the active one is
    void toggleTree();
    void showTree();
    void startTransfer(bool move);
    void startLink();        // Shift+F7: links to the marked items, in the other pane
    void extractArchives();  // Shift+F6: whole archives, one job each
    void promptMkdir();
    void createFolders(const core::Location& dir, const std::vector<QByteArray>& names, const QStringList& refused,
                       const QPointer<Tab>& tab);  // several, or nested
    void promptFind();  // Alt+F7: what to look for below the tab's folder
    void confirmRemove(bool permanent);
    void restoreFromTrash();   // the marked items of the trash, back where they were
    void confirmEmptyTrash();
    // source is the tab whose marks the job spends, if it is still there
    // when the job ends; sourceDir is the folder they were in.
    // queued: behind the jobs already there, not beside them.
    void runJob(core::Job* job, const QPointer<Tab>& source, const core::Location& sourceDir,
                const core::Location& destination, bool queued = false);
    void refreshAt(const core::Location& dir);
    // Ctrl+Z and Ctrl+Shift+Z: the last entry of that side, taken back
    // by a job like any other.
    void undo(bool redo);
    void onJobFinished(core::Job* job);
    void promptNewFile();
    // F7 and Shift+F4 once the name is known. Denied in a local folder,
    // it asks whether to go on as administrator and comes back here
    // with the folder's admin:// form.
    void createEntry(const core::Location& dir, const QByteArray& name, bool folder, const QPointer<Tab>& tab);
    // A tab met "Permission denied": offer to open the folder, or to
    // rename the item, as administrator.
    void offerAdmin(Tab* tab, const core::Location& dir);
    void offerAdminRename(const core::Location& file, const QString& newName, const QString& error);
    // The archive a tab is opening has its names encrypted.
    void askArchivePassword(Tab* tab, bool again);
    void promptGlob(bool on);
    void chooseColumns();
    void openWith();
    void togglePreview();
    void placePreview();
    void runCommand(const QString& command);
    void openTerminal();  // Alt+F3: the terminal, in the active tab's folder
    void copyToClipboard(bool cut);
    void copyAsText(bool names);  // the marked items' paths, or their names, one per line
    void paste();
    void transfer(const std::vector<core::Location>& sources, const core::Location& target, bool move);
    void promptPath();
    void raiseWindow();
    void goTo();
    void saveSession();
    void saveLayout();

    Config* config_;
    core::DirSizePool* sizes_;  // one worker pool for every tab (rule 9)
    core::Thumbnailer* thumbs_;
    Services services_;
    Tree* tree_;
    QSplitter* panes_;
    QSplitter* split_;   // tree | panes
    QSplitter* vsplit_;  // above | bar area
    QWidget* previewSlot_;  // third slot, used when config says so
    Pane* left_;
    Pane* right_;
    Pane* active_;
    FuncBar* funcbar_;
    JobStrip* strip_;
    CommandLine* cmdline_;
    Places* places_;
    Preview* preview_ = nullptr;  // exists while Ctrl+Q is on
    core::UndoStack undo_;        // this window's operations, until it closes
    QTimer* sessionTimer_;
    QList<int> treeSizes_;  // tree | panes while the tree is shown
    bool painted_ = false;
    bool quitConfirmed_ = false;  // jobs were running or queued, and the user said quit anyway
};
