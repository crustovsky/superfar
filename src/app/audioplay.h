// The preview's audio side: what ffprobe says about the file as lines
// for the details, and Ctrl+P to hear it through core's AudioPlayer
// (ffplay in a child, rule 8). The strip is the transport, as for a
// video: play or stop, the playhead, position and length, and the step
// keys seek by 10 s. Nothing ever starts by itself; a stop keeps the
// position; the child dies with the item, the preview or a hidden slot
// (rule 13). No volume, queue or device here: that is the mixer's.
#pragma once

#include "core/audio.h"
#include "core/location.h"
#include "pagestrip.h"

#include <QElapsedTimer>
#include <QObject>

class QTimer;
class QWidget;

class AudioPlay : public QObject {
    Q_OBJECT
public:
    AudioPlay(QWidget* slot, PageStrip* strip, QObject* parent);
    ~AudioPlay() override;

    // Probes; the lines come through note, and the strip shows the length.
    void start(const core::Location& file);
    // Kills the child and hides the strip.
    void cancel();

    bool active() const { return info_.valid; }  // takes the play and step keys
    bool playing() const { return playing_; }
    void togglePlay();
    void step(Step step);  // start, back 10 s, forward 10 s, end
    void seekTo(double seconds);
    double position() const;

Q_SIGNALS:
    void note(const QString& text);

private:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void onInfo(quint64 generation, const core::AudioInfo& info);
    void halt();  // stops and keeps the position
    void showTime();
    QString lines() const;

    QWidget* slot_;
    PageStrip* strip_;
    core::AudioPlayer* player_;
    core::Location file_;
    quint64 generation_ = 0;
    core::AudioInfo info_;
    QString problem_;    // why it does not play, under the lines
    double base_ = 0;    // the position when the clock was started
    QElapsedTimer clock_;
    QTimer* timer_;
    bool playing_ = false;
};
