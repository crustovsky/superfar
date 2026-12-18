// Paints a row's cursor and mark state. Colours come from palette roles
// only (rule 11): the cursor row in the active pane is the style's
// selection, a marked row is bold in the highlight colour. The inactive
// pane's cursor outline is drawn by the view, over the whole row.
// While folders are expanded in the list a name stands in by a step for
// each folder it is inside, and a folder has the style's branch arrow.
#pragma once

#include <QStyledItemDelegate>

class ListView;

class RowDelegate : public QStyledItemDelegate {
    Q_OBJECT
public:
    explicit RowDelegate(ListView* view);

    void paint(QPainter* painter, const QStyleOptionViewItem& option,
               const QModelIndex& index) const override;
    // The owner cell's line edit completes user and group names.
    QWidget* createEditor(QWidget* parent, const QStyleOptionViewItem& option,
                          const QModelIndex& index) const override;
    // The rename editor: a line edit with the stem selected, so typing
    // replaces the name and keeps the extension.
    void setEditorData(QWidget* editor, const QModelIndex& index) const override;
    // Up and Down commit the edit and open the row above or below; Tab
    // and Shift+Tab open the row's next cell that can be edited (name,
    // permissions, owner, as far as they are shown).
    bool eventFilter(QObject* editor, QEvent* event) override;
    // The rename editor of a row inside a folder starts where its name does.
    void updateEditorGeometry(QWidget* editor, const QStyleOptionViewItem& option,
                              const QModelIndex& index) const override;
    // One level, and the room the arrow has: the style's tree indent.
    static int indentStep(const QWidget* widget);

private:
    QModelIndex nextEditable(const QModelIndex& index, bool forward) const;
    // How far a name cell's content is from its left edge: 0 in a flat list.
    static int indentOf(const QModelIndex& index, const QWidget* widget);

    ListView* view_;
};
