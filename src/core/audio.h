// Audio for the preview without a decoder in the process (rule 8):
// ffprobe says what the file is (length, codec, tags), and ffplay plays
// it in a child with no window. Nothing here starts by itself: play is
// a call, and stop, the destructor or another play kills the child.
// ffplay tells no position, so the caller keeps the clock; a seek is a
// new child started at that second.
#pragma once

#include "core/child.h"
#include "core/location.h"

#include <QByteArray>
#include <QObject>
#include <QString>

namespace core {

struct AudioInfo {
    bool valid = false;    // there is an audio stream
    double duration = 0;   // seconds, 0 when the container does not say
    QString codec;
    int sampleRate = 0;    // Hz
    int channels = 0;
    qint64 bitRate = 0;    // bits per second
    // Tags as text, control characters out, capped at kTagChars.
    QString title;
    QString artist;
    QString album;
    QString track;
    QString year;
};
constexpr int kTagChars = 200;

// Parses "ffprobe -of json" output with the entries the player asks
// for. What does not make sense is left empty. Exposed for tests.
AudioInfo parseAudioInfo(const QByteArray& json);

class AudioPlayer : public QObject {
    Q_OBJECT
public:
    explicit AudioPlayer(QObject* parent = nullptr);
    ~AudioPlayer() override;

    // Local files only: the tools need a path.
    void probe(const Location& file, quint64 generation);
    // Plays from that second; an earlier child is killed first.
    void play(const Location& file, double seconds, quint64 generation);
    bool playing() const { return play_.running(); }
    void stop();  // kills the child; a probe is left alone
    void cancel();  // the probe as well

Q_SIGNALS:
    void infoReady(quint64 generation, core::AudioInfo info);
    void ended(quint64 generation);  // the file ran out
    void failed(quint64 generation, const QString& message);

private:
    Child probe_;  // ffprobe, run to its end
    Child play_;   // ffplay, for as long as it plays
};

} // namespace core

Q_DECLARE_METATYPE(core::AudioInfo)
