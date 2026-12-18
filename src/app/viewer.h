// The F3 viewer: a read-only text view that loads the file one window
// at a time through core::Reader, so size is no concern (rule 8). A
// window that holds NUL bytes is shown as a hex dump. Esc closes.
// Text that fits the first window whole gets syntax colours from bat
// (highlight.h); larger files and hex dumps stay plain.
//
// It finds text (/ or Ctrl+F, then n and N), goes to a line (: or the Go
// to key; an offset in a hex dump) and wraps long lines (w). What is
// looked for may lie in a part not read yet: the viewer reads on, window
// after window, until it is found or the file ends; Esc stops that.
#pragma once

#include "core/location.h"
#include "core/reader.h"
#include "keymap.h"

#include <QFont>
#include <QStringDecoder>
#include <QWidget>

class Config;
class Highlight;
class QLabel;
class QLineEdit;
class QPlainTextEdit;

class Viewer : public QWidget {
    Q_OBJECT
public:
    explicit Viewer(Config* config, QWidget* parent = nullptr);

    void open(const core::Location& file);
    // Shows text that is not a file, such as the help.
    void showText(const QString& title, const QString& text);
    void clear();
    // The colours again: the switch was flipped, or the theme changed.
    void rehighlight();
    // What the keys do, for the window's tests: find sets the text looked
    // for and goes to its next match, findNext goes on from there.
    void find(const QString& text);
    void findNext(bool forward);
    void goToLine(qint64 line);  // from 1; in a hex dump the line of that offset
    bool isSeeking() const { return seeking_ != Seek::None; }

Q_SIGNALS:
    void closed();
    void commandRequested(keymap::Command command);  // a key that is the window's

protected:
    void keyPressEvent(QKeyEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
    void changeEvent(QEvent* event) override;

private:
    void loadMore();
    void onData(quint64 offset, const QByteArray& bytes);
    void updateStatus();
    enum class Seek : quint8 { None, Text, Line };
    void ask(Seek what);
    void answered(bool forward);
    void seek();  // on with what is being looked for, after more was read
    void say(const QString& message);
    static QString hexDump(quint64 offset, const QByteArray& bytes);

    core::Reader* reader_;
    QLabel* title_;
    QPlainTextEdit* text_;
    QLabel* status_;
    QLineEdit* ask_;  // what to find or the line to go to, in the status row
    Highlight* colours_;
    QFont textFont_;    // the application's, for a file shown as text
    QByteArray whole_;  // the file, when it fits the first window as text
    QByteArray name_;
    quint64 size_ = 0;
    quint64 loaded_ = 0;
    QStringDecoder decoder_{QStringDecoder::Utf8};  // carries a character cut by a window's end
    QString pattern_;
    qint64 line_ = 0;
    int seekFrom_ = 0;  // where in the document the search goes on
    Seek asking_ = Seek::None;
    Seek seeking_ = Seek::None;  // looked for in what is still to be read
    bool hex_ = false;
    bool loading_ = false;
};
