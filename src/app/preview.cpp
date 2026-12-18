#include "preview.h"

#include "counted.h"
#include "archivetext.h"
#include "audioplay.h"
#include "core/unixattrs.h"
#include "elidedlabel.h"
#include "highlight.h"
#include "imageview.h"
#include "jobs/format.h"
#include "pagestrip.h"
#include "pdfpages.h"
#include "services.h"
#include "videoplay.h"

#include <QPointer>
#include <QDateTime>
#include <QFontDatabase>
#include <QImage>
#include <QLabel>
#include <QPainter>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QStackedWidget>
#include <QVBoxLayout>

namespace {
constexpr quint32 kTextCap = 1024 * 1024;

QString when(qint64 secs)
{
    return secs > 0 ? QDateTime::fromSecsSinceEpoch(secs).toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")) : QString();
}

QString permissions(quint32 mode)
{
    // The letters as the list's Permissions column has them, s and t included.
    if (mode == 0)
        return {};
    return QStringLiteral("%1 (%2)").arg(core::modeString(mode).mid(1)).arg(mode & 07777, 4, 8, QLatin1Char('0'));
}

bool isPdfType(const QString& contentType)
{
    return contentType == QLatin1String("application/pdf") || contentType == QLatin1String("application/x-pdf");
}

bool isVideoType(const QString& contentType)
{
    return contentType.startsWith(QLatin1String("video/"));
}

bool isAudioType(const QString& contentType)
{
    return contentType.startsWith(QLatin1String("audio/"));
}
} // namespace

Preview::Preview(const Services& services, QWidget* parent)
    : QWidget(parent)
    , image_(new core::ImageLoader(this))
    , fullImage_(new core::ImageLoader(this))
    , reader_(new core::Reader(this))
    , sizer_(new core::DirSizer(services.sizes, this))
    , lister_(new core::ArchiveLister(this))
    , thumbs_(services.thumbs)
    , title_(new ElidedLabel(this))
    , info_(new QLabel(this))
    , strip_(new PageStrip(this))
    , stack_(new QStackedWidget(this))
    , empty_(new QWidget(this))
    , picture_(new ImageView(this))
    , text_(new QPlainTextEdit(this))
    , colours_(new Highlight(services.config, text_->document()))
{
    pdf_ = new PdfPages(stack_, strip_, this);
    video_ = new VideoPlayer(stack_, strip_, services.config, this);
    audio_ = new AudioPlay(stack_, strip_, this);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(title_);
    layout->addWidget(info_);
    layout->addWidget(strip_);
    layout->addWidget(stack_, 1);
    title_->setContentsMargins(4, 2, 4, 2);
    picture_->setMinimumSize(1, 1);
    text_->setReadOnly(true);
    text_->setLineWrapMode(QPlainTextEdit::NoWrap);
    text_->setFocusPolicy(Qt::NoFocus);
    info_->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    info_->setContentsMargins(6, 4, 6, 4);
    info_->setWordWrap(true);
    info_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    info_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Minimum);
    stack_->addWidget(empty_);
    stack_->addWidget(picture_);
    stack_->addWidget(text_);
    setFocusPolicy(Qt::NoFocus);
    textFont_ = text_->font();

    connect(image_, &core::ImageLoader::decoded, this, &Preview::showImage);
    connect(image_, &core::ImageLoader::failed, this, [this](const QString& m) {
        addNote(tr("Could not decode: %1").arg(m));
    });
    // A closer look than the fitted frame holds: the file at its own
    // size, by a loader of its own so the two never cancel each other.
    // A reply for a file since left never comes (the loader drops it).
    connect(picture_, &ImageView::wantFull, this, [this](const QSize& size) {
        if (core::fullFrameAllowed(static_cast<quint32>(size.width()), static_cast<quint32>(size.height())))
            fullImage_->load(item_, static_cast<quint32>(size.width()), static_cast<quint32>(size.height()));
    });
    connect(fullImage_, &core::ImageLoader::decoded, this,
            [this](const core::ImageFrame& frame) { picture_->setFull(wrap(frame)); });
    connect(picture_, &ImageView::zoomChanged, this, [this] {
        if (picture_->zoom() == 0)
            fullImage_->cancel();
        noteZoom();
    });
    connect(thumbs_, &core::Thumbnailer::ready, this, [this](const QString& uri, const QString& path) {
        if (uri != thumbUri_)
            return;
        thumbUri_.clear();
        picture_->setImage(QImage(path));  // tumbler's own output from the cache
        stack_->setCurrentWidget(picture_);
    });
    connect(thumbs_, &core::Thumbnailer::failed, this, [this](const QString& uri) {
        if (uri == thumbUri_)
            thumbUri_.clear();
    });
    connect(reader_, &core::Reader::opened, this, [this](quint64 size) {
        textSize_ = size;
        reader_->read(0, kTextCap);
    });
    connect(reader_, &core::Reader::data, this, [this](quint64, const QByteArray& bytes) {
        reader_->close();
        if (bytes.contains('\0')) {
            // Not text whatever the type said: the details stay on their own.
            addNote(tr("Binary content"));
            return;
        }
        text_->setFont(textFont_);
        text_->setPlainText(QString::fromUtf8(bytes));
        stack_->setCurrentWidget(text_);
        // Colours for a text that is all here; a head cut at the cap
        // stays plain.
        if (static_cast<quint64>(bytes.size()) == textSize_) {
            textBytes_ = bytes;
            rehighlight();
        }
    });
    connect(lister_, &core::ArchiveLister::listed, this,
            [this](quint64 gen, const std::vector<core::ArchiveEntry>& entries, const core::ArchiveDropped& dropped) {
                if (gen == generation_)
                    showArchive(entries, dropped);
            });
    connect(lister_, &core::ArchiveLister::passwordNeeded, this, [this](quint64 gen) {
        if (gen == generation_)  // the preview never asks
            addNote(tr("Encrypted"));
    });
    connect(lister_, &core::ArchiveLister::failed, this, [this](quint64 gen, const QString& m) {
        if (gen == generation_)  // no bsdtar, or an archive it cannot read (damaged)
            addNote(m);
    });
    connect(sizer_, &core::DirSizer::result, this,
            [this](quint64 gen, const QByteArray&, const core::DirSize& s) {
                if (gen != generation_)
                    return;
                QString t = tr("%1 directly inside").arg(counted(static_cast<qint64>(s.direct), tr("item"), tr("items")));
                t += tr("\n%1 in %2 files and %3 folders%4")
                         .arg(jobfmt::bytes(s.bytes))
                         .arg(s.files)
                         .arg(s.dirs)
                         .arg(s.complete ? QString() : tr(" (still counting)"));
                addNote(t);
            });
    connect(pdf_, &PdfPages::pageReady, this, &Preview::showPicture);
    connect(pdf_, &PdfPages::note, this, &Preview::addNote);
    connect(video_, &VideoPlayer::frameReady, this, &Preview::showPicture);
    connect(video_, &VideoPlayer::note, this, &Preview::addNote);
    connect(audio_, &AudioPlay::note, this, &Preview::addNote);
}

