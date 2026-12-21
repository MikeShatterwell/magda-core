// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <juce_gui_basics/juce_gui_basics.h>

#include <map>

namespace magda::ruin_access {
// The document owns the pixels and input. These non-painting children expose
// its current hit targets to the native accessibility API only while in use.
inline bool listening() {
#if JUCE_WINDOWS
    static juce::DynamicLibrary uia(
        juce::File::getSpecialLocation(juce::File::windowsSystemDirectory)
            .getChildFile("UIAutomationCore.dll")
            .getFullPathName());
    using Listener = int(__stdcall*)();
    static auto query = reinterpret_cast<Listener>(uia.getFunction("UiaClientsAreListening"));
    return !query || query() != 0;
#else
    return true;
#endif
}
using Dispatch = std::function<void(juce::var)>;
class Node final : public juce::Component {
    juce::var item;
    Dispatch dispatch;
    void send(const char* kind) {
        juce::var packet(new juce::DynamicObject());
        packet.getDynamicObject()->setProperty("kind", kind);
        packet.getDynamicObject()->setProperty("control", item);
        dispatch(packet);
    }
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override {
        juce::AccessibilityActions actions;
        actions.addAction(juce::AccessibilityActionType::focus, [this] { send("accessFocus"); });
        const bool readOnly = item["readOnly"];
        if (!readOnly)
            actions.addAction(juce::AccessibilityActionType::press,
                              [this] { send("accessPress"); });
        return std::make_unique<juce::AccessibilityHandler>(
            *this, readOnly ? juce::AccessibilityRole::staticText : juce::AccessibilityRole::button,
            std::move(actions));
    }

  public:
    explicit Node(Dispatch callback) : dispatch(std::move(callback)) {
        setInterceptsMouseClicks(false, false);
        setMouseClickGrabsKeyboardFocus(false);
    }
    void update(const juce::var& data, int order) {
        if (item.isObject() &&
            static_cast<bool>(item["readOnly"]) != static_cast<bool>(data["readOnly"]))
            invalidateAccessibilityHandler();
        item = data;
        setExplicitFocusOrder(order);
        setBounds(int(data["x"]), int(data["y"]), int(data["w"]), int(data["h"]));
        const auto title = data["title"].toString();
        if (getTitle() != title) {
            setTitle(title);
            if (auto* handler = getAccessibilityHandler())
                handler->notifyAccessibilityEvent(juce::AccessibilityEvent::titleChanged);
        }
    }
};

class Tree {
    std::map<juce::String, std::unique_ptr<Node>> nodes;

  public:
    void clear() {
        nodes.clear();
    }
    void update(juce::Component& parent, const juce::var& list, const Dispatch& dispatch) {
        decltype(nodes) next;
        int order = 0;
        if (auto* items = list.getArray()) {
            for (const auto& item : *items) {
                const auto name = item["id"].toString();
                if (name.isEmpty() || next.count(name) || int(item["w"]) <= 0 ||
                    int(item["h"]) <= 0)
                    continue;
                auto& node = next[name];
                node = std::move(nodes[name]);
                if (!node)
                    node = std::make_unique<Node>(dispatch);
                node->update(item, ++order);
                if (!node->getParentComponent())
                    parent.addAndMakeVisible(*node);
            }
        }
        nodes.swap(next);
    }
};
}  // namespace magda::ruin_access
