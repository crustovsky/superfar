#include "audioplay.h"

#include <QEvent>
#include <QStringList>
#include <QTimer>
#include <QWidget>
#include <algorithm>
#include <cmath>

namespace {
constexpr double kSeekStep = 10;  // seconds for Prev and Next
constexpr int kTickMs = 250;      // the playhead's pace

QString clockText(double seconds)
{
    const qint64 s = std::llround(seconds);
    return s >= 3600 ? QStringLiteral("%1:%2:%3").arg(s / 3600).arg(s / 60 % 60, 2, 10, QLatin1Char('0')).arg(s % 60, 2, 10, QLatin1Char('0'))
                     : QStringLiteral("%1:%2").arg(s / 60).arg(s % 60, 2, 10, QLatin1Char('0'));
}
} // namespace

AudioPlay::AudioPlay(QWidget* slot, PageStrip* strip, QObject* parent)
    : QObject(parent)
    , slot_(slot)
    , strip_(strip)
    , player_(new core::AudioPlayer(this))
    , timer_(new QTimer(this))
{
    connect(strip_, &PageStrip::stepRequested, this, &AudioPlay::step);
    connect(strip_, &PageStrip::playToggled, this, &AudioPlay::togglePlay);
    connect(strip_, &PageStrip::seekRequested, this, [this](double fraction) {
        if (active() && info_.duration > 0)
            seekTo(fraction * info_.duration);
    });
    connect(player_, &core::AudioPlayer::infoReady, this, &AudioPlay::onInfo);
    connect(player_, &core::AudioPlayer::ended, this, [this](quint64 generation) {
        if (generation != generation_ || !playing_)
            return;
        // Ran out: the next play is from the start.
        timer_->stop();
        playing_ = false;
        base_ = 0;
        showTime();
    });
    connect(player_, &core::AudioPlayer::failed, this, [this](quint64 generation, const QString& message) {
        if (generation != generation_)
            return;
        if (playing_)
            base_ = position();
        timer_->stop();
        playing_ = false;
        problem_ = message;
        Q_EMIT note(lines());
        if (active())
            showTime();
    });
    connect(timer_, &QTimer::timeout, this, [this] {
        if (slot_->window()->isMinimized())
            halt();
        else
            showTime();
    });
    slot_->installEventFilter(this);
}

AudioPlay::~AudioPlay()
{
    // Not cancel(): the strip, an older sibling, may already be gone.
    player_->cancel();
}

void AudioPlay::start(const core::Location& file)
{
    cancel();
    file_ = file;
    player_->probe(file_, generation_);
}

void AudioPlay::cancel()
{
    const bool was = active();
    ++generation_;
    timer_->stop();
    player_->cancel();
    file_ = core::Location();
    info_ = core::AudioInfo();
    problem_.clear();
    playing_ = false;
    base_ = 0;
    if (was)
        strip_->clear();
}

bool AudioPlay::eventFilter(QObject* watched, QEvent* event)
{
    // A hidden slot (pane hidden, preview moved) plays to nobody.
    if (watched == slot_ && event->type() == QEvent::Hide && playing_)
        halt();
    return QObject::eventFilter(watched, event);
}

double AudioPlay::position() const
{
    const double at = playing_ ? base_ + static_cast<double>(clock_.elapsed()) / 1000.0 : base_;
    return info_.duration > 0 ? std::min(at, info_.duration) : at;
}

void AudioPlay::onInfo(quint64 generation, const core::AudioInfo& info)
{
    if (generation != generation_)
        return;
    info_ = info;
    Q_EMIT note(lines());
    showTime();  // stopped at the start: play is a key away
}

QString AudioPlay::lines() const
{
    QStringList out;
    if (info_.valid) {
        QStringList sound;
        if (!info_.codec.isEmpty())
            sound << info_.codec;
        if (info_.sampleRate > 0)
            sound << tr("%1 Hz").arg(info_.sampleRate);
        if (info_.channels > 0)
            sound << (info_.channels == 1 ? tr("mono") : info_.channels == 2 ? tr("stereo") : tr("%1 channels").arg(info_.channels));
        if (info_.bitRate > 0)
            sound << tr("%1 kbit/s").arg((info_.bitRate + 500) / 1000);
        if (info_.duration > 0)
            out << tr("Length: %1").arg(clockText(info_.duration));
        if (!sound.isEmpty())
            out << tr("Sound: %1").arg(sound.join(QStringLiteral(", ")));
        for (const auto& [label, text] : {std::pair{tr("Title"), info_.title}, std::pair{tr("Artist"), info_.artist},
                                          std::pair{tr("Album"), info_.album}, std::pair{tr("Track"), info_.track},
                                          std::pair{tr("Year"), info_.year}})
            if (!text.isEmpty())
                out << QStringLiteral("%1: %2").arg(label, text);
    }
    if (!problem_.isEmpty())
        out << problem_;
    return out.join(QLatin1Char('\n'));
}

void AudioPlay::halt()
{
    base_ = position();
    timer_->stop();
    playing_ = false;
    player_->stop();
    showTime();
}

void AudioPlay::togglePlay()
{
    if (!active())
        return;
    if (playing_) {
        halt();
        return;
    }
    if (info_.duration > 0 && base_ >= info_.duration - 0.05)
        base_ = 0;  // stopped at the end: from the start
    if (!problem_.isEmpty()) {
        problem_.clear();
        Q_EMIT note(lines());
    }
    playing_ = true;
    clock_.start();
    timer_->start(kTickMs);
    player_->play(file_, base_, generation_);  // may fail before it returns
    if (playing_)
        showTime();
}

void AudioPlay::step(Step step)
{
    if (!active())
        return;
    switch (step) {
    case Step::First: seekTo(0); return;
    case Step::Prev: seekTo(position() - kSeekStep); return;
    case Step::Next: seekTo(position() + kSeekStep); return;
    case Step::Last:
        if (info_.duration > 0) {
            halt();
            base_ = info_.duration;
            showTime();
        }
        return;
    }
}

void AudioPlay::seekTo(double seconds)
{
    if (!active())
        return;
    seconds = std::max(0.0, seconds);
    if (info_.duration > 0)
        seconds = std::min(seconds, info_.duration);
    base_ = seconds;
    if (playing_) {
        // ffplay takes no orders while it runs: a new one from there.
        clock_.start();
        player_->play(file_, base_, generation_);
    }
    showTime();
}

void AudioPlay::showTime()
{
    strip_->setTime(position(), info_.duration, playing_);
}
