// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <juce_gui_basics/juce_gui_basics.h>

#include <atomic>
#include <deque>
#include <set>

namespace magda::ruin_prompts {
// Message-thread mailbox. Workers publish only a number and a locked status
// string. Model callbacks and cancellation always run on the message thread.
struct Notice {
    int id = 0;
    juce::String title, body, accept, alternate, cancel;
    juce::String confirmAlternate = "Confirm discard";
    juce::String option;
    std::function<void()> onChecked;
    bool working = false, cancelling = false, review = false;
    bool answered = false;  // Only a choice made in the workspace sets this.
    double progress = 0;
    std::function<void(int)> respond;
};
using Ticket = std::shared_ptr<Notice>;
inline bool enabled = false;
inline int nextId = 0;
inline std::function<void(const Ticket&)> waitForChoice;
// Restores and raises the window that shows notices, when one is waiting unseen.
inline std::function<void()> reveal;
// False when the last question() never reached the person, so 0 is not their Cancel.
inline bool asked = true;
inline juce::String toastText, reviewClient;
inline double toastUntil = 0;
inline void toast(const juce::String& text, int durationMs) {
    toastText = text;
    toastUntil = durationMs <= 0 ? 0. : juce::Time::getMillisecondCounterHiRes() + durationMs;
}
// The interface survived an error and says so in its reply. Each distinct text is
// logged and shown once, so a fault that repeats every frame cannot flood either.
inline std::set<juce::String> faults;
inline bool fault(const juce::var& reply) {
    const auto text = reply["fault"].toString().trim().substring(0, 300);
    if (!reply["fault"].isString() || text.isEmpty() || !faults.insert(text).second)
        return false;
    juce::Logger::writeToLog("[Ruin] Interface fault: " + text);
    toast("The interface recovered from an error. See the log for details.", 5000);
    return true;
}
inline std::deque<Ticket> pending;
inline Ticket post(juce::String title, juce::String text, juce::String accept,
                   juce::String alternate = {}, juce::String cancel = {},
                   std::function<void(int)> respond = {}, bool working = false) {
    auto n = std::make_shared<Notice>();
    n->id = ++nextId;
    n->title = title;
    n->body = text;
    n->accept = accept;
    n->alternate = alternate;
    n->cancel = cancel;
    n->working = working;
    n->respond = std::move(respond);
    pending.push_back(n);
    return n;
}
inline Ticket reviewEdit(const juce::String& name, const juce::String& details,
                         std::function<void(int)> callback) {
    auto ticket = post("Review AI edit", name + "\n" + details, "Allow once", "Allow this request",
                       "Decline changes", std::move(callback));
    ticket->review = true;
    ticket->confirmAlternate = "Confirm request";
    return ticket;
}
inline void declineReviews() {
    auto copy = pending;
    for (auto& ticket : copy)
        if (ticket->review) {
            std::erase(pending, ticket);
            if (auto callback = std::exchange(ticket->respond, {}))
                callback(0);
        }
}
// The surface is gone. Cancel every decision so no caller waits for good, hand
// plain messages to `plain`, and keep progress notices: their threads still run.
inline void abandon(const std::function<void(const Notice&)>& plain) {
    auto copy = pending;
    for (auto& ticket : copy) {
        if (ticket->working)
            continue;
        std::erase(pending, ticket);
        if (auto callback = std::exchange(ticket->respond, {}))
            callback(0);
        else if (plain)
            plain(*ticket);
    }
}
inline void finish(const Ticket& n) {
    std::erase(pending, n);
}
inline void respond(int id, int choice, bool checked = false) {
    if (pending.empty() || pending.front()->id != id)
        return;
    auto n = pending.front();
    if (n->cancelling || choice < 0 || choice > 2 || (choice == 1 && n->accept.isEmpty()) ||
        (choice == 2 && n->alternate.isEmpty()))
        return;
    if (n->working)
        n->cancelling = true;
    else
        pending.pop_front();
    n->answered = true;
    if (checked && n->option.isNotEmpty() && n->onChecked)
        n->onChecked();
    if (n->respond)
        n->respond(choice);
}
inline juce::var snapshot() {
    juce::var v(new juce::DynamicObject());
    auto& o = *v.getDynamicObject();
    o.setProperty("kind", "notice");
    if (!pending.empty()) {
        auto& n = *pending.front();
        o.setProperty("id", n.id);
        o.setProperty("title", n.title);
        o.setProperty("review", n.review);
        o.setProperty("body", n.body);
        o.setProperty("accept", n.accept);
        o.setProperty("alternate", n.alternate);
        o.setProperty("confirmAlternate", n.confirmAlternate);
        o.setProperty("cancel", n.cancel);
        o.setProperty("option", n.option);
        o.setProperty("working", n.working);
        o.setProperty("cancelling", n.cancelling);
        o.setProperty("progress", juce::roundToInt(n.progress * 1000));
    }
    return v;
}
// The project service has synchronous Save / Discard / Cancel contracts.
// A missing decision, failed surface or nested question must always cancel.
inline int question(const juce::String& title, const juce::String& body, const juce::String& yes,
                    const juce::String& no, const juce::String& cancel) {
    asked = true;
    if (!enabled)
        return juce::AlertWindow::showYesNoCancelBox(juce::AlertWindow::QuestionIcon, title, body,
                                                     yes, no, cancel);
    asked = false;
    if (!waitForChoice || !pending.empty()) {
        // Show the notice that is in the way instead of cancelling out of sight.
        if (auto show = reveal)
            show();
        return 0;
    }
    int choice = 0;
    auto ticket = post(title, body, yes, no, cancel, [&choice](int result) { choice = result; });
    auto wait = waitForChoice;
    wait(ticket);
    finish(ticket);
    ticket->respond = {};
    asked = ticket->answered;
    return choice;
}
// Non-destructive alternatives (for example, locate files manually) are immediate.
inline void offer(juce::Component* parent, juce::MessageBoxIconType icon, const juce::String& title,
                  const juce::String& body, const juce::String& accept,
                  const juce::String& alternate, const juce::String& cancel,
                  std::function<void(int)> callback) {
    if (enabled) {
        post(title, body, accept, alternate, cancel, std::move(callback))->confirmAlternate.clear();
        return;
    }
    auto options = juce::MessageBoxOptions{}
                       .withIconType(icon)
                       .withTitle(title)
                       .withMessage(body)
                       .withAssociatedComponent(parent)
                       .withButton(accept, cancel.isEmpty() ? 0 : 1);
    if (alternate.isNotEmpty())
        options = options.withButton(alternate, 2);
    if (cancel.isNotEmpty())
        options = options.withButton(cancel, 0);
    juce::AlertWindow::showAsync(options, std::move(callback));
}
inline void confirm(juce::MessageBoxIconType icon, const juce::String& title,
                    const juce::String& body, const juce::String& accept,
                    const juce::String& cancel, std::function<void(int)> callback) {
    if (enabled)
        post(title, body, accept, {}, cancel, std::move(callback));
    else
        juce::AlertWindow::showOkCancelBox(
            icon, title, body, accept, cancel, nullptr,
            juce::ModalCallbackFunction::create(std::move(callback)));
}
inline void alert(juce::MessageBoxIconType type, const juce::String& title,
                  const juce::String& text) {
    if (enabled)
        post(title, text, "OK");
    else
        juce::AlertWindow::showMessageBoxAsync(type, title, text);
}

// Keep the existing render/collect/search tasks and their completion handlers.
// Ruin waits asynchronously for cooperative cancellation, never terminating a
// worker that still owns an offline render session or a media file.
inline void schedulePoll(std::function<void()> callback) {
    juce::Timer::callAfterDelay(60, std::move(callback));
}
class ProgressTask : public juce::ThreadWithProgressWindow {
    juce::String title_, status_;
    std::atomic<double> amount_{0};
    juce::CriticalSection lock_;
    Ticket ticket_;
    void poll() {
        if (!isThreadRunning()) {
            const bool cancelled = ticket_->cancelling;
            finish(ticket_);
            threadComplete(cancelled);
            return;  // completion can delete this
        }
        ticket_->progress = amount_.load();
        {
            const juce::ScopedLock guard(lock_);
            ticket_->body = status_;
        }
        schedulePoll([this] { poll(); });
    }

  public:
    ProgressTask(const juce::String& title, bool bar, bool cancel)
        : ThreadWithProgressWindow(title, bar, cancel), title_(title) {}
    void launchThread() {
        if (!enabled)
            return ThreadWithProgressWindow::launchThread();
        ticket_ = post(
            title_, status_, {}, {}, "Cancel", [this](int) { signalThreadShouldExit(); }, true);
        startThread();
        poll();
    }
    void setProgress(double value) {
        amount_ = value;
        if (!ticket_)
            ThreadWithProgressWindow::setProgress(value);
    }
    void setStatusMessage(const juce::String& text) {
        {
            const juce::ScopedLock guard(lock_);
            status_ = text;
        }
        if (!ticket_)
            ThreadWithProgressWindow::setStatusMessage(text);
    }
};
}  // namespace magda::ruin_prompts
