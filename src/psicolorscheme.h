/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include "desktopcolorpalette.h"
#include <QHash>
#include <QPalette>
#include <QString>

namespace PsiColorScheme {
using Colors = QHash<QString, QColor>;

// Palette values from MatterLeast, sources/graphics/AppearancePalette.h
/*
MIT License

Copyright (c) 2026 Sergei Ilinykh

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
*/
struct Preset {
    const char *name;
    bool        dark;
    QRgb window, button, placeholder, divider, surface, header, headerText, text, muted, link, accent, accentText,
        background, incoming, outgoing;
    Colors apply(Colors colors) const
    {
        auto set = [&](QRgb color, std::initializer_list<const char *> keys) {
            for (const auto *key : keys)
                colors[QString::fromLatin1(key)] = QColor::fromRgb(color);
        };
        set(window, { "interface.window" });
        set(button, { "interface.button" });
        set(surface, { "interface.surface" });
        set(text, { "interface.text" });
        set(accent, { "interface.accent" });
        set(accentText, { "interface.accent-text" });
        set(divider, { "interface.divider" });
        set(placeholder, { "interface.placeholder" });
        set(muted, { "interface.muted" });
        set(surface, { "contactlist.background", "contactlist.status-change-animation2" });
        set(header, { "contactlist.grouping.header-background", "tooltip.background" });
        set(headerText, { "contactlist.grouping.header-foreground", "tooltip.text" });
        set(accent, { "contactlist.profile.header-background" });
        set(accentText, { "contactlist.profile.header-foreground" });
        set(text,
            { "chat.text", "contactlist.status.online", "contactlist.status-change-animation1", "muc.role-norole" });
        set(muted,
            { "messages.quote", "messages.informational", "messages.usertext", "contactlist.status.offline",
              "contactlist.status-messages" });
        set(link, { "messages.link", "messages.received", "contactlist.status.away", "muc.role-participant" });
        set(background, { "chat.background" });
        set(incoming, { "chat.bubble-incoming" });
        set(outgoing, { "chat.bubble-outgoing" });
        return colors;
    }
};
// Psi uses separate surfaces for window chrome, buttons and editable fields.
// Keep the conversation and bubble colors from MatterLeast.
inline constexpr Preset presets[] = {
    { "Light", false, 0xf0f5f1, 0xe3eee7, 0x6a8176, 0xb8cec1, 0xffffff, 0xdcece3, 0x203b31, 0x20352e, 0x536c61,
      0x17644e, 0x22785d, 0xffffff, 0xe4eee7, 0xffffff, 0xc9e9d6 },
    { "Lagoon", false, 0xD8EBE9, 0xC3DFDC, 0x5B7974, 0xA9CECA, 0xF3FBFA, 0xCEE5E2, 0x23433F, 0x23433F, 0x587B75,
      0x1A625E, 0x287C77, 0xffffff, 0xE5F1EF, 0xF8FDFC, 0xB8DFD7 },
    { "Sandstone", false, 0xE8DFD1, 0xDCCEB9, 0x78634F, 0xC7B49A, 0xFDF8F1, 0xE8DCC9, 0x4B3B2D, 0x4B3B2D, 0x88735E,
      0x794923, 0x94613B, 0xffffff, 0xF2EBE0, 0xFFF9F0, 0xE6CFAD },
    { "Lavender", false, 0xE2DEEF, 0xD4CCE6, 0x756582, 0xC6B9D9, 0xF9F7FE, 0xDCD5EC, 0x433650, 0x433650, 0x827290,
      0x6B4597, 0x7958A5, 0xffffff, 0xF0EDF6, 0xFCFAFF, 0xDDD0EF },
    { "Dark", true, 0x15212d, 0x30495b, 0x788d9e, 0x365163, 0x203442, 0x1d3548, 0xf2f7fa, 0xf2f7fa, 0xb7ced9, 0x94d9ef,
      0x2284a9, 0xf2f7fa, 0x152532, 0x2b3e4d, 0x215d75 },
    { "Nordic", true, 0x131F2C, 0x304459, 0x71889B, 0x354A5D, 0x202E3D, 0x26394A, 0xE5EDF4, 0xE5EDF4, 0x9CAFC0,
      0xA2CDDA, 0x417990, 0xffffff, 0x192531, 0x304353, 0x28556D },
    { "Forest", true, 0x15261F, 0x345246, 0x789987, 0x395346, 0x233830, 0x294438, 0xE5F0E8, 0xE5F0E8, 0xA2BDAA,
      0xB4DDBE, 0x407C5C, 0xffffff, 0x192D26, 0x30473D, 0x36644E },
    { "Twilight", true, 0x0B1119, 0x26394A, 0xB5C5D4, 0x304050, 0x17212B, 0x242F3D, 0xE5EDF4, 0xE5EDF4, 0xBCCBD8,
      0x85C9FF, 0x3675AA, 0xffffff, 0x0E1621, 0x182533, 0x2B5278 },
};

inline bool hasInterface(const Colors &values)
{
    for (auto it = values.cbegin(); it != values.cend(); ++it)
        if (it.key().startsWith("interface.") && it.value().isValid())
            return true;
    return false;
}

// Earlier builds stored only the expanded colors, without a preset ID.
// Only replace a complete match. Leave edited schemes and named copies alone.
inline void upgradeSurfaces(Colors &values)
{
    if (values.value("interface.button").isValid() || !hasInterface(values))
        return;
    for (const auto &preset : presets) {
        if (values.value("chat.background") != QColor::fromRgb(preset.background))
            continue;
        auto previous = preset;
        if (QString::fromLatin1(preset.name) != "Light" && QString::fromLatin1(preset.name) != "Dark") {
            if (preset.dark)
                previous.window = preset.surface;
            else
                previous.surface = preset.window;
        }
        auto oldColors = previous.apply({ });
        oldColors.remove("interface.button");
        for (auto it = oldColors.cbegin(); it != oldColors.cend(); ++it)
            if (values.value(it.key()) != it.value())
                return;
        values = preset.apply(values);
        return;
    }
}

// The first scheme editor saved only the roster and conversation roles.
// Recognize these palettes without rewriting unrelated user overrides.
inline void upgrade(Colors &values)
{
    if (hasInterface(values))
        return;
    for (const auto &preset : presets) {
        if (values.value("chat.background") != QColor::fromRgb(preset.background)
            || values.value("chat.bubble-incoming") != QColor::fromRgb(preset.incoming)
            || values.value("chat.bubble-outgoing") != QColor::fromRgb(preset.outgoing)
            || (values.value("contactlist.background") != QColor::fromRgb(preset.surface)
                && (preset.dark || values.value("contactlist.background") != QColor::fromRgb(preset.window))))
            continue;
        const auto colors = preset.apply({ });
        for (auto it = colors.cbegin(); it != colors.cend(); ++it)
            if (it.key().startsWith("interface."))
                values.insert(it.key(), it.value());
        if (!preset.dark && values.value("contactlist.background") == QColor::fromRgb(preset.window)) {
            values["contactlist.background"] = QColor::fromRgb(preset.surface);
            if (values.value("contactlist.status-change-animation2") == QColor::fromRgb(preset.window))
                values["contactlist.status-change-animation2"] = QColor::fromRgb(preset.surface);
        }
        if (values.value("muc.role-participant") == QColor(preset.dark ? "#a0b8ff" : "#00008a"))
            values["muc.role-participant"] = colors.value("muc.role-participant");
        if (values.value("contactlist.status.away") == QColor(preset.dark ? "#80b8ff" : "#004bb4"))
            values["contactlist.status.away"] = colors.value("contactlist.status.away");
        return;
    }
}

inline QPalette widgetPalette(const Colors &values, const QString &mode = { })
{
    QPalette result;
    // A forced mode must also cover roles that would inherit the opposite
    // system palette. Keep this fallback out of the user's stored colors.
    if (DesktopColorPalette::forced(mode)) {
        for (const auto &preset : presets) {
            if (QString::fromLatin1(preset.name).toLower() == mode) {
                result = widgetPalette(preset.apply({ }));
                break;
            }
        }
    }
    auto set = [&](const QString &key, std::initializer_list<QPalette::ColorRole> roles) {
        const auto color = values.value(key);
        if (color.isValid())
            for (auto role : roles)
                result.setColor(role, color);
    };
    set("interface.window", { QPalette::Window });
    set("interface.surface", { QPalette::Base, QPalette::Button });
    set("interface.button", { QPalette::Button });
    set("interface.text", { QPalette::Text, QPalette::ButtonText, QPalette::WindowText });
    set("interface.accent", { QPalette::Highlight });
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
    set("interface.accent", { QPalette::Accent });
#endif
    set("interface.accent-text", { QPalette::HighlightedText, QPalette::BrightText });
    set("interface.divider", { QPalette::Mid, QPalette::Dark });
    set("interface.placeholder", { QPalette::PlaceholderText });
    const auto muted = values.value("interface.muted");
    if (muted.isValid())
        for (auto role :
             { QPalette::Text, QPalette::ButtonText, QPalette::WindowText, QPalette::Link, QPalette::LinkVisited })
            result.setColor(QPalette::Disabled, role, muted);
    if (values.value("interface.surface").isValid()) {
        const auto surface = values.value("interface.surface");
        result.setColor(QPalette::Light, surface.lighter(115));
        result.setColor(QPalette::Midlight, surface.lighter(108));
        result.setColor(QPalette::Shadow, surface.darker(150));
        set("chat.bubble-incoming", { QPalette::AlternateBase });
        set("tooltip.background", { QPalette::ToolTipBase });
        set("tooltip.text", { QPalette::ToolTipText });
        set("messages.link", { QPalette::Link });
        set("messages.link-visited", { QPalette::LinkVisited });
    }
    return result;
}
}
