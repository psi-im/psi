/*
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 *
 */

#ifndef MEDIADEVICEWATCHER_H
#define MEDIADEVICEWATCHER_H

#include "../psimedia/psimedia.h"
#include "mediacryptocapabilities.h"
#include "mediaruntime.h"

#include <QObject>
#include <optional>

class MediaConfiguration {
public:
    bool                  liveInput = true;
    QString               audioOutDeviceId, audioInDeviceId, videoInDeviceId;
    QString               file;
    bool                  loopFile = false;
    PsiMedia::AudioParams audioParams;
    PsiMedia::VideoParams videoParams;

    int     basePort = -1;
    QString extHost;
};

class MediaDeviceWatcher : public QObject {
    Q_OBJECT

    explicit MediaDeviceWatcher(QObject *parent = nullptr);
    void logCapabilities();

public:
    static MediaDeviceWatcher *instance();
    void setup();
    void registerBackend(std::function<bool()> start, std::function<void()> stop);
    void unregisterBackend();
    bool backendEnabled() const;
    MediaRuntime::Lease acquire();
    void selectDevices(const QString &audioInput, const QString &audioOutput, const QString &videoInput);
    // User selection from a call updates defaults for future calls, not other calls' capture.
    void selectInputDevices(const std::optional<QString> &audioInput, const std::optional<QString> &videoInput);
    MediaConfiguration configuration() const;

    inline QList<PsiMedia::Device>      audioInputDevices() { return _features.audioInputDevices(); }
    inline QList<PsiMedia::Device>      audioOutputDevices() { return _features.audioOutputDevices(); }
    inline QList<PsiMedia::Device>      videoInputDevices() { return _features.videoInputDevices(); }
    inline QList<PsiMedia::AudioParams> supportedAudioModes() { return _features.supportedAudioModes(); }
    inline QList<PsiMedia::VideoParams> supportedVideoModes() { return _features.supportedVideoModes(); }
    inline bool                         featuresReady() const { return _featuresReady; }
    bool                                cryptoReady() const { return _crypto.complete(); }
    QStringList                         dtlsSrtpProfiles() const { return _crypto.profiles(); }

signals:
    void updated();
    void inputDevicePreferencesChanged(const QString &audioInput, const QString &videoInput);
    void availibityChanged();
    void capabilitiesChanged();

private:
    MediaRuntime _runtime;
    MediaConfiguration         _configuration;
    PsiMedia::Features         _features;
    MediaCryptoCapabilities    _crypto;
    bool                       _featuresReady = false;
    QString                    _lastCapabilityDiagnostic;
    static MediaDeviceWatcher *_instance;
};

#endif // MEDIADEVICEWATCHER_H
