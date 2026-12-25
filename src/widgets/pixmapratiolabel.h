#ifndef PIXMAPRATIOLABEL_H
#define PIXMAPRATIOLABEL_H

#include <QLabel>
#include <QPixmap>
#include <QSize>

class PixmapRatioLabel : public QLabel {
    Q_OBJECT

    Q_PROPERTY(Policy resizePolicy READ resizePolicy WRITE setResizePolicy)

public:
    enum class Policy : char { FitVertical, FitHorizontal, FitBoth };
    Q_ENUM(Policy)

    explicit PixmapRatioLabel(QWidget *parent = nullptr);
    void   setPixmap(const QPixmap &pix);
    void   setMaxPixmapSize(const QSize &size);
    void   setResizePolicy(Policy policy);
    Policy resizePolicy() const;

    inline QSize scaledSize() const { return _scaledPix.size(); }

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    void updateScaledPixmap();

    QPixmap _origPix;
    QPixmap _scaledPix;
    QSize   _maxPixSize;
    Policy  _policy = Policy::FitBoth;
};

#endif // PIXMAPRATIOLABEL_H
