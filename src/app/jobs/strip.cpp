#include "jobs/strip.h"

#include "elidedlabel.h"
#include "flowlayout.h"

#include "jobs/bars.h"
#include "jobs/format.h"
#include "openwith.h"

#include <QAbstractSpinBox>
#include <QComboBox>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QTextEdit>
#include <QApplication>
#include <QLabel>
#include <QProgressBar>
#include <QResizeEvent>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>

namespace {
constexpr int kSampleMs = 500;
constexpr size_t kHistory = 120;
} // namespace

JobRow::JobRow(core::Job* job, QWidget* parent)
    : QWidget(parent)
    , job_(job)
    , layout_(new QVBoxLayout(this))
    , name_(new ElidedLabel(this, Qt::ElideMiddle))
    , bar_(new QProgressBar(this))
    , info_(new QLabel(this))
    , panel_(new JobPanel(job, this))
{
    layout_->setContentsMargins(0, 0, 0, 0);
    layout_->setSpacing(0);

    // What the job is and how far, then the numbers and the buttons:
    // one line where the window has room for both, two where it does
    // not, so the row never sets how wide the window must be (#109).
    auto* line = new QWidget(this);
    auto* row = new FlowLayout;
    line->setLayout(row);
    row->setContentsMargins(6, 2, 6, 2);
    // An undo says what it takes back.
    const bool back = job->kind() == core::JobKind::Undo || job->kind() == core::JobKind::Redo;
    auto* title = new FittedLabel(back ? tr("%1: %2").arg(job->title(), job->subject()) : job->title(), this);
    title->setMinimumWidth(title->fontMetrics().horizontalAdvance(QStringLiteral("Delete")) + 4);
    name_->setTextFormat(Qt::PlainText);
    name_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    bar_->setTextVisible(true);
    bar_->setMinimumWidth(160);
    row->addWidget(FlowLayout::cell({title, name_, bar_}, line));

    auto add = [&](const QString& text) {
        auto* b = new QToolButton(this);
        b->setText(text);
        b->setAutoRaise(true);
        b->setFocusPolicy(Qt::NoFocus);
        return b;
    };
    start_ = add(tr("Start now"));
    unattended_ = add(tr("Unattended"));
    unattended_->setCheckable(true);
    pause_ = add(tr("Pause"));
    pause_->setCheckable(true);
    auto* abort = abort_ = add(tr("Abort"));
    details_ = add(tr("Details"));
    details_->setCheckable(true);
    row->addWidget(FlowLayout::cell({info_, start_, unattended_, pause_, abort_, details_}, line));

    layout_->addWidget(line);
    layout_->addWidget(panel_);
    panel_->hide();

    connect(start_, &QToolButton::clicked, this, &JobRow::startNowRequested);
    connect(unattended_, &QToolButton::toggled, job_, &core::Job::setUnattended);
    connect(job_, &core::Job::started, this, [this] { setQueued(false); });
    connect(pause_, &QToolButton::toggled, job_, &core::Job::setPaused);
    connect(abort, &QToolButton::clicked, job_, &core::Job::abort);
    connect(details_, &QToolButton::toggled, this, [this](bool on) {
        panel_->setVisible(on);
        // Only an open panel takes extra height from the bar area.
        setSizePolicy(QSizePolicy::Preferred, on ? QSizePolicy::Expanding : QSizePolicy::Minimum);
    });
    // Minimum, not Fixed: a layout caps a Fixed widget at its hint,
    // which is the height of the row on one line.
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);
    connect(job_, &core::Job::progress, this, &JobRow::onProgress);

    auto* timer = new QTimer(this);
    timer->setInterval(kSampleMs);
    connect(timer, &QTimer::timeout, this, &JobRow::sample);
    timer->start();
    setQueued(!job_->hasStarted());
}

void JobRow::setQueued(bool queued)
{
    for (QWidget* w : {static_cast<QWidget*>(start_), static_cast<QWidget*>(unattended_)})
        w->setVisible(queued);
    for (QWidget* w : {static_cast<QWidget*>(bar_), static_cast<QWidget*>(info_), static_cast<QWidget*>(pause_),
                       static_cast<QWidget*>(details_)})
        w->setVisible(!queued);
    name_->setText(queued ? tr("Queued: %1").arg(job_->plan()) : tr("Scanning"));
    abort_->setText(queued ? tr("Remove") : tr("Abort"));  // out of the queue: it never ran
    queued_ = queued;
}

void JobRow::addBar(QWidget* bar)
{
    layout_->addWidget(bar);
    question_ = bar;
}

