// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "contactsettings.h"
#include "rttcontroller.h"

namespace PsiRtt {
// A stored opt-in can become more restrictive, never less restrictive,
// without an explicit user action. The controller still gates every packet.
inline void restoreSharing(Controller &controller, ContactSettings &settings, const QString &bare, bool encrypted)
{
    using Sharing = ContactSettings::RttSharing;
    const auto saved = settings.rttSharing(bare);
    if (saved == Sharing::Enabled && encrypted) {
        settings.setRttSharing(bare, Sharing::EncryptedOnly);
        return; // The change notification applies the new policy to all resources.
    }
    const bool enabled = saved == Sharing::Enabled || (saved == Sharing::EncryptedOnly && encrypted);
    if (controller.sharing() != enabled)
        controller.enableSharing(enabled);
}

// A direct chat retains its bare peer for its entire lifetime. The account
// owns settings and the chat owns both its cached context and controller.
inline void bindSharing(Controller &controller, ContactSettings &settings, const QString &bare,
                        const ChatContext &context, const std::function<bool()> &inRoster)
{
    using Sharing = ContactSettings::RttSharing;
    // triggered excludes programmatic changes on disconnect, policy reset and restore.
    QObject::connect(controller.action(), &QAction::triggered, &controller,
                     [&settings, bare, &context, inRoster](bool checked) {
        if (checked && (!context.eligible || !inRoster()))
            return;
        settings.setRttSharing(bare, !checked ? Sharing::Off
                                     : context.encrypted ? Sharing::EncryptedOnly : Sharing::Enabled);
    });
    QObject::connect(&settings, &ContactSettings::rttSharingChanged, &controller,
                     [&controller, &settings, bare, &context, inRoster](const QString &changed) {
        if (bare == changed && (settings.rttSharing(bare) == Sharing::Off || (context.eligible && inRoster())))
            restoreSharing(controller, settings, bare, context.encrypted);
    });
    if (context.eligible && inRoster())
        restoreSharing(controller, settings, bare, context.encrypted);
}
} // namespace PsiRtt