void Preview::show(const core::Location& item)
{
    if (item == item_)
        return;
    clear();
    item_ = item;
    title_->setText(item.displayName());
    // The query cannot be called off, and a slow one (a network share,
    // a disk spinning up) may answer after the preview is gone.
    core::queryDetails(item, [self = QPointer<Preview>(this), gen = generation_](const core::Details& d) {
        if (self && gen == self->generation_)
            self->onDetails(d);
    });
}

void Preview::clear()
{
    ++generation_;
    item_ = core::Location();
    thumbUri_.clear();
    dimensions_.clear();
    image_->cancel();
    fullImage_->cancel();
    reader_->close();
    sizer_->cancelAll();
    lister_->cancel();
    pdf_->cancel();
    video_->cancel();
    audio_->cancel();
    picture_->clear();
    colours_->clear();
    textBytes_.clear();
    text_->clear();
    info_->clear();
    title_->clear();
    details_.clear();
    stack_->setCurrentWidget(empty_);
}

bool Preview::step(Step step)
{
    if (pdf_->active())
        pdf_->step(step);
    else if (video_->active())
        video_->step(step);
    else if (audio_->active())
        audio_->step(step);
    else
        return false;
    return true;
}

bool Preview::togglePlay()
{
    if (video_->active())
        video_->togglePlay();
    else if (audio_->active())
        audio_->togglePlay();
    else
        return false;
    return true;
}

bool Preview::toggleSound()
{
    video_->toggleSound();
    return video_->soundOn();
}

bool Preview::toggleZoom()
{
    return stack_->currentWidget() == picture_ && picture_->toggleZoom();
}

void Preview::rehighlight()
{
    colours_->highlight(textBytes_, item_.basename(), text_->palette().color(QPalette::Base).lightness() < 128);
}

void Preview::changeEvent(QEvent* event)
{
    QWidget::changeEvent(event);
    // Once the event has gone round: the text view gets its palette after us.
    if (event->type() == QEvent::PaletteChange && !textBytes_.isEmpty())
        QMetaObject::invokeMethod(this, &Preview::rehighlight, Qt::QueuedConnection);
}

void Preview::showPicture(const QImage& image)
{
    thumbUri_.clear();  // a page or frame beats the thumbnail, whenever that lands
    picture_->setImage(image);
    stack_->setCurrentWidget(picture_);
}

