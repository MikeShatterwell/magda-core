// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include "../themes/RuinPaint.hpp"
#include "../themes/StudioIcons.hpp"
#include "../themes/Ruin.hpp"
#include "../themes/ControlState.hpp"
#include "TransportPanel.hpp"

#include <utility>

#include "../../audio/midi/QwertyMidiKeyboard.hpp"
#include "../components/common/GridDivisionMenu.hpp"
#include "../components/common/QwertyKeyboardPopup.hpp"
#include "../layout/LayoutConfig.hpp"
#include "../themes/ActiveTheme.hpp"
#include "../themes/FontManager.hpp"
#include "../themes/SmallButtonLookAndFeel.hpp"
#include "BinaryData.h"
#include "InfoLine.hpp"
#include "TransportTextWidths.hpp"
#include "core/StringTable.hpp"
#include "core/TempoUtils.hpp"
#include "ui/windows/CommandIDs.hpp"

namespace magda {

namespace transport = daw::ui::transport;

namespace {

// Include the switch in the original button's hit target. The transport layout
// still measures the icon or caption independently of the switch below it.
template <class Base> class TransportToggle final : public Base {
  public:
    using Base::Base;
    bool switchedOn() const {
        if constexpr (std::is_same_v<Base, SvgButton>)
            return this->isActive();
        return this->getToggleState();
    }
    juce::String getTooltip() override {
        return juce::String(switchedOn() ? "On  |  " : "Off  |  ") + Base::getTooltip();
    }
    void paintButton(juce::Graphics& g, bool hover, bool down) override {
        const int originalHeight = LayoutConfig::getInstance().transportHeight - 2 * this->getY();
        const int extra = this->getHeight() - originalHeight;
        if (extra <= 0) {
            Base::paintButton(g, hover, down);
            return;
        }
        {
            juce::Graphics::ScopedSaveState save(g);
            g.reduceClipRegion(0, 0, this->getWidth(), originalHeight);
            g.setOrigin(0, -extra / 2);
            Base::paintButton(g, hover, down);
        }
        const bool on = switchedOn();
        const auto strip = this->getLocalBounds().removeFromBottom(7).toFloat();
        drawStateSwitch(g, strip.withSizeKeepingCentre(juce::jmin(14.f, strip.getWidth()), 7.f), on,
                        this->isEnabled());
    }
};

// The punch range, edited from a right-click on either punch toggle.
class PunchRangePopup final : public juce::Component {
  public:
    PunchRangePopup(double startBeats, double endBeats, int numerator, int denominator,
                    int boxWidth, std::function<void(double, double)> onEdit)
        : onEdit_(std::move(onEdit)) {
        const auto colour = ActiveTheme::getColour(ActiveTheme::ACCENT_MODULATION);
        for (auto* label : {&start_, &end_}) {
            label->setRange(0.0, transport::kTimecodeMaxBeats, 0.0);
            label->setBarsBeatsIsPosition(true);
            label->setDoubleClickResetsValue(false);
            label->setDrawBackground(false);
            label->setPacked(true);
            label->setFontSize(transport::kRowTimecodeFontSize);
            label->setTimeSignature(numerator, denominator);
            label->setTextColour(colour);
            label->onValueChange = [this]() { onEdit_(start_.getValue(), end_.getValue()); };
            addAndMakeVisible(*label);
        }
        start_.setValue(startBeats, juce::dontSendNotification);
        end_.setValue(endBeats, juce::dontSendNotification);
        setSize(kPad + boxWidth + kJoin + boxWidth + kPad, kHeight);
    }

    void paint(juce::Graphics& g) override {
        g.setColour(ActiveTheme::getColour(ActiveTheme::TRANSPORT_TEXT_DIM));
        g.drawHorizontalLine(start_.getBounds().getCentreY(),
                             static_cast<float>(start_.getRight() + 3),
                             static_cast<float>(end_.getX() - 3));
    }

    void resized() override {
        auto area = getLocalBounds().reduced(kPad, 0);
        const int box = (area.getWidth() - kJoin) / 2;
        start_.setBounds(area.removeFromLeft(box));
        end_.setBounds(area.removeFromRight(box));
    }

  private:
    static constexpr int kPad = 6;
    static constexpr int kJoin = 14;
    static constexpr int kHeight = 26;

