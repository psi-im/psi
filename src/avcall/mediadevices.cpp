// SPDX-License-Identifier: GPL-2.0-or-later
#include "mediadevices.h"
#include "mediadevicewatcher.h"
#include "psioptions.h"
#include "qiteaudiodevices.h"

#include <QMediaPlayer>
#include <QSoundEffect>
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#include <QAudioDevice>
#include <QAudioInput>
#include <QAudioOutput>
#include <QCameraDevice>
#include <QMediaDevices>
#else
#include <QAudioDeviceInfo>
#include <QAudioOutputSelectorControl>
#include <QAudioRecorder>
#include <QCameraInfo>
#include <QMediaService>
#endif

namespace MediaDevices {
static QString key(Role role)
{
    return role == Microphone ? QStringLiteral("audio-input")
        : role == Speakers    ? QStringLiteral("audio-output")
                              : QStringLiteral("video-input");
}

static QString qtKey(Role role) { return QStringLiteral("options.media.devices.qt-") + key(role); }
// Keep using the existing plugin preferences so older providers and profiles
// can share the exact same native IDs with the core settings page.
static QString callKey(Role role) { return QStringLiteral("plugins.options.psimedia.devices.") + key(role); }

Selection preference(Role role)
{
    auto *o = PsiOptions::instance();
    return { o->getOption(callKey(role), QString()).toString().toUtf8(),
             QByteArray::fromBase64(o->getOption(qtKey(role), QString()).toString().toLatin1()),
             o->getOption(qtKey(role) + "-separate", false).toBool() };
}

void save(Role role, const Selection &selection)
{
    auto *o = PsiOptions::instance();
    o->setOption(qtKey(role), QString::fromLatin1(selection.qt.toBase64()));
    o->setOption(qtKey(role) + "-separate", selection.separate);
    o->setOption(callKey(role), QString::fromUtf8(selection.calls));
}

Devices callDevices(Role role)
{
    auto      *w       = MediaDeviceWatcher::instance();
    const auto devices = role == Microphone ? w->audioInputDevices()
        : role == Speakers                  ? w->audioOutputDevices()
                                            : w->videoInputDevices();
    Devices    result;
    for (const auto &d : devices)
        if (!d.id().isEmpty())
            result.append(Device { d.id().toUtf8(), d.name() });
    return result;
}

Devices qtDevices(Role role)
{
    Devices result;
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    if (role == Camera) {
        for (const auto &d : QMediaDevices::videoInputs())
            result.append(Device { d.id(), d.description() });
    } else {
        const auto devices = role == Microphone ? QMediaDevices::audioInputs() : QMediaDevices::audioOutputs();
        for (const auto &d : devices)
            result.append(Device { d.id(), d.description() });
    }
#else
    if (role == Camera) {
        for (const auto &d : QCameraInfo::availableCameras())
            result.append(Device { d.deviceName().toUtf8(), d.description() });
    } else if (role == Microphone) {
        QAudioRecorder recorder;
        for (const auto &id : recorder.audioInputs())
            result.append(Device { id.toUtf8(), recorder.audioInputDescription(id) });
    } else {
        for (const auto &d : QAudioDeviceInfo::availableDevices(QAudio::AudioOutput))
            result.append(Device { d.deviceName().toUtf8(), d.deviceName() });
    }
#endif
    return result;
}

void inputChanged(Role role, const QString &id)
{
    auto s = preference(role);
    if (s.calls == id.toUtf8())
        return;
    s.calls = id.toUtf8();
    if (!s.separate)
        s.qt = counterpart(s.calls, callDevices(role), qtDevices(role));
    save(role, s);
}

QString callId(Role role, const QString &preferred)
{
    if (!preferred.isEmpty())
        return preferred;
    const auto s = preference(role);
    if (s.separate || s.qt.isEmpty())
        return { };
    return QString::fromUtf8(counterpart(s.qt, qtDevices(role), callDevices(role)));
}

QByteArray qtId(Role role)
{
    const auto s = preference(role);
    if (!s.qt.isEmpty() || s.separate || s.calls.isEmpty())
        return s.qt;
    return counterpart(s.calls, callDevices(role), qtDevices(role));
}

void installAudioHooks()
{
    auto &hooks          = ITEAudioDevices::instance();
    hooks.configureInput = [](ITEAudioDevices::Input *input) {
        const auto id = qtId(Microphone);
        if (id.isEmpty())
            return;
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
        for (const auto &d : QMediaDevices::audioInputs())
            if (d.id() == id)
                return input->setDevice(d);
#else
        if (input->audioInputs().contains(QString::fromUtf8(id)))
            input->setAudioInput(QString::fromUtf8(id));
#endif
    };
    hooks.configureOutput = [](QMediaPlayer *player) {
        const auto id = qtId(Speakers);
        if (id.isEmpty())
            return;
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
        for (const auto &d : QMediaDevices::audioOutputs())
            if (d.id() == id && player->audioOutput())
                return player->audioOutput()->setDevice(d);
#else
        auto *service = player->service();
        if (!service)
            return;
        if (auto *selector = service->requestControl<QAudioOutputSelectorControl *>()) {
            Devices outputs;
            for (const auto &name : selector->availableOutputs())
                outputs.append(Device { name.toUtf8(), selector->outputDescription(name) });
            const auto output = counterpart(id, qtDevices(Speakers), outputs);
            if (!output.isEmpty())
                selector->setActiveOutput(QString::fromUtf8(output));
            service->releaseControl(selector);
        }
#endif
    };
}

QSoundEffect *soundEffect(const QByteArray &id, QObject *parent)
{
    if (!id.isEmpty()) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
        for (const auto &d : QMediaDevices::audioOutputs())
            if (d.id() == id)
#else
        for (const auto &d : QAudioDeviceInfo::availableDevices(QAudio::AudioOutput))
            if (d.deviceName().toUtf8() == id)
#endif
                return new QSoundEffect(d, parent);
    }
    return new QSoundEffect(parent);
}
} // namespace MediaDevices
