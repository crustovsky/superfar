#include "core/finder.h"

#include "core/gobject.h"
#include "core/mainthread.h"
#include "core/sort.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QElapsedTimer>
#include <QRegularExpression>
#include <atomic>
#include <cstring>
#include <thread>

namespace core {

namespace {
const char* const kAttributes =
    "standard::name,standard::display-name,standard::type,standard::is-hidden,standard::is-symlink,"
    "standard::size,time::modified,unix::device";
constexpr size_t kBatch = 200;
constexpr size_t kLimit = 20000;
constexpr qint64 kBatchMs = 150;
} // namespace

namespace {

std::optional<quint64> parseSize(const QString& text)
{
    static const QRegularExpression re(QStringLiteral("^(\\d+(?:\\.\\d+)?)([kmgt]?)(?:i?b)?$"),
                                       QRegularExpression::CaseInsensitiveOption);
    const auto m = re.match(text);
    if (!m.hasMatch())
        return std::nullopt;
    double value = m.captured(1).toDouble();
    const QString unit = m.captured(2).toLower();
    for (int i = 0; i <= QStringLiteral("kmgt").indexOf(unit) && !unit.isEmpty(); ++i)
        value *= 1024.0;
    return static_cast<quint64>(value);
}

// An age back from now, or a date (its first second).
std::optional<qint64> parseWhen(const QString& text, qint64 now)
{
    static const QRegularExpression age(QStringLiteral("^(\\d+)([hdwmy])$"), QRegularExpression::CaseInsensitiveOption);
    if (const auto m = age.match(text); m.hasMatch()) {
        static const qint64 hour = 3600;
        const QChar unit = m.captured(2).at(0).toLower();
        const qint64 each = unit == QLatin1Char('h') ? hour
            : unit == QLatin1Char('d')               ? 24 * hour
            : unit == QLatin1Char('w')               ? 7 * 24 * hour
            : unit == QLatin1Char('m')               ? 30 * 24 * hour
                                                     : 365 * 24 * hour;
        return now - m.captured(1).toLongLong() * each;
    }
    const QDate date = QDate::fromString(text, Qt::ISODate);
    if (!date.isValid())
        return std::nullopt;
    return date.startOfDay().toSecsSinceEpoch();
}

// Whether the file holds the text. Read in pieces that overlap by the
// length of what is looked for, so a match across two of them is seen.
bool contains(GFile* file, const QByteArray& needle, bool exact, GCancellable* cancellable)
{
    GPtr<GFileInputStream> in(g_file_read(file, cancellable, nullptr));
    if (!in)
        return false;
    QByteArray buffer(256 * 1024, Qt::Uninitialized);
    qsizetype kept = 0;
    for (;;) {
        const gssize got = g_input_stream_read(G_INPUT_STREAM(in.get()), buffer.data() + kept,
                                               static_cast<gsize>(buffer.size() - kept), cancellable, nullptr);
        if (got <= 0)
            return false;
        const qsizetype have = kept + got;
        if (!exact)
            for (qsizetype i = kept; i < have; ++i) {
                char& ch = buffer.data()[i];
                if (ch >= 'A' && ch <= 'Z')
                    ch = static_cast<char>(ch - 'A' + 'a');
            }
        if (QByteArrayView(buffer.constData(), have).indexOf(needle) >= 0)
            return true;
        kept = std::min<qsizetype>(have, needle.size() - 1);
        std::memmove(buffer.data(), buffer.constData() + have - kept, static_cast<size_t>(kept));
    }
}

} // namespace

FindQuery FindQuery::parse(const QString& line, qint64 nowSecs)
{
    FindQuery q;
    // Words, and a quoted run as one: text:"two words".
    static const QRegularExpression word(QStringLiteral("(?:[^\\s\"]+|\"[^\"]*\")+"));
    QStringList name;
    auto it = word.globalMatch(line);
    while (it.hasNext()) {
        const QString term = it.next().captured(0);
        const QString lower = term.toLower();
        auto bad = [&] { q.error = QCoreApplication::translate("core::Finder", "Find cannot read %1").arg(term); };
        if (lower.startsWith(QLatin1String("size>")) || lower.startsWith(QLatin1String("size<"))) {
            const auto size = parseSize(term.mid(5));
            if (!size)
                bad();
            else
                (term.at(4) == QLatin1Char('>') ? q.largerThan : q.smallerThan) = *size;
        } else if (lower.startsWith(QLatin1String("newer:")) || lower.startsWith(QLatin1String("older:"))) {
            const auto when = parseWhen(term.mid(6), nowSecs);
            if (!when)
                bad();
            else
                (lower.startsWith(QLatin1String("newer")) ? q.newerThan : q.olderThan) = *when;
        } else if (lower.startsWith(QLatin1String("text:"))) {
            QString text = term.mid(5);
            text.remove(QLatin1Char('"'));
            if (text.isEmpty()) {
                bad();
            } else {
                q.textExact = text != text.toLower();
                q.text = text.toUtf8();
            }
        } else {
            name << term;
        }
    }
    q.name = name.join(QLatin1Char(' '));
    return q;
}

bool FindQuery::passes(bool isFile, quint64 size, qint64 modified) const
{
    if (filesOnly() && !isFile)
        return false;
    if ((largerThan && size <= *largerThan) || (smallerThan && size >= *smallerThan))
        return false;
    return !(newerThan && modified < *newerThan) && !(olderThan && modified >= *olderThan);
}

struct Finder::Run {
    Finder* owner;  // main thread only; cleared by cancel()
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    Location root;
    QString pattern;
    quint64 generation;
    Finder::DeviceOf deviceOf;
    GPtr<GCancellable> cancellable{g_cancellable_new()};
    std::thread thread;

