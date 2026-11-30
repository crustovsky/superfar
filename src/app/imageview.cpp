#include "imageview.h"

#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

namespace {
constexpr qreal kWheelStep = 1.25;  // per notch
}

ImageView::ImageView(QWidget* parent)
    : QWidget(parent)
{
}

void ImageView::setImage(const QImage& image)
{
    image_ = image;
    full_ = QImage();
    source_ = QSize();
    scaled_ = QPixmap();
    asked_ = false;
    wanted_ = 0;
    if (zoom_ != 0) {
        zoom_ = 0;
        changed();
    }
    update();
}

void ImageView::setFrame(const QImage& image, const QSize& sourceSize)
{
    image_ = image;
    full_ = QImage();
    source_ = sourceSize;
    scaled_ = QPixmap();
    asked_ = false;
    const qreal before = zoom_;
    zoom_ = 0;
    // The level chosen for the image before, unless this one is so
    // large that the level is below its fit: then it fits, and the
    // level waits for the next.
    if (const qreal fit = fitScale(); wanted_ > 0 && !(fit < 1 && wanted_ <= fit)) {
        zoom_ = wanted_;
        centre_ = QPointF(wantedAt_.x() * sourceSize.width(), wantedAt_.y() * sourceSize.height());
        clampCentre();
    }
    if (zoom_ != before || zoom_ != 0)
        changed();
    update();
}

void ImageView::setFull(const QImage& image)
{
    if (image.size() != source_)
        return;  // of a file since left, or not what was asked for
    if (zoom_ == 0)
        return;  // back at fit meanwhile: the bytes are not kept
    full_ = image;
    update();
}

void ImageView::clear()
{
    if (zoom_ != 0 && !source_.isEmpty()) {
        wanted_ = zoom_;
        wantedAt_ = QPointF(centre_.x() / source_.width(), centre_.y() / source_.height());
    }
    image_ = QImage();
    full_ = QImage();
    source_ = QSize();
    scaled_ = QPixmap();
    asked_ = false;
    zoom_ = 0;
    dragging_ = false;
    unsetCursor();
    update();
}

void ImageView::resetZoom()
{
    wanted_ = 0;
    if (zoom_ == 0)
        return;
    zoom_ = 0;
    full_ = QImage();
    asked_ = false;
    changed();
    update();
}

bool ImageView::toggleZoom()
{
    if (!zoomable())
        return false;
    if (zoom_ != 0) {
        resetZoom();
        return true;
    }
    // The pointer's spot when it is over the picture, else the middle.
    const QPointF pointer = mapFromGlobal(QCursor::pos());
    zoomTo(1.0, underMouse() && rect().contains(pointer.toPoint()) ? pointer : QPointF(rect().center()));
    return true;
}

QSizeF ImageView::box() const
{
    return QSizeF(size()) * devicePixelRatioF();
}

qreal ImageView::fitScale() const
{
    if (source_.isEmpty())
        return 1;
    const QSizeF b = box();
    return std::min({b.width() / source_.width(), b.height() / source_.height(), 1.0});
}

qreal ImageView::scale() const
{
    return zoom_ != 0 ? zoom_ : fitScale();
}

QPointF ImageView::pointAt(const QPointF& pos) const
{
    const QSizeF b = box();
    const QPointF middle = zoom_ != 0 ? centre_ : QPointF(source_.width() / 2.0, source_.height() / 2.0);
    const QPointF off = pos * devicePixelRatioF() - QPointF(b.width() / 2, b.height() / 2);
    return middle + off / scale();
}

void ImageView::zoomTo(qreal zoom, const QPointF& anchor)
{
    if (!zoomable())
        return;
    const qreal fit = fitScale();
    const QPointF under = pointAt(anchor);
    if (zoom <= fit && fit < 1) {
        resetZoom();  // zoomed out as far as it goes: that is the fit
        return;
    }
    zoom = std::clamp(zoom, std::min(fit, 1.0), kMaxZoom);
    const QSizeF b = box();
    const QPointF off = anchor * devicePixelRatioF() - QPointF(b.width() / 2, b.height() / 2);
    zoom_ = zoom;
    centre_ = under - off / zoom;
    clampCentre();
    changed();
    update();
}

