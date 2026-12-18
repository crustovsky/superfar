#include "core/pages.h"

#include "core/gobject.h"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace core {

PdfInfo parsePdfInfo(const QByteArray& output)
{
    PdfInfo info;
    int rotation = 0;
    for (const QByteArray& raw : output.split('\n')) {
        const int colon = raw.indexOf(':');
        if (colon < 0)
            continue;
        const QByteArray key = raw.left(colon).trimmed();
        const QByteArray value = raw.mid(colon + 1).trimmed();
        if (key == "Pages") {
            info.pages = std::max(0, value.toInt());
        } else if (key.startsWith("Page ") && key.endsWith(" size")) {  // "Page size", "Page    7 size"
            // "612 x 792 pts (letter)"
            const QList<QByteArray> parts = value.split(' ');
            if (parts.size() >= 3 && parts[1] == "x") {
                info.widthPt = parts[0].toDouble();
                info.heightPt = parts[2].toDouble();
            }
        } else if (key.startsWith("Page ") && key.endsWith(" rot")) {
            rotation = value.toInt();
        } else if (key == "Encrypted") {
            info.encrypted = value.startsWith("yes");
        }
    }
    if (rotation == 90 || rotation == 270)
        std::swap(info.widthPt, info.heightPt);
    if (!(info.widthPt > 0) || !(info.heightPt > 0))
        info.widthPt = info.heightPt = 0;
    return info;
}

Raster parsePpm(const QByteArray& data)
{
    // "P6" then width, height and maxval, each preceded by whitespace,
    // then one whitespace byte and the pixels. pdftoppm writes no
    // comments; a reader of its output need not accept them.
    Raster out;
    if (!data.startsWith("P6"))
        return out;
    int pos = 2;
    quint64 numbers[3] = {0, 0, 0};
    for (quint64& n : numbers) {
        while (pos < data.size() && std::isspace(static_cast<unsigned char>(data[pos])))
            ++pos;
        const int start = pos;
        while (pos < data.size() && data[pos] >= '0' && data[pos] <= '9' && pos - start < 10)
            n = n * 10 + static_cast<quint64>(data[pos++] - '0');
        if (pos == start)
            return out;
    }
    if (pos >= data.size() || !std::isspace(static_cast<unsigned char>(data[pos])))
        return out;
    ++pos;
    if (numbers[0] == 0 || numbers[1] == 0 || numbers[2] != 255 || numbers[0] > 32768 || numbers[1] > 32768)
        return out;
    const quint64 bytes = numbers[0] * numbers[1] * 3;
    if (static_cast<quint64>(data.size() - pos) < bytes)
        return out;
    out.width = static_cast<quint32>(numbers[0]);
    out.height = static_cast<quint32>(numbers[1]);
    out.rgb = data.mid(pos, static_cast<qsizetype>(bytes));
    return out;
}

double fitDpi(double widthPt, double heightPt, quint32 boxWidth, quint32 boxHeight)
{
    if (!(widthPt > 0) || !(heightPt > 0) || boxWidth == 0 || boxHeight == 0)
        return 72;
    const double scale = std::min(boxWidth / widthPt, boxHeight / heightPt);
    // Bounded both ways: a tiny slot still renders legibly for the zoom
    // ImageView does, and a huge page in a huge slot stays a few MB.
    double dpi = std::clamp(72 * scale, 18.0, 400.0);
    // The floor is for small slots, not for a page of a square kilometre.
    const double pixels = (widthPt * dpi / 72) * (heightPt * dpi / 72);
    if (pixels > static_cast<double>(kMaxPagePixels))
        dpi *= std::sqrt(static_cast<double>(kMaxPagePixels) / pixels);
    return dpi;
}

PageRenderer::PageRenderer(QObject* parent)
    : QObject(parent)
{
    info_.setOutputLimit(1 << 20);
}

PageRenderer::~PageRenderer()
{
    cancel();
}

bool PageRenderer::succeeded(const Child::Result& r, const char* tool, quint64 generation)
{
    if (!r.spawned) {
        Q_EMIT failed(generation,
                      r.missing ? QStringLiteral("%1 is not installed (package poppler)").arg(QLatin1String(tool)) : r.error,
                      r.missing);
        return false;
    }
    if (r.overflow) {
        Q_EMIT failed(generation, QStringLiteral("%1 wrote more than a page can be").arg(QLatin1String(tool)), false);
        return false;
    }
    if (!r.ok) {
        // pdfinfo exits 1 on a damaged file after printing what it
        // could; the last stderr line says why.
        Q_EMIT failed(generation, r.why(tool, true), false);
        return false;
    }
    return true;
}

void PageRenderer::info(const Location& file, quint64 generation)
{
    info_.cancel();
    const QByteArray path = file.path();
    if (path.isEmpty()) {
        Q_EMIT failed(generation, QStringLiteral("pages render from local files only"), true);
        return;
    }
    const char* argv[] = {"pdfinfo", path.constData(), nullptr};
    info_.run(argv, [this, generation](const Child::Result& r) {
        if (succeeded(r, "pdfinfo", generation))
            Q_EMIT infoReady(generation, parsePdfInfo(r.out));
    });
}

void PageRenderer::render(const Location& file, int page, QSize box, quint64 generation)
{
    render_.cancel();
    const QByteArray path = file.path();
    if (path.isEmpty() || page < 1) {
        Q_EMIT failed(generation, QStringLiteral("pages render from local files only"), true);
        return;
    }
    // The size of this page, not of the first: the resolution that fits
    // a stamp makes gigabytes of a poster.
    const QByteArray pageText = QByteArray::number(page);
    const char* argv[] = {"pdfinfo", "-f", pageText.constData(), "-l", pageText.constData(), path.constData(), nullptr};
    render_.setOutputLimit(1 << 20);
    render_.run(argv, [this, path, page, box, generation](const Child::Result& r) {
        if (!succeeded(r, "pdfinfo", generation))
            return;
        const PdfInfo size = parsePdfInfo(r.out);
        renderAt(path, page, box,
                 fitDpi(size.widthPt, size.heightPt, static_cast<quint32>(std::max(1, box.width())),
                        static_cast<quint32>(std::max(1, box.height()))),
                 generation);
    });
}

void PageRenderer::renderAt(const QByteArray& path, int page, QSize box, double dpi, quint64 generation)
{
    const QByteArray pageText = QByteArray::number(page);
    const QByteArray dpiText = QByteArray::number(dpi, 'f', 4);
    // No output root: a single page goes to stdout as a binary PPM. If
    // the size read was not the truth, the limit is: the page that fits
    // and some slack for where the two tools round differently.
    const char* argv[] = {"pdftoppm", "-r", dpiText.constData(), "-f", pageText.constData(), "-l",
                          pageText.constData(), path.constData(), nullptr};
    render_.setOutputLimit(static_cast<qint64>(kMaxPagePixels * 3 + kMaxPagePixels / 2));
    render_.run(argv, [this, generation, page, box](const Child::Result& r) {
        if (!succeeded(r, "pdftoppm", generation))
            return;
        Raster raster = parsePpm(r.out);
        if (raster.rgb.isEmpty())
            Q_EMIT failed(generation, QStringLiteral("pdftoppm wrote no page"), false);
        else
            Q_EMIT rendered(generation, page, box, std::move(raster));
    });
}

void PageRenderer::cancel()
{
    info_.cancel();
    render_.cancel();
}

} // namespace core
