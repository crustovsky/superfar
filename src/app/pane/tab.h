// One folder view inside a pane: the location, its listing, the model and
// the list view. It holds the quick filter and the marks too.
#pragma once

#include "core/archive.h"
#include "core/finder.h"
#include "core/listing.h"
#include "core/location.h"
#include "core/monitor.h"
#include "core/sort.h"
#include "core/undo.h"
#include "core/space.h"
#include "core/unixattrs.h"
#include "keymap.h"
#include "pane/history.h"
#include "pane/markstore.h"

#include <QSet>
#include <functional>
#include <optional>
#include <QWidget>

class Expander;
class ListModel;
class ListView;
struct Services;

class Tab : public QWidget {
    Q_OBJECT
public:
    explicit Tab(const Services& services, QWidget* parent = nullptr);

    const core::Location& location() const { return location_; }
    void navigate(const core::Location& dir);
    // Find in tree: the tab lists matches below root, named by their
    // path relative to it, and otherwise behaves like a folder.
    void search(const core::Location& root, const QString& pattern);
    const QString& searchPattern() const { return search_; }
    // Inside an archive (opened by Enter on it): the tab shows one folder
    // of its listing; F5 extracts, everything else is read-only.
    bool isArchive() const { return archive_.isValid(); }
    const core::Location& archiveFile() const { return archive_; }
    int archiveDepth() const;  // folders below the archive root
    std::vector<QByteArray> archiveMembers() const;  // marked or cursor, as paths inside
    // Entries and unpacked bytes of those members, what is below a folder included.
    std::pair<quint64, quint64> archiveTotals(const std::vector<QByteArray>& members) const;
    // What selectedLocations() gives when every one of them is a local
    // archive; empty otherwise, and inside an archive.
    std::vector<core::Location> selectedArchives() const;
    // An archive whose names are encrypted asks first (archivePasswordNeeded):
    // the answer goes on with it, or back to the folder it is in.
    void openArchive(const QByteArray& password);
    void leaveArchive();
    bool namesEncrypted() const { return namesEncrypted_; }
    // Kept while the tab is in the archive, so F5 does not ask twice.
    const QByteArray& archivePassword() const { return archivePassword_; }
    void setArchivePassword(const QByteArray& password) { archivePassword_ = password; }
    QString displayPath() const;
    void reload();  // same folder again, keeping cursor, marks and scroll
    void reloadWithCursor(const QByteArray& name);
    void goUp();
    // Along the trail of folders this tab showed; nothing at its ends.
    void goBack() { travel(-1); }
    void goForward() { travel(1); }
    bool canGoBack() const { return history_.back(); }
    bool canGoForward() const { return history_.forward(); }
    // Where the cursor goes once the running load ends.
    void setCursorOnLoad(const QByteArray& name) { cursorName_ = name; }
    QByteArray currentName() const;  // raw name under the cursor, empty when none
    // A job is about to take these items away. Should the cursor's be
    // one of them, the cursor lands on the first entry after it that
    // stays, else on the last one before it.
    void aboutToRemove(const std::vector<core::Location>& items);

    // The marked entries, or the cursor entry when nothing is marked.
    std::vector<core::Location> selectedLocations() const;
    // The same as row names: a name in the tab's folder, or in a Find tab
    // a path below the root. nameOf is the row name of an item, empty when
    // the tab does not list it.
    std::vector<QByteArray> selectedNames() const;
    QByteArray nameOf(const core::Location& item) const;
    QString selectionText() const;  // "3 items" or the one name
    int markedCount() const;
    void clearMarks();
    // A job on the marks of one view ended: they are spent, whether the
    // tab still shows that view or keeps them for its return. A view is
    // a folder, a folder of an archive or the results of one search;
    // viewKey names the one shown, folderKey a plain folder.
    void clearMarks(const QByteArray& viewKey);
    QByteArray viewKey() const;
    static QByteArray folderKey(const core::Location& dir);
    bool monitoring() const;
    // The cursor entry; invalid when the list is empty.
    core::Location cursorLocation() const;
    QStringList entryNames() const;  // display names of every entry, hidden included
    bool cursorIsDir() const;
    bool cursorIsSpecial() const;  // a FIFO, socket or device
    void markGlob(const QString& pattern, bool on);

    // Whether this tab is the one its pane shows (rule 13).
    void setCurrent(bool current);

    void setShowHidden(bool on);
    bool showHidden() const;
    bool recursiveSizes() const;
    void setRecursiveSizes(bool on);
    bool thumbnails() const;
    void setThumbnails(bool on);
    // The column the rows follow; a header click changes it too.
    core::SortBy sortBy() const;
    bool sortAscending() const;
    void setSort(core::SortBy by, bool ascending);
    // A folder's entries inside the list, below it (tab_expand.cpp):
    // the cursor folder opens; collapse closes it, or from an entry
    // inside one the folder that is in. Until the tab leaves the folder.
    void expand();
    void collapse();
    bool isExpanded(const QByteArray& name) const;
    // A job ended in dir: if that is a folder open in the list, it is
    // listed again (its monitor may be none, on a remote backend).
    void relistExpanded(const core::Location& dir);
    // A locked tab keeps its folder: navigation opens a new tab instead.
    void setLocked(bool on) { locked_ = on; }
    bool isLocked() const { return locked_; }

