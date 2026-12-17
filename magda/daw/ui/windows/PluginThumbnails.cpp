// SPDX-FileCopyrightText: Conceptual Machines
// SPDX-License-Identifier: GPL-3.0-or-later

#include "PluginThumbnails.hpp"

#include <map>

#include "core/AppPaths.hpp"

#if JUCE_WINDOWS
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #include <windows.h>
#endif

namespace magda::plugin_thumbs {

namespace {

constexpr int kMaxWidth = 440;
constexpr int kCaptureDelayMs = 1800;

std::map<juce::String, juce::Image>& cache() {
    static std::map<juce::String, juce::Image> images;
    return images;
}

juce::String keyFor(const juce::String& pluginName) {
    return juce::File::createLegalFileName(pluginName.trim().toLowerCase()).replaceCharacter(' ',
                                                                                             '_');
}

#if JUCE_WINDOWS
/// The whole window as Windows composes it, which includes a plugin's own child windows.
/// @p fromScreen copies what is on the monitor, for editors PrintWindow returns empty.
juce::Image grabWindow(juce::Component& window, bool fromScreen) {
    auto* peer = window.getPeer();
    if (peer == nullptr)
        return {};
    auto* hwnd = static_cast<HWND>(peer->getNativeHandle());
    RECT rect{};
    if (!GetWindowRect(hwnd, &rect))
        return {};
    const int width = rect.right - rect.left, height = rect.bottom - rect.top;
    if (width < 32 || height < 32 || width > 8192 || height > 8192)
        return {};

    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;  // top-down rows
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;

    juce::Image image;
    HDC screen = GetDC(nullptr);
    HDC memory = CreateCompatibleDC(screen);
    void* bits = nullptr;
    if (HBITMAP bitmap = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &bits, nullptr, 0)) {
        auto* previous = SelectObject(memory, bitmap);
        constexpr UINT kRenderFullContent = 2;  // PW_RENDERFULLCONTENT: GPU-drawn editors too
        const bool drawn =
            fromScreen ? BitBlt(memory, 0, 0, width, height, screen, rect.left, rect.top, SRCCOPY)
                       : PrintWindow(hwnd, memory, kRenderFullContent);
        if (drawn && bits != nullptr) {
            GdiFlush();
            image = juce::Image(juce::Image::RGB, width, height, false, juce::SoftwareImageType{});
            juce::Image::BitmapData out(image, juce::Image::BitmapData::writeOnly);
            const auto* source = static_cast<const juce::uint8*>(bits);
            for (int y = 0; y < height; ++y) {
                const auto* in = source + static_cast<size_t>(y) * static_cast<size_t>(width) * 4;
                auto* line = out.getLinePointer(y);
                for (int x = 0; x < width; ++x, in += 4, line += out.pixelStride) {
                    line[0] = in[0];
                    line[1] = in[1];
                    line[2] = in[2];
                }
            }
        }
        SelectObject(memory, previous);
        DeleteObject(bitmap);
    }
    DeleteDC(memory);
    ReleaseDC(nullptr, screen);
    return image;
}
#endif

/// A capture that failed comes back as one flat colour.
bool looksBlank(const juce::Image& image) {
    const auto first = image.getPixelAt(image.getWidth() / 2, image.getHeight() / 2);
    for (int y = 1; y < 8; ++y)
        for (int x = 1; x < 8; ++x)
            if (image.getPixelAt(image.getWidth() * x / 8, image.getHeight() * y / 8) != first)
                return false;
    return true;
}

juce::Component::SafePointer<juce::Component>& editor() {
    static juce::Component::SafePointer<juce::Component> window;
    return window;
}

}  // namespace

juce::File fileFor(const juce::String& pluginName) {
    return paths::dataDir().getChildFile("PluginThumbs").getChildFile(keyFor(pluginName) + ".png");
}

juce::Image get(const juce::String& pluginName) {
    const auto key = keyFor(pluginName);
    auto& images = cache();
    if (const auto found = images.find(key); found != images.end())
        return found->second;
    const auto file = fileFor(pluginName);
    return images[key] = file.existsAsFile() ? juce::ImageFileFormat::loadFrom(file)
                                             : juce::Image();
}

bool has(const juce::String& pluginName) {
    return get(pluginName).isValid();
}

bool store(const juce::String& pluginName, juce::Image image) {
    if (image.getWidth() < 32 || image.getHeight() < 32 || looksBlank(image))
        return false;
    if (image.getWidth() > kMaxWidth)
        image = image.rescaled(kMaxWidth, image.getHeight() * kMaxWidth / image.getWidth(),
                               juce::Graphics::highResamplingQuality);
    const auto file = fileFor(pluginName);
    file.getParentDirectory().createDirectory();
    juce::TemporaryFile temp(file);
    {
        juce::FileOutputStream out(temp.getFile());
        if (!out.openedOk() || !juce::PNGImageFormat().writeImageToStream(image, out))
            return false;
    }
    if (!temp.overwriteTargetFileWithTemporary())
        return false;
    cache()[keyFor(pluginName)] = image;
    changes().sendChangeMessage();
    return true;
}

bool captureNow(juce::Component& window, const juce::String& pluginName) {
#if JUCE_WINDOWS
    auto* top = dynamic_cast<juce::ResizableWindow*>(&window);
    auto* content = top != nullptr ? top->getContentComponent() : nullptr;
    if (content == nullptr || !window.isShowing() || window.getWidth() <= 0)
        return false;
    for (const bool fromScreen : {false, true}) {
        auto image = grabWindow(window, fromScreen);
        if (image.isNull())
            continue;
        const double scale = static_cast<double>(image.getWidth()) / window.getWidth();
        const auto area =
            (window.getLocalArea(content, content->getLocalBounds()).toDouble() * scale)
                .getSmallestIntegerContainer()
                .getIntersection(image.getBounds());
        if (store(pluginName, image.getClippedImage(area)))
            return true;
    }
    return false;
#else
    juce::ignoreUnused(window, pluginName);
    return false;
#endif
}

void editorOpened(juce::Component& window) {
    editor() = &window;
    if (!progress().running)
        captureLater(window, window.getName());
}

juce::Component* lastEditor() {
    return editor().getComponent();
}

void forgetLastEditor() {
    editor() = nullptr;
}

Progress& progress() {
    static Progress state;
    return state;
}

void captureLater(juce::Component& window, const juce::String& pluginName) {
    if (pluginName.trim().isEmpty())
        return;
    juce::Timer::callAfterDelay(
        kCaptureDelayMs, [safe = juce::Component::SafePointer<juce::Component>(&window),
                          pluginName] {
            if (safe != nullptr)
                captureNow(*safe, pluginName);
        });
}

juce::ChangeBroadcaster& changes() {
    static juce::ChangeBroadcaster broadcaster;
    return broadcaster;
}

}  // namespace magda::plugin_thumbs
