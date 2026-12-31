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


int main(int argc, char **argv) {
    QCoreApplication app(argc,argv);
    const QByteArray mode(argv[1]);
    const bool preroll = mode == "preroll";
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
    QByteArray remaining;
    QIODevice *stream=nullptr;
    QTimer writer;
    writer.setTimerType(Qt::PreciseTimer);
    std::unique_ptr<QAudioSink> sink;
    auto pump = [&] {
        const int n = std::min<int>(sink->bytesFree(),3528) & ~1;
        if (n<=0) return;
        QByteArray buf(n,0);
        const auto used=std::min<int>(n,remaining.size());
        if (used) memcpy(buf.data(),remaining.constData(),used);
        auto written=stream->write(buf);
        if (written>0 && used) remaining.remove(0,std::min<int>(written,used));
    };
    QObject::connect(&writer,&QTimer::timeout,pump);
    constexpr int count = 8;
    int index=0;
    QTimer timer;
    timer.setTimerType(Qt::PreciseTimer);
    timer.setSingleShot(true);
    QObject::connect(&timer,&QTimer::timeout,[&]{
        if(index == count) { app.quit(); return; }
        const int i=0;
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
                if (!player->isAvailable()) qFatal("Missing multimedia backend");
                player->setAudioOutput(output.get());
                QObject::connect(player.get(),&QMediaPlayer::errorOccurred,[](auto,auto text){qWarning()<<text;});
            }
            player->setSource(urls[i]);
            player->play();
        } else {
            remaining=samples[i];
            if (preroll && !sink)
                remaining.prepend(QByteArray(44100 * 2 * 3 / 10, 0));
            if (!sink) {
                QAudioFormat fmt;
                fmt.setSampleRate(44100);fmt.setChannelCount(1);fmt.setSampleFormat(QAudioFormat::Int16);
                sink=std::make_unique<QAudioSink>(device,fmt);
                sink->setBufferSize(fmt.bytesForDuration(40000));
                stream=sink->start();
                if (!stream) qFatal("Cannot open sink");
                pump();
                writer.start(5);
                qInfo()<<"sink bytes"<<sink->bufferSize()<<"error"<<sink->error();
            }
        }
        if (preroll) {
            // Drain the clip and keep the stream active for a nearby repeat.
            QTimer::singleShot(2200, &app, [&, generation = index+1] {
                if (generation != index) return;
                writer.stop();
                sink->reset();
                sink.reset();
                stream=nullptr;
            });
        }
        ++index;
        timer.start(index % 2 || index == count ? 1600 : 8500);
    });
    timer.start(600);
    return app.exec();
}
