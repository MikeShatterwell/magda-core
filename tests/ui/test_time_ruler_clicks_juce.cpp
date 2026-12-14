// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include <juce_gui_basics/juce_gui_basics.h>

#include <utility>
#include <vector>

#include "magda/daw/ui/components/timeline/TimeRuler.hpp"
#include "magda/daw/ui/components/timeline/TimelineComponent.hpp"
#include "magda/daw/ui/layout/LayoutConfig.hpp"

/**
 * The full-sized ruler: the lens area above the time ticks zooms, and a double-click there
 * fits the view to the loop or the clip. A click on the ticks moves the playhead and a
 * double-click on them places the edit cursor. Leaving the ticks upward keeps the tick zone
 * for a moment before the lens takes over (#3341).
 */

namespace {

juce::MouseEvent eventAt(juce::Component& c, int x, int y, juce::ModifierKeys mods, int clicks) {
    return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(),
                            juce::Point<float>(static_cast<float>(x), static_cast<float>(y)), mods,
                            0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &c, &c, juce::Time::getCurrentTime(),
                            juce::Point<float>(static_cast<float>(x), static_cast<float>(y)),
                            juce::Time::getCurrentTime(), clicks, false);
}

class TimeRulerClicksTest final : public juce::UnitTest {
  public:
    TimeRulerClicksTest() : juce::UnitTest("Time ruler clicks", "magda") {}

