// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include <juce_gui_basics/juce_gui_basics.h>

#include "magda/daw/core/ClipManager.hpp"
#include "magda/daw/core/TrackManager.hpp"
#include "magda/daw/ui/components/pianoroll/PianoRollGridComponent.hpp"
#include "magda/daw/ui/components/timeline/TimelineComponent.hpp"
#include "magda/daw/ui/layout/LayoutConfig.hpp"

namespace {

int getTimelinePaintHeight() {
    const auto& layout = magda::LayoutConfig::getInstance();
    return layout.chordRowHeight + layout.arrangementBarHeight + layout.timeRulerHeight + 48;
}

void paintVisibleSlice(magda::TimelineComponent& timeline, int scrollX) {
    constexpr int imageWidth = 1280;
    const int imageHeight = timeline.getHeight();

    juce::Image image{juce::Image::ARGB, imageWidth, imageHeight, true};
    juce::Graphics graphics{image};
    graphics.addTransform(juce::AffineTransform::translation(static_cast<float>(-scrollX), 0.0f));

    timeline.paint(graphics);
}

}  // namespace

class TimelineExtremeZoomPaintTest final : public juce::UnitTest {
  public:
    TimelineExtremeZoomPaintTest() : juce::UnitTest("Timeline Extreme Zoom Paint Tests", "magda") {}

    void runTest() override {
        beginTest("Paint visible slices of a very wide zoomed timeline");

        magda::TimelineComponent timeline;
        timeline.setTempo(120.0);
        timeline.setTimelineLength(600.0);
        timeline.setZoom(10000.0);
        timeline.setSize(10000000, getTimelinePaintHeight());
        timeline.addSectionBeats("Long section", 0.0, 1200.0, juce::Colours::blue);
        timeline.setLoopRegionBeats(0.0, 1200.0);
        timeline.setTimeSelectionBeats(120.0, 1080.0);

        paintVisibleSlice(timeline, 0);
        paintVisibleSlice(timeline, 5000000);

        expectGreaterThan(timeline.getWidth(), 1000000);

        testRulerRepaintFlags();
        testPianoRollPlayheadStrips();
    }

  private:
    void testRulerRepaintFlags() {
        beginTest("Ruler repaints on tempo changes but not on playhead ticks");

        magda::TimelineComponent timeline;
        timeline.setSize(800, getTimelinePaintHeight());
        timeline.setVisible(true);
        auto* counter = new RepaintCounter();
        timeline.setCachedComponentImage(counter);

        magda::TimelineState state;
        timeline.timelineStateChanged(state, magda::ChangeFlags::None);
        counter->reset();

        state.playhead.playbackPosition = 4.0;
        timeline.timelineStateChanged(state, magda::ChangeFlags::Playhead);
        expectEquals(counter->count(), 0);

        timeline.timelineStateChanged(state, magda::ChangeFlags::Tempo);
        expectGreaterThan(counter->count(), 0);

        counter->reset();
        state.tempo.bpm = 140.0;
        timeline.timelineStateChanged(state, magda::ChangeFlags::Playhead);
        expectGreaterThan(counter->count(), 0);

        counter->reset();
        timeline.timelineStateChanged(state, magda::ChangeFlags::Sections);
        timeline.timelineStateChanged(state, magda::ChangeFlags::Punch);
        expectEquals(counter->count(), 2);
    }

    void testPianoRollPlayheadStrips() {
        beginTest("Piano roll playhead ticks repaint only the strips the line leaves and enters");

        auto& clips = magda::ClipManager::getInstance();
        auto& tracks = magda::TrackManager::getInstance();
        const auto trackId = tracks.createTrack("Playhead strips", magda::TrackType::Media);
        const auto clipId = clips.createMidiClipBeats(trackId, 0.0, 16.0);
        {
            magda::PianoRollGridComponent grid;
            grid.setSize(800, 300);
            grid.setVisible(true);
            grid.setPixelsPerBeat(20.0);
            grid.setClip(clipId);
            auto* counter = new RepaintCounter();
            grid.setCachedComponentImage(counter);
            counter->reset();   // installing the image repaints once

            auto paintAndReset = [&] {
                juce::Image image{juce::Image::ARGB, grid.getWidth(), grid.getHeight(), true};
                juce::Graphics graphics{image};
                grid.paint(graphics);
                counter->reset();
            };
            auto stripCentre = [&](size_t i) { return counter->areas[i].getCentreX(); };

            grid.setPlayheadBeat(2.0);
            expectEquals(counter->all, 0);
            expectEquals(static_cast<int>(counter->areas.size()), 1);
            const int x2 = counter->areas.empty() ? -1 : stripCentre(0);
            if (!counter->areas.empty()) {
                expectEquals(counter->areas[0].getWidth(), 7);
                expectEquals(counter->areas[0].getHeight(), grid.getHeight());
            }
            paintAndReset();

            grid.setPlayheadBeat(2.01);
            expectEquals(counter->count(), 0, "Same pixel: nothing to repaint");

            grid.setPlayheadBeat(3.0);
            expectEquals(counter->all, 0);
            expectEquals(static_cast<int>(counter->areas.size()), 2);
            if (counter->areas.size() == 2) {
                expectEquals(stripCentre(0), x2);
                expectEquals(stripCentre(1), x2 + 20);
            }
            paintAndReset();

            // A zoom moves the line without a tick; the next tick repaints everything once.
            grid.setPixelsPerBeat(40.0);
            paintAndReset();
            grid.setPlayheadBeat(3.0);
            expectEquals(counter->all, 1);
            paintAndReset();
            grid.setPlayheadBeat(3.0);
            expectEquals(counter->count(), 0);

            grid.setPlayheadBeat(20.0);
            expectEquals(counter->all, 0);
            expectEquals(static_cast<int>(counter->areas.size()), 1, "Leaving the clip erases");
            if (counter->areas.size() == 1)
                expectEquals(stripCentre(0), x2 - 40 + 120);
        }
        clips.deleteClip(clipId);
        tracks.deleteTrack(trackId);
    }

    // Records the invalidations JUCE routes to a component's cached image on repaint().
    struct RepaintCounter final : juce::CachedComponentImage {
        int all = 0;
        std::vector<juce::Rectangle<int>> areas;
        int count() const {
            return all + static_cast<int>(areas.size());
        }
        void reset() {
            all = 0;
            areas.clear();
        }
        void paint(juce::Graphics&) override {}
        bool invalidateAll() override {
            ++all;
            return true;
        }
        bool invalidate(const juce::Rectangle<int>& area) override {
            areas.push_back(area);
            return true;
        }
        void releaseResources() override {}
    };
};

static TimelineExtremeZoomPaintTest timelineExtremeZoomPaintTest;
