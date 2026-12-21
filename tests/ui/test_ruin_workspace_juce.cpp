// SPDX-License-Identifier: GPL-3.0-or-later
#include "magda/daw/ui/components/timeline/TimelineComponent.hpp"
#include "magda/daw/ui/interaction/ArrangementHitTester.hpp"
#include "magda/daw/ui/layout/LayoutConfig.hpp"
#include "magda/daw/ui/themes/RuinInput.hpp"
#include "magda/daw/ui/themes/RuinPaint.hpp"

namespace {
namespace r = magda::ruin;

class RuinWorkspaceTest final : public juce::UnitTest {
  public:
    RuinWorkspaceTest() : UnitTest("Ruin workspace", "magda") {}

    void runTest() override {
        beginTest("Workspace, hidden rows and hit regions agree across resizes");
        const auto mode = juce::SystemStats::getEnvironmentVariable("MAGDA_RUIN", {});
        if (mode == "0" || mode == "1")
            expect(r::available() == (mode == "1"));
        std::array<r::Rect, 6> boxes{};
        const std::array<int, 6> sizes{48, 84, 0, 4, -1, 31};
        for (int width : {640, 1203, 1920, 3840, 640}) {
            const r::Rect area(9, 11, width, 800);
            bool laidOut = r::flow(area, r::Axis::column, sizes, boxes);
            expect(laidOut == r::available());
            if (!laidOut)
                continue;
            expect(boxes[2].isEmpty());
            expect(boxes[4] == r::Rect(9, 147, width, 633));
            expectEquals(boxes[5].getBottom(), area.getBottom());
            for (int i : {0, 1, 3, 4, 5}) {
                const auto& item = boxes[static_cast<size_t>(i)];
                expectEquals(r::hit(area, r::Axis::column, sizes, item.getPosition()), i);
                expectEquals(r::hit(area, r::Axis::column, sizes,
                                    {item.getRight() - 1, item.getBottom() - 1}),
                             i);
            }
            expectEquals(r::hit(area, r::Axis::column, sizes, {9, 811}), -1);
        }
        auto before = boxes;
        expect(!r::flow({0, 0, 8, 12}, r::Axis::column, sizes, boxes));
        expect(before == boxes);
        if (r::available()) {
            std::array<r::Rect, 3> slots{};
            const std::array<int, 3> row{-1, 24, 30};
            expect(r::flow({7, 8, 132, 26}, r::Axis::row, row, slots, 3));
            expect(slots[0] == r::Rect(7, 8, 72, 26));
            expectEquals(r::hit({7, 8, 132, 26}, r::Axis::row, row, {79, 14}, 3), -1);
            expectEquals(r::hit({7, 8, 132, 26}, r::Axis::row, row, {82, 14}, 3), 1);
        }

        beginTest("Notes and clips keep a move target between disjoint trim handles");
        for (int width : {1, 2, 3, 4, 8, 12, 15, 18, 120, 2000000}) {
            auto grips = r::grips(width, 6);
            expect(grips.at(width / 2) == r::Part::move);
            if (width >= 3) {
                expect(grips.at(0) == r::Part::start);
                expect(grips.at(width - 1) == r::Part::end);
            }
            expect(grips.at(grips.left) == r::Part::move);
            expect(grips.at(width - grips.right - 1) == r::Part::move);
            magda::interaction::ClipSnapshot snapshot{};
            snapshot.width = width;
            snapshot.height = 44;
            for (int x : {0, width / 2, width - 1}) {
                auto result = magda::interaction::clipHit(x, 3, snapshot);
                expect(result.onLeftEdge == (grips.at(x) == r::Part::start));
                expect(result.onRightEdge == (grips.at(x) == r::Part::end));
            }
        }

        beginTest("Folded and scrolled keyboard hit testing");
        for (int rows : {1, 7, 12, 34, 128}) {
            for (int y : {-1, 0, 7, 8, 95, 96, 143, 999, 1024})
                expectEquals(r::pitchRow(y, 8, rows), juce::jlimit(0, rows - 1, y / 8));
        }
        beginTest("Large editor tiles, live paint colours and alpha masks");
        juce::Image image(juce::Image::ARGB, 840, 280, true, juce::SoftwareImageType{});
        juce::Graphics g(image);
        r::surface(g, {0, 0, 840, 50}, r::Surface::panel, juce::Colour(0xff17283a),
                   juce::Colour(0xff85adca), 5);
        for (int x : {8, 72, 410, 832}) {
            expect(image.getPixelAt(x, 20) == juce::Colour(0xff17283a));
            expect(image.getPixelAt(x, 0).getBlue() > 120);
        }
        g.setFont(juce::FontOptions(17.f));
        for (int i = 0; i < 2; ++i) {
            const int y = 54 + i * 30;
            g.setColour(i == 0 ? juce::Colours::red : juce::Colours::lime);
            r::drawText(g, "Bells & Keys <Loop>", 12, y, 250, 28, juce::Justification::centredLeft);
            r::fillRoundedRectangle(g, {275.f, static_cast<float>(y), 120.f, 22.f}, 6.f);
            int count = 0;
            for (int py = y; py < y + 28; py++)
                for (int x = 12; x < 260; x++) {
                    auto c = image.getPixelAt(x, py);
                    if (c.getAlpha() > 80 && (i == 0 ? c.getRed() : c.getGreen()) > 180)
                        ++count;
                }
            expect(count > 60);
            expect(image.getPixelAt(300, y + 10) ==
                   (i == 0 ? juce::Colours::red : juce::Colours::lime));
            expect(image.getPixelAt(275, y).getAlpha() < 20);
        }
        beginTest("A reused Ruin canvas clears old content and survives recycling");
        if (r::available()) {
            juce::Image sample(juce::Image::ARGB, 24, 14, true, juce::SoftwareImageType{});
            juce::Graphics graphics(sample);
            for (int i = 0; i < 1050; ++i) {
                const auto expected = juce::Colour(0xff100000u + static_cast<juce::uint32>(i));
                if (!r::face(graphics, {0, 0, 24, 14}, expected, juce::Colours::transparentBlack,
                             2) ||
                    sample.getPixelAt(12, 7) != expected) {
                    expect(false, "Stale or missing frame at " + juce::String(i));
                    break;
                }
            }
            sample.clear(sample.getBounds());
            expect(r::face(graphics, {0, 0, 24, 14}, juce::Colours::transparentBlack,
                           juce::Colours::transparentBlack, 2));
            expectEquals(static_cast<int>(sample.getPixelAt(12, 7).getAlpha()), 0);
        }
        r::Controls controls;
        juce::ToggleButton toggle("Monitor");
        toggle.setSize(140, 30);
        toggle.setToggleState(true, juce::dontSendNotification);
        {
            juce::Graphics::ScopedSaveState state(g);
            g.setOrigin(460, 12);
            controls.drawToggleButton(g, toggle, true, false);
        }
        magda::TimelineComponent timeline;
        timeline.setSize(840, magda::LayoutConfig::getInstance().timeRulerHeight);
        timeline.setTimelineLength(120.0);
        timeline.setZoom(32.0);
        timeline.setLoopRegionBeats(4., 12.);
        timeline.setLoopEnabled(true);
        timeline.setTimeSelectionBeats(6., 16.);
        {
            juce::Graphics::ScopedSaveState state(g);
            g.setOrigin(0, 128);
            timeline.paintEntireComponent(g, false);
        }
        expect(image.getPixelAt(20, 136).getAlpha() > 200);
        if (mode == "1")
            expect(r::available());
        auto output = juce::SystemStats::getEnvironmentVariable("MAGDA_STUDIO_SNAPSHOTS", {});
        if (output.isNotEmpty()) {
            juce::FileOutputStream out(juce::File(output).getChildFile("ruin-workspace.png"));
            expect(out.setPosition(0) && out.truncate().wasOk());
            expect(juce::PNGImageFormat().writeImageToStream(image, out));
        }
    }
};
static RuinWorkspaceTest ruinWorkspaceTest;
}  // namespace

