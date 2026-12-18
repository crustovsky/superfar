#include "config.h"

#include "core/match.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardPaths>
#include <QVersionNumber>
#include <algorithm>

namespace {
constexpr int kHistoryLimit = 500;
// The state file is the app's own, and still a file: a count or a size
// that no session wrote is cut to what one could have.
constexpr int kTabLimit = 200;
constexpr int kWindowLimit = 16384;

QList<Config::TabState> readTabs(QSettings& s, const QString& side)
{
    QList<Config::TabState> out;
    const int n = std::min(s.beginReadArray(QStringLiteral("session/") + side), kTabLimit);
    for (int i = 0; i < n; ++i) {
        s.setArrayIndex(i);
        Config::TabState t;
        t.uri = s.value(QStringLiteral("uri")).toString();
        t.hidden = s.value(QStringLiteral("hidden"), false).toBool();
        t.locked = s.value(QStringLiteral("locked"), false).toBool();
        t.sizes = s.value(QStringLiteral("sizes"), false).toBool();
        t.thumbs = s.value(QStringLiteral("thumbs"), false).toBool();
        t.cursor = s.value(QStringLiteral("cursor")).toString();
        t.sort = s.value(QStringLiteral("sort")).toString();
        t.descending = s.value(QStringLiteral("descending"), false).toBool();
        if (!t.uri.isEmpty())
            out.append(t);
    }
    s.endArray();
    return out;
}

void writeTabs(QSettings& s, const QString& side, const QList<Config::TabState>& tabs)
{
    s.remove(QStringLiteral("session/") + side);
    s.beginWriteArray(QStringLiteral("session/") + side, static_cast<int>(tabs.size()));
    for (int i = 0; i < tabs.size(); ++i) {
        s.setArrayIndex(i);
        s.setValue(QStringLiteral("uri"), tabs[i].uri);
        s.setValue(QStringLiteral("hidden"), tabs[i].hidden);
        s.setValue(QStringLiteral("locked"), tabs[i].locked);
        s.setValue(QStringLiteral("sizes"), tabs[i].sizes);
        s.setValue(QStringLiteral("thumbs"), tabs[i].thumbs);
        if (!tabs[i].cursor.isEmpty())
            s.setValue(QStringLiteral("cursor"), tabs[i].cursor);
        if (!tabs[i].sort.isEmpty() && tabs[i].sort != QLatin1String("name"))
            s.setValue(QStringLiteral("sort"), tabs[i].sort);
        if (tabs[i].descending)
            s.setValue(QStringLiteral("descending"), true);
    }
    s.endArray();
}

// Keys the app writes on its own; they belong in the state file.
bool isState(const QString& key)
{
    if (key.startsWith(QLatin1String("session/")) || key.startsWith(QLatin1String("history/"))
        || key.startsWith(QLatin1String("window/")))
        return true;
    if (key == QLatin1String("layout/tree") || key == QLatin1String("layout/panes"))
        return true;
    // Dragged widths; the arrangement in the config is the user's seed.
    return key.startsWith(QLatin1String("columns/")) && !key.endsWith(QLatin1String("/hidden"))
        && !key.endsWith(QLatin1String("/order"));
}

// A line written by hand as a,b reads as a list; the same value set
// through QSettings is quoted and reads as one string. Either way: the
// names.
QStringList names(const QVariant& value)
{
    QStringList out;
    for (const QString& part : value.toStringList())
        for (const QString& name : part.split(QLatin1Char(','), Qt::SkipEmptyParts))
            if (!name.trimmed().isEmpty())
                out << name.trimmed();
    return out;
}

// A value as a line of the file holds it: bare when it is one plain key,
// quoted otherwise (a semicolon starts a comment, a comma a list).
QByteArray iniValue(const QString& value)
{
    const bool plain = std::ranges::all_of(value, [](QChar c) {
        return c.unicode() < 128 && (c.isLetterOrNumber() || c == QLatin1Char('+') || c == QLatin1Char('-') || c == QLatin1Char('_'));
    });
    if (plain)
        return value.toLatin1();
    QByteArray text = value.toUtf8();
    text.replace('\\', "\\\\");
    text.replace('"', "\\\"");
    return '"' + text + '"';
}

// The config is the user's file: lines are added to [keys] and values of
// [keys] lines replaced in its text, and every other byte stays (comments,
// order, sections QSettings would rename). False when it cannot be written.
bool editKeys(const QString& path, const QList<QPair<QString, QString>>& add, const QHash<QString, QString>& replace)
{
    QByteArray text;
    if (QFile file(path); file.open(QIODevice::ReadOnly))
        text = file.readAll();
    QList<QByteArray> lines;
    if (text.isEmpty())
        lines = {"; superfar: Command=Key, or Command=\"Key;Key\" for several; an empty value unbinds.", "[keys]"};
    else
        lines = text.split('\n');
    if (!lines.last().isEmpty())
        lines.append(QByteArray());  // the file ends with a newline
    qsizetype start = -1;
    qsizetype end = lines.size() - 1;
    for (qsizetype i = 0; i < lines.size(); ++i) {
        const QByteArray line = lines[i].trimmed();
        if (!line.startsWith('['))
            continue;
        if (start >= 0) {
            end = i;
            break;
        }
        if (line == "[keys]")
            start = i;
    }
    if (start < 0) {
        start = lines.size() - 1;
        if (start > 0 && !lines[start - 1].trimmed().isEmpty())
            lines.insert(start++, QByteArray());
        lines.insert(start, QByteArray("[keys]"));
        end = lines.size() - 1;
    }
    const QByteArray eol = lines[start].endsWith('\r') ? QByteArray("\r") : QByteArray();
    for (qsizetype i = start + 1; i < end; ++i) {
        const QByteArray line = lines[i].trimmed();
        const qsizetype eq = line.indexOf('=');
        if (eq <= 0 || line.startsWith(';') || line.startsWith('#'))
            continue;
        const QString key = QString::fromUtf8(line.left(eq).trimmed());
        if (const auto it = replace.constFind(key); it != replace.cend())
            lines[i] = key.toUtf8() + '=' + iniValue(it.value()) + eol;
    }
    while (end - 1 > start && lines[end - 1].trimmed().isEmpty())
        --end;  // before the blank lines that close the section
    for (const auto& [key, value] : add)
        lines.insert(end++, key.toUtf8() + '=' + iniValue(value) + eol);
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile out(path);  // all of it or none; a symlinked config stays a link
    return out.open(QIODevice::WriteOnly) && out.write(lines.join('\n')) >= 0 && out.commit();
}

QSettings openConfig(const QString& path)
{
    return path.isEmpty() ? QSettings(QSettings::IniFormat, QSettings::UserScope,
                                      QStringLiteral("superfar"), QStringLiteral("superfar"))
                          : QSettings(path, QSettings::IniFormat);
}

QSettings openState(const QString& configPath, const QString& statePath)
{
    if (!statePath.isEmpty())
        return QSettings(statePath, QSettings::IniFormat);
    if (!configPath.isEmpty())
        return QSettings(QFileInfo(configPath).absolutePath() + QStringLiteral("/state.ini"), QSettings::IniFormat);
    return QSettings(QStandardPaths::writableLocation(QStandardPaths::StateLocation) + QStringLiteral("/state.ini"),
                     QSettings::IniFormat);
}
} // namespace

