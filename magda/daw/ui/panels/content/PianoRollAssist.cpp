// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include "../../themes/StudioIcons.hpp"
#include "PianoRollAssist.hpp"
#include "NoteReview.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdlib>
#include <memory>
#include <cmath>
#include <functional>
#include <vector>

#include "../../components/pianoroll/MidiEditorKey.hpp"
#include "../../utils/InvokeCommand.hpp"
#include "../../windows/CommandIDs.hpp"
#include "../TransportTextWidths.hpp"
#include "../../../../agents/ascend_code_bridge.hpp"
#include "AIChatConsoleContent.hpp"
#include "core/ClipManager.hpp"
#include "core/ClipOperations.hpp"
#include "core/Config.hpp"
#include "core/LLMClientProvider.hpp"
#include "ui/utils/AssistantProviders.hpp"
#include "core/MidiNoteCommands.hpp"
#include "core/SelectionManager.hpp"
#include "core/TrackManager.hpp"
#include "core/UndoManager.hpp"
#include "project/ProjectManager.hpp"

namespace magda::daw::ui::piano_assist {

namespace {

struct ScaleDef {
    const char* name;
    std::vector<int> steps;  // semitones above the root
    bool minorish;           // which seven-note scale its chords come from
};

const std::vector<ScaleDef>& scales() {
    static const std::vector<ScaleDef> all{
        {"Major", {0, 2, 4, 5, 7, 9, 11}, false},
        {"Natural Minor", {0, 2, 3, 5, 7, 8, 10}, true},
        {"Harmonic Minor", {0, 2, 3, 5, 7, 8, 11}, true},
        {"Dorian", {0, 2, 3, 5, 7, 9, 10}, true},
        {"Phrygian", {0, 1, 3, 5, 7, 8, 10}, true},
        {"Lydian", {0, 2, 4, 6, 7, 9, 11}, false},
        {"Mixolydian", {0, 2, 4, 5, 7, 9, 10}, false},
        {"Major Pentatonic", {0, 2, 4, 7, 9}, false},
        {"Minor Pentatonic", {0, 3, 5, 7, 10}, true},
        {"Blues", {0, 3, 5, 6, 7, 10}, true},
        {"Hirajoshi", {0, 2, 3, 7, 8}, true},
        {"In (Miyako-bushi)", {0, 1, 5, 7, 8}, true},
    };
    return all;
}

/// Session choice; -1 follows the song key's major/minor.
int chosenScale = -1;

struct Context {
    ClipInfo* clip = nullptr;
    ClipId clipId = INVALID_CLIP_ID;
    KeyScale key;
    const ScaleDef* scale = nullptr;
    double grid = 0.25;
    std::vector<size_t> targets;  // selected notes, or every note when none are selected
    bool hasSelection = false;
};

const ScaleDef& scaleFor(const KeyScale& key) {
    if (chosenScale >= 0 && chosenScale < static_cast<int>(scales().size()))
        return scales()[static_cast<size_t>(chosenScale)];
    return scales()[key.quality == 1 ? 1 : 0];
}

Context contextFor(ClipId clipId, double gridBeats) {
    Context c;
    c.clipId = clipId;
    c.clip = ClipManager::getInstance().getClip(clipId);
    c.key = MidiEditorKeyState::songKey();
    c.scale = &scaleFor(c.key);
    c.grid = gridBeats > 0.0 ? gridBeats : 0.25;
    if (c.clip == nullptr)
        return c;

    const auto& selection = SelectionManager::getInstance().getNoteSelection();
    if (selection.clipId == clipId)
        for (auto index : selection.noteIndices)
            if (index < c.clip->midiNotes.size())
                c.targets.push_back(index);
    c.hasSelection = !c.targets.empty();
    if (!c.hasSelection)
        for (size_t i = 0; i < c.clip->midiNotes.size(); ++i)
            if (!c.clip->midiNotes[i].keyswitch)
                c.targets.push_back(i);
    return c;
}

juce::String rootName(int root) {
    return transport::kKeyRootNames[static_cast<size_t>(juce::jlimit(0, 11, root))];
}

juce::String keyName(const Context& c) {
    return c.key.valid() ? rootName(c.key.root) + " " + c.scale->name : juce::String("no key");
}

bool inScale(const Context& c, int note) {
    const int pc = ((note - c.key.root) % 12 + 12) % 12;
    return std::find(c.scale->steps.begin(), c.scale->steps.end(), pc) != c.scale->steps.end();
}

/// Nearest scale pitch, the lower one on a tie.
int snapped(const Context& c, int note) {
    for (int distance = 0; distance < 12; ++distance) {
        if (inScale(c, note - distance))
            return note - distance;
        if (inScale(c, note + distance))
            return note + distance;
    }
    return note;
}

/// @p note moved by @p degrees scale steps, from its nearest scale pitch.
int stepped(const Context& c, int note, int degrees) {
    int result = snapped(c, note);
    const int direction = degrees > 0 ? 1 : -1;
    for (int left = std::abs(degrees); left > 0; --left) {
        do
            result += direction;
        while (!inScale(c, result) && result > 0 && result < 127);
    }
    return juce::jlimit(0, 127, result);
}

/// The seven-note scale chords are stacked from.
std::vector<int> chordScale(const Context& c) {
    if (c.scale->steps.size() == 7)
        return c.scale->steps;
    return scales()[c.scale->minorish ? 1 : 0].steps;
}

/// Root-position chord on @p degree (0-based), around middle C.
std::vector<int> diatonicChord(const Context& c, int degree, int voices) {
    const auto steps = chordScale(c);
    int base = 48 + c.key.root;
    if (base > 54)
        base -= 12;
    std::vector<int> notes;
    for (int voice = 0; voice < voices; ++voice) {
        const int index = degree + voice * 2;
        notes.push_back(base + steps[static_cast<size_t>(index % 7)] + 12 * (index / 7));
    }
    return notes;
}

/// Bar line after the last note, or the clip's start when it has none or no room is left.
double insertBeat(const Context& c, double needed) {
    const auto range = ClipOperations::getMidiVisibleRange(*c.clip);
    const double bar = ProjectManager::getInstance().getCurrentProjectInfo().beatsPerBar();
    double last = range.startBeat;
    for (const auto& note : c.clip->midiNotes)
        if (!note.keyswitch)
            last = std::max(last, note.startBeat + note.lengthBeats);
    const double start = bar > 0.0 ? std::ceil((last - 1.0e-6) / bar) * bar : last;
    return start + needed <= range.endBeat() + 1.0e-6 ? start : range.startBeat;
}

void addNotes(const Context& c, std::vector<MidiNote> notes, const juce::String& description) {
    const auto range = ClipOperations::getMidiVisibleRange(*c.clip);
    std::erase_if(notes, [&range](const MidiNote& note) {
        return note.startBeat + note.lengthBeats > range.endBeat() + 1.0e-6 ||
               note.noteNumber < 0 || note.noteNumber > 127;
    });
    if (notes.empty())
        return;
    UndoManager::getInstance().executeCommand(
        std::make_unique<AddMultipleMidiNotesCommand>(c.clipId, std::move(notes), description));
}

void moveTargets(const Context& c, const std::function<int(int)>& pitch) {
    std::vector<MoveMultipleMidiNotesCommand::NoteMove> moves;
    for (auto index : c.targets) {
        const auto& note = c.clip->midiNotes[index];
        const int moved = pitch(note.noteNumber);
        if (moved != note.noteNumber)
            moves.push_back({index, note.startBeat, moved});
    }
    if (!moves.empty())
        UndoManager::getInstance().executeCommand(
            std::make_unique<MoveMultipleMidiNotesCommand>(c.clipId, std::move(moves)));
}

void harmonise(const Context& c, int degrees) {
    std::vector<MidiNote> added;
    for (auto index : c.targets) {
        const auto& source = c.clip->midiNotes[index];
        MidiNote note;
        note.noteNumber = stepped(c, source.noteNumber, degrees);
        note.velocity = juce::jmax(1, source.velocity - 12);
        note.startBeat = source.startBeat;
        note.lengthBeats = source.lengthBeats;
        added.push_back(note);
    }
    addNotes(c, std::move(added), "Harmonise Notes");
}

void insertRun(const Context& c, bool ascending) {
    const auto& steps = c.scale->steps;
    const int count = static_cast<int>(steps.size()) + 1;
    const double start = insertBeat(c, c.grid * count);
    int base = 60 + c.key.root;
    if (base > 66)
        base -= 12;
    std::vector<MidiNote> notes;
    for (int i = 0; i < count; ++i) {
        const int degree = ascending ? i : count - 1 - i;
        MidiNote note;
        note.noteNumber =
            base + (degree == count - 1 ? 12 : steps[static_cast<size_t>(degree)]);
        note.velocity = 96;
        note.startBeat = start + c.grid * i;
        note.lengthBeats = c.grid;
        notes.push_back(note);
    }
    addNotes(c, std::move(notes), "Insert Scale Run");
}

void insertChords(const Context& c, const std::vector<int>& degrees, int voices) {
    const double bar = ProjectManager::getInstance().getCurrentProjectInfo().beatsPerBar();
    const double start = insertBeat(c, bar * static_cast<double>(degrees.size()));
    std::vector<MidiNote> notes;
    for (size_t i = 0; i < degrees.size(); ++i)
        for (int pitch : diatonicChord(c, degrees[i], voices)) {
            MidiNote note;
            note.noteNumber = pitch;
            note.velocity = 92;
            note.startBeat = start + bar * static_cast<double>(i);
            note.lengthBeats = bar;
            notes.push_back(note);
        }
    addNotes(c, std::move(notes), degrees.size() > 1 ? "Insert Progression" : "Insert Chord");
}

/// Krumhansl-Schmuckler: correlate the clip's pitch-class weights with each key profile.
void detectKey(const Context& c) {
    static constexpr std::array<double, 12> major{6.35, 2.23, 3.48, 2.33, 4.38, 4.09,
                                                  2.52, 5.19, 2.39, 3.66, 2.29, 2.88};
    static constexpr std::array<double, 12> minor{6.33, 2.68, 3.52, 5.38, 2.60, 3.53,
                                                  2.54, 4.75, 3.98, 2.69, 3.34, 3.17};
    std::array<double, 12> weights{};
    for (const auto& note : c.clip->midiNotes)
        if (!note.keyswitch)
            weights[static_cast<size_t>(((note.noteNumber % 12) + 12) % 12)] += note.lengthBeats;

    auto score = [&weights](const std::array<double, 12>& profile, int root) {
        double meanW = 0.0, meanP = 0.0;
        for (int i = 0; i < 12; ++i) {
            meanW += weights[static_cast<size_t>(i)] / 12.0;
            meanP += profile[static_cast<size_t>(i)] / 12.0;
        }
        double top = 0.0, lowW = 0.0, lowP = 0.0;
        for (int i = 0; i < 12; ++i) {
            const double w = weights[static_cast<size_t>((i + root) % 12)] - meanW;
            const double p = profile[static_cast<size_t>(i)] - meanP;
            top += w * p;
            lowW += w * w;
            lowP += p * p;
        }
        return lowW > 0.0 ? top / std::sqrt(lowW * lowP) : -1.0;
    };

    int bestRoot = -1, bestQuality = 0;
    double best = -1.0;
    for (int root = 0; root < 12; ++root)
        for (int quality = 0; quality < 2; ++quality) {
            const double value = score(quality == 0 ? major : minor, root);
            if (value > best) {
                best = value;
                bestRoot = root;
                bestQuality = quality;
            }
        }
    if (bestRoot >= 0) {
        chosenScale = -1;
        ProjectManager::getInstance().setKey(bestRoot, bestQuality);
    }
}

juce::String roman(const Context& c, int degree, int voices) {
    static constexpr std::array<const char*, 7> numerals{"I", "II", "III", "IV", "V", "VI", "VII"};
    const auto chord = diatonicChord(c, degree, 3);
    const int third = chord[1] - chord[0];
    const int fifth = chord[2] - chord[0];
    juce::String text = numerals[static_cast<size_t>(degree)];
    if (third == 3)
        text = text.toLowerCase();
    if (fifth == 6)
        text << juce::String::charToString(0x00B0);
    else if (fifth == 8)
        text << "+";
    if (voices == 4)
        text << "7";
    return text + "  (" + rootName(chord[0] % 12) + (third == 3 ? "m" : "") + ")";
}

struct Progression {
    const char* name;
    std::vector<int> degrees;
};

const std::vector<Progression>& progressions(bool minorish) {
    static const std::vector<Progression> major{
        {"I - V - vi - IV", {0, 4, 5, 3}},  {"I - IV - V - I", {0, 3, 4, 0}},
        {"ii - V - I", {1, 4, 0}},          {"vi - IV - I - V", {5, 3, 0, 4}},
        {"I - vi - IV - V", {0, 5, 3, 4}},
    };
    static const std::vector<Progression> minor{
        {"i - VI - III - VII", {0, 5, 2, 6}}, {"i - iv - v - i", {0, 3, 4, 0}},
        {"i - VII - VI - VII", {0, 6, 5, 6}}, {"i - VI - iv - v", {0, 5, 3, 4}},
        {"ii - v - i", {1, 4, 0}},
    };
    return minorish ? minor : major;
}

/// What the agent needs to read and write this clip without asking.
juce::String clipBrief(const Context& c) {
    const auto& project = ProjectManager::getInstance().getCurrentProjectInfo();
    const auto range = ClipOperations::getMidiVisibleRange(*c.clip);
    const auto* track = TrackManager::getInstance().getTrack(c.clip->trackId);

    int low = 127, high = 0, count = 0;
    for (const auto& note : c.clip->midiNotes)
        if (!note.keyswitch) {
            low = std::min(low, note.noteNumber);
            high = std::max(high, note.noteNumber);
            ++count;
        }

    juce::String brief;
    brief << "Piano roll request from MAGDA. MIDI clip id " << c.clipId << " on track "
          << c.clip->trackId;
    if (track != nullptr)
        brief << " (\"" << track->name << "\")";
    brief << ". Clip beats run " << juce::String(range.startBeat, 2) << " to "
          << juce::String(range.endBeat(), 2) << " (beat 0 is the clip's start), "
          << project.timeSignatureNumerator << "/" << project.timeSignatureDenominator << " at "
          << juce::String(project.tempo, 1) << " BPM, grid " << juce::String(c.grid, 4)
          << " beats. Key: " << keyName(c);
    if (c.key.valid()) {
        brief << " (pitch classes";
        for (int step : c.scale->steps)
            brief << " " << rootName((c.key.root + step) % 12);
        brief << ")";
    }
    brief << ". The clip holds " << count << " notes";
    if (count > 0)
        brief << ", MIDI " << low << " to " << high;
    brief << ".";

    if (c.hasSelection) {
        double first = 1.0e9, last = 0.0;
        for (auto index : c.targets) {
            const auto& note = c.clip->midiNotes[index];
            first = std::min(first, note.startBeat);
            last = std::max(last, note.startBeat + note.lengthBeats);
        }
        brief << " " << static_cast<int>(c.targets.size()) << " notes are selected, beats "
              << juce::String(first, 2) << " to " << juce::String(last, 2) << ".";
    }

    brief << "\nRead the notes with clips.listMidiEvents {clipId}. Write with clips.addMidiEvents "
             "(events of {type:\"note\", note, velocity, beat, lengthBeats}; beat + lengthBeats "
             "must stay inside the clip), clips.updateMidiEvents or clips.deleteMidiEvents. Each "
             "call is one undo step for the user. Keep the notes already there unless the request "
             "says otherwise, stay in the key, vary velocity and timing so it does not sound "
             "programmed, and reply with one or two sentences on what you wrote.\n\nRequest: ";
    return brief;
}

void sendToAi(juce::Component& anchor, const Context& c, const juce::String& request) {
    invokeAppCommand(anchor, CommandIDs::showAIChat);
    const juce::String shown = "Piano roll: " + request;
    const juce::String builtin = "@piano " + request + " (key: " + keyName(c) + ")";
    AIChatConsoleContent::submitExternal(shown, clipBrief(c) + request, builtin);
}

/// One note request runs at a time; the toolbar button lights while it does.
std::atomic<bool> assistBusy{false};
/// Bumped by each request and by Cancel; a reply from an older one is dropped.
std::atomic<int> assistGeneration{0};
std::function<void(bool)> busyChanged;
juce::String lastRequest;
juce::String lastAnswer;
struct AuditionTake {
    std::vector<MidiNote> notes;
    juce::String label;
    bool replace;
};
struct TakeBank {
    std::uint64_t project=0;
    ClipId clip=INVALID_CLIP_ID;
    std::vector<MidiNote> snapshot;
    std::vector<size_t> indices;
    std::vector<AuditionTake> takes;
    bool matches(const ClipInfo& c) const{
        return project==ProjectManager::getInstance().getProjectGeneration()&&clip==c.id&&snapshot==c.midiNotes;
    }
};
TakeBank bank;
ClipId lastRequestClip=INVALID_CLIP_ID;
std::uint64_t lastRequestProject=0;
const char* const kAiUndoPrefix = "AI: ";
const char* const kAscend = "ascend";

/// A model the note assist can call: an LLM provider id with a model, or the Ascend Code agent.
struct Backend {
    std::string provider;  // empty: nothing is set up, so the console's built-in agent answers
    std::string model;
};

const auto& modelChoices() {
    return assistant::noteChoices();
}

bool hasKey(const std::string& llmProvider) {
    if (!Config::getInstance().getAICredential(llmProvider).empty())
        return true;
    const char* env = std::getenv(llmProvider == provider::ANTHROPIC ? "ANTHROPIC_API_KEY"
                                                                     : "OPENAI_API_KEY");
    return env != nullptr && *env != 0;
}

/** @brief The chosen backend, or on "auto" the fastest one that is set up. */
Backend resolveBackend() {
    const auto& config = Config::getInstance();
    if (config.getPianoAssistProvider() != "auto")
        return {config.getPianoAssistProvider(), config.getPianoAssistModel()};
    if (hasKey(provider::ANTHROPIC))
        return {provider::ANTHROPIC, "claude-haiku-5-5"};
    if (hasKey(provider::OPENAI_CHAT))
        return {provider::OPENAI_CHAT, model::GPT_5_4_MINI};
    if (config.getAscendCode().enabled)
        return {kAscend, ""};
    return {};
}

juce::String backendName(const Backend& backend) {
    if (backend.provider.empty())
        return "built-in agent";
    if (backend.provider == kAscend) {
        const auto& route = Config::getInstance().getAscendCode();
        return assistant::name(route.provider) + " / " + assistant::modelName(route.assistModel);
    }
    for (const auto& choice : modelChoices())
        if (backend.provider == choice.provider &&
            (backend.provider == kAscend || backend.model == choice.model))
            return choice.label;
    return juce::String(backend.model);
}

void askApiKey(const std::string& llmProvider) {
    const juce::String who = llmProvider == provider::ANTHROPIC ? "Anthropic" : "OpenAI";
    auto* window = new juce::AlertWindow(who + " API key",
                                         "Saved with MAGDA's other AI credentials in its config "
                                         "file on this computer.",
                                         juce::MessageBoxIconType::NoIcon);
    window->addTextEditor("key", "", "API key", true);
    window->addButton("Save", 1, juce::KeyPress(juce::KeyPress::returnKey));
    window->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
    window->enterModalState(true,
                            juce::ModalCallbackFunction::create([window, llmProvider](int ok) {
                                const auto key = window->getTextEditorContents("key").trim();
                                if (ok != 1 || key.isEmpty())
                                    return;
                                auto& config = Config::getInstance();
                                config.setAICredential(llmProvider, key.toStdString());
                                config.save();
                            }),
                            true);
}

void chooseBackend(const Backend& backend) {
    auto& config = Config::getInstance();
    config.setPianoAssist(backend.provider, backend.model);
    config.save();
    if (backend.provider != kAscend && backend.provider != "auto" && !hasKey(backend.provider))
        askApiKey(backend.provider);
}

void askOtherModel() {
    auto* window = new juce::AlertWindow("Other model",
                                         "Any model id your Anthropic or OpenAI key can use.",
                                         juce::MessageBoxIconType::NoIcon);
    window->addComboBox("provider", {"Anthropic", "OpenAI"}, "Provider");
    window->addTextEditor("model", "", "Model id");
    window->addButton("Use", 1, juce::KeyPress(juce::KeyPress::returnKey));
    window->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
    window->enterModalState(
        true, juce::ModalCallbackFunction::create([window](int ok) {
            const auto id = window->getTextEditorContents("model").trim();
            if (ok != 1 || id.isEmpty())
                return;
            const bool anthropic = window->getComboBoxComponent("provider")->getSelectedItemIndex() == 0;
            chooseBackend({anthropic ? provider::ANTHROPIC : provider::OPENAI_CHAT, id.toStdString()});
        }),
        true);
}

juce::var noteSchema() {
    return llm::Schema::object(
        {{"mode", llm::Schema::oneOf({"add", "replace"})},
         {"notes", llm::Schema::array(llm::Schema::array(llm::Schema::number()))},
         {"summary", llm::Schema::string()}});
}

void setBusy(bool busy) {
    assistBusy = busy;
    if (busyChanged)
        busyChanged(busy);
}

juce::String noteList(const Context& c, bool targets) {
    juce::String list;
    int written = 0;
    for (size_t i = 0; i < c.clip->midiNotes.size() && written < 400; ++i) {
        const auto& note = c.clip->midiNotes[i];
        const bool isTarget = std::ranges::find(c.targets, i) != c.targets.end();
        if (note.keyswitch || isTarget != targets)
            continue;
        list << (written++ > 0 ? "," : "") << "[" << note.noteNumber << ","
             << juce::String(note.startBeat, 3) << "," << juce::String(note.lengthBeats, 3) << ","
             << note.velocity << "]";
    }
    return list.isEmpty() ? juce::String("none") : list;
}

/// The fixed half of the prompt: the job and the answer's shape.
juce::String noteInstructions() {
    return "You write MIDI notes for a piano roll. Do not use tools or read files. Reply with one "
           "JSON object and nothing else:\n"
           "{\"mode\":\"add\"|\"replace\",\"notes\":[[pitch,startBeat,lengthBeats,velocity],...],"
           "\"summary\":\"one short sentence\"}\n"
           "\"add\" keeps every note and adds yours. \"replace\" swaps the TARGET notes for "
           "yours; use it when the request changes notes that exist.\n"
           "Rules: MIDI pitch with 60 = middle C; every note inside the clip; stay in the key "
           "unless asked; put notes on the grid unless humanizing; shape velocities 1-127 so "
           "phrases breathe, downbeats strongest; leave rests between phrases; match the "
           "register and rhythm of what is there.";
}

/// The clip, its notes and the request. @p avoid is an earlier answer to steer away from.
juce::String notePrompt(const Context& c, const juce::String& request, const juce::String& avoid) {
    const auto& project = ProjectManager::getInstance().getCurrentProjectInfo();
    const auto range = ClipOperations::getMidiVisibleRange(*c.clip);
    const auto* track = TrackManager::getInstance().getTrack(c.clip->trackId);
    const auto* instrument = TrackManager::getInstance().getPrimaryInstrument(c.clip->trackId);

    juce::String p;
    p << "Clip beats run " << juce::String(range.startBeat, 2) << " to "
      << juce::String(range.endBeat(), 2) << ", " << project.timeSignatureNumerator << "/"
      << project.timeSignatureDenominator << " (" << juce::String(project.beatsPerBar(), 2)
      << " beats per bar) at " << juce::String(project.tempo, 1) << " BPM, grid "
      << juce::String(c.grid, 4) << " beats. Key: " << keyName(c);
    if (c.key.valid()) {
        p << " (pitch classes";
        for (int step : c.scale->steps)
            p << " " << rootName((c.key.root + step) % 12);
        p << ")";
    }
    p << ".";
    if (track != nullptr)
        p << " Track \"" << track->name << "\"";
    if (instrument != nullptr)
        p << ", instrument \"" << instrument->name << "\"";
    p << ".\nTARGET notes (" << (c.hasSelection ? "the selection" : "the whole clip")
      << ") as [pitch,start,length,velocity]: " << noteList(c, true) << "\n";
    if (c.hasSelection)
        p << "Other notes in the clip: " << noteList(c, false) << "\n";
    if (avoid.isNotEmpty())
        p << "Your last answer to this request was " << avoid
          << "\nWrite a clearly different take.\n";
    p << "\nRequest: " << request;
    return p;
}

void showAssistError(const juce::String& message) {
    juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon, "AI assist", message);
}

/** @brief Turns the model's JSON into notes in the clip, as one undo step. */
void applyNotes(ClipId clipId, double grid, const std::vector<MidiNote>& targetsThen,const std::vector<size_t>& targetIndices,
                const juce::String& request, const juce::String& text) {
    const auto json = juce::JSON::parse(
        text.fromFirstOccurrenceOf("{", true, false).upToLastOccurrenceOf("}", true, false));
    const auto* rows = json["notes"].getArray();
    if (rows == nullptr)
        return showAssistError("The model did not answer with notes:\n\n" + text.substring(0, 400));

    const auto c = contextFor(clipId, grid);
    if (c.clip == nullptr)
        return;
    const auto range = ClipOperations::getMidiVisibleRange(*c.clip);
    std::vector<MidiNote> notes;
    for (const auto& row : *rows) {
        const auto* v = row.getArray();
        if (v == nullptr || v->size() < 3)
            continue;
        MidiNote note;
        note.noteNumber = juce::jlimit(0, 127, static_cast<int>((*v)[0]));
        note.startBeat = static_cast<double>((*v)[1]);
        note.lengthBeats = static_cast<double>((*v)[2]);
        note.velocity = juce::jlimit(1, 127, v->size() > 3 ? static_cast<int>((*v)[3]) : 96);
        if (!std::isfinite(note.startBeat)||!std::isfinite(note.lengthBeats)||note.startBeat < range.startBeat || note.startBeat > range.endBeat() - 1.0/32.0)
            continue;
        note.lengthBeats =
            juce::jlimit(1.0 / 32.0, range.endBeat() - note.startBeat, note.lengthBeats);
        notes.push_back(note);
    }

    bool replace = json["mode"].toString() == "replace";
    if(c.clip->midiNotes!=targetsThen)
        return showAssistError("The clip changed during generation. Request a new take.");
    if (notes.empty())
        return showAssistError("The model returned no notes that fit inside the clip.");

    lastAnswer = juce::JSON::toString(json["notes"], true).substring(0, 6000);
    const auto summary = json["summary"].toString();
    const auto description = kAiUndoPrefix + (summary.isNotEmpty() ? summary : request);
    if(!bank.matches(*c.clip)||bank.indices!=targetIndices)
        bank={ProjectManager::getInstance().getProjectGeneration(),clipId,targetsThen,targetIndices,{}};
    bank.takes.insert(bank.takes.begin(),AuditionTake{notes,description,replace});
    if(bank.takes.size()>5)bank.takes.pop_back();
    NoteReview::show(*c.clip,targetIndices,std::move(notes),description,replace);
}

/** @brief Asks the chosen model for notes and writes them into the clip, with no console between. */
void requestNotes(juce::Component& anchor, const Context& c, const juce::String& request,
                  bool anotherTake = false) {
    const auto backend = resolveBackend();
    if (backend.provider.empty())
        return sendToAi(anchor, c, request);
    const bool viaAscend = backend.provider == kAscend;
    if (!viaAscend && !hasKey(backend.provider))
        return askApiKey(backend.provider);
    if (assistBusy)
        return;

    std::shared_ptr<llm::LLMClient> client;
    if (!viaAscend) {
        Config::AgentLLMConfig llmConfig;
        llmConfig.provider = backend.provider;
        llmConfig.model = backend.model;
        client = createLLMClient(llmConfig, "piano-assist");
        if (client == nullptr)
            return showAssistError("Could not set up " + backendName(backend) + ".");
    }

    lastRequest = request;
    if(!anotherTake)lastAnswer.clear();
    lastRequestProject=ProjectManager::getInstance().getProjectGeneration();
    lastRequestClip=c.clipId;
    const int generation = ++assistGeneration;
    setBusy(true);

    const auto projectGeneration=ProjectManager::getInstance().getProjectGeneration();
    const auto targetsThen=c.clip->midiNotes;
    const auto targetIndices=c.targets;
    const auto stored = Config::getInstance().getAscendCode();
    magda::ascend::Settings settings{stored.cli,            stored.project,
                                     stored.provider,       stored.assistModel,
                                     stored.assistThreadId, "MAGDA piano roll"};
    const auto prompt = notePrompt(c, request, anotherTake ? lastAnswer : juce::String());

    juce::Thread::launch([client, settings, prompt, projectGeneration, targetsThen, targetIndices, request, generation,
                          system = noteInstructions(), clipId = c.clipId,
                          grid = c.grid]() mutable {
        magda::ascend::Reply reply;
        if (client != nullptr) {
            llm::Request llmRequest;
            llmRequest.systemPrompt = system;
            llmRequest.userMessage = prompt;
            llmRequest.temperature = 0.8f;
            llmRequest.maxTokens = 8000;
            llmRequest.schema = noteSchema();
            auto response = client->sendRequest(llmRequest);
            if (!response.success) {
                // A provider that refuses the schema still answers the prompt's own JSON shape.
                llmRequest.schema = juce::var();
                response = client->sendRequest(llmRequest);
            }
            reply.ok = response.success;
            reply.text = response.success ? response.text : response.error;
        } else {
            const auto cancelled = [generation] { return generation != assistGeneration.load(); };
            const auto message = system + "\n\n" + prompt;
            reply = magda::ascend::send(settings, message, cancelled);
            if (!reply.ok && settings.threadId.isNotEmpty() && !cancelled()) {
                settings.threadId.clear();  // The saved thread may be gone; start another.
                reply = magda::ascend::send(settings, message, cancelled);
            }
        }
        juce::MessageManager::callAsync([reply, projectGeneration, targetsThen, targetIndices, request, clipId, grid, generation, settings] {
            if (generation != assistGeneration)
                return;  // Cancelled, which already cleared the busy light.
            setBusy(false);
            if(projectGeneration!=ProjectManager::getInstance().getProjectGeneration())return;
            auto& config = Config::getInstance();
            if (auto ascendCode = config.getAscendCode();
                reply.threadId.isNotEmpty() && settings.project.toStdString() == ascendCode.project &&
                settings.cli.toStdString() == ascendCode.cli && settings.provider.toStdString() == ascendCode.provider &&
                settings.model.toStdString() == ascendCode.assistModel &&
                ascendCode.assistThreadId != reply.threadId.toStdString()) {
                ascendCode.assistThreadId = reply.threadId.toStdString();
                config.setAscendCode(ascendCode);
                config.save();
            }
            if (!reply.ok)
                return showAssistError(reply.text);
            applyNotes(clipId, grid, targetsThen, targetIndices, request, reply.text);
        });
    });
}

void askCustom(juce::Component& anchor, ClipId clipId, double gridBeats, bool inConsole) {
    auto* window = new juce::AlertWindow("Ask the AI about this clip",
                                         "Describe the notes you want written or changed.",
                                         juce::MessageBoxIconType::NoIcon, &anchor);
    window->addTextEditor("request", "", "Request");
    window->addButton("Send", 1, juce::KeyPress(juce::KeyPress::returnKey));
    window->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
    juce::Component::SafePointer<juce::Component> safeAnchor(&anchor);
    window->enterModalState(
        true, juce::ModalCallbackFunction::create([window, safeAnchor, clipId, gridBeats,
                                                   inConsole](int ok) {
            const auto request = window->getTextEditorContents("request").trim();
            if (ok != 1 || request.isEmpty() || safeAnchor == nullptr)
                return;
            const auto context = contextFor(clipId, gridBeats);
            if (context.clip == nullptr)
                return;
            if (inConsole)
                sendToAi(*safeAnchor, context, request);
            else
                requestNotes(*safeAnchor, context, request);
        }),
        true);
}

}  // namespace

