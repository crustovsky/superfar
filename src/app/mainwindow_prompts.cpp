// MainWindow, the prompts and lists it puts up in the strip: new
// folder, new file, mark by pattern, the column list, open with, go to
// and the path. See mainwindow.cpp for the rest of the class.
#include "mainwindow.h"

#include "core/admin.h"
#include "core/fileops.h"
#include "jobs/bars.h"
#include "jobs/strip.h"
#include "openwith.h"
#include "pane/pane.h"
#include "tree.h"

#include <QDateTime>
#include <QFile>

void MainWindow::promptFind()
{
    Tab* tab = active_->activeTab();
    const core::Location root = tab->location();
    PromptBar* bar = strip_->prompt(tr("Find in %1 (a name; size>1M, newer:7d, text:word)").arg(root.displayName()),
                                    tr("Find"), QString());
    connect(bar, &PromptBar::accepted, this, [this, root](const QString& text) {
        if (text.trimmed().isEmpty())
            return;
        // A term that cannot be read: said, and nothing is searched.
        const QString error = core::FindQuery::parse(text, 0).error;
        if (error.isEmpty())
            active_->newSearchTab(root, text.trimmed());
        else
            active_->showMessage(error);
    });
}

void MainWindow::promptMkdir()
{
    Tab* tab = active_->activeTab();
    if (tab->isArchive()) {
        active_->showMessage(tr("Archives are read-only here"));
        return;
    }
    PromptBar* bar = strip_->prompt(tr("New folder (several: a; b; c/d)"), tr("Create"), QString());
    connect(bar, &PromptBar::accepted, this, [this, guard = QPointer<Tab>(tab)](const QString& text) {
        QStringList refused;
        const std::vector<QByteArray> names = core::folderNames(text, &refused);
        if (names.empty() && refused.isEmpty())
            return;
        if (!guard) {
            active_->showMessage(tr("The tab this was for is closed"));
            return;
        }
        // One plain name: as ever, with the way on as administrator.
        if (names.size() == 1 && refused.isEmpty() && !names.front().contains('/'))
            createEntry(guard->location(), names.front(), true, guard);
        else
            createFolders(guard->location(), names, refused, guard);
    });
}

void MainWindow::createFolders(const core::Location& dir, const std::vector<QByteArray>& names, const QStringList& refused,
                               const QPointer<Tab>& tab)
{
    core::makeDirectories(dir, names, [self = QPointer<MainWindow>(this), tab, dir, names, refused](const core::MadeFolders& r) {
        if (!self)
            return;
        if (!r.made.empty()) {
            std::vector<core::UndoItem> items;
            items.reserve(r.made.size());
            for (const core::Location& made : r.made)
                items.push_back(core::UndoItem::created(made, made.isNative()));
            self->undo_.record({r.made.size() == 1 ? tr("new folder %1").arg(r.made.front().displayName())
                                                   : tr("%1 new folders").arg(r.made.size()),
                                std::move(items)});
            // The cursor on the first that was asked for, by its top folder.
            const QByteArray first = names.front().left(names.front().indexOf('/') < 0 ? names.front().size()
                                                                                         : names.front().indexOf('/'));
            const core::Location shown = core::admin::plain(dir);
            if (tab && (tab->location() == dir || tab->location() == shown))
                tab->reloadWithCursor(first);
            self->tree_->refresh(shown);
        }
        QStringList problems = r.errors;
        for (const QString& name : refused)
            problems << tr("%1: not a name below this folder").arg(name);
        if (!problems.isEmpty())
            self->active_->showMessage(problems.join(QStringLiteral("; ")));
    });
}

void MainWindow::promptNewFile()
{
    Tab* tab = active_->activeTab();
    if (tab->isArchive()) {
        active_->showMessage(tr("Archives are read-only here"));
        return;
    }
    PromptBar* bar = strip_->prompt(tr("New file"), tr("Create"), QString());
    connect(bar, &PromptBar::accepted, this, [this, guard = QPointer<Tab>(tab)](const QString& text) {
        const QByteArray name = QFile::encodeName(text.trimmed());
        if (name.isEmpty())
            return;
        if (!guard) {
            active_->showMessage(tr("The tab this was for is closed"));
            return;
        }
        createEntry(guard->location(), name, false, guard);
    });
}

