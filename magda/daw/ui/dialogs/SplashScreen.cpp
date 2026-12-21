// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include "SplashScreen.hpp"

#include "../themes/RuinPaint.hpp"
#include "BinaryData.h"
#include "Mascot.hpp"
#include "core/StringTable.hpp"
#include "extensions/Extension.hpp"
#include "magda.hpp"
#include "ui/themes/ActiveTheme.hpp"
#include "ui/themes/FontManager.hpp"

namespace magda {

namespace {
const juce::URL kConceptualMachinesUrl("https://conceptualmachines.co.uk");
const juce::String kConceptualMachinesCopyright("(C) 2026 Conceptual Machines");

/// Height of the band at the top of the splash that the mascot sits in.
constexpr int kMascotBand = 200;
#if JUCE_WINDOWS && JUCE_64BIT
// The audio engine and the desktop service do not exist yet. A private Rust
// surface can render status updates without touching either of them.
class StartupSurface final : public juce::Component {
    juce::DynamicLibrary dll;
    void* state = nullptr;
    void (*destroy)(void*) = nullptr;
    const char* (*send)(void*, const char*) = nullptr;
    const uint8_t* (*pixels)(void*, int, int) = nullptr;
    juce::String status, engine;
    juce::Image frame;
    juce::var event(const juce::var& data) {
        auto* text = send(state, juce::JSON::toString(data, true).toRawUTF8());
        return text ? juce::JSON::parse(juce::String::fromUTF8(text)) : juce::var();
    }
    bool refresh() {
        juce::var data(new juce::DynamicObject());
        auto& d = *data.getDynamicObject();
        d.setProperty("kind", "startup");
        d.setProperty("name", extensions::currentEdition().productName);
        d.setProperty("version", tr("splash.version_prefix") + MAGDA_VERSION);
        d.setProperty("engine", engine);
        d.setProperty("status", status);
        if (!bool(event(data)["startup"]))
            return false;
        const auto* src = pixels(state, 450, 446);
        if (!src)
            return false;
        if (!frame.isValid())
            frame = juce::Image(juce::Image::ARGB, 450, 446, false, juce::SoftwareImageType{});
        juce::Image::BitmapData bitmap(frame, juce::Image::BitmapData::writeOnly);
        for (int y = 0; y < bitmap.height; ++y)
            std::memcpy(bitmap.getLinePointer(y), src + size_t(y) * 450 * 4, 450 * 4);
        repaint();
        return true;
    }

  public:
    ~StartupSurface() override {
        if (state)
            destroy(state);
    }
    bool init() {
        if (juce::SystemStats::getEnvironmentVariable("MAGDA_RUIN", {}) == "0")
            return false;
        auto dir =
            juce::File::getSpecialLocation(juce::File::currentExecutableFile).getParentDirectory();
        if (!dll.open(dir.getChildFile("magda_frontend.dll").getFullPathName()))
            return false;
        auto create = reinterpret_cast<void* (*)(int)>(dll.getFunction("magda_ui_create"));
        destroy = reinterpret_cast<decltype(destroy)>(dll.getFunction("magda_ui_destroy"));
        send = reinterpret_cast<decltype(send)>(dll.getFunction("magda_ui_event"));
        pixels = reinterpret_cast<decltype(pixels)>(dll.getFunction("magda_ui_pixels"));
        if (!create || !destroy || !send || !pixels || !(state = create(2)))
            return false;
        setSize(450, 446);
        return refresh();
    }
    void paint(juce::Graphics& g) override {
        g.drawImage(frame, getLocalBounds().toFloat());
    }
    void setEngine(const juce::String& value) {
        engine = value;
        refresh();
    }
    void setStatus(const juce::String& value) {
        status = value;
        refresh();
    }
    void mouseDown(const juce::MouseEvent& e) override {
        juce::var data(new juce::DynamicObject());
        auto& d = *data.getDynamicObject();
        d.setProperty("kind", "startupHit");
        d.setProperty("x", e.x * 450 / juce::jmax(1, getWidth()));
        d.setProperty("y", e.y * 446 / juce::jmax(1, getHeight()));
        if (bool(event(data)["credits"]))
            kConceptualMachinesUrl.launchInDefaultBrowser();
    }
};
#endif
}  // namespace

// =============================================================================
// Content Component
// =============================================================================

class SplashScreen::ContentComponent : public juce::Component {
  public:
    ContentComponent() {
        addAndMakeVisible(mascot_);
        setSize(450, 450);

        // Load Conceptual Machines badge
        conceptualMachinesBadge_ = juce::Drawable::createFromSVGString(juce::String::fromUTF8(
            BinaryData::conceptualmachinesbadge_svg, BinaryData::conceptualmachinesbadge_svgSize));
        if (conceptualMachinesBadge_) {
            conceptualMachinesBadge_->replaceColour(juce::Colour(0xFFE7DFD2),
                                                    ActiveTheme::getColour(ActiveTheme::TEXT_DIM));
        }

        // Load Faust wordmark logo (same SVG used in the Faust device header)
        faustLogo_ = juce::Drawable::createFromSVGString(juce::String::fromUTF8(
            BinaryData::fausttextlogo_svg, BinaryData::fausttextlogo_svgSize));
        if (faustLogo_) {
            faustLogo_->replaceColour(juce::Colour(0xFFD9D9D9),
                                      ActiveTheme::getColour(ActiveTheme::TEXT_DIM));
        }
    }