    void setActive(bool active);
    void refreshStatus() { updateStatus(); }
    // Runs a tab-scoped command; false when the command is not the tab's.
    bool execute(keymap::Command command);

    ListView* view() const { return view_; }

Q_SIGNALS:
    void locationChanged(const core::Location& dir);
    void statusChanged(const QString& items, const QString& space);
    void commandRequested(keymap::Command command);
    void loaded();
    void folderChanged();  // the monitor saw something; a reload follows
    void cursorChanged(const core::Location& item);  // invalid when none
    void navigated(const core::Location& dir);       // a user navigation that got there, for history
    // Navigation while locked; cursor is the name it was to land on, if any.
    void openInNewTab(const core::Location& dir, const QByteArray& cursor);
    void sortChanged();                              // for the session
    void mountNeeded(const core::Location& dir);     // the load failed for want of a mount
    // Permission was denied where going on as administrator can help:
    // reading this local folder, or renaming an item in it.
    void adminNeeded(const core::Location& dir);
    void adminRenameNeeded(const core::Location& file, const QString& newName, const QString& error);
    void dropRequested(const std::vector<core::Location>& sources, const core::Location& target, bool move);
    void archivePasswordNeeded(bool again);          // again: the one given is wrong
    void message(const QString& text);  // an error worth a moment in the status line
    // A rename or a cell edit happened: one item for the undo stack.
    void undoable(const QString& what, const core::UndoItem& item);

private:
    void load(const core::Location& dir);
    void travel(int step);
    History::Stop stop() const;  // where the tab is, for the trail
    void onBatch(quint64 generation, std::vector<core::Entry> entries);
    void onFinished(quint64 generation);
    void onFailed(quint64 generation, const QString& error, core::ListFailure why);
    void onSearchFinished(quint64 generation, quint64 scanned);
    void enterArchive(const core::Location& file);
    void onPasswordNeeded(quint64 generation, bool again);
    void onArchiveListed(quint64 generation, std::vector<core::ArchiveEntry> entries);
    void showArchiveDir(const QByteArray& dir);
    void onSpace(quint64 generation, bool ok, quint64 freeBytes);
    void onMonitor();
    void onEntryChanged(const QByteArray& name, bool settled);
    void activate(const QModelIndex& index);
    void typed(const QString& text);
    void setFilter(const QString& text);
    void rename(const QByteArray& name, const QString& newName);
    void changeMode(const QByteArray& name, quint32 permissions);
    void changeOwner(const QByteArray& name, const core::OwnerChange& owner);
    std::optional<core::UndoItem> attributesBefore(const QByteArray& name) const;
    void applySort(int column, bool ascending);
    void resort();
    void placeCursor();
    void showCursorTarget();
    void updateStatus();
    void fallBack(const QString& why);
    // Marks are kept per folder across a round trip: stashed on the way
    // out, taken back when a load for the folder ends.
    void stashMarks();
    void restoreMarks();
    void keepWhatWasDone();
    void wireExpander();
    void changeNesting(const std::function<void()>& change);
    void refreshExpanded();

    core::Location location_;
    quint64 generation_ = 0;
    core::Listing* listing_;
    core::Finder* finder_;
    QString search_;  // non-empty while this tab shows search results
    core::ArchiveLister* lister_;
    core::Location archive_;
    QByteArray archiveDir_;  // folder inside the archive, '/' separated, no slashes at the ends
    std::vector<core::ArchiveEntry> archiveEntries_;
    QByteArray archivePassword_;
    bool namesEncrypted_ = false;
    core::SpaceQuery* space_;
    core::Monitor* monitor_;
    Expander* expander_;  // the folders open inside the list
    ListModel* model_;
    ListView* view_;
    QByteArray cursorName_;       // where the cursor goes once the load ends
    QSet<QByteArray> pendingMarks_;  // marks to restore once the load ends (a reload)
    MarkStore marks_;                // marks of folders left behind
    History history_;
    QString spaceText_;
    int scrollValue_ = -1;  // restored after a reload
    int cursorRow_ = -1;    // the cursor's row before a reload, for when its name is gone
    QByteArray landingName_;  // where the cursor goes when a job removes its item
    bool current_ = true;
    bool loading_ = false;  // a listing or a search runs; its end restores cursor and marks
    bool visiting_ = false; // navigate() asked for this load: navigated() follows if it ends well
    bool dirty_ = false;    // changed while not current or while editing
    bool locked_ = false;
    bool benchReporter_ = false;
};