    BarsBeatsTicksLabel start_, end_;
    std::function<void(double, double)> onEdit_;
};

}  // namespace

TransportPanel::TransportPanel() {
    MixAnalysisService::getInstance().addListener(this);
    // applyThemedLabelFonts() re-resolves these from FontManager on every
    // look-and-feel change, and the section widths are measured for the result.
    // The font-scale refresh must not multiply them a second time.
    markResolvesOwnFonts(*this);
    setupTransportButtons();
    setupTimeDisplayBoxes();
    setupTempoAndQuantize();

    captureButton = std::make_unique<TransportToggle<SvgButton>>("Capture", BinaryData::capture_svg,
                                                BinaryData::capture_svgSize);
    styleTransportButton(*captureButton, ActiveTheme::TRANSPORT_MEMORY);
    captureButton->setTooltip(
        "What you just played: choose what to keep (" +
        juce::KeyPress('c', juce::ModifierKeys::commandModifier | juce::ModifierKeys::shiftModifier,
                       0)
            .getTextDescriptionWithIcons() +
        ")");
    captureButton->onClick = [this]() {
        if (onCapture)
            onCapture();
    };
    addAndMakeVisible(*captureButton);
    applyToggleColours();

    // CPU usage â€” caption and load side by side
    cpuTitleLabel = std::make_unique<juce::Label>("cpuTitle", tr("transport.cpu.cpu"));
    cpuTitleLabel->setColour(juce::Label::textColourId,
                             ActiveTheme::getColour(ActiveTheme::TEXT_SECONDARY));
    cpuTitleLabel->setJustificationType(juce::Justification::centredLeft);
    cpuTitleLabel->setBorderSize({});
    addAndMakeVisible(*cpuTitleLabel);

    cpuValueLabel = std::make_unique<juce::Label>("cpuValue", "0%");
    cpuValueLabel->setColour(juce::Label::textColourId,
                             ActiveTheme::getColour(ActiveTheme::TEXT_SECONDARY));
    cpuValueLabel->setJustificationType(juce::Justification::centredRight);
    cpuValueLabel->setBorderSize({});
    addAndMakeVisible(*cpuValueLabel);
    cpuTitleLabel->addMouseListener(this, false);
    cpuValueLabel->addMouseListener(this, false);

    // Automation write indicator label â€” purple text, visible only when write mode on
    automationWriteLabel = std::make_unique<juce::Label>("automationWrite", "AUTOMATION WRITE");
    automationWriteLabel->setColour(juce::Label::textColourId,
                                    ActiveTheme::getColour(ActiveTheme::ACCENT_MODULATION));
    automationWriteLabel->setColour(juce::Label::backgroundColourId,
                                    juce::Colours::transparentBlack);
    automationWriteLabel->setJustificationType(juce::Justification::centredRight);
    addChildComponent(*automationWriteLabel);

    // Overflow menu button â€” hosts items that don't fit at narrow widths.
    overflowButton =
        std::make_unique<SvgButton>("More", BinaryData::menu_svg, BinaryData::menu_svgSize);
    overflowButton->setNormalColor(ActiveTheme::getSecondaryTextColour());
    overflowButton->setActiveColor(juce::Colours::white);
    overflowButton->setActiveBackgroundColor(
        ActiveTheme::getColour(ActiveTheme::ACCENT_PRIMARY).darker(0.6f));
    overflowButton->onClick = [this]() { showOverflowMenu(); };
    overflowButton->setTooltip("More transport controls");
    addChildComponent(*overflowButton);

    applyThemedLabelFonts();

    const std::pair<juce::Component*, int> commandButtons[] = {
        {playButton.get(), CommandIDs::play},
        {stopButton.get(), CommandIDs::stop},
        {recordButton.get(), CommandIDs::record},
        {homeButton.get(), CommandIDs::goToStart},
        {prevButton.get(), CommandIDs::goToStart},
        {nextButton.get(), CommandIDs::goToEnd},
        {metronomeButton.get(), CommandIDs::toggleMetronome},
        {captureButton.get(), CommandIDs::captureRecentAudio},
    };
    for (const auto& [button, commandId] : commandButtons)
        if (button != nullptr)
            InfoLine::setCommand(*button, commandId);
}

TransportPanel::~TransportPanel() {
    MixAnalysisService::getInstance().removeListener(this);
    for (auto* button : {autoGridButton.get(), snapButton.get()})
        button->setLookAndFeel(nullptr);
}

void TransportPanel::toggleMetronome() {
    const bool enabled = !metronomeButton->isActive();
    metronomeButton->setActive(enabled);
    if (onMetronomeToggle)
        onMetronomeToggle(enabled);
}

void TransportPanel::styleToggle(juce::TextButton& button, juce::Colour offFill,
                                 juce::Colour offText, juce::Colour onFill, juce::Colour onText) {
    button.setColour(juce::TextButton::buttonColourId, offFill);
    button.setColour(juce::TextButton::buttonOnColourId, onFill);
    button.setColour(juce::TextButton::textColourOffId, offText);
    button.setColour(juce::TextButton::textColourOnId, onText);
    button.setConnectedEdges(juce::Button::ConnectedOnLeft | juce::Button::ConnectedOnRight |
                             juce::Button::ConnectedOnTop | juce::Button::ConnectedOnBottom);
    button.setWantsKeyboardFocus(false);
    button.setLookAndFeel(&magda::daw::ui::SmallButtonLookAndFeel::getInstance());
}

// AUTO / SNAP sit on chips.
void TransportPanel::applyToggleColours() {
    const auto colour = [](ColourRole role) { return ActiveTheme::getColour(role); };
    const auto chip = colour(ActiveTheme::TRANSPORT_CHIP);

    for (auto* button : {autoGridButton.get(), snapButton.get()})
        styleToggle(*button, chip, colour(ActiveTheme::TEXT_SECONDARY),
                    colour(ActiveTheme::TRANSPORT_TOGGLE_ON), juce::Colours::white);
}

void TransportPanel::mixAnalysisChanged() {
    // Grey out + disable the transport while an offline render owns the edit:
    // playback is blocked while devices load, so the
    // controls shouldn't look live. setEnabled cascades to the child buttons.
    const bool rendering = MixAnalysisService::getInstance().isBusy();
    if (isEnabled() == !rendering)
        return;
    setEnabled(!rendering);
    repaint();
}

void TransportPanel::paintOverChildren(juce::Graphics& g) {
    if (!automationWriteButton)
        return;

    juce::String letter;
    switch (automationMode_) {
        case AutomationMode::Write:
            letter = "W";
            break;
        case AutomationMode::Touch:
            letter = "T";
            break;
        case AutomationMode::Latch:
            letter = "L";
            break;
        case AutomationMode::Off:
            letter = "W";
            break;  // shouldn't happen â€” Off is disarmed
    }

    constexpr int kModeLetterStripPercent = 27;
    auto btnBounds = layout_.automationWrite;
    // Bottom strip of the button, nudged upward â€” the original SVG glyph sat
    // a touch high inside the icon and looked better that way.
    auto labelArea =
        btnBounds.removeFromBottom(btnBounds.getHeight() * kModeLetterStripPercent / 100);
    labelArea.translate(1, -3);

    // When active, the button background fills with the purple from
    // automation_on.svg â€” drawing the letter in ACCENT_MODULATION made it
    // invisible against that fill. Use white in the active state to match
    // the icon foreground.
    juce::Colour textColour = isAutomationWriteEnabled
                                  ? juce::Colours::white
                                  : ActiveTheme::getColour(ActiveTheme::TEXT_SECONDARY);

    g.setColour(textColour);
    g.setFont(FontManager::getInstance().getUIFontBold(6.0f));
    ruin::drawText(g, letter, labelArea, juce::Justification::centred);
}

void TransportPanel::paintFrame(juce::Graphics& g, juce::Rectangle<int> area) const {
    if (area.isEmpty())
        return;
    if (ruin::face(g, area, ActiveTheme::getColour(ActiveTheme::TRANSPORT_WELL),
                   ActiveTheme::getColour(ActiveTheme::TRANSPORT_WELL_BORDER), 4))
        return;
    const auto bounds = area.toFloat();
    g.setColour(ActiveTheme::getColour(ActiveTheme::TRANSPORT_WELL));
    ruin::fillRoundedRectangle(g, bounds, 4.0f);
    g.setColour(ActiveTheme::getColour(ActiveTheme::TRANSPORT_WELL_BORDER));
    g.drawRoundedRectangle(bounds.reduced(0.5f), 4.0f, 1.0f);
}

void TransportPanel::setMemoryMeter(const RecentCaptureMeter& meter) {
    // Recording is the buffer having moved since the last look.
    memoryRecording_ = meter.recordedSeconds > memory_.recordedSeconds;
    memory_ = meter;
    if (layout_.rightClusterVisible)
        repaint(layout_.memoryFrame);
}

// The rolling master buffer: lit while there is a pass to keep, its level
// history oldest to newest, and how much of it KEEP would take.
void TransportPanel::paintMemory(juce::Graphics& g) const {
    const auto& l = layout_;
    if (!l.rightClusterVisible)
        return;
    const auto dim = ActiveTheme::getColour(ActiveTheme::TRANSPORT_TEXT_DIM);
    const auto amber = ActiveTheme::getColour(ActiveTheme::TRANSPORT_MEMORY);
    g.setColour(memoryRecording_ ? amber : amber.withAlpha(0.35f));
    g.fillEllipse(l.memoryDot.toFloat());

    if (!l.memoryMeterVisible)
        return;
    auto& fonts = FontManager::getInstance();
    g.setFont(fonts.getUIFont(transport::kMemoryCaptionFontSize));
    g.setColour(ActiveTheme::getColour(ActiveTheme::TEXT_SECONDARY));
    ruin::drawText(g, transport::kMemoryCaption, l.memoryCaption, juce::Justification::centredLeft, false);

    // One bar per pitch, over -48..0 dB; the pass KEEP would take is drawn bright.
    constexpr int kBarPitch = 3;
    const auto meter = l.memoryMeter.toFloat();
    const float floorY = meter.getCentreY() + 4.0f;
    const auto barCount = std::max(1, static_cast<int>(meter.getWidth()) / kBarPitch);

    // Ticks every 30 seconds of the buffer, scrolling left as it records, so it
    // visibly runs through silence too.
    if (memory_.capacitySeconds > 0.0) {
        const auto windowStart = memory_.recordedSeconds - memory_.capacitySeconds;
        g.setColour(ActiveTheme::getColour(ActiveTheme::TRANSPORT_METER_FLOOR));
        for (auto tick = std::ceil(windowStart / 30.0) * 30.0; tick < memory_.recordedSeconds;
             tick += 30.0) {
            const auto x =
                meter.getX() + static_cast<float>((tick - windowStart) / memory_.capacitySeconds) *
                                   meter.getWidth();
            g.fillRect(x, floorY - 3.0f, 1.0f, 4.5f);
        }
    }
    const auto& peaks = memory_.peaks;
    for (int bar = 0; bar < barCount; ++bar) {
        const auto x = meter.getX() + static_cast<float>(bar * kBarPitch);
        const auto from = static_cast<float>(bar) / static_cast<float>(barCount);
        const auto to = static_cast<float>(bar + 1) / static_cast<float>(barCount);
        auto peak = 0.0f;
        if (!peaks.empty())
            for (auto i = static_cast<std::size_t>(from * peaks.size());
                 i < std::min(peaks.size(), static_cast<std::size_t>(std::ceil(to * peaks.size())));
                 ++i)
                peak = std::max(peak, peaks[i]);
        const auto level =
            std::clamp((juce::Decibels::gainToDecibels(peak, -48.0f) + 48.0f) / 48.0f, 0.0f, 1.0f);
        if (level <= 0.0f) {
            g.setColour(ActiveTheme::getColour(ActiveTheme::TRANSPORT_METER_FLOOR));
            g.fillRect(x, floorY, 1.5f, 1.5f);
            continue;
        }
        const auto inPass = memory_.available && to > memory_.passFrom && from < memory_.passTo;
        const auto height = std::max(1.5f, level * (floorY + 1.5f - meter.getY()));
        g.setColour(inPass ? amber : amber.withAlpha(0.3f));
        g.fillRect(x, floorY + 1.5f - height, 1.5f, height);
    }

    // What KEEP would take bright, how full the buffer is dim.
    const auto clock = [](double seconds) {
        if (seconds <= 0.0)
            return juce::String("--:--");
        const auto whole = static_cast<int>(seconds);
        return juce::String(whole / 60) + ":" + juce::String(whole % 60).paddedLeft('0', 2);
    };
    const auto timeFont = fonts.getUIFont(transport::kMemoryTimeFontSize);
    const auto held = memory_.capturing ? clock(memory_.keepSeconds) : juce::String("off");
    auto timeArea = l.memoryTime;
    g.setFont(timeFont);
    g.setColour(ActiveTheme::getColour(ActiveTheme::TEXT_PRIMARY));
    ruin::drawText(g, held,
               timeArea.removeFromLeft(juce::GlyphArrangement::getStringWidthInt(timeFont, held)),
               juce::Justification::centredLeft, false);
    g.setColour(dim);
    // How full the buffer is: climbs to 100% and stays there while it records.
    const auto filled =
        !memory_.capturing ? juce::String()
        : memory_.capacitySeconds > 0.0
            ? juce::String(juce::roundToInt(
                  100.0 * std::min(1.0, memory_.recordedSeconds / memory_.capacitySeconds))) +
                  "%"
            : juce::String("--");
    if (filled.isNotEmpty())
        ruin::drawText(g, " / " + filled, timeArea, juce::Justification::centredLeft, false);
}

// The SEL / LOOP captions and the arrow from each start to its end.
void TransportPanel::paintRanges(juce::Graphics& g) const {
    const auto& l = layout_;
    if (!l.selLoopTimesVisible)
        return;
    g.setFont(FontManager::getInstance().getUIFontBold(transport::kRangeCaptionFontSize));
    g.setColour(ActiveTheme::getColour(ActiveTheme::ACCENT_PRIMARY).withAlpha(0.7f));
    ruin::drawText(g, transport::kSelectionCaption, l.selectionCaption, juce::Justification::centredLeft,
               false);
    g.setColour(ActiveTheme::getColour(ActiveTheme::ACCENT_POSITIVE).withAlpha(0.7f));
    ruin::drawText(g, transport::kLoopCaption, l.loopCaption, juce::Justification::centredLeft, false);

    g.setColour(ActiveTheme::getColour(ActiveTheme::TRANSPORT_TEXT_DIM));
    for (const auto& [start, end] :
         {std::pair{l.selectionStart, l.selectionEnd}, std::pair{l.loopStart, l.loopEnd}}) {
        if (end.isEmpty())
            continue;
        const auto y = static_cast<float>(start.getCentreY());
        g.drawArrow({static_cast<float>(start.getRight()) + 3.0f, y,
                     static_cast<float>(end.getX()) - 3.0f, y},
                    1.0f, 5.0f, 4.0f);
    }
}

// The caption and the load, with a fill rising behind the load as it does.
void TransportPanel::paintCpu(juce::Graphics& g) const {
    const auto& l = layout_;
    if (!l.rightClusterVisible)
        return;
    paintFrame(g, l.cpu);
    const auto valueArea = l.cpuValue.toFloat();
    paintCpuDeadline(g, valueArea);
    if (currentCpuUsage <= 0.0f)
        return;

    const auto fillArea =
        valueArea.withTop(valueArea.getBottom() - (valueArea.getHeight() * currentCpuUsage));
    juce::Colour fillColour;
    if (currentCpuUsage < 0.5f)
        fillColour = juce::Colour(0xFF55AA55).withAlpha(0.3f);
    else if (currentCpuUsage < 0.8f)
        fillColour = juce::Colour(0xFFAAAA55).withAlpha(0.3f);
    else
        fillColour = juce::Colour(0xFFAA5555).withAlpha(0.3f);
    g.setColour(fillColour);
    g.fillRect(fillArea);
}

void TransportPanel::paintCpuDeadline(juce::Graphics& g, juce::Rectangle<float> valueArea) const {
    const auto worst = cpuDeadline_.value();
    if (worst <= 0.0f)
        return;
    using daw::ui::transport::CpuDeadlineMark;
    const auto role = worst >= CpuDeadlineMark::kMissed    ? ActiveTheme::STATUS_ERROR
                      : worst >= CpuDeadlineMark::kWarning ? ActiveTheme::STATUS_WARNING
                                                           : ActiveTheme::TEXT_DIM;
    constexpr float kTickHeight = 2.0f;
    const auto y = valueArea.getBottom() -
                   (valueArea.getHeight() - kTickHeight) * juce::jmin(worst, 1.0f) - kTickHeight;
    g.setColour(ActiveTheme::getColour(role));
    g.fillRect(valueArea.withY(y).withHeight(kTickHeight));
}

void TransportPanel::paint(juce::Graphics& g) {
    ruin::fillAll(g, ActiveTheme::getColour(ActiveTheme::TRANSPORT_BACKGROUND));
    const auto& l = layout_;
    for (const auto& frame : {l.punchFrame, l.tempoFrame, l.cursorFrame, l.selectionFrame,
                              l.loopFrame, l.gridFrame, l.memoryFrame})
        paintFrame(g, frame);

    if (!l.clock.isEmpty()) {
        g.setColour(ActiveTheme::getColour(ActiveTheme::TEXT_SECONDARY));
        g.setFont(FontManager::getInstance().getMonoFont(transport::kClockFontSize));
        ruin::drawText(g, clockText_, l.clock, juce::Justification::centredLeft, false);
    }

    paintRanges(g);
    paintMemory(g);
    paintCpu(g);

    // Keep labels tied to the actual controls as groups collapse into overflow.
    const int row = LayoutConfig::getInstance().transportHeight + switchSpace;
    if (getHeight() > row) {
        g.setColour(ActiveTheme::getSecondaryTextColour());
        g.setFont(FontManager::getInstance().getUIFont(11.5f));
        auto caption = [&](juce::Rectangle<int> control, const char* text) {
            if (!control.isEmpty())
                ruin::drawText(g, text, control.getX(), row - 2, control.getWidth(), getHeight() - row,
                           juce::Justification::centred, false);
        };
        caption(l.home.getUnion(l.next), "Navigate");
        caption(l.play.getUnion(l.record), "Transport");
        caption(l.automationWrite, "Auto");
        caption(l.loop, "Loop");
        caption(l.backToArrangement, "Back");
        caption(l.punchFrame, "Punch");
        caption(l.tempo, "BPM");
        caption(l.timeSigNumerator.getUnion(l.timeSigDenominator), "Meter");
        caption(l.playhead, "Bars / beats");
        caption(l.clock, "Time");
        caption(l.selectionFrame, "Selection");
        caption(l.loopFrame, "Loop range");
        caption(l.gridFrame, "Grid / snap");
        caption(l.memoryFrame, l.memoryMeterVisible ? "Recent capture" : "Capture");
        caption(l.qwerty, "Keys");
    }

    // Bottom border for visual separation from content below
    g.setColour(ActiveTheme::getBorderColour());
    g.fillRect(0, getHeight() - 1, getWidth(), 1);
}

// The banner only shows while automation write is armed, and only when the
// layout found room for it -- arming on a narrow panel must not put a
// zero-width label on screen.
void TransportPanel::updateAutomationWriteLabelVisibility() {
    if (automationWriteLabel)
        automationWriteLabel->setVisible(isAutomationWriteEnabled &&
                                         layout_.automationWriteLabelFits);
}

void TransportPanel::resized() {
    // The layout itself lives in TransportLayout: each group measures itself
    // through the same code that places it, then sections collapse or drop in
    // the declared priority order until the survivors fit. Nothing here
    // decides what fits.
    layout_ = transport::compute(
        getWidth(), juce::jmin(getHeight(), LayoutConfig::getInstance().transportHeight),
        transport::measureTextWidths(timecodeBarDigits_, timeSignatureNumerator),
        LayoutConfig::getInstance().densityScale);
    const auto& l = layout_;

    // Visibility first: a dropped section keeps the empty rectangle the layout
    // left it, so no z-order or paint call can read a stale position.
    homeButton->setVisible(l.navVisible);
    prevButton->setVisible(l.navVisible);
    nextButton->setVisible(l.navVisible);
    loopButton->setVisible(l.loopBackVisible);
    backToArrangementButton->setVisible(l.loopBackVisible);
    punchInButton->setVisible(l.punchVisible);
    punchOutButton->setVisible(l.punchVisible);
    gridDivisionButton->setVisible(l.gridVisible);
    autoGridButton->setVisible(l.gridVisible);
    snapButton->setVisible(l.gridVisible);
    cpuTitleLabel->setVisible(l.rightClusterVisible);
    cpuValueLabel->setVisible(l.rightClusterVisible);
    qwertyKeyboardButton->setVisible(l.rightClusterVisible);
    captureButton->setVisible(l.rightClusterVisible);
    overflowButton->setVisible(l.overflowVisible);
    updateRangeVisibility();
    updateAutomationWriteLabelVisibility();

    const auto withSwitch = [this](juce::Rectangle<int> tile) {
        if (tile.isEmpty() ||
            getHeight() < LayoutConfig::getInstance().transportHeight + switchSpace)
            return tile;
        return tile.withBottom(LayoutConfig::getInstance().transportHeight + switchSpace - 3);
    };
    homeButton->setBounds(l.home);
    prevButton->setBounds(l.prev);
    nextButton->setBounds(l.next);

    playButton->setBounds(withSwitch(l.play));
    stopButton->setBounds(l.stop);
    recordButton->setBounds(withSwitch(l.record));
    automationWriteButton->setBounds(withSwitch(l.automationWrite));
    loopButton->setBounds(withSwitch(l.loop));
    backToArrangementButton->setBounds(l.backToArrangement);

    punchInButton->setBounds(withSwitch(l.punchIn));
    punchOutButton->setBounds(withSwitch(l.punchOut));

    linkChip->setBounds(l.link);
    tempoLabel->setBounds(l.tempo);
    timeSigNumeratorLabel->setBounds(l.timeSigNumerator);
    timeSigDenominatorLabel->setBounds(l.timeSigDenominator);
    countInButton->setBounds(l.countIn);
    countInButton->toFront(false);
    metronomeButton->setBounds(withSwitch(l.metronome));
    metronomeButton->setAlpha(1.f);
    metronomeButton->toFront(false);

    playheadPositionLabel->setBounds(l.playhead);

    selectionStartLabel->setBounds(l.selectionStart);
    selectionEndLabel->setBounds(l.selectionEnd);
    loopStartLabel->setBounds(l.loopStart);
    loopEndLabel->setBounds(l.loopEnd);

    gridDivisionButton->setBounds(l.gridDivision);
    autoGridButton->setBounds(withSwitch(l.autoGrid));
    snapButton->setBounds(withSwitch(l.snap));

    captureButton->setBounds(withSwitch(l.capture));
    qwertyKeyboardButton->setBounds(withSwitch(l.qwerty));
    overflowButton->setBounds(l.overflow);
    automationWriteLabel->setBounds(l.automationWriteLabel);

    cpuTitleLabel->setBounds(l.cpuTitle);
    cpuValueLabel->setBounds(l.cpuValue);
    repaint();
}

// Once the ends collapse, the starts' tooltips carry them.
void TransportPanel::updateRangeVisibility() {
    const auto& l = layout_;
    selectionStartLabel->setVisible(l.selLoopTimesVisible);
    selectionEndLabel->setVisible(l.selLoopTimesVisible && l.rangeEndVisible);
    loopStartLabel->setVisible(l.selLoopTimesVisible);
    loopEndLabel->setVisible(l.selLoopTimesVisible && l.rangeEndVisible);
}

void TransportPanel::showOverflowMenu() {
    juce::PopupMenu menu;

    enum MenuId {
        IdQwerty = 1,
        IdLoop,
        IdBackToArr,
        IdPunchIn,
        IdPunchOut,
        IdPunchRange,
        IdAutoGrid,
        IdSnap,
        IdHome,
        IdPrev,
        IdNext,
        IdCapture,
    };

    // Always offered while overflow button is visible â€” right cluster always
    // collapses first so QWERTY and CPU are in the menu whenever it exists.
    menu.addItem(IdQwerty, "Virtual MIDI Keyboard", true, qwertyKeyboardButton->isActive());
    menu.addItem(IdCapture, "Recent Capture", true, captureButton->isActive());
    const juce::String cpuText =
        "CPU " + juce::String(juce::roundToInt(currentCpuUsage * 100.0f)) + "%";
    menu.addItem(99, cpuText, false, false);

    if (!layout_.loopBackVisible) {
        menu.addSectionHeader("Playback");
        menu.addItem(IdLoop, "Loop", true, isLooping);
        menu.addItem(IdBackToArr, "Back to Arrangement");
    }
    if (!layout_.punchVisible) {
        menu.addSectionHeader("Punch recording");
        menu.addItem(IdPunchIn, "Punch In", true, isPunchInEnabled);
        menu.addItem(IdPunchOut, "Punch Out", true, isPunchOutEnabled);
        menu.addItem(IdPunchRange, "Punch Range...");
    }
    if (!layout_.gridVisible) {
        menu.addSectionHeader("Grid");
        menu.addItem(IdAutoGrid, "Auto Grid", true, isAutoGrid);
        menu.addItem(IdSnap, "Snap", true, isSnapEnabled);
    }
    if (!layout_.navVisible) {
        menu.addSectionHeader("Navigation");
        menu.addItem(IdHome, "Go Home");
        menu.addItem(IdPrev, "Previous");
        menu.addItem(IdNext, "Next");
    }

    auto fire = [](SvgButton* b) {
        if (b && b->onClick)
            b->onClick();
    };
    auto fireTb = [](juce::TextButton* b) {
        if (b && b->onClick)
            b->onClick();
    };

    overflowButton->setActive(true);
    studio_icons::style(menu, [](int id) -> studio_icons::Mark {
        using G = studio_icons::Glyph;
        switch (id) {
            case IdQwerty:
                return {G::piano, true};
            case IdCapture:
                return {G::audio};
            case 99:
                return {G::meter};
            case IdLoop:
                return {G::loop, true};
            case IdBackToArr:
                return {G::arrange};
            case IdPunchIn:
                return {G::record, true};
            case IdPunchOut:
                return {G::stop, true};
            case IdPunchRange:
                return {G::range};
            case IdAutoGrid:
                return {G::grid, true};
            case IdSnap:
                return {G::snap, true};
            case IdHome:
                return {G::back};
            case IdPrev:
                return {G::prev};
            default:
                return G::next;
        }
    });
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(overflowButton.get()),
                       [this, fire, fireTb](int result) {
                           overflowButton->setActive(false);
                           switch (result) {
                               case IdQwerty:
                                   fire(qwertyKeyboardButton.get());
                                   break;
                               case IdCapture:
                                   fire(captureButton.get());
                                   break;
                               case IdLoop:
                                   fire(loopButton.get());
                                   break;
                               case IdBackToArr:
                                   fire(backToArrangementButton.get());
                                   break;
                               case IdPunchIn:
                                   fire(punchInButton.get());
                                   break;
                               case IdPunchOut:
                                   fire(punchOutButton.get());
                                   break;
                               case IdPunchRange:
                                   showPunchRangePopup();
                                   break;
                               case IdAutoGrid:
                                   fireTb(autoGridButton.get());
                                   break;
                               case IdSnap:
                                   fireTb(snapButton.get());
                                   break;
                               case IdHome:
                                   fire(homeButton.get());
                                   break;
                               case IdPrev:
                                   fire(prevButton.get());
                                   break;
                               case IdNext:
                                   fire(nextButton.get());
                                   break;
                               default:
                                   break;
                           }
                       });
}

