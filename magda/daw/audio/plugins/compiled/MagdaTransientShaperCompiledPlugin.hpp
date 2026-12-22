// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "devices/faust/effects/TransientShaper.hpp"
#include "plugins/compiled/CompiledEffectPlugin.hpp"

namespace magda::daw::audio::compiled {

using MagdaTransientShaperCompiledPlugin = CompiledEffectPlugin<devices::faust::TransientShaper>;

}  // namespace magda::daw::audio::compiled
