#include "viewer.h"

#include "elidedlabel.h"
#include "highlight.h"
#include "jobs/format.h"

#include <QFontDatabase>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QScrollBar>
#include <QTextCursor>
#include <QVBoxLayout>
#include <QWheelEvent>

namespace {
constexpr quint32 kWindow = 1024 * 1024;
}

Viewer::Viewer(Config* config, QWidget* parent)
    : QWidget(parent)
    , reader_(new core::Reader(this))
    , title_(new ElidedLabel(this))
    , text_(new QPlainTextEdit(this))
    , status_(new QLabel(this))
    , ask_(new QLineEdit(this))
    , colours_(new Highlight(config, text_->document()))
    , textFont_(text_->font())
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(title_);
    layout->addWidget(text_, 1);
    auto* bottom = new QHBoxLayout;
    bottom->setContentsMargins(0, 0, 0, 0);
    bottom->addWidget(status_, 1);
    bottom->addWidget(ask_, 1);
    layout->addLayout(bottom);
    ask_->hide();
    ask_->installEventFilter(this);
    title_->setContentsMargins(4, 2, 4, 2);
    status_->setContentsMargins(4, 2, 4, 2);
    text_->setReadOnly(true);
    text_->setLineWrapMode(QPlainTextEdit::NoWrap);
    text_->setUndoRedoEnabled(false);
    text_->installEventFilter(this);
    text_->viewport()->installEventFilter(this);
    setFocusProxy(text_);

    connect(reader_, &core::Reader::opened, this, [this](quint64 size) {
        size_ = size;
        loadMore();
    });
    connect(reader_, &core::Reader::data, this, &Viewer::onData);
    connect(reader_, &core::Reader::failed, this, [this](const QString& m) { status_->setText(m); });
    connect(text_->verticalScrollBar(), &QScrollBar::valueChanged, this, [this](int value) {
        if (value >= text_->verticalScrollBar()->maximum() - 2)
            loadMore();
    });
    // A file of few lines has no further down to scroll: the end of a
    // long line asks for more too.
    connect(text_->horizontalScrollBar(), &QScrollBar::valueChanged, this, [this](int value) {
        if (value > 0 && value >= text_->horizontalScrollBar()->maximum() - 2)
            loadMore();
    });
}

// Going down at the bottom moves no scroll bar, least of all in a file
// that is one line (minified JSON): the key or the wheel itself asks for
// the next window. The event goes on to the text view as it was.
bool Viewer::eventFilter(QObject* watched, QEvent* event)
{
    if (event->type() == QEvent::KeyPress && watched == ask_) {
        const auto* key = static_cast<QKeyEvent*>(event);
        if (key->key() == Qt::Key_Escape) {
            ask_->hide();
            text_->setFocus();
            return true;
        }
        if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) {
            answered(!(key->modifiers() & Qt::ShiftModifier));  // Shift+Enter: the one before
            return true;
        }
        return QWidget::eventFilter(watched, event);
    }
    bool down = false;
    if (event->type() == QEvent::KeyPress && watched == text_) {
        const int key = static_cast<QKeyEvent*>(event)->key();
        down = key == Qt::Key_PageDown || key == Qt::Key_Down || key == Qt::Key_End || key == Qt::Key_Space;
    } else if (event->type() == QEvent::Wheel && watched == text_->viewport()) {
        down = static_cast<QWheelEvent*>(event)->angleDelta().y() < 0;
    }
    const QScrollBar* bar = text_->verticalScrollBar();
    if (down && bar->value() >= bar->maximum() - 2)
        loadMore();
    return QWidget::eventFilter(watched, event);
}

void Viewer::open(const core::Location& file)
{
    clear();
    title_->setText(file.displayPath());
    name_ = file.basename();
    reader_->open(file);
}

void Viewer::showText(const QString& title, const QString& text)
{
    clear();
    title_->setText(title);
    // The help is a table made with spaces.
    text_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    text_->setPlainText(text);
    status_->setText(tr("Esc closes; / finds"));
}

void Viewer::clear()
{
    reader_->close();
    colours_->clear();
    whole_.clear();
    name_.clear();
    text_->clear();
    text_->setFont(textFont_);
    size_ = loaded_ = 0;
    hex_ = loading_ = false;
    seeking_ = asking_ = Seek::None;
    ask_->hide();
    decoder_ = QStringDecoder(QStringDecoder::Utf8);
    status_->clear();
}

void Viewer::loadMore()
{
    if (loading_ || !reader_->isOpen() || loaded_ >= size_)
        return;
    loading_ = true;
    reader_->read(loaded_, kWindow);
}