Config::Config(const QString& path, const QString& statePath, QObject* parent)
    : QObject(parent)
    , settings_(openConfig(path))
    , state_(openState(path, statePath))
{
    migrateState();
}

void Config::migrateState()
{
    // Versions before 0.6 kept everything in the config. Move the state
    // over once, so the config stops changing under the user.
    if (!state_.allKeys().isEmpty())
        return;
    bool moved = false;
    for (const QString& key : settings_.allKeys()) {
        if (!isState(key))
            continue;
        state_.setValue(key, settings_.value(key));
        settings_.remove(key);
        moved = true;
    }
    if (moved)
        sync();
}

QString Config::choice(const QString& group, const QString& key, const QString& fallback) const
{
    return state_.value(group + QLatin1Char('/') + key, fallback).toString();
}

void Config::setChoice(const QString& group, const QString& key, const QString& value)
{
    state_.setValue(group + QLatin1Char('/') + key, value);
}

QString Config::lastVersion() const
{
    return state_.value(QStringLiteral("about/lastVersion")).toString();
}

void Config::setLastVersion(const QString& version)
{
    state_.setValue(QStringLiteral("about/lastVersion"), version);
}

void Config::sync()
{
    settings_.sync();
    state_.sync();
}

QHash<QString, QStringList> Config::keyBindings() const
{
    QHash<QString, QStringList> out;
    settings_.beginGroup(QStringLiteral("keys"));
    for (const QString& key : settings_.childKeys()) {
        // A key that is a comma (Ctrl+,) splits the line into a list.
        const QString value = settings_.value(key).toStringList().join(QLatin1Char(','));
        out.insert(key, value.isEmpty() ? QStringList() : value.split(QLatin1Char(';'), Qt::SkipEmptyParts));
    }
    settings_.endGroup();
    return out;
}