    bool cancelled() const { return g_cancellable_is_cancelled(cancellable.get()); }

    void post(std::function<void(Finder*)> fn)
    {
        auto alive = this->alive;
        Finder** ownerRef = &owner;
        postToMain([alive, ownerRef, fn = std::move(fn)] {
            if (*alive && *ownerRef)
                fn(*ownerRef);
        });
    }

    void walk()
    {
        const FindQuery query = FindQuery::parse(pattern, QDateTime::currentSecsSinceEpoch());
        const QString needle = query.name.toCaseFolded();
        struct Dir {
            GPtr<GFile> file;
            QByteArray rel;
            QString relDisplay;
        };
        std::vector<Dir> pending;
        pending.push_back({GPtr<GFile>(G_FILE(g_object_ref(root.gfile()))), QByteArray(), QString()});
        std::vector<Entry> batch;
        quint64 scanned = 0;
        size_t found = 0;
        // The filesystem to stay on is the root's own. Taken from the first
        // subfolder met, a mount point there kept the walk off everything else.
        quint32 device = 0;
        bool haveDevice = false;
        {
            GPtr<GFileInfo> info(g_file_query_info(root.gfile(), G_FILE_ATTRIBUTE_UNIX_DEVICE, G_FILE_QUERY_INFO_NONE,
                                                   cancellable.get(), nullptr));
            if (info && g_file_info_has_attribute(info.get(), G_FILE_ATTRIBUTE_UNIX_DEVICE)) {
                haveDevice = true;
                device = g_file_info_get_attribute_uint32(info.get(), G_FILE_ATTRIBUTE_UNIX_DEVICE);
                if (deviceOf)
                    device = deviceOf(QByteArray(), device);
            }
        }
        QElapsedTimer since;
        since.start();

        auto flush = [&] {
            if (batch.empty())
                return;
            auto entries = std::move(batch);
            batch.clear();
            const quint64 gen = generation;
            post([entries = std::move(entries), gen](Finder* f) mutable { Q_EMIT f->matches(gen, std::move(entries)); });
            since.restart();
        };

        while (!pending.empty() && !cancelled() && found < kLimit) {
            Dir dir = std::move(pending.back());
            pending.pop_back();
            GError* error = nullptr;
            GPtr<GFileEnumerator> en(g_file_enumerate_children(dir.file.get(), kAttributes,
                                                               G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS,
                                                               cancellable.get(), &error));
            if (error)
                g_error_free(error);
            if (!en)
                continue;
            for (;;) {
                GFileInfo* info = nullptr;
                GFile* child = nullptr;
                if (!g_file_enumerator_iterate(en.get(), &info, &child, cancellable.get(), nullptr) || !info)
                    break;
                ++scanned;
                const QByteArray name(g_file_info_get_name(info));
                const char* dn = g_file_info_get_display_name(info);
                const QString display = dn ? QString::fromUtf8(dn) : QString::fromUtf8(name);
                const QByteArray rel = dir.rel.isEmpty() ? name : dir.rel + '/' + name;
                const QString relDisplay = dir.relDisplay.isEmpty() ? display : dir.relDisplay + QLatin1Char('/') + display;
                const GFileType type = g_file_info_get_file_type(info);
                if (type == G_FILE_TYPE_DIRECTORY) {
                    const bool has = g_file_info_has_attribute(info, G_FILE_ATTRIBUTE_UNIX_DEVICE);
                    quint32 dev = has ? g_file_info_get_attribute_uint32(info, G_FILE_ATTRIBUTE_UNIX_DEVICE) : 0;
                    if (has && deviceOf)
                        dev = deviceOf(rel, dev);
                    if (!has || !haveDevice || dev == device)
                        pending.push_back({GPtr<GFile>(G_FILE(g_object_ref(child))), rel, relDisplay});
                }
                const quint64 size = static_cast<quint64>(g_file_info_get_size(info));
                const qint64 modified = static_cast<qint64>(g_file_info_get_attribute_uint64(info, G_FILE_ATTRIBUTE_TIME_MODIFIED));
                // The cheap terms first; a file is read only when the rest holds.
                if (query.error.isEmpty() && (needle.isEmpty() || Finder::nameMatches(display.toCaseFolded(), needle))
                    && query.passes(type == G_FILE_TYPE_REGULAR, size, modified)
                    && (query.text.isEmpty() || contains(child, query.text, query.textExact, cancellable.get()))) {
                    Entry e;
                    e.name = rel;
                    e.display = relDisplay;
                    e.type = type == G_FILE_TYPE_DIRECTORY ? EntryType::Directory
                        : type == G_FILE_TYPE_REGULAR    ? EntryType::File
                        : type == G_FILE_TYPE_SYMBOLIC_LINK ? EntryType::Symlink
                                                            : EntryType::Special;
                    e.hidden = infoIsHidden(info);
                    e.symlink = infoIsSymlink(info);
                    e.size = size;
                    e.modified = modified;
                    computeSortKey(e);
                    batch.push_back(std::move(e));
                    ++found;
                }
                if (batch.size() >= kBatch || (!batch.empty() && since.elapsed() >= kBatchMs))
                    flush();
                if (cancelled() || found >= kLimit)
                    break;
            }
        }
        if (cancelled())
            return;
        flush();
        const quint64 gen = generation;
        post([gen, scanned](Finder* f) { Q_EMIT f->finished(gen, scanned); });
    }
};

Finder::Finder(QObject* parent)
    : QObject(parent)
{
}

Finder::~Finder()
{
    cancel();
}

bool Finder::nameMatches(const QString& hay, const QString& needle)
{
    qsizetype at = 0;
    for (const QChar c : needle) {
        at = hay.indexOf(c, at);
        if (at < 0)
            return false;
        ++at;
    }
    return true;
}

void Finder::start(const Location& root, const QString& pattern, quint64 generation)
{
    cancel();
    if (!root.isValid())
        return;
    run_ = std::make_shared<Run>();
    run_->owner = this;
    run_->root = root;
    run_->pattern = pattern;
    run_->generation = generation;
    run_->deviceOf = deviceOf_;
    std::shared_ptr<Run> run = run_;
    run_->thread = std::thread([run] { run->walk(); });
}

void Finder::cancel()
{
    if (!run_)
        return;
    g_cancellable_cancel(run_->cancellable.get());
    *run_->alive = false;
    run_->owner = nullptr;
    // Let go, not waited for: the worker holds the run and ends at its
    // next entry, but a read on a mount that no longer answers would
    // hold the window with it.
    if (run_->thread.joinable())
        run_->thread.detach();
    run_.reset();
}

} // namespace core
