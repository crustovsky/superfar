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

bool packs(const QByteArray& archive)
{
    const QByteArray lower = archive.toLower();
    return lower.endsWith(".zip") || lower.endsWith(".7z");
}

Args packArgs(const QByteArray& archive, const std::vector<QByteArray>& names, bool best)
{
    // -p alone asks; -bb1 names each file as it goes in, -bse1 puts the
    // errors among them; -spd and -- make every name a name.
    std::vector<QByteArray> args = {"7z", "a", "-p", "-bb1", "-bsp0", "-bse1", "-spd", "-scsUTF-8"};
    if (archive.toLower().endsWith(".zip")) {
        args.push_back("-tzip");
        args.push_back("-mem=AES256");
    } else {
        args.push_back("-t7z");
        args.push_back("-mhe=on");
    }
    if (best)
        args.push_back("-mx=9");
    args.push_back("--");
    args.push_back(archive);
    args.insert(args.end(), names.begin(), names.end());
    return Args(std::move(args));
}

QString notInstalled()
{
    return QStringLiteral("7z is not installed (package 7zip); this encrypted archive cannot be opened without it");
}

bool saysEncrypted(const QByteArray& text)
{
    return text.toLower().contains("encrypt");
}

bool listingEncrypted(const QByteArray& err, const QByteArray& archive)
{
    for (QByteArray line : err.split('\n')) {
        if (!line.startsWith("bsdtar: "))
            continue;
        if (!archive.isEmpty())
            line.replace(archive, "");
        if (saysEncrypted(line))
            return true;
    }
    return false;
}

bool saysWrongPassword(const QByteArray& reason)
{
    return reason.trimmed().endsWith("Wrong password?");
}

// "ERROR: archive : Cannot open encrypted archive. Wrong password?", or
// "ERROR: archive" and the reason on the next line.
bool wrongPassword(const QByteArray& err, const QByteArray& archive)
{
    bool reasonFollows = false;
    for (const QByteArray& raw : err.split('\n')) {
        const QByteArray line = raw.trimmed();
        if (line.isEmpty())
            continue;
        if (reasonFollows && saysWrongPassword(line))
            return true;
        reasonFollows = false;
        if (!line.startsWith("ERROR: "))
            continue;
        QByteArray text = line.mid(7);
        if (!archive.isEmpty())
            text.replace(archive, "");
        if (saysWrongPassword(text))
            return true;
        reasonFollows = !text.contains(" : ");
    }
    return false;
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