    void paint(juce::Graphics& g) override {
        auto bounds = getLocalBounds();

        // Dark background
        ruin::fillAll(g, ActiveTheme::getColour(ActiveTheme::PANEL_BACKGROUND));

        // Subtle rounded border
        g.setColour(ActiveTheme::getColour(ActiveTheme::BORDER));
        g.drawRoundedRectangle(bounds.toFloat().reduced(0.5f), 8.0f, 1.0f);

        bounds.removeFromTop(kMascotBand);

        // Title
        auto& fm = FontManager::getInstance();
        g.setFont(fm.getMicrogrammaFont(28.0f));
        g.setColour(ActiveTheme::getColour(ActiveTheme::TEXT_PRIMARY));
        ruin::drawText(g, extensions::currentEdition().productName, bounds.removeFromTop(40),
                       juce::Justification::centred);

        // Subtitle
        g.setFont(fm.getUIFont(14.0f));
        g.setColour(ActiveTheme::getColour(ActiveTheme::TEXT_SECONDARY));
        // Brand tagline — MAGDA acronym expansion, do not translate.
        ruin::drawText(g, "Multi-Agent Digital Audio", bounds.removeFromTop(24),
                       juce::Justification::centred);

        // Version, and the engine beside it once there is one and it is not the
        // default: a report from the native engine says so from the first
        // thing on screen, and every other splash reads as it always did.
        auto versionText = tr("splash.version_prefix") + MAGDA_VERSION;
        if (engineName_.isNotEmpty())
            versionText << " (" << engineName_ << ")";

        g.setFont(fm.getUIFont(12.0f));
        g.setColour(ActiveTheme::getColour(ActiveTheme::TEXT_DIM));
        ruin::drawText(g, versionText, bounds.removeFromTop(20), juce::Justification::centred);

        // Status text
        bounds.removeFromTop(4);
        g.setFont(fm.getUIFont(11.0f));
        g.setColour(ActiveTheme::getColour(ActiveTheme::ACCENT_PRIMARY));
        ruin::drawText(g, statusText_, bounds.removeFromTop(18), juce::Justification::centred);

        // Credits line
        bounds.removeFromTop(6);
        auto creditsArea = bounds.reduced(10, 0);
        auto font = fm.getUIFont(10.0f);
        g.setFont(font);
        int gap = 4;

        g.setColour(ActiveTheme::getColour(ActiveTheme::BORDER));
        g.drawHorizontalLine(creditsArea.getY(), static_cast<float>(creditsArea.getX()),
                             static_cast<float>(creditsArea.getRight()));
        creditsArea.removeFromTop(6);

        auto row = creditsArea.removeFromTop(20);
        g.setColour(ActiveTheme::getColour(ActiveTheme::TEXT_DIM));

        juce::GlyphArrangement ga;
        auto measure = [&](const juce::String& text) {
            ga = {};
            ga.addLineOfText(font, text, 0, 0);
            return juce::roundToInt(ga.getBoundingBox(0, -1, false).getWidth()) + 1;
        };

        // Credit line is intentionally English-only — brand attributions stay
        // as-shipped in every locale, so these are literals rather than tr keys.
        const juce::String dspBy = "DSP by";

        // Faust wordmark SVG viewBox is 160x28.
        const int faustLogoH = 9;
        const int faustLogoW = faustLogoH * 160 / 28;

        int dspW = measure(dspBy);

        auto centred = row.withSizeKeepingCentre(dspW + gap + faustLogoW, 20);

        ruin::drawText(g, dspBy, centred.removeFromLeft(dspW), juce::Justification::centred);
        centred.removeFromLeft(gap);
        if (faustLogo_)
            faustLogo_->drawWithin(g, centred.removeFromLeft(faustLogoW).toFloat(),
                                   juce::RectanglePlacement::centred, 1.0f);

        // Conceptual Machines badge and copyright, at the foot of the splash as in the About box.
        auto footer = getLocalBounds().withTrimmedBottom(24);
        footer = footer.removeFromBottom(42 + 16);
        if (conceptualMachinesBadge_) {
            badgeBounds_ = footer.withSizeKeepingCentre(170, footer.getHeight());
            auto badgeArea = footer.removeFromTop(42).withSizeKeepingCentre(38, 38);
            conceptualMachinesBadge_->drawWithin(g, badgeArea.toFloat(),
                                                 juce::RectanglePlacement::centred, 1.0f);
            g.setFont(fm.getUIFont(9.0f));
            g.setColour(ActiveTheme::getColour(ActiveTheme::TEXT_DIM));
            ruin::drawText(g, kConceptualMachinesCopyright, footer, juce::Justification::centred);
        } else {
            badgeBounds_ = {};
        }
    }

