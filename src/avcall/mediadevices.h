// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "devicepairing.h"

class QSoundEffect;
class QObject;

namespace MediaDevices {
enum Role { Microphone, Speakers, Camera };
Devices       callDevices(Role role);
Devices       qtDevices(Role role);
Selection     preference(Role role);
void          save(Role role, const Selection &selection);
void          inputChanged(Role role, const QString &id);
QString       callId(Role role, const QString &preferred);
QByteArray    qtId(Role role);
void          installAudioHooks();
QSoundEffect *soundEffect(const QByteArray &id, QObject *parent);
} // namespace MediaDevices
