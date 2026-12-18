// MainWindow, the jobs: copy, move, extract and remove from the keys,
// the clipboard and drops, and what follows a job. See mainwindow.cpp
// for the rest of the class.
#include "mainwindow.h"

#include "counted.h"
#include "core/admin.h"
#include "core/jobs/extract.h"
#include "core/jobs/link.h"
#include "core/jobs/remove.h"
#include "core/jobs/transfer.h"
#include "core/jobs/undo.h"
#include "core/trash.h"
#include "jobs/bars.h"
#include "jobs/strip.h"
#include "pane/pane.h"
#include "tree.h"
#include "uris.h"

#include <QApplication>
#include <QClipboard>
#include <QFile>
#include <algorithm>

void MainWindow::startTransfer(bool move)
{
    Tab* tab = active_->activeTab();
    if (tab->isArchive()) {
        // Out of an archive: an extract job, which asks as a copy does.
        const std::vector<QByteArray> members = tab->archiveMembers();
        if (members.empty())
            return;
        const core::Location dest = otherPane()->activeTab()->location();
        PromptBar* bar = strip_->prompt(tr("Extract %1 to").arg(tab->selectionText()), tr("Extract"), dest.displayPath(), true);
        const core::Location archive = tab->archiveFile();
        const int depth = tab->archiveDepth();
        const core::Location from = tab->location();
        const auto totals = tab->archiveTotals(members);
        const QByteArray password = tab->archivePassword();
        connect(bar, &PromptBar::accepted, this,
                [this, bar, tab = QPointer<Tab>(tab), from, archive, members, depth, totals, password](const QString& text) {
            const core::Location target = core::Location::fromCommandLine(QFile::encodeName(text.trimmed()));
            if (!target.isValid())
                return;
            auto* job = new core::ExtractJob(archive, members, target, depth);
            job->setTotals(totals.first, totals.second);
            // One password per stay in the archive: what opened it for
            // this job serves the next.
            job->setPassword(password);
            connect(job, &core::Job::finished, this, [job, tab, archive] {
                if (tab && tab->archiveFile() == archive && !job->workingPassword().isEmpty())
                    tab->setArchivePassword(job->workingPassword());
            });
            job->setSubject(counted(static_cast<qint64>(members.size()), tr("item"), tr("items")));
            job->setPlan(tr("%1 from %2 to %3").arg(job->subject(), archive.displayPath(), target.displayPath()));
            runJob(job, tab, from, target, bar->queued());
        });
        return;
    }
    const auto sources = tab->selectedLocations();
    if (sources.empty())
        return;
    const core::Location dest = otherPane()->activeTab()->location();
    const QString verb = move ? tr("Move") : tr("Copy");
    const QString what = tab->selectionText();
    // Into an administrator tab: say whose the new files will be.
    PromptBar* bar = strip_->prompt(core::admin::isAdmin(dest) ? tr("%1 %2, to belong to root, to").arg(verb, what)
                                                               : tr("%1 %2 to").arg(verb, what),
                                    verb, dest.displayPath(), true);
    // The folder the items were taken from, as it was when the prompt
    // opened: the tab may have moved on, or closed, by the time it is
    // accepted.
    const core::Location from = tab->location();
    connect(bar, &PromptBar::accepted, this, [this, bar, tab = QPointer<Tab>(tab), from, sources, move, what](const QString& text) {
        const core::Location target = core::Location::fromCommandLine(QFile::encodeName(text.trimmed()));
        if (!target.isValid())
            return;
        if (move && tab && tab->location() == from)
            tab->aboutToRemove(sources);
        auto* job = new core::TransferJob(sources, target, move);
        job->setSubject(what);
        job->setPlan(tr("%1 from %2 to %3").arg(what, from.displayPath(), target.displayPath()));
        runJob(job, tab, from, target, bar->queued());
    });
}

