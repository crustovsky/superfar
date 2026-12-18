// Jobs and the monitor against a real temp directory.
#include "core/listing.h"
#include "core/admin.h"
#include "core/archive.h"
#include "core/fileops.h"
#include "core/jobs/attributes.h"
#include "core/jobs/extract.h"
#include "core/jobs/link.h"
#include "core/jobs/pack.h"
#include "core/jobs/queue.h"
#include "core/jobs/remove.h"
#include "core/jobs/transfer.h"
#include "core/jobs/undo.h"
#include "core/trash.h"
#include "core/location.h"
#include "core/monitor.h"

#include <QDateTime>
#include <QFileInfo>
#include <QScopeGuard>
#include <QSet>
#include <functional>
#include <QDir>
#include <QFile>
#include <QSignalSpy>
#include <QProcess>
#include <QScopeGuard>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

#include <fcntl.h>
#include <sys/resource.h>
#include <csignal>
#include <sys/stat.h>
#include <unistd.h>

namespace {

void write(const QString& path, const QByteArray& content)
{
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(content);
}

QByteArray read(const QString& path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return f.readAll();
}

core::Location loc(const QString& path)
{
    return core::Location::fromPath(QFile::encodeName(path));
}

void runJob(core::Job& job)
{
    QSignalSpy done(&job, &core::Job::finished);
    job.start();
    while (done.isEmpty())
        QTest::qWait(5);
}

// a tree: root/a.txt, root/sub/b.txt, root/sub/deep/c.txt, root/link -> a.txt
void makeTree(const QString& root)
{
    QVERIFY(QDir().mkpath(root + "/sub/deep"));
    write(root + "/a.txt", "aaa");
    write(root + "/sub/b.txt", "bbbb");
    write(root + "/sub/deep/c.txt", "c");
    QVERIFY(QFile::link("a.txt", root + "/link"));
}

// Takes an entry back and returns the entry for the other direction.
core::UndoEntry takeBack(core::UndoEntry entry, size_t expectLog = 0, bool redo = false)
{
    core::UndoJob job(std::move(entry), redo);
    job.setUnattended(true);
    runJob(job);
    [&] { QCOMPARE(job.log().size(), expectLog); }();
    return {job.what(), std::move(job.undoItems())};
}

core::UndoEntry entryOf(core::Job& job)
{
    return {QStringLiteral("test"), std::move(job.undoItems())};
}

} // namespace

class JobsTest : public QObject {
    Q_OBJECT
private Q_SLOTS:
    void createAndRename();
    void copyTree();
    void packArchive();
    void attributesOfATree();
    void attributesRefusedAndLogged();
    void copyIntoItself();
    void moveSameFilesystem();
    void conflictAnswers();
    void unattendedSkipsAndLogs();
    void abortMidway();
    void removePermanent();
    void trashOrDelete();
    void monitor();
    void monitorSeesWhatCameBefore();
    void monitorTellsWritingFromListing();
    void mkdir();
    void mkdirSeveral();
    void undoStack();
    void undoCopy();
    void undoCopyIntoExistingFolder();
    void undoMove();
    void undoMoveAcrossFilesystems();
    void undoTrash();
    void restoreFromATrashFolder();
    void linksToItems();
    void packWithAPassword();
    void trashAsTheBackendShowsIt();
    void undoOverwrite();
    void overwriteWithoutTrash();
    void undoLeavesChangedItems();
    void undoWhereThereIsNoTrash();
    void undoAttributes();
    void undoSingleOperations();
    void undoPackAndExtract();
    void extractAsksLikeACopy();
    void extractWholeArchive();
    void extractEncrypted();
    void extractEncrypted_data();
    void wrongPasswordTheZipTakes();
    void extractLiteralNames();
    void packSkipPauseAndFailure();
    void deleteForAllStillReports();
    void sameFileByAnotherPath();
    void stoppedCopyLeavesNothing();
    void extractMergesAndKeepsModes();
    void extractSkipPauseAbort();
    void undoOfAnAbortedJob();
    void permanentDeleteRecordsNothing();
    void queuedJobsWaitTheirTurn();
    void deniedItemsOfferAdministrator();
};

void JobsTest::copyIntoItself()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString root = tmp.path() + "/root";
    makeTree(root);
    // A folder into its own subfolder: refused, nothing created.
    core::TransferJob into({loc(root)}, loc(root + "/sub"), false);
    into.setUnattended(true);
    runJob(into);
    QCOMPARE(into.log().size(), 1u);
    QVERIFY(!QFile::exists(root + "/sub/root"));
    // A folder into its own parent is the folder onto itself: refused, intact.
    core::TransferJob onto({loc(root)}, loc(tmp.path()), false);
    onto.setUnattended(true);
    runJob(onto);
    QCOMPARE(onto.log().size(), 1u);
    QCOMPARE(read(root + "/a.txt"), QByteArray("aaa"));
    // A file onto itself likewise.
    core::TransferJob file({loc(root + "/a.txt")}, loc(root), false);
    file.setUnattended(true);
    runJob(file);
    QCOMPARE(file.log().size(), 1u);
    QCOMPARE(read(root + "/a.txt"), QByteArray("aaa"));
    // Moving onto itself is refused the same way.
    core::TransferJob mv({loc(root)}, loc(tmp.path()), true);
    mv.setUnattended(true);
    runJob(mv);
    QCOMPARE(mv.log().size(), 1u);
    QCOMPARE(read(root + "/sub/b.txt"), QByteArray("bbbb"));
}

void JobsTest::copyTree()
{
    QTemporaryDir tmp;
    makeTree(tmp.path() + "/src");
    QVERIFY(QDir().mkpath(tmp.path() + "/dst"));

    core::TransferJob job({loc(tmp.path() + "/src")}, loc(tmp.path() + "/dst"), false);
    core::JobProgress last;
    connect(&job, &core::Job::progress, [&](const core::JobProgress& p) { last = p; });
    runJob(job);

    QVERIFY(!job.aborted());
    QVERIFY(job.log().empty());
    QCOMPARE(read(tmp.path() + "/dst/src/a.txt"), QByteArray("aaa"));
    QCOMPARE(read(tmp.path() + "/dst/src/sub/deep/c.txt"), QByteArray("c"));
    QVERIFY(QFileInfo(tmp.path() + "/dst/src/link").isSymLink());  // the link, not the target
    QCOMPARE(last.phase, core::JobProgress::Phase::Done);
    QCOMPARE(last.itemsTotal, 7u);  // src, a, link, sub, b, deep, c
    QCOMPARE(last.itemsDone, last.itemsTotal);
    QCOMPARE(last.bytesTotal, 13u);  // 3 + 4 + 1, plus the link's own 5 bytes
    QVERIFY(QFile::exists(tmp.path() + "/src/a.txt"));  // copy leaves the source
}

void JobsTest::moveSameFilesystem()
{
    QTemporaryDir tmp;
    makeTree(tmp.path() + "/src");
    QVERIFY(QDir().mkpath(tmp.path() + "/dst"));

    core::TransferJob job({loc(tmp.path() + "/src")}, loc(tmp.path() + "/dst"), true);
    runJob(job);

    QVERIFY(!job.aborted());
    QVERIFY(!QFile::exists(tmp.path() + "/src"));
    QCOMPARE(read(tmp.path() + "/dst/src/sub/b.txt"), QByteArray("bbbb"));
}

void JobsTest::conflictAnswers()
{
    QTemporaryDir tmp;
    QVERIFY(QDir().mkpath(tmp.path() + "/dst"));
    write(tmp.path() + "/f.txt", "new");
    write(tmp.path() + "/dst/f.txt", "old");

    int asked = 0;
    core::Conflict seen;
    auto copyWith = [&](core::ConflictAction action) -> size_t {
        core::TransferJob job({loc(tmp.path() + "/f.txt")}, loc(tmp.path() + "/dst"), false);
        connect(&job, &core::Job::conflict, [&](const core::Conflict& c) {
            ++asked;
            seen = c;
            job.answerConflict(action, false);
        });
        runJob(job);
        return job.log().size();
    };

    QCOMPARE(copyWith(core::ConflictAction::Skip), 1u);
    QCOMPARE(asked, 1);
    QCOMPARE(seen.name, QStringLiteral("f.txt"));
    QCOMPARE(seen.sourceSize, 3u);
    QCOMPARE(read(tmp.path() + "/dst/f.txt"), QByteArray("old"));

    QCOMPARE(copyWith(core::ConflictAction::Rename), 0u);
    QCOMPARE(read(tmp.path() + "/dst/f (2).txt"), QByteArray("new"));

    QCOMPARE(copyWith(core::ConflictAction::Overwrite), 0u);
    QCOMPARE(read(tmp.path() + "/dst/f.txt"), QByteArray("new"));
}

void JobsTest::unattendedSkipsAndLogs()
{
    QTemporaryDir tmp;
    QVERIFY(QDir().mkpath(tmp.path() + "/dst"));
    write(tmp.path() + "/f.txt", "new");
    write(tmp.path() + "/dst/f.txt", "old");

    core::TransferJob job({loc(tmp.path() + "/f.txt")}, loc(tmp.path() + "/dst"), false);
    job.setUnattended(true);
    QSignalSpy asked(&job, &core::Job::conflict);
    runJob(job);
    QVERIFY(asked.isEmpty());
    QCOMPARE(job.log().size(), 1u);
    QCOMPARE(job.log().front().kind, core::LogEntry::Kind::Skipped);
    QCOMPARE(read(tmp.path() + "/dst/f.txt"), QByteArray("old"));
}

void JobsTest::abortMidway()
{
    QTemporaryDir tmp;
    QVERIFY(QDir().mkpath(tmp.path() + "/dst"));
    for (int i = 0; i < 300; ++i)
        write(tmp.path() + QString("/f%1").arg(i), QByteArray(1024, 'x'));
    std::vector<core::Location> sources;
    for (int i = 0; i < 300; ++i)
        sources.push_back(loc(tmp.path() + QString("/f%1").arg(i)));

    core::TransferJob job(sources, loc(tmp.path() + "/dst"), false);
    connect(&job, &core::Job::progress, [&](const core::JobProgress& p) {
        if (p.phase == core::JobProgress::Phase::Running && p.itemsDone >= 5)
            job.abort();
    });
    runJob(job);
    QVERIFY(job.aborted());
    const int copied = QDir(tmp.path() + "/dst").entryList(QDir::Files).size();
    QVERIFY(copied >= 5);
    QVERIFY(copied < 300);
}

void JobsTest::removePermanent()
{
    QTemporaryDir tmp;
    makeTree(tmp.path() + "/src");
    write(tmp.path() + "/single", "x");

    core::RemoveJob job({loc(tmp.path() + "/src"), loc(tmp.path() + "/single")}, true);
    core::JobProgress last;
    connect(&job, &core::Job::progress, [&](const core::JobProgress& p) { last = p; });
    runJob(job);
    QVERIFY(!job.aborted());
    QVERIFY(job.log().empty());
    QVERIFY(!QFile::exists(tmp.path() + "/src"));
    QVERIFY(!QFile::exists(tmp.path() + "/single"));
    QCOMPARE(last.itemsTotal, 8u);
}

void JobsTest::trashOrDelete()
{
    // The temp dir may sit on a filesystem without a trash folder; either
    // way the item must be gone, by trash or by the offered deletion.
    QTemporaryDir tmp;
    makeTree(tmp.path() + "/src");

    core::RemoveJob job({loc(tmp.path() + "/src")}, false);
    bool offered = false;
    connect(&job, &core::Job::failure, [&](const core::Failure& f) {
        offered = f.offerDelete;
        job.answerError(f.offerDelete ? core::ErrorAction::DeletePermanently : core::ErrorAction::Skip, false);
    });
    runJob(job);
    QVERIFY(!job.aborted());
    QVERIFY2(!QFile::exists(tmp.path() + "/src"), offered ? "deleted" : "trashed");
}

void JobsTest::monitor()
{
    QTemporaryDir tmp;
    core::Monitor mon;
    QSignalSpy changed(&mon, &core::Monitor::changed);
    mon.watch(loc(tmp.path()));
    QVERIFY(mon.active());
    write(tmp.path() + "/new", "x");
    QVERIFY(changed.wait(2000));
    // A burst becomes one signal after the quiet period.
    for (int i = 0; i < 20; ++i)
        write(tmp.path() + QString("/b%1").arg(i), "y");
    QVERIFY(changed.wait(2000));
    QTest::qWait(600);
    QCOMPARE(changed.size(), 2);
}

void JobsTest::monitorSeesWhatCameBefore()
{
    // A file made after the folder was listed and before it is watched
    // is reported all the same; with none, nothing is.
    QTemporaryDir tmp;
    write(tmp.path() + "/old", "x");
    core::Listing listing;
    QSignalSpy listed(&listing, &core::Listing::finished);
    listing.start(loc(tmp.path()), 1);
    QVERIFY(listed.wait(2000));
    QVERIFY(listing.stamp() != 0);
    core::Monitor mon;
    QSignalSpy changed(&mon, &core::Monitor::changed);
    mon.watch(loc(tmp.path()), listing.stamp());
    QTest::qWait(700);
    QCOMPARE(changed.size(), 0);
    mon.stop();
    write(tmp.path() + "/new", "x");
    mon.watch(loc(tmp.path()), listing.stamp());
    QTRY_COMPARE(changed.size(), 1);
    // The answer for a watch that is over is not taken for the next one's.
    mon.watch(loc(tmp.path()), listing.stamp());
    mon.watch(loc(tmp.path()));
    QTest::qWait(700);
    QCOMPARE(changed.size(), 1);
}

void JobsTest::monitorTellsWritingFromListing()
{
    // A file that is only written to is reported by name, at a calm
    // pace, and never as a change of the folder (#83): a download must
    // not cost a listing for every block.
    QTemporaryDir tmp;
    write(tmp.path() + "/grow", "x");
    write(tmp.path() + "/other", "x");
    core::Monitor mon;
    QSignalSpy listed(&mon, &core::Monitor::changed);
    QSignalSpy entry(&mon, &core::Monitor::entryChanged);
    mon.watch(loc(tmp.path()));
    QFile grow(tmp.path() + "/grow");
    QVERIFY(grow.open(QIODevice::Append));
    for (int i = 0; i < 30; ++i) {  // a second and a half of steady writing
        grow.write(QByteArray(4096, 'y'));
        grow.flush();
        QTest::qWait(50);
    }
    QVERIFY(!entry.isEmpty());
    QVERIFY2(entry.size() <= 3, qPrintable(QString::number(entry.size())));
    for (const auto& call : entry) {
        QCOMPARE(call.at(0).toByteArray(), QByteArray("grow"));
        QVERIFY(!call.at(1).toBool());  // still open
    }
    // Closed: settled, said once the pace allows.
    grow.close();
    QTRY_VERIFY(!entry.isEmpty() && entry.last().at(1).toBool());
    // A writer that never closes is taken as settled after a quiet while.
    entry.clear();
    QVERIFY(grow.open(QIODevice::Append));
    grow.write("z");
    grow.flush();
    QTRY_COMPARE(entry.size(), 1);
    QVERIFY(!entry.last().at(1).toBool());
    QTRY_COMPARE_WITH_TIMEOUT(entry.size(), 2, 6000);
    QVERIFY(entry.last().at(1).toBool());
    grow.close();
    // A chmod is the entry's own change too.
    entry.clear();
    QVERIFY(QFile::setPermissions(tmp.path() + "/other", QFile::ReadOwner));
    QTRY_VERIFY(!entry.isEmpty());
    QCOMPARE(entry.last().at(0).toByteArray(), QByteArray("other"));
    QTest::qWait(600);
    QCOMPARE(listed.size(), 0);
    // Entries that go or come still list the folder again.
    QVERIFY(QFile::remove(tmp.path() + "/other"));
    QVERIFY(listed.wait(2000));
    QVERIFY(QFile::rename(tmp.path() + "/grow", tmp.path() + "/grown"));
    QVERIFY(listed.wait(2000));
}

