// Find in tree: walks a folder on a worker thread and reports entries
// whose name matches the pattern as a case-insensitive subsequence.
// The pattern may hold terms beside the name (FindQuery): a size, an
// age or a date, text the file contains. Each
// result's name is its path relative to the root, so a tab can treat the
// results like a folder listing (root.child(name) is the item). Never
// follows symlinks, never leaves the root's device.
#pragma once

#include "core/entry.h"
#include "core/location.h"

#include <QObject>
#include <QString>
#include <functional>
#include <optional>
#include <memory>
#include <vector>

namespace core {

// What a Find line asks for. Terms, in any order, all of which hold:
//   size>10M  size<4k        files by size; k, M, G, T, 1024 based
//   newer:7d  older:1y       by modification time: an age (h, d, w, m of
//   newer:2026-12-01         30 days, y) or a date
//   text:word text:"a b"     files that contain the text; small letters
//                            match capitals too (a to z), a capital in
//                            it makes case count
// What is left is the name; empty, every entry that passes is a match.
struct FindQuery {
    QString name;
    std::optional<quint64> largerThan, smallerThan;
    std::optional<qint64> newerThan, olderThan;  // seconds since the epoch
    QByteArray text;
    bool textExact = false;
    QString error;  // a term that could not be read; nothing is searched

    static FindQuery parse(const QString& line, qint64 nowSecs);
    // Size and content are a file's: with either, folders do not match.
    bool filesOnly() const { return largerThan || smallerThan || !text.isEmpty(); }
    // Whether an entry passes the size and time terms.
    bool passes(bool isFile, quint64 size, qint64 modified) const;
};

class Finder : public QObject {
    Q_OBJECT
public:
    explicit Finder(QObject* parent = nullptr);
    ~Finder() override;

    void start(const Location& root, const QString& pattern, quint64 generation);
    void cancel();
    bool running() const { return run_ != nullptr; }

    // The device a folder is taken to be on: its path relative to the root
    // (empty for the root) and the one GIO gave. For tests, which cannot
    // mount; called on the worker.
    using DeviceOf = std::function<quint32(const QByteArray& rel, quint32 real)>;
    void setDeviceOf(DeviceOf fn) { deviceOf_ = std::move(fn); }

    // True when needle is a subsequence of hay, both case-folded.
    static bool nameMatches(const QString& hay, const QString& needle);

Q_SIGNALS:
    void matches(quint64 generation, std::vector<core::Entry> entries);
    void finished(quint64 generation, quint64 scanned);

private:
    struct Run;
    DeviceOf deviceOf_;
    std::shared_ptr<Run> run_;
};

} // namespace core
