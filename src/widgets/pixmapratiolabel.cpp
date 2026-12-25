#include "pixmapratiolabel.h"

#include <QPaintEvent>
#include <QPainter>
#include <QResizeEvent>

PixmapRatioLabel::PixmapRatioLabel(QWidget *parent) : QLabel(parent) { }

void PixmapRatioLabel::setPixmap(const QPixmap &pix)
{
    _origPix   = pix;
    _scaledPix = QPixmap();
    updateScaledPixmap();
    updateGeometry();
    update();
}

void PixmapRatioLabel::setMaxPixmapSize(const QSize &size)
{
    if (_maxPixSize == size) {
        return;
    }
    _maxPixSize = size;
    updateScaledPixmap();
    updateGeometry();
    update();
}

void PixmapRatioLabel::setResizePolicy(PixmapRatioLabel::Policy policy)
{
    if (_policy == policy) {
        return;
    }
    _policy = policy;
    updateScaledPixmap();
    updateGeometry();
    update();
}

PixmapRatioLabel::Policy PixmapRatioLabel::resizePolicy() const { return _policy; }

void PixmapRatioLabel::resizeEvent(QResizeEvent *event)
{
    QLabel::resizeEvent(event);
    updateScaledPixmap();
}

void PixmapRatioLabel::updateScaledPixmap()
{
    if (_origPix.isNull()) {
        _scaledPix = QPixmap();
        return;
    }

    const QSize contentsSize = contentsRect().size();
    QSize       ms           = _maxPixSize.isEmpty() ? _origPix.size() : _maxPixSize;
    if (_policy == Policy::FitBoth) {
        ms = ms.boundedTo(contentsSize);
    } else if (_policy == Policy::FitVertical) {
        ms.setHeight(qMin(ms.height(), contentsSize.height()));
    } else if (_policy == Policy::FitHorizontal) {
        ms.setWidth(qMin(ms.width(), contentsSize.width()));
    }

    if (ms.width() <= 0 || ms.height() <= 0) {
        _scaledPix = QPixmap();
        return;
    }

    const QSize newPixSize = _origPix.size().scaled(ms, Qt::KeepAspectRatio);
    if (_scaledPix.size() != newPixSize) {
        _scaledPix = _origPix.scaled(newPixSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }

    // setMinWidth/Height invalidates layout. so all the widgets are resized
    if (_policy == Policy::FitVertical) {
        setMinimumWidth(newPixSize.width() + qMax(0, width() - contentsSize.width()));
    } else if (_policy == Policy::FitHorizontal) {
        setMinimumHeight(newPixSize.height() + qMax(0, height() - contentsSize.height()));
    }
}

void PixmapRatioLabel::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);

    if (_scaledPix.isNull()) {
        return;
    }

    QPainter p(this);
    QRect    pixRect(QPoint(0, 0), _scaledPix.size());
    pixRect.moveCenter(contentsRect().center());
    p.drawPixmap(pixRect.topLeft(), _scaledPix);
}