void TransportPanel::setupTransportButtons() {
    // Play button
    playButton =
        std::make_unique<TransportToggle<SvgButton>>("Play", BinaryData::play_svg, BinaryData::play_svgSize);
    styleTransportButton(*playButton, ActiveTheme::ACCENT_PRIMARY);
    playButton->onClick = [this]() {
        DBG("[TransportPanel] playButton->onClick: isPlaying was "
            << (int)isPlaying << ", toggling to " << (int)!isPlaying);
        isPlaying = !isPlaying;
        if (isPlaying) {
            isPaused = false;
            if (onPlay)
                onPlay();
        } else {
            if (onStop)
                onStop();
        }
        playButton->setActive(isPlaying);
        repaint();
    };
    playButton->setTooltip("Play / stop");
    addAndMakeVisible(*playButton);

    // Stop button
    stopButton =
        std::make_unique<SvgButton>("Stop", BinaryData::stop_svg, BinaryData::stop_svgSize);
    styleTransportButton(*stopButton, ActiveTheme::ACCENT_PRIMARY);
    stopButton->onClick = [this]() {
        auto mousePos = juce::Desktop::getMousePosition();
        auto localPos = stopButton->getScreenBounds();
        bool mouseIsOver = stopButton->isMouseOver();
        DBG("[TransportPanel] stopButton->onClick mouseOver="
            << (int)mouseIsOver << " mouseScreen=(" << mousePos.x << "," << mousePos.y << ")"
            << " btnScreen=(" << localPos.getX() << "," << localPos.getY() << ","
            << localPos.getWidth() << "x" << localPos.getHeight() << ")");
        isPlaying = false;
        isPaused = false;
        isRecording = false;
        playButton->setActive(false);
        recordButton->setActive(false);
        // Pressing stop also disarms automation write mode, matching the
        // transport-centric mental model (stop = end of pass).
        if (isAutomationWriteEnabled) {
            isAutomationWriteEnabled = false;
            automationWriteButton->setActive(false);
            updateAutomationWriteLabelVisibility();
            if (onAutomationWriteToggle)
                onAutomationWriteToggle(false);
        }
        if (onStop)
            onStop();
        repaint();
    };
    stopButton->setTooltip("Stop and return to the start position");
    addAndMakeVisible(*stopButton);

    // Record button
    recordButton =
        std::make_unique<TransportToggle<SvgButton>>("Record", BinaryData::record_svg, BinaryData::record_svgSize);
    styleTransportButton(*recordButton, ActiveTheme::STATUS_ERROR);
    recordButton->onClick = [this]() {
        isRecording = !isRecording;
        recordButton->setActive(isRecording);
        if (onRecord) {
            onRecord();
        }
        repaint();
    };
    recordButton->setTooltip("Record onto the armed tracks");
    addAndMakeVisible(*recordButton);

    // Automation Write button â€” purple when enabled (write mode),
    // grey when disabled. Matches the purple automation accent used on
    // lane headers and control tints.
    automationWriteButton = std::make_unique<TransportToggle<SvgButton>>(
        "Automation Write", BinaryData::automation_write_svg, BinaryData::automation_write_svgSize);
    styleTransportButton(*automationWriteButton, ActiveTheme::ACCENT_MODULATION);
    automationWriteButton->setActive(false);
    automationWriteButton->onClick = [this]() {
        isAutomationWriteEnabled = !isAutomationWriteEnabled;
        automationWriteButton->setActive(isAutomationWriteEnabled);
        updateAutomationWriteLabelVisibility();
        updateAutomationLabelText();
        if (onAutomationWriteToggle)
            onAutomationWriteToggle(isAutomationWriteEnabled);
        emitCurrentAutomationMode();
        repaint();
    };
    automationWriteButton->addMouseListener(this, false);
    automationWriteButton->setTooltip("Write automation during playback. Right-click to choose a mode.");
    addAndMakeVisible(*automationWriteButton);

    // Pause button
    pauseButton =
        std::make_unique<SvgButton>("Pause", BinaryData::pause_svg, BinaryData::pause_svgSize);
    styleTransportButton(*pauseButton, ActiveTheme::ACCENT_PRIMARY);
    pauseButton->onClick = [this]() {
        if (isPlaying) {
            isPaused = !isPaused;
            pauseButton->setActive(isPaused);
            if (onPause)
                onPause();
        }
        repaint();
    };
    pauseButton->setTooltip("Pause and keep the playhead where it is");
    addAndMakeVisible(*pauseButton);

    // Home button
    homeButton =
        std::make_unique<SvgButton>("Home", BinaryData::rewind_svg, BinaryData::rewind_svgSize);
    styleTransportButton(*homeButton, ActiveTheme::ACCENT_PRIMARY);
    homeButton->onClick = [this]() {
        if (onGoHome)
            onGoHome();
    };
    homeButton->setTooltip("Go to the start of the project");
    addAndMakeVisible(*homeButton);

    // Prev button
    prevButton =
        std::make_unique<SvgButton>("Prev", BinaryData::prev_svg, BinaryData::prev_svgSize);
    styleTransportButton(*prevButton, ActiveTheme::ACCENT_PRIMARY);
    prevButton->onClick = [this]() {
        if (onGoToPrev)
            onGoToPrev();
    };
    prevButton->setTooltip("Jump to the previous marker or section");
    addAndMakeVisible(*prevButton);

    // Next button
    nextButton =
        std::make_unique<SvgButton>("Next", BinaryData::next_svg, BinaryData::next_svgSize);
    styleTransportButton(*nextButton, ActiveTheme::ACCENT_PRIMARY);
    nextButton->onClick = [this]() {
        if (onGoToNext)
            onGoToNext();
    };
    nextButton->setTooltip("Jump to the next marker or section");
    addAndMakeVisible(*nextButton);

    // Loop button
    loopButton =
        std::make_unique<TransportToggle<SvgButton>>("Loop", BinaryData::loop_svg, BinaryData::loop_svgSize);
    styleTransportButton(*loopButton, ActiveTheme::ACCENT_PRIMARY);
    loopButton->onClick = [this]() {
        isLooping = !isLooping;
        loopButton->setActive(isLooping);
        if (onLoop)
            onLoop(isLooping);
    };
    loopButton->setTooltip("Repeat the loop region (L). Drag in the loop row of the ruler to draw a loop.");
    addAndMakeVisible(*loopButton);

    backToArrangementButton = std::make_unique<SvgButton>(
        "BackToArrangement", BinaryData::resume_svg, BinaryData::resume_svgSize);
    styleTransportButton(*backToArrangementButton, ActiveTheme::ACCENT_ATTENTION);
    backToArrangementButton->onClick = [this]() {
        if (onBackToArrangement)
            onBackToArrangement();
    };
    backToArrangementButton->setTooltip("Stop session clips and return to the arrangement");
    addAndMakeVisible(*backToArrangementButton);

    // QWERTY MIDI keyboard toggle
    qwertyKeyboardButton = std::make_unique<TransportToggle<SvgButton>>(
        "QwertyKeyboard", BinaryData::midi_qwerty_svg, BinaryData::midi_qwerty_svgSize);
    styleTransportButton(*qwertyKeyboardButton, ActiveTheme::ACCENT_MODULATION);
    qwertyKeyboardButton->onClick = [this]() {
        bool active = !qwertyKeyboardButton->isActive();
        qwertyKeyboardButton->setActive(active);
        if (onQwertyKeyboardToggled)
            onQwertyKeyboardToggled(active);
    };
    qwertyKeyboardButton->addMouseListener(this, false);
    qwertyKeyboardButton->setTooltip("Play selected instrument (Z and Q rows). Right-click for keys and octave.");
    addAndMakeVisible(*qwertyKeyboardButton);

    // Punch buttons use one geometry; their active purple is injected in code.
    punchInButton = std::make_unique<TransportToggle<SvgButton>>("PunchIn", BinaryData::punchin_svg,
                                                BinaryData::punchin_svgSize);
    styleTransportButton(*punchInButton, ActiveTheme::ACCENT_MODULATION, true);
    punchInButton->onClick = [this]() {
        if (std::exchange(punchRightClicked_, false))
            return;
        isPunchInEnabled = !isPunchInEnabled;
        punchInButton->setActive(isPunchInEnabled);
        if (onPunchInToggle)
            onPunchInToggle(isPunchInEnabled);
    };
    punchInButton->setTooltip("Punch in: start recording at the punch-in point (right-click for options)");
    addAndMakeVisible(*punchInButton);

    // Punch Out is an independent toggle using the same code-coloured state.
    punchOutButton = std::make_unique<TransportToggle<SvgButton>>("PunchOut", BinaryData::punchout_svg,
                                                 BinaryData::punchout_svgSize);
    styleTransportButton(*punchOutButton, ActiveTheme::ACCENT_MODULATION, true);
    punchOutButton->onClick = [this]() {
        if (std::exchange(punchRightClicked_, false))
            return;
        isPunchOutEnabled = !isPunchOutEnabled;
        punchOutButton->setActive(isPunchOutEnabled);
        if (onPunchOutToggle)
            onPunchOutToggle(isPunchOutEnabled);
    };
    for (auto* button : {punchInButton.get(), punchOutButton.get()})
        button->addMouseListener(this, false);
    punchOutButton->setTooltip("Punch out: stop recording at the punch-out point");
    addAndMakeVisible(*punchOutButton);
}

