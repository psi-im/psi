#pragma once
#include <QPixmap>
#include <QString>

// Asset boundary only: the tests compile the real PsiRichText parser,
// QTextObjectInterface and painter, without application iconset discovery.
class PsiIcon : public QObject {
    Q_OBJECT
public:
    bool isAnimated() const { return false; }
    void activated(bool) { }
    void stop() { }
    const PsiIcon &frameImpix() const { return *this; }
    QPixmap pixmap() const { return {}; }
    QSize size() const { return QSize(16, 16); }
    bool  isScalable() const { return true; }
    bool  isVector() const { return true; }
signals:
    void pixmapChanged();
};
class IconsetFactory {
public:
    static const PsiIcon *iconPtr(const QString &name)
    {
        static PsiIcon smile;
        return name == QLatin1String("test/smile") ? &smile : nullptr;
    }
    static QPixmap iconPixmap(const QString &name, int pixels)
    {
        return iconPixmap(name, QSize(pixels, pixels));
    }
    static QPixmap iconPixmap(const QString &, const QSize &size)
    {
        QPixmap pixmap(size);
        pixmap.fill(QColor(245, 10, 220));
        return pixmap;
    }
};

