// The preview's picture: an image scaled to fit, centred. A decoded
// image file can also be looked at closely: Ctrl+0 switches between fit
// and 100%, the wheel zooms around the pointer between fit and 400%, a
// drag pans. The keyboard has no pan; focus stays in the list.
//
// The frame the preview decodes is about the size of the slot (rule
// 16), so past its resolution the view asks for the file at its own
// size (wantFull) and shows the fitted frame scaled up until that
// arrives. The zoom level stays for the images that follow, at the
// same place in the picture (the same pixel when the sizes match, so a
// burst is compared on one detail a key at a time), until the key or
// the wheel goes back to fit, or something that is not an image comes.
#pragma once

#include <QImage>
#include <QPixmap>
#include <QWidget>

class ImageView : public QWidget {
    Q_OBJECT
public:
    static constexpr qreal kMaxZoom = 4.0;

    explicit ImageView(QWidget* parent = nullptr);

    // A picture that only fits: a thumbnail, a page, a video frame.
    void setImage(const QImage& image);
    // A decoded image file: the frame, and the size the file holds.
    void setFrame(const QImage& image, const QSize& sourceSize);
    // The file at its own size, asked for by wantFull.
    void setFull(const QImage& image);
    // The next item is coming: the pixels go, the zoom waits to see
    // whether it is an image.
    void clear();
    // Back to fit, and nothing carried over.
    void resetZoom();

    // False when what is shown is not a decoded image file.
    bool toggleZoom();
    bool zoomable() const { return !source_.isEmpty() && !image_.isNull(); }
    // Device pixels per image pixel: 1 is 100%. 0 while fitting.
    qreal zoom() const { return zoom_; }
    // The same while zoomed, else the scale the fit comes to.
    qreal scale() const;
    QPointF centre() const { return centre_; }
    // The file's own pixels are in hand, by the frame or by wantFull's answer.
    bool hasFull() const { return !full_.isNull() || (zoomable() && image_.size() == source_); }

Q_SIGNALS:
    void zoomChanged();
    // The zoom is past what the fitted frame holds.
    void wantFull(const QSize& sourceSize);

protected:
    void paintEvent(QPaintEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;

private:
    QSizeF box() const;  // the widget in device pixels
    qreal fitScale() const;
    // The image point under a widget position, and the zoom set so
    // that the point stays under it.
    QPointF pointAt(const QPointF& pos) const;
    void zoomTo(qreal zoom, const QPointF& anchor);
    void clampCentre();
    void changed();

    QImage image_;   // fitted to about the slot
    QImage full_;    // at the file's size, only while zoomed past image_
    QSize source_;   // what the file holds; empty for a plain picture
    QPixmap scaled_;  // image_ at the fit, remade when the size changes
    QSize scaledFor_;
    qreal zoom_ = 0;
    QPointF centre_;  // in image pixels, the point at the middle of the view
    bool asked_ = false;  // wantFull went out for this image
    // The zoom the user chose, kept for the images that follow, and
    // where the view was as a fraction of the picture. 0: fit.
    qreal wanted_ = 0;
    QPointF wantedAt_{0.5, 0.5};
    QPointF dragFrom_;
    bool dragging_ = false;
};
