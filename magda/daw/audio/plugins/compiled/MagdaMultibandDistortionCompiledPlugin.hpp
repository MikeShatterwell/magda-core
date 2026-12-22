// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "devices/faust/effects/MultibandDistortion.hpp"
#include "plugins/compiled/CompiledEffectPlugin.hpp"

namespace magda::daw::audio::compiled {

using MagdaMultibandDistortionCompiledPlugin =
    CompiledEffectPlugin<devices::faust::MultibandDistortion>;

}  // namespace magda::daw::audio::compiled
