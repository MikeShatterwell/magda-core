// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include <juce_gui_basics/juce_gui_basics.h>

#include <algorithm>
#include <cstdlib>
#include <vector>

#include "JuceTestStateGuard.hpp"
#include "magda/daw/core/ClipManager.hpp"
#include "magda/daw/core/SelectionManager.hpp"
#include "magda/daw/core/TrackManager.hpp"
#include "magda/daw/ui/components/clips/ClipComponent.hpp"
#include "magda/daw/ui/components/tracks/TrackContentPanel.hpp"

/**
 * Repaint invariance in the arrangement (#2026).
 *
 * A clip dragged or nudged across the timeline invalidates only the rectangle
 * it left behind. Painting that reads its geometry from g.getClipBounds() draws
 * its outlines around that damage instead of around the thing being drawn, so
 * every position the clip passed through kept a thin box — the lane border, the
 * clip outline, the rounded corners — and nothing ever repainted it away.
 *
 * The invariant: the damaged region decides WHETHER to paint, never WHAT. These
 * tests render each component whole, then again through a series of narrow
 * partial repaints, and require the two to match.
 */

using namespace magda;

namespace {

constexpr double testTempoBPM = 120.0;
constexpr double testZoomPixelsPerBeat = 40.0;
constexpr TrackId testTrackId = 1;
constexpr int stripWidth = 37;  // deliberately not a divisor of any component width

// The rasteriser rounds an alpha blend one level differently when a translucent
// fill is split across two clip regions, so the seam pixels land 1/255 apart.
// That is invisible, and nothing like the defects this guards: reverting the fix
// puts the worst channel 29, 36 and 168 levels out on the three cases below, so
// a tolerance here still catches every one of them by a wide margin.
constexpr int seamTolerance = 4;

/// Rendered with SoftwareImageType rather than the default NativeImageType: the
/// default goes through CoreGraphics on macOS and JUCE's own rasteriser on
/// Linux, which would leave the two platforms asserting on different renderers.
juce::Image blankRenderTarget(const juce::Component& component) {
    return juce::Image(juce::Image::ARGB, component.getWidth(), component.getHeight(), true,
                       juce::SoftwareImageType());
}

/// One repaint covering the whole component.
juce::Image renderWhole(juce::Component& component) {
    auto image = blankRenderTarget(component);
    juce::Graphics g(image);
    component.paintEntireComponent(g, false);
    return image;
}

/// The same pixels, reached through a series of narrow partial repaints — what
/// a clip moving across the arrangement leaves behind as damage.
juce::Image renderInStrips(juce::Component& component, int width) {
    auto image = blankRenderTarget(component);
    for (int x = 0; x < component.getWidth(); x += width) {
        juce::Graphics g(image);
        g.reduceClipRegion(juce::Rectangle<int>(x, 0, width, component.getHeight()));
        component.paintEntireComponent(g, false);
    }
    return image;
}

/// The largest single-channel gap between two renders of the same size.
int worstChannelDifference(const juce::Image& a, const juce::Image& b) {
    if (a.getWidth() != b.getWidth() || a.getHeight() != b.getHeight())
        return 255;

    int worst = 0;
    for (int y = 0; y < a.getHeight(); ++y) {
        for (int x = 0; x < a.getWidth(); ++x) {
            const auto p = a.getPixelAt(x, y);
            const auto q = b.getPixelAt(x, y);
            const int delta = juce::jmax(std::abs((int)p.getRed() - (int)q.getRed()),
                                         std::abs((int)p.getGreen() - (int)q.getGreen()),
                                         std::abs((int)p.getBlue() - (int)q.getBlue()),
                                         std::abs((int)p.getAlpha() - (int)q.getAlpha()));
            worst = juce::jmax(worst, delta);
        }
    }
    return worst;
}

/// A source path that cannot be read: a child of a directory nothing creates.
/// The test asserts it really is absent, because a file sitting there would
/// quietly swap the broken-file placeholder for a waveform that streams in
/// asynchronously, and the comparison would stop meaning anything.
juce::File missingSourceFile() {
    return juce::File::getSpecialLocation(juce::File::tempDirectory)
        .getChildFile("magda_repaint_invariance_no_such_dir")
        .getChildFile("missing_source.wav");
}

/// Records the areas its component invalidates. JUCE hands every repaint() of a
/// visible component to its cached image, so this sees them without a window.
struct RepaintRecorder : juce::CachedComponentImage {
    explicit RepaintRecorder(juce::Component& owner) : owner(owner) {}

    void paint(juce::Graphics&) override {}
    bool invalidateAll() override {
        areas.add(owner.getLocalBounds());
        return false;
    }
    bool invalidate(const juce::Rectangle<int>& area) override {
        areas.add(area);
        return false;
    }
    void releaseResources() override {}