void Preview::onDetails(const core::Details& d)
{
    if (!d.ok) {
        info_->setText(tr("Not readable"));
        return;
    }
    details_ = detailsText(d);
    info_->setText(details_);
    if (!d.contentType.startsWith(QLatin1String("image/")))
        picture_->resetZoom();  // the zoom stays from image to image only
    if (d.isDir) {
        sizer_->request(item_.parent(), item_.basename(), generation_, true);
        return;
    }
    if (core::isArchiveName(item_.basename()) && !item_.path().isEmpty()) {
        // The same bsdtar run the archive tab pays for; nothing decoded here.
        packedBytes_ = d.size;
        lister_->start(item_, generation_);
        return;
    }
    if (d.contentType.startsWith(QLatin1String("image/"))) {
        const QSize box = stack_->size() * devicePixelRatioF();
        image_->load(item_, static_cast<quint32>(box.width()), static_cast<quint32>(box.height()));
        return;
    }
    if (core::isTextType(d.contentType)) {
        reader_->open(item_);
        return;
    }
    if (isPdfType(d.contentType) && !item_.path().isEmpty()) {
        // The thumbnail first, as it is usually cached; the first page at
        // slot size replaces it when pdftoppm is there.
        showThumbnail(d);
        pdf_->start(item_);
        return;
    }
    if (isVideoType(d.contentType) && !item_.path().isEmpty()) {
        showThumbnail(d);
        video_->start(item_);
        return;
    }
    if (isAudioType(d.contentType) && !item_.path().isEmpty()) {
        // The cover art, where tumbler finds one, and what the file is
        // as sound. It plays on the key, never by itself.
        showThumbnail(d);
        audio_->start(item_);
        return;
    }
    showThumbnail(d);
}

void Preview::showThumbnail(const core::Details& d)
{
    const QString& contentType = d.contentType;
    // Video, PDF, documents, fonts, audio with cover art: whatever tumbler
    // has a thumbnailer for, at its largest size.
    if (!thumbs_->supports(contentType))
        return;
    const QString uri = item_.uri();
    // A link's own time is not its target's, which is what the picture is of.
    const QString path = thumbs_->request(uri, contentType, core::Thumbnailer::Flavor::XXLarge, d.symlink ? 0 : d.modified);
    if (!path.isEmpty()) {
        picture_->setImage(QImage(path));
        stack_->setCurrentWidget(picture_);
    } else {
        thumbUri_ = uri;
    }
}

void Preview::addNote(const QString& text)
{
    info_->setText(details_ + QLatin1Char('\n') + text);
}

QImage Preview::wrap(const core::ImageFrame& frame)
{
    // The QImage wraps a copy of the bytes it owns through the cleanup.
    auto* bytes = new QByteArray(frame.bgra);
    return QImage(reinterpret_cast<const uchar*>(bytes->constData()), static_cast<int>(frame.width),
                  static_cast<int>(frame.height), static_cast<qsizetype>(frame.stride),
                  QImage::Format_ARGB32_Premultiplied, [](void* p) { delete static_cast<QByteArray*>(p); }, bytes);
}

void Preview::showImage(const core::ImageFrame& frame)
{
    dimensions_ = tr("Dimensions: %1 × %2").arg(frame.sourceWidth).arg(frame.sourceHeight);
    picture_->setFrame(wrap(frame), QSize(static_cast<int>(frame.sourceWidth), static_cast<int>(frame.sourceHeight)));
    noteZoom();
    stack_->setCurrentWidget(picture_);
}

void Preview::noteZoom()
{
    // The zoom is told on the details, nothing is drawn over the picture.
    if (dimensions_.isEmpty())
        return;
    addNote(picture_->zoom() == 0 ? dimensions_
                                  : tr("%1, shown at %2%").arg(dimensions_).arg(qRound(picture_->zoom() * 100)));
}

void Preview::showArchive(const std::vector<core::ArchiveEntry>& entries, const core::ArchiveDropped& dropped)
{
    addNote(archivetext::summary(core::summarizeArchive(entries), dropped, packedBytes_));
    // The first screen of the tree, no more: the archive tab shows the rest.
    const QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    const int fit = std::max(12, text_->viewport()->height() / QFontMetrics(mono).lineSpacing());
    text_->setFont(mono);
    text_->setPlainText(archivetext::tree(entries, fit));
    stack_->setCurrentWidget(text_);
}

QString Preview::detailsText(const core::Details& d) const
{
    QStringList lines;
    lines << (d.typeDescription.isEmpty() ? d.contentType : QStringLiteral("%1 (%2)").arg(d.typeDescription, d.contentType));
    if (d.symlink)
        lines << tr("Link to %1").arg(d.symlinkTarget);
    if (!d.isDir)
        lines << tr("Size: %1 (%2 bytes)").arg(jobfmt::bytes(d.size)).arg(d.size);
    lines << tr("Modified: %1").arg(when(d.modified));
    if (d.accessed > 0)
        lines << tr("Accessed: %1").arg(when(d.accessed));
    if (d.changed > 0)
        lines << tr("Changed: %1").arg(when(d.changed));
    if (const QString p = permissions(d.mode); !p.isEmpty())
        lines << tr("Permissions: %1").arg(p);
    if (!d.owner.isEmpty())
        lines << tr("Owner: %1:%2").arg(d.owner, d.group);
    return lines.join(QLatin1Char('\n'));
}