void ImageView::clampCentre()
{
    // The picture never leaves the view: a side that fits is centred,
    // one that does not stops at its edge.
    const QSizeF b = box();
    const qreal halfW = b.width() / (2 * zoom_), halfH = b.height() / (2 * zoom_);
    centre_.setX(2 * halfW >= source_.width() ? source_.width() / 2.0
                                               : std::clamp(centre_.x(), halfW, source_.width() - halfW));
    centre_.setY(2 * halfH >= source_.height() ? source_.height() / 2.0
                                                : std::clamp(centre_.y(), halfH, source_.height() - halfH));
}

void ImageView::changed()
{
    if (zoom_ != 0)
        setCursor(dragging_ ? Qt::ClosedHandCursor : Qt::OpenHandCursor);
    else
        unsetCursor();
    // Past what the fitted frame holds, the file's own pixels are wanted.
    if (zoom_ != 0 && !asked_ && full_.isNull() && !image_.isNull()
        && zoom_ * source_.width() > image_.width() + 0.5) {
        asked_ = true;
        Q_EMIT wantFull(source_);
    }
    Q_EMIT zoomChanged();
}

void ImageView::paintEvent(QPaintEvent*)
{
    if (image_.isNull())
        return;
    const qreal dpr = devicePixelRatioF();
    QPainter p(this);
    if (zoom_ == 0) {
        const QSize fit = size() * dpr;
        if (scaled_.isNull() || scaledFor_ != fit) {
            QImage shown = image_.width() > fit.width() || image_.height() > fit.height()
                ? image_.scaled(fit, Qt::KeepAspectRatio, Qt::SmoothTransformation)
                : image_;
            shown.setDevicePixelRatio(dpr);
            scaled_ = QPixmap::fromImage(shown);
            scaledFor_ = fit;
        }
        const QSizeF logical = scaled_.deviceIndependentSize();
        p.drawPixmap(QPointF((width() - logical.width()) / 2, (height() - logical.height()) / 2), scaled_);
        return;
    }
    clampCentre();  // the view may have been resized
    const QSizeF b = box();
    const QSizeF part(std::min<qreal>(source_.width(), b.width() / zoom_),
                      std::min<qreal>(source_.height(), b.height() / zoom_));
    const QRectF from(centre_.x() - part.width() / 2, centre_.y() - part.height() / 2, part.width(), part.height());
    const QSizeF onScreen = part * zoom_ / dpr;
    const QRectF to((width() - onScreen.width()) / 2, (height() - onScreen.height()) / 2, onScreen.width(),
                    onScreen.height());
    // The file's own pixels when they are here and the zoom needs them;
    // at 100% and above they are shown as they are, not smoothed.
    const bool own = !full_.isNull() && zoom_ * source_.width() > image_.width() + 0.5;
    const QImage& pixels = own ? full_ : image_;
    const qreal kx = qreal(pixels.width()) / source_.width(), ky = qreal(pixels.height()) / source_.height();
    p.setRenderHint(QPainter::SmoothPixmapTransform, !(own && zoom_ >= 1));
    p.drawImage(to, pixels, QRectF(from.x() * kx, from.y() * ky, from.width() * kx, from.height() * ky));
}

void ImageView::wheelEvent(QWheelEvent* event)
{
    if (!zoomable() || event->angleDelta().y() == 0) {
        event->ignore();
        return;
    }
    const qreal notches = event->angleDelta().y() / 120.0;
    zoomTo(scale() * std::pow(kWheelStep, notches), event->position());
    event->accept();
}

void ImageView::mousePressEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton || zoom_ == 0) {
        QWidget::mousePressEvent(event);
        return;
    }
    dragging_ = true;
    dragFrom_ = event->position();
    setCursor(Qt::ClosedHandCursor);
}

void ImageView::mouseMoveEvent(QMouseEvent* event)
{
    if (!dragging_ || zoom_ == 0) {
        QWidget::mouseMoveEvent(event);
        return;
    }
    centre_ -= (event->position() - dragFrom_) * devicePixelRatioF() / zoom_;
    dragFrom_ = event->position();
    clampCentre();
    update();
}

void ImageView::mouseReleaseEvent(QMouseEvent* event)
{
    if (!dragging_) {
        QWidget::mouseReleaseEvent(event);
        return;
    }
    dragging_ = false;
    if (zoom_ != 0)
        setCursor(Qt::OpenHandCursor);
}
