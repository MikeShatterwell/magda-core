// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <functional>
#include "core/ChainNodePath.hpp"

namespace magda {
// Message-thread bridge. The engine resolves the current path at invocation,
// while the app owns the timeline and undo command.
struct EditorAutomation {
    virtual ~EditorAutomation() = default;
    std::function<void(int, float)> createClip;
    virtual void touched(int slot) = 0;
    inline static void (*onCreate)(const ChainNodePath&, int, float) = nullptr;
};
}  // namespace magda