void showTheoryMenu(juce::Component& anchor, ClipId clipId, double gridBeats) {
    const auto context = contextFor(clipId, gridBeats);
    if (context.clip == nullptr)
        return;
    const bool keyed = context.key.valid();
    const bool hasNotes = !context.targets.empty();
    const juce::String scope = context.hasSelection ? "Selection" : "All Notes";

    enum : int {
        kDetect = 1,
        kSnap,
        kUp,
        kDown,
        kOctaveUp,
        kOctaveDown,
        kThird,
        kSixth,
        kOctaveDouble,
        kRunUp,
        kRunDown,
        kScaleBase = 100,
        kFollowKey = 99,
        kTriadBase = 200,
        kSeventhBase = 220,
        kProgressionBase = 300,
    };

    juce::PopupMenu menu;
    menu.addSectionHeader("Scale: " + keyName(context));
    juce::PopupMenu scaleMenu;
    scaleMenu.addItem(kFollowKey, "Follow Song Key (Major / Minor)", true, chosenScale < 0);
    scaleMenu.addSeparator();
    for (int i = 0; i < static_cast<int>(scales().size()); ++i)
        scaleMenu.addItem(kScaleBase + i, scales()[static_cast<size_t>(i)].name, true,
                          chosenScale == i);
    menu.addSubMenu("Scale Type", scaleMenu);
    menu.addItem(kDetect, "Detect Key from Notes", !context.clip->midiNotes.empty());
    if (!keyed)
        menu.addItem(-1, "Set a key (the key chip, or Detect) to use the tools below", false);

    menu.addSectionHeader(scope);
    juce::PopupMenu performanceMenu; performance::addMenu(performanceMenu);menu.addSubMenu("Performance...",performanceMenu,hasNotes);
    menu.addItem(kSnap, "Snap to Scale", keyed && hasNotes);
    menu.addItem(kUp, "Up One Scale Step", keyed && hasNotes);
    menu.addItem(kDown, "Down One Scale Step", keyed && hasNotes);
    menu.addItem(kOctaveUp, "Up an Octave", hasNotes);
    menu.addItem(kOctaveDown, "Down an Octave", hasNotes);
    juce::PopupMenu harmonyMenu;
    harmonyMenu.addItem(kThird, "Third Above");
    harmonyMenu.addItem(kSixth, "Sixth Above");
    harmonyMenu.addItem(kOctaveDouble, "Octave Above");
    menu.addSubMenu("Harmonise", harmonyMenu, keyed && hasNotes);

    menu.addSectionHeader("Insert after the last note");
    menu.addItem(kRunUp, "Scale Run Up", keyed);
    menu.addItem(kRunDown, "Scale Run Down", keyed);
    juce::PopupMenu triads, sevenths, progressionMenu;
    if (keyed) {
        for (int degree = 0; degree < 7; ++degree) {
            triads.addItem(kTriadBase + degree, roman(context, degree, 3));
            sevenths.addItem(kSeventhBase + degree, roman(context, degree, 4));
        }
        const auto& list = progressions(context.scale->minorish);
        for (int i = 0; i < static_cast<int>(list.size()); ++i)
            progressionMenu.addItem(kProgressionBase + i, list[static_cast<size_t>(i)].name);
    }
    menu.addSubMenu("Chord", triads, keyed);
    menu.addSubMenu("Seventh Chord", sevenths, keyed);
    menu.addSubMenu("Progression (one bar each)", progressionMenu, keyed);

    studio_icons::style(menu,
                        [](int id) -> studio_icons::Mark {
                            using G = studio_icons::Glyph;
                            switch (id) {
                                case performance::Strum:
                                    return {G::up};
                                case performance::Reverse:
                                    return {G::down};
                                case performance::Arp:
                                    return {G::notes};
                                case performance::Swing:
                                    return {G::clock};
                                case performance::Humanize:
                                    return {G::automation};
                                case performance::Flam:
                                    return {G::beat};
                                case kDetect:
                                    return {G::search};
                                case kSnap:
                                    return {G::snap};
                                case kRunUp:
                                case kUp:
                                case kOctaveUp:
                                    return {G::up};
                                case kRunDown:
                                case kDown:
                                case kOctaveDown:
                                    return {G::down};
                                case kFollowKey:
                                    return {G::link};
                                case -1:
                                    return {G::info};
                                default:
                                    return G::notes;
                            }
                        },
                        {studio_icons::Glyph::piano, studio_icons::Glyph::beat,
                         studio_icons::Glyph::stack, studio_icons::Glyph::notes,
                         studio_icons::Glyph::notes, studio_icons::Glyph::arrange});
    menu.showMenuAsync(
        juce::PopupMenu::Options().withTargetComponent(&anchor), [clipId, gridBeats](int result) {
            if (result <= 0)
                return;
            if (result == kFollowKey || (result >= kScaleBase && result < kTriadBase)) {
                chosenScale = result == kFollowKey ? -1 : result - kScaleBase;
                return;
            }
            const auto c = contextFor(clipId, gridBeats);
            if (c.clip == nullptr)
                return;
            if(result>=performance::Strum&&result<=performance::Tighten)return NoteReview::tool(*c.clip,c.targets,result);
            if (result == kDetect)
                return detectKey(c);
            if (result == kOctaveUp || result == kOctaveDown)
                return moveTargets(c, [result](int note) {
                    return juce::jlimit(0, 127, note + (result == kOctaveUp ? 12 : -12));
                });
            if (!c.key.valid())
                return;

            if (result == kSnap)
                moveTargets(c, [&c](int note) { return snapped(c, note); });
            else if (result == kUp || result == kDown)
                moveTargets(c,
                            [&c, result](int note) { return stepped(c, note, result == kUp ? 1 : -1); });
            else if (result == kThird)
                harmonise(c, 2);
            else if (result == kSixth)
                harmonise(c, 5);
            else if (result == kOctaveDouble)
                harmonise(c, static_cast<int>(c.scale->steps.size()));
            else if (result == kRunUp || result == kRunDown)
                insertRun(c, result == kRunUp);
            else if (result >= kProgressionBase) {
                const auto& list = progressions(c.scale->minorish);
                const auto index = static_cast<size_t>(result - kProgressionBase);
                if (index < list.size())
                    insertChords(c, list[index].degrees, 3);
            } else if (result >= kSeventhBase)
                insertChords(c, {result - kSeventhBase}, 4);
            else if (result >= kTriadBase)
                insertChords(c, {result - kTriadBase}, 3);
        });
}