void MainWindow::createEntry(const core::Location& dir, const QByteArray& name, bool folder, const QPointer<Tab>& tab)
{
    // The answer may come after the tab, or the window, has gone.
    auto done = [self = QPointer<MainWindow>(this), tab, dir, name, folder](const QString& error) {
        if (!self)
            return;
        if (!error.isEmpty()) {
            if (!core::admin::offerFor(dir)) {
                self->active_->showMessage(core::admin::isAdmin(dir) ? core::admin::refusal(error) : error);
                return;
            }
            PromptBar* bar = self->strip_->prompt(tr("%1. Create it as administrator? It will belong to root.").arg(error),
                                                  tr("As &administrator"), std::nullopt);
            connect(bar, &PromptBar::accepted, self, [self, tab, dir, name, folder] {
                self->createEntry(core::admin::of(dir), name, folder, tab);
            });
            return;
        }
        const core::Location made = dir.child(name);
        self->undo_.record({(folder ? tr("new folder %1") : tr("new file %1")).arg(made.displayName()),
                            {core::UndoItem::created(made, made.isNative())}});
        // The tab shows the folder by its own location, as administrator or not.
        const core::Location shown = core::admin::plain(dir);
        if (tab && (tab->location() == dir || tab->location() == shown))
            tab->reloadWithCursor(name);
        if (folder)
            self->tree_->refresh(shown);
    };
    if (folder)
        core::makeDirectory(dir.child(name), done);
    else
        core::createFile(dir.child(name), done);
}

void MainWindow::offerAdmin(Tab* tab, const core::Location& dir)
{
    PromptBar* bar = strip_->prompt(tr("Permission denied: %1. Open as administrator?").arg(dir.displayPath()),
                                    tr("As &administrator"), std::nullopt);
    connect(bar, &PromptBar::accepted, this, [guard = QPointer<Tab>(tab), dir] {
        if (guard && guard->location() == dir)
            guard->navigate(core::admin::of(dir));  // polkit asks; the tab then stays there
    });
}

void MainWindow::offerAdminRename(const core::Location& file, const QString& newName, const QString& error)
{
    PromptBar* bar = strip_->prompt(tr("%1. Rename %2 as administrator?").arg(error, file.displayName()),
                                    tr("As &administrator"), std::nullopt);
    connect(bar, &PromptBar::accepted, this, [this, file, newName] {
        const core::Location from = core::admin::of(file);
        core::renameEntry(from, newName, [self = QPointer<MainWindow>(this), from](const QString& error, const QByteArray& actual, const QString&) {
            if (!self)
                return;
            if (!error.isEmpty()) {
                self->active_->showMessage(core::admin::refusal(error));
                return;
            }
            self->undo_.record({tr("rename of %1").arg(from.displayName()),
                                {core::UndoItem::moved(from, from.parent().child(actual), false)}});
            self->refreshAt(core::admin::plain(from.parent()));  // a monitored tab has seen it already
        });
    });
}

void MainWindow::promptGlob(bool on)
{
    Tab* tab = active_->activeTab();
    PromptBar* bar = strip_->prompt(on ? tr("Select") : tr("Deselect"), on ? tr("Select") : tr("Deselect"),
                                    QStringLiteral("*"));
    QPointer<Tab> guard(tab);
    connect(bar, &PromptBar::accepted, this, [guard, on](const QString& text) {
        if (guard && !text.trimmed().isEmpty())
            guard->markGlob(text.trimmed(), on);
    });
}

void MainWindow::chooseColumns()
{
    // The header's right-click list and its drag, for the keyboard: the
    // rows are the columns left to right. Name is not among them: it
    // stays, and first.
    Pane* pane = active_;
    CheckBar* bar = strip_->checks((pane == left_ ? tr("Columns of the left pane") : tr("Columns of the right pane"))
                                   + tr(": Space shows or hides, Shift+Up and Shift+Down move, Esc closes"));
    auto fill = [bar, pane] {
        const columns::Layout layout = pane->columnLayout();
        QStringList labels;
        QList<bool> shown;
        for (int c : layout.order.mid(1)) {
            labels << columns::label(c);
            shown << !layout.hidden.value(c);
        }
        bar->setItems(labels, shown, tr("Reset columns"));
    };
    fill();
    connect(bar, &CheckBar::toggled, pane, [pane](int index, bool on) {
        pane->setColumnShown(pane->columnLayout().order.value(index + 1, -1), on);
    });
    connect(bar, &CheckBar::moveRequested, pane, [bar, pane, fill](int index, int delta) {
        const QList<int> before = pane->columnLayout().order;
        pane->moveColumn(before.value(index + 1, -1), delta);
        if (pane->columnLayout().order == before)
            return;  // at an end already
        fill();
        bar->setCurrent(index + delta);  // the cursor goes with its column
    });
    connect(bar, &CheckBar::actionChosen, pane, [pane, fill] {
        pane->resetColumns();
        fill();
    });
}

