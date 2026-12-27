/*
 * anim.cpp - class for handling animations
 * Copyright (C) 2003-2006  Michail Pishchagin
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 *
 */

#include "anim.h"

#include "iconset.h"

#include "qiteanimation.h"

#include <QCoreApplication>
#include <QBuffer>
#include <QImage>
#include <QImageReader>
#include <QObject>
#include <QThread>
#include <QPointer>
#include <map>
#include <memory>

/**
 * \class Anim
 * \brief Class for handling animations
 *
 * Keep the encoded source and the first frame between plays. During
 * playback decode sequentially (including composited GIF frames) and
 * discard old frames. Only explicit indexed requests pin extra frames.
 */

static QThread *animMainThread = nullptr;

//! \if _hide_doc_
class Anim::Private : public QObject, public QSharedData {
    Q_OBJECT
public:
    QPointer<ITEAnimationScheduler> scheduler;
    ITEAnimationScheduler::Subscription subscription = 0;
    bool paused;
    static constexpr int speed = 120;

    int looping, loop;

    class Frame {
    public:
        Impix impix;
        int   period = 100;
    };

    // QImageReader must keep its device across frames for delta images.
    struct Decoder {
        QBuffer buffer;
        QImageReader reader;
        int next = 0;
        QImage sheet;

        explicit Decoder(const QByteArray &data) : reader(&buffer)
        {
            buffer.setData(data);
            buffer.open(QIODevice::ReadOnly);
        }

        bool read(int index, int tile, Frame &out)
        {
            if (tile) {
                if (sheet.isNull())
                    sheet = reader.read();
                if (sheet.isNull())
                    return false;
                out.impix = sheet.copy(index * tile, 0, tile, tile);
                out.period = 120;
                return true;
            }
            QImage image;
            while (next <= index) {
                image = reader.read();
                if (image.isNull())
                    return false;
                ++next;
            }
            if (image.isNull())
                return false;
            out.impix = image;
            out.period = reader.nextImageDelay();
            return true;
        }
    };

    QByteArray source;
    int count = 0;
    int offset = 0;
    int tile = 0;
    int frame = 0;
    Frame first;
    Frame current;
    std::unique_ptr<Decoder> decoder;
    // frame(n) returns a reference. Keep explicitly requested frames stable
    // even when another index is requested or playback advances.
    mutable std::map<int, Frame> indexed;

    Private() : paused(true), looping(0), loop(0)
    {
        if (animMainThread && animMainThread != QThread::currentThread())
            moveToThread(animMainThread);
    }

    Private(const Private &from) : Private()
    {
        looping = from.looping;
        loop = from.loop;
        source = from.source;
        count = from.count;
        offset = from.offset;
        tile = from.tile;
        frame = from.frame;
        first = from.first;
        current = from.current;
        if (!from.paused)
            unpause();
    }

    explicit Private(const QByteArray &data) : Private()
    {
        Decoder input(data);
        if (!input.reader.canRead())
            return;
        const bool animated = input.reader.supportsAnimation();
        const int reported = input.reader.imageCount();
        if (!input.read(0, 0, first))
            return;
        looping = input.reader.loopCount();
        count = reported;
        if (count <= 0) {
            // Some sequential image plugins cannot report their frame count.
            // Count without keeping a history, preserving numFrames().
            count = 1;
            while (input.reader.canRead() && !input.reader.read().isNull())
                ++count;
        }
        if (!animated && count == 1) {
            const auto &image = first.impix.image();
            const int h = image.height();
            if (h > 0 && image.width() > h && image.width() % h == 0) {
                tile = h;
                count = image.width() / h;
                first.impix = image.copy(0, 0, h, h);
                first.period = 120;
                looping = 0;
            }
        }
        if (count > 1)
            source = data;
    }

    const Frame &displayed() const { return frame == 0 ? first : current; }

    const Impix &at(int index) const
    {
        if (!index)
            return first.impix;
        const auto it = indexed.find(index);
        if (it != indexed.end())
            return it->second.impix;
        Frame result;
        if (index == frame)
            result = current;
        else if (index > 0 && index < count)
            Decoder(source).read(offset + index, tile, result);
        return indexed.emplace(index, result).first->second.impix;
    }

    void stripFirst()
    {
        Frame next;
        if (count < 2 || !Decoder(source).read(offset + 1, tile, next))
            return;
        ++offset;
        --count;
        first = next;
        indexed.clear();
        restart();
    }

    void pause()
    {
        paused = true;
        if (scheduler && subscription)
            scheduler->unsubscribe(subscription);
        subscription = 0;
        decoder.reset();
    }

    int frameDelay() const
    {
        return int(qMax<qint64>(0, qint64(displayed().period) * 100 / speed));
    }