void JobRow::onProgress(const core::JobProgress& p)
{
    if (p.phase == core::JobProgress::Phase::Running && !running_) {
        running_ = true;
        runClock_.start();
        sampleBytes_ = p.bytesDone;
        sampleMs_ = 0;
    }
    last_ = p;
    refresh();
}

void JobRow::sample()
{
    if (!running_)
        return;
    const qint64 now = runClock_.elapsed();
    const qint64 dt = now - sampleMs_;
    sampleMs_ = now;
    if (dt <= 0)
        return;
    if (job_->paused() || waiting_) {
        refresh();  // idle time counts for nothing
        return;
    }
    activeMs_ += dt;
    // A job still going after a couple of seconds deserves its panel.
    if (!autoOpened_ && activeMs_ >= 2000 && last_.phase == core::JobProgress::Phase::Running) {
        autoOpened_ = true;
        details_->setChecked(true);
    }
    // Bytes per second when the job moves bytes, else items per second.
    const bool bytes = last_.bytesTotal > 0;
    const quint64 done = bytes ? last_.bytesDone : last_.itemsDone;
    const double rate = static_cast<double>(done - sampleBytes_) * 1000.0 / dt;
    sampleBytes_ = done;
    rateSmooth_ = rateSmooth_ == 0 ? rate : rateSmooth_ * 0.7 + rate * 0.3;
    history_.push_back(rate);
    if (history_.size() > kHistory)
        history_.erase(history_.begin());
    refresh();
}

void JobRow::refresh()
{
    const core::JobProgress& p = last_;
    JobStats stats;
    stats.elapsedMs = activeMs_;
    stats.rate = rateSmooth_;
    stats.bytesUnit = p.bytesTotal > 0;
    stats.history = &history_;
    if (running_ && stats.elapsedMs > 1000) {
        if (p.bytesTotal > 0 && p.bytesDone > 0)
            stats.remainingMs = static_cast<qint64>(
                static_cast<double>(p.bytesTotal - p.bytesDone) * stats.elapsedMs / p.bytesDone);
        else if (p.itemsTotal > 0 && p.itemsDone > 0)
            stats.remainingMs = static_cast<qint64>(
                static_cast<double>(p.itemsTotal - p.itemsDone) * stats.elapsedMs / p.itemsDone);
    }

    if (p.phase == core::JobProgress::Phase::Scanning) {
        name_->setText(tr("Scanning: %1 items, %2").arg(p.itemsTotal).arg(jobfmt::bytes(p.bytesTotal)));
        bar_->setRange(0, 0);
        info_->clear();
    } else {
        name_->setText(p.currentName);
        if (p.bytesTotal > 0) {
            bar_->setRange(0, 1000);
            bar_->setValue(static_cast<int>(p.bytesDone * 1000 / p.bytesTotal));
            info_->setText(QStringLiteral("%1  %2 left").arg(jobfmt::rate(stats.rate, true), jobfmt::duration(stats.remainingMs)));
        } else {
            bar_->setRange(0, static_cast<int>(std::max<quint64>(1, p.itemsTotal)));
            bar_->setValue(static_cast<int>(p.itemsDone));
            info_->setText(tr("%1 / %2  %3 left").arg(p.itemsDone).arg(p.itemsTotal).arg(jobfmt::duration(stats.remainingMs)));
        }
    }
    pause_->setChecked(job_->paused());
    if (panel_->isVisible())
        panel_->update(p, stats);
}

JobStrip::JobStrip(QWidget* parent)
    : QWidget(parent)
    , layout_(new QVBoxLayout(this))
    , queue_(new core::JobQueue(this))
{
    // A bar that waits takes the keys when they are free again: the
    // prompt was closed, the path was entered, the rename is done.
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget*, QWidget* now) {
        if (now && !waiting_.empty())
            QTimer::singleShot(0, this, &JobStrip::offerFocus);
    });
    layout_->setContentsMargins(0, 0, 0, 0);
    layout_->setSpacing(1);
    hide();
}

// The strip sits in a vertical splitter, which asks for size hints and
// nothing else: a row that wraps is only given its second line if the
// hints say what the width at hand needs.
QSize JobStrip::sizeHint() const
{
    const QSize hint = QWidget::sizeHint();
    return {hint.width(), layout_->hasHeightForWidth() ? layout_->totalHeightForWidth(width()) : hint.height()};
}

QSize JobStrip::minimumSizeHint() const
{
    const QSize hint = QWidget::minimumSizeHint();
    return {hint.width(), layout_->hasHeightForWidth() ? layout_->totalMinimumHeightForWidth(width()) : hint.height()};
}