void showAiMenu(juce::Component& anchor, ClipId clipId, double gridBeats) {
    const auto context = contextFor(clipId, gridBeats);
    if (context.clip == nullptr)
        return;
    const bool hasNotes = !context.targets.empty();
    const juce::String scope = context.hasSelection ? "the selected notes" : "the notes in this clip";

    struct Quick {
        const char* label;
        juce::String request;
        bool needsNotes;
    };
    const std::vector<Quick> quick{
        {"Write a Melody",
         "Write a memorable lead melody across this clip: a clear motif, a variation of it, and "
         "rests between phrases.",
         false},
        {"Continue the Idea", "Continue the phrase after the last note in the same style, up to the "
                              "end of the clip.",
         true},
        {"Complete the Clip",
         "Fill the empty bars so the clip is a finished phrase: develop the idea that is there, "
         "and end on a note that resolves.",
         true},
        {"Write a Chord Progression",
         "Write a chord progression across this clip, one chord per bar, voiced in the middle "
         "register.",
         false},
        {"Write a Bassline", "Write a bassline that fits this clip's harmony, one or two octaves "
                             "below the existing notes.",
         false},
        {"Add a Harmony Line", "Add a harmony line that follows " + scope + " in thirds and sixths.",
         true},
        {"Add a Counter-Melody",
         "Add a counter-melody that answers " + scope + " in the gaps, without doubling them.", true},
        {"Make a Variation",
         "Rewrite " + scope + " as a variation: keep the rhythm's character, change some pitches "
                              "and add one or two passing notes.",
         true},
        {"Humanize", "Humanize " + scope + ": nudge start times by a few hundredths of a beat and "
                                           "vary velocities, keeping downbeats strongest.",
         true},
        {"Arpeggiate the Chords",
         "Turn the chords in " + scope + " into an arpeggio on the grid, keeping their timing.", true},
    };

    constexpr int kCustom = 1000;
    constexpr int kAgain = 1001;
    constexpr int kCancel = 1002;
    constexpr int kConsole = 1003;
    constexpr int kAuto = 1900;
    constexpr int kOtherModel = 1901;
    constexpr int kAnthropicKey = 1902;
    constexpr int kOpenAiKey = 1903;
    constexpr int kModelBase = 2000;
    juce::PopupMenu menu;
    if (assistBusy) {
        menu.addSectionHeader("AI assist is writing notes...");
        menu.addItem(kCancel, "Cancel");
        studio_icons::style(menu, [](int id) -> studio_icons::Mark {
            using G = studio_icons::Glyph;
            return G::close;
        });
        menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&anchor), [](int result) {
            if (result == kCancel) {
                ++assistGeneration;
                setBusy(false);
            }
        });
        return;
    }
    const auto backend = resolveBackend();
    const auto& config = Config::getInstance();
    const bool isAuto = config.getPianoAssistProvider() == "auto";
    menu.addSectionHeader("AI assist  -  " + keyName(context));
    juce::PopupMenu models;
    models.addItem(kAuto, "Automatic (fastest that is set up)", true, isAuto);
    models.addSeparator();
    bool listed = isAuto;
    for (int i = 0; i < static_cast<int>(modelChoices().size()); ++i) {
        const auto& choice = modelChoices()[static_cast<size_t>(i)];
        const bool viaAscend = juce::String(choice.provider) == kAscend;
        const auto& route = config.getAscendCode();
        const bool ready = viaAscend ? !route.project.empty() && !route.assistModel.empty()
                                     : hasKey(choice.provider);
        const bool ticked = !isAuto && backend.provider == choice.provider &&
                            (viaAscend || backend.model == choice.model);
        listed = listed || ticked;
        models.addItem(kModelBase + i,
                       (viaAscend ? "Ascend Code  /  " + backendName({kAscend, ""})
                                  : juce::String(choice.label)) +
                           (ready ? "" : viaAscend ? "  (set up in AI Settings)" : "  (needs API key)"),
                       ready || !viaAscend, ticked);
    }
    models.addItem(kOtherModel,
                   listed ? juce::String("Other Model...")
                          : "Other Model...  (" + juce::String(backend.model) + ")",
                   true, !listed);
    models.addSeparator();
    models.addItem(kAnthropicKey, "Anthropic API Key...");
    models.addItem(kOpenAiKey, "OpenAI API Key...");
    menu.addSubMenu("Model: " + backendName(backend), models);
    menu.addSeparator();
    if(bank.matches(*context.clip)&&!bank.takes.empty()){
        juce::PopupMenu takes;
        int i=0;
        for(auto& take:bank.takes){
            takes.addItem(1500+i,juce::String(i+1)+"    "+take.label.substring(0,52)+"  ("+juce::String((int)take.notes.size())+" notes)");
            ++i;
        }
        menu.addSubMenu("Review recent takes",takes);
    }
    if (lastRequest.isNotEmpty()&&lastRequestClip==clipId&&lastRequestProject==ProjectManager::getInstance().getProjectGeneration())
        menu.addItem(kAgain, "Try Again (another take)");
    for (int i = 0; i < static_cast<int>(quick.size()); ++i)
        menu.addItem(i + 1, quick[static_cast<size_t>(i)].label,
                     hasNotes || !quick[static_cast<size_t>(i)].needsNotes);
    menu.addSeparator();
    menu.addItem(kCustom, "Custom Request...");
    menu.addItem(kConsole, "Custom Request in the AI Console...");

    juce::Component::SafePointer<juce::Component> safeAnchor(&anchor);
    studio_icons::style(menu,
                        [](int id) -> studio_icons::Mark {
                            using G = studio_icons::Glyph;
                            switch (id) {
                                case kAgain:
                                    return {G::refresh};
                                case kCustom:
                                    return {G::pen};
                                case kConsole:
                                    return {G::window};
                                case kAnthropicKey:
                                case kOpenAiKey:
                                    return {G::key};
                                default:
                                    return G::ai;
                            }
                        },
                        {studio_icons::Glyph::ai, studio_icons::Glyph::clock});
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&anchor),
                       [safeAnchor, clipId, gridBeats, quick](int result) {
                           if (result <= 0 || safeAnchor == nullptr)
                               return;
                           if (result == kCustom || result == kConsole)
                               return askCustom(*safeAnchor, clipId, gridBeats,
                                                result == kConsole);
                           if (result == kAuto)
                               return chooseBackend({"auto", ""});
                           if (result == kOtherModel)
                               return askOtherModel();
                           if (result == kAnthropicKey || result == kOpenAiKey)
                               return askApiKey(result == kAnthropicKey ? provider::ANTHROPIC
                                                                        : provider::OPENAI_CHAT);
                           if(result>=1500&&result<1505){
                               auto* clip=ClipManager::getInstance().getClip(clipId);
                               auto idx=static_cast<size_t>(result-1500);
                               if(clip&&bank.matches(*clip)&&idx<bank.takes.size()){
                                   auto& take=bank.takes[idx];
                                   NoteReview::show(*clip,bank.indices,take.notes,take.label,take.replace);
                               }
                               return;
                           }
                           if (result >= kModelBase) {
                               const auto& choice =
                                   modelChoices()[static_cast<size_t>(result - kModelBase)];
                               return chooseBackend({choice.provider, choice.model});
                           }
                           if (result == kAgain) {
                               const auto again = contextFor(clipId, gridBeats);
                               if (again.clip != nullptr)
                                   requestNotes(*safeAnchor, again, lastRequest, true);
                               return;
                           }
                           const auto c = contextFor(clipId, gridBeats);
                           const auto index = static_cast<size_t>(result - 1);
                           if (c.clip != nullptr && index < quick.size())
                               requestNotes(*safeAnchor, c, quick[index].request);
                       });
}

void setAiBusyCallback(std::function<void(bool)> callback) {
    busyChanged = std::move(callback);
}

}  // namespace magda::daw::ui::piano_assist
