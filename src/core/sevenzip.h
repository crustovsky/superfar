// What bsdtar cannot decrypt, 7z can: 7z and rar archives with a
// password (bsdtar does the encrypted zips itself). 7z runs in a child
// like bsdtar (rule 8) and only for an archive bsdtar called encrypted.
// The password goes to its stdin, never on the command line, where
// every process of the user could read it. Internal to core.
#pragma once

#include "core/archive.h"

#include <QByteArray>
#include <QString>
#include <vector>

namespace core::sevenzip {

// An argument list that keeps its bytes alive.
class Args {
public:
    explicit Args(std::vector<QByteArray> args);
    const char* const* argv() const { return argv_.data(); }

private:
    std::vector<QByteArray> args_;
    std::vector<const char*> argv_;
};

Args listArgs(const QByteArray& archive);
// Members below are whole paths; none means all.
Args extractArgs(const QByteArray& archive, const QByteArray& into, const std::vector<QByteArray>& members);

bool installed();
QString notInstalled();

// bsdtar's words for a member it cannot decrypt, in a reason of its own:
// text that holds no name.
bool saysEncrypted(const QByteArray& text);
// The same of what a listing wrote to stderr, where the archive's path
// may be quoted: only bsdtar's own lines count, without that path.
bool listingEncrypted(const QByteArray& err, const QByteArray& archive);
// 7z's reason for a password that did not open it: text that holds no
// name. wrongPassword reads what a listing wrote to stderr; its output
// has the member names, which an archive chooses.
bool saysWrongPassword(const QByteArray& reason);
bool wrongPassword(const QByteArray& err, const QByteArray& archive);

// Parses "7z l -slt -ba": one block of "Key = value" lines per member.
std::vector<ArchiveEntry> parseListing(const QByteArray& output, ArchiveDropped* dropped = nullptr);

} // namespace core::sevenzip