void MainWindow::askArchivePassword(Tab* tab, bool again)
{
    const core::Location archive = tab->archiveFile();
    AuthBar* bar = strip_->archivePassword(archive.displayName(), again);
    // The tab may have gone elsewhere, or closed, before the answer.
    connect(bar, &AuthBar::answered, this,
            [tab = QPointer<Tab>(tab), archive](const QString&, const QString&, const QString& password) {
                if (tab && tab->archiveFile() == archive)
                    tab->openArchive(password.toUtf8());
            });
    connect(bar, &AuthBar::rejected, this, [tab = QPointer<Tab>(tab), archive] {
        if (tab && tab->archiveFile() == archive)
            tab->leaveArchive();
    });
}

void MainWindow::openWith()
{
    Tab* tab = active_->activeTab();
    if (tab->isArchive()) {
        active_->showMessage(tr("F5 extracts; open it from the extracted copy"));
        return;
    }
    // The marked items, else the cursor's; folders too. The list is for
    // the type of the first one: with marks the cursor is usually on
    // something else by now.
    const std::vector<core::Location> items = tab->selectedLocations();
    if (items.empty())
        return;
    const QString title = tr("Open %1 with").arg(tab->selectionText());
    QPointer<MainWindow> guard(this);
    core::appsFor(items.front(), [guard, items, title](const QString& type, std::vector<core::AppChoice> apps) {
        if (!guard)
            return;
        OpenWithBar* bar = guard->strip_->openWith(title, std::move(apps));
        connect(bar, &OpenWithBar::appChosen, guard, [guard, items, type](const core::AppChoice& app, bool makeDefault) {
            QString error;
            const bool ok = core::launchWith(app.id, items, &error, {type, makeDefault});
            if (!error.isEmpty())
                guard->active_->showMessage(error);
            else if (ok && makeDefault)
                guard->active_->showMessage(tr("%1 is the default for %2 now").arg(app.name, type));
        });
        connect(bar, &OpenWithBar::commandTyped, guard, [guard, items](const QString& command, bool inTerminal) {
            QString error;
            if (!core::launchCommand(command, items, inTerminal, &error))
                guard->active_->showMessage(error);
        });
    });
}

void MainWindow::goTo()
{
    GoToBar* bar = strip_->goTo();
    const QList<Config::Visit> history = config_->history();
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    // Shown as paths; the uri behind each is kept for the choice.
    auto shown = std::make_shared<QHash<QString, QString>>();
    auto refill = [bar, history, now, shown](const QString& text) {
        QStringList entries;
        shown->clear();
        for (const Config::Visit& v : Config::rank(history, text, now)) {
            const QString path = core::Location::fromUri(v.uri).displayPath();
            shown->insert(path, v.uri);
            entries << path;
            if (entries.size() >= 50)
                break;
        }
        bar->setEntries(entries);
    };
    refill(QString());
    connect(bar, &GoToBar::textChanged, this, refill);
    connect(bar, &GoToBar::chosen, this, [this, shown](const QString& choice) {
        const QString uri = shown->value(choice);
        const core::Location dir = uri.isEmpty() ? core::Location::fromCommandLine(QFile::encodeName(choice))
                                                 : core::Location::fromUri(uri);
        if (dir.isValid())
            active_->activeTab()->navigate(dir);
    });
}

void MainWindow::promptPath()
{
    Tab* tab = active_->activeTab();
    PromptBar* bar = strip_->prompt(tr("Go to"), tr("Go"), tab->location().displayPath());
    // Guarded from here, not from inside: the tab can be closed with the
    // mouse while the prompt is open.
    connect(bar, &PromptBar::accepted, this, [guard = QPointer<Tab>(tab)](const QString& text) {
        const core::Location dir = core::Location::fromCommandLine(QFile::encodeName(text.trimmed()));
        if (guard && dir.isValid())
            guard->navigate(dir);
    });
}