void Viewer::onData(quint64 offset, const QByteArray& bytes)
{
    loading_ = false;
    if (offset != loaded_)
        return;
    if (loaded_ == 0) {
        hex_ = bytes.contains('\0');
        if (hex_)  // columns made with spaces
            text_->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    }
    loaded_ += static_cast<quint64>(bytes.size());
    // The decoder keeps the bytes of a character that a window cuts in two
    // and gives the character with the next one.
    const QString chunk = hex_ ? hexDump(offset, bytes) : QString(decoder_(bytes));
    QTextCursor cursor(text_->document());
    cursor.movePosition(QTextCursor::End);
    cursor.insertText(chunk);
    updateStatus();
    if (bytes.isEmpty())
        loaded_ = size_;  // short read: treat as the end
    // The whole file in one window, as text: bat can colour it.
    if (offset == 0 && !hex_ && static_cast<quint64>(bytes.size()) == size_) {
        whole_ = bytes;
        rehighlight();
    }
    if (seeking_ != Seek::None)
        seek();
}

void Viewer::ask(Seek what)
{
    asking_ = what;
    ask_->setPlaceholderText(what == Seek::Text ? tr("Find; Enter the next, Shift+Enter the one before")
                             : hex_             ? tr("Offset, in hex")
                                                : tr("Line"));
    ask_->setText(what == Seek::Text ? pattern_ : QString());
    ask_->selectAll();
    ask_->show();
    ask_->setFocus();
}

void Viewer::answered(bool forward)
{
    const QString text = ask_->text();
    ask_->hide();
    text_->setFocus();
    if (text.isEmpty())
        return;
    if (asking_ == Seek::Text) {
        pattern_ = text;
        findNext(forward);
        return;
    }
    bool ok = false;
    const qint64 number = hex_ ? text.toLongLong(&ok, 16) / 16 + 1 : text.toLongLong(&ok);
    if (ok && number >= 1)
        goToLine(number);
    else
        say(hex_ ? tr("Not an offset: %1").arg(text) : tr("Not a line number: %1").arg(text));
}

void Viewer::say(const QString& message)
{
    status_->setText(message);
}

void Viewer::find(const QString& text)
{
    pattern_ = text;
    findNext(true);
}

void Viewer::findNext(bool forward)
{
    if (pattern_.isEmpty()) {
        ask(Seek::Text);
        return;
    }
    // As less does it: capitals in what is looked for make case count.
    QTextDocument::FindFlags flags;
    if (pattern_ != pattern_.toLower())
        flags |= QTextDocument::FindCaseSensitively;
    if (!forward)
        flags |= QTextDocument::FindBackward;
    // On from the match the cursor holds; without one, from the top of
    // what is on screen (the cursor itself rides at the end of what is
    // read, where each window is added).
    const QTextCursor here = text_->textCursor();
    const int top = text_->cursorForPosition(QPoint(0, 0)).position();
    const int from = seeking_ == Seek::Text ? seekFrom_
        : !here.hasSelection()              ? top
        : forward                           ? here.selectionEnd()
                                            : here.selectionStart();
    QTextCursor found = text_->document()->find(pattern_, from, flags);
    const bool more = reader_->isOpen() && loaded_ < size_;
    if (found.isNull() && forward && more) {
        // Further on, in what is not read yet. A match may begin in the
        // last characters of this window and end in the next.
        seeking_ = Seek::Text;
        seekFrom_ = std::max(from, static_cast<int>(text_->document()->characterCount() - pattern_.size()));
        say(tr("Looking for %1: %2 of %3 read, Esc stops").arg(pattern_, jobfmt::bytes(loaded_), jobfmt::bytes(size_)));
        loadMore();
        return;
    }
    const bool searched = seeking_ == Seek::Text;
    seeking_ = Seek::None;
    QString note;
    if (found.isNull()) {
        // Round the end, once.
        QTextCursor edge(text_->document());
        edge.movePosition(forward ? QTextCursor::Start : QTextCursor::End);
        found = text_->document()->find(pattern_, edge, flags);
        if (found.isNull()) {
            updateStatus();
            say(tr("Not found: %1").arg(pattern_));
            return;
        }
        note = forward ? tr("Past the end: back at the first %1").arg(pattern_)
                       : more ? tr("Past the start: the last %1 in what is read").arg(pattern_)
                              : tr("Past the start: at the last %1").arg(pattern_);
    }
    text_->setTextCursor(found);
    text_->centerCursor();
    if (searched || !note.isEmpty())
        updateStatus();
    if (!note.isEmpty())
        say(note);
}

