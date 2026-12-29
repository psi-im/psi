/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "BuiltinThemes.h"
#include "ThemeLayoutHelpers.h"
#include <QCoreApplication>
#include <memory>

namespace {
class ClassicRenderer final : public NativeChatMessageRenderer {
public:
    ClassicRenderer(int spacing, int gap) : spacing_(spacing), gap_(gap) { }

    NativeChatPartOptions partOptions(const NativeChatMessageInfo &info) const override
    {
        NativeChatPartOptions options;
        options.avatarSize = 0;
        options.directionColors = true;
        // /me keeps its inline *nick body, but uses regular message colours.
        // Its timestamp is supplied by the shared in-text header builder.
        options.emoteAsMessage = true;
        // Classic sets its fixed clock format in the theme definition.
        options.boldAuthor = false;
        options.boldBody = info.alert;
        options.timeInNickColor = info.groupChat;
        // One document: the message icon, timestamp, nickname and text all
        // wrap together from the left edge, as in Psi's classic text view.
        options.header = NativeChatPartOptions::HeaderInText;
        options.authorPrefix = QStringLiteral("<");
        options.authorSuffix = QStringLiteral(">");
        return options;
    }

    void arrange(NativeChatMessageCanvas &canvas, const NativeChatMessageInfo &info) const override
    {
        // Split the gap across adjacent rows without rounding away odd values.
        const int top = gap_ / 2;
        auto *row = NativeChatThemeLayout::rowLayout(canvas, QMargins(12, top, 12, gap_ - top), spacing_);
        if (info.alert) {
            const bool light = canvas.row()->palette().color(QPalette::Base).lightness() > 128;
            canvas.setBodyTextColor(light ? QColor(185, 35, 45) : QColor(255, 120, 125));
        }
        row->addWidget(canvas.take(NativeChatMessageCanvas::Body), 1, Qt::AlignTop);
        NativeChatThemeLayout::appendSelection(canvas, row);
    }

private:
    int spacing_;
    int gap_;
};
}

namespace NativeChatBuiltins {
NativeChatTheme classic(int messageGap)
{
    NativeChatTheme theme;
    theme.id = QStringLiteral("classic");
    theme.name = QCoreApplication::translate("NativeChatThemes", "Classic");
    theme.description = QCoreApplication::translate("NativeChatThemes", "Compact text layout");
    theme.avatarSize = 0;
    theme.spacing = 4;
    theme.hoverHighlight = false;
    theme.timestampFormat = QStringLiteral("HH:mm:ss");
    theme.setRenderer(std::make_shared<ClassicRenderer>(theme.spacing, qBound(0, messageGap, ClassicMaxGap)));
    return theme;
}
}