void JobStrip::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    if (event->size().width() != event->oldSize().width())
        updateGeometry();
}

void JobStrip::addJob(core::Job* job, bool queued)
{
    job->setParent(this);
    auto* row = new JobRow(job, this);
    // The list reads top down: what runs, then what waits, in the order
    // it will start. A job started beside the others goes above the
    // queue, not under it.
    int at = layout_->count();
    if (!queued)
        for (int i = 0; i < layout_->count(); ++i)
            if (auto* other = qobject_cast<JobRow*>(layout_->itemAt(i)->widget()); other && other->queued()) {
                at = i;
                break;
            }
    layout_->insertWidget(at, row);
    ++rows_;
    updateVisibility();
    connect(row, &JobRow::startNowRequested, this, [this, job] { queue_->startNow(job); });

    connect(job, &core::Job::conflict, this, [this, job, row](const core::Conflict& c) {
        auto* bar = new ConflictBar(c, this);
        row->setWaiting(true);
        connect(bar, &ConflictBar::answered, this, [this, job, row, bar](core::ConflictAction a, bool all) {
            row->setWaiting(false);
            job->answerConflict(a, all);
            removeBar(bar);
        });
        showBar(bar, Arrival::Unasked, row);
    });
    connect(job, &core::Job::failure, this, [this, job, row](const core::Failure& f) {
        auto* bar = new ErrorBar(job->title().toLower(), f, this);
        row->setWaiting(true);
        connect(bar, &ErrorBar::answered, this, [this, job, row, bar](core::ErrorAction a, bool all) {
            row->setWaiting(false);
            job->answerError(a, all);
            removeBar(bar);
        });
        showBar(bar, Arrival::Unasked, row);
    });
    connect(job, &core::Job::passwordNeeded, this, [this, job, row](const QString& what, bool again) {
        auto* bar = new AuthBar(what, again, tr("&Extract"), this);
        row->setWaiting(true);
        connect(bar, &AuthBar::answered, this, [this, job, row, bar](const QString&, const QString&, const QString& password) {
            row->setWaiting(false);
            job->answerPassword(password.toUtf8());
            removeBar(bar);
        });
        connect(bar, &AuthBar::rejected, this, [this, job, row, bar] {
            row->setWaiting(false);
            job->abort();
            removeBar(bar);
        });
        showBar(bar, Arrival::Unasked, row);
    });
    connect(job, &core::Job::finished, this, [this, job, row] {
        if (QWidget* open = row->question())  // aborted from the row instead of answered
            removeBar(open);
        layout_->removeWidget(row);
        row->hide();
        row->deleteLater();
        --rows_;
        if (!job->log().empty()) {
            int skipped = 0, failed = 0, overwritten = 0;
            for (const auto& e : job->log())
                (e.kind == core::LogEntry::Kind::Skipped ? skipped
                 : e.kind == core::LogEntry::Kind::Failed ? failed : overwritten)++;
            QString title = tr("%1 %2: %3 skipped, %4 failed")
                                .arg(job->title(), job->aborted() ? tr("aborted") : tr("finished"))
                                .arg(skipped).arg(failed);
            if (overwritten > 0)
                title += tr(", %1 overwritten for good").arg(overwritten);
            auto* bar = new LogBar(title, job->log(), this);
            connect(bar, &LogBar::closed, this, [this, bar] { removeBar(bar); });
            showBar(bar, Arrival::Unasked);
        }
        updateVisibility();
        Q_EMIT jobFinished(job);
        job->deleteLater();
    });
    queue_->add(job, queued);
}

PromptBar* JobStrip::prompt(const QString& message, const QString& okLabel, std::optional<QString> input,
                            bool forJob)
{
    auto* bar = new PromptBar(message, okLabel, std::move(input), this);
    if (forJob && queue_->busy())
        bar->offerQueue();
    connect(bar, &PromptBar::accepted, this, [this, bar] { removeBar(bar); });
    connect(bar, &PromptBar::rejected, this, [this, bar] { removeBar(bar); });
    showBar(bar, Arrival::Asked);
    return bar;
}

ChoiceBar* JobStrip::choose(const QString& message, const QStringList& items)
{
    auto* bar = new ChoiceBar(message, items, this);
    connect(bar, &ChoiceBar::chosen, this, [this, bar] { removeBar(bar); });
    connect(bar, &ChoiceBar::rejected, this, [this, bar] { removeBar(bar); });
    showBar(bar, Arrival::Asked);
    return bar;
}