    void runTest() override {
        magda::TimeRuler ruler;
        ruler.setSize(400, 40);
        ruler.setTempo(120.0);
        ruler.setTimelineLength(60.0);
        ruler.setZoom(50.0);

        int playheadClicks = 0;
        int editCursorRequests = 0;
        ruler.onPlayheadPositionClicked = [&](double, bool) { ++playheadClicks; };
        ruler.onEditCursorRequested = [&](double, bool) { ++editCursorRequests; };
        std::vector<std::pair<double, double>> fits;
        ruler.onZoomToLoopRequested = [&](double start, double end) {
            fits.emplace_back(start, end);
        };

        const auto pressed = juce::ModifierKeys(juce::ModifierKeys::leftButtonModifier);
        const int lens = 4;
        const int ticks = ruler.getHeight() - 2;
        const auto click = [&](int y, int clicks) {
            ruler.mouseDown(eventAt(ruler, 120, y, pressed, clicks));
            ruler.mouseUp(eventAt(ruler, 120, y, pressed, clicks));
        };

        beginTest("A click in the lens area places nothing");
        click(lens, 1);
        expectEquals(playheadClicks, 0);
        expectEquals(editCursorRequests, 0);

        beginTest("A double-click in the lens area fits nothing without a clip");
        click(lens, 2);
        ruler.mouseDoubleClick(eventAt(ruler, 120, lens, pressed, 2));
        expectEquals(editCursorRequests, 0);
        expect(fits.empty());

        beginTest("A double-click in the lens area fits the clip, or its loop");
        ruler.setRelativeMode(true);
        ruler.setClipLength(8.0);
        ruler.mouseDoubleClick(eventAt(ruler, 300, lens, pressed, 2));
        ruler.setLoopRegion(1.0, 2.0, true, true);
        ruler.mouseDoubleClick(eventAt(ruler, 300, lens, pressed, 2));
        expectEquals(static_cast<int>(fits.size()), 2);
        if (fits.size() == 2) {
            expectWithinAbsoluteError(fits[0].second, 8.0, 1e-9);
            expectWithinAbsoluteError(fits[1].first, 1.0, 1e-9);
            expectWithinAbsoluteError(fits[1].second, 3.0, 1e-9);
        }
        expectEquals(editCursorRequests, 0);

        beginTest("A click on the time ticks moves the playhead");
        click(ticks, 1);
        expectEquals(playheadClicks, 1);
        expectEquals(editCursorRequests, 0);

        beginTest("A double-click on the time ticks places the edit cursor");
        click(ticks, 2);
        ruler.mouseDoubleClick(eventAt(ruler, 120, ticks, pressed, 2));
        expectEquals(editCursorRequests, 1);

        const auto move = [&](int y) {
            ruler.mouseMove(eventAt(ruler, 120, y, juce::ModifierKeys(), 0));
        };
        const auto iBeam = juce::MouseCursor(juce::MouseCursor::IBeamCursor);

        beginTest("Just after leaving the ticks, the area above still acts as the ticks");
        int placed = playheadClicks;
        move(ticks);
        move(lens);
        expect(ruler.getMouseCursor() == juce::MouseCursor::NormalCursor);
        click(lens, 1);
        expectEquals(playheadClicks, placed + 1);

        beginTest("Once the lens delay passes, a click above the ticks places nothing");
        placed = playheadClicks;
        juce::MessageManager::getInstance()->runDispatchLoopUntil(1000);
        click(lens, 1);
        expectEquals(playheadClicks, placed);

        beginTest("Coming in from above, the lens shows at once");
        ruler.mouseExit(eventAt(ruler, 120, lens, juce::ModifierKeys(), 0));
        move(lens);
        expect(ruler.getMouseCursor() != iBeam);
        click(lens, 1);
        expectEquals(playheadClicks, placed);

        beginTest("Arrangement bars and ticks scrub even when dragged through the range row");
        magda::TimelineComponent arrangement;
        const auto& layout = magda::LayoutConfig::getInstance();
        const int height = layout.timeRulerHeight;
        const int rangeY = height - layout.playheadRowHeight - layout.rangeRowHeight / 2;
        arrangement.setSize(800, height);
        arrangement.setTimelineLength(120);
        arrangement.setZoom(20);
        int seeks = 0, ranges = 0;
        double lastBeat = -1.0;
        arrangement.onPlayheadPositionBeatsChanged = [&](double beat, bool) {
            ++seeks;
            lastBeat = beat;
        };
        arrangement.onRulerTimeSelectionChanged = [&](double, double, bool) { ++ranges; };
        const auto drag = [&](int fromY, int toY) {
            arrangement.mouseDown(eventAt(arrangement, 60, fromY, pressed, 1));
            arrangement.mouseDrag(eventAt(arrangement, 260, toY, pressed, 1));
            arrangement.mouseUp(eventAt(arrangement, 260, toY, pressed, 1));
        };
        drag(0, rangeY);
        expectEquals(seeks, 2);
        const double target = lastBeat;
        expect(target > 0.0);
        drag(height - 2, 0);
        expectEquals(seeks, 4);
        expectWithinAbsoluteError(lastBeat, target, 1e-9);
        expectEquals(ranges, 0);
        drag(rangeY, height - 1);
        expectEquals(ranges, 1);
        expectEquals(seeks, 4);

        beginTest("Piano roll seeks immediately across the entire ruler and scrubs across rows");
        ruler.setCompact(true);
        ruler.setSize(400, 22);
        ruler.setLeftPadding(10);
        ruler.setScrollOffset(50);
        ruler.setGridResolution(0.5);
        ruler.setSnapEnabled(true);
        ruler.setLoopRegion(0, 0, false);
        double position = -1.0;
        ruler.onPlayheadPositionClicked = [&](double time, bool) {
            ++playheadClicks;
            position = time;
        };
        for (int y : {0, 10, 21}) {
            move(y);
            expect(ruler.getMouseCursor() == juce::MouseCursor::NormalCursor);
            placed = playheadClicks;
            ruler.mouseDown(eventAt(ruler, 120, y, pressed, 1));
            expectEquals(playheadClicks, placed + 1);
            expectWithinAbsoluteError(position, 1.5, 1e-9);
            ruler.mouseDrag(eventAt(ruler, 210, 30, pressed, 1));
            expectWithinAbsoluteError(position, 2.5, 1e-9);
            ruler.mouseUp(eventAt(ruler, 210, 30, pressed, 1));
            expectEquals(playheadClicks, placed + 2);
        }

        beginTest("Repeated seeks, diagonal drags and wheel scrubbing never zoom the piano roll");
        ruler.setClipLength(12.0);
        const auto oldFits = fits.size();
        int zoomCalls = 0;
        ruler.onZoomChanged = [&](double, double, int) { ++zoomCalls; };
        for (int y : {0, 9, 21}) {
            const auto down = eventAt(ruler, 120, y, pressed, 2);
            ruler.mouseDown(down);
            ruler.mouseDoubleClick(down);
            ruler.mouseDrag(eventAt(ruler, 130, -90, pressed, 2));
            expectWithinAbsoluteError(position, 1.75, 1e-9);
            ruler.mouseUp(eventAt(ruler, 130, -90, pressed, 2));
        }
        expect(fits.size() == oldFits);
        expectEquals(zoomCalls, 0);
        ruler.setPlayheadPosition(2.0);
        juce::MouseWheelDetails wheel{};
        wheel.deltaY = 0.1f;
        ruler.mouseWheelMove(eventAt(ruler, 120, 8, {}, 0), wheel);
        expectWithinAbsoluteError(position, 2.25, 1e-9);
        wheel.deltaY = -0.1f;
        ruler.mouseWheelMove(eventAt(ruler, 120, 8, {}, 0), wheel);
        expectWithinAbsoluteError(position, 1.75, 1e-9);

        beginTest("Alt bypasses snap and the visible loop handle leaves the ticks free");
        const auto alt = pressed.withFlags(juce::ModifierKeys::altModifier);
        ruler.mouseDown(eventAt(ruler, 123, 10, alt, 1));
        expectWithinAbsoluteError(position, 1.63, 1e-9);
        ruler.mouseUp(eventAt(ruler, 123, 10, alt, 1));
        ruler.setLoopRegion(1.6, 1.0, true);
        placed = playheadClicks;
        move(2);
        expect(ruler.getMouseCursor() == juce::MouseCursor::LeftRightResizeCursor);
        click(2, 1);
        expectEquals(playheadClicks, placed);
        move(15);
        expect(ruler.getMouseCursor() == juce::MouseCursor::NormalCursor);
        click(15, 1);
        expectEquals(playheadClicks, placed + 1);
    }
};

TimeRulerClicksTest timeRulerClicksTest;

}  // namespace