#if JUCE_WINDOWS && JUCE_64BIT
    #include "magda/daw/api/magda_api_live.hpp"
    #include "magda/daw/api/remote_model_bridge.hpp"
    #include "magda/daw/api/remote_service.hpp"
    #include "magda/daw/core/ClipManager.hpp"
    #include "magda/daw/core/TrackManager.hpp"
    #include "magda/daw/core/UndoManager.hpp"

namespace {
class RustDesktopTest final : public juce::UnitTest {
  public:
    RustDesktopTest() : UnitTest("Rust desktop", "magda") {}
    void runTest() override {
        using namespace magda;
        using namespace magda::remote;
        beginTest("The release DLL edits a disposable live model through the desktop command path");
        auto file = juce::File::getSpecialLocation(juce::File::currentExecutableFile)
                        .getSiblingFile("magda_frontend.dll");
        if (!file.existsAsFile() &&
            juce::SystemStats::getEnvironmentVariable("MAGDA_RUIN", {}) != "1")
            return;
        juce::DynamicLibrary dll(file.getFullPathName());
        auto create = reinterpret_cast<void* (*)(int)>(dll.getFunction("magda_ui_create"));
        auto destroy = reinterpret_cast<void (*)(void*)>(dll.getFunction("magda_ui_destroy"));
        auto send = reinterpret_cast<const char* (*)(void*, const char*)>(
            dll.getFunction("magda_ui_event"));
        auto pixels = reinterpret_cast<const uint8_t* (*)(void*, int, int)>(
            dll.getFunction("magda_ui_pixels"));
        if (!create || !destroy || !send || !pixels) {
            expect(false, "Missing Rust desktop ABI");
            return;
        }
        expect(create(0) == nullptr);
        std::unique_ptr<void, decltype(destroy)> ui(create(1), destroy);
        if (!ui) {
            expect(false);
            return;
        }
        MagdaApiLive api;
        RemoteApiService service(api);
        ModelChangeBridge bridge(service);
        RequestContext ctx;
        ctx.clientId = "local-workspace";
        ctx.transport = "desktop";
        ctx.scopes = allScopes();
        auto run = [&](const juce::String& op, const juce::var& args) {
            auto response = service.dispatchSync(op, args, ctx);
            expect(response.ok, op + " " + response.error.message);
            return response.result;
        };
        auto event = [&](const juce::String& input) {
            auto reply = send(ui.get(), input.toRawUTF8());
            expect(reply != nullptr);
            return reply ? juce::JSON::parse(juce::String::fromUTF8(reply)) : juce::var();
        };
        auto empty = juce::JSON::parse("{}");
        auto snapshot = [&] {
            juce::var frame(new juce::DynamicObject());
            auto& body = *frame.getDynamicObject();
            ctx.expectedRevision.reset();
            body.setProperty("kind", "snapshot");
            body.setProperty("revision", static_cast<juce::int64>(service.currentRevision()));
            body.setProperty("project", run("project.get", empty));
            body.setProperty("tracks", run("tracks.list", empty));
            body.setProperty("clips", run("clips.list", empty));
            body.setProperty("selection", run("selection.get", empty));
            body.setProperty("devices", run("devices.list", empty)["devices"]);
            body.setProperty("lanes", run("automation.listLanes", empty));
            body.setProperty("session", run("session.get", empty));
            event(juce::JSON::toString(frame, true));
        };
        auto gesture = [&](int x, int y, int offset, int clicks, const juce::String& op) {
            auto pointer = [&](juce::String type, int px) {
                return event("{\"kind\":\"" + type + "\",\"x\":" + juce::String(px) + ",\"y\":" +
                             juce::String(y) + ",\"count\":" + juce::String(clicks) + "}");
            };
            pointer("down", x);
            auto action = pointer("up", x + offset);
            expectEquals(action["op"].toString(), op);
            if (action["op"].toString() != op)
                return;
            ctx.expectedRevision =
                static_cast<Revision>(static_cast<juce::int64>(action["revision"]));
            run(op, action["args"]);
            snapshot();
        };
        TrackManager::getInstance().clearAllTracks();
        run("tracks.create", juce::JSON::parse(R"({"name":"Desktop","type":"audio"})"));
        snapshot();
        event(R"({"kind":"size","width":1280,"height":760})");
        expect(pixels(ui.get(), 1280, 760) != nullptr);
        expect(pixels(ui.get(), 1279, 760) == nullptr);
        gesture(24, 169, 0, 1, "tracks.update");
        gesture(258, 149, 0, 2, "clips.createMidi");
        gesture(286, 150, 24, 1, "clips.move");
        gesture(304, 150, 0, 2, "selection.set");
        gesture(126, 197, 0, 2, "clips.addMidiNote");
        auto clips = run("clips.list", empty);
        expectEquals(clips.size(), 1);
        if (clips.size() == 1) {
            expectEquals(static_cast<double>(clips[0]["startBeat"]), 3.);
            expectEquals(clips[0]["notes"].size(), 1);
        }
        expect(UndoManager::getInstance().canUndo());
        ClipManager::getInstance().clearAllClips();
        TrackManager::getInstance().clearAllTracks();
        UndoManager::getInstance().clearHistory();
    }
};
static RustDesktopTest rustDesktopTest;
}  // namespace
#endif