void MainWindow::startLink()
{
    Tab* tab = active_->activeTab();
    if (tab->isArchive()) {
        active_->showMessage(tr("Archives are read-only here"));
        return;
    }
    const auto sources = tab->selectedLocations();
    if (sources.empty())
        return;
    const QString what = tab->selectionText();
    PromptBar* bar = strip_->prompt(tr("Link to %1 in").arg(what), tr("Link"),
                                    otherPane()->activeTab()->location().displayPath(), true);
    const core::Location from = tab->location();
    connect(bar, &PromptBar::accepted, this, [this, bar, tab = QPointer<Tab>(tab), from, sources, what](const QString& text) {
        const core::Location target = core::Location::fromCommandLine(QFile::encodeName(text.trimmed()));
        if (!target.isValid())
            return;
        auto* job = new core::LinkJob(sources, target);
        job->setSubject(what);
        job->setPlan(tr("links to %1 from %2 in %3").arg(what, from.displayPath(), target.displayPath()));
        runJob(job, tab, from, target, bar->queued());
    });
}

void MainWindow::extractArchives()
{
    Tab* tab = active_->activeTab();
    const std::vector<core::Location> archives = tab->selectedArchives();
    if (archives.empty()) {
        active_->showMessage(tab->isArchive() ? tr("F5 extracts archive members") : tr("Only local archives can be extracted"));
        return;
    }
    PromptBar* bar = strip_->prompt(tr("Extract %1 to").arg(tab->selectionText()), tr("Extract"),
                                    otherPane()->activeTab()->location().displayPath(), true);
    const core::Location from = tab->location();
    connect(bar, &PromptBar::accepted, this, [this, bar, tab = QPointer<Tab>(tab), from, archives](const QString& text) {
        const core::Location target = core::Location::fromCommandLine(QFile::encodeName(text.trimmed()));
        if (!target.isValid())
            return;
        // One after another: the first as the prompt said, the rest behind it.
        bool queued = bar->queued();
        for (const core::Location& archive : archives) {
            auto* job = new core::ExtractJob(archive, {}, target, 0);
            job->setSubject(archive.displayName());
            job->setPlan(tr("%1 to %2").arg(archive.displayPath(), target.displayPath()));
            // The job may have made the folder.
            connect(job, &core::Job::finished, this, [this, parent = target.parent()] {
                if (!parent.isValid())
                    return;
                refreshAt(parent);
                tree_->refresh(parent);
            });
            runJob(job, tab, from, target, queued);
            queued = true;
        }
    });
}

void MainWindow::copyToClipboard(bool cut)
{
    if (active_->activeTab()->isArchive()) {
        active_->showMessage(tr("F5 extracts archive members"));
        return;
    }
    const auto files = active_->activeTab()->selectedLocations();
    if (files.empty())
        return;
    QApplication::clipboard()->setMimeData(uris::make(files, cut));
    active_->showMessage(cut ? tr("%1 cut").arg(counted(static_cast<qint64>(files.size()), tr("item"), tr("items")))
                             : tr("%1 copied").arg(counted(static_cast<qint64>(files.size()), tr("item"), tr("items"))));
}

void MainWindow::copyAsText(bool names)
{
    const Tab* tab = active_->activeTab();
    QStringList lines;
    if (tab->isArchive()) {
        // A member has no path of its own: the archive's, and its below.
        const QString archive = QFile::decodeName(tab->archiveFile().path());
        for (const QByteArray& member : tab->archiveMembers())
            lines << (names ? QFile::decodeName(member.mid(member.lastIndexOf('/') + 1))
                            : archive + QLatin1Char('/') + QFile::decodeName(member));
    } else {
        for (const core::Location& item : tab->selectedLocations())
            lines << (names           ? QFile::decodeName(item.basename())
                      : item.isNative() ? QFile::decodeName(item.path())
                                        : item.uri());
    }
    if (lines.isEmpty())
        return;
    QApplication::clipboard()->setText(lines.join(QLatin1Char('\n')));
    const qint64 n = lines.size();
    active_->showMessage(n == 1 ? tr("Copied as text: %1").arg(lines.first())
                         : names ? tr("Copied as text: %1").arg(counted(n, tr("name"), tr("names")))
                                 : tr("Copied as text: %1").arg(counted(n, tr("path"), tr("paths"))));
}

