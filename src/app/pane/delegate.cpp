#include "pane/delegate.h"

#include "ownercompletion.h"
#include "pane/listmodel.h"
#include "pane/listview.h"

#include <QApplication>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLineEdit>
#include <QPainter>

RowDelegate::RowDelegate(ListView* view)
    : QStyledItemDelegate(view)
    , view_(view)
{
}

QWidget* RowDelegate::createEditor(QWidget* parent, const QStyleOptionViewItem& option,
                                   const QModelIndex& index) const
{
    QWidget* editor = QStyledItemDelegate::createEditor(parent, option, index);
    if (index.column() == ListModel::OwnerColumn)
        if (auto* edit = qobject_cast<QLineEdit*>(editor))
            completeOwners(edit);
    return editor;
}

QModelIndex RowDelegate::nextEditable(const QModelIndex& index, bool forward) const
{
    const QHeaderView* h = view_->header();
    const int n = h->count();
    for (int step = 1; step < n; ++step) {
        const int visual = (h->visualIndex(index.column()) + (forward ? step : n - step)) % n;
        const QModelIndex next = index.siblingAtColumn(h->logicalIndex(visual));
        if (!h->isSectionHidden(next.column()) && (next.flags() & Qt::ItemIsEditable))
            return next;
    }
    return {};
}

void RowDelegate::setEditorData(QWidget* editor, const QModelIndex& index) const
{
    QStyledItemDelegate::setEditorData(editor, index);
    auto* edit = qobject_cast<QLineEdit*>(editor);
    if (!edit || index.column() != ListModel::NameColumn)
        return;  // a mode or an owner is replaced whole: the view selects all
    const QString name = edit->text();
    const qsizetype dot = name.lastIndexOf(QLatin1Char('.'));
    const bool isDir = index.data(ListModel::IsDirRole).toBool();
    const int stem = static_cast<int>(dot > 0 && !isDir ? dot : name.size());
    // The view selects everything right after this call; the stem
    // selection is applied once that has happened.
    QMetaObject::invokeMethod(edit, [edit, stem] { edit->setSelection(0, stem); }, Qt::QueuedConnection);
}

bool RowDelegate::eventFilter(QObject* editor, QEvent* event)
{
    if (event->type() == QEvent::KeyPress) {
        const int key = static_cast<QKeyEvent*>(event)->key();
        if (key == Qt::Key_Up || key == Qt::Key_Down) {
            auto* w = qobject_cast<QWidget*>(editor);
            Q_EMIT commitData(w);
            Q_EMIT closeEditor(w, key == Qt::Key_Down ? EditNextItem : EditPreviousItem);
            return true;
        }
        if (key == Qt::Key_Tab || key == Qt::Key_Backtab) {
            // Along the row. With only the name to edit the key keeps
            // its old meaning: the next row.
            const QPersistentModelIndex next = nextEditable(view_->currentIndex(), key == Qt::Key_Tab);
            if (next.isValid()) {
                auto* w = qobject_cast<QWidget*>(editor);
                Q_EMIT commitData(w);
                Q_EMIT closeEditor(w, NoHint);
                // Once this editor is gone; a reload in between drops the index.
                QMetaObject::invokeMethod(view_, [view = view_, next] {
                    if (next.isValid()) {
                        view->setCurrentIndex(next);
                        view->edit(next);
                    }
                }, Qt::QueuedConnection);
                return true;
            }
        }
    }
    return QStyledItemDelegate::eventFilter(editor, event);
}

int RowDelegate::indentStep(const QWidget* widget)
{
    const QStyle* style = widget ? widget->style() : QApplication::style();
    return style->pixelMetric(QStyle::PM_TreeViewIndentation, nullptr, widget);
}

int RowDelegate::indentOf(const QModelIndex& index, const QWidget* widget)
{
    if (index.column() != ListModel::NameColumn)
        return 0;
    const int depth = index.data(ListModel::DepthRole).toInt();
    return depth < 0 ? 0 : (depth + 1) * indentStep(widget);  // the last step is the arrow's
}

void RowDelegate::updateEditorGeometry(QWidget* editor, const QStyleOptionViewItem& option,
                                       const QModelIndex& index) const
{
    QStyleOptionViewItem opt = option;
    opt.rect.setLeft(opt.rect.left() + indentOf(index, option.widget));
    QStyledItemDelegate::updateEditorGeometry(editor, opt, index);
}

void RowDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option,
                        const QModelIndex& index) const
{
    QStyleOptionViewItem opt = option;
    initStyleOption(&opt, index);
    opt.state &= ~(QStyle::State_Selected | QStyle::State_HasFocus);

    const auto* model = qobject_cast<const ListModel*>(index.model());
    const bool marked = model && model->isMarked(index.row());
    const bool cursor = view_->activePane() && view_->currentIndex().row() == index.row();

    if (cursor)
        opt.state |= QStyle::State_Selected;
    if (marked) {
        opt.font.setBold(true);
        if (!cursor)
            opt.palette.setColor(QPalette::Text, opt.palette.color(QPalette::Highlight));
    }
    if (index.data(ListModel::PartialRole).toBool())
        opt.font.setItalic(true);  // a folder total still being walked

    const QWidget* widget = opt.widget;
    QStyle* style = widget ? widget->style() : QApplication::style();
    if (const int indent = indentOf(index, widget); indent > 0) {
        // The row's own background under the room left free, then the
        // arrow in its last step, then the cell as ever, further in.
        style->drawPrimitive(QStyle::PE_PanelItemViewItem, &opt, painter, widget);
        const int step = indentStep(widget);
        if (index.data(ListModel::IsDirRole).toBool()) {
            QStyleOptionViewItem branch = opt;
            branch.rect = QRect(opt.rect.left() + indent - step, opt.rect.top(), step, opt.rect.height());
            branch.state |= QStyle::State_Children;
            if (index.data(ListModel::ExpandedRole).toBool())
                branch.state |= QStyle::State_Open;
            style->drawPrimitive(QStyle::PE_IndicatorBranch, &branch, painter, widget);
        }
        opt.rect.setLeft(opt.rect.left() + indent);
    }
    if (index.column() == ListModel::NameColumn) {
        // The style lays out the whole name and centres the line that
        // makes, then draws what fits: a character from a taller font in
        // the part cut off lifted the part that shows. Cut here, so only
        // what is drawn is laid out.
        const int margin = style->pixelMetric(QStyle::PM_FocusFrameHMargin, &opt, widget) + 1;
        const int room = style->subElementRect(QStyle::SE_ItemViewItemText, &opt, widget).width() - 2 * margin;
        opt.text = QFontMetrics(opt.font).elidedText(opt.text, opt.textElideMode, room);
    }
    style->drawControl(QStyle::CE_ItemViewItem, &opt, painter, widget);
}
