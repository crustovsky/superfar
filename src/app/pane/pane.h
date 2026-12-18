// A pane: tab strip, path bar, the tabs, status line. The active pane
// draws an accent border and a highlighted path bar, both from palette
// roles.
#pragma once

#include "config.h"
#include "core/jobs/attributes.h"
#include "core/jobs/job.h"
#include "core/location.h"
#include "keymap.h"
#include "pane/columns.h"
#include "pane/tab.h"

#include <QWidget>

class QLabel;
class QStackedWidget;
class TabBar;
class MultiRenamePanel;
class PackPanel;
class SyncPanel;
class PropertiesPanel;
class QTimer;
class Viewer;

struct Services;

class Pane : public QWidget {
    Q_OBJECT
public:
    explicit Pane(const Services& services, QWidget* parent = nullptr);

    Tab* activeTab() const;
    int activeIndex() const;
    int tabCount() const;
    QList<Tab*> tabs() const;
    Tab* newTab(const core::Location& dir, const QByteArray& cursor = QByteArray());  // cursor: the name it lands on
    Tab* newSearchTab(const core::Location& root, const QString& pattern);
    // Session: what to save, and how to come back.
    QList<Config::TabState> tabStates() const;
    void restore(const QList<Config::TabState>& states, int active);
    // Columns are the pane's: every tab in it shows the same ones. A
    // change made in one tab's header is kept here and reaches the
    // others when they come to the front.
    void applyColumns(const Config::Columns& columns);
    columns::Layout columnLayout() const;
    void setColumnShown(int column, bool shown);
    void moveColumn(int column, int delta);
    void resetColumns() { Q_EMIT columnsResetRequested(); }

    void setActive(bool active);
    bool isActive() const { return active_; }

    // Runs a pane-scoped command, else hands it to the active tab.
    bool execute(keymap::Command command);
    // Shows text in the status line for a moment.
    void showMessage(const QString& text);
    // Shows text in the viewer overlay (help, about); Esc closes it.
    void showText(const QString& title, const QString& text);
    // Something shown in place of the tabs: the viewer, or the preview
    // borrowed by the other pane. Null clears it.
    void setOverlay(QWidget* widget);
    // Shift+F5: compare the active tab's folder with another.
    void openSync(const core::Location& left, const core::Location& right);
    // Alt+F5: pack the marked items into an archive here or in other.
    void openPack(const core::Location& other);
    bool hasOverlay() const { return overlay_ != nullptr; }
    // A job changed what the properties panel shows: it reads again.
    // The properties panel for these items, wherever they are: the
    // marked ones on Alt+F2, the ones another program names over D-Bus.
    void showProperties(const std::vector<core::Location>& items);
    void refreshProperties();
    // Syntax colours were switched: the viewer follows.
    void rehighlight();

Q_SIGNALS:
    void locationChanged(const core::Location& dir);  // of the active tab
    void cursorChanged(const core::Location& item);   // of the active tab
    void commandRequested(keymap::Command command);
    void tabOpened(Tab* tab);
    void runJobs(std::vector<core::Job*> jobs);  // from the sync panel
    // From the pack panel: names in parent go into archive, under a
    // password where one is given.
    void packRequested(const core::Location& parent, const std::vector<QByteArray>& names,
                       const core::Location& archive, const QByteArray& options, bool queued,
                       const QByteArray& password);
    // From the properties panel: permissions and owner for the items.
    void attributesRequested(const std::vector<core::Location>& items, const core::AttributeChange& change,
                             bool queued);
    // From the multi-rename panel: a batch, for the undo stack.
    void undoable(const QString& what, const std::vector<core::UndoItem>& items);
    void sessionChanged();  // tabs opened, closed, moved to, or locked
    void columnResized(const QString& column, int width);
    void columnsChanged(const QStringList& order, const QStringList& hidden);
    void columnsResetRequested();  // the owner of the config answers with applyColumns()

protected:
    void paintEvent(QPaintEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    bool hasFocusInside() const;
    void closeTab(int index);
    void onCurrentTab(int index);
    void showStatus(const QString& items, const QString& space);
    void retitle(Tab* tab);
    Viewer* ensureViewer();
    Tab* makeTab(const core::Location& dir);  // adds and wires a tab without loading it
    void closeOwnOverlay();
    static QString title(const core::Location& dir);

    Config::Columns columns_;

    TabBar* tabBar_;
    QLabel* path_;
    QStackedWidget* content_;  // the tab stack, or an overlay
    QStackedWidget* stack_;
    Viewer* viewer_ = nullptr;
    PropertiesPanel* props_ = nullptr;
    MultiRenamePanel* rename_ = nullptr;
    SyncPanel* sync_ = nullptr;
    PackPanel* pack_ = nullptr;
    QWidget* overlay_ = nullptr;
    QLabel* status_;
    QLabel* space_;
    QTimer* messageTimer_;
    const Services& services_;
    QString statusText_;
    Tab* current_ = nullptr;
    bool active_ = false;
};