void MainWindow::paste()
{
    if (active_->activeTab()->isArchive()) {
        active_->showMessage(tr("Archives are read-only here"));
        return;
    }
    std::vector<core::Location> files;
    bool cut = false;
    if (!uris::read(QApplication::clipboard()->mimeData(), &files, &cut))
        return;
    transfer(files, active_->activeTab()->location(), cut);
    if (cut)
        QApplication::clipboard()->clear();
}

void MainWindow::transfer(const std::vector<core::Location>& sources, const core::Location& target, bool move)
{
    if (sources.empty() || !target.isValid())
        return;
    // The job's "source tab" clears its marks when done: the tab showing
    // the sources' folder, else the active one if what comes is among
    // what it has selected (Find results lie anywhere). A paste from
    // another program has none, and nobody's marks go for it.
    Tab* from = nullptr;
    const core::Location parent = sources.front().parent();
    for (Pane* pane : {left_, right_})
        for (Tab* tab : pane->tabs())
            if (tab->location() == parent)
                from = tab;
    if (!from) {
        const auto chosen = active_->activeTab()->selectedLocations();
        if (std::find(chosen.begin(), chosen.end(), sources.front()) != chosen.end())
            from = active_->activeTab();
    }
    if (move && from && from->location() == parent)
        from->aboutToRemove(sources);
    auto* job = new core::TransferJob(sources, target, move);
    job->setSubject(sources.size() == 1 ? sources.front().displayName()
                                        : counted(static_cast<qint64>(sources.size()), tr("item"), tr("items")));
    job->setPlan(tr("%1 from %2 to %3").arg(job->subject(), parent.displayPath(), target.displayPath()));
    runJob(job, from, from ? from->location() : parent, target);
}

void MainWindow::confirmRemove(bool permanent)
{
    Tab* tab = active_->activeTab();
    if (tab->isArchive()) {
        active_->showMessage(tr("Archives are read-only here"));
        return;
    }
    const auto sources = tab->selectedLocations();
    if (sources.empty())
        return;
    const QString what = tab->selectionText();
    PromptBar* bar = strip_->prompt(permanent ? tr("Delete %1 permanently? This cannot be undone.").arg(what)
                                              : tr("Move %1 to the trash?").arg(what),
                                    permanent ? tr("Delete") : tr("Trash"), std::nullopt, true);
    const core::Location from = tab->location();
    connect(bar, &PromptBar::accepted, this, [this, bar, tab = QPointer<Tab>(tab), from, sources, permanent, what] {
        if (tab && tab->location() == from)
            tab->aboutToRemove(sources);
        auto* job = new core::RemoveJob(sources, permanent);
        job->setSubject(what);
        job->setPlan(tr("%1 in %2").arg(what, from.displayPath()));
        runJob(job, tab, from, from, bar->queued());
    });
}

void MainWindow::restoreFromTrash()
{
    Tab* tab = active_->activeTab();
    const core::Location trash = tab->location();
    if (!core::trash::lists(trash) || !tab->searchPattern().isEmpty() || tab->isArchive()) {
        active_->showMessage(tr("Restore puts items of the trash back: go to the trash first"));
        return;
    }
    const auto items = tab->selectedLocations();
    if (items.empty())
        return;
    tab->aboutToRemove(items);
    auto* job = new core::RestoreJob(items);
    job->setSubject(tab->selectionText());
    job->setPlan(tr("%1 from the trash to where it was").arg(job->subject()));
    runJob(job, tab, trash, trash);
}