    juce::Component& owner;
    juce::RectangleList<int> areas;
};

struct PaintFixture {
    TrackContentPanel panel;

    PaintFixture() {
        magda::test::resetJuceProjectState();
        panel.setSize(2000, 400);
        panel.setTempo(testTempoBPM);
        panel.setZoom(testZoomPixelsPerBeat);
    }

    ~PaintFixture() {
        magda::test::resetJuceProjectState();
    }
};

class RepaintInvarianceTests : public juce::UnitTest {
  public:
    RepaintInvarianceTests() : juce::UnitTest("Repaint invariance", "magda") {}

    void runTest() override {
        beginTest("A MIDI clip painted in strips matches a whole paint");
        {
            PaintFixture fixture;
            auto& cm = ClipManager::getInstance();
            const auto clipId =
                cm.createMidiClipBeats(testTrackId, 0.0, 4.0, ClipView::Arrangement);
            auto* clip = cm.getClip(clipId);
            for (double beat : {0.0, 0.5, 1.0, 1.5, 2.0})
                clip->midiNotes.push_back(MidiNote{60, 100, beat, 0.25});

            ClipComponent component(clipId, &fixture.panel);
            component.setBounds(0, 0, 400, 80);

            expect(worstChannelDifference(renderWhole(component),
                                          renderInStrips(component, stripWidth)) <= seamTolerance,
                   "the clip outline and corners must not follow the damaged region");
        }

        beginTest("An audio clip painted in strips matches a whole paint");
        {
            // Covers the broken-file placeholder too: it decides what it can
            // show from the width it is given, and a narrow strip drops its
            // label entirely.
            PaintFixture fixture;
            const auto source = missingSourceFile();
            expect(!source.exists(), "the placeholder needs a source that is genuinely unreadable");

            const auto clipId = ClipManager::getInstance().createAudioClipBeats(
                testTrackId, 8.0, 4.0, source.getFullPathName(), ClipView::Arrangement);

            ClipComponent component(clipId, &fixture.panel);
            component.setBounds(0, 0, 400, 80);

            expect(worstChannelDifference(renderWhole(component),
                                          renderInStrips(component, stripWidth)) <= seamTolerance,
                   "waveform-area content must not depend on the damaged region");
        }

        beginTest("A track lane painted in strips matches a whole paint");
        {
            // The ghost outlines in the report were the lane border: drawn
            // around the damaged rectangle, it boxed in the clip's old bounds.
            PaintFixture fixture;
            TrackManager::getInstance().createTrack("Lane", TrackType::Media);
            fixture.panel.tracksChanged();
            fixture.panel.setSize(400, 200);

            expect(worstChannelDifference(renderWhole(fixture.panel),
                                          renderInStrips(fixture.panel, stripWidth)) <=
                       seamTolerance,
                   "the lane border must be drawn on the lane, not on the damage");
        }

        beginTest("Overlap shading kept through a zoom matches a fresh rebuild");
        {
            // Zoom and scroll place the clips without recomputing the overlap ranges.
            PaintFixture fixture;
            const auto trackId = TrackManager::getInstance().createTrack("Lane", TrackType::Media);
            auto& cm = ClipManager::getInstance();
            const auto under = cm.createMidiClipBeats(trackId, 0.0, 8.0, ClipView::Arrangement);
            const auto over = cm.createMidiClipBeats(trackId, 8.0, 8.0, ClipView::Arrangement);
            // Creation shifts a new clip clear of the old one, so place the overlap directly.
            cm.getClip(over)->placement.startBeat = 4.0;
            cm.getClip(under)->overlapPlaysBoth = true;
            fixture.panel.setSize(1200, 200);
            fixture.panel.tracksChanged();

            fixture.panel.setZoom(testZoomPixelsPerBeat * 1.5);
            const auto zoomed = renderWhole(fixture.panel);
            expect(worstChannelDifference(zoomed, renderInStrips(fixture.panel, stripWidth)) <=
                       seamTolerance,
                   "the zoomed arrangement must not depend on the damaged region");

            fixture.panel.tracksChanged();
            expect(worstChannelDifference(zoomed, renderWhole(fixture.panel)) == 0,
                   "a zoom must keep the overlap ranges a rebuild would compute");

            for (auto* child : fixture.panel.getChildren())
                if (auto* clip = dynamic_cast<ClipComponent*>(child)) {
                    clip->setBothPlayRanges({});
                    clip->setShowThroughRanges({});
                }
            expect(worstChannelDifference(zoomed, renderWhole(fixture.panel)) > seamTolerance,
                   "the overlap must be drawn, or the comparison above proves nothing");
        }

        beginTest("A colour change on a selected lane paints the same in strips");
        {
            PaintFixture fixture;
            auto& tracks = TrackManager::getInstance();
            const auto trackId = tracks.createTrack("Lane", TrackType::Media);
            tracks.createTrack("Other", TrackType::Media);
            ClipManager::getInstance().createMidiClipBeats(trackId, 1.0, 4.0,
                                                           ClipView::Arrangement);
            fixture.panel.setSize(400, 200);
            fixture.panel.tracksChanged();
            SelectionManager::getInstance().selectTrack(trackId);

            tracks.setTrackColour(trackId, juce::Colours::orange);
            expect(worstChannelDifference(renderWhole(fixture.panel),
                                          renderInStrips(fixture.panel, stripWidth)) <=
                       seamTolerance,
                   "a recoloured lane must not depend on the damaged region");
        }

        beginTest("A track property change repaints only what the arrangement draws of it");
        {
            PaintFixture fixture;
            auto& tracks = TrackManager::getInstance();
            tracks.createTrack("Above", TrackType::Media);
            const auto trackId = tracks.createTrack("Lane", TrackType::Media);
            const auto aux = tracks.createTrack("Aux", TrackType::Aux);
            fixture.panel.setSize(400, 300);
            fixture.panel.tracksChanged();
            fixture.panel.setVisible(true);
            auto* recorder = new RepaintRecorder(fixture.panel);
            fixture.panel.setCachedComponentImage(recorder);  // the panel owns it
            recorder->areas.clear();

            const auto& laneIds = fixture.panel.getVisibleTrackIds();
            const auto lane =
                static_cast<int>(std::ranges::find(laneIds, trackId) - laneIds.begin());
            expect(lane > 0 && lane < static_cast<int>(laneIds.size()), "the lane has one above");
            const auto laneTop = fixture.panel.getTrackYPosition(lane);
            const auto laneBottom = fixture.panel.getTrackYPosition(lane + 1);

            tracks.setTrackVolume(trackId, 0.5f);
            tracks.setTrackPan(trackId, -0.5f);
            tracks.setTrackMuted(trackId, true);
            expect(recorder->areas.isEmpty(), "volume, pan and mute are not drawn in the lanes");

            tracks.setTrackColour(trackId, juce::Colours::orange);
            expect(!recorder->areas.isEmpty(), "a colour change repaints the lane");
            expect(recorder->areas.getBounds().getY() >= laneTop &&
                       recorder->areas.getBounds().getBottom() <= laneBottom,
                   "a colour change repaints only that lane");

            recorder->areas.clear();
            tracks.setTrackFrozen(trackId, true);
            expect(!recorder->areas.isEmpty() && recorder->areas.getBounds().getY() >= laneTop,
                   "freezing repaints the lane alone");

            recorder->areas.clear();
            std::vector<SendInfo> sends(1);
            sends.front().destTrackId = aux;
            expect(tracks.applyTrackSends(trackId, sends), "the send is accepted");
            expect(recorder->areas.containsRectangle(fixture.panel.getLocalBounds()),
                   "a new send destination repaints every automation header");

            recorder->areas.clear();
            tracks.setTrackName(trackId, "Renamed");
            expect(recorder->areas.containsRectangle(fixture.panel.getLocalBounds()),
                   "a rename repaints every automation header");

            fixture.panel.setCachedComponentImage(nullptr);
        }

        beginTest("Visible clip bounds only cover clips inside the area asked for");
        {
            PaintFixture fixture;
            const auto trackId = TrackManager::getInstance().createTrack("Lane", TrackType::Media);
            auto& cm = ClipManager::getInstance();
            cm.createMidiClipBeats(trackId, 0.0, 4.0, ClipView::Arrangement);    // x ~0-160
            cm.createMidiClipBeats(trackId, 20.0, 4.0, ClipView::Arrangement);   // x ~800-960
            fixture.panel.setSize(2000, 200);
            fixture.panel.tracksChanged();

            const int y = 20;
            const juce::Point<int> first{100, y}, second{880, y};
            const auto all = fixture.panel.getVisibleClipBounds(fixture.panel.getLocalBounds());
            expect(all.containsPoint(first) && all.containsPoint(second),
                   "the whole panel covers both clips");

            const juce::Rectangle<int> left{0, 0, 400, 200};
            const auto culled = fixture.panel.getVisibleClipBounds(left);
            expect(culled.containsPoint(first), "the clip inside the area is kept");
            expect(!culled.containsPoint(second), "the clip outside the area is dropped");
            for (const auto& rect : culled)
                expect(rect.intersects(left), "every rect returned meets the area");

            expect(fixture.panel.getVisibleClipBounds({400, 0, 200, 200}).isEmpty(),
                   "the gap between the clips holds no clip");
        }
    }
};

RepaintInvarianceTests repaintInvarianceTests;

}  // namespace
