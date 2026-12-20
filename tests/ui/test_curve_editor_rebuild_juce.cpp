// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include <juce_gui_basics/juce_gui_basics.h>

#include "JuceTestStateGuard.hpp"
#include "magda/daw/core/AutomationManager.hpp"
#include "magda/daw/core/TrackManager.hpp"
#include "magda/daw/ui/components/automation/AutomationCurveEditor.hpp"
#include "magda/daw/ui/components/common/curve/CurvePointComponent.hpp"

/**
 * A curve point released after a drag (crash of 2026-12-19)
 *
 * Releasing a dragged automation point commits the move. The model tells the
 * editor, and the editor rebuilds its point components there and then, inside
 * the released point's own onPointMoved callback. The rebuild used to destroy
 * that component, freeing the std::function still running, and the lambda then
 * cleared the editor's drag state through the freed capture: an access
 * violation in CurveEditorBase's onPointMoved lambda, seen in a large project
 * where the freed block was reused before the lambda returned.
 *
 * Pinned here: the component whose callback is running survives the rebuild
 * it caused, detached from the editor, and is deleted only once the message
 * loop has the event behind it.
 */

using namespace magda;

namespace {

CurvePointComponent* firstPointOf(juce::Component& editor) {
    for (auto* child : editor.getChildren())
        if (auto* point = dynamic_cast<CurvePointComponent*>(child))
            return point;
    return nullptr;
}

int pointCountOf(juce::Component& editor) {
    int count = 0;
    for (auto* child : editor.getChildren())
        if (dynamic_cast<CurvePointComponent*>(child) != nullptr)
            ++count;
    return count;
}

}  // namespace

class CurveEditorRebuildJuceTest final : public juce::UnitTest {
  public:
    CurveEditorRebuildJuceTest() : juce::UnitTest("Curve Editor Rebuild Tests", "magda") {}

    void runTest() override {
        beginTest("A released point outlives the rebuild its own move commits");
        magda::test::runWithCleanJuceState([this] {
            const auto trackId = TrackManager::getInstance().createTrack("Lane", TrackType::Media);
            AutomationTarget target;
            target.kind = ControlTarget::Kind::TrackVolume;
            target.devicePath = ChainNodePath::trackLevel(trackId);
            auto& automation = AutomationManager::getInstance();
            const auto laneId = automation.createLane(target, AutomationLaneType::Absolute);
            automation.addPoint(laneId, 0.0, 0.2);
            automation.addPoint(laneId, 4.0, 0.8);
            automation.addPoint(laneId, 8.0, 0.4);

            {
                AutomationCurveEditor editor(laneId);
                editor.setPixelsPerBeat(40.0);
                editor.setSize(800, 120);

                auto* point = firstPointOf(editor);
                expect(point != nullptr, "the editor shows the lane's points");
                if (point == nullptr)
                    return;
                expect(point->onPointMoved != nullptr);
                const auto shown = pointCountOf(editor);
                expect(shown >= 3);

                juce::Component::SafePointer<juce::Component> released(point);
                const auto pointId = point->getPointId();

                // What CurvePointComponent::mouseUp does after a drag.
                point->onPointMoved(pointId, 2.0, 0.6);

                expect(released != nullptr,
                       "the component whose callback is running must not be destroyed by the "
                       "rebuild that callback caused");
                if (released != nullptr)
                    expect(released->getParentComponent() == nullptr,
                           "the retired component no longer belongs to the editor");
                expectEquals(pointCountOf(editor), shown, "the rebuilt editor shows every point");

                const auto* lane = automation.getLane(laneId);
                expect(lane != nullptr);
                if (lane != nullptr) {
                    const auto moved =
                        std::ranges::find_if(lane->absolutePoints, [pointId](const auto& p) {
                            return static_cast<uint32_t>(p.id) == pointId;
                        });
                    expect(moved != lane->absolutePoints.end());
                    if (moved != lane->absolutePoints.end())
                        expectWithinAbsoluteError(moved->value, 0.6, 1e-6);
                }

                // A drag still under way when its component was retired ends quietly.
                if (released != nullptr) {
                    const auto mods = juce::ModifierKeys(juce::ModifierKeys::leftButtonModifier);
                    const juce::MouseEvent up(juce::Desktop::getInstance().getMainMouseSource(),
                                              {4.0f, 4.0f}, mods, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                              released.getComponent(), released.getComponent(),
                                              juce::Time::getCurrentTime(), {4.0f, 4.0f},
                                              juce::Time::getCurrentTime(), 1, true);
                    released->mouseDrag(up);
                    released->mouseUp(up);
                }

                magda::test::drainJuceAsyncWork();
                expect(released == nullptr,
                       "the retired component is deleted once the message loop reaches it");
            }
        });
    }
};

static CurveEditorRebuildJuceTest curveEditorRebuildJuceTest;
