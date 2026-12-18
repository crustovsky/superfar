// Asynchronous directory listing over GIO. Entries arrive in batches on the
// main thread; the first batch is small so the first paint is early.
// Every signal carries the generation the caller passed to start(), so a
// reply from a superseded load can be dropped by the receiver.
#pragma once

#include "core/entry.h"
#include "core/location.h"

#include <QObject>
#include <functional>
#include <vector>

namespace core {

enum class ListFailure { Other, NotMounted, NotDirectory, NotSupported, Denied };

// One entry as a listing of its folder would give it now, for a row
// that changed in place. ok is false when it is gone or cannot be read.
void queryEntry(const Location& file, std::function<void(bool ok, const Entry& entry)> done);

class Listing : public QObject {
    Q_OBJECT
public:
    explicit Listing(QObject* parent = nullptr);
    ~Listing() override;

    // Cancels any running load and starts a new one.
    void start(const Location& dir, quint64 generation);
    void cancel();
    bool running() const { return job_ != nullptr; }
    // When the local folder listed last had changed last, read before
    // its entries were; 0 for a remote one. See Monitor::watch().
    quint64 stamp() const { return stamp_; }

Q_SIGNALS:
    void batch(quint64 generation, std::vector<core::Entry> entries);
    void finished(quint64 generation);
    void failed(quint64 generation, const QString& message, core::ListFailure why);

private:
    struct Job;
    Job* job_ = nullptr;
    quint64 stamp_ = 0;
};

} // namespace core
