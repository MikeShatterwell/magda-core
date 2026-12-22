// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "devices/faust/effects/SpectralUnmasker.hpp"
#include "plugins/compiled/CompiledEffectPlugin.hpp"

namespace magda::daw::audio::compiled {

using MagdaSpectralUnmaskerCompiledPlugin = CompiledEffectPlugin<devices::faust::SpectralUnmasker>;

}  // namespace magda::daw::audio::compiled