QStringList Config::unquotedKeyLines() const
{
    // QSettings has already dropped what followed the semicolon; only
    // the file itself still shows that something was there.
    QStringList out;
    QFile file(settings_.fileName());
    if (!file.open(QIODevice::ReadOnly))
        return out;
    bool inKeys = false;
    while (!file.atEnd()) {
        const QByteArray line = file.readLine().trimmed();
        if (line.startsWith('[')) {
            inKeys = line == "[keys]";
            continue;
        }
        const qsizetype eq = line.indexOf('=');
        if (!inKeys || eq <= 0 || line.startsWith(';') || line.startsWith('#'))
            continue;
        const QByteArray value = line.mid(eq + 1).trimmed();
        if (!value.startsWith('"') && value.contains(';'))
            out << QStringLiteral("%1: only the first key of %2 is bound; quote the line: %1=\"%2\"")
                       .arg(QString::fromUtf8(line.left(eq).trimmed()), QString::fromUtf8(value));
    }
    return out;
}

void Config::writeDefaultKeys(const QList<QPair<QString, QStringList>>& defaults, const QList<RetiredKey>& retired,
                              const QString& version)
{
    // Once per command: a command added in a later version gets its line
    // too, and nothing the user wrote is touched. A line that still reads
    // as an older default was not written by the user either, as long as
    // the config comes from before that default was retired. Versions
    // that kept no record brought the config up to date on every start,
    // so the last one run stands in; no record at all is "before all".
    const QString seenKey = QStringLiteral("keys/defaults");
    QString seen = state_.value(seenKey).toString();
    if (seen.isEmpty())
        seen = lastVersion();
    const QVersionNumber from = QVersionNumber::fromString(seen);
    auto stillOld = [&](const RetiredKey& r) {
        return version.isEmpty() || QVersionNumber::compare(from, QVersionNumber::fromString(r.since)) < 0;
    };
    if (!version.isEmpty() && seen != version)
        state_.setValue(seenKey, version);
    QList<QPair<QString, QString>> add;
    QHash<QString, QString> replace;
    settings_.beginGroup(QStringLiteral("keys"));
    for (const auto& [name, seqs] : defaults) {
        const QString value = seqs.join(QLatin1Char(';'));
        if (!settings_.contains(name)) {
            add.append({name, value});
            continue;
        }
        // As keyBindings reads it: a comma makes the value a list.
        const QString has = settings_.value(name).toStringList().join(QLatin1Char(','));
        for (const RetiredKey& r : retired)
            if (r.name == name && has == r.value && r.value != value && stillOld(r))
                replace.insert(name, value);
    }
    settings_.endGroup();
    if (add.isEmpty() && replace.isEmpty())
        return;
    // As text, not through QSettings, which writes the whole file anew:
    // comments gone, lines sorted, [columns/left] turned into [columns].
    settings_.sync();
    if (editKeys(settings_.fileName(), add, replace))
        settings_.sync();  // read what is there now
}

Config::Columns Config::columns(const QString& side) const
{
    Columns c;
    const QString group = QStringLiteral("columns/") + side;
    const QString order = group + QStringLiteral("/order");
    const QString hidden = group + QStringLiteral("/hidden");
    // The arrangement is one thing: all of it from the state once the
    // window has changed it, else all of it from the config.
    QSettings& from = state_.contains(order) || state_.contains(hidden) ? state_ : settings_;
    c.order = names(from.value(order));
    c.hidden = names(from.value(hidden));
    for (QSettings* s : {&settings_, &state_}) {
        s->beginGroup(group);
        for (const QString& key : s->childKeys())
            if (key != QLatin1String("order") && key != QLatin1String("hidden"))
                c.widths.insert(key, s->value(key).toInt());  // the state, read last, wins
        s->endGroup();
    }
    return c;
}

void Config::setColumnWidth(const QString& side, const QString& column, int width)
{
    state_.setValue(QStringLiteral("columns/%1/%2").arg(side, column), width);
}

void Config::setColumnLayout(const QString& side, const QStringList& order, const QStringList& hidden)
{
    state_.setValue(QStringLiteral("columns/%1/order").arg(side), order.join(QLatin1Char(',')));
    state_.setValue(QStringLiteral("columns/%1/hidden").arg(side), hidden.join(QLatin1Char(',')));
}

void Config::resetColumns(const QString& side)
{
    state_.remove(QStringLiteral("columns/") + side);
}

bool Config::stackedSplit() const
{
    return settings_.value(QStringLiteral("layout/split"), QStringLiteral("side-by-side")).toString()
        == QLatin1String("stacked");
}

bool Config::previewThirdSlot() const
{
    return settings_.value(QStringLiteral("layout/preview"), QStringLiteral("borrow")).toString()
        == QLatin1String("third");
}

QList<int> Config::splitterSizes(const QString& name) const
{
    QList<int> out;
    for (const QString& s : state_.value(QStringLiteral("layout/") + name).toString().split(QLatin1Char(','), Qt::SkipEmptyParts))
        out.append(s.toInt());
    return out;
}

