#include "core/fileops.h"

#include "core/gobject.h"

#include <QFile>

namespace core {

Location uniqueSibling(const Location& file)
{
    const QByteArray name = file.basename();
    const Location parent = file.parent();
    int dot = name.lastIndexOf('.');
    if (dot <= 0)
        dot = name.size();
    const QByteArray stem = name.left(dot);
    const QByteArray ext = name.mid(dot);
    for (int n = 2; n < 10000; ++n) {
        const Location candidate = parent.child(stem + " (" + QByteArray::number(n) + ")" + ext);
        if (!g_file_query_exists(candidate.gfile(), nullptr))
            return candidate;
    }
    return file;
}

namespace {
struct MkdirRequest {
    std::function<void(const QString&)> done;

    static void onDone(GObject* source, GAsyncResult* result, gpointer data)
    {
        std::unique_ptr<MkdirRequest> req(static_cast<MkdirRequest*>(data));
        GError* error = nullptr;
        g_file_make_directory_finish(G_FILE(source), result, &error);
        GErrorPtr err(error);
        req->done(errorMessage(err.get()));
    }
};
struct CreateRequest {
    std::function<void(const QString&)> done;

    static void onDone(GObject* source, GAsyncResult* result, gpointer data)
    {
        std::unique_ptr<CreateRequest> req(static_cast<CreateRequest*>(data));
        GError* error = nullptr;
        GPtr<GFileOutputStream> out(g_file_create_finish(G_FILE(source), result, &error));
        GErrorPtr err(error);
        if (out)
            g_output_stream_close(G_OUTPUT_STREAM(out.get()), nullptr, nullptr);
        req->done(errorMessage(err.get()));
    }
};

struct RenameRequest {
    std::function<void(const QString&, const QByteArray&, const QString&)> done;

    static void onDone(GObject* source, GAsyncResult* result, gpointer data)
    {
        std::unique_ptr<RenameRequest> req(static_cast<RenameRequest*>(data));
        GError* error = nullptr;
        GPtr<GFile> renamed(g_file_set_display_name_finish(G_FILE(source), result, &error));
        GErrorPtr err(error);
        QByteArray name;
        QString display;
        if (renamed) {
            GStr base(g_file_get_basename(renamed.get()));
            name = QByteArray(base.get());
            GStr shown(g_filename_display_name(base.get()));
            display = QString::fromUtf8(shown.get());
        }
        req->done(errorMessage(err.get()), name, display);
    }
};
// Two steps: the mode as it is, then the merged one.
struct ModeRequest {
    quint32 mode;
    quint32 mask;
    GFileQueryInfoFlags flags;
    std::function<void(const QString&)> done;

    static void onRead(GObject* source, GAsyncResult* result, gpointer data)
    {
        auto* req = static_cast<ModeRequest*>(data);
        GError* error = nullptr;
        GPtr<GFileInfo> info(g_file_query_info_finish(G_FILE(source), result, &error));
        GErrorPtr err(error);
        if (!info) {
            req->done(errorMessage(err.get()));
            delete req;
            return;
        }
        const quint32 old = g_file_info_get_attribute_uint32(info.get(), G_FILE_ATTRIBUTE_UNIX_MODE);
        GPtr<GFileInfo> change(g_file_info_new());
        g_file_info_set_attribute_uint32(change.get(), G_FILE_ATTRIBUTE_UNIX_MODE,
                                         mergedMode(old, req->mode, req->mask));
        g_file_set_attributes_async(G_FILE(source), change.get(), req->flags, G_PRIORITY_DEFAULT, nullptr,
                                    &ModeRequest::onDone, req);
    }

