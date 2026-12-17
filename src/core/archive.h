// Archives as folders without a decoder in the process (rule 8): bsdtar
// lists and extracts in a child. The listing is the parsed output of
// "bsdtar -tvf" run under LC_ALL=C.UTF-8; a tab turns it into a folder view.
#pragma once

#include "core/child.h"
#include "core/location.h"

#include <QByteArray>
#include <QObject>
#include <QString>
#include <memory>
#include <vector>

typedef struct _GError GError;

namespace core {

struct ArchiveEntry {
    QByteArray path;  // inside the archive, no trailing slash
    bool isDir = false;
    bool symlink = false;
    bool executable = false;  // the owner's x bit
    quint64 size = 0;
    qint64 modified = 0;
};

// Members the parser left out because extraction would not put them
// where their path says: bsdtar strips a leading slash and refuses "..".
struct ArchiveDropped {
    int absolute = 0;
    int climbing = 0;
};

// What the preview says about an archive before it is opened.
struct ArchiveSummary {
    quint64 files = 0;    // members that are not folders, links included
    quint64 dirs = 0;     // folders, explicit or implied by a path
    quint64 bytes = 0;    // unpacked
    qint64 newest = 0;    // the latest member time
    int topLevel = 0;     // what extraction puts into the destination
    QByteArray topFolder; // set when that is a single folder
    int symlinks = 0;
    int executables = 0;  // files with the x bit at the top level
};
ArchiveSummary summarizeArchive(const std::vector<ArchiveEntry>& entries);

// By extension: zip, tar and its compressions, 7z, rar, iso, cpio, ar,
// deb, jar and friends.
bool isArchiveName(const QByteArray& name);

// The message for a failed bsdtar spawn: names the package when the
// program is missing, which is the common case.
QString bsdtarError(const GError* error);

// Why an archive with encrypted names cannot be opened even with its
// password: 7z is not installed. Empty when it is.
QString decryptProblem();

// A member name as bsdtar prints it (\\ooo and the C escapes for what
// its locale cannot show) back into the bytes of the name.
QByteArray unescapeName(const QByteArray& text);

// Makes a listed path what extraction would land: leading slashes and
// "./" go. False for one that names nothing or climbs out with "..".
bool cleanMemberPath(QByteArray& path, ArchiveDropped* dropped);

// Parses "bsdtar -tvf" output (C.UTF-8 locale). Lines that do not fit are
// skipped; dropped, when given, counts the members left out on purpose.
// Exposed for tests.
std::vector<ArchiveEntry> parseArchiveListing(const QByteArray& output, int currentYear,
                                              ArchiveDropped* dropped = nullptr);

class ArchiveLister : public QObject {
    Q_OBJECT
public:
    explicit ArchiveLister(QObject* parent = nullptr);
    ~ArchiveLister() override;

    // Local files only: bsdtar needs a path. With a password it is 7z
    // that lists, for an archive whose names are encrypted.
    void start(const Location& archive, quint64 generation, const QByteArray& password = {});
    void cancel();

Q_SIGNALS:
    void listed(quint64 generation, std::vector<core::ArchiveEntry> entries, core::ArchiveDropped dropped);
    void failed(quint64 generation, const QString& message);
    // The names are encrypted; again: the password given is wrong.
    void passwordNeeded(quint64 generation, bool again);

private:
    Child child_{true};  // bsdtar or 7z, killed on cancel
};

} // namespace core