void TransportPanel::showPunchRangePopup() {
    const auto toBeats = [this](double seconds) {
        return seconds >= 0.0 ? (seconds * currentTempo) / 60.0 : 0.0;
    };
    const auto boxWidth =
        transport::measureTextWidths(timecodeBarDigits_, timeSignatureNumerator).timecodeBox;
    auto popup = std::make_unique<PunchRangePopup>(
        toBeats(cachedPunchStart), toBeats(cachedPunchEnd), timeSignatureNumerator,
        timeSignatureDenominator, boxWidth, [this](double startBeats, double endBeats) {
            if (onPunchRegionEdit)
                onPunchRegionEdit((startBeats * 60.0) / currentTempo,
                                  (endBeats * 60.0) / currentTempo);
        });
    const auto anchor = layout_.punchFrame.isEmpty() ? layout_.overflow : layout_.punchFrame;
    juce::CallOutBox::launchAsynchronously(std::move(popup), localAreaToGlobal(anchor), nullptr);
}

void TransportPanel::setupTimeDisplayBoxes() {
    auto setupBBTLabel = [this](std::unique_ptr<BarsBeatsTicksLabel>& label,
                                juce::Colour textColour) {
        label = std::make_unique<BarsBeatsTicksLabel>();
        label->setRange(0.0, transport::kTimecodeMaxBeats, 0.0);
        label->setBarsBeatsIsPosition(true);
        label->setDoubleClickResetsValue(false);
        label->setDrawBackground(false);
        label->setPacked(true);
        label->setFontSize(transport::kRowTimecodeFontSize);
        label->setTextColour(textColour);
        addAndMakeVisible(*label);
    };

    auto accentBlue = ActiveTheme::getColour(ActiveTheme::ACCENT_PRIMARY);
    auto accentOrange = ActiveTheme::getColour(ActiveTheme::ACCENT_ATTENTION);

    // Selection start/end
    setupBBTLabel(selectionStartLabel, accentBlue);
    selectionStartLabel->onValueChange = [this]() {
        double startBeats = selectionStartLabel->getValue();
        double startSeconds = (startBeats * 60.0) / currentTempo;
        if (onTimeSelectionEdit)
            onTimeSelectionEdit(startSeconds, cachedSelectionEnd);
    };

    setupBBTLabel(selectionEndLabel, accentBlue);
    selectionEndLabel->onValueChange = [this]() {
        double endBeats = selectionEndLabel->getValue();
        double endSeconds = (endBeats * 60.0) / currentTempo;
        if (onTimeSelectionEdit)
            onTimeSelectionEdit(cachedSelectionStart, endSeconds);
    };

    // Loop start/end â€” always enabled so interaction auto-enables looping
    auto enableLoopIfNeeded = [this]() {
        if (!isLooping) {
            isLooping = true;
            loopButton->setActive(true);
            auto green = ActiveTheme::getColour(ActiveTheme::ACCENT_POSITIVE);
            loopStartLabel->setTextColour(green);
            loopEndLabel->setTextColour(green);
            if (onLoop)
                onLoop(true);
        }
    };

    auto dimColour = ActiveTheme::getColour(ActiveTheme::TRANSPORT_TEXT_DIM);
    setupBBTLabel(loopStartLabel, dimColour);
    loopStartLabel->onValueChange = [this, enableLoopIfNeeded]() {
        enableLoopIfNeeded();
        double startBeats = loopStartLabel->getValue();
        double startSeconds = (startBeats * 60.0) / currentTempo;
        if (onLoopRegionEdit)
            onLoopRegionEdit(startSeconds, cachedLoopEnd);
    };

    setupBBTLabel(loopEndLabel, dimColour);
    loopEndLabel->onValueChange = [this, enableLoopIfNeeded]() {
        enableLoopIfNeeded();
        double endBeats = loopEndLabel->getValue();
        double endSeconds = (endBeats * 60.0) / currentTempo;
        if (onLoopRegionEdit)
            onLoopRegionEdit(cachedLoopStart, endSeconds);
    };

    // Playhead position
    setupBBTLabel(playheadPositionLabel, accentOrange);
    playheadPositionLabel->setFontSize(transport::kHeadlineFontSize);
    playheadPositionLabel->onValueChange = [this]() {
        double beats = playheadPositionLabel->getValue();
        if (onPlayheadEdit)
            onPlayheadEdit(beats);
    };

    // Edit cursor
    setupBBTLabel(editCursorLabel, accentOrange);
    editCursorLabel->onValueChange = [this]() {
        double beats = editCursorLabel->getValue();
        if (onEditCursorEdit)
            onEditCursorEdit(beats);
    };

    playheadPositionLabel->tooltip = [] {
        return "Playhead position. Drag bars, beats or ticks vertically, or double-click to type.";
    };
    editCursorLabel->tooltip = [] { return "Edit position. Drag or double-click to type."; };
    const auto rangeHints = [this](BarsBeatsTicksLabel& start, BarsBeatsTicksLabel& end,
                                    juce::String name) {
        start.tooltip = [this, &end, name]() {
            auto tip = name + " start. Drag or double-click to type.";
            return layout_.rangeEndVisible ? tip : tip + " End " + end.getDisplayText();
        };
        end.tooltip = [name]() { return name + " end. Drag or double-click to type."; };
    };
    rangeHints(*selectionStartLabel, *selectionEndLabel, "Selection");
    rangeHints(*loopStartLabel, *loopEndLabel, "Loop");

    // Initialize displays
    setPlayheadPosition(0.0);
    setEditCursorPosition(0.0);
}

