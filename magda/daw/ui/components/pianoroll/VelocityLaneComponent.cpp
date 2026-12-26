// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include "../../themes/RuinPaint.hpp"
#include "VelocityLaneComponent.hpp"

#include <algorithm>

#include "../../state/TimelineController.hpp"
#include "../../themes/ActiveTheme.hpp"
#include "../../themes/FontManager.hpp"
#include "MidiEditorKey.hpp"
#include "NoteComponent.hpp"
#include "VelocityEdits.hpp"
#include "VelocityLaneUtils.hpp"
#include "core/ClipInfo.hpp"
#include "core/ClipManager.hpp"

namespace magda {

namespace {
double timelineStartBeats(const ClipInfo& clip, double bpm) {
    return clip.getStartBeats(bpm);
}
}  // namespace

VelocityLaneComponent::VelocityLaneComponent() {
    setName("VelocityLane");
    setOpaque(true);  // Ensure proper repainting during drag
}

void VelocityLaneComponent::setClip(ClipId clipId) {
    if (clipId_ != clipId) {
        clipId_ = clipId;
        hoveredNote_ = auditionNote_ = SIZE_MAX;
        repaint();
    }
}

void VelocityLaneComponent::setClipIds(const std::vector<ClipId>& clipIds) {
    clipIds_ = clipIds;
    repaint();
}

void VelocityLaneComponent::setPixelsPerBeat(double ppb) {
    if (pixelsPerBeat_ != ppb) {
        pixelsPerBeat_ = ppb;
        repaint();
    }
}

void VelocityLaneComponent::setScrollOffset(int offsetX) {
    if (scrollOffsetX_ != offsetX) {
        scrollOffsetX_ = offsetX;
        repaint();
    }
}

void VelocityLaneComponent::setLeftPadding(int padding) {
    if (leftPadding_ != padding) {
        leftPadding_ = padding;
        repaint();
    }
}

void VelocityLaneComponent::setRelativeMode(bool relative) {
    if (relativeMode_ != relative) {
        relativeMode_ = relative;
        repaint();
    }
}

void VelocityLaneComponent::setClipStartBeats(double startBeats) {
    if (clipStartBeats_ != startBeats) {
        clipStartBeats_ = startBeats;
        repaint();
    }
}

void VelocityLaneComponent::setClipLengthBeats(double lengthBeats) {
    if (clipLengthBeats_ != lengthBeats) {
        clipLengthBeats_ = lengthBeats;
        repaint();
    }
}

void VelocityLaneComponent::setLoopRegion(double offsetBeats, double lengthBeats, bool enabled) {
    loopOffsetBeats_ = offsetBeats;
    loopLengthBeats_ = lengthBeats;
    loopEnabled_ = enabled;
    repaint();
}

void VelocityLaneComponent::refreshNotes() {
    repaint();
}

void VelocityLaneComponent::setNotePreviewPosition(size_t noteIndex, double previewBeat,
                                                   bool isDragging) {
    if (isDragging) {
        notePreviewPositions_[noteIndex] = previewBeat;
    } else {
        notePreviewPositions_.erase(noteIndex);
    }
    repaint();
}

void VelocityLaneComponent::setSelectedNoteIndices(const std::vector<size_t>& indices) {
    selectedNoteIndices_ = indices;
    // Reset curve state when selection changes
    isCurveHandleVisible_ = false;
    isCurveHandleDragging_ = false;
    curveAmount_ = 0.0f;
    previewVelocities_.clear();
    repaint();
}

int VelocityLaneComponent::beatToPixel(double beat) const {
    return velocity_lane::beatToPixel(beat, pixelsPerBeat_, leftPadding_, scrollOffsetX_);
}

double VelocityLaneComponent::pixelToBeat(int x) const {
    return velocity_lane::pixelToBeat(x, pixelsPerBeat_, leftPadding_, scrollOffsetX_);
}

int VelocityLaneComponent::velocityToY(int velocity) const {
    return velocity_lane::velocityToY(velocity, getHeight());
}

int VelocityLaneComponent::yToVelocity(int y) const {
    return velocity_lane::yToVelocity(y, getHeight());
}

size_t VelocityLaneComponent::findNoteAtX(int x) const {
    const auto* clip = ClipManager::getInstance().getClip(clipId_);
    if (!clip || !clip->isMidi()) {
        return SIZE_MAX;
    }

    // Find the note whose velocity bar start is closest to the click.
    // The velocity dot is drawn at the note start position, so snap to
    // the nearest start rather than checking which duration range contains
    // the click (which causes off-by-one when clicking right above a dot).
    constexpr double maxSnapPixels = 10.0;
    double maxSnapBeats = maxSnapPixels / pixelsPerBeat_;

    size_t bestIndex = SIZE_MAX;
    double bestDist = maxSnapBeats;

    const double clickBeat = pixelToBeat(x);

    for (size_t i = 0; i < clip->midiNotes.size(); ++i) {
        const auto& note = clip->midiNotes[i];
        if (!passesFilter(note))
            continue;
        double noteStart = relativeMode_ ? note.startBeat : (clipStartBeats_ + note.startBeat);
        double dist = std::abs(clickBeat - noteStart);

        if (dist < bestDist) {
            bestDist = dist;
            bestIndex = i;
        } else if (dist == bestDist && bestIndex != SIZE_MAX) {
            // Prefer selected notes when equidistant
            if (std::ranges::contains(selectedNoteIndices_, i)) {
                bestIndex = i;
            }
        }
    }

    return bestIndex;
}

juce::Colour VelocityLaneComponent::getClipColour() const {
    const auto* clip = ClipManager::getInstance().getClip(clipId_);
    return clip ? clip->colour : ActiveTheme::getAccentColour();
}

int VelocityLaneComponent::interpolateVelocity(float t) const {
    return velocity_lane::interpolateVelocity(t, rampStartVelocity_, rampEndVelocity_,
                                              curveAmount_);
}

std::vector<std::pair<size_t, int>> VelocityLaneComponent::computeRampVelocities() const {
    std::vector<std::pair<size_t, int>> result;
    if (sortedSelectedIndices_.size() < 2) {
        return result;
    }

    const auto* clip = ClipManager::getInstance().getClip(clipId_);
    if (!clip || !clip->isMidi()) {
        return result;
    }

    // Validate front/back indices are in range
    if (sortedSelectedIndices_.front() >= clip->midiNotes.size() ||
        sortedSelectedIndices_.back() >= clip->midiNotes.size()) {
        return result;
    }

    // Get beat positions for normalization
    double firstBeat = clip->midiNotes[sortedSelectedIndices_.front()].startBeat;
    double lastBeat = clip->midiNotes[sortedSelectedIndices_.back()].startBeat;
    double range = lastBeat - firstBeat;

    for (size_t idx : sortedSelectedIndices_) {
        if (idx >= clip->midiNotes.size())
            continue;

        float t = (range > 0.0)
                      ? static_cast<float>((clip->midiNotes[idx].startBeat - firstBeat) / range)
                      : 0.0f;
        int vel = interpolateVelocity(t);
        result.emplace_back(idx, vel);
    }

    return result;
}

bool VelocityLaneComponent::hitTestCurveHandle(int x, int y) const {
    if (!isCurveHandleVisible_)
        return false;
    int half = CURVE_HANDLE_SIZE;
    return std::abs(x - curveHandleX_) <= half && std::abs(y - curveHandleY_) <= half;
}

void VelocityLaneComponent::updateCurveHandle() {
    if (sortedSelectedIndices_.size() < 2) {
        isCurveHandleVisible_ = false;
        return;
    }

    const auto* clip = ClipManager::getInstance().getClip(clipId_);
    if (!clip || !clip->isMidi()) {
        isCurveHandleVisible_ = false;
        return;
    }

    // Position at horizontal midpoint of selected notes
    double firstBeat = clip->midiNotes[sortedSelectedIndices_.front()].startBeat;
    double lastBeat = clip->midiNotes[sortedSelectedIndices_.back()].startBeat;
    double midBeat = (firstBeat + lastBeat) * 0.5;

    if (relativeMode_) {
        curveHandleX_ = beatToPixel(midBeat);
    } else {
        double tempo = 120.0;
        if (auto* controller = TimelineController::getCurrent()) {
            tempo = controller->getState().tempo.bpm;
        }
        double clipAbsStartBeats = 0.0;
        const auto* clipData = ClipManager::getInstance().getClip(clipId_);
        if (clipData) {
            clipAbsStartBeats = timelineStartBeats(*clipData, tempo);
        }
        curveHandleX_ = beatToPixel(midBeat + clipAbsStartBeats);
    }

    // Y at the interpolated velocity at t=0.5
    int midVel = interpolateVelocity(0.5f);
    curveHandleY_ = velocityToY(midVel);
}

void VelocityLaneComponent::updatePreviewVelocities() {
    previewVelocities_.clear();
    auto velocities = computeRampVelocities();
    for (const auto& [idx, vel] : velocities) {
        previewVelocities_[idx] = vel;
    }
}

void VelocityLaneComponent::paint(juce::Graphics& g) {
    auto bounds = getLocalBounds();

    // Background
    g.setColour(ActiveTheme::getColour(ActiveTheme::MIDI_LANE));
    g.fillRect(bounds);

    // Draw horizontal grid lines at 25%, 50%, 75%, 100%
    g.setColour(ActiveTheme::getColour(ActiveTheme::BORDER).withAlpha(0.5f));
    int margin = 2;
    int usableHeight = getHeight() - (margin * 2);

    for (int pct : {25, 50, 75, 100}) {
        int y = margin + usableHeight - (pct * usableHeight / 100);
        g.drawHorizontalLine(y, 0.0f, static_cast<float>(bounds.getWidth()));
    }

    // Value labels on the left
    {
        g.setFont(FontManager::getInstance().getUIFont(9.0f));
        g.setColour(ActiveTheme::getColour(ActiveTheme::TEXT_SECONDARY).withAlpha(0.6f));
        constexpr int labelMargin = 2;
        constexpr int labelWidth = 24;

        constexpr int labelH = 12;
        auto clampLabelY = [&](int y) {
            int maxY = juce::jmax(1, getHeight() - labelH - 1);
            return juce::jlimit(1, maxY, y - labelH / 2);
        };

        auto drawLabel = [&](int pct) {
            int value = 127 * pct / 100;
            int y = margin + usableHeight - (pct * usableHeight / 100);
            ruin::drawText(g, juce::String(value), labelMargin, clampLabelY(y), labelWidth, labelH,
                       juce::Justification::centredLeft, false);
        };

        drawLabel(0);
        drawLabel(100);
        if (usableHeight > 60)
            drawLabel(50);
        if (usableHeight > 120) {
            drawLabel(25);
            drawLabel(75);
        }
    }

    // Build list of clips to draw
    std::vector<ClipId> clipsToRender;
    if (clipIds_.size() > 1) {
        clipsToRender = clipIds_;
    } else if (clipId_ != INVALID_CLIP_ID) {
        clipsToRender.push_back(clipId_);
    }

    if (clipsToRender.empty()) {
        return;
    }

    auto& clipManager = ClipManager::getInstance();

    // Get tempo for multi-clip relative offset
    double tempo = 120.0;
    if (auto* controller = TimelineController::getCurrent()) {
        tempo = controller->getState().tempo.bpm;
    }
    int minBarWidth = 4;

    for (ClipId renderClipId : clipsToRender) {
        const auto* clip = clipManager.getClip(renderClipId);
        if (!clip || !clip->isMidi()) {
            continue;
        }

        // Compute per-clip offset for multi-clip relative mode
        double clipOffsetBeats = 0.0;
        if (relativeMode_ && clipIds_.size() > 1) {
            clipOffsetBeats = timelineStartBeats(*clip, tempo) - clipStartBeats_;
        }

        const juce::Colour clipColour = deriveClipInk(clip->colour);
        const auto key = MidiEditorKeyState::getInstance().activeScale();
        bool isPrimaryClip = (renderClipId == clipId_);

        for (size_t i = 0; i < clip->midiNotes.size(); ++i) {
            const auto& note = clip->midiNotes[i];
            if (!passesFilter(note))
                continue;
            const juce::Colour noteColour = scaleAware_ && !key.contains(note.noteNumber)
                                                ? ActiveTheme::getColour(ActiveTheme::MIDI_MUTE)
                                                : clipColour;

            // Calculate x position - use preview position if available (primary clip only)
            double noteStart = note.startBeat;
            if (isPrimaryClip) {
                auto previewIt = notePreviewPositions_.find(i);
                if (previewIt != notePreviewPositions_.end()) {
                    noteStart = previewIt->second;
                }
            }

            if (relativeMode_) {
                noteStart += clipOffsetBeats;
            } else {
                double clipAbsStartBeats = timelineStartBeats(*clip, tempo);
                noteStart += clipAbsStartBeats;
            }

            int x = beatToPixel(noteStart);
            int barWidth =
                juce::jmax(minBarWidth, static_cast<int>(note.lengthBeats * pixelsPerBeat_));

            // Skip if out of view
            if (x + barWidth < 0 || x > bounds.getWidth()) {
                continue;
            }

            // Use drag velocity if this note is being dragged (primary clip only)
            int velocity = note.velocity;
            if (isDragging_ && isPrimaryClip && i == draggingNoteIndex_) {
                velocity = currentDragVelocity_;
            } else if (isDragging_ && isPrimaryClip && !selectionDragStartVelocities_.empty()) {
                // Multi-selection drag: preview delta on all selected notes
                auto it = selectionDragStartVelocities_.find(i);
                if (it != selectionDragStartVelocities_.end()) {
                    int delta = currentDragVelocity_ - dragStartVelocity_;
                    velocity = juce::jlimit(1, 127, it->second + delta);
                }
            }
            // Use preview velocity during ramp/curve editing
            if (isPrimaryClip && !previewVelocities_.empty()) {
                auto pvIt = previewVelocities_.find(i);
                if (pvIt != previewVelocities_.end()) {
                    velocity = pvIt->second;
                }
            }

            // A stem at the note start with a top tick as long as the note.
            const int barHeight = velocity * usableHeight / 127;
            const int barY = margin + usableHeight - barHeight;
            const int bottomY = margin + usableHeight;
            const bool isSelected = isPrimaryClip && std::ranges::contains(selectedNoteIndices_, i);
            const bool isEdited = isPrimaryClip && previewVelocities_.contains(i);
            const auto ink = isEdited     ? noteColour.brighter(0.6f)
                             : isSelected ? noteColour.brighter(0.35f)
                                          : noteColour;
            const int tickWidth = juce::jmax(minBarWidth, barWidth - 1);
            g.setColour(ink.withAlpha(isSelected ? 0.22f : 0.12f));
            g.fillRect(x, barY, tickWidth, bottomY - barY);
            g.setColour(ink);
            g.fillRect(x, barY, 2, bottomY - barY);
            g.fillRect(x, barY, tickWidth, 2);
        }
    }

    drawVelocityNumbers(g);

    if (isPicking_) {
        const auto left = juce::jmin(pickStart_.x, pickEnd_.x);
        const auto area = getLocalBounds().withX(left).withWidth(
            juce::jmax(1, std::abs(pickEnd_.x - pickStart_.x)));
        g.setColour(ActiveTheme::getColour(ActiveTheme::TEXT_BRIGHT).withAlpha(0.12f));
        g.fillRect(area);
        g.setColour(ActiveTheme::getColour(ActiveTheme::TEXT_BRIGHT).withAlpha(0.5f));
        g.drawRect(area);
    }

    if (isLineDrawing_) {
        g.setColour(ActiveTheme::getColour(ActiveTheme::TEXT_BRIGHT).withAlpha(0.7f));
        g.drawLine(juce::Line<int>(lineStart_, lineEnd_).toFloat(), 1.5f);
    }

    // Draw ramp/curve line and handle when active
    if ((isRampDragging_ || isCurveHandleVisible_) && sortedSelectedIndices_.size() >= 2 &&
        clipId_ != INVALID_CLIP_ID) {
        const auto* curveClip = clipManager.getClip(clipId_);
        if (curveClip && curveClip->isMidi()) {
            // Compute absolute offset for beat->pixel
            double clipAbsOffset = 0.0;
            if (!relativeMode_) {
                double tempo = 120.0;
                if (auto* controller = TimelineController::getCurrent()) {
                    tempo = controller->getState().tempo.bpm;
                }
                clipAbsOffset = timelineStartBeats(*curveClip, tempo);
            }

            // Draw curve line through selected notes
            juce::Path curvePath;
            bool started = false;

            double firstBeat = curveClip->midiNotes[sortedSelectedIndices_.front()].startBeat;
            double lastBeat = curveClip->midiNotes[sortedSelectedIndices_.back()].startBeat;
            double beatRange = lastBeat - firstBeat;

            if (beatRange > 0.0) {
                // Draw smooth curve with multiple segments
                constexpr int numSegments = 40;
                for (int seg = 0; seg <= numSegments; ++seg) {
                    float t = static_cast<float>(seg) / static_cast<float>(numSegments);
                    double beat = firstBeat + t * beatRange;
                    int vel = interpolateVelocity(t);
                    auto px = static_cast<float>(beatToPixel(beat + clipAbsOffset));
                    auto py = static_cast<float>(velocityToY(vel));

                    if (!started) {
                        curvePath.startNewSubPath(px, py);
                        started = true;
                    } else {
                        curvePath.lineTo(px, py);
                    }
                }

                g.setColour(ActiveTheme::getColour(ActiveTheme::TEXT_BRIGHT).withAlpha(0.6f));
                g.strokePath(curvePath, juce::PathStrokeType(1.5f));
            }

            // Draw curve handle
            if (isCurveHandleVisible_ && !isRampDragging_) {
                auto hx = static_cast<float>(curveHandleX_);
                auto hy = static_cast<float>(curveHandleY_);
                auto hs = static_cast<float>(CURVE_HANDLE_SIZE);

                // Diamond shape
                juce::Path diamond;
                diamond.startNewSubPath(hx, hy - hs);
                diamond.lineTo(hx + hs, hy);
                diamond.lineTo(hx, hy + hs);
                diamond.lineTo(hx - hs, hy);
                diamond.closeSubPath();

                g.setColour(isCurveHandleDragging_
                                ? ActiveTheme::getColour(ActiveTheme::TEXT_BRIGHT)
                                : ActiveTheme::getColour(ActiveTheme::TEXT_BRIGHT).withAlpha(0.8f));
                g.fillPath(diamond);
                g.setColour(ActiveTheme::getColour(ActiveTheme::TEXT_DARK).withAlpha(0.5f));
                g.strokePath(diamond, juce::PathStrokeType(1.0f));
            }
        }
    }

    // Draw top border
    g.setColour(ActiveTheme::getColour(ActiveTheme::BORDER));
    g.drawHorizontalLine(0, 0.0f, static_cast<float>(bounds.getWidth()));
}

void VelocityLaneComponent::mouseDown(const juce::MouseEvent& e) {
    // Check for curve handle click first
    if (isCurveHandleVisible_ && hitTestCurveHandle(e.x, e.y)) {
        isCurveHandleDragging_ = true;
        curveHandleDragStartY_ = e.y;
        curveHandleDragStartAmount_ = curveAmount_;
        return;
    }

    // Alt+click with 2+ selected notes: start ramp drag
    if (e.mods.isAltDown() && selectedNoteIndices_.size() >= 2) {
        const auto* clip = ClipManager::getInstance().getClip(clipId_);
        if (clip && clip->isMidi()) {
            // Filter out stale indices and sort by beat position
            sortedSelectedIndices_.clear();
            for (size_t idx : selectedNoteIndices_) {
                if (idx < clip->midiNotes.size())
                    sortedSelectedIndices_.push_back(idx);
            }
            if (sortedSelectedIndices_.size() < 2)
                return;
            const auto startBeatOf = [&clip](size_t index) {
                return clip->midiNotes[index].startBeat;
            };
            std::ranges::sort(sortedSelectedIndices_, {}, startBeatOf);

            isRampDragging_ = true;
            isCurveHandleVisible_ = false;
            curveAmount_ = 0.0f;
            rampStartVelocity_ = yToVelocity(e.y);
            rampEndVelocity_ = rampStartVelocity_;
            updatePreviewVelocities();
            repaint();
            return;
        }
    }

    // Clear ramp/curve visual state
    isCurveHandleVisible_ = false;
    isCurveHandleDragging_ = false;
    curveAmount_ = 0.0f;
    previewVelocities_.clear();

    if (e.mods.isPopupMenu()) {
        isLineDrawing_ = true;
        lineStart_ = lineEnd_ = e.getPosition();
        return;
    }

    if (e.mods.isCommandDown() && !e.mods.isAltDown()) {
        isPicking_ = true;
        pickStart_ = pickEnd_ = e.getPosition();
        repaint();
        return;
    }

    if (e.mods.isShiftDown() && !e.mods.isAltDown()) {
        isLevelling_ = true;
        paintLast_ = e.getPosition();
        levelVelocities(paintLast_);
        repaint();
        return;
    }

    isPainting_ = true;
    paintLast_ = e.getPosition();
    paintVelocities(paintLast_, paintLast_, kPaintReach);
    // A press anywhere under a note's tick takes that note too.
    if (previewVelocities_.empty()) {
        if (const auto* clip = ClipManager::getInstance().getClip(clipId_);
            clip != nullptr && clip->isMidi()) {
            const double beat = pixelToBeat(e.x) - (relativeMode_ ? 0.0 : clipStartBeats_);
            for (size_t i = 0; i < clip->midiNotes.size(); ++i) {
                const auto& note = clip->midiNotes[i];
                if (passesFilter(note) && paintsNote(i) && beat >= note.startBeat &&
                    beat < note.startBeat + note.lengthBeats)
                    previewVelocities_[i] = juce::jlimit(1, 127, yToVelocity(e.y));
            }
        }
    }
    repaint();
}

bool VelocityLaneComponent::paintsNote(size_t index) const {
    return selectedNoteIndices_.size() < 2 || std::ranges::contains(selectedNoteIndices_, index);
}

void VelocityLaneComponent::paintVelocities(juce::Point<int> from, juce::Point<int> to,
                                            int reach) {
    const auto* clip = ClipManager::getInstance().getClip(clipId_);
    if (clip == nullptr || !clip->isMidi())
        return;
    const int lo = juce::jmin(from.x, to.x) - reach;
    const int hi = juce::jmax(from.x, to.x) + reach;
    for (size_t i = 0; i < clip->midiNotes.size(); ++i) {
        const auto& note = clip->midiNotes[i];
        if (!passesFilter(note) || !paintsNote(i))
            continue;
        const int x = beatToPixel(relativeMode_ ? note.startBeat : clipStartBeats_ + note.startBeat);
        if (x < lo || x > hi)
            continue;
        const float t = to.x == from.x ? 1.0f
                                       : juce::jlimit(0.0f, 1.0f,
                                                      static_cast<float>(x - from.x) /
                                                          static_cast<float>(to.x - from.x));
        const int y = juce::roundToInt(static_cast<float>(from.y) +
                                       t * static_cast<float>(to.y - from.y));
        previewVelocities_[i] = juce::jlimit(1, 127, yToVelocity(y));
    }
}

void VelocityLaneComponent::commitPreviewVelocities() {
    std::vector<std::pair<size_t, int>> velocities(previewVelocities_.begin(),
                                                   previewVelocities_.end());
    previewVelocities_.clear();
    if (!velocities.empty() && onMultiVelocityChanged) {
        const bool oneValue = std::ranges::all_of(velocities, [&velocities](const auto& entry) {
            return entry.second == velocities.front().second;
        });
        const auto heard = std::ranges::min_element(velocities)->first;
        onMultiVelocityChanged(clipId_, std::move(velocities));
        if (oneValue) {
            auditionNote_ = heard;
            startTimer(1);
        }
    }
    repaint();
}

void VelocityLaneComponent::mouseDrag(const juce::MouseEvent& e) {
    if (isRampDragging_) {
        int newEnd = yToVelocity(e.y);
        if (newEnd != rampEndVelocity_) {
            rampEndVelocity_ = newEnd;
            updatePreviewVelocities();
            repaint();
        }
        return;
    }

    if (isCurveHandleDragging_) {
        // Map Y delta to curve amount (-1..1)
        int deltaY = curveHandleDragStartY_ - e.y;  // up = positive
        float newAmount = curveHandleDragStartAmount_ + deltaY / 100.0f;
        newAmount = juce::jlimit(-1.0f, 1.0f, newAmount);
        if (newAmount != curveAmount_) {
            curveAmount_ = newAmount;
            updatePreviewVelocities();
            updateCurveHandle();
            repaint();
        }
        return;
    }

    if (isPicking_) {
        pickEnd_ = e.getPosition();
        repaint();
        return;
    }

    if (isLevelling_) {
        levelVelocities(e.getPosition());
        paintLast_ = e.getPosition();
        repaint();
        return;
    }

    if (isLineDrawing_) {
        lineEnd_ = e.getPosition();
        previewVelocities_.clear();
        paintVelocities(lineStart_, lineEnd_, 0);
        repaint();
        return;
    }

    if (isPainting_) {
        paintVelocities(paintLast_, e.getPosition(), kPaintReach);
        paintLast_ = e.getPosition();
        repaint();
    }
}

void VelocityLaneComponent::mouseUp(const juce::MouseEvent& e) {
    if (isRampDragging_) {
        rampEndVelocity_ = yToVelocity(e.y);
        auto velocities = computeRampVelocities();

        if (!velocities.empty() && onMultiVelocityChanged) {
            onMultiVelocityChanged(clipId_, velocities);
        }

        isRampDragging_ = false;
        previewVelocities_.clear();

        // Show curve handle for post-ramp bezier adjustment
        isCurveHandleVisible_ = true;
        curveAmount_ = 0.0f;
        updateCurveHandle();
        repaint();
        return;
    }

    if (isCurveHandleDragging_) {
        isCurveHandleDragging_ = false;

        auto velocities = computeRampVelocities();
        if (!velocities.empty() && onMultiVelocityChanged) {
            onMultiVelocityChanged(clipId_, velocities);
        }

        previewVelocities_.clear();
        updateCurveHandle();
        repaint();
        return;
    }

    if (isPicking_) {
        isPicking_ = false;
        finishPicking();
        repaint();
        return;
    }

    if (isLineDrawing_ && !e.mouseWasDraggedSinceMouseDown()) {
        isLineDrawing_ = false;
        previewVelocities_.clear();
        repaint();
        showVelocityMenu(e.x);
        return;
    }

    if (isLineDrawing_ || isPainting_ || isLevelling_) {
        isLineDrawing_ = isPainting_ = isLevelling_ = false;
        commitPreviewVelocities();
    }
}

void VelocityLaneComponent::levelVelocities(juce::Point<int> to) {
    const auto* clip = ClipManager::getInstance().getClip(clipId_);
    if (clip == nullptr || !clip->isMidi())
        return;
    if (selectedNoteIndices_.size() >= 2) {
        for (const size_t i : selectedNoteIndices_)
            if (i < clip->midiNotes.size() && passesFilter(clip->midiNotes[i]))
                previewVelocities_[i] = 0;
    } else {
        paintVelocities(paintLast_, to, kPaintReach);
        if (previewVelocities_.empty())
            if (const size_t i = noteUnder(to.x); i != SIZE_MAX)
                previewVelocities_[i] = 0;
    }
    const int velocity = juce::jlimit(1, 127, yToVelocity(to.y));
    for (auto& entry : previewVelocities_)
        entry.second = velocity;
}

size_t VelocityLaneComponent::noteUnder(int x) const {
    if (const size_t near = findNoteAtX(x); near != SIZE_MAX)
        return near;
    const auto* clip = ClipManager::getInstance().getClip(clipId_);
    if (clip == nullptr || !clip->isMidi())
        return SIZE_MAX;
    const double beat = pixelToBeat(x) - (relativeMode_ ? 0.0 : clipStartBeats_);
    for (size_t i = 0; i < clip->midiNotes.size(); ++i) {
        const auto& note = clip->midiNotes[i];
        if (passesFilter(note) && beat >= note.startBeat &&
            beat < note.startBeat + note.lengthBeats)
            return i;
    }
    return SIZE_MAX;
}

std::vector<size_t> VelocityLaneComponent::targetsFor(size_t index) const {
    if (index == SIZE_MAX || std::ranges::contains(selectedNoteIndices_, index))
        return selectedNoteIndices_;
    return {index};
}

void VelocityLaneComponent::finishPicking() {
    const auto* clip = ClipManager::getInstance().getClip(clipId_);
    if (clip == nullptr || !clip->isMidi() || !onNotesPicked)
        return;
    std::vector<size_t> picked;
    if (std::abs(pickEnd_.x - pickStart_.x) < 4) {
        picked = selectedNoteIndices_;
        const size_t index = noteUnder(pickStart_.x);
        if (index == SIZE_MAX)
            picked.clear();
        else if (std::erase(picked, index) == 0)
            picked.push_back(index);
    } else {
        const auto [left, right] = std::minmax(pickStart_.x, pickEnd_.x);
        for (size_t i = 0; i < clip->midiNotes.size(); ++i) {
            const auto& note = clip->midiNotes[i];
            const int x =
                beatToPixel(relativeMode_ ? note.startBeat : clipStartBeats_ + note.startBeat);
            if (passesFilter(note) && x >= left - 2 && x <= right)
                picked.push_back(i);
        }
    }
    onNotesPicked(clipId_, picked);
}

void VelocityLaneComponent::showVelocityMenu(int x) {
    const auto targets = targetsFor(noteUnder(x));
    if (targets.empty())
        return;
    juce::PopupMenu menu;
    velocity_edits::addMenuItems(menu, targets.size());
    menu.showMenuAsync(juce::PopupMenu::Options(),
                       [notes = MenuNotes(clipId_, targets), pitch = noteFilter_](int result) {
                           velocity_edits::handleMenuResult(result, notes.clipId,
                                                            notes.currentIndices(), pitch);
                       });
}

void VelocityLaneComponent::mouseMove(const juce::MouseEvent& e) {
    if (const size_t index = noteUnder(e.x); index != hoveredNote_) {
        hoveredNote_ = index;
        repaint();
    }
}

void VelocityLaneComponent::mouseExit(const juce::MouseEvent&) {
    if (hoveredNote_ != SIZE_MAX) {
        hoveredNote_ = SIZE_MAX;
        repaint();
    }
}

void VelocityLaneComponent::mouseWheelMove(const juce::MouseEvent& e,
                                           const juce::MouseWheelDetails& wheel) {
    if (!isVelocityWheelGesture(e.mods)) {
        juce::Component::mouseWheelMove(e, wheel);
        return;
    }
    const float dy = wheel.isReversed ? -wheel.deltaY : wheel.deltaY;
    const size_t index = noteUnder(e.x);
    const auto targets = targetsFor(index);
    if (dy == 0.0f || targets.empty())
        return;
    adjustMidiNoteVelocities(clipId_, targets, dy > 0.0f ? 1 : -1);
    repaint();
    auditionNote_ = index != SIZE_MAX ? index : targets.front();
    startTimer(140);
}

void VelocityLaneComponent::timerCallback() {
    stopTimer();
    const auto* clip = ClipManager::getInstance().getClip(clipId_);
    if (clip != nullptr && clip->isMidi() && auditionNote_ < clip->midiNotes.size() &&
        onVelocityAudition)
        onVelocityAudition(clipId_, auditionNote_);
    auditionNote_ = SIZE_MAX;
}

void VelocityLaneComponent::drawVelocityNumbers(juce::Graphics& g) {
    const auto* clip = ClipManager::getInstance().getClip(clipId_);
    if (clip == nullptr || !clip->isMidi() || getHeight() < 40)
        return;
    struct Label {
        int rank, x, velocity;
    };
    std::vector<Label> labels;
    for (size_t i = 0; i < clip->midiNotes.size(); ++i) {
        const auto& note = clip->midiNotes[i];
        if (!passesFilter(note))
            continue;
        const int x =
            beatToPixel(relativeMode_ ? note.startBeat : clipStartBeats_ + note.startBeat);
        if (x < -kNumberWidth || x > getWidth())
            continue;
        const auto edited = previewVelocities_.find(i);
        const bool isEdited = edited != previewVelocities_.end();
        const int rank = isEdited || i == hoveredNote_                       ? 0
                         : std::ranges::contains(selectedNoteIndices_, i) ? 1
                                                                          : 2;
        labels.push_back({rank, x, isEdited ? edited->second : note.velocity});
    }
    // The note in hand is numbered first; the rest only where they have room.
    std::ranges::sort(labels, {}, [](const Label& l) { return std::pair(l.rank, l.x); });
    std::vector<int> taken;
    g.setFont(FontManager::getInstance().getUIFont(10.0f));
    for (const auto& label : labels) {
        if (std::ranges::any_of(taken,
                                [&](int x) { return std::abs(x - label.x) < kNumberWidth; }))
            continue;
        taken.push_back(label.x);
        const int tick = velocityToY(label.velocity);
        const int y = tick >= 14 ? tick - 13 : tick + 3;
        g.setColour(ActiveTheme::getColour(label.rank < 2 ? ActiveTheme::TEXT_BRIGHT
                                                          : ActiveTheme::TEXT_SECONDARY));
        ruin::drawText(g, juce::String(label.velocity), label.x + 3, y, kNumberWidth, 12,
                       juce::Justification::centredLeft, false);
    }
}

}  // namespace magda