CheckBar* JobStrip::checks(const QString& message)
{
    auto* bar = new CheckBar(message, this);
    connect(bar, &CheckBar::closed, this, [this, bar] { removeBar(bar); });
    showBar(bar, Arrival::Asked);
    return bar;
}

AuthBar* JobStrip::auth(const QString& message, const QString& user, const QString& domain, bool needUser,
                        bool needDomain, bool needPassword, bool anonymousOk)
{
    auto* bar = new AuthBar(message, user, domain, needUser, needDomain, needPassword, anonymousOk, this);
    connect(bar, &AuthBar::answered, this, [this, bar] { removeBar(bar); });
    connect(bar, &AuthBar::rejected, this, [this, bar] { removeBar(bar); });
    showBar(bar, Arrival::Unasked);
    return bar;
}

AuthBar* JobStrip::archivePassword(const QString& archive, bool again)
{
    auto* bar = new AuthBar(archive, again, tr("&Open"), this);
    connect(bar, &AuthBar::answered, this, [this, bar] { removeBar(bar); });
    connect(bar, &AuthBar::rejected, this, [this, bar] { removeBar(bar); });
    showBar(bar, Arrival::Unasked);
    return bar;
}

GoToBar* JobStrip::goTo()
{
    auto* bar = new GoToBar(this);
    connect(bar, &GoToBar::chosen, this, [this, bar] { removeBar(bar); });
    connect(bar, &GoToBar::rejected, this, [this, bar] { removeBar(bar); });
    showBar(bar, Arrival::Asked);
    return bar;
}

OpenWithBar* JobStrip::openWith(const QString& title, std::vector<core::AppChoice> apps)
{
    auto* bar = new OpenWithBar(title, std::move(apps), this);
    connect(bar, &OpenWithBar::appChosen, this, [this, bar] { removeBar(bar); });
    connect(bar, &OpenWithBar::commandTyped, this, [this, bar] { removeBar(bar); });
    connect(bar, &OpenWithBar::rejected, this, [this, bar] { removeBar(bar); });
    showBar(bar, Arrival::Asked);
    return bar;
}

// True while the keys are in use where a bar must not take them: text
// is being typed (a prompt, the path, the command line, a rename), or
// another bar is being answered.
bool JobStrip::engaged(const QWidget* focus) const
{
    if (!focus)
        return false;
    if (isAncestorOf(focus))
        return true;
    return qobject_cast<const QLineEdit*>(focus) || qobject_cast<const QComboBox*>(focus)
        || qobject_cast<const QAbstractSpinBox*>(focus) || qobject_cast<const QPlainTextEdit*>(focus)
        || qobject_cast<const QTextEdit*>(focus);
}

void JobStrip::showBar(QWidget* bar, Arrival arrival, QWidget* under)
{
    // The window's own idea of its focus: the application's is null
    // while another program is in front.
    QWidget* focus = window()->focusWidget();
    if (bars_ == 0)
        returnFocus_ = focus;
    ++bars_;
    if (auto* row = qobject_cast<JobRow*>(under))
        row->addBar(bar);
    else
        layout_->addWidget(bar);
    updateVisibility();
    if (arrival == Arrival::Unasked && engaged(focus))
        waiting_.emplace_back(bar);
    else
        bar->setFocus();
}

void JobStrip::removeBar(QWidget* bar)
{
    --bars_;
    std::erase(waiting_, bar);
    // Focus goes back first: hiding a focused widget would otherwise send
    // it along the focus chain, into the tree. Back to where it was, and
    // to the active list when that is gone or was never known.
    const QWidget* focus = window()->focusWidget();
    if (!focus || bar == focus || bar->isAncestorOf(focus)) {
        QWidget* back = returnFocus_;
        if (!back || !back->isVisibleTo(window()) || !back->isEnabled() || isAncestorOf(back))
            back = home_ ? home_() : nullptr;
        if (back)
            back->setFocus();
    }
    bar->hide();
    bar->deleteLater();
    updateVisibility();
    // After whoever closed the bar has done what it does with the focus.
    if (!waiting_.empty())
        QTimer::singleShot(0, this, &JobStrip::offerFocus);
}

// The first bar that still waits gets the keys, once nobody is using them.
void JobStrip::offerFocus()
{
    const QWidget* focus = window()->focusWidget();
    std::erase_if(waiting_, [focus](const QPointer<QWidget>& b) { return !b || (focus && b->isAncestorOf(focus)); });
    if (waiting_.empty() || engaged(focus))
        return;
    QWidget* bar = waiting_.front();
    waiting_.erase(waiting_.begin());
    bar->setFocus();
}

void JobStrip::updateVisibility()
{
    setVisible(rows_ + bars_ > 0);
}
