// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "devices/faust/effects/DynamicEq.hpp"
#include "plugins/compiled/CompiledEffectPlugin.hpp"

namespace magda::daw::audio::compiled {

using MagdaDynamicEqCompiledPlugin = CompiledEffectPlugin<devices::faust::DynamicEq>;

}  // namespace magda::daw::audio::compiled
