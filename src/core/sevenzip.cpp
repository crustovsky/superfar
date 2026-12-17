#include "core/sevenzip.h"

#include <QDateTime>
#include <QStandardPaths>

namespace core::sevenzip {

Args::Args(std::vector<QByteArray> args)
    : args_(std::move(args))
{
    argv_.reserve(args_.size() + 1);
    for (const QByteArray& a : args_)
        argv_.push_back(a.constData());
    argv_.push_back(nullptr);
}

Args listArgs(const QByteArray& archive)
{
    return Args({"7z", "l", "-slt", "-ba", "--", archive});
}

Args extractArgs(const QByteArray& archive, const QByteArray& into, const std::vector<QByteArray>& members)
{
    // -bb1 names each member as it is written, -bse1 puts the errors
    // among them, -spd takes a * in a name for itself.
    std::vector<QByteArray> args = {"7z", "x", "-y", "-spd", "-bb1", "-bsp0", "-bse1", "-o" + into, "--", archive};
    args.insert(args.end(), members.begin(), members.end());
    return Args(std::move(args));
}

bool installed()
{
    return !QStandardPaths::findExecutable(QStringLiteral("7z")).isEmpty();
}

QString notInstalled()
{
    return QStringLiteral("7z is not installed (package 7zip); this encrypted archive cannot be opened without it");
}

bool saysEncrypted(const QByteArray& text)
{
    return text.toLower().contains("encrypt");
}

bool wrongPassword(const QByteArray& text)
{
    return text.contains("Wrong password?");
}

std::vector<ArchiveEntry> parseListing(const QByteArray& output, ArchiveDropped* dropped)
{
    std::vector<ArchiveEntry> out;
    ArchiveEntry e;
    const auto finish = [&] {
        if (!e.path.isEmpty() && cleanMemberPath(e.path, dropped))
            out.push_back(e);
        e = {};
    };
    for (const QByteArray& line : output.split('\n')) {
        const auto eq = line.indexOf(" = ");
        if (eq < 0)
            continue;
        const QByteArray key = line.left(eq);
        const QByteArray value = line.mid(eq + 3);
        if (key == "Path") {
            finish();
            e.path = value;
        } else if (key == "Folder") {
            e.isDir = e.isDir || value == "+";
        } else if (key == "Size") {
            e.size = value.toULongLong();
        } else if (key == "Modified") {
            const QDateTime when = QDateTime::fromString(QString::fromLatin1(value.left(19)), QStringLiteral("yyyy-MM-dd HH:mm:ss"));
            e.modified = when.isValid() ? when.toSecsSinceEpoch() : 0;
        } else if (key == "Attributes") {
            // "D drwxr-xr-x", "A -rw-r--r--", or the letters alone.
            const QByteArray mode = value.mid(value.lastIndexOf(' ') + 1);
            const bool unixMode = mode.size() == 10;
            e.isDir = e.isDir || value.startsWith('D');
            e.symlink = unixMode && mode[0] == 'l';
            e.executable = unixMode && !e.isDir && (mode[3] == 'x' || mode[3] == 's');
        } else if (key == "Symbolic Link") {
            e.symlink = e.symlink || !value.isEmpty();
        }
    }
    finish();
    return out;
}

} // namespace core::sevenzip
