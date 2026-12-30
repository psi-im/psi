// SPDX-License-Identifier: MIT
#pragma once
#include <functional>

// Negative values indicate unavailable or stale compositor evidence.
std::function<int()> makeWaylandIdleReader();
