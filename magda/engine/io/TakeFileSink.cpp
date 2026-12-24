// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include "io/TakeFileSink.hpp"

#include <algorithm>
#include <utility>

namespace magda::engine {

TakeFileSink::TakeFileSink(juce::File directory, juce::String baseName, AudioFileSpec spec,
                           RenderContext context)
    : directory_(std::move(directory)),
      baseName_(std::move(baseName)),
      spec_(spec),
      context_(context) {
    directory_.createDirectory();
}

bool TakeFileSink::markPassEnd(std::int64_t takeSample) {
    const auto write = boundaryWrite_.load(std::memory_order_relaxed);
    const auto read = boundaryRead_.load(std::memory_order_acquire);

    if (write - read >= kBoundaryCapacity)
        return false;

    boundaries_[static_cast<std::size_t>(write % kBoundaryCapacity)] = takeSample;
    boundaryWrite_.store(write + 1, std::memory_order_release);
    return true;
}

std::optional<std::int64_t> TakeFileSink::peekBoundary() const {
    const auto read = boundaryRead_.load(std::memory_order_relaxed);

    if (boundaryWrite_.load(std::memory_order_acquire) == read)
        return {};

    return boundaries_[static_cast<std::size_t>(read % kBoundaryCapacity)];
}

void TakeFileSink::popBoundary() {
    boundaryRead_.store(boundaryRead_.load(std::memory_order_relaxed) + 1,
                        std::memory_order_release);
}

bool TakeFileSink::writeAudio(juce::dsp::AudioBlock<const float> audio, int numSamples) {
    auto offset = 0;

    while (offset < numSamples) {
        // Boundaries first: one already reached ends the pass before anything
        // more goes into it, and two in a row are a pass that captured nothing.
        for (auto boundary = peekBoundary(); boundary && *boundary <= written_;
             boundary = peekBoundary()) {
            closePass();
            popBoundary();
        }

        auto chunk = numSamples - offset;
        if (const auto boundary = peekBoundary(); boundary)
            chunk = static_cast<int>(std::min<std::int64_t>(chunk, *boundary - written_));

        if (!writeToPass(audio.getSubBlock(static_cast<std::size_t>(offset),
                                           static_cast<std::size_t>(chunk)),
                         chunk))
            return false;

        offset += chunk;
        written_ += chunk;
    }

    return true;
}

bool TakeFileSink::writeToPass(juce::dsp::AudioBlock<const float> audio, int numSamples) {
    if (failed_)
        return false;

    if (pass_ == nullptr) {
        passFile_ = nextFile();
        pass_ = AudioFileSink::create(passFile_, spec_, context_);

        if (pass_ == nullptr) {
            failed_ = true;
            return false;
        }

        pass_->keepPartialOnFailure();
    }

    pass_->write(audio, numSamples);

    if (pass_->failed()) {
        failed_ = true;
        return false;
    }

    return true;
}

void TakeFileSink::closePass() {
    if (pass_ == nullptr)
        return;

    const auto samples = pass_->samplesWritten();
    const auto stored = pass_->close();
    const auto placed = pass_->placed();

    pass_.reset();

    if (!stored)
        failed_ = true;

    // A pass that broke part-way is still what was played up to there.
    if (placed && samples > 0)
        passes_.push_back(
            {passFile_, samples,
             context_.sampleRate > 0.0 ? static_cast<double>(samples) / context_.sampleRate : 0.0});
}

void TakeFileSink::finish() {
    closePass();
}

bool TakeFileSink::cutLeadIn(std::int64_t firstSample) {
    // A lossy pass would be encoded a second time to move its start.
    if (passes_.empty() || isLossy(spec_.format))
        return false;

    auto& pass = passes_.front();
    if (firstSample <= 0 || firstSample >= pass.samples)
        return false;

    juce::AudioFormatManager formats;
    formats.registerBasicFormats();

    const std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(pass.file));
    const auto channels = juce::jmax(1, context_.numChannels);

    if (reader == nullptr || reader->lengthInSamples != pass.samples ||
        static_cast<int>(reader->numChannels) != channels)
        return false;

    // Undithered: the samples are already on the file's grid, and at
    // 2^(bits-1) to a code (io/PcmQuantiser.cpp) they come back as they went.
    auto spec = spec_;
    spec.dither = DitherMode::none;

    const auto file = nextFile();
    auto kept = AudioFileSink::create(file, spec, context_);
    if (kept == nullptr)
        return false;

    constexpr auto kCopySamples = 1 << 15;
    juce::AudioBuffer<float> block(channels, kCopySamples);

    auto copied = true;
    for (auto at = firstSample; copied && at < pass.samples;) {
        const auto left = pass.samples - at;
        const auto count = static_cast<int>(std::min<std::int64_t>(kCopySamples, left));

        copied = reader->read(block.getArrayOfWritePointers(), channels, at, count);
        kept->write(block, count);
        at += count;
    }

    if (!copied || !kept->close()) {
        // Only a copy this call put there itself, which nothing points at yet.
        kept->close();
        if (kept->placed())
            file.deleteFile();

        return false;
    }

    const auto samples = pass.samples - firstSample;
    pass = {file, samples,
            context_.sampleRate > 0.0 ? static_cast<double>(samples) / context_.sampleRate : 0.0};
    return true;
}

juce::File TakeFileSink::nextFile() {
    for (auto index = nextIndex_;; ++index) {
        auto file = directory_.getChildFile(baseName_ + "_" + juce::String(index) +
                                            extensionFor(spec_.format));

        if (!file.exists()) {
            nextIndex_ = index + 1;
            return file;
        }
    }
}

}  // namespace magda::engine