void Viewer::goToLine(qint64 line)
{
    QTextDocument* doc = text_->document();
    // The last block of what is read so far may be half a line.
    if (line >= doc->blockCount() && reader_->isOpen() && loaded_ < size_) {
        seeking_ = Seek::Line;
        line_ = line;
        say(tr("Going to line %1: %2 of %3 read, Esc stops").arg(line).arg(jobfmt::bytes(loaded_), jobfmt::bytes(size_)));
        loadMore();
        return;
    }
    seeking_ = Seek::None;
    updateStatus();
    const qint64 last = doc->blockCount();
    if (line > last)
        say(tr("%1 lines: at the last").arg(last));
    QTextCursor cursor(doc->findBlockByNumber(static_cast<int>(std::min(line, last) - 1)));
    text_->setTextCursor(cursor);
    text_->centerCursor();
}

void Viewer::seek()
{
    if (seeking_ == Seek::Text)
        findNext(true);
    else if (seeking_ == Seek::Line)
        goToLine(line_);
}

void Viewer::rehighlight()
{
    colours_->highlight(whole_, name_, text_->palette().color(QPalette::Base).lightness() < 128);
}

void Viewer::changeEvent(QEvent* event)
{
    QWidget::changeEvent(event);
    // A dark theme's colours do not read on a light one. Once the
    // event has gone round: the text view gets its palette after us.
    if (event->type() == QEvent::PaletteChange && !whole_.isEmpty())
        QMetaObject::invokeMethod(this, &Viewer::rehighlight, Qt::QueuedConnection);
}

void Viewer::updateStatus()
{
    if (seeking_ != Seek::None)
        return;  // the line says what is looked for
    if (!reader_->isOpen() && size_ == 0) {
        status_->setText(tr("Esc closes; / finds"));  // text that is not a file
        return;
    }
    const QString keys = tr("/ find, : line, w wrap");
    status_->setText(loaded_ >= size_ ? tr("%1, %2; %3").arg(jobfmt::bytes(size_), hex_ ? tr("hex") : tr("text"), keys)
                                      : tr("%1 of %2 loaded, scroll or PgDown for more; %3")
                                            .arg(jobfmt::bytes(loaded_), jobfmt::bytes(size_), keys));
}

QString Viewer::hexDump(quint64 offset, const QByteArray& bytes)
{
    QString out;
    out.reserve(bytes.size() * 4);
    for (qsizetype at = 0; at < bytes.size(); at += 16) {
        out += QStringLiteral("%1  ").arg(offset + static_cast<quint64>(at), 8, 16, QLatin1Char('0'));
        QString ascii;
        for (qsizetype i = 0; i < 16; ++i) {
            if (at + i < bytes.size()) {
                const auto b = static_cast<unsigned char>(bytes.at(at + i));
                out += QStringLiteral("%1 ").arg(b, 2, 16, QLatin1Char('0'));
                ascii += b >= 32 && b < 127 ? QChar(b) : QLatin1Char('.');
            } else {
                out += QStringLiteral("   ");
            }
            if (i == 7)
                out += QLatin1Char(' ');
        }
        out += QStringLiteral(" |%1|\n").arg(ascii);
    }
    return out;
}

void Viewer::keyPressEvent(QKeyEvent* event)
{
    if (event->key() == Qt::Key_Escape && seeking_ != Seek::None) {
        seeking_ = Seek::None;  // reading on for a match: stop, stay open
        updateStatus();
        return;
    }
    if (event->key() == Qt::Key_Escape || event->key() == Qt::Key_F3 || event->key() == Qt::Key_F1) {
        Q_EMIT closed();
        return;
    }
    // The window's Find and Go to mean the text's here.
    const keymap::Command command = keymap::lookup(event);
    if (command == keymap::Command::ToggleHighlight) {
        Q_EMIT commandRequested(keymap::Command::ToggleHighlight);
        return;
    }
    const bool ctrl = event->modifiers() & Qt::ControlModifier;
    const QString typed = ctrl || (event->modifiers() & Qt::AltModifier) ? QString() : event->text();
    if (command == keymap::Command::Find || typed == QLatin1String("/") || (ctrl && event->key() == Qt::Key_F)) {
        ask(Seek::Text);
        return;
    }
    if (command == keymap::Command::GoTo || typed == QLatin1String(":")) {
        ask(Seek::Line);
        return;
    }
    if (typed.compare(QLatin1String("n"), Qt::CaseInsensitive) == 0) {
        findNext(typed == QLatin1String("n") && !(event->modifiers() & Qt::ShiftModifier));
        return;
    }
    if (typed == QLatin1String("w")) {
        const bool wrap = text_->lineWrapMode() == QPlainTextEdit::NoWrap;
        text_->setLineWrapMode(wrap ? QPlainTextEdit::WidgetWidth : QPlainTextEdit::NoWrap);
        say(wrap ? tr("Long lines wrap") : tr("Long lines run on"));
        return;
    }
    QWidget::keyPressEvent(event);
}