void Config::setSplitterSizes(const QString& name, const QList<int>& sizes)
{
    QStringList parts;
    for (int s : sizes)
        parts << QString::number(s);
    state_.setValue(QStringLiteral("layout/") + name, parts.join(QLatin1Char(',')));
}

QSize Config::windowSize() const
{
    const QSize size = state_.value(QStringLiteral("window/size"), QSize()).toSize();
    return size.isValid() ? size.boundedTo(QSize(kWindowLimit, kWindowLimit)) : QSize();
}

void Config::setWindowSize(const QSize& size)
{
    state_.setValue(QStringLiteral("window/size"), size);
}

Config::Session Config::session() const
{
    Session s;
    s.left = readTabs(state_, QStringLiteral("left"));
    s.right = readTabs(state_, QStringLiteral("right"));
    s.leftActive = state_.value(QStringLiteral("session/leftActive"), 0).toInt();
    s.rightActive = state_.value(QStringLiteral("session/rightActive"), 0).toInt();
    s.activePane = state_.value(QStringLiteral("session/activePane"), QStringLiteral("left")).toString();
    s.tree = state_.value(QStringLiteral("session/tree"), true).toBool();
    s.valid = !s.left.isEmpty() && !s.right.isEmpty();
    return s;
}

void Config::saveSession(const Session& s)
{
    writeTabs(state_, QStringLiteral("left"), s.left);
    writeTabs(state_, QStringLiteral("right"), s.right);
    state_.setValue(QStringLiteral("session/leftActive"), s.leftActive);
    state_.setValue(QStringLiteral("session/rightActive"), s.rightActive);
    state_.setValue(QStringLiteral("session/activePane"), s.activePane);
    state_.setValue(QStringLiteral("session/tree"), s.tree);
}

void Config::recordVisit(const QString& uri, qint64 now)
{
    if (uri.isEmpty())
        return;
    state_.beginGroup(QStringLiteral("history"));
    // Slashes would nest groups; keep the uri as a single key.
    const QString key = QString::fromLatin1(uri.toUtf8().toPercentEncoding("-._~:"));
    const QStringList old = state_.value(key).toString().split(QLatin1Char(','));
    const int count = old.size() == 2 ? old[0].toInt() + 1 : 1;
    state_.setValue(key, QStringLiteral("%1,%2").arg(count).arg(now));
    QStringList keys = state_.childKeys();
    if (keys.size() > kHistoryLimit) {
        // Drop the lowest-scoring entries down to the limit.
        QList<Visit> all;
        for (const QString& k : keys) {
            const QStringList v = state_.value(k).toString().split(QLatin1Char(','));
            all.append({k, v.value(0).toInt(), v.value(1).toLongLong()});
        }
        std::sort(all.begin(), all.end(), [now](const Visit& a, const Visit& b) { return frecency(a, now) < frecency(b, now); });
        for (int i = 0; i < all.size() - kHistoryLimit; ++i)
            state_.remove(all[i].uri);
    }
    state_.endGroup();
}

QList<Config::Visit> Config::history() const
{
    QList<Visit> out;
    state_.beginGroup(QStringLiteral("history"));
    for (const QString& key : state_.childKeys()) {
        const QStringList v = state_.value(key).toString().split(QLatin1Char(','));
        if (v.size() != 2)
            continue;
        out.append({QString::fromUtf8(QByteArray::fromPercentEncoding(key.toLatin1())), v[0].toInt(), v[1].toLongLong()});
    }
    state_.endGroup();
    return out;
}

double Config::frecency(const Visit& v, qint64 now)
{
    const qint64 age = std::max<qint64>(0, now - v.last);
    double weight = 10;
    if (age < 4 * 3600)
        weight = 100;
    else if (age < 24 * 3600)
        weight = 70;
    else if (age < 4 * 24 * 3600)
        weight = 50;
    else if (age < 14 * 24 * 3600)
        weight = 30;
    return v.count * weight;
}

QList<Config::Visit> Config::rank(const QList<Visit>& visits, const QString& text, qint64 now)
{
    struct Scored {
        Visit visit;
        int rank;
        double score;
    };
    QList<Scored> scored;
    const QString needle = text.toCaseFolded();
    for (const Visit& v : visits) {
        const int rank = core::matchRank(v.uri.toCaseFolded(), needle);
        if (rank >= 0)
            scored.append({v, rank, frecency(v, now)});
    }
    std::stable_sort(scored.begin(), scored.end(), [](const Scored& a, const Scored& b) {
        return a.rank != b.rank ? a.rank < b.rank : a.score > b.score;
    });
    QList<Visit> out;
    for (const Scored& s : scored)
        out.append(s.visit);
    return out;
}