void TransportPanel::setupTempoAndQuantize() {
    // Tempo â€” DraggableValueLabel (Raw format with suffix)
    tempoLabel = std::make_unique<DraggableValueLabel>(DraggableValueLabel::Format::Raw);
    tempoLabel->setTooltip("Tempo in BPM. Drag to adjust, Shift-drag for fine changes, or double-click to type.");
    tempoLabel->setRange(MIN_VALID_BPM, MAX_VALID_BPM, DEFAULT_BPM);
    tempoLabel->setValue(currentTempo, juce::dontSendNotification);
    tempoLabel->setSuffix("");
    tempoLabel->setDecimalPlaces(2);
    tempoLabel->setTextColour(ActiveTheme::getColour(ActiveTheme::ACCENT_ATTENTION));
    tempoLabel->setShowFillIndicator(false);
    tempoLabel->setDoubleClickResetsValue(false);
    tempoLabel->setSnapToInteger(true);
    tempoLabel->setDrawBorder(false);
    tempoLabel->setDrawBackground(false);
    tempoLabel->onValueChange = [this]() {
        currentTempo = tempoLabel->getValue();
        if (onTempoChange)
            onTempoChange(currentTempo);
    };
    // Tint the readout purple while a tempo lane is active, matching the volume
    // / pan controls (the label self-subscribes to AutomationManager).
    tempoLabel->setAutomationTarget(ControlTarget::tempo());
    addAndMakeVisible(*tempoLabel);

    // Time signature â€” numerator / denominator draggable labels
    timeSigNumeratorLabel =
        std::make_unique<DraggableValueLabel>(DraggableValueLabel::Format::Integer);
    timeSigNumeratorLabel->setTooltip("Beats per bar. Drag to change, double-click to reset.");
    timeSigNumeratorLabel->setRange(MIN_TIME_SIGNATURE_VALUE, MAX_TIME_SIGNATURE_VALUE,
                                    DEFAULT_TIME_SIGNATURE_NUMERATOR);
    timeSigNumeratorLabel->setValue(static_cast<double>(timeSignatureNumerator),
                                    juce::dontSendNotification);
    timeSigNumeratorLabel->setTextColour(ActiveTheme::getColour(ActiveTheme::TEXT_PRIMARY));
    timeSigNumeratorLabel->setShowFillIndicator(false);
    timeSigNumeratorLabel->setDoubleClickResetsValue(true);
    timeSigNumeratorLabel->setDrawBorder(false);
    timeSigNumeratorLabel->setDrawBackground(false);
    timeSigNumeratorLabel->setSnapToInteger(true);
    timeSigNumeratorLabel->setSuffix("/");
    timeSigNumeratorLabel->setJustification(juce::Justification::centredRight);
    timeSigNumeratorLabel->onValueChange = [this]() {
        timeSignatureNumerator = clampTimeSignatureValue(
            static_cast<int>(std::round(timeSigNumeratorLabel->getValue())));
        if (onTimeSignatureChange)
            onTimeSignatureChange(timeSignatureNumerator, timeSignatureDenominator);
    };
    addAndMakeVisible(*timeSigNumeratorLabel);

    timeSigDenominatorLabel =
        std::make_unique<DraggableValueLabel>(DraggableValueLabel::Format::Integer);
    timeSigDenominatorLabel->setTooltip("Beat unit. Drag to change, double-click to reset.");
    timeSigDenominatorLabel->setRange(MIN_TIME_SIGNATURE_VALUE, MAX_TIME_SIGNATURE_VALUE,
                                      DEFAULT_TIME_SIGNATURE_DENOMINATOR);
    timeSigDenominatorLabel->setValue(static_cast<double>(timeSignatureDenominator),
                                      juce::dontSendNotification);
    timeSigDenominatorLabel->setTextColour(ActiveTheme::getColour(ActiveTheme::TEXT_PRIMARY));
    timeSigDenominatorLabel->setShowFillIndicator(false);
    timeSigDenominatorLabel->setDoubleClickResetsValue(true);
    timeSigDenominatorLabel->setDrawBorder(false);
    timeSigDenominatorLabel->setDrawBackground(false);
    timeSigDenominatorLabel->setSnapToInteger(true);
    timeSigDenominatorLabel->setJustification(juce::Justification::centredLeft);
    timeSigDenominatorLabel->onValueChange = [this]() {
        timeSignatureDenominator = clampTimeSignatureValue(
            static_cast<int>(std::round(timeSigDenominatorLabel->getValue())));
        if (onTimeSignatureChange)
            onTimeSignatureChange(timeSignatureNumerator, timeSignatureDenominator);
    };
    addAndMakeVisible(*timeSigDenominatorLabel);

    // Auto grid toggle button (like SNAP button)
    autoGridButton = std::make_unique<TransportToggle<juce::TextButton>>(transport::kAutoGridCaption);
    autoGridButton->setColour(juce::TextButton::buttonColourId,
                              ActiveTheme::getColour(ActiveTheme::SURFACE).darker(0.2f));
    autoGridButton->setColour(juce::TextButton::buttonOnColourId,
                              ActiveTheme::getColour(ActiveTheme::ACCENT_MODULATION).darker(0.3f));
    autoGridButton->setColour(juce::TextButton::textColourOffId,
                              ActiveTheme::getColour(ActiveTheme::TEXT_SECONDARY));
    autoGridButton->setColour(juce::TextButton::textColourOnId, juce::Colours::white);
    autoGridButton->setConnectedEdges(
        juce::Button::ConnectedOnLeft | juce::Button::ConnectedOnRight |
        juce::Button::ConnectedOnTop | juce::Button::ConnectedOnBottom);
    autoGridButton->setWantsKeyboardFocus(false);
    autoGridButton->setClickingTogglesState(true);
    autoGridButton->setToggleState(isAutoGrid, juce::dontSendNotification);
    autoGridButton->setLookAndFeel(&magda::daw::ui::SmallButtonLookAndFeel::getInstance());
    autoGridButton->onClick = [this]() {
        isAutoGrid = autoGridButton->getToggleState();

        // When switching to manual, seed from last auto value if it was a valid note fraction
        if (!isAutoGrid) {
            if (!lastAutoWasBars && lastAutoDenominator > 0) {
                gridNumerator = lastAutoNumerator;
                gridDenominator = lastAutoDenominator;
            } else {
                gridNumerator = 1;
                gridDenominator = 4;
            }
            gridNumeratorLabel->setValue(static_cast<double>(gridNumerator),
                                         juce::dontSendNotification);
            gridDenominatorLabel->clearTextOverride();
            gridDenominatorLabel->setValue(static_cast<double>(gridDenominator),
                                           juce::dontSendNotification);
        }

        gridNumeratorLabel->setEnabled(!isAutoGrid);
        gridDenominatorLabel->setEnabled(!isAutoGrid);
        gridNumeratorLabel->setAlpha(isAutoGrid ? 0.4f : 1.0f);
        gridDenominatorLabel->setAlpha(isAutoGrid ? 0.4f : 1.0f);
        gridDivisionButton->setDivision(gridNumerator, gridDenominator);
        gridDivisionButton->setEnabled(!isAutoGrid);
        gridDivisionButton->setAlpha(isAutoGrid ? 0.8f : 1.0f);
        if (onGridQuantizeChange)
            onGridQuantizeChange(isAutoGrid, gridNumerator, gridDenominator);
    };
    autoGridButton->setTooltip("Auto grid: follow the zoom level");
    addAndMakeVisible(*autoGridButton);

    // Grid numerator (Integer format, range 1-32)
    gridNumeratorLabel =
        std::make_unique<DraggableValueLabel>(DraggableValueLabel::Format::Integer);
    gridNumeratorLabel->setTooltip("Grid numerator. Drag to change how many units each step spans.");
    gridNumeratorLabel->setRange(1.0, 128.0, 1.0);
    gridNumeratorLabel->setValue(static_cast<double>(gridNumerator), juce::dontSendNotification);
    gridNumeratorLabel->setTextColour(ActiveTheme::getColour(ActiveTheme::ACCENT_MODULATION));
    gridNumeratorLabel->setShowFillIndicator(false);
    gridNumeratorLabel->setFontSize(12.0f);
    gridNumeratorLabel->setDoubleClickResetsValue(true);
    gridNumeratorLabel->setDrawBorder(false);
    gridNumeratorLabel->setSnapToInteger(true);
    gridNumeratorLabel->setEnabled(!isAutoGrid);
    gridNumeratorLabel->setAlpha(isAutoGrid ? 0.4f : 1.0f);
    gridNumeratorLabel->onValueChange = [this]() {
        gridNumerator = static_cast<int>(std::round(gridNumeratorLabel->getValue()));
        if (!isAutoGrid && onGridQuantizeChange)
            onGridQuantizeChange(isAutoGrid, gridNumerator, gridDenominator);
    };
    addAndMakeVisible(*gridNumeratorLabel);

    // Grid slash label
    gridSlashLabel = std::make_unique<juce::Label>();
    gridSlashLabel->setText("/", juce::dontSendNotification);
    gridSlashLabel->setFont(FontManager::getInstance().getUIFont(12.0f));
    gridSlashLabel->setColour(juce::Label::textColourId,
                              ActiveTheme::getColour(ActiveTheme::TEXT_SECONDARY));
    gridSlashLabel->setColour(juce::Label::backgroundColourId, juce::Colours::transparentBlack);
    gridSlashLabel->setJustificationType(juce::Justification::centred);
    gridSlashLabel->setAlpha(isAutoGrid ? 0.4f : 1.0f);
    addAndMakeVisible(*gridSlashLabel);

    // Grid denominator (Integer format, constrained to powers of 2)
    gridDenominatorLabel =
        std::make_unique<DraggableValueLabel>(DraggableValueLabel::Format::Integer);
    gridDenominatorLabel->setTooltip("Grid denominator. Drag to change the note division.");
    gridDenominatorLabel->setRange(2.0, 32.0, 4.0);
    gridDenominatorLabel->setValue(static_cast<double>(gridDenominator),
                                   juce::dontSendNotification);
    gridDenominatorLabel->setTextColour(ActiveTheme::getColour(ActiveTheme::ACCENT_MODULATION));
    gridDenominatorLabel->setShowFillIndicator(false);
    gridDenominatorLabel->setFontSize(12.0f);
    gridDenominatorLabel->setDoubleClickResetsValue(true);
    gridDenominatorLabel->setDrawBorder(false);
    gridDenominatorLabel->setEnabled(!isAutoGrid);
    gridDenominatorLabel->setAlpha(isAutoGrid ? 0.4f : 1.0f);
    gridDenominatorLabel->onValueChange = [this]() {
        // Constrain to nearest allowed value (multiples of 2 and 3)
        static constexpr int allowed[] = {2, 3, 4, 6, 8, 12, 16, 24, 32};
        static constexpr int numAllowed = 9;
        int raw = static_cast<int>(std::round(gridDenominatorLabel->getValue()));
        int best = allowed[0];
        int bestDist = std::abs(raw - best);
        for (int i = 1; i < numAllowed; ++i) {
            int dist = std::abs(raw - allowed[i]);
            if (dist < bestDist) {
                bestDist = dist;
                best = allowed[i];
            }
        }
        gridDenominator = best;
        gridDenominatorLabel->setValue(static_cast<double>(gridDenominator),
                                       juce::dontSendNotification);
        if (!isAutoGrid && onGridQuantizeChange)
            onGridQuantizeChange(isAutoGrid, gridNumerator, gridDenominator);
    };
    addAndMakeVisible(*gridDenominatorLabel);

    gridDivisionButton = std::make_unique<daw::ui::GridDivisionButton>();
    gridDivisionButton->setTooltip("Choose a straight, dotted or triplet grid division");
    gridDivisionButton->setDivision(gridNumerator, gridDenominator);
    gridDivisionButton->setHorizontal(true);
    gridDivisionButton->onClick = [this]() {
        daw::ui::showGridDivisionMenu(
            *gridDivisionButton, gridNumerator, gridDenominator,
            [this](int numerator, int denominator) {
                const auto [num, den] = magda::grid::normaliseFraction(numerator, denominator);
                gridNumerator = num;
                gridDenominator = den;
                gridNumeratorLabel->setValue(num, juce::dontSendNotification);
                gridDenominatorLabel->setValue(den, juce::dontSendNotification);
                gridDivisionButton->setDivision(num, den);
                if (!isAutoGrid && onGridQuantizeChange)
                    onGridQuantizeChange(false, num, den);
            });
    };
    addAndMakeVisible(*gridDivisionButton);

    // Metronome button
    metronomeButton = std::make_unique<TransportToggle<SvgButton>>("Metronome", BinaryData::metronome_svg,
                                                  BinaryData::metronome_svgSize);
    styleTransportButton(*metronomeButton, ActiveTheme::ACCENT_PRIMARY);
    metronomeButton->setIconPadding(2.0f);
    metronomeButton->setNormalColor(juce::Colour(0xFFBCBCBC));
    metronomeButton->onClick = [this]() { toggleMetronome(); };
    metronomeButton->setTooltip("Metronome click");
    addAndMakeVisible(*metronomeButton);

    linkChip = std::make_unique<daw::ui::AbletonLinkChip>();
    linkChip->onClick = [this]() {
        auto& config = Config::getInstance();
        config.setAbletonLinkEnabled(!linkChip->isOn());
        config.save();
    };
    addAndMakeVisible(*linkChip);

    // Count-in button. Left-click opens the length menu; there is no toggle,
    // since "off" is one of the menu's own choices.
    countInButton = std::make_unique<SvgButton>("CountIn", BinaryData::record_circle_svg,
                                                BinaryData::record_circle_svgSize);
    styleTransportButton(*countInButton, ActiveTheme::ACCENT_PRIMARY, true);
    countInButton->onClick = [this]() { showCountInMenu(); };
    addAndMakeVisible(*countInButton);
    setCountInMode(countInMode_);

    // Snap button (text-based toggle)
    snapButton = std::make_unique<TransportToggle<juce::TextButton>>(transport::kSnapCaption);
    snapButton->setColour(juce::TextButton::buttonColourId,
                          ActiveTheme::getColour(ActiveTheme::SURFACE).darker(0.2f));
    snapButton->setColour(juce::TextButton::buttonOnColourId,
                          ActiveTheme::getColour(ActiveTheme::ACCENT_MODULATION).darker(0.3f));
    snapButton->setColour(juce::TextButton::textColourOffId,
                          ActiveTheme::getColour(ActiveTheme::TEXT_SECONDARY));
    snapButton->setColour(juce::TextButton::textColourOnId, juce::Colours::white);
    snapButton->setConnectedEdges(juce::Button::ConnectedOnLeft | juce::Button::ConnectedOnRight |
                                  juce::Button::ConnectedOnTop | juce::Button::ConnectedOnBottom);
    snapButton->setWantsKeyboardFocus(false);
    snapButton->setClickingTogglesState(true);
    snapButton->setToggleState(isSnapEnabled, juce::dontSendNotification);
    snapButton->setLookAndFeel(&magda::daw::ui::SmallButtonLookAndFeel::getInstance());
    snapButton->onClick = [this]() {
        isSnapEnabled = snapButton->getToggleState();
        if (onSnapToggle)
            onSnapToggle(isSnapEnabled);
    };
    snapButton->setTooltip("Snap edits to the grid");
    addAndMakeVisible(*snapButton);
}