void MainWindow::confirmEmptyTrash()
{
    PromptBar* bar = strip_->prompt(tr("Empty the trash? Everything in it is deleted for good."), tr("Empty"),
                                    std::nullopt, true);
    connect(bar, &PromptBar::accepted, this, [this, bar] {
        const core::Location trash = core::trash::root();
        auto* job = new core::RemoveJob({trash}, true);
        job->setSubject(tr("the trash"));
        job->setPlan(tr("everything in the trash"));
        runJob(job, nullptr, trash, trash, bar->queued());
    });
}

void MainWindow::runJob(core::Job* job, const QPointer<Tab>& source, const core::Location& sourceDir,
                        const core::Location& destination, bool queued)
{
    // The marks the job acts on are those of the view the tab shows now (a
    // folder, a folder of an archive, Find results), unless it has moved on.
    const QByteArray marksOf = source && source->location() == sourceDir ? source->viewKey() : Tab::folderKey(sourceDir);
    connect(job, &core::Job::finished, this, [this, source, marksOf, sourceDir, destination] {
        if (source)
            source->clearMarks(marksOf);  // live, or kept for the tab's return
        refreshAt(sourceDir);
        tree_->refresh(sourceDir);
        if (destination != sourceDir) {  // a trash or a delete names one folder twice
            refreshAt(destination);
            tree_->refresh(destination);
        }
    });
    strip_->addJob(job, queued);
}

void MainWindow::refreshAt(const core::Location& dir)
{
    // Monitored tabs catch up on their own; the rest (remote backends
    // without monitors) reload explicitly.
    for (Pane* pane : {left_, right_})
        for (Tab* tab : pane->tabs())
            if (tab->location() == dir && !tab->monitoring())
                tab->reload();
            else
                tab->relistExpanded(dir);  // open inside the list of a folder above
}

void MainWindow::onJobFinished(core::Job* job)
{
    using Side = core::UndoStack::Side;
    // A restore is undo's work, but an operation of its own: it is recorded.
    auto* back = job->kind() == core::JobKind::Restore ? nullptr : qobject_cast<core::UndoJob*>(job);
    if (!back) {
        // What the job did can be undone; nothing can be redone now.
        const QString what = job->subject().isEmpty() ? job->title().toLower()
                                                      : tr("%1 of %2").arg(job->title().toLower(), job->subject());
        undo_.record({what, std::move(job->undoItems())});
        return;
    }
    // What the undo did is the redo, and the other way round; what an
    // abort left untouched waits where it was.
    const bool redo = back->isRedo();
    undo_.put(redo ? Side::Redo : Side::Undo, back->remaining());
    core::UndoEntry inverse{back->what(), std::move(job->undoItems())};
    // The folders it touched, for the tabs and the tree.
    std::vector<core::Location> folders;
    for (const core::UndoItem& item : inverse.items)
        for (const core::Location& at : {item.at, item.other}) {
            const core::Location parent = at.isValid() ? at.parent() : core::Location();
            if (parent.isValid() && folders.size() < 16 && std::find(folders.begin(), folders.end(), parent) == folders.end())
                folders.push_back(parent);
        }
    for (const core::Location& dir : folders) {
        refreshAt(dir);
        tree_->refresh(dir);
    }
    const bool nothing = inverse.items.empty();
    undo_.put(redo ? Side::Undo : Side::Redo, std::move(inverse));
    active_->showMessage(nothing ? (redo ? tr("Could not redo: %1") : tr("Could not undo: %1")).arg(back->what())
                                 : (redo ? tr("Redid: %1") : tr("Undid: %1")).arg(back->what()));
}

void MainWindow::undo(bool redo)
{
    // One at a time: the next entry may build on what this one leaves.
    if (strip_->findChild<core::UndoJob*>()) {
        active_->showMessage(tr("An undo is still running"));
        return;
    }
    auto entry = undo_.take(redo ? core::UndoStack::Side::Redo : core::UndoStack::Side::Undo);
    if (!entry) {
        active_->showMessage(redo ? tr("Nothing to redo") : tr("Nothing to undo"));
        return;
    }
    strip_->addJob(new core::UndoJob(std::move(*entry), redo));
}