    void unpause()
    {
        if (count < 2 || subscription || !QCoreApplication::instance() || QCoreApplication::closingDown())
            return;
        // Packs may be decoded on workers. Playback belongs to the GUI thread.
        if (QThread::currentThread() != QCoreApplication::instance()->thread()) {
            if (thread() == QCoreApplication::instance()->thread())
                QMetaObject::invokeMethod(this, [this] { unpause(); }, Qt::QueuedConnection);
            return;
        }
        scheduler = &ITEAnimationScheduler::instance();
        subscription = scheduler->subscribeFrames(this, frameDelay(), [this] { return refresh(); });
        paused = !subscription;
    }

    void restart()
    {
        frame = 0;
        current = {};
        decoder.reset();
        loop = 0;
        if (!paused) {
            pause();
            unpause();
        }
    }

    int numFrames() const { return count; }

signals:
    void areaChanged();

private:
    int refresh()
    {
        if (frame + 1 == count) {
            frame = 0;
            current = {};
            if (!tile)
                decoder.reset();
            if (looping > 0 && ++loop >= looping) {
                pause();
                loop = 0;
            }
        } else {
            if (!decoder)
                decoder = std::make_unique<Decoder>(source);
            if (decoder->read(offset + frame + 1, tile, current)) {
                ++frame;
            } else {
                // A truncated stream can report more frames than it contains.
                pause();
                restart();
            }
        }

        // A receiver may stop, restart or destroy this animation synchronously.
        const int delay = paused ? -1 : frameDelay();
        emit areaChanged();
        return delay;
    }
};
//! \endif

/**
 * Creates an empty animation.
 */
Anim::Anim() { d = new Private(); }

/**
 * Creates animation from QByteArray \a data.
 */
Anim::Anim(const QByteArray &data) { d = new Private(data); }

/**
 * Creates shared copy of Anim \a anim.
 */
Anim::Anim(const Anim &anim) { d = anim.d; }

/**
 * Deletes animation.
 */
Anim::~Anim() { }

/**
 * Returns QPixmap of current frame.
 */
const QPixmap &Anim::framePixmap() const { return d->displayed().impix.pixmap(); }

/**
 * Returns QImage of current frame.
 */
const QImage &Anim::frameImage() const { return d->displayed().impix.image(); }

/**
 * Returns Impix of current frame.
 */
const Impix &Anim::frameImpix() const { return d->displayed().impix; }

/**
 * Returns total number of frames in animation.
 */
int Anim::numFrames() const { return d->numFrames(); }

/**
 * Returns the number of current animation frame.
 */
int Anim::frameNumber() const { return d->frame; }

/**
 * Returns Impix of animation frame number \a n.
 */
const Impix &Anim::frame(int n) const { return d->at(n); }

/**
 * Returns \c true if numFrames() == 0 and \c false otherwise.
 */
bool Anim::isNull() const { return !numFrames(); }

/**
 * Returns \c true when animation is paused.
 */
bool Anim::paused() const { return d->paused; }

/**
 * Continues the animation playback.
 */
void Anim::unpause()
{
    if (!isNull() && paused())
        d->unpause();
}

/**
 * Pauses the animation.
 */
void Anim::pause()
{
    if (!isNull() && !paused())
        d->pause();
}

/**
 * Starts animation from the very beginning.
 */
void Anim::restart()
{
    if (!isNull())
        d->restart();
}

/**
 * Connects internal signal with specified slot \a member of object \a receiver, which
 * is emitted when animation changes its frame.
 *
 * \code
 * class MyObject : public QObject {
 *    Q_OBJECT
 *    // ...
 *    Anim *anim;
 *    void initAnim() {
 *       anim = new Anim( QByteArray(someData()) );
 *       anim->connectUpdate( this, SLOT(animUpdated()) );
 *    }
 * public slots:
 *    void animUpdated();
 *    // ...
 * }
 * \endcode
 *
 * \sa disconnectUpdate()
 */
void Anim::connectUpdate(QObject *receiver, const char *member)
{
    QObject::connect(d, SIGNAL(areaChanged()), receiver, member);
}

/**
 * Disconnects slot \a member, which was prevously connected with connectUpdate().
 * \sa connectUpdate()
 */
void Anim::disconnectUpdate(QObject *receiver, const char *member)
{
    QObject::disconnect(d, SIGNAL(areaChanged()), receiver, member);
}

Anim &Anim::operator=(const Anim &from)
{
    d = from.d;

    return *this;
}

Anim Anim::copy() const
{
    Anim anim(*this);
    anim.d = new Private(*this->d.data());

    return anim;
}

void Anim::detach() { d.detach(); }

/**
 * Strips the first animation frame, if there is more than one frame.
 */
void Anim::stripFirstFrame()
{
    if (numFrames() > 1)
        d->stripFirst();
}

/**
 * Sets the main thread that will be used to create objects. Useful if you want
 * to create Anim in non-main thread.
 */
void Anim::setMainThread(QThread *thread) { animMainThread = thread; }

/**
 * Get the Anim's main thread.
 */
QThread *Anim::mainThread() { return animMainThread; }

#include "anim.moc"