void TransportPanel::setTransportEnabled(bool enabled) {
    playButton->setEnabled(enabled);
    stopButton->setEnabled(enabled);
    recordButton->setEnabled(enabled);
    pauseButton->setEnabled(enabled);
    homeButton->setEnabled(enabled);
    prevButton->setEnabled(enabled);
    nextButton->setEnabled(enabled);
    backToArrangementButton->setEnabled(enabled);
    punchInButton->setEnabled(enabled);
    punchOutButton->setEnabled(enabled);

    // Visual feedback - dim buttons when disabled
    float alpha = enabled ? 1.0f : 0.4f;
    playButton->setAlpha(alpha);
    stopButton->setAlpha(alpha);
    recordButton->setAlpha(alpha);
    pauseButton->setAlpha(alpha);
    homeButton->setAlpha(alpha);
    prevButton->setAlpha(alpha);
    nextButton->setAlpha(alpha);
    backToArrangementButton->setAlpha(alpha);
    punchInButton->setAlpha(alpha);
    punchOutButton->setAlpha(alpha);
}

void TransportPanel::styleTransportButton(SvgButton& button, ColourRole accentRole,
                                          bool activeGlyphUsesAccent) {
    const auto accentColor = ActiveTheme::getColour(accentRole);
    button.setActiveColor(accentColor);
    button.setPressedColor(accentColor);
    button.setHoverColor(ActiveTheme::getColour(ActiveTheme::TEXT_PRIMARY));
    button.setNormalColor(ActiveTheme::getColour(ActiveTheme::TEXT_SECONDARY));
    button.setIconPadding(0.0f);

    // Transport SVGs are geometry templates. Their stable source keys are
    // replaced at paint time; no active colour is stored in a second asset.
    button.setStateColourReplacement(juce::Colour(0xFF1A1A1A), ActiveTheme::TRANSPORT_TILE,
                                     accentRole);
    button.setStateColourReplacement(juce::Colour(0xFF444444), ActiveTheme::TRANSPORT_WELL_BORDER,
                                     accentRole);
    const auto activeGlyphRole = activeGlyphUsesAccent ? accentRole : ActiveTheme::TEXT_BRIGHT;
    button.setStateColourReplacement(juce::Colour(0xFFBCBCBC), ActiveTheme::TRANSPORT_GLYPH,
                                     activeGlyphRole);
    button.setStateColourReplacement(juce::Colour(0xFFB3B3B3), ActiveTheme::ICON_NEUTRAL,
                                     activeGlyphRole);
}

void TransportPanel::setAbletonLinkPhase(std::function<std::optional<double>()> barPhase) {
    linkChip->barPhase = std::move(barPhase);
}

void TransportPanel::setAbletonLinkWaiting(bool waiting) {
    linkChip->setWaiting(waiting);
    if (waiting) {
        playWaitBlink_.startTimer(daw::ui::AbletonLinkChip::kBlinkIntervalMs);
    } else {
        playWaitBlink_.stopTimer();
        playButton->setActive(isPlaying);
    }
}

void TransportPanel::setAbletonLink(bool enabled) {
    linkChip->setOn(enabled);
}

void TransportPanel::setPlayheadPosition(double positionInSeconds) {
    cachedPlayheadPosition = positionInSeconds;
    if (auto text = transport::clockText(positionInSeconds); text != clockText_) {
        clockText_ = text;
        repaint(layout_.clock);
    }

    // Convert seconds to beats
    double beats = (positionInSeconds * currentTempo) / 60.0;
    playheadPositionLabel->setValue(beats, juce::dontSendNotification);
    refitTimecodes();
}

void TransportPanel::setEditCursorPosition(double positionInSeconds) {
    cachedEditCursorPosition = positionInSeconds;

    double beats = (positionInSeconds * currentTempo) / 60.0;
    editCursorLabel->setValue(beats, juce::dontSendNotification);
}

void TransportPanel::setTimeSelection(double startTime, double endTime, bool hasSelection) {
    cachedSelectionStart = startTime;
    cachedSelectionEnd = endTime;
    cachedSelectionActive = hasSelection;

    if (hasSelection) {
        double startBeats = (startTime * currentTempo) / 60.0;
        double endBeats = (endTime * currentTempo) / 60.0;
        selectionStartLabel->setValue(startBeats, juce::dontSendNotification);
        selectionEndLabel->setValue(endBeats, juce::dontSendNotification);
    } else {
        selectionStartLabel->setValue(0.0, juce::dontSendNotification);
        selectionEndLabel->setValue(0.0, juce::dontSendNotification);
    }

    selectionStartLabel->setEnabled(hasSelection);
    selectionEndLabel->setEnabled(hasSelection);
    float alpha = hasSelection ? 1.0f : 0.5f;
    selectionStartLabel->setAlpha(alpha);
    selectionEndLabel->setAlpha(alpha);
    refitTimecodes();
}

