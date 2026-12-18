// The file list of one tab: a flat tree view over ListModel. The cursor
// is the current index; marks live in the model; keys go through the
// keymap and come out as commands.
#pragma once

#include "menu.h"

#include "keymap.h"
#include "pane/columns.h"

#include <QHash>
#include <QTreeView>
#include <functional>

class ListView : public QTreeView {
    Q_OBJECT
public:
    explicit ListView(QWidget* parent = nullptr);

    // Fixed widths for the numeric columns from font metrics (rule 12).
    void sizeColumns();
    // The pane's arrangement: the order, the hidden set, and the saved
    // widths by column name over the font-metric ones.
    void applyColumns(const columns::Layout& layout, const QHash<QString, int>& widths);
    columns::Layout columnLayout() const;
    // As the user would from the header: reported by columnsChanged().
    // Name stays; a hidden column keeps its width for its return.
    void setColumnShown(int column, bool shown);
    // One place left (-1) or right (+1), as a drag of its header would.
    void moveColumn(int column, int delta);

    // The header's sort indicator; the header flips it on a click and
    // sortChanged() reports both.
    void showSort(int column, bool ascending);
    void setActivePane(bool active);
    // Says whether what a right click acts on is only archives: the menu
    // then offers to extract them.
    // Which menu a right click on a row gets: the tab knows what the rows are.
    void setRowContext(std::function<menu::Context()> context) { rowContext_ = std::move(context); }
    // Thumbnail mode: taller rows with a bigger decoration.
    void setThumbnailRows(bool on);
    // Only the first tab of the first pane reports bench marks.
    void setBenchReporter(bool on) { benchReporter_ = on; }
    bool activePane() const { return active_; }
    // The least Name is given: its icon and half a dozen characters,
    // enough to tell files apart and little enough that the default
    // columns in a narrow pane still fit without scrolling. When that
    // and the other columns do not fit, the list scrolls sideways.
    int nameFloor() const;
    // The cursor row across the whole list, for its outline and repaint.
    QRect rowRect(const QModelIndex& index) const;
    bool isEditing() const { return state() == EditingState; }

Q_SIGNALS:
    void commandRequested(keymap::Command command);
    void branchClicked(const QModelIndex& index);  // the arrow of a folder row, while folders are expanded
    // A printable key with no command bound: the quick filter takes it.
    void textTyped(const QString& text);
    void cursorMoved();
    void editingFinished();
    void columnResized(const QString& column, int width);  // by the user
    void columnsChanged(const columns::Layout& layout);    // dragged, shown or hidden by the user
    void columnsResetRequested();
    void sortChanged(int column, bool ascending);

protected:
    void keyPressEvent(QKeyEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    // Marks are not Qt's selection, so the drag start is ours too.
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void startDrag(Qt::DropActions supportedActions) override;
    void currentChanged(const QModelIndex& current, const QModelIndex& previous) override;
    // A right click: the cursor goes to the row under it and a menu
    // offers the commands for it, or for the folder on empty space.
    void contextMenuEvent(QContextMenuEvent* event) override;
    void closeEditor(QWidget* editor, QAbstractItemDelegate::EndEditHint hint) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    void fitName();  // Name takes the width the other columns leave
    void reset() override;  // rows inside expanded folders move Name's floor
    void onSectionResized(int column, int oldSize, int newSize);
    void showColumnMenu(const QPoint& pos);  // a right click on the header

    std::function<menu::Context()> rowContext_;
    bool active_ = false;
    bool paintedRows_ = false;
    bool benchReporter_ = false;
    QPoint pressPos_;
    int pressRow_ = -1;
    bool applying_ = false;
};
