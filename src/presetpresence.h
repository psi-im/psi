// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "activity.h"
#include "mood.h"
#include <optional>

// Missing fields leave existing publications alone. An empty payload clears one.
struct PresetPresence {
    std::optional<Mood>     mood;
    std::optional<Activity> activity;
};