void TransportPanel::setLoopRegion(double startTime, double endTime, bool loopEnabled) {
    cachedLoopStart = startTime;
    cachedLoopEnd = endTime;
    cachedLoopEnabled = loopEnabled;

    // Sync loop button state
    if (isLooping != loopEnabled) {
        isLooping = loopEnabled;
        loopButton->setActive(isLooping);
    }

    bool hasLoop = startTime >= 0 && endTime > startTime;
    if (hasLoop) {
        double startBeats = (startTime * currentTempo) / 60.0;
        double endBeats = (endTime * currentTempo) / 60.0;
        loopStartLabel->setValue(startBeats, juce::dontSendNotification);
        loopEndLabel->setValue(endBeats, juce::dontSendNotification);
    } else {
        loopStartLabel->setValue(0.0, juce::dontSendNotification);
        loopEndLabel->setValue(0.0, juce::dontSendNotification);
    }

    // Grey out when no valid loop region, green when active
    bool hasValidLoop = loopEnabled && hasLoop;
    auto colour = hasValidLoop ? ActiveTheme::getColour(ActiveTheme::ACCENT_POSITIVE)
                               : ActiveTheme::getColour(ActiveTheme::TRANSPORT_TEXT_DIM);
    loopStartLabel->setTextColour(colour);
    loopEndLabel->setTextColour(colour);
    refitTimecodes();
}

void TransportPanel::setPunchRegion(double startTime, double endTime, bool punchInEnabled,
                                    bool punchOutEnabled) {
    cachedPunchStart = startTime;
    cachedPunchEnd = endTime;
    cachedPunchInEnabled = punchInEnabled;
    cachedPunchOutEnabled = punchOutEnabled;

    // Sync punch button states independently
    if (isPunchInEnabled != punchInEnabled) {
        isPunchInEnabled = punchInEnabled;
        punchInButton->setActive(isPunchInEnabled);
    }
    if (isPunchOutEnabled != punchOutEnabled) {
        isPunchOutEnabled = punchOutEnabled;
        punchOutButton->setActive(isPunchOutEnabled);
    }

    refitTimecodes();
}

void TransportPanel::setTimeSignature(int numerator, int denominator) {
    timeSignatureNumerator = clampTimeSignatureValue(numerator);
    timeSignatureDenominator = clampTimeSignatureValue(denominator);

    // Update time signature display
    timeSigNumeratorLabel->setValue(static_cast<double>(timeSignatureNumerator),
                                    juce::dontSendNotification);
    timeSigDenominatorLabel->setValue(static_cast<double>(timeSignatureDenominator),
                                      juce::dontSendNotification);

    for (auto* label :
         {playheadPositionLabel.get(), editCursorLabel.get(), selectionStartLabel.get(),
          selectionEndLabel.get(), loopStartLabel.get(), loopEndLabel.get()})
        label->setTimeSignature(timeSignatureNumerator, timeSignatureDenominator);

    // Refresh all displays with new time signature
    setPlayheadPosition(cachedPlayheadPosition);
    setEditCursorPosition(cachedEditCursorPosition);
    setTimeSelection(cachedSelectionStart, cachedSelectionEnd, cachedSelectionActive);
    setLoopRegion(cachedLoopStart, cachedLoopEnd, cachedLoopEnabled);
    setPunchRegion(cachedPunchStart, cachedPunchEnd, cachedPunchInEnabled, cachedPunchOutEnabled);
    // The beat number's digits follow the numerator.
    resized();
}

void TransportPanel::setTempo(double bpm) {
    currentTempo = clampBpm(bpm);
    tempoLabel->setValue(currentTempo, juce::dontSendNotification);

    // Refresh all displays with new tempo
    setPlayheadPosition(cachedPlayheadPosition);
    setEditCursorPosition(cachedEditCursorPosition);
    setTimeSelection(cachedSelectionStart, cachedSelectionEnd, cachedSelectionActive);
    setLoopRegion(cachedLoopStart, cachedLoopEnd, cachedLoopEnabled);
    setPunchRegion(cachedPunchStart, cachedPunchEnd, cachedPunchInEnabled, cachedPunchOutEnabled);
}

void TransportPanel::setAutomationWriteEnabled(bool enabled) {
    if (isAutomationWriteEnabled != enabled) {
        isAutomationWriteEnabled = enabled;
        automationWriteButton->setActive(isAutomationWriteEnabled);
        updateAutomationWriteLabelVisibility();
    }
}

void TransportPanel::setLiveTempoDisplay(double bpm) {
    const double clamped = clampBpm(bpm);
    if (std::abs(tempoLabel->getValue() - clamped) < 0.01)
        return;
    tempoLabel->setValue(clamped, juce::dontSendNotification);
}

void TransportPanel::setQwertyKeyboardEnabled(bool enabled) {
    if (qwertyKeyboardButton)
        qwertyKeyboardButton->setActive(enabled);
}

void TransportPanel::setPlaybackState(bool playing) {
    if (isPlaying != playing) {
        DBG("[TransportPanel] setPlaybackState: " << (int)isPlaying << " -> " << (int)playing);
        isPlaying = playing;
        playButton->setActive(isPlaying);
    }
}

void TransportPanel::setRecordingState(bool recording) {
    if (isRecording != recording) {
        DBG("[TransportPanel] setRecordingState: " << (int)isRecording << " -> " << (int)recording);
        isRecording = recording;
        recordButton->setActive(isRecording);
    }
}

void TransportPanel::setGridQuantize(bool autoGrid, int numerator, int denominator, bool isBars) {
    isAutoGrid = autoGrid;
    gridNumerator = numerator;
    gridDenominator = denominator;

    if (autoGrid) {
        lastAutoNumerator = numerator;
        lastAutoDenominator = denominator;
        lastAutoWasBars = isBars;
    }

    autoGridButton->setToggleState(autoGrid, juce::dontSendNotification);
    gridNumeratorLabel->setValue(static_cast<double>(numerator), juce::dontSendNotification);

    if (isBars) {
        gridDenominatorLabel->setTextOverride("B");
    } else {
        gridDenominatorLabel->clearTextOverride();
        gridDenominatorLabel->setValue(static_cast<double>(denominator),
                                       juce::dontSendNotification);
    }

    // Enable/disable labels based on autoGrid state
    gridNumeratorLabel->setEnabled(!autoGrid);
    gridDenominatorLabel->setEnabled(!autoGrid);
    gridNumeratorLabel->setAlpha(autoGrid ? 0.4f : 1.0f);
    gridDenominatorLabel->setAlpha(autoGrid ? 0.4f : 1.0f);
    gridDivisionButton->setDivision(numerator, denominator);
    gridDivisionButton->setEnabled(!autoGrid);
    gridDivisionButton->setAlpha(autoGrid ? 0.8f : 1.0f);
}

void TransportPanel::setSnapEnabled(bool enabled) {
    if (isSnapEnabled != enabled) {
        isSnapEnabled = enabled;
        snapButton->setToggleState(enabled, juce::dontSendNotification);
    }
}

void TransportPanel::refitTimecodes() {
    const int digits = transport::timecodeBarDigits(
        {playheadPositionLabel->getValue(), (cachedPunchStart * currentTempo) / 60.0,
         (cachedPunchEnd * currentTempo) / 60.0, selectionStartLabel->getValue(),
         selectionEndLabel->getValue(), loopStartLabel->getValue(), loopEndLabel->getValue()},
        timeSignatureNumerator, timeSignatureDenominator);
    if (digits == timecodeBarDigits_)
        return;
    timecodeBarDigits_ = digits;
    resized();
}

void TransportPanel::setAnyTrackInSessionMode(bool anyInSession) {
    backToArrangementButton->setActive(anyInSession);
}

void TransportPanel::lookAndFeelChanged() {
    applyThemedLabelColours();
    // The children that cache a resolved font have to be handed the new one
    // before the bar is measured for it, or the layout would be sized for a
    // font those children are not drawing with. Then relayout: a look-and-feel
    // broadcast repaints but does not resize, and the section widths come from
    // the fonts now.
    applyThemedLabelFonts();
    if (overflowButton != nullptr)
        resized();
}

// The children that resolve a font at paint time (the timecode readouts, the
// grid division button, the AUTO/SNAP toggles) follow a font change on their
// own. These cache one, so they are handed it again here, at the sizes
// TransportTextWidths measures them at.
void TransportPanel::applyThemedLabelFonts() {
    if (overflowButton == nullptr)
        return;

    auto& fonts = FontManager::getInstance();
    cpuTitleLabel->setFont(fonts.getUIFont(transport::kCpuTitleFontSize));
    cpuValueLabel->setFont(fonts.getMonoFont(transport::kCpuValueFontSize));
    automationWriteLabel->setFont(fonts.getUIFont(transport::kBannerFontSize).boldened());

    // DraggableValueLabel resolves and caches on setFontSize, so re-setting the
    // same size is what re-fetches it from FontManager.
    tempoLabel->setFontSize(transport::kHeadlineFontSize);
    timeSigNumeratorLabel->setFontSize(transport::kHeadlineFontSize);
    timeSigDenominatorLabel->setFontSize(transport::kHeadlineFontSize);
}

void TransportPanel::applyThemedLabelColours() {
    // overflowButton is created last in the constructor, so its presence means
    // every child below exists. Guards against a look-and-feel change arriving
    // before construction finishes.
    if (overflowButton == nullptr)
        return;

    const auto accentBlue = ActiveTheme::getColour(ActiveTheme::ACCENT_PRIMARY);
    const auto accentOrange = ActiveTheme::getColour(ActiveTheme::ACCENT_ATTENTION);
    const auto secondary = ActiveTheme::getColour(ActiveTheme::TEXT_SECONDARY);

    // BPM readout.
    tempoLabel->setTextColour(accentOrange);

    // Bars/beats "measures" readouts.
    selectionStartLabel->setTextColour(accentBlue);
    selectionEndLabel->setTextColour(accentBlue);
    playheadPositionLabel->setTextColour(accentOrange);
    editCursorLabel->setTextColour(accentOrange);

    // Time-signature digits and the grid numerator/denominator/slash readouts.
    timeSigNumeratorLabel->setTextColour(ActiveTheme::getColour(ActiveTheme::TEXT_PRIMARY));
    timeSigDenominatorLabel->setTextColour(ActiveTheme::getColour(ActiveTheme::TEXT_PRIMARY));
    gridNumeratorLabel->setTextColour(ActiveTheme::getColour(ActiveTheme::ACCENT_MODULATION));
    gridDenominatorLabel->setTextColour(ActiveTheme::getColour(ActiveTheme::ACCENT_MODULATION));
    gridSlashLabel->setColour(juce::Label::textColourId, secondary);

    // Loop labels: green when a valid loop is active, dim otherwise (mirrors
    // setLoopRegion), recomputed from cached loop state.
    const bool hasValidLoop =
        cachedLoopEnabled && cachedLoopEnd > cachedLoopStart && cachedLoopStart >= 0.0;
    const auto loopColour = hasValidLoop ? ActiveTheme::getColour(ActiveTheme::ACCENT_POSITIVE)
                                         : ActiveTheme::getColour(ActiveTheme::TRANSPORT_TEXT_DIM);
    loopStartLabel->setTextColour(loopColour);
    loopEndLabel->setTextColour(loopColour);

    // Punch labels track their arm state and the active palette.

    cpuTitleLabel->setColour(juce::Label::textColourId,
                             ActiveTheme::getColour(ActiveTheme::TRANSPORT_TEXT_DIM));
    cpuValueLabel->setColour(juce::Label::textColourId, secondary);
    automationWriteLabel->setColour(juce::Label::textColourId,
                                    ActiveTheme::getColour(ActiveTheme::ACCENT_MODULATION));

    overflowButton->setNormalColor(ActiveTheme::getSecondaryTextColour());
    overflowButton->setActiveBackgroundColor(accentBlue.darker(0.6f));

    // AUTO/SNAP capture concrete colours at construction; re-apply them so a
    // live theme switch restyles the toggles instead of leaving the old
    // palette behind.
    applyToggleColours();

    repaint();
}

