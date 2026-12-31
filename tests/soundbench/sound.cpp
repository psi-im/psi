// SPDX-License-Identifier: GPL-2.0-or-later
#include <QAudioOutput>
#include <QAudioSink>
#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QDebug>
#include <QMediaDevices>
#include <QMediaPlayer>
#include <QSoundEffect>
#include <QTimer>
#include <QUrl>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>

class Feed : public QIODevice {
    std::mutex lock;
    QByteArray pcm;
    int pos = 0;
public:
    Feed() { open(ReadOnly | Unbuffered); }
    bool isSequential() const override { return true; }
    qint64 bytesAvailable() const override { return 65536 + QIODevice::bytesAvailable(); }
    void trigger(const QByteArray &sample) {
        std::lock_guard guard(lock);
        pcm = sample;
        pos = 0;
    }
    qint64 readData(char *dst, qint64 len) override {
        std::lock_guard guard(lock);
        const auto n = std::min<qint64>(pcm.size() - pos, len);
        if (n) memcpy(dst, pcm.constData() + pos, n);
        memset(dst+n, 0, len-n);
        pos += n;
        return len;
    }
    qint64 writeData(const char *, qint64) override { return -1; }
};

int main(int argc, char **argv) {
    QCoreApplication app(argc,argv);
    const QByteArray mode(argv[1]);
    const bool timing = QByteArray(argv[2]) == "timing";
    QUrl urls[2];
    QByteArray samples[2];
    for (int i=0;i<2;++i) {
        const auto path = QStringLiteral("chat%1").arg(i+1);
        urls[i] = QUrl::fromLocalFile(QFileInfo(path+".wav").absoluteFilePath());
        QFile f(path+".raw");
        if (!f.open(QIODevice::ReadOnly)) return 2;
        samples[i] = f.readAll();
    }
    const auto device = QMediaDevices::defaultAudioOutput();
    qInfo() << qVersion() << device.id() << mode;
    if (device.isNull()) return 3;
    std::unique_ptr<QSoundEffect> effects[2];
    std::unique_ptr<QAudioOutput> output;
    std::unique_ptr<QMediaPlayer> player;
    Feed feed;
    std::unique_ptr<QAudioSink> sink;
    const int sequence[]={0,0,0,0,0,1,0,1,0,1};
    int index=0;
    QTimer timer;
    timer.setTimerType(Qt::PreciseTimer);
    timer.setSingleShot(true);
    QObject::connect(&timer,&QTimer::timeout,[&]{
        if(index == (timing ? 10 : 5)) { app.quit(); return; }
        const int i=sequence[index];
        auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
        printf("%lld %d %d\n",(long long)ns,index,i); fflush(stdout);
        if(mode=="effect") {
            auto &fx=effects[i];
            if (!fx) {
                fx=std::make_unique<QSoundEffect>(device);
                fx->setSource(urls[i]);
            }
            fx->play();
        } else if (mode=="player") {
            if (!player) {
                output=std::make_unique<QAudioOutput>(device);
                player=std::make_unique<QMediaPlayer>();
                player->setAudioOutput(output.get());
                QObject::connect(player.get(),&QMediaPlayer::errorOccurred,[](auto,auto text){qWarning()<<text;});
            }
            player->setSource(urls[i]);
            player->play();
        } else {
            feed.trigger(samples[i]);
            if (!sink) {
                QAudioFormat fmt;
                fmt.setSampleRate(44100);fmt.setChannelCount(1);fmt.setSampleFormat(QAudioFormat::Int16);
                sink=std::make_unique<QAudioSink>(device,fmt);
                sink->setBufferSize(fmt.bytesForDuration(40000));
                sink->start(&feed);
                qInfo()<<"sink bytes"<<sink->bufferSize()<<"error"<<sink->error();
            }
        }
        ++index;
        timer.start(index==4 ? 8500 : 1600);
    });
    timer.start(350);
    return app.exec();
}