void JobsTest::mkdirSeveral()
{
    // One folder a prompt, and a nested one only by hand (#238).
    QStringList refused;
    using Names = std::vector<QByteArray>;
    QCOMPARE(core::folderNames(QStringLiteral(" src ; docs;;tests/unit/ ; \"a;b\" ; src")),
             Names({"src", "docs", "tests/unit", "a;b"}));
    QCOMPARE(core::folderNames(QStringLiteral("one")), Names({"one"}));
    QCOMPARE(core::folderNames(QStringLiteral("say \"\"hi\"\"; \"x;\"\"y\"")), Names({"say \"hi\"", "x;\"y"}));
    QCOMPARE(core::folderNames(QStringLiteral("//x//y/")), Names({"x/y"}));
    QCOMPARE(core::folderNames(QStringLiteral(" ; ")), Names());
    QCOMPARE(core::folderNames(QStringLiteral("ok; ../up; a/./b; ..; fine/too"), &refused), Names({"ok", "fine/too"}));
    QCOMPARE(refused, QStringList({"../up", "a/./b", ".."}));
    QCOMPARE(core::folderNames(QStringLiteral("zażółć; with space")), Names({QByteArray("zażółć"), "with space"}));

    QTemporaryDir tmp;
    QVERIFY(QDir().mkpath(tmp.path() + "/old/kept"));
    write(tmp.path() + "/file", "a file");
    core::MadeFolders result;
    bool done = false;
    const auto make = [&](const Names& names) {
        done = false;
        core::makeDirectories(loc(tmp.path()), names, [&](const core::MadeFolders& r) {
            result = r;
            done = true;
        });
        while (!done)
            QTest::qWait(5);
    };
    make({"a", "b/c/d", "b/e", "old/new", "old/kept", "file/below", "a"});
    for (const char* dir : {"a", "b/c/d", "b/e", "old/new"})
        QVERIFY2(QFileInfo(tmp.path() + '/' + dir).isDir(), dir);
    // The topmost new ones, each once: a parent that was there is not ours.
    QStringList made;
    for (const core::Location& l : result.made)
        made << QString::fromUtf8(l.relativePathFrom(loc(tmp.path())));
    QCOMPARE(made, QStringList({"a", "b", "old/new"}));
    // There already at the end of a path, below a file, and asked twice.
    QCOMPARE(result.errors.size(), 3);
    QVERIFY(result.errors[0].startsWith(QStringLiteral("old/kept: ")));
    QVERIFY(result.errors[1].startsWith(QStringLiteral("file/below: ")));
    QVERIFY(result.errors[2].startsWith(QStringLiteral("a: ")));
    QVERIFY(!QFileInfo::exists(tmp.path() + "/file/below"));

    make({});
    QVERIFY(result.made.empty() && result.errors.isEmpty());
}

void JobsTest::mkdir()
{
    QTemporaryDir tmp;
    QString error = QStringLiteral("pending");
    core::makeDirectory(loc(tmp.path() + "/made"), [&](const QString& e) { error = e; });
    while (error == QStringLiteral("pending"))
        QTest::qWait(5);
    QVERIFY(error.isEmpty());
    QVERIFY(QFileInfo(tmp.path() + "/made").isDir());

    error = QStringLiteral("pending");
    core::makeDirectory(loc(tmp.path() + "/made"), [&](const QString& e) { error = e; });
    while (error == QStringLiteral("pending"))
        QTest::qWait(5);
    QVERIFY(!error.isEmpty());  // exists already
}

void JobsTest::createAndRename()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const core::Location dir = loc(tmp.path());

    QString error = QStringLiteral("pending");
    core::createFile(dir.child("new.txt"), [&](const QString& e) { error = e; });
    while (error == QStringLiteral("pending"))
        QTest::qWait(5);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QVERIFY(QFile::exists(tmp.path() + "/new.txt"));

    // Creating again fails rather than truncating.
    error = QStringLiteral("pending");
    core::createFile(dir.child("new.txt"), [&](const QString& e) { error = e; });
    while (error == QStringLiteral("pending"))
        QTest::qWait(5);
    QVERIFY(!error.isEmpty());

    error = QStringLiteral("pending");
    QByteArray actual;
    core::renameEntry(dir.child("new.txt"), QStringLiteral("renamed.txt"),
                      [&](const QString& e, const QByteArray& name, const QString& display) {
                          error = e;
                          actual = name;
                          QCOMPARE(display, QStringLiteral("renamed.txt"));
                      });
    while (error == QStringLiteral("pending"))
        QTest::qWait(5);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(actual, QByteArray("renamed.txt"));
    QVERIFY(!QFile::exists(tmp.path() + "/new.txt"));
    QVERIFY(QFile::exists(tmp.path() + "/renamed.txt"));

    error = QStringLiteral("pending");
    core::setMode(dir.child("renamed.txt"), 0600, 0777, [&](const QString& e) { error = e; });
    while (error == QStringLiteral("pending"))
        QTest::qWait(5);
    QVERIFY2(error.isEmpty(), qPrintable(error));
    QCOMPARE(QFile::permissions(tmp.path() + "/renamed.txt") & (QFileDevice::ReadGroup | QFileDevice::ReadOther), QFileDevice::Permissions());
}

void JobsTest::packArchive()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString root = tmp.path() + "/src";
    makeTree(root);
    write(root + "/-dash.txt", "dash");  // a name, not an option
    const QByteArray latin1 = QByteArray("caf\xe9.txt");
    {
        // Raw bytes: a QString would turn them into U+FFFD.
        const int fd = ::open((QFile::encodeName(root) + "/" + latin1).constData(), O_WRONLY | O_CREAT, 0644);
        QVERIFY(fd >= 0);
        QVERIFY(::write(fd, "bytes", 5) == 5);
        ::close(fd);
    }
    QVERIFY(QDir().mkpath(tmp.path() + "/out"));

    auto listBack = [](const core::Location& archive) {
        core::ArchiveLister lister;
        QList<QByteArray> paths;
        QSet<QByteArray> links;
        bool done = false;
        QObject::connect(&lister, &core::ArchiveLister::listed,
                         [&](quint64, std::vector<core::ArchiveEntry> e, core::ArchiveDropped) {
                             for (const auto& a : e) {
                                 paths << a.path;
                                 if (a.symlink)
                                     links.insert(a.path);
                             }
                             done = true;
                         });
        QObject::connect(&lister, &core::ArchiveLister::failed, [&](quint64, const QString&) { done = true; });
        lister.start(archive, 1);
        while (!done)
            QTest::qWait(5);
        return std::make_pair(paths, links);
    };

    struct Format {
        const char* ext;
        const char* best;
    };
    for (const Format& f : {Format{"zip", "zip:compression-level=9"}, Format{"tar.gz", "gzip:compression-level=9"},
                            Format{"tar.xz", "xz:compression-level=9"}, Format{"tar.zst", "zstd:compression-level=19"},
                            Format{"7z", "7zip:compression=lzma2"}}) {
        std::vector<QByteArray> names = {"a.txt", "sub", "link", "-dash.txt"};
        // zip and 7z keep names in Unicode: libarchive refuses to read a
        // zip member whose name is not UTF-8 and rewrites the 7z one. The
        // tar formats carry the bytes through.
        const bool zip = QByteArray(f.ext) == "zip";
        const bool unicodeNames = zip || QByteArray(f.ext) == "7z";
        if (!unicodeNames)
            names.push_back(latin1);
        const core::Location archive = loc(tmp.path() + "/out/t." + QString::fromLatin1(f.ext));
        core::PackJob job(loc(root), names, archive, QByteArray(f.best));
        runJob(job);
        if (!job.log().empty() && job.log().front().message.contains(QLatin1String("not installed")))
            QSKIP("bsdtar not available");
        QVERIFY2(job.log().empty(), job.log().empty() ? "" : qPrintable(job.log().front().message));
        QVERIFY(QFile::exists(QFile::decodeName(archive.path())));
        const auto [paths, links] = listBack(archive);
        for (const char* expected : {"a.txt", "sub", "sub/b.txt", "sub/deep/c.txt", "link", "-dash.txt"})
            QVERIFY2(paths.contains(expected), qPrintable(QString::fromLatin1("%1 lacks %2").arg(f.ext, expected)));
        if (!unicodeNames)
            QVERIFY2(paths.contains(latin1), f.ext);
        QVERIFY2(links.contains("link") || zip || QByteArray(f.ext) == "7z", f.ext);  // tar keeps the link as a link
    }

    // The archive is there already: the job asks, Rename makes "t (2).zip",
    // Skip leaves it alone and logs the skip.
    const core::Location zip = loc(tmp.path() + "/out/t.zip");
    {
        core::PackJob job(loc(root), {"a.txt"}, zip, {});
        QSignalSpy asked(&job, &core::Job::conflict);
        connect(&job, &core::Job::conflict, &job, [&job] { job.answerConflict(core::ConflictAction::Rename, false); });
        runJob(job);
        QCOMPARE(asked.count(), 1);
        QVERIFY(job.log().empty());
        QVERIFY(QFile::exists(tmp.path() + "/out/t (2).zip"));
    }
    {
        core::PackJob job(loc(root), {"a.txt"}, zip, {});
        connect(&job, &core::Job::conflict, &job, [&job] { job.answerConflict(core::ConflictAction::Skip, false); });
        runJob(job);
        QCOMPARE(job.log().size(), 1u);
        QCOMPARE(job.log().front().kind, core::LogEntry::Kind::Skipped);
    }
    // Not local: refused up front, nothing written.
    {
        core::PackJob job(core::Location::fromUri(QStringLiteral("sftp://nowhere/x")), {"a"}, zip, {});
        runJob(job);
        QCOMPARE(job.log().size(), 1u);
        QCOMPARE(job.log().front().kind, core::LogEntry::Kind::Failed);
    }
}

void JobsTest::attributesOfATree()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString root = tmp.path() + "/tree";
    makeTree(root);  // a.txt, sub/b.txt, sub/deep/c.txt, link -> a.txt
    write(tmp.path() + "/outside.txt", "o");
    write(root + "/sub/run.sh", "#!/bin/sh\n");
    QVERIFY(QFile::link("../../outside.txt", root + "/sub/escape"));
    auto mode = [&](const QString& rel) {
        struct stat st {};
        return ::lstat(QFile::encodeName(tmp.path() + rel).constData(), &st) == 0 ? quint32(st.st_mode & 07777) : ~0u;
    };
    auto chmodTo = [&](const QString& rel, quint32 m) { QCOMPARE(::chmod(QFile::encodeName(tmp.path() + rel).constData(), m), 0); };
    chmodTo("/tree", 02700);
    chmodTo("/tree/sub", 0700);
    chmodTo("/tree/sub/deep", 0700);
    chmodTo("/tree/a.txt", 0600);
    chmodTo("/tree/sub/b.txt", 0600);
    chmodTo("/tree/sub/run.sh", 0700);
    chmodTo("/outside.txt", 0600);

    // Not recursive: the folder alone, its nine bits; setgid stays.
    {
        core::AttributeChange change;
        change.mode = 0750;
        core::AttributesJob job({loc(root)}, change);
        runJob(job);
        QVERIFY(job.log().empty());
    }
    QCOMPARE(mode("/tree"), 02750u);
    QCOMPARE(mode("/tree/sub"), 0700u);
    QCOMPARE(mode("/tree/a.txt"), 0600u);

    // Recursive rwxr-xr-x: folders take it, files take execute only
    // where they had it, a link below is neither changed nor followed.
    {
        core::AttributeChange change;
        change.mode = 0755;
        change.recursive = true;
        core::AttributesJob job({loc(root)}, change);
        QSignalSpy progress(&job, &core::Job::progress);
        runJob(job);
        QVERIFY(job.log().empty());
        const auto last = progress.last().first().value<core::JobProgress>();
        QCOMPARE(last.itemsTotal, 9u);  // tree, a.txt, link, sub, b.txt, run.sh, escape, deep, c.txt
        QCOMPARE(last.itemsDone, 9u);
    }
    QCOMPARE(mode("/tree"), 02755u);
    QCOMPARE(mode("/tree/sub"), 0755u);
    QCOMPARE(mode("/tree/sub/deep"), 0755u);
    QCOMPARE(mode("/tree/a.txt"), 0644u);
    QCOMPARE(mode("/tree/sub/b.txt"), 0644u);
    QCOMPARE(mode("/tree/sub/run.sh"), 0755u);
    QCOMPARE(mode("/outside.txt"), 0600u);

    // Only the bits the mask names: others lose read, the rest stays.
    {
        core::AttributeChange change;
        change.mode = 0;
        change.modeMask = 0004;
        change.recursive = true;
        core::AttributesJob job({loc(root + "/sub")}, change);
        runJob(job);
    }
    QCOMPARE(mode("/tree/sub"), 0751u);
    QCOMPARE(mode("/tree/sub/b.txt"), 0640u);
    QCOMPARE(mode("/tree/sub/run.sh"), 0751u);
    QCOMPARE(mode("/tree/a.txt"), 0644u);  // not below sub

    // A link named itself: its mode means nothing, so it is skipped and
    // the log says so; the target is not touched.
    {
        core::AttributeChange change;
        change.mode = 0777;
        core::AttributesJob job({loc(root + "/link"), loc(root + "/gone")}, change);
        runJob(job);
        QCOMPARE(job.log().size(), 2u);  // the link skipped, the missing item failed
    }
    QCOMPARE(mode("/tree/a.txt"), 0644u);

    // The group, down the tree, to another group of this user (or any
    // group for root); the links change hands themselves.
    std::optional<quint32> other;
    struct stat st {};
    QCOMPARE(::stat(QFile::encodeName(root).constData(), &st), 0);
    if (::geteuid() == 0) {
        other = st.st_gid == 1 ? 2 : 1;
    } else {
        std::vector<gid_t> groups(static_cast<size_t>(std::max(0, ::getgroups(0, nullptr))));
        const int n = ::getgroups(static_cast<int>(groups.size()), groups.data());
        for (int i = 0; i < n; ++i)
            if (groups[static_cast<size_t>(i)] != st.st_gid)
                other = groups[static_cast<size_t>(i)];
    }
    if (!other)
        QSKIP("this user has one group only: nothing to change the group to");
    core::AttributeChange change;
    change.owner.gid = other;
    change.recursive = true;
    core::AttributesJob job({loc(root)}, change);
    runJob(job);
    QVERIFY(job.log().empty());
    for (const char* rel : {"/tree", "/tree/a.txt", "/tree/link", "/tree/sub/deep/c.txt", "/tree/sub/escape"}) {
        QCOMPARE(::lstat(QFile::encodeName(tmp.path() + rel).constData(), &st), 0);
        QCOMPARE(quint32(st.st_gid), *other);
    }
    QCOMPARE(::stat(QFile::encodeName(tmp.path() + "/outside.txt").constData(), &st), 0);
    QVERIFY(quint32(st.st_gid) != *other);  // the link's target stays whose it was
    QCOMPARE(mode("/tree"), 02755u);  // a group change alone leaves the mode
}