void TransportPanel::setCpuUsage(float usage) {
    float clamped = juce::jlimit(0.0f, 1.0f, usage);
    // Exponential moving average for stable display
    currentCpuUsage = currentCpuUsage * 0.7f + clamped * 0.3f;

    // Track peak with slow decay (resets after ~5 seconds of lower values)
    if (currentCpuUsage >= peakCpuUsage) {
        peakCpuUsage = currentCpuUsage;
        peakDecayCounter_ = 0;
    } else if (++peakDecayCounter_ > 10) {
        // ~5s at 500ms update interval
        peakCpuUsage = currentCpuUsage;
        peakDecayCounter_ = 0;
    }

    if (cpuValueLabel) {
        cpuValueLabel->setText(
            transport::cpuReadoutText(juce::roundToInt(currentCpuUsage * 100.0f)),
            juce::dontSendNotification);
    }
    updateCpuTooltip();
    repaint(layout_.cpu);
}

void TransportPanel::setCpuDeadline(float worstBlock) {
    cpuDeadline_.update(juce::jmax(worstBlock, 0.0f));
    updateCpuTooltip();
    repaint(layout_.cpu);
}

void TransportPanel::setXrunCount(int count) {
    currentXrunCount_ = count;
    updateCpuTooltip();
}

void TransportPanel::setAudioDeviceInfo(const juce::String& deviceName, double sampleRate,
                                        int bufferSize) {
    audioDeviceName_ = deviceName;
    audioSampleRate_ = sampleRate;
    audioBufferSize_ = bufferSize;
    updateCpuTooltip();
}

void TransportPanel::updateCpuTooltip() {
    juce::String tip;
    if (audioDeviceName_.isNotEmpty())
        tip << tr("transport.cpu.device") << ": " << audioDeviceName_ << "\n";
    if (audioSampleRate_ > 0)
        tip << tr("transport.cpu.sample_rate") << ": " << juce::String(audioSampleRate_ / 1000.0, 1)
            << " kHz\n";
    if (audioBufferSize_ > 0) {
        double latencyMs =
            (audioSampleRate_ > 0) ? (audioBufferSize_ / audioSampleRate_) * 1000.0 : 0.0;
        tip << tr("transport.cpu.buffer") << ": " << audioBufferSize_ << " samples";
        if (latencyMs > 0)
            tip << " (" << juce::String(latencyMs, 1) << " ms)";
        tip << "\n";
    }
    tip << tr("transport.cpu.cpu") << ": "
        << juce::String(juce::roundToInt(currentCpuUsage * 100.0f)) << "%";
    if (peakCpuUsage > currentCpuUsage + 0.02f)
        tip << " (" << tr("transport.cpu.peak") << " "
            << juce::String(juce::roundToInt(peakCpuUsage * 100.0f)) << "%)";
    if (cpuDeadline_.value() > 0.0f)
        tip << "\n"
            << tr("transport.cpu.slowest_block") << ": "
            << juce::String(juce::roundToInt(cpuDeadline_.value() * 100.0f)) << "% "
            << tr("transport.cpu.of_deadline");
    if (currentXrunCount_ > 0)
        tip << "\n" << tr("transport.cpu.xruns") << ": " << currentXrunCount_;
    tip = tip.trimEnd();

    if (tip == lastTooltip_)
        return;
    lastTooltip_ = tip;

    if (cpuTitleLabel)
        cpuTitleLabel->setTooltip(tip);
    if (cpuValueLabel)
        cpuValueLabel->setTooltip(tip);
}

void TransportPanel::setCapturePanelOpen(bool open) {
    captureButton->setActive(open);
}

void TransportPanel::mouseMove(const juce::MouseEvent& e) {
    setMouseCursor(transport::memorySwitch(layout_).contains(e.getPosition())
                       ? juce::MouseCursor::PointingHandCursor
                       : juce::MouseCursor::NormalCursor);
}

juce::String TransportPanel::getTooltip() {
    const auto mouse = getMouseXYRelative();
    if (!transport::memorySwitch(layout_).contains(mouse))
        return {};
    return memory_.capturing ? "Capturing what you play: click to stop, what you played stays"
                             : "Capture is off: click to turn on";
}

void TransportPanel::mouseDown(const juce::MouseEvent& e) {
    const auto onCpu = e.originalComponent == cpuTitleLabel.get() ||
                       e.originalComponent == cpuValueLabel.get() ||
                       (e.originalComponent == this && layout_.cpu.contains(e.getPosition()));
    if (onCpu && !e.mods.isPopupMenu()) {
        if (onCpuReadoutClicked)
            onCpuReadoutClicked();
    } else if (e.originalComponent == this &&
               transport::memorySwitch(layout_).contains(e.getPosition())) {
        auto& config = Config::getInstance();
        config.setCaptureEnabled(!config.getCaptureEnabled());
        config.save();
    } else if (e.originalComponent == punchInButton.get() ||
               e.originalComponent == punchOutButton.get()) {
        punchRightClicked_ = e.mods.isPopupMenu();
        if (punchRightClicked_)
            showPunchRangePopup();
    } else if (e.originalComponent == automationWriteButton.get() && e.mods.isRightButtonDown()) {
        showAutomationModeMenu();
    } else if (e.originalComponent == qwertyKeyboardButton.get() && e.mods.isRightButtonDown() &&
               qwertyKeyboard_ != nullptr) {
        // TODO: CallOutBox steals keyboard focus, which silences the
        // QwertyMidiKeyboard key listener while the popup is visible. The
        // popup's own setWantsKeyboardFocus(false) + addKeyListener(keyboard_)
        // don't restore routing â€” a proper fix probably needs a non-modal
        // floating window instead of a CallOutBox. For now the popup is
        // effectively a static layout reference; live key highlighting won't
        // update while it's open.
        auto popup = std::make_unique<QwertyKeyboardPopup>(*qwertyKeyboard_);
        auto area = qwertyKeyboardButton->getScreenBounds();
        juce::CallOutBox::launchAsynchronously(std::move(popup), area, nullptr);
    }
}

void TransportPanel::showCountInMenu() {
    juce::PopupMenu menu;
    // Without the header the list reads as a bare Off/1/2/1 Bar/2 Bars, which
    // is exactly what a metronome click-interval setting would offer.
    menu.addSectionHeader(tr("transport.count_in.header"));
    menu.addItem(1, tr("transport.count_in.off"), true, countInMode_ == 0);
    menu.addItem(5, tr("transport.count_in.1_beat"), true, countInMode_ == 4);
    menu.addItem(4, tr("transport.count_in.2_beats"), true, countInMode_ == 3);
    menu.addItem(2, tr("transport.count_in.1_bar"), true, countInMode_ == 1);
    menu.addItem(3, tr("transport.count_in.2_bars"), true, countInMode_ == 2);

    juce::Component::SafePointer<TransportPanel> safeThis(this);
    studio_icons::style(menu, [](int id) -> studio_icons::Mark {
        using G = studio_icons::Glyph;
        switch (id) {
            case 1:
                return {G::power};
            case 4:
            case 5:
                return {G::beat};
            default:
                return G::grid;
        }
    });
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(countInButton.get()),
                       [safeThis](int result) {
                           if (safeThis == nullptr || result <= 0)
                               return;
                           // Map menu item IDs to CountIn enum values
                           static constexpr int idToMode[] = {0, 0, 1, 2, 3, 4};
                           int mode = idToMode[result];
                           safeThis->setCountInMode(mode);
                           if (safeThis->onCountInModeChange)
                               safeThis->onCountInModeChange(mode);
                       });
}

void TransportPanel::setCountInMode(int mode) {
    countInMode_ = mode;
    if (countInButton) {
        countInButton->setActive(mode != 0);
        // Matches the metronome's resting dimness when off, full strength when
        // armed, so the two gutter icons sit at the same weight until one of
        // them has something to say.
        countInButton->setAlpha(mode != 0 ? 1.0f : 0.6f);
        countInButton->setTooltip(tr("transport.count_in.header") + ": " + countInModeLabel(mode));
    }
}

juce::String TransportPanel::countInModeLabel(int mode) {
    switch (mode) {
        case 1:
            return tr("transport.count_in.1_bar");
        case 2:
            return tr("transport.count_in.2_bars");
        case 3:
            return tr("transport.count_in.2_beats");
        case 4:
            return tr("transport.count_in.1_beat");
        default:
            return tr("transport.count_in.off");
    }
}

void TransportPanel::showAutomationModeMenu() {
    juce::PopupMenu menu;
    auto addModeItem = [&](int id, const juce::String& label, AutomationMode m) {
        menu.addItem(id, label, true, automationMode_ == m);
    };
    addModeItem(1, "Write", AutomationMode::Write);
    addModeItem(2, "Touch", AutomationMode::Touch);
    addModeItem(3, "Latch", AutomationMode::Latch);

    juce::Component::SafePointer<TransportPanel> safeThis(this);
    studio_icons::style(menu, [](int id) -> studio_icons::Mark {
        using G = studio_icons::Glyph;
        switch (id) {
            case 1:
                return {G::pen};
            case 2:
                return {G::automation};
            default:
                return G::pin;
        }
    });
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(automationWriteButton.get()),
                       [safeThis](int result) {
                           // The async callback can fire after the panel is destroyed (e.g. on
                           // window close); SafePointer guards against the dangling-this race.
                           auto* self = safeThis.getComponent();
                           if (self == nullptr || result <= 0)
                               return;
                           AutomationMode picked = AutomationMode::Write;
                           switch (result) {
                               case 1:
                                   picked = AutomationMode::Write;
                                   break;
                               case 2:
                                   picked = AutomationMode::Touch;
                                   break;
                               case 3:
                                   picked = AutomationMode::Latch;
                                   break;
                               default:
                                   return;
                           }
                           if (picked == self->automationMode_)
                               return;
                           self->automationMode_ = picked;
                           self->updateAutomationLabelText();
                           // Live-update the engine if currently armed; otherwise the choice
                           // becomes effective the next time the user arms.
                           if (self->isAutomationWriteEnabled)
                               self->emitCurrentAutomationMode();
                           self->repaint();
                       });
}

void TransportPanel::setAutomationMode(AutomationMode mode) {
    if (automationMode_ == mode)
        return;
    automationMode_ = mode;
    updateAutomationLabelText();
    repaint();
}

void TransportPanel::emitCurrentAutomationMode() {
    if (onAutomationModeChanged)
        onAutomationModeChanged(isAutomationWriteEnabled ? automationMode_ : AutomationMode::Off);
}

void TransportPanel::updateAutomationLabelText() {
    if (!automationWriteLabel)
        return;
    juce::String suffix;
    switch (automationMode_) {
        case AutomationMode::Write:
            suffix = "WRITE";
            break;
        case AutomationMode::Touch:
            suffix = "TOUCH";
            break;
        case AutomationMode::Latch:
            suffix = "LATCH";
            break;
        case AutomationMode::Off:
            suffix = "WRITE";
            break;  // shouldn't happen â€” Off implies disarmed
    }
    automationWriteLabel->setText("AUTOMATION " + suffix, juce::dontSendNotification);
}

}  // namespace magda