    void resized() override {
        mascot_.setBounds(getLocalBounds().removeFromTop(kMascotBand).reduced(40, 20));
    }

    void setStatus(const juce::String& text) {
        statusText_ = text;
        repaint();
    }

    void setEngine(const juce::String& engineName) {
        engineName_ = engineName;
        repaint();
    }

    void mouseDown(const juce::MouseEvent& e) override {
        if (badgeBounds_.contains(e.getPosition()))
            kConceptualMachinesUrl.launchInDefaultBrowser();
    }

  private:
    Mascot mascot_;
    std::unique_ptr<juce::Drawable> conceptualMachinesBadge_;
    std::unique_ptr<juce::Drawable> faustLogo_;
    juce::Rectangle<int> badgeBounds_;
    juce::String statusText_;
    juce::String engineName_;
};

// =============================================================================
// SplashScreen
// =============================================================================

SplashScreen::SplashScreen()
    : DocumentWindow("", ActiveTheme::getColour(ActiveTheme::PANEL_BACKGROUND), 0) {
#if JUCE_WINDOWS && JUCE_64BIT
    auto surface = std::make_unique<StartupSurface>();
    if (surface->init())
        setContentOwned(surface.release(), true);
    else
#endif
        setContentOwned(new ContentComponent(), true);
    setUsingNativeTitleBar(false);
    setTitleBarHeight(0);
    setResizable(false, false);
    setDropShadowEnabled(true);
    centreWithSize(450, 446);
    setAlwaysOnTop(true);
}

void SplashScreen::lookAndFeelChanged() {
    juce::DocumentWindow::lookAndFeelChanged();
    setBackgroundColour(ActiveTheme::getColour(ActiveTheme::PANEL_BACKGROUND));
}

void SplashScreen::dismiss() {
    setVisible(false);
}

void SplashScreen::setEngine(const juce::String& engineName) {
#if JUCE_WINDOWS && JUCE_64BIT
    if (auto* surface = dynamic_cast<StartupSurface*>(getContentComponent()))
        surface->setEngine(engineName);
#endif
    if (auto* content = dynamic_cast<ContentComponent*>(getContentComponent()))
        content->setEngine(engineName);
}

void SplashScreen::setStatus(const juce::String& text) {
#if JUCE_WINDOWS && JUCE_64BIT
    if (auto* surface = dynamic_cast<StartupSurface*>(getContentComponent()))
        surface->setStatus(text);
#endif
    if (auto* content = dynamic_cast<ContentComponent*>(getContentComponent()))
        content->setStatus(text);
    // Startup work blocks the message thread between updates.
    juce::MessageManager::getInstance()->runDispatchLoopUntil(10);
}

std::unique_ptr<SplashScreen> SplashScreen::create() {
    auto splash = std::unique_ptr<SplashScreen>(new SplashScreen());
    splash->setVisible(true);
    splash->toFront(true);
    return splash;
}

}  // namespace magda