    static void onDone(GObject* source, GAsyncResult* result, gpointer data)
    {
        std::unique_ptr<ModeRequest> req(static_cast<ModeRequest*>(data));
        GError* error = nullptr;
        g_file_set_attributes_finish(G_FILE(source), result, nullptr, &error);
        GErrorPtr err(error);
        req->done(errorMessage(err.get()));
    }
};
} // namespace

void setMode(const Location& file, quint32 mode, quint32 mask, std::function<void(const QString& error)> done,
             bool followLinks)
{
    if (!file.isValid()) {
        done(QStringLiteral("invalid location"));
        return;
    }
    const GFileQueryInfoFlags flags = followLinks ? G_FILE_QUERY_INFO_NONE : G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS;
    auto* req = new ModeRequest{mode, mask, flags, std::move(done)};
    g_file_query_info_async(file.gfile(), G_FILE_ATTRIBUTE_UNIX_MODE, flags, G_PRIORITY_DEFAULT, nullptr,
                            &ModeRequest::onRead, req);
}

void setOwner(const Location& file, const OwnerChange& owner, std::function<void(const QString& error)> done,
              bool followLinks)
{
    if (!file.isValid() || owner.isEmpty()) {
        done(QStringLiteral("invalid location"));
        return;
    }
    GPtr<GFileInfo> change(g_file_info_new());
    if (owner.uid)
        g_file_info_set_attribute_uint32(change.get(), G_FILE_ATTRIBUTE_UNIX_UID, *owner.uid);
    if (owner.gid)
        g_file_info_set_attribute_uint32(change.get(), G_FILE_ATTRIBUTE_UNIX_GID, *owner.gid);
    // The completion is the mode's: one finish call, one message.
    auto* req = new ModeRequest{0, 0, G_FILE_QUERY_INFO_NONE, std::move(done)};
    g_file_set_attributes_async(file.gfile(), change.get(),
                                followLinks ? G_FILE_QUERY_INFO_NONE : G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS,
                                G_PRIORITY_DEFAULT, nullptr, &ModeRequest::onDone, req);
}

std::vector<QByteArray> folderNames(const QString& line, QStringList* refused)
{
    std::vector<QByteArray> out;
    QString current;
    bool quoted = false;
    const auto flush = [&] {
        const QString name = current.trimmed();
        current.clear();
        QStringList parts = name.split(QLatin1Char('/'), Qt::SkipEmptyParts);
        if (parts.isEmpty())
            return;
        if (parts.contains(QStringLiteral(".")) || parts.contains(QStringLiteral(".."))) {
            if (refused)
                refused->append(name);
            return;
        }
        const QByteArray path = QFile::encodeName(parts.join(QLatin1Char('/')));
        if (std::find(out.begin(), out.end(), path) == out.end())
            out.push_back(path);
    };
    for (qsizetype i = 0; i < line.size(); ++i) {
        const QChar ch = line.at(i);
        if (ch == QLatin1Char('"') && i + 1 < line.size() && line.at(i + 1) == QLatin1Char('"'))
            current += line.at(++i);  // two are one, in the name
        else if (ch == QLatin1Char('"'))
            quoted = !quoted;
        else if (ch == QLatin1Char(';') && !quoted)
            flush();
        else
            current += ch;
    }
    flush();
    return out;
}

namespace {

// One folder after another, parents first: each path is its steps from
// the top, and a step that fails drops the rest of its path.
struct ManyRequest {
    struct Step {
        Location dir;
        size_t path;
        bool last;
    };
    std::vector<Step> steps;
    std::vector<QByteArray> paths;
    std::vector<QByteArray> created;  // uris, to tell a new parent from an old one
    MadeFolders result;
    std::function<void(const MadeFolders&)> done;
    size_t at = 0;

    void next()
    {
        if (at == steps.size()) {
            done(result);
            delete this;
            return;
        }
        g_file_make_directory_async(steps[at].dir.gfile(), G_PRIORITY_DEFAULT, nullptr, &ManyRequest::onDone, this);
    }

    static void onDone(GObject* source, GAsyncResult* res, gpointer data)
    {
        auto* self = static_cast<ManyRequest*>(data);
        const Step step = self->steps[self->at];
        GError* error = nullptr;
        const bool ok = g_file_make_directory_finish(G_FILE(source), res, &error);
        GErrorPtr err(error);
        const auto has = [&](const Location& l) {
            return std::find(self->created.begin(), self->created.end(), l.uri().toUtf8()) != self->created.end();
        };
        if (ok) {
            if (!has(step.dir.parent()))
                self->result.made.push_back(step.dir);
            self->created.push_back(step.dir.uri().toUtf8());
            ++self->at;
        } else if (!step.last && g_error_matches(err.get(), G_IO_ERROR, G_IO_ERROR_EXISTS)) {
            ++self->at;  // on the way and there already
        } else {
            self->result.errors << QStringLiteral("%1: %2").arg(QFile::decodeName(self->paths[step.path]),
                                                                QString::fromUtf8(err->message));
            while (self->at < self->steps.size() && self->steps[self->at].path == step.path)
                ++self->at;
        }
        self->next();
    }
};

} // namespace

void makeDirectories(const Location& dir, const std::vector<QByteArray>& paths, std::function<void(const MadeFolders&)> done)
{
    auto* req = new ManyRequest;
    req->paths = paths;
    req->done = std::move(done);
    if (dir.isValid())
        for (size_t i = 0; i < paths.size(); ++i) {
            const QList<QByteArray> parts = paths[i].split('/');
            Location at = dir;
            for (qsizetype k = 0; k < parts.size(); ++k) {
                at = at.child(parts[k]);
                req->steps.push_back({at, i, k == parts.size() - 1});
            }
        }
    else
        req->result.errors << QStringLiteral("invalid location");
    req->next();
}

void createFile(const Location& file, std::function<void(const QString& error)> done)
{
    if (!file.isValid()) {
        done(QStringLiteral("invalid location"));
        return;
    }
    auto* req = new CreateRequest{std::move(done)};
    g_file_create_async(file.gfile(), G_FILE_CREATE_NONE, G_PRIORITY_DEFAULT, nullptr, &CreateRequest::onDone, req);
}

void renameEntry(const Location& file, const QString& newName,
                 std::function<void(const QString& error, const QByteArray& actualName,
                                    const QString& display)> done)
{
    if (!file.isValid()) {
        done(QStringLiteral("invalid location"), {}, {});
        return;
    }
    auto* req = new RenameRequest{std::move(done)};
    g_file_set_display_name_async(file.gfile(), newName.toUtf8().constData(), G_PRIORITY_DEFAULT, nullptr,
                                  &RenameRequest::onDone, req);
}

void makeDirectory(const Location& dir, std::function<void(const QString& error)> done)
{
    if (!dir.isValid()) {
        done(QStringLiteral("invalid location"));
        return;
    }
    auto* req = new MkdirRequest{std::move(done)};
    g_file_make_directory_async(dir.gfile(), G_PRIORITY_DEFAULT, nullptr, &MkdirRequest::onDone, req);
}

} // namespace core
