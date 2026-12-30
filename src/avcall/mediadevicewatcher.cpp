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

#include "mediadevicewatcher.h"
#include "mediadevices.h"

#include "../psimedia/psimedia.h"
#include "avcall.h"
#include "psioptions.h"

#include <QApplication>
#include <QDebug>
#ifdef PSI_ENABLE_AVCALL
#include <iris/dtls.h>
#endif

MediaDeviceWatcher::MediaDeviceWatcher(QObject *parent) : QObject(parent)
{
    connect(&_crypto, &MediaCryptoCapabilities::changed, this, &MediaDeviceWatcher::capabilitiesChanged);
    connect(&_features, &PsiMedia::Features::availibityChanged, this, [this] {
        _featuresReady = false;
        emit availibityChanged();
        emit capabilitiesChanged();
    });
    connect(&_features, &PsiMedia::Features::updated, this, [this] {
        _featuresReady = true;
        emit capabilitiesChanged();
    });
    connect(this, &MediaDeviceWatcher::capabilitiesChanged, this, &MediaDeviceWatcher::logCapabilities);
}

MediaDeviceWatcher *MediaDeviceWatcher::_instance = nullptr;
MediaDeviceWatcher *MediaDeviceWatcher::instance()
{
    if (!_instance) {
        _instance = new MediaDeviceWatcher(qApp);
        _instance->logCapabilities();
    }
    return _instance;
}

void MediaDeviceWatcher::setup()
{
#ifdef PSI_ENABLE_AVCALL
    _crypto.start([] { return XMPP::Dtls::supportedSRTPProfiles(); });
#endif
    _features.setup();
}

void MediaDeviceWatcher::registerBackend(std::function<bool()> start, std::function<void()> stop)
{
    _runtime.enable(std::move(start), std::move(stop));
    emit capabilitiesChanged();
}

void MediaDeviceWatcher::unregisterBackend()
{
    _runtime.disable();
    emit capabilitiesChanged();
}

bool MediaDeviceWatcher::backendEnabled() const
{
#ifdef PSI_ENABLE_AVCALL
    return _runtime.enabled() || (!_runtime.running() && PsiMedia::isSupported());
#else
    return false;
#endif
}

MediaRuntime::Lease MediaDeviceWatcher::acquire()
{
    if (_runtime.enabled())
        return _runtime.acquire();
    // A third-party provider may already have been started by its own host.
    return !_runtime.running() && PsiMedia::isSupported() ? std::make_shared<int>(0) : MediaRuntime::Lease {};
}

void MediaDeviceWatcher::logCapabilities()
{
    const auto diagnostic = AvCallManager::capabilityDiagnosticText();
    if (diagnostic == _lastCapabilityDiagnostic)
        return;
    _lastCapabilityDiagnostic = diagnostic;
    QString line = diagnostic;
    qInfo().noquote() << line.replace(QLatin1Char('\n'), QStringLiteral("; "));
}

void MediaDeviceWatcher::selectDevices(const QString &audioInput, const QString &audioOutput, const QString &videoInput)
{
    _configuration.audioInDeviceId  = audioInput;
    _configuration.audioOutDeviceId = audioOutput;
    _configuration.videoInDeviceId  = videoInput;
    emit updated();
}

void MediaDeviceWatcher::selectInputDevices(const std::optional<QString> &audioInput,
                                            const std::optional<QString> &videoInput)
{
    if (audioInput)
        _configuration.audioInDeviceId = *audioInput;
    if (videoInput)
        _configuration.videoInDeviceId = *videoInput;
    emit inputDevicePreferencesChanged(_configuration.audioInDeviceId, _configuration.videoInDeviceId);
    emit updated();
}

MediaConfiguration MediaDeviceWatcher::configuration() const
{
    auto result = _configuration;
    result.audioInDeviceId = MediaDevices::callId(MediaDevices::Microphone, result.audioInDeviceId);
    result.audioOutDeviceId = MediaDevices::callId(MediaDevices::Speakers, result.audioOutDeviceId);
    result.videoInDeviceId = MediaDevices::callId(MediaDevices::Camera, result.videoInDeviceId);
    return result;
}
