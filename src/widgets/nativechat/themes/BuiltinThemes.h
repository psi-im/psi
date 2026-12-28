/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include "../../../../plugins/include/nativechatthemeprovider.h"

class NativeChatThemes;
namespace NativeChatBuiltins {
NativeChatTheme modern();
NativeChatTheme classic();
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