void JobsTest::attributesRefusedAndLogged()
{
    if (::geteuid() == 0)
        QSKIP("root is refused nothing");
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    makeTree(tmp.path() + "/tree");
    core::AttributeChange change;
    change.owner.uid = 0;  // giving files to root is root's to do
    change.recursive = true;

    // Asked: the first refusal comes as a question; Skip for all ends
    // the job with every item in the log.
    {
        core::AttributesJob job({loc(tmp.path() + "/tree")}, change);
        int asked = 0;
        connect(&job, &core::Job::failure, &job, [&](const core::Failure& f) {
            ++asked;
            QVERIFY(!f.message.isEmpty());
            job.answerError(core::ErrorAction::Skip, true);
        });
        runJob(job);
        QCOMPARE(asked, 1);
        QCOMPARE(job.log().size(), 7u);  // tree, a.txt, link, sub, b.txt, deep, c.txt
    }
    // Unattended: no question at all, the same log.
    {
        core::AttributesJob job({loc(tmp.path() + "/tree")}, change);
        job.setUnattended(true);
        QSignalSpy asked(&job, &core::Job::failure);
        runJob(job);
        QVERIFY(asked.isEmpty());
        QCOMPARE(job.log().size(), 7u);
        QCOMPARE(job.log().front().kind, core::LogEntry::Kind::Failed);
    }
    // Abort at the first question stops there.
    {
        core::AttributesJob job({loc(tmp.path() + "/tree")}, change);
        connect(&job, &core::Job::failure, &job, [&] { job.answerError(core::ErrorAction::Abort, false); });
        runJob(job);
        QVERIFY(job.aborted());
    }
}

void JobsTest::undoStack()
{
    core::UndoStack stack;
    using Side = core::UndoStack::Side;
    auto entry = [](const QString& what) {
        return core::UndoEntry{what, {core::UndoItem::trashed(core::Location::fromPath("/nowhere"))}};
    };
    QVERIFY(!stack.take(Side::Undo));
    stack.record(entry("a"));
    stack.record(entry("b"));
    QCOMPARE(stack.take(Side::Undo)->what, QStringLiteral("b"));
    stack.put(Side::Redo, entry("b"));
    // The outcome of a redo goes back without touching what else can be redone.
    stack.put(Side::Redo, entry("c"));
    stack.put(Side::Undo, entry("c"));
    QCOMPARE(stack.count(Side::Redo), 2u);
    // A new operation: nothing to redo any more.
    stack.record(entry("d"));
    QCOMPARE(stack.count(Side::Redo), 0u);
    QCOMPARE(stack.take(Side::Undo)->what, QStringLiteral("d"));
    // An entry without items is not one, and the stack is bounded.
    stack.record({QStringLiteral("empty"), {}});
    QCOMPARE(stack.take(Side::Undo)->what, QStringLiteral("c"));
    for (int i = 0; i < 60; ++i)
        stack.record(entry(QString::number(i)));
    QCOMPARE(stack.count(Side::Undo), core::UndoStack::kLimit);
    QCOMPARE(stack.take(Side::Undo)->what, QStringLiteral("59"));
}

void JobsTest::undoCopy()
{
    QTemporaryDir tmp;
    makeTree(tmp.path() + "/src");
    QVERIFY(QDir().mkpath(tmp.path() + "/dst"));
    core::TransferJob job({loc(tmp.path() + "/src"), loc(tmp.path() + "/src/a.txt")}, loc(tmp.path() + "/dst"), false);
    runJob(job);
    QVERIFY(job.log().empty());
    // The folder the copy made is one item, whatever is inside it.
    QCOMPARE(job.undoItems().size(), 2u);
    QCOMPARE(read(tmp.path() + "/dst/src/sub/deep/c.txt"), QByteArray("c"));

    core::UndoEntry redo = takeBack(entryOf(job));
    QVERIFY(!QFile::exists(tmp.path() + "/dst/src"));
    QVERIFY(!QFile::exists(tmp.path() + "/dst/a.txt"));
    QCOMPARE(read(tmp.path() + "/src/sub/deep/c.txt"), QByteArray("c"));  // the sources are not the undo's business

    core::UndoEntry undo = takeBack(std::move(redo), 0, true);
    QCOMPARE(read(tmp.path() + "/dst/src/sub/deep/c.txt"), QByteArray("c"));
    QCOMPARE(read(tmp.path() + "/dst/a.txt"), QByteArray("aaa"));
    QVERIFY(QFileInfo(tmp.path() + "/dst/src/link").isSymLink());

    takeBack(std::move(undo));
    QVERIFY(!QFile::exists(tmp.path() + "/dst/src"));
}

void JobsTest::undoCopyIntoExistingFolder()
{
    // A merge: only what the copy added goes, what was there stays.
    QTemporaryDir tmp;
    makeTree(tmp.path() + "/src");
    QVERIFY(QDir().mkpath(tmp.path() + "/dst/src/sub"));
    write(tmp.path() + "/dst/src/mine.txt", "mine");
    write(tmp.path() + "/dst/src/sub/kept.txt", "kept");
    core::TransferJob job({loc(tmp.path() + "/src")}, loc(tmp.path() + "/dst"), false);
    runJob(job);
    QCOMPARE(read(tmp.path() + "/dst/src/sub/deep/c.txt"), QByteArray("c"));
    takeBack(entryOf(job));
    QCOMPARE(QDir(tmp.path() + "/dst/src").entryList(QDir::AllEntries | QDir::NoDotAndDotDot),
             QStringList({"mine.txt", "sub"}));
    QCOMPARE(QDir(tmp.path() + "/dst/src/sub").entryList(QDir::AllEntries | QDir::NoDotAndDotDot),
             QStringList({"kept.txt"}));
}

void JobsTest::undoMove()
{
    QTemporaryDir tmp;
    makeTree(tmp.path() + "/src");
    QVERIFY(QDir().mkpath(tmp.path() + "/dst"));
    core::TransferJob job({loc(tmp.path() + "/src")}, loc(tmp.path() + "/dst"), true);
    runJob(job);
    QVERIFY(!QFile::exists(tmp.path() + "/src"));
    core::UndoEntry redo = takeBack(entryOf(job));
    QCOMPARE(read(tmp.path() + "/src/sub/b.txt"), QByteArray("bbbb"));
    QVERIFY(!QFile::exists(tmp.path() + "/dst/src"));
    // Something took the old place meanwhile: unattended, the undo
    // leaves both alone and says so.
    core::UndoEntry undo = takeBack(std::move(redo), 0, true);
    write(tmp.path() + "/src", "in the way");
    takeBack(std::move(undo), 1);
    QCOMPARE(read(tmp.path() + "/src"), QByteArray("in the way"));
    QCOMPARE(read(tmp.path() + "/dst/src/a.txt"), QByteArray("aaa"));
}

void JobsTest::undoMoveAcrossFilesystems()
{
    // Across filesystems a folder is moved file by file and removed at
    // the end; undo has to make it again, empty folders included.
    QTemporaryDir tmp;
    QTemporaryDir other(QStringLiteral("/dev/shm/superfar-test-XXXXXX"));
    struct stat a {}, b {};
    if (!other.isValid() || ::stat(QFile::encodeName(tmp.path()).constData(), &a) != 0
        || ::stat(QFile::encodeName(other.path()).constData(), &b) != 0 || a.st_dev == b.st_dev)
        QSKIP("needs a second filesystem at /dev/shm");
    makeTree(tmp.path() + "/src");
    QVERIFY(QDir().mkpath(tmp.path() + "/src/empty"));
    core::TransferJob job({loc(tmp.path() + "/src")}, loc(other.path()), true);
    runJob(job);
    QVERIFY(job.log().empty());
    QVERIFY(!QFile::exists(tmp.path() + "/src"));
    QCOMPARE(read(other.path() + "/src/sub/deep/c.txt"), QByteArray("c"));

    core::UndoEntry redo = takeBack(entryOf(job));
    QCOMPARE(read(tmp.path() + "/src/sub/deep/c.txt"), QByteArray("c"));
    QCOMPARE(read(tmp.path() + "/src/a.txt"), QByteArray("aaa"));
    QVERIFY(QDir(tmp.path() + "/src/empty").exists());
    QVERIFY(QFileInfo(tmp.path() + "/src/link").isSymLink());
    QVERIFY(!QFile::exists(other.path() + "/src"));

    takeBack(std::move(redo), 0, true);
    QVERIFY(!QFile::exists(tmp.path() + "/src"));
    QCOMPARE(read(other.path() + "/src/sub/deep/c.txt"), QByteArray("c"));
    QVERIFY(QDir(other.path() + "/src/empty").exists());
}

void JobsTest::undoTrash()
{
    QTemporaryDir tmp;
    makeTree(tmp.path() + "/src");
    write(tmp.path() + "/single", "x");
    core::RemoveJob job({loc(tmp.path() + "/src"), loc(tmp.path() + "/single")}, false);
    runJob(job);
    QVERIFY(job.log().empty());
    QVERIFY(!QFile::exists(tmp.path() + "/src"));
    // The same name trashed again later: each undo brings its own back.
    write(tmp.path() + "/single", "second");  // within the same second
    core::RemoveJob again({loc(tmp.path() + "/single")}, false);
    runJob(again);

    core::UndoEntry redo = takeBack(entryOf(again));
    QCOMPARE(read(tmp.path() + "/single"), QByteArray("second"));
    takeBack(std::move(redo), 0, true);
    QVERIFY(!QFile::exists(tmp.path() + "/single"));

    takeBack(entryOf(job));
    QCOMPARE(read(tmp.path() + "/single"), QByteArray("x"));
    QCOMPARE(read(tmp.path() + "/src/sub/deep/c.txt"), QByteArray("c"));
}

void JobsTest::restoreFromATrashFolder()
{
    // Items of the trash go back where they were by hand, not only by
    // undo (#220). Here they are named by their real paths, as a tab
    // on the trash folder itself has them.
    QTemporaryDir tmp;
    makeTree(tmp.path() + "/restore-tree");
    QVERIFY(QDir().mkpath(tmp.path() + "/was/here"));
    write(tmp.path() + "/was/here/restore-me.txt", "back");
    write(tmp.path() + "/restore-taken.txt", "old");
    core::RemoveJob trash({loc(tmp.path() + "/restore-tree"), loc(tmp.path() + "/was/here/restore-me.txt"),
                           loc(tmp.path() + "/restore-taken.txt")}, false);
    runJob(trash);
    QVERIFY(trash.log().empty());
    QVERIFY(QDir(tmp.path() + "/was").removeRecursively());  // its folder went too, later
    write(tmp.path() + "/restore-taken.txt", "new");         // and this name is taken again

    const QString files = QString::fromLocal8Bit(qgetenv("XDG_DATA_HOME")) + "/Trash/files/";
    const QString info = QString::fromLocal8Bit(qgetenv("XDG_DATA_HOME")) + "/Trash/info/";
    QVERIFY(QFile::exists(files + "restore-me.txt"));
    core::RestoreJob job({loc(files + "restore-tree"), loc(files + "restore-me.txt"), loc(files + "restore-taken.txt"),
                          loc(tmp.path() + "/restore-taken.txt")});
    job.setConflictPolicy(core::ConflictAction::Rename);
    runJob(job);
    QCOMPARE(job.title(), QStringLiteral("Restore"));
    QCOMPARE(read(tmp.path() + "/restore-tree/sub/deep/c.txt"), QByteArray("c"));
    QCOMPARE(read(tmp.path() + "/was/here/restore-me.txt"), QByteArray("back"));
    QCOMPARE(read(tmp.path() + "/restore-taken.txt"), QByteArray("new"));
    QCOMPARE(read(tmp.path() + "/restore-taken (2).txt"), QByteArray("old"));
    for (const char* name : {"restore-tree", "restore-me.txt", "restore-taken.txt"}) {
        QVERIFY2(!QFile::exists(files + name), name);
        QVERIFY2(!QFile::exists(info + name + ".trashinfo"), name);
    }
    // The file that is in no trash is the one line of the log.
    QCOMPARE(job.log().size(), 1u);
    QVERIFY(job.log().front().message.contains(QStringLiteral("not an item of the trash")));

    // A restore is an operation like any other: undo trashes again what came back.
    QCOMPARE(job.undoItems().size(), 3u);
    core::UndoEntry redo = takeBack(entryOf(job));
    QVERIFY(!QFile::exists(tmp.path() + "/restore-tree"));
    QVERIFY(!QFile::exists(tmp.path() + "/was/here/restore-me.txt"));
    QVERIFY(QFile::exists(files + "restore-me.txt"));
    takeBack(std::move(redo), 0, true);
    QCOMPARE(read(tmp.path() + "/was/here/restore-me.txt"), QByteArray("back"));
}

void JobsTest::linksToItems()
{
    // Symlinks could not be made (#230).
    QTemporaryDir tmp;
    makeTree(tmp.path() + "/src");
    QVERIFY(QDir().mkpath(tmp.path() + "/dst"));
    write(tmp.path() + "/dst/a.txt", "in the way");
    core::LinkJob job({loc(tmp.path() + "/src/a.txt"), loc(tmp.path() + "/src/sub"),
                       core::Location::fromUri(QStringLiteral("sftp://nowhere.invalid/remote.txt"))},
                      loc(tmp.path() + "/dst"));
    job.setConflictPolicy(core::ConflictAction::Rename);
    runJob(job);
    QCOMPARE(job.title(), QStringLiteral("Link"));
    // Each under its item's name, pointing at its absolute path; the
    // name that was taken got another.
    QCOMPARE(read(tmp.path() + "/dst/a.txt"), QByteArray("in the way"));
    QCOMPARE(QFileInfo(tmp.path() + "/dst/a (2).txt").symLinkTarget(), tmp.path() + "/src/a.txt");
    QCOMPARE(read(tmp.path() + "/dst/a (2).txt"), QByteArray("aaa"));
    QVERIFY(QFileInfo(tmp.path() + "/dst/sub").isSymLink());
    QCOMPARE(read(tmp.path() + "/dst/sub/deep/c.txt"), QByteArray("c"));
    // A remote item has no path to point at.
    QCOMPARE(job.log().size(), 1u);
    QVERIFY(job.log().front().message.contains(QStringLiteral("only local items")));

    // Replacing: what was there goes to the trash, and undo brings it
    // back after taking the link away. The items linked to stay.
    core::LinkJob over({loc(tmp.path() + "/src/a.txt")}, loc(tmp.path() + "/dst"));
    over.setConflictPolicy(core::ConflictAction::Overwrite);
    runJob(over);
    QVERIFY(over.log().empty());
    QVERIFY(QFileInfo(tmp.path() + "/dst/a.txt").isSymLink());
    takeBack(entryOf(over));
    QVERIFY(!QFileInfo(tmp.path() + "/dst/a.txt").isSymLink());
    QCOMPARE(read(tmp.path() + "/dst/a.txt"), QByteArray("in the way"));
    takeBack(entryOf(job));
    QVERIFY(!QFileInfo::exists(tmp.path() + "/dst/sub") && !QFileInfo(tmp.path() + "/dst/sub").isSymLink());
    QVERIFY(!QFileInfo(tmp.path() + "/dst/a (2).txt").isSymLink());
    QCOMPARE(read(tmp.path() + "/src/sub/deep/c.txt"), QByteArray("c"));
    QCOMPARE(read(tmp.path() + "/src/a.txt"), QByteArray("aaa"));
}

