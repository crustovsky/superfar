// Two INI files through QSettings. The config
// (~/.config/superfar/superfar.ini) holds what the user edits: key
// bindings, a starting point for the columns, layout choices, rename
// presets. The app writes it on the first run, with the default keys,
// and afterwards only to add the line of a command a new version
// brings or to update a line still at an old default. The state file
// (~/.local/state/superfar/state.ini) holds what the app writes on its
// own: the session, the folder history behind Ctrl+G, window and
// splitter sizes, each pane's columns. A dotfile manager can own the
// first without seeing churn from the second.
#pragma once

#include <QHash>
#include <QList>
#include <QObject>
#include <QSettings>
#include <QSize>
#include <QString>
#include <QStringList>

class Config : public QObject {
    Q_OBJECT
public:
    // Empty paths mean the standard locations; a config path alone puts
    // the state file next to it as state.ini.
    explicit Config(const QString& path = QString(), const QString& statePath = QString(),
                    QObject* parent = nullptr);

    // A default of an earlier version, as its config had it, and the
    // version that replaced it.
    struct RetiredKey {
        QString name;
        QString value;
        QString since;
    };
    // [keys] command=Seq;Seq. Absent entries keep the default; an empty
    // value unbinds. The defaults are written out once per command so
    // the file shows what can be changed. A line still holding a retired
    // default takes the new one, but only on the way up from a version
    // older than the one that retired it: the state file records which
    // version's defaults the config has seen, so a line the user sets to
    // an old default today stays. Without a version every one applies.
    QHash<QString, QStringList> keyBindings() const;
    void writeDefaultKeys(const QList<QPair<QString, QStringList>>& defaults, const QList<RetiredKey>& retired = {},
                          const QString& version = QString());
    // [keys] lines typed without quotes around a semicolon: QSettings
    // takes the semicolon for a comment and drops the keys after it.
    // One message per such line, for the start-up report.
    QStringList unquotedKeyLines() const;

    // [columns/left] and [columns/right]: order= and hidden= name the
    // columns left to right and the ones not shown. The config's pair
    // seeds a pane; once the window changes either, the state holds both
    // and is what counts. Widths by column name: the state, else the
    // config. Resetting forgets what the state holds for the pane.
    struct Columns {
        QHash<QString, int> widths;
        QStringList order;
        QStringList hidden;
    };
    Columns columns(const QString& side) const;
    void setColumnWidth(const QString& side, const QString& column, int width);
    void setColumnLayout(const QString& side, const QStringList& order, const QStringList& hidden);
    void resetColumns(const QString& side);

    // [layout] in the config; the sizes in the state
    bool stackedSplit() const;       // panes one above the other
    bool previewThirdSlot() const;   // preview in its own slot, not a borrowed pane
    QList<int> splitterSizes(const QString& name) const;
    void setSplitterSizes(const QString& name, const QList<int>& sizes);
    QSize windowSize() const;
    void setWindowSize(const QSize& size);

    // [session] in the state
    struct TabState {
        QString uri;
        bool hidden = false;
        bool locked = false;
        bool sizes = false;
        bool thumbs = false;
        QString cursor;  // name under the cursor, percent-encoded bytes
        QString sort;    // column name; empty or unknown means name
        bool descending = false;
    };
    struct Session {
        QList<TabState> left;
        QList<TabState> right;
        int leftActive = 0;
        int rightActive = 0;
        QString activePane = QStringLiteral("left");
        bool tree = true;  // the folder tree is shown
        bool valid = false;
    };
    Session session() const;
    void saveSession(const Session& s);

    // [history] uri=count,lastSeconds, in the state
    struct Visit {
        QString uri;
        int count = 0;
        qint64 last = 0;
    };
    void recordVisit(const QString& uri, qint64 now);
    QList<Visit> history() const;
    // Visits matching text (prefix, substring, abbreviation), best first,
    // each group by frecency.
    static QList<Visit> rank(const QList<Visit>& visits, const QString& text, qint64 now);
    static double frecency(const Visit& v, qint64 now);

    // A panel's last choices, in the state under its own group.
    QString choice(const QString& group, const QString& key, const QString& fallback) const;
    void setChoice(const QString& group, const QString& key, const QString& value);

    // [about] in the state: the version that last ran, for a note on the
    // first start of a new one.
    QString lastVersion() const;
    void setLastVersion(const QString& version);

    void sync();
    // The config file itself, for the rename presets.
    QSettings& settings() { return settings_; }
    QString statePath() const { return state_.fileName(); }

private:
    void migrateState();

    mutable QSettings settings_;
    mutable QSettings state_;
};
