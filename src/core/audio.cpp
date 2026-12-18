#include "core/audio.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <algorithm>
#include <cmath>

namespace core {

namespace {

double finitePositive(const QJsonValue& v)
{
    const double d = v.isString() ? v.toString().toDouble() : v.toDouble();
    return std::isfinite(d) && d > 0 ? d : 0;
}

// A whole number within reason, else 0.
qint64 count(const QJsonValue& v, qint64 most)
{
    const double d = finitePositive(v);
    return d >= 1 && d <= static_cast<double>(most) ? static_cast<qint64>(d) : 0;
}

// A tag is somebody else's text: one line, nothing that is not
// printable, and no longer than a label can show.
QString cleanTag(const QString& raw)
{
    QString out;
    out.reserve(kTagChars);
    // No more is looked at than could end up shown.
    const qsizetype most = std::min(raw.size(), qsizetype{4} * kTagChars);
    for (qsizetype i = 0; i < most; ++i) {
        const QChar c = raw.at(i);
        out += c.isPrint() && !c.isSurrogate() ? c : QLatin1Char(' ');
    }
    out = out.simplified();
    if (out.size() > kTagChars || raw.size() > most)
        out = out.left(kTagChars - 1) + QChar(0x2026);
    return out;
}

// Containers disagree on the case of tag names (TITLE in Vorbis
// comments), and on where tags live: the stream's win over the file's.
QString tag(const QJsonObject& stream, const QJsonObject& format, const char* name)
{
    for (const QJsonObject& tags : {stream, format})
        for (auto it = tags.begin(); it != tags.end(); ++it)
            if (it.key().compare(QLatin1String(name), Qt::CaseInsensitive) == 0 && it.value().isString())
                if (const QString text = cleanTag(it.value().toString()); !text.isEmpty())
                    return text;
    return {};
}

} // namespace

AudioInfo parseAudioInfo(const QByteArray& json)
{
    AudioInfo info;
    const QJsonObject root = QJsonDocument::fromJson(json).object();
    const QJsonArray streams = root.value(QLatin1String("streams")).toArray();
    if (streams.isEmpty())
        return info;
    const QJsonObject stream = streams.first().toObject();
    const QJsonObject format = root.value(QLatin1String("format")).toObject();
    info.valid = true;
    info.codec = cleanTag(stream.value(QLatin1String("codec_name")).toString()).left(32);
    info.sampleRate = static_cast<int>(count(stream.value(QLatin1String("sample_rate")), 10'000'000));
    info.channels = static_cast<int>(count(stream.value(QLatin1String("channels")), 256));
    info.bitRate = count(stream.value(QLatin1String("bit_rate")), 1'000'000'000);
    if (info.bitRate == 0)
        info.bitRate = count(format.value(QLatin1String("bit_rate")), 1'000'000'000);
    info.duration = finitePositive(stream.value(QLatin1String("duration")));
    if (info.duration == 0)
        info.duration = finitePositive(format.value(QLatin1String("duration")));
    if (info.duration > 1e9)
        info.duration = 0;
    const QJsonObject streamTags = stream.value(QLatin1String("tags")).toObject();
    const QJsonObject formatTags = format.value(QLatin1String("tags")).toObject();
    info.title = tag(streamTags, formatTags, "title");
    info.artist = tag(streamTags, formatTags, "artist");
    info.album = tag(streamTags, formatTags, "album");
    info.track = tag(streamTags, formatTags, "track");
    info.year = tag(streamTags, formatTags, "date");
    if (info.year.isEmpty())
        info.year = tag(streamTags, formatTags, "year");
    return info;
}

AudioPlayer::AudioPlayer(QObject* parent)
    : QObject(parent)
{
    qRegisterMetaType<AudioInfo>();
}

AudioPlayer::~AudioPlayer()
{
    cancel();
}

void AudioPlayer::probe(const Location& file, quint64 generation)
{
    probe_.cancel();
    const QByteArray path = file.path();
    if (path.isEmpty()) {
        Q_EMIT failed(generation, QStringLiteral("audio plays from local files only"));
        return;
    }
    const char* const entries = "stream=codec_name,sample_rate,channels,bit_rate,duration:stream_tags"
                                ":format=duration,bit_rate:format_tags";
    const char* argv[] = {"ffprobe", "-v", "error", "-select_streams", "a:0", "-show_entries", entries,
                          "-of", "json", "-protocol_whitelist", "file", path.constData(), nullptr};
    probe_.setOutputLimit(1 << 20);  // tags, however many a file claims
    probe_.run(argv, [this, generation](const Child::Result& r) {
        if (!r.spawned) {
            Q_EMIT failed(generation, r.missing ? QStringLiteral("ffprobe is not installed (package ffmpeg)") : r.error);
            return;
        }
        if (!r.ok) {
            Q_EMIT failed(generation, r.why("ffprobe", true));
            return;
        }
        const AudioInfo info = parseAudioInfo(r.out);
        if (!info.valid)
            Q_EMIT failed(generation, QStringLiteral("No audio stream"));
        else
            Q_EMIT infoReady(generation, info);
    });
}

void AudioPlayer::play(const Location& file, double seconds, quint64 generation)
{
    stop();
    const QByteArray path = file.path();
    if (path.isEmpty()) {
        Q_EMIT failed(generation, QStringLiteral("audio plays from local files only"));
        return;
    }
    const QByteArray at = QByteArray::number(std::max(0.0, seconds), 'f', 3);
    // No window, no picture of the cover, gone when the file ends.
    const char* argv[] = {"ffplay", "-nodisp", "-autoexit", "-vn", "-sn", "-nostats", "-hide_banner", "-loglevel",
                          "error", "-ss", at.constData(), "-protocol_whitelist", "file", "-i", path.constData(), nullptr};
    play_.setOutputLimit(1 << 20);  // it plays for an hour and says only what went wrong
    play_.run(argv, [this, generation](const Child::Result& r) {
        if (!r.spawned)
            Q_EMIT failed(generation, r.missing ? QStringLiteral("ffplay is not installed (package ffmpeg)") : r.error);
        else if (!r.ok)
            Q_EMIT failed(generation, r.why("ffplay", true));
        else
            Q_EMIT ended(generation);
    });
}

void AudioPlayer::stop()
{
    play_.cancel();
}

void AudioPlayer::cancel()
{
    probe_.cancel();
    play_.cancel();
}

} // namespace core
