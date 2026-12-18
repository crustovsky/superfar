// Small one-shot operations that are not worth a job.
#pragma once

#include "core/location.h"
#include "core/unixattrs.h"

#include <QString>
#include <QStringList>
#include <functional>
#include <vector>

namespace core {

// Creates the directory; done() runs on the main thread with an empty
// message on success.
void makeDirectory(const Location& dir, std::function<void(const QString& error)> done);

// What a New folder line names: several folders apart by ';', each a
// name or a path below the folder ("a; b/c; \"x;y\""). Double quotes
// keep a ';' in a name, and two of them are one in it. Spaces round a name and slashes at its ends go;
// "." and ".." are no names and end up in refused.
std::vector<QByteArray> folderNames(const QString& line, QStringList* refused = nullptr);

struct MadeFolders {
    std::vector<Location> made;  // the topmost new ones: what an undo takes back
    QStringList errors;          // "name: reason" for each that could not be
};
// Makes each path below dir with the folders on its way; one that is
// there already is used on the way and an error at the end of a path.
// done() runs on the main thread when all are through.
void makeDirectories(const Location& dir, const std::vector<QByteArray>& paths,
                     std::function<void(const MadeFolders&)> done);

// Creates an empty file; fails if it exists.
void createFile(const Location& file, std::function<void(const QString& error)> done);

// Sets the mode bits named by mask from mode and leaves the file's
// others as they are: with the mask 0777, read, write and execute
// change while setuid, setgid and sticky stay.
// A link is left alone (and says so) unless followLinks asks for its
// target, which is what a list row over a link shows.
void setMode(const Location& file, quint32 mode, quint32 mask, std::function<void(const QString& error)> done,
             bool followLinks = false);
// Sets the owner, the group, or both. Without followLinks a link
// itself changes hands, not its target.
void setOwner(const Location& file, const OwnerChange& owner, std::function<void(const QString& error)> done,
              bool followLinks = false);
// The mode a file gets: its old bits outside the mask, the new inside.
constexpr quint32 mergedMode(quint32 old, quint32 mode, quint32 mask)
{
    return (old & 07777 & ~mask) | (mode & mask);
}

// A sibling name that does not exist yet: "name (2).ext", "name (3).ext"
// and so on. Synchronous; for job workers answering a Rename.
Location uniqueSibling(const Location& file);

// Renames in place. done() gets the name the filesystem actually used,
// raw and for display.
void renameEntry(const Location& file, const QString& newName,
                 std::function<void(const QString& error, const QByteArray& actualName,
                                    const QString& display)> done);

} // namespace core
