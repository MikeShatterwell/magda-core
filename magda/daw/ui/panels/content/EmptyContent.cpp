// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include "../../themes/RuinPaint.hpp"
#include "EmptyContent.hpp"

#include "../../themes/ActiveTheme.hpp"

namespace magda::daw::ui {

EmptyContent::EmptyContent() {
    setName("Empty");
}

void EmptyContent::paint(juce::Graphics& g) {
    ruin::fillAll(g, ActiveTheme::getPanelBackgroundColour());
}

void EmptyContent::resized() {
    // Nothing to layout
}

}  // namespace magda::daw::ui