void JobsTest::packWithAPassword()
{
    // An archive with a password could be opened but not made (#236).
    if (QStandardPaths::findExecutable(QStringLiteral("7z")).isEmpty()
        || QStandardPaths::findExecutable(QStringLiteral("bsdtar")).isEmpty())
        QSKIP("needs bsdtar and 7z");
    QTemporaryDir tmp;
    const QString root = tmp.path() + "/in";
    makeTree(root);
    // Names a tool could take for something else.
    for (const char* odd : {"-dash", "@at", "star*.txt", " lead", "trail ", "\"quoted\""})
        write(root + '/' + odd, odd);
    write(root + "/starX.txt", "not asked for");
    const std::vector<QByteArray> names = {"a.txt", "sub", "-dash", "@at", "star*.txt", " lead", "trail ", "\"quoted\""};

    // A stand-in in front of 7z writes down what it is called with.
    const QByteArray oldPath = qgetenv("PATH");
    const auto restore = qScopeGuard([&] { qputenv("PATH", oldPath); });
    QVERIFY(QDir().mkpath(tmp.path() + "/bin"));
    write(tmp.path() + "/bin/7z", QStringLiteral("#!/bin/sh\necho \"$@\" >> '%1/calls'\nexec '%2' \"$@\"\n")
                                      .arg(tmp.path(), QStandardPaths::findExecutable(QStringLiteral("7z"))).toUtf8());
    QVERIFY(QFile::setPermissions(tmp.path() + "/bin/7z", QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
    qputenv("PATH", QFile::encodeName(tmp.path() + "/bin:") + oldPath);

    for (const char* ext : {"zip", "7z"}) {
        const QString path = tmp.path() + "/out." + ext;
        core::PackJob job(loc(root), names, loc(path), ext == QByteArray("zip") ? QByteArray("zip:compression-level=9") : QByteArray());
        job.setPassword("open sesame");
        QList<core::JobProgress> seen;
        connect(&job, &core::Job::progress, &job, [&](const core::JobProgress& p) { seen << p; });
        runJob(job);
        QVERIFY2(job.log().empty(), qPrintable(job.log().empty() ? QString() : job.log().front().message));
        QVERIFY2(QFile::exists(path), ext);
        // Counted to the end, the files by their sizes.
        QCOMPARE(seen.last().itemsDone, seen.last().itemsTotal);
        QCOMPARE(seen.last().bytesDone, seen.last().bytesTotal);
        QVERIFY(seen.last().bytesTotal > 0);

        // Closed without the password: nothing comes out of it.
        const QString out = tmp.path() + "/out-" + ext;
        QVERIFY(QDir().mkpath(out));
        {
            core::ExtractJob locked(loc(path), {}, loc(out), 0);
            int asked = 0;
            connect(&locked, &core::Job::passwordNeeded, &locked, [&] {
                ++asked;
                locked.abort();
            });
            runJob(locked);
            QCOMPARE(asked, 1);
            QVERIFY(!QFile::exists(out + "/a.txt"));
        }
        // And open with it: every name as it was, nothing more.
        core::ExtractJob open(loc(path), {}, loc(out), 0);
        open.setPassword("open sesame");
        runJob(open);
        QVERIFY2(open.log().empty(), qPrintable(open.log().empty() ? QString() : open.log().front().message));
        QCOMPARE(read(out + "/a.txt"), QByteArray("aaa"));
        QCOMPARE(read(out + "/sub/deep/c.txt"), QByteArray("c"));
        for (const char* odd : {"-dash", "@at", "star*.txt", " lead", "trail ", "\"quoted\""})
            QCOMPARE(read(out + '/' + odd), QByteArray(odd));
        QVERIFY(!QFile::exists(out + "/starX.txt"));
        QCOMPARE(QDir(out).entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot).size(), 8);

        // Undo takes the archive back.
        takeBack(entryOf(job));
        QVERIFY(!QFile::exists(path));
    }
    // The names are hidden in a 7z, and the password was never an argument.
    const QByteArray calls = read(tmp.path() + "/calls");
    QVERIFY(calls.contains("-mhe=on") && calls.contains("-mem=AES256") && calls.contains("-mx=9"));
    QVERIFY(!calls.contains("sesame"));

    // A tar cannot have one: said, and nothing is made.
    core::PackJob tar(loc(root), {"a.txt"}, loc(tmp.path() + "/out.tar.gz"), {});
    tar.setPassword("x");
    runJob(tar);
    QCOMPARE(tar.log().size(), 1u);
    QVERIFY(tar.log().front().message.contains(QStringLiteral("only a zip or a 7z")));
    QVERIFY(!QFile::exists(tmp.path() + "/out.tar.gz"));
    QVERIFY(core::PackJob::takesPassword("x.ZIP") && core::PackJob::takesPassword(".7z"));
    QVERIFY(!core::PackJob::takesPassword(".tar.xz"));

    // What 7z could not read fails the pack and leaves no archive.
    core::PackJob gone(loc(root), {"a.txt", "gone.txt"}, loc(tmp.path() + "/gone.zip"), {});
    gone.setPassword("x");
    runJob(gone);
    QCOMPARE(gone.log().size(), 1u);
    QVERIFY2(gone.log().front().message.contains(QStringLiteral("gone.txt")), qPrintable(gone.log().front().message));
    QVERIFY(!QFile::exists(tmp.path() + "/gone.zip"));
}

void JobsTest::trashAsTheBackendShowsIt()
{
    // trash:/// is GVfs's, and the session's daemon serves the user's
    // real trash: this runs only where the bus and the home are the
    // test's own (tools/private-bus.sh), and checks that before it
    // deletes anything.
    const QString home = QString::fromLocal8Bit(qgetenv("SUPERFAR_TEST_HOME"));
    if (home.isEmpty())
        QSKIP("needs a session bus of its own: tools/private-bus.sh");
    const core::Location root = core::trash::root();
    // What trash:/// lists, by name. An empty list also when it cannot be listed.
    auto listed = [&] {
        QStringList names;
        core::Listing listing;
        QSignalSpy done(&listing, &core::Listing::finished);
        QSignalSpy failed(&listing, &core::Listing::failed);
        connect(&listing, &core::Listing::batch, &listing, [&](quint64, const std::vector<core::Entry>& entries) {
            for (const core::Entry& e : entries)
                names << QString::fromLocal8Bit(e.name);
        });
        listing.start(root, 1);
        while (done.isEmpty() && failed.isEmpty())
            QTest::qWait(10);
        names.sort();
        return names;
    };
    const QString work = home + "/work";
    makeTree(work + "/sfbus-tree");
    write(work + "/sfbus-one.txt", "1");
    write(work + "/sfbus-two.txt", "2");
    QVERIFY(QDir().mkpath(work + "/sfbus-folder/inner"));
    write(work + "/sfbus-folder/inner/deep.txt", "d");
    core::RemoveJob trash({loc(work + "/sfbus-tree"), loc(work + "/sfbus-one.txt"), loc(work + "/sfbus-two.txt"), loc(work + "/sfbus-folder")}, false);
    runJob(trash);
    QVERIFY(trash.log().empty());
    const QStringList all = {"sfbus-folder", "sfbus-one.txt", "sfbus-tree", "sfbus-two.txt"};
    QStringList seen;
    for (int i = 0; i < 100 && seen != all; ++i) {
        QTest::qWait(50);
        seen = listed();
    }
    if (seen.isEmpty())
        QSKIP("no gvfs trash backend on this bus");
    // This home's trash and nothing else, or nothing is touched.
    QCOMPARE(seen, all);
    QCOMPARE(QDir(home + "/data/Trash/files").entryList(QDir::AllEntries | QDir::NoDotAndDotDot, QDir::Name), all);

    // Back where they were, by what the backend says of each.
    core::RestoreJob restore({root.child("sfbus-tree"), root.child("sfbus-one.txt")});
    runJob(restore);
    QVERIFY(restore.log().empty());
    QCOMPARE(read(work + "/sfbus-tree/sub/deep/c.txt"), QByteArray("c"));
    QCOMPARE(read(work + "/sfbus-one.txt"), QByteArray("1"));
    QTRY_COMPARE(listed(), QStringList({"sfbus-folder", "sfbus-two.txt"}));

    // Deleting a folder of the trash: whole. What is inside one cannot
    // be changed, so the walk that deletes children first failed on it.
    core::RemoveJob gone({root.child("sfbus-folder")}, true);
    gone.setUnattended(true);
    runJob(gone);
    QVERIFY(gone.log().empty());
    QTRY_COMPARE(listed(), QStringList({"sfbus-two.txt"}));

    // Emptying: the trash stands for what is in it.
    write(work + "/sfbus-three.txt", "3");
    QVERIFY(QDir().mkpath(work + "/sfbus-more/inner"));
    core::RemoveJob again({loc(work + "/sfbus-three.txt"), loc(work + "/sfbus-more")}, false);
    runJob(again);
    QTRY_COMPARE(listed().size(), 3);
    core::RemoveJob empty({root}, true);
    empty.setUnattended(true);
    runJob(empty);
    QVERIFY(empty.log().empty());
    QTRY_VERIFY(listed().isEmpty());
    QVERIFY(QDir(home + "/data/Trash/files").isEmpty());
}

void JobsTest::undoOverwrite()
{
    QTemporaryDir tmp;
    QVERIFY(QDir().mkpath(tmp.path() + "/dst"));
    write(tmp.path() + "/f.txt", "new");
    write(tmp.path() + "/dst/f.txt", "old");
    core::Conflict seen;
    core::TransferJob job({loc(tmp.path() + "/f.txt")}, loc(tmp.path() + "/dst"), false);
    connect(&job, &core::Job::conflict, [&](const core::Conflict& c) {
        seen = c;
        job.answerConflict(core::ConflictAction::Overwrite, false);
    });
    runJob(job);
    QVERIFY(job.log().empty());
    QVERIFY(!seen.cannotUndo);
    QCOMPARE(read(tmp.path() + "/dst/f.txt"), QByteArray("new"));

    core::UndoEntry redo = takeBack(entryOf(job));
    QCOMPARE(read(tmp.path() + "/dst/f.txt"), QByteArray("old"));
    takeBack(std::move(redo), 0, true);
    QCOMPARE(read(tmp.path() + "/dst/f.txt"), QByteArray("new"));

    // A move over a file likewise: the source goes back, the old target returns.
    write(tmp.path() + "/g.txt", "moved");
    write(tmp.path() + "/dst/g.txt", "was here");
    core::TransferJob mv({loc(tmp.path() + "/g.txt")}, loc(tmp.path() + "/dst"), true);
    mv.setConflictPolicy(core::ConflictAction::Overwrite);
    runJob(mv);
    QCOMPARE(read(tmp.path() + "/dst/g.txt"), QByteArray("moved"));
    takeBack(entryOf(mv));
    QCOMPARE(read(tmp.path() + "/g.txt"), QByteArray("moved"));
    QCOMPARE(read(tmp.path() + "/dst/g.txt"), QByteArray("was here"));
}

void JobsTest::overwriteWithoutTrash()
{
    if (::geteuid() == 0)
        QSKIP("root can always write to the trash");
    // The trash refuses: as a policy the overwrite still happens, is
    // logged, and is not something undo will pretend to take back.
    const QString trash = QString::fromLocal8Bit(qgetenv("XDG_DATA_HOME")) + "/Trash";
    QVERIFY(QDir().mkpath(trash + "/files"));
    QVERIFY(QDir().mkpath(trash + "/info"));
    QCOMPARE(::chmod(QFile::encodeName(trash + "/files").constData(), 0500), 0);
    QCOMPARE(::chmod(QFile::encodeName(trash + "/info").constData(), 0500), 0);
    QTemporaryDir tmp;
    QVERIFY(QDir().mkpath(tmp.path() + "/dst"));
    write(tmp.path() + "/f.txt", "new");
    write(tmp.path() + "/dst/f.txt", "old");
    write(tmp.path() + "/fresh.txt", "fresh");
    core::TransferJob job({loc(tmp.path() + "/f.txt"), loc(tmp.path() + "/fresh.txt")}, loc(tmp.path() + "/dst"), false);
    job.setConflictPolicy(core::ConflictAction::Overwrite);
    runJob(job);
    ::chmod(QFile::encodeName(trash + "/files").constData(), 0700);
    ::chmod(QFile::encodeName(trash + "/info").constData(), 0700);
    QCOMPARE(read(tmp.path() + "/dst/f.txt"), QByteArray("new"));
    QCOMPARE(job.log().size(), 1u);
    QCOMPARE(job.log().front().kind, core::LogEntry::Kind::Overwritten);
    QCOMPARE(job.undoItems().size(), 1u);  // the file that replaced nothing
    takeBack(entryOf(job));
    QCOMPARE(read(tmp.path() + "/dst/f.txt"), QByteArray("new"));
    QVERIFY(!QFile::exists(tmp.path() + "/dst/fresh.txt"));
}

void JobsTest::undoLeavesChangedItems()
{
    QTemporaryDir tmp;
    QVERIFY(QDir().mkpath(tmp.path() + "/dst"));
    write(tmp.path() + "/a.txt", "a");
    write(tmp.path() + "/b.txt", "b");
    core::TransferJob job({loc(tmp.path() + "/a.txt"), loc(tmp.path() + "/b.txt")}, loc(tmp.path() + "/dst"), false);
    runJob(job);
    write(tmp.path() + "/dst/a.txt", "worked on since");
    core::UndoJob undo(entryOf(job), false);
    runJob(undo);
    QCOMPARE(undo.log().size(), 1u);
    QCOMPARE(undo.log().front().kind, core::LogEntry::Kind::Skipped);
    QCOMPARE(read(tmp.path() + "/dst/a.txt"), QByteArray("worked on since"));
    QVERIFY(!QFile::exists(tmp.path() + "/dst/b.txt"));
    QCOMPARE(undo.undoItems().size(), 1u);  // redo knows of b alone
}

void JobsTest::undoWhereThereIsNoTrash()
{
    // A copy to a place without a trash (a network share; here another
    // tmpfs, which GLib will not trash on): the copy can only be taken
    // back by deleting it. Undo asks first, as F8 does when the trash
    // refuses, and unattended it leaves the item where it is.
    QTemporaryDir tmp;
    QTemporaryDir other(QStringLiteral("/dev/shm/superfar-test-XXXXXX"));
    if (!other.isValid())
        QSKIP("needs /dev/shm");
    write(other.path() + "/probe", "p");
    {
        core::RemoveJob probe({loc(other.path() + "/probe")}, false);
        bool offered = false;
        connect(&probe, &core::Job::failure, [&](const core::Failure& f) {
            offered = f.offerDelete;
            probe.answerError(core::ErrorAction::Skip, false);
        });
        runJob(probe);
        if (!offered)
            QSKIP("/dev/shm has a trash here");
    }
    makeTree(tmp.path() + "/src");
    write(tmp.path() + "/single", "x");
    auto copy = [&] {
        core::TransferJob job({loc(tmp.path() + "/src"), loc(tmp.path() + "/single")}, loc(other.path()), false);
        runJob(job);
        return core::UndoEntry{QStringLiteral("copy"), std::move(job.undoItems())};
    };

    core::UndoEntry entry = copy();
    QCOMPARE(entry.items.size(), 2u);
    {
        core::UndoJob undo(entry, false);
        undo.setUnattended(true);
        runJob(undo);
        QCOMPARE(undo.log().size(), 2u);
        QVERIFY(QFile::exists(other.path() + "/src/sub/deep/c.txt"));
        QVERIFY(QFile::exists(other.path() + "/single"));
    }
    {
        // Asked: the offer is there; "skip" leaves the item, "delete
        // permanently" removes the folder with all that is in it.
        core::UndoJob undo(entry, false);
        QStringList asked;
        connect(&undo, &core::Job::failure, [&](const core::Failure& f) {
            QVERIFY(f.offerDelete);
            asked << f.name;
            undo.answerError(f.name == QLatin1String("single") ? core::ErrorAction::Skip
                                                               : core::ErrorAction::DeletePermanently, false);
        });
        runJob(undo);
        QCOMPARE(asked, QStringList({"single", "src"}));
        QVERIFY(!QFile::exists(other.path() + "/src"));
        QVERIFY(QFile::exists(other.path() + "/single"));
        QVERIFY(undo.undoItems().empty());  // deleted for good: nothing to redo
        QCOMPARE(read(tmp.path() + "/src/a.txt"), QByteArray("aaa"));  // the originals are not undo's business
    }
    // An item changed since the copy is not even asked about.
    QVERIFY(QFile::remove(other.path() + "/single"));  // left by the skip above
    entry = copy();
    write(other.path() + "/single", "worked on since");
    {
        core::UndoJob undo(entry, false);
        int asked = 0;
        connect(&undo, &core::Job::failure, [&](const core::Failure&) {
            ++asked;
            undo.answerError(core::ErrorAction::DeletePermanently, true);
        });
        runJob(undo);
        QCOMPARE(asked, 1);
        QCOMPARE(read(other.path() + "/single"), QByteArray("worked on since"));
        QVERIFY(!QFile::exists(other.path() + "/src"));
    }
}

void JobsTest::undoAttributes()
{
    QTemporaryDir tmp;
    const QString root = tmp.path() + "/tree";
    makeTree(root);
    auto mode = [&](const QString& rel) {
        struct stat st {};
        return ::lstat(QFile::encodeName(root + rel).constData(), &st) == 0 ? quint32(st.st_mode & 07777) : ~0u;
    };
    QCOMPARE(::chmod(QFile::encodeName(root + "/a.txt").constData(), 0600), 0);
    QCOMPARE(::chmod(QFile::encodeName(root + "/sub").constData(), 0700), 0);
    QCOMPARE(::chmod(QFile::encodeName(root + "/sub/b.txt").constData(), 0640), 0);
    const quint32 deep = mode("/sub/deep");

    core::AttributeChange change;
    change.mode = 0755;
    change.recursive = true;
    core::AttributesJob job({loc(root)}, change);
    runJob(job);
    QCOMPARE(mode("/sub"), 0755u);
    QCOMPARE(mode("/a.txt"), 0644u);

    // One item changed again by hand: it is left as it is now.
    QCOMPARE(::chmod(QFile::encodeName(root + "/sub/b.txt").constData(), 0444), 0);
    core::UndoEntry redo = takeBack(entryOf(job), 1);
    QCOMPARE(mode("/a.txt"), 0600u);
    QCOMPARE(mode("/sub"), 0700u);
    QCOMPARE(mode("/sub/deep"), deep);
    QCOMPARE(mode("/sub/b.txt"), 0444u);

    takeBack(std::move(redo), 0, true);
    QCOMPARE(mode("/a.txt"), 0644u);
    QCOMPARE(mode("/sub"), 0755u);
    QCOMPARE(mode("/sub/b.txt"), 0444u);
}

void JobsTest::undoSingleOperations()
{
    // Rename, new folder and new file are not jobs; the window records
    // them with the same items.
    QTemporaryDir tmp;
    write(tmp.path() + "/old.txt", "content");
    QVERIFY(QFile::rename(tmp.path() + "/old.txt", tmp.path() + "/new.txt"));
    QVERIFY(QDir().mkpath(tmp.path() + "/made"));
    core::UndoEntry entry{QStringLiteral("test"),
                          {core::UndoItem::moved(loc(tmp.path() + "/old.txt"), loc(tmp.path() + "/new.txt")),
                           core::UndoItem::created(loc(tmp.path() + "/made"))}};
    core::UndoEntry redo = takeBack(std::move(entry));
    QCOMPARE(read(tmp.path() + "/old.txt"), QByteArray("content"));
    QVERIFY(!QFile::exists(tmp.path() + "/new.txt"));
    QVERIFY(!QFile::exists(tmp.path() + "/made"));
    takeBack(std::move(redo), 0, true);
    QCOMPARE(read(tmp.path() + "/new.txt"), QByteArray("content"));
    QVERIFY(QDir(tmp.path() + "/made").exists());

    // A swap through temporary names, as the multi-rename panel does
    // it, goes back step by step.
    write(tmp.path() + "/x", "x");
    write(tmp.path() + "/y", "y");
    std::vector<core::UndoItem> steps;
    auto step = [&](const QString& from, const QString& to) {
        QVERIFY(QFile::rename(tmp.path() + from, tmp.path() + to));
        steps.push_back(core::UndoItem::moved(loc(tmp.path() + from), loc(tmp.path() + to)));
    };
    step("/x", "/t1");
    step("/y", "/t2");
    step("/t1", "/y");
    step("/t2", "/x");
    QCOMPARE(read(tmp.path() + "/x"), QByteArray("y"));
    takeBack({QStringLiteral("swap"), std::move(steps)});
    QCOMPARE(read(tmp.path() + "/x"), QByteArray("x"));
    QCOMPARE(read(tmp.path() + "/y"), QByteArray("y"));
}

void JobsTest::undoPackAndExtract()
{
    QTemporaryDir tmp;
    makeTree(tmp.path() + "/src");
    QVERIFY(QDir().mkpath(tmp.path() + "/out/src"));
    write(tmp.path() + "/out/src/there.txt", "there");
    const core::Location archive = loc(tmp.path() + "/made.tar.gz");
    core::PackJob pack(loc(tmp.path()), {QByteArray("src")}, archive, {});
    runJob(pack);
    if (!pack.log().empty())
        QSKIP("needs bsdtar");
    QVERIFY(QFile::exists(tmp.path() + "/made.tar.gz"));

    // Into a folder that has src/ already: the file merged into it is
    // what undo takes back, the folder that was there stays.
    core::ExtractJob merged(archive, {QByteArray("src/a.txt")}, loc(tmp.path() + "/out"), 0);
    runJob(merged);
    QCOMPARE(merged.undoItems().size(), 1u);
    takeBack(entryOf(merged));
    QVERIFY(!QFile::exists(tmp.path() + "/out/src/a.txt"));
    QCOMPARE(read(tmp.path() + "/out/src/there.txt"), QByteArray("there"));
    QVERIFY(QDir().mkpath(tmp.path() + "/fresh"));
    core::ExtractJob extract(archive, {QByteArray("src/sub/b.txt"), QByteArray("src/a.txt")}, loc(tmp.path() + "/fresh"), 0);
    runJob(extract);
    QCOMPARE(read(tmp.path() + "/fresh/src/sub/b.txt"), QByteArray("bbbb"));
    QCOMPARE(extract.undoItems().size(), 1u);
    takeBack(entryOf(extract));
    QVERIFY(!QFile::exists(tmp.path() + "/fresh/src"));

    core::UndoEntry redo = takeBack(entryOf(pack));
    QVERIFY(!QFile::exists(tmp.path() + "/made.tar.gz"));
    takeBack(std::move(redo), 0, true);
    QVERIFY(QFile::exists(tmp.path() + "/made.tar.gz"));
}

namespace {
// Nothing of the staging folder may outlive a job.
bool stagingLeft(const QString& dir)
{
    return !QDir(dir).entryList({QStringLiteral(".superfar-extract-*")}, QDir::AllEntries | QDir::Hidden).isEmpty();
}

void setModified(const QString& path, qint64 seconds)
{
    const struct timespec times[2] = {{seconds, 0}, {seconds, 0}};
    QVERIFY(::utimensat(AT_FDCWD, QFile::encodeName(path).constData(), times, 0) == 0);
}
} // namespace

void JobsTest::extractAsksLikeACopy()
{
    QTemporaryDir tmp;
    makeTree(tmp.path() + "/src");
    const core::Location archive = loc(tmp.path() + "/t.tar.gz");
    core::PackJob pack(loc(tmp.path()), {QByteArray("src")}, archive, {});
    runJob(pack);
    if (!pack.log().empty())
        QSKIP("needs bsdtar");
    const QString out = tmp.path() + "/out";
    QVERIFY(QDir().mkpath(out));
    write(out + "/a.txt", "old");

    int asked = 0;
    core::Conflict seen;
    std::vector<core::UndoItem> undo;
    // a.txt and link out of src/, as F5 inside src/ would ask for them.
    auto extract = [&](core::ConflictAction answer, bool forAll = false,
                       std::vector<QByteArray> members = {"src/a.txt", "src/link"},
                       const std::function<void(core::ExtractJob&)>& before = {}) -> std::vector<core::LogEntry> {
        asked = 0;
        core::ExtractJob job(archive, std::move(members), loc(out), 1);
        connect(&job, &core::Job::conflict, [&](const core::Conflict& c) {
            ++asked;
            seen = c;
            job.answerConflict(answer, forAll);
        });
        if (before)
            before(job);
        runJob(job);
        undo = std::move(job.undoItems());
        [&] { QVERIFY(!stagingLeft(out)); }();
        return job.log();
    };

    // Skip: asked once, about the member by its place in the archive;
    // the old bytes stay and the other member lands.
    auto log = extract(core::ConflictAction::Skip);
    QCOMPARE(asked, 1);
    QCOMPARE(seen.name, QStringLiteral("a.txt"));
    QVERIFY2(seen.sourcePath.endsWith(QStringLiteral("/t.tar.gz/src/a.txt")), qPrintable(seen.sourcePath));
    QCOMPARE(seen.sourceSize, 3u);
    QCOMPARE(seen.targetSize, 3u);
    QCOMPARE(log.size(), 1u);
    QCOMPARE(log.front().kind, core::LogEntry::Kind::Skipped);
    QCOMPARE(read(out + "/a.txt"), QByteArray("old"));
    QVERIFY(QFileInfo(out + "/link").isSymLink());
    QCOMPARE(undo.size(), 1u);  // the link, which was new
    takeBack({QStringLiteral("extract"), std::move(undo)});
    QVERIFY(!QFileInfo(out + "/link").isSymLink());

    // Overwrite replaces, and undo gives back what was replaced while
    // taking the new file away.
    log = extract(core::ConflictAction::Overwrite);
    QCOMPARE(asked, 1);
    QVERIFY(log.empty());
    QCOMPARE(read(out + "/a.txt"), QByteArray("aaa"));
    QVERIFY(QFileInfo(out + "/link").isSymLink());
    takeBack({QStringLiteral("extract"), std::move(undo)});
    QCOMPARE(read(out + "/a.txt"), QByteArray("old"));
    QVERIFY(!QFileInfo(out + "/link").isSymLink());

    // Rename leaves both.
    log = extract(core::ConflictAction::Rename, false, {"src/a.txt"});
    QVERIFY(log.empty());
    QCOMPARE(read(out + "/a.txt"), QByteArray("old"));
    QCOMPARE(read(out + "/a (2).txt"), QByteArray("aaa"));
    QVERIFY(QFile::remove(out + "/a (2).txt"));

    // Overwrite if newer goes by the member's own time.
    setModified(out + "/a.txt", QDateTime::currentSecsSinceEpoch() + 3600);
    log = extract(core::ConflictAction::OverwriteIfNewer, false, {"src/a.txt"});
    QCOMPARE(log.size(), 1u);
    QCOMPARE(read(out + "/a.txt"), QByteArray("old"));
    setModified(out + "/a.txt", 1000);
    log = extract(core::ConflictAction::OverwriteIfNewer, false, {"src/a.txt"});
    QVERIFY(log.empty());
    QCOMPARE(read(out + "/a.txt"), QByteArray("aaa"));

    // A folder that exists is merged; only its clashing files ask, and
    // "for all" answers the rest.
    write(out + "/a.txt", "old");
    QVERIFY(QDir().mkpath(out + "/sub"));
    write(out + "/sub/b.txt", "old");
    write(out + "/sub/mine.txt", "mine");
    log = extract(core::ConflictAction::Overwrite, true, {"src/a.txt", "src/sub"});
    QCOMPARE(asked, 1);
    QVERIFY(log.empty());
    QCOMPARE(read(out + "/a.txt"), QByteArray("aaa"));
    QCOMPARE(read(out + "/sub/b.txt"), QByteArray("bbbb"));
    QCOMPARE(read(out + "/sub/deep/c.txt"), QByteArray("c"));
    QCOMPARE(read(out + "/sub/mine.txt"), QByteArray("mine"));
    takeBack({QStringLiteral("extract"), std::move(undo)});
    QCOMPARE(read(out + "/a.txt"), QByteArray("old"));
    QCOMPARE(read(out + "/sub/b.txt"), QByteArray("old"));
    QVERIFY(!QFile::exists(out + "/sub/deep"));
    QCOMPARE(read(out + "/sub/mine.txt"), QByteArray("mine"));

    // A policy set before the start asks nothing.
    log = extract(core::ConflictAction::Ask, false, {"src/a.txt", "src/sub"},
                  [](core::ExtractJob& job) { job.setConflictPolicy(core::ConflictAction::Skip); });
    QCOMPARE(asked, 0);
    QCOMPARE(log.size(), 2u);
    QCOMPARE(read(out + "/a.txt"), QByteArray("old"));
    QCOMPARE(read(out + "/sub/b.txt"), QByteArray("old"));
    QCOMPARE(read(out + "/sub/deep/c.txt"), QByteArray("c"));

    // Unattended never stops: the clash is skipped and listed.
    log = extract(core::ConflictAction::Ask, false, {"src/a.txt"}, [](core::ExtractJob& job) { job.setUnattended(true); });
    QCOMPARE(asked, 0);
    QCOMPARE(log.size(), 1u);
    QCOMPARE(read(out + "/a.txt"), QByteArray("old"));

    // Aborted at the question: nothing replaced, no staging folder.
    {
        core::ExtractJob job(archive, {"src/a.txt"}, loc(out), 1);
        connect(&job, &core::Job::conflict, [&] { job.abort(); });
        runJob(job);
        QVERIFY(job.aborted());
        QCOMPARE(read(out + "/a.txt"), QByteArray("old"));
        QVERIFY(!stagingLeft(out));
    }

    // A member that is not there is a failure with its name; the rest
    // is extracted, and the bars end full.
    {
        QVERIFY(QDir().mkpath(tmp.path() + "/fresh"));
        core::ExtractJob job(archive, {"src/sub", "src/nothing"}, loc(tmp.path() + "/fresh"), 1);
        job.setTotals(4, 5);
        core::JobProgress last;
        connect(&job, &core::Job::progress, [&](const core::JobProgress& p) { last = p; });
        runJob(job);
        QCOMPARE(job.log().size(), 1u);
        QCOMPARE(job.log().front().kind, core::LogEntry::Kind::Failed);
        QVERIFY2(job.log().front().path.endsWith(QStringLiteral("/t.tar.gz/src/nothing")), qPrintable(job.log().front().path));
        QCOMPARE(read(tmp.path() + "/fresh/sub/deep/c.txt"), QByteArray("c"));
        QCOMPARE(last.phase, core::JobProgress::Phase::Done);
        QCOMPARE(last.itemsDone, last.itemsTotal);
        QCOMPARE(last.bytesDone, 5u);
        QVERIFY(!stagingLeft(tmp.path() + "/fresh"));
    }
}

void JobsTest::extractWholeArchive()
{
    // No members means all of them: the totals come from a listing, and
    // a folder that is not there yet is made (#127).
    QTemporaryDir tmp;
    makeTree(tmp.path() + "/src");
    const core::Location archive = loc(tmp.path() + "/t.tar");
    core::PackJob pack(loc(tmp.path()), {QByteArray("src")}, archive, {});
    runJob(pack);
    if (!pack.log().empty())
        QSKIP("needs bsdtar");
    const QString out = tmp.path() + "/new/deeper";
    core::ExtractJob job(archive, {}, loc(out), 0);
    core::JobProgress last;
    connect(&job, &core::Job::progress, [&](const core::JobProgress& p) { last = p; });
    runJob(job);
    QVERIFY(job.log().empty());
    QCOMPARE(read(out + "/src/sub/deep/c.txt"), QByteArray("c"));
    QVERIFY(QFileInfo(out + "/src/link").isSymLink());
    QVERIFY(!stagingLeft(out));
    QCOMPARE(last.itemsTotal, 7u);
    QCOMPARE(last.itemsDone, 7u);
    QCOMPARE(last.bytesTotal, 8u);  // 3 + 4 + 1
    // Undo takes the folders made for it as one thing.
    QCOMPARE(job.undoItems().size(), 1u);
    takeBack(entryOf(job));
    QVERIFY(!QFile::exists(tmp.path() + "/new"));

    // Not an archive: one failure, about the file, and no folder left.
    write(tmp.path() + "/bad.zip", "nothing of the kind");
    core::ExtractJob bad(loc(tmp.path() + "/bad.zip"), {}, loc(out), 0);
    runJob(bad);
    QCOMPARE(bad.log().size(), 1u);
    QVERIFY(bad.log().front().path.endsWith(QStringLiteral("/bad.zip")));
    QVERIFY(!QFile::exists(tmp.path() + "/new"));

    // A damaged member is logged by its own name, the others arrive.
    write(tmp.path() + "/ok.txt", "fine");
    write(tmp.path() + "/hurt.txt", QByteArray(400, 'h'));
    QCOMPARE(QProcess::execute(QStringLiteral("bsdtar"), {QStringLiteral("-a"), QStringLiteral("-cf"), tmp.path() + "/d.zip",
                                                          QStringLiteral("--options"), QStringLiteral("zip:compression=store"),
                                                          QStringLiteral("-C"), tmp.path(), QStringLiteral("hurt.txt"),
                                                          QStringLiteral("ok.txt")}), 0);
    QByteArray bytes = read(tmp.path() + "/d.zip");
    const auto at = bytes.indexOf("hhhh");
    QVERIFY(at > 0);
    bytes[at] = 'X';
    write(tmp.path() + "/d.zip", bytes);
    core::ExtractJob hurt(loc(tmp.path() + "/d.zip"), {}, loc(out), 0);
    runJob(hurt);
    QCOMPARE(hurt.log().size(), 1u);
    QVERIFY2(hurt.log().front().path.endsWith(QStringLiteral("/d.zip/hurt.txt")), qPrintable(hurt.log().front().path));
    QCOMPARE(read(out + "/ok.txt"), QByteArray("fine"));
}

void JobsTest::extractEncrypted_data()
{
    QTest::addColumn<QString>("file");
    QTest::addColumn<QStringList>("maker");
    const QStringList bsdtar = {"bsdtar", "-a", "--passphrase", "open-sesame", "-cf", "%", "src", "--options"};
    QTest::newRow("zip aes") << "t.zip" << (bsdtar + QStringList{"zip:encryption=aes256"});
    QTest::newRow("zip traditional") << "t.zip" << (bsdtar + QStringList{"zip:encryption=traditional"});
    QTest::newRow("7z") << "t.7z" << QStringList{"7z", "a", "-snl", "-popen-sesame", "%", "src"};
    QTest::newRow("7z names too") << "t.7z" << QStringList{"7z", "a", "-snl", "-popen-sesame", "-mhe=on", "%", "src"};
}

void JobsTest::extractEncrypted()
{
    // The job asks for the password, again when it is wrong, and places
    // nothing it could not decrypt (#126).
    QFETCH(QString, file);
    QFETCH(QStringList, maker);
    QTemporaryDir tmp;
    makeTree(tmp.path() + "/src");
    write(tmp.path() + "/src/w*.txt", "star");
    write(tmp.path() + "/src/wide.txt", "wide");
    const QString path = tmp.path() + '/' + file;
    // --options goes before the names for bsdtar.
    if (maker.first() == QStringLiteral("bsdtar")) {
        const QString options = maker.takeLast();
        maker.removeLast();
        maker.insert(1, options);
        maker.insert(1, QStringLiteral("--options"));
    }
    maker.replaceInStrings(QStringLiteral("%"), path);
    QProcess make;
    make.setWorkingDirectory(tmp.path());
    make.setStandardOutputFile(QProcess::nullDevice());
    make.start(maker.first(), maker.mid(1));
    if (!make.waitForFinished() || make.exitCode() != 0)
        QSKIP("needs bsdtar and 7z");

    // Stand-ins in front of both tools write down what they are called with.
    const QByteArray oldPath = qgetenv("PATH");
    const auto restore = qScopeGuard([&] { qputenv("PATH", oldPath); });
    QVERIFY(QDir().mkpath(tmp.path() + "/bin"));
    for (const QString tool : {"bsdtar", "7z"}) {
        const QString real = QStandardPaths::findExecutable(tool);
        if (real.isEmpty())
            continue;
        write(tmp.path() + "/bin/" + tool, QStringLiteral("#!/bin/sh\necho \"$@\" >> '%1/calls'\nexec '%2' \"$@\"\n").arg(tmp.path(), real).toUtf8());
        QVERIFY(QFile::setPermissions(tmp.path() + "/bin/" + tool, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
    }
    qputenv("PATH", QFile::encodeName(tmp.path() + "/bin:") + oldPath);

    const QString out = tmp.path() + "/out";
    QVERIFY(QDir().mkpath(out));
    QList<bool> asked;
    QByteArray worked;
    const auto extract = [&](std::vector<QByteArray> members, int strip, QList<QByteArray> answers, const QByteArray& known = {},
                             bool unattended = false) {
        asked.clear();
        core::ExtractJob job(loc(path), std::move(members), loc(out), strip);
        job.setPassword(known);
        job.setUnattended(unattended);
        connect(&job, &core::Job::passwordNeeded, &job, [&](const QString& what, bool again) {
            QCOMPARE(what, file);
            asked << again;
            if (answers.isEmpty())
                job.abort();
            else
                job.answerPassword(answers.takeFirst());
        });
        runJob(job);
        worked = job.workingPassword();
        [&] { QVERIFY(!stagingLeft(out)); }();
        return job.log();
    };

    // Wrong, wrong, right: the whole archive.
    auto log = extract({}, 0, {"no", "", "open-sesame"});
    QVERIFY2(log.empty(), qPrintable(log.empty() ? QString() : log.front().path + log.front().message));
    QCOMPARE(asked, QList<bool>({false, true, true}));
    QCOMPARE(worked, QByteArray("open-sesame"));
    QCOMPARE(read(out + "/src/sub/deep/c.txt"), QByteArray("c"));
    QCOMPARE(read(out + "/src/a.txt"), QByteArray("aaa"));
    QVERIFY(QDir(out + "/src").removeRecursively());

    // Members out of a folder, the password known: no question, they
    // land without the folder, and a * is a name.
    log = extract({"src/sub", "src/w*.txt"}, 1, {}, "open-sesame");
    QVERIFY2(log.empty(), qPrintable(log.empty() ? QString() : log.front().path + QLatin1Char(0x7c) + log.front().message));
    QVERIFY(asked.isEmpty());
    QCOMPARE(read(out + "/sub/b.txt"), QByteArray("bbbb"));
    QCOMPARE(read(out + "/w*.txt"), QByteArray("star"));
    QVERIFY(!QFile::exists(out + "/wide.txt") || maker.first() == QStringLiteral("bsdtar"));  // a pattern to bsdtar
    QVERIFY(!QFile::exists(out + "/src"));
    QVERIFY(QDir(out).removeRecursively());
    QVERIFY(QDir().mkpath(out));

    // Esc at the question, and nobody to ask: nothing lands.
    log = extract({"src/a.txt"}, 1, {"no"});
    QCOMPARE(asked, QList<bool>({false, true}));
    QVERIFY(worked.isEmpty());
    QVERIFY(QDir(out).isEmpty(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot));
    for (const std::vector<QByteArray>& members : {std::vector<QByteArray>{}, {"src/a.txt"}}) {
        log = extract(members, 0, {}, {}, true);
        QVERIFY(asked.isEmpty());
        QCOMPARE(log.size(), 1u);
        QVERIFY2(log.front().message.contains(QStringLiteral("needs a password")), qPrintable(log.front().message));
        QVERIFY(QDir(out).isEmpty(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot));
    }

    // The password never was an argument.
    const QByteArray calls = read(tmp.path() + "/calls");
    QVERIFY(calls.contains(QFile::encodeName(file)));
    QVERIFY2(!calls.contains("open-sesame"), calls.constData());
}

void JobsTest::wrongPasswordTheZipTakes()
{
    // The old zip encryption checks a password by one byte, so 1 wrong
    // one in 256 is taken, and the member comes out as rubbish: the job
    // asks again and reports nothing. Given the same password twice it
    // is the archive that is damaged, and the log says so.
    QTemporaryDir tmp;
    write(tmp.path() + "/x.txt", QByteArray(300, 'x'));
    write(tmp.path() + "/y.txt", QByteArray(300, 'y'));
    const QString zip = tmp.path() + "/t.zip";
    if (QProcess::execute("bsdtar", {"-a", "-cf", zip, "--options", "zip:encryption=traditional", "--passphrase", "pw", "-C",
                                     tmp.path(), "x.txt", "y.txt"}) != 0)
        QSKIP("needs bsdtar");
    const auto taken = [&](const QString& password, const QString& member) {
        QProcess p;
        p.start("bsdtar", {"-xOf", zip, "--passphrase", password, member});
        p.waitForFinished();
        return !p.readAllStandardError().contains("Incorrect passphrase");
    };
    QString wrong;
    for (int i = 0; i < 5000 && wrong.isEmpty(); ++i)
        if (const QString n = QString::number(i); taken(n, "x.txt") && !taken(n, "y.txt"))
            wrong = n;
    QVERIFY(!wrong.isEmpty());
    QVERIFY(QDir().mkpath(tmp.path() + "/out"));
    QList<QByteArray> answers = {wrong.toLatin1(), "", "pw"};
    QList<bool> again;
    core::ExtractJob job(loc(zip), {}, loc(tmp.path() + "/out"), 0);
    connect(&job, &core::Job::passwordNeeded, &job, [&](const QString&, bool a) {
        again << a;
        if (answers.isEmpty())
            job.abort();
        else
            job.answerPassword(answers.takeFirst());
    });
    runJob(job);
    QVERIFY(answers.isEmpty());
    QCOMPARE(again, QList<bool>({false, true, true}));
    QVERIFY2(job.log().empty(), qPrintable(job.log().empty() ? QString() : job.log().front().message));
    QCOMPARE(read(tmp.path() + "/out/x.txt"), QByteArray(300, 'x'));
    QCOMPARE(read(tmp.path() + "/out/y.txt"), QByteArray(300, 'y'));
    QCOMPARE(job.workingPassword(), QByteArray("pw"));

    QCOMPARE(QProcess::execute("bsdtar", {"-a", "-cf", zip, "--options", "zip:encryption=traditional,zip:compression=store",
                                          "--passphrase", "pw", "-C", tmp.path(), "x.txt", "y.txt"}), 0);
    QByteArray bytes = read(zip);
    bytes[200] = static_cast<char>(~bytes[200]);  // in the 300 bytes of x.txt
    write(zip, bytes);
    QVERIFY(QDir().mkpath(tmp.path() + "/again"));
    answers = {"pw", "pw"};
    core::ExtractJob damaged(loc(zip), {}, loc(tmp.path() + "/again"), 0);
    connect(&damaged, &core::Job::passwordNeeded, &damaged, [&] {
        if (answers.isEmpty())
            damaged.abort();
        else
            damaged.answerPassword(answers.takeFirst());
    });
    runJob(damaged);
    QVERIFY(answers.isEmpty() && !damaged.aborted());
    QCOMPARE(damaged.log().size(), 1u);
    QVERIFY2(damaged.log().front().path.endsWith(QStringLiteral("/t.zip/x.txt")), qPrintable(damaged.log().front().path));
    QVERIFY(!QFile::exists(tmp.path() + "/again/x.txt"));  // no rubbish placed
}

void JobsTest::sameFileByAnotherPath()
{
    // link -> a: the two paths differ as text and are one place (#148).
    QTemporaryDir tmp;
    QVERIFY(QDir().mkpath(tmp.path() + "/a/sub"));
    write(tmp.path() + "/a/f", "content");
    QVERIFY(QFile::link(tmp.path() + "/a", tmp.path() + "/link"));
    const auto run = [&](const QString& source, const QString& into, bool move) {
        core::TransferJob job({loc(source)}, loc(into), move);
        job.setConflictPolicy(core::ConflictAction::Overwrite);
        connect(&job, &core::Job::failure, &job, [&job] { job.answerError(core::ErrorAction::Skip, false); });
        runJob(job);
        QStringList messages;
        for (const core::LogEntry& e : job.log())
            messages << e.message;
        return messages;
    };
    // A file onto itself: Overwrite used to put it in the trash first,
    // and then had nothing to copy.
    for (const bool move : {false, true}) {
        QCOMPARE(run(tmp.path() + "/a/f", tmp.path() + "/link", move), QStringList{"source and target are the same"});
        QCOMPARE(read(tmp.path() + "/a/f"), QByteArray("content"));
    }
    // And a hard link of it, as cp says too.
    QVERIFY(QDir().mkpath(tmp.path() + "/b"));
    QCOMPARE(::link(QFile::encodeName(tmp.path() + "/a/f").constData(), QFile::encodeName(tmp.path() + "/b/f").constData()), 0);
    QCOMPARE(run(tmp.path() + "/a/f", tmp.path() + "/b", false), QStringList{"source and target are the same"});
    QCOMPARE(read(tmp.path() + "/b/f"), QByteArray("content"));
    // A folder onto itself, and into itself by the other road.
    QCOMPARE(run(tmp.path() + "/a/sub", tmp.path() + "/link", false), QStringList{"source and target are the same"});
    QCOMPARE(run(tmp.path() + "/a", tmp.path() + "/link/sub", false), QStringList{"cannot copy a folder into itself"});
    QCOMPARE(run(tmp.path() + "/a", tmp.path() + "/link", true), QStringList{"cannot copy a folder into itself"});
    QVERIFY(QDir(tmp.path() + "/a/sub").isEmpty());
    // A link to a folder is copied as a link: next to its target is fine.
    QCOMPARE(run(tmp.path() + "/link", tmp.path() + "/a/sub", false), QStringList{});
    QVERIFY(QFileInfo(tmp.path() + "/a/sub/link").isSymLink());
}

void JobsTest::deleteForAllStillReports()
{
    // "Delete permanently, for all" answers "no trash here" for the rest
    // of the job; a delete that then fails is still asked about and
    // logged (#147). It used to count as done, with an empty log.
    if (::geteuid() == 0)
        QSKIP("root is never denied");
    QTemporaryDir other(QStringLiteral("/dev/shm/superfar-test-XXXXXX"));
    if (!other.isValid())
        QSKIP("needs /dev/shm");
    write(other.path() + "/plain", "p");
    QVERIFY(QDir().mkpath(other.path() + "/locked"));
    write(other.path() + "/locked/f", "f");
    QVERIFY(QFile::setPermissions(other.path() + "/locked", QFile::ReadOwner | QFile::ExeOwner));
    const auto unlock = qScopeGuard([&] {
        QFile::setPermissions(other.path() + "/locked", QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    });
    core::RemoveJob job({loc(other.path() + "/plain"), loc(other.path() + "/locked")}, false);
    int offered = 0, others = 0;
    connect(&job, &core::Job::failure, &job, [&](const core::Failure& f) {
        if (f.offerDelete) {
            ++offered;
            job.answerError(core::ErrorAction::DeletePermanently, true);
        } else {
            ++others;
            job.answerError(core::ErrorAction::Skip, false);
        }
    });
    runJob(job);
    if (offered == 0)
        QSKIP("there is a trash on /dev/shm here");
    QCOMPARE(offered, 1);  // for all
    QVERIFY(!QFile::exists(other.path() + "/plain"));
    QVERIFY(QFile::exists(other.path() + "/locked/f"));
    QCOMPARE(others, 2);  // the file, then the folder it is still in
    QCOMPARE(job.log().size(), 2u);
    for (const core::LogEntry& e : job.log())
        QCOMPARE(e.kind, core::LogEntry::Kind::Failed);
    QVERIFY(job.log().front().path.endsWith(QStringLiteral("/locked/f")));
}

void JobsTest::packSkipPauseAndFailure()
{
    // One archive has nothing to skip, a paused pack stops packing, and
    // a pack that failed leaves no archive that looks whole (#145).
    QTemporaryDir tmp;
    const QString root = tmp.path() + "/src";
    QVERIFY(QDir().mkpath(root));
    QVERIFY(QDir().mkpath(tmp.path() + "/out"));
    write(root + "/a.txt", "aaa");
    {
        // A member that cannot be packed: what bsdtar made of the rest
        // is not the archive that was asked for.
        const QString tar = tmp.path() + "/out/part.tar";
        core::PackJob job(loc(root), {"a.txt", "gone.txt"}, loc(tar), {});
        runJob(job);
        if (!job.log().empty() && job.log().front().message.contains(QLatin1String("not installed")))
            QSKIP("bsdtar not available");
        QCOMPARE(job.log().size(), 1u);
        QCOMPARE(job.log().front().kind, core::LogEntry::Kind::Failed);
        QVERIFY2(job.log().front().message.contains(QLatin1String("gone.txt")), qPrintable(job.log().front().message));
        QVERIFY(!QFile::exists(tar));
        QVERIFY(job.undoItems().empty());
    }

    // Stand-ins from here on, called as bsdtar -a -cvf <archive> ...
    QVERIFY(QDir().mkpath(tmp.path() + "/bin"));
    const QByteArray path = qgetenv("PATH");
    qputenv("PATH", QFile::encodeName(tmp.path() + "/bin") + ':' + path);
    const auto restore = qScopeGuard([&] { qputenv("PATH", path); });
    const auto standIn = [&](const QByteArray& script) {
        QFile::remove(tmp.path() + "/bin/bsdtar");
        write(tmp.path() + "/bin/bsdtar", "#!/bin/sh\n" + script);
        return QFile::setPermissions(tmp.path() + "/bin/bsdtar", QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    };
    {
        // Two members, then more lines than a pipe holds. Skip between
        // them used to end the reading: the tool blocked on its output
        // and the job waited for it for ever.
        QVERIFY(standIn("echo 'a one' >&2\nsleep 0.1\necho 'a two' >&2\nsleep 0.3\n"
                        "yes 'a filler' | head -n 40000 >&2\n: > \"$3\"\n"));
        const QString tar = tmp.path() + "/out/many.tar";
        core::PackJob job(loc(root), {"a.txt"}, loc(tar), {});
        QVERIFY(!job.canSkip());
        bool skipped = false;
        connect(&job, &core::Job::progress, &job, [&](const core::JobProgress& p) {
            if (!skipped && p.itemsDone > 0) {
                skipped = true;
                job.skip();
            }
        });
        QSignalSpy done(&job, &core::Job::finished);
        job.start();
        QVERIFY(done.wait(20000));
        QVERIFY(skipped);
        QVERIFY2(job.log().empty(), job.log().empty() ? "" : qPrintable(job.log().front().message));
        QVERIFY(QFile::exists(tar));
    }
    {
        // Writes its archive at once: paused before it starts, it must
        // not get that far.
        QVERIFY(standIn(": > \"$3\"\necho 'a a.txt' >&2\n"));
        const QString tar = tmp.path() + "/out/paused.tar";
        core::PackJob job(loc(root), {"a.txt"}, loc(tar), {});
        connect(&job, &core::Job::progress, &job, [&](const core::JobProgress& p) {
            if (p.phase == core::JobProgress::Phase::Scanning)
                job.setPaused(true);
        }, Qt::DirectConnection);  // in the worker, before it starts the tool
        QSignalSpy done(&job, &core::Job::finished);
        job.start();
        QTest::qWait(600);
        QVERIFY(job.paused());
        QVERIFY(done.isEmpty());
        QVERIFY(!QFile::exists(tar));
        job.setPaused(false);
        QVERIFY(done.wait(5000));
        QVERIFY(job.log().empty());
        QVERIFY(QFile::exists(tar));
    }
    {
        // Abort takes the tool and its archive away.
        QVERIFY(standIn(": > \"$3\"\necho 'a one' >&2\nsleep 0.1\necho 'a two' >&2\nsleep 30\n"));
        const QString tar = tmp.path() + "/out/aborted.tar";
        core::PackJob job(loc(root), {"a.txt"}, loc(tar), {});
        connect(&job, &core::Job::progress, &job, [&](const core::JobProgress& p) {
            if (p.itemsDone > 0)
                job.abort();
        });
        QSignalSpy done(&job, &core::Job::finished);
        job.start();
        QVERIFY(done.wait(5000));
        QVERIFY(job.aborted());
        QVERIFY(!QFile::exists(tar));
    }
}

void JobsTest::stoppedCopyLeavesNothing()
{
    // A copy that stops in the middle of a file left the part it had
    // written under the file's name (#144). A limit on file size makes
    // the write fail partway, every time; Skip, Abort and Retry all find
    // the place clean, and a file that was there before is not touched.
    QTemporaryDir tmp;
    write(tmp.path() + "/big.bin", QByteArray(4 << 20, 'x'));
    write(tmp.path() + "/small.txt", "s");
    const QString out = tmp.path() + "/out";
    QVERIFY(QDir().mkpath(out));
    struct rlimit before {};
    QCOMPARE(::getrlimit(RLIMIT_FSIZE, &before), 0);
    const auto limit = [&](bool on) {
        struct rlimit now = before;
        if (on)
            now.rlim_cur = 1 << 20;
        ::setrlimit(RLIMIT_FSIZE, &now);
    };
    const auto oldHandler = ::signal(SIGXFSZ, SIG_IGN);
    const auto restore = qScopeGuard([&] {
        limit(false);
        ::signal(SIGXFSZ, oldHandler);
    });

    enum class Answer { Skip, Abort, Retry };
    for (const Answer answer : {Answer::Skip, Answer::Abort, Answer::Retry}) {
        for (const bool move : {false, true}) {
            limit(true);
            core::TransferJob job({loc(tmp.path() + "/big.bin"), loc(tmp.path() + "/small.txt")}, loc(out), move);
            int asked = 0;
            qint64 partial = -1;
            QSignalSpy conflicts(&job, &core::Job::conflict);
            connect(&job, &core::Job::failure, &job, [&](const core::Failure&) {
                if (++asked == 1)
                    partial = QFileInfo(out + "/big.bin").size();
                if (answer == Answer::Retry && asked == 1) {
                    limit(false);  // whatever was in the way is gone
                    job.answerError(core::ErrorAction::Retry, false);
                } else {
                    job.answerError(answer == Answer::Abort ? core::ErrorAction::Abort : core::ErrorAction::Skip, false);
                }
            });
            runJob(job);
            limit(false);
            if (asked == 0 && !move)
                QSKIP("this filesystem copies without writing (a reflink): nothing to stop");
            QVERIFY(asked <= 1);
            QVERIFY(conflicts.isEmpty());  // not against its own leftover
            if (asked == 0) {
                // A move within one filesystem is a rename: nothing is written.
                QCOMPARE(QFileInfo(out + "/big.bin").size(), qint64(4) << 20);
            } else if (answer == Answer::Retry) {
                QCOMPARE(QFileInfo(out + "/big.bin").size(), qint64(4) << 20);
                QVERIFY(job.log().empty());
            } else {
                QVERIFY2(!QFile::exists(out + "/big.bin"), qPrintable(QString::number(partial)));
            }
            // Back to the start for the next round.
            for (const char* name : {"/big.bin", "/small.txt"}) {
                if (!QFile::exists(tmp.path() + name))
                    QVERIFY(QFile::rename(out + name, tmp.path() + name));
                QFile::remove(out + name);
            }
        }
    }
    // Refused because something is there: that something stays.
    write(out + "/small.txt", "mine");
    core::TransferJob refused({loc(tmp.path() + "/small.txt")}, loc(out), false);
    refused.setConflictPolicy(core::ConflictAction::Skip);
    runJob(refused);
    QCOMPARE(read(out + "/small.txt"), QByteArray("mine"));
}

void JobsTest::extractLiteralNames()
{
    // bsdtar reads member names as patterns; a marked member is a name
    // (#143): the one with brackets is not its neighbour without them.
    QTemporaryDir tmp;
    QVERIFY(QDir().mkpath(tmp.path() + "/src/d[1]"));
    write(tmp.path() + "/src/file[1].txt", "brackets");
    write(tmp.path() + "/src/file1.txt", "plain");
    write(tmp.path() + "/src/a*b", "star");
    write(tmp.path() + "/src/aXb", "x");
    write(tmp.path() + "/src/what?", "mark");
    write(tmp.path() + "/src/back\\slash", "bs");
    write(tmp.path() + "/src/d[1]/in", "inside");
    const QString tar = tmp.path() + "/t.tar";
    if (QProcess::execute("bsdtar", {"-cf", tar, "-C", tmp.path(), "src"}) != 0)
        QSKIP("needs bsdtar");
    const QString out = tmp.path() + "/out";
    QVERIFY(QDir().mkpath(out));
    core::ExtractJob job(loc(tar), {"src/file[1].txt", "src/a*b", "src/what?", "src/back\\slash", "src/d[1]"}, loc(out), 1);
    runJob(job);
    QVERIFY2(job.log().empty(), qPrintable(job.log().empty() ? QString() : job.log().front().path + job.log().front().message));
    QCOMPARE(QDir(out).entryList(QDir::AllEntries | QDir::NoDotAndDotDot, QDir::Name),
             QStringList({"a*b", "back\\slash", "d[1]", "file[1].txt", "what?"}));
    QCOMPARE(read(out + "/file[1].txt"), QByteArray("brackets"));
    QCOMPARE(read(out + "/d[1]/in"), QByteArray("inside"));
}

void JobsTest::extractMergesAndKeepsModes()
{
    // A folder the archive holds read-only is still placed, merged
    // into and left with its mode.
    QTemporaryDir tmp;
    QVERIFY(QDir().mkpath(tmp.path() + "/src/ro/inner"));
    write(tmp.path() + "/src/ro/f.txt", "f");
    write(tmp.path() + "/src/ro/inner/g.txt", "g");
    const auto mode = [](const QString& path, mode_t m) { return ::chmod(QFile::encodeName(path).constData(), m) == 0; };
    QVERIFY(mode(tmp.path() + "/src/ro/inner", 0555));
    QVERIFY(mode(tmp.path() + "/src/ro", 0555));
    const core::Location archive = loc(tmp.path() + "/t.tar");
    core::PackJob pack(loc(tmp.path()), {QByteArray("src")}, archive, {});
    runJob(pack);
    const auto unlock = qScopeGuard([&] {
        for (const char* d : {"/src/ro", "/src/ro/inner", "/out/ro", "/out/ro/inner", "/merged/ro", "/merged/ro/inner"})
            mode(tmp.path() + QLatin1String(d), 0755);
    });
    if (!pack.log().empty())
        QSKIP("needs bsdtar");
    const auto modeOf = [](const QString& path) {
        struct stat st {};
        return ::stat(QFile::encodeName(path).constData(), &st) == 0 ? int(st.st_mode & 0777) : -1;
    };

    QVERIFY(QDir().mkpath(tmp.path() + "/out"));
    core::ExtractJob fresh(archive, {"src/ro"}, loc(tmp.path() + "/out"), 1);
    runJob(fresh);
    QVERIFY2(fresh.log().empty(), fresh.log().empty() ? "" : qPrintable(fresh.log().front().message));
    QCOMPARE(read(tmp.path() + "/out/ro/inner/g.txt"), QByteArray("g"));
    QCOMPARE(modeOf(tmp.path() + "/out/ro"), 0555);
    QCOMPARE(modeOf(tmp.path() + "/out/ro/inner"), 0555);
    QCOMPARE(fresh.undoItems().size(), 1u);
    QVERIFY(!stagingLeft(tmp.path() + "/out"));

    QVERIFY(QDir().mkpath(tmp.path() + "/merged/ro"));
    write(tmp.path() + "/merged/ro/mine.txt", "mine");
    core::ExtractJob merged(archive, {"src/ro"}, loc(tmp.path() + "/merged"), 1);
    runJob(merged);
    QVERIFY2(merged.log().empty(), merged.log().empty() ? "" : qPrintable(merged.log().front().message));
    QCOMPARE(read(tmp.path() + "/merged/ro/f.txt"), QByteArray("f"));
    QCOMPARE(read(tmp.path() + "/merged/ro/inner/g.txt"), QByteArray("g"));
    QCOMPARE(read(tmp.path() + "/merged/ro/mine.txt"), QByteArray("mine"));
    QCOMPARE(modeOf(tmp.path() + "/merged/ro/inner"), 0555);
    QVERIFY(!stagingLeft(tmp.path() + "/merged"));
}

void JobsTest::extractSkipPauseAbort()
{
    // While bsdtar runs: Skip leaves out the member it was writing,
    // Pause stops the child, Abort kills it and leaves nothing behind.
    // A stand-in bsdtar that is slow on its first member makes the
    // moments certain.
    QTemporaryDir tmp;
    QVERIFY(QDir().mkpath(tmp.path() + "/bin"));
    QVERIFY(QDir().mkpath(tmp.path() + "/out"));
    write(tmp.path() + "/bin/bsdtar",
          "#!/bin/sh\n"
          "dir=$4\n"
          "printf 'x slow.bin' >&2\n"
          "echo slow > \"$dir/slow.bin\"\n"
          "sleep 0.5\n"
          "printf '\\nx quick.txt\\n' >&2\n"
          "echo quick > \"$dir/quick.txt\"\n");
    QVERIFY(QFile::setPermissions(tmp.path() + "/bin/bsdtar", QFile::Permissions(0x7755)));
    write(tmp.path() + "/t.tar", "not read");
    const QByteArray path = qgetenv("PATH");
    qputenv("PATH", QFile::encodeName(tmp.path() + "/bin") + ':' + path);
    const auto restore = qScopeGuard([&] { qputenv("PATH", path); });
    const QString out = tmp.path() + "/out";
    const auto staged = [&](const char* name) {
        const QStringList dirs = QDir(out).entryList({QStringLiteral(".superfar-extract-*")}, QDir::Dirs | QDir::Hidden);
        return !dirs.isEmpty() && QFile::exists(out + '/' + dirs.front() + '/' + QLatin1String(name));
    };
    const auto whenSlow = [](core::ExtractJob& job, std::function<void()> then) {
        auto once = std::make_shared<bool>(false);
        connect(&job, &core::Job::progress, &job, [once, then = std::move(then)](const core::JobProgress& p) {
            if (!*once && p.currentName == QLatin1String("slow.bin")) {
                *once = true;
                then();
            }
        });
    };

    {
        core::ExtractJob job(loc(tmp.path() + "/t.tar"), {"slow.bin", "quick.txt"}, loc(out), 0);
        whenSlow(job, [&] { job.skip(); });
        runJob(job);
        QCOMPARE(job.log().size(), 1u);
        QCOMPARE(job.log().front().kind, core::LogEntry::Kind::Skipped);
        QVERIFY2(job.log().front().path.endsWith(QStringLiteral("/t.tar/slow.bin")), qPrintable(job.log().front().path));
        QVERIFY(!QFile::exists(out + "/slow.bin"));
        QCOMPARE(read(out + "/quick.txt"), QByteArray("quick\n"));
        QVERIFY(!stagingLeft(out));
        QVERIFY(QFile::remove(out + "/quick.txt"));
    }
    {
        core::ExtractJob job(loc(tmp.path() + "/t.tar"), {"slow.bin", "quick.txt"}, loc(out), 0);
        whenSlow(job, [&] { job.setPaused(true); });
        QSignalSpy done(&job, &core::Job::finished);
        job.start();
        QTest::qWait(1200);  // well past the stand-in's half second
        QVERIFY(job.paused());
        QVERIFY(done.isEmpty());
        QVERIFY(staged("slow.bin"));
        QVERIFY(!staged("quick.txt"));  // stopped where it was
        job.setPaused(false);
        QTRY_VERIFY(!done.isEmpty());
        QVERIFY(job.log().empty());
        QCOMPARE(read(out + "/slow.bin"), QByteArray("slow\n"));
        QCOMPARE(read(out + "/quick.txt"), QByteArray("quick\n"));
        QVERIFY(!stagingLeft(out));
        QVERIFY(QFile::remove(out + "/slow.bin") && QFile::remove(out + "/quick.txt"));
    }
    {
        core::ExtractJob job(loc(tmp.path() + "/t.tar"), {"slow.bin", "quick.txt"}, loc(out), 0);
        whenSlow(job, [&] { job.abort(); });
        runJob(job);
        QVERIFY(job.aborted());
        QVERIFY(job.undoItems().empty());
        QVERIFY(QDir(out).entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot).isEmpty());
    }
}

void JobsTest::undoOfAnAbortedJob()
{
    // A job aborted halfway records the part it did; an undo aborted
    // halfway leaves the rest to be undone later.
    QTemporaryDir tmp;
    QVERIFY(QDir().mkpath(tmp.path() + "/dst"));
    std::vector<core::Location> sources;
    for (int i = 0; i < 300; ++i) {
        write(tmp.path() + QString("/f%1").arg(i), QByteArray(64, 'x'));
        sources.push_back(loc(tmp.path() + QString("/f%1").arg(i)));
    }
    core::TransferJob job(sources, loc(tmp.path() + "/dst"), false);
    connect(&job, &core::Job::progress, [&](const core::JobProgress& p) {
        if (p.phase == core::JobProgress::Phase::Running && p.itemsDone >= 20)
            job.abort();
    });
    runJob(job);
    QVERIFY(job.aborted());
    const size_t copied = static_cast<size_t>(QDir(tmp.path() + "/dst").entryList(QDir::Files).size());
    QCOMPARE(job.undoItems().size(), copied);

    takeBack(entryOf(job));
    QCOMPARE(QDir(tmp.path() + "/dst").entryList(QDir::Files).size(), 0);

    // Thirty files moved; something sits where f10 was. The undo goes
    // backwards, asks about it, and is aborted there: f11 and up are
    // back, the ten before it wait for the next undo.
    sources.resize(30);
    core::TransferJob mv(sources, loc(tmp.path() + "/dst"), true);
    runJob(mv);
    QCOMPARE(mv.undoItems().size(), 30u);
    write(tmp.path() + "/f10", "in the way");
    core::UndoJob undo(entryOf(mv), false);
    connect(&undo, &core::Job::conflict, [&](const core::Conflict& c) {
        QCOMPARE(c.name, QStringLiteral("f10"));
        undo.abort();
    });
    runJob(undo);
    QVERIFY(undo.aborted());
    QVERIFY(QFile::exists(tmp.path() + "/f29"));
    QVERIFY(!QFile::exists(tmp.path() + "/f9"));
    // f10 itself too: it was asked about, not undone, and used to be
    // dropped from what remains (#174).
    QCOMPARE(undo.remaining().items.size(), 11u);
    QCOMPARE(undo.undoItems().size(), 19u);
    takeBack(undo.remaining(), 1);  // nobody there to ask now: f10 is skipped, and logged
    QVERIFY(QFile::exists(tmp.path() + "/f0"));
    QCOMPARE(QDir(tmp.path() + "/dst").entryList(QDir::Files), QStringList({"f10"}));
    // With the way cleared, the same entry still knows of it.
    QVERIFY(QFile::remove(tmp.path() + "/f10"));
    core::UndoEntry last = undo.remaining();
    last.items.erase(last.items.begin(), last.items.begin() + 10);
    takeBack(last);
    QCOMPARE(QDir(tmp.path() + "/dst").entryList(QDir::Files).size(), 0);
    QVERIFY(QFile::exists(tmp.path() + "/f10"));
}

void JobsTest::permanentDeleteRecordsNothing()
{
    QTemporaryDir tmp;
    makeTree(tmp.path() + "/src");
    core::RemoveJob job({loc(tmp.path() + "/src")}, true);
    runJob(job);
    QVERIFY(!QFile::exists(tmp.path() + "/src"));
    QVERIFY(job.undoItems().empty());
}

void JobsTest::queuedJobsWaitTheirTurn()
{
    QTemporaryDir tmp;
    QVERIFY(QDir().mkpath(tmp.path() + "/dst"));
    for (const char* name : {"a", "b", "c", "d", "e", "f"})
        write(tmp.path() + "/" + name, name);
    write(tmp.path() + "/dst/a", "there already");
    write(tmp.path() + "/dst/f", "there already");
    const core::Location dst = loc(tmp.path() + "/dst");
    auto copyOf = [&](const char* name) { return new core::TransferJob({loc(tmp.path() + "/" + name)}, dst, false, this); };
    auto there = [&](const char* name) { return read(tmp.path() + "/dst/" + name) == QByteArray(name); };

    core::JobQueue queue;
    // The first job asks about a and waits for an answer: it is running.
    core::Job* first = copyOf("a");
    QSignalSpy asked(first, &core::Job::conflict);
    queue.add(first, false);
    QTRY_COMPARE(asked.size(), 1);

    // Queued behind it: not started. Started the usual way: beside it.
    core::Job* second = copyOf("b");
    queue.add(second, true);
    core::Job* beside = copyOf("c");
    queue.add(beside, false);
    QTRY_VERIFY(there("c"));
    QTRY_COMPARE(queue.count(), 2);
    QVERIFY(!second->hasStarted());
    QVERIFY(!there("b"));

    // Start now stops the waiting.
    core::Job* eager = copyOf("e");
    queue.add(eager, true);
    QVERIFY(!eager->hasStarted());
    queue.startNow(eager);
    QTRY_VERIFY(there("e"));

    // An aborted queued job ends without having run.
    core::Job* dropped = copyOf("d");
    queue.add(dropped, true);
    QSignalSpy droppedEnded(dropped, &core::Job::finished);
    dropped->abort();
    QTRY_COMPARE(droppedEnded.size(), 1);
    QVERIFY(dropped->aborted());
    QVERIFY(!dropped->hasStarted());
    dropped->start();  // and cannot be started after
    QVERIFY(!dropped->hasStarted());

    // The first one ends: the one queued behind it runs.
    QVERIFY(!second->hasStarted());
    first->answerConflict(core::ConflictAction::Skip, false);
    QTRY_VERIFY(there("b"));
    QTRY_COMPARE(queue.count(), 0);
    QVERIFY(!there("d"));

    // A job that ends by abort lets the next one go as well, and a
    // paused one holds it: it has not ended.
    core::Job* blocked = copyOf("f");
    QSignalSpy blockedAsked(blocked, &core::Job::conflict);
    queue.add(blocked, false);
    QTRY_COMPARE(blockedAsked.size(), 1);
    core::Job* after = copyOf("d");
    queue.add(after, true);
    blocked->setPaused(true);
    QTest::qWait(50);
    QVERIFY(!after->hasStarted());
    blocked->abort();
    QTRY_VERIFY(there("d"));
    QTRY_COMPARE(queue.count(), 0);
    // With nothing ahead a queued job starts at once.
    QFile::remove(tmp.path() + "/dst/b");
    core::Job* alone = copyOf("b");
    queue.add(alone, true);
    QVERIFY(alone->hasStarted());
    QTRY_VERIFY(there("b"));
    QTRY_COMPARE(queue.count(), 0);
}

void JobsTest::deniedItemsOfferAdministrator()
{
    if (::geteuid() == 0)
        QSKIP("root is never denied");
    QVERIFY(core::admin::available());  // the stand-in backend file, see main()
    QTemporaryDir tmp;
    QVERIFY(QDir().mkpath(tmp.path() + "/ro"));
    write(tmp.path() + "/f.txt", "f");
    write(tmp.path() + "/ro/kept.txt", "kept");
    QCOMPARE(::chmod(QFile::encodeName(tmp.path() + "/ro").constData(), 0555), 0);
    struct Unlock {
        QByteArray path;
        ~Unlock() { ::chmod(path.constData(), 0755); }
    } unlock{QFile::encodeName(tmp.path() + "/ro")};

    // The answers given here are never "as administrator": that would
    // ask the developer's own polkit agent. What is checked is the offer.
    auto offered = [&](core::Job& job, core::ErrorAction answer = core::ErrorAction::Skip) {
        QList<bool> offers;
        connect(&job, &core::Job::failure, [&](const core::Failure& f) {
            offers << f.offerAdmin;
            job.answerError(answer, false);
        });
        runJob(job);
        return offers;
    };
    // A copy into a folder that is not ours to write to, a move out of
    // it, a delete in it, a chmod of what is not ours: denied, local.
    {
        core::TransferJob job({loc(tmp.path() + "/f.txt")}, loc(tmp.path() + "/ro"), false);
        QCOMPARE(offered(job), QList<bool>({true}));
        QCOMPARE(job.log().size(), 1u);
    }
    {
        core::TransferJob job({loc(tmp.path() + "/ro/kept.txt")}, loc(tmp.path()), true);
        QCOMPARE(offered(job), QList<bool>({true}));
        QVERIFY(QFile::exists(tmp.path() + "/ro/kept.txt"));
    }
    {
        core::RemoveJob job({loc(tmp.path() + "/ro/kept.txt")}, true);
        QCOMPARE(offered(job), QList<bool>({true}));
    }
    {
        // A folder: it cannot be made there, and is asked about once.
        makeTree(tmp.path() + "/tree");
        core::TransferJob job({loc(tmp.path() + "/tree")}, loc(tmp.path() + "/ro"), false);
        QCOMPARE(offered(job), QList<bool>({true}));
        QVERIFY(!QFile::exists(tmp.path() + "/ro/tree"));
    }
    {
        core::AttributeChange change;
        change.mode = 0700;
        core::AttributesJob job({loc(QStringLiteral("/etc/hostname"))}, change);
        if (QFile::exists(QStringLiteral("/etc/hostname")))
            QCOMPARE(offered(job), QList<bool>({true}));
    }
    // A failure that is not about permission carries no offer.
    {
        core::TransferJob job({loc(tmp.path() + "/gone.txt")}, loc(tmp.path()), false);
        QCOMPARE(offered(job), QList<bool>({false}));
    }
    // Unattended never asks, so never escalates: the item is a failure
    // in the log, as before.
    {
        core::TransferJob job({loc(tmp.path() + "/f.txt")}, loc(tmp.path() + "/ro"), false);
        job.setUnattended(true);
        QCOMPARE(offered(job), QList<bool>());
        QCOMPARE(job.log().size(), 1u);
        QCOMPARE(job.log().front().kind, core::LogEntry::Kind::Failed);
    }
    // "Skip, for all" is a policy like any other.
    {
        write(tmp.path() + "/g.txt", "g");
        core::TransferJob job({loc(tmp.path() + "/f.txt"), loc(tmp.path() + "/g.txt")}, loc(tmp.path() + "/ro"), false);
        int asked = 0;
        connect(&job, &core::Job::failure, [&](const core::Failure&) {
            ++asked;
            job.answerError(core::ErrorAction::Skip, true);
        });
        runJob(job);
        QCOMPARE(asked, 1);
        QCOMPARE(job.log().size(), 2u);
    }
}

int main(int argc, char** argv)
{
    // A home and a trash of the test's own, set before GLib reads them.
    // The home trash serves files on the home's filesystem, so with the
    // home beside the temp folders the trash works wherever those are.
    // tools/private-bus.sh has made both already, for the bus it started.
    QTemporaryDir own;
    const QString given = QString::fromLocal8Bit(qgetenv("SUPERFAR_TEST_HOME"));
    struct { QString dir; QString path() const { return dir; } } home{given.isEmpty() ? own.path() : given};
    qputenv("HOME", QFile::encodeName(home.path()));
    qputenv("XDG_DATA_HOME", QFile::encodeName(home.path() + "/data"));
    // GVfs's admin backend counts as installed (its file is there):
    // the offer to go on as administrator does not depend on the
    // machine the tests run on.
    QDir().mkpath(home.path() + "/sys/gvfs/mounts");
    if (QFile backend(home.path() + "/sys/gvfs/mounts/admin.mount"); !backend.open(QIODevice::WriteOnly))
        return 1;
    qputenv("XDG_DATA_DIRS", QFile::encodeName(home.path() + "/sys") + ":/usr/local/share:/usr/share");
    QCoreApplication app(argc, argv);
    JobsTest test;
    QTEST_SET_MAIN_SOURCE_PATH
    return QTest::qExec(&test, argc, argv);
}
#include "test_jobs.moc"
