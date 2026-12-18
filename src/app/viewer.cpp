#include "viewer.h"

#include "elidedlabel.h"
#include "highlight.h"
#include "jobs/format.h"

#include <QFontDatabase>
#include <QKeyEvent>
#include <QLabel>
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
    , colours_(new Highlight(config, text_->document()))
    , textFont_(text_->font())
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(title_);
    layout->addWidget(text_, 1);
    layout->addWidget(status_);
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
    status_->setText(tr("Esc closes"));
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
    status_->setText(loaded_ >= size_ ? tr("%1, %2").arg(jobfmt::bytes(size_), hex_ ? tr("hex") : tr("text"))
                                      : tr("%1 of %2 loaded, scroll or PgDown for more")
                                            .arg(jobfmt::bytes(loaded_), jobfmt::bytes(size_)));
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
    if (event->key() == Qt::Key_Escape || event->key() == Qt::Key_F3 || event->key() == Qt::Key_F1) {
        Q_EMIT closed();
        return;
    }
    if (keymap::lookup(event) == keymap::Command::ToggleHighlight) {
        Q_EMIT commandRequested(keymap::Command::ToggleHighlight);
        return;
    }
    QWidget::keyPressEvent(event);
}
