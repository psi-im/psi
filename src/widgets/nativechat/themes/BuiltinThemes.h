/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include "../../../../plugins/include/nativechatthemeprovider.h"

class NativeChatThemes;
namespace NativeChatBuiltins {
NativeChatTheme modern();
inline constexpr int ClassicDefaultGap = 4;
inline constexpr int ClassicMaxGap = 10;
NativeChatTheme classic(int messageGap = ClassicDefaultGap);
struct BubbleOptions {
    static constexpr int MinColumns = 20;
    static constexpr int MaxColumns = 160;
    int  columns       = 80; // Zero lets the row layout determine the available width.
    bool allowTrailing = true;
};
NativeChatTheme bubble(BubbleOptions options = {});
// Built-in registration is centralized in BuiltinThemes.cpp.
void registerThemes(NativeChatThemes *registry);
}
