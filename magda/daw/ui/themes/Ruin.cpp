// SPDX-License-Identifier: GPL-3.0-or-later
#include <list>
#include <unordered_map>

#include "ActiveTheme.hpp"
#include "RuinInput.hpp"
#include "RuinPaint.hpp"

namespace magda::ruin {
namespace {
// Windows x64 C ABI of ruin-capi 0.185.1. Only load the versioned runtime beside MAGDA.
struct Frame {
    uint32_t width, height;
    const uint8_t* pixels;
    size_t length;
};

struct Box {
    float x, y, width, height;
};

struct Renderer {
    juce::DynamicLibrary dll;
    void* (*parse)(const char*, size_t) = nullptr;
    uint32_t (*update)(void*, uint32_t, uint32_t, float) = nullptr;
    uint32_t (*render)(void*, Frame*) = nullptr;
    void (*release)(Frame*) = nullptr;
    void (*destroy)(void*) = nullptr;
    uint64_t (*element)(void*, const char*, size_t) = nullptr;
    uint32_t (*rect)(void*, uint64_t, Box*) = nullptr;
    uint64_t (*hitTest)(void*, float, float) = nullptr;
    uint32_t (*insert)(void*, uint64_t, uint64_t, const char*, size_t, uint64_t*, size_t,
                       size_t*) = nullptr;
    uint32_t (*remove)(void*, uint64_t) = nullptr;
    // Reuse the parsed sheet and font cache on raster misses. No editor data is retained
    // in the DOM between paints. Recycle it periodically to bound the node arena.
    void* canvas = nullptr;
    uint64_t root = 0;
    unsigned renders = 0;
    ~Renderer() {
        if (canvas)
            destroy(canvas);
    }
    bool ready = false;
    juce::String css;
    std::list<std::string> recent;
    struct Entry {
        juce::Image image;
        std::list<std::string>::iterator position;
    };
    std::unordered_map<std::string, Entry> cache;
    size_t bytes = 0;

    Renderer() {
#if JUCE_WINDOWS && JUCE_64BIT
        static_assert(sizeof(Frame) == 24);
        if (juce::SystemStats::getEnvironmentVariable("MAGDA_RUIN", {}) == "0")
            return;
        auto dir =
            juce::File::getSpecialLocation(juce::File::currentExecutableFile).getParentDirectory();
        auto sheet = dir.getChildFile("magda-ruin.css");
        if (!sheet.existsAsFile() || sheet.getSize() > 65536)
            return;
        css = sheet.loadFileAsString();
        if (css.trim().isEmpty() ||
            !dll.open(dir.getChildFile("ruin_capi_0_185_1.dll").getFullPathName()))
            return;
        const auto version = reinterpret_cast<uint32_t (*)()>(dll.getFunction("ruin_abi_version"));
        if (!version || version() != 19u)
            return;
        parse = reinterpret_cast<decltype(parse)>(dll.getFunction("ruin_document_from_html"));
        update = reinterpret_cast<decltype(update)>(dll.getFunction("ruin_document_update"));
        render = reinterpret_cast<decltype(render)>(dll.getFunction("ruin_document_render_cpu"));
        release = reinterpret_cast<decltype(release)>(dll.getFunction("ruin_image_free"));
        destroy = reinterpret_cast<decltype(destroy)>(dll.getFunction("ruin_document_free"));
        element = reinterpret_cast<decltype(element)>(dll.getFunction("ruin_document_element"));
        rect = reinterpret_cast<decltype(rect)>(dll.getFunction("ruin_document_element_rect"));
        hitTest = reinterpret_cast<decltype(hitTest)>(dll.getFunction("ruin_document_hit_test"));
        insert = reinterpret_cast<decltype(insert)>(dll.getFunction("ruin_document_insert_html"));
        remove = reinterpret_cast<decltype(remove)>(dll.getFunction("ruin_document_remove"));
        ready = parse && update && render && release && destroy && element && rect && hitTest &&
                insert && remove;
#endif
    }

    juce::Image raster(const juce::String& body, int width, int height, float scale) {
        if (!canvas || renders >= 1024) {
            if (canvas)
                destroy(canvas);
            const auto markup = "<style>" + css + "</style><div id='canvas'></div>";
            canvas = parse(markup.toRawUTF8(), markup.getNumBytesAsUTF8());
            if (!canvas)
                return {};
            root = element(canvas, "canvas", 6);
            renders = 0;
        }
        uint64_t child = 0;
        size_t count = 0;
        if (!root ||
            insert(canvas, root, 0, body.toRawUTF8(), body.getNumBytesAsUTF8(), &child, 1,
                   &count) ||
            !child || count != 1)
            return {};
        ++renders;
        update(canvas, static_cast<uint32_t>(width), static_cast<uint32_t>(height), scale);
        Frame frame{};
        const auto status = render(canvas, &frame);
        const auto removed = remove(canvas, child);
        if (status != 0)
            return {};
        if (removed != 0) {
            release(&frame);
            return {};
        }
        juce::Image image;
        if (frame.pixels && frame.width == static_cast<uint32_t>(width) &&
            frame.height == static_cast<uint32_t>(height) &&
            frame.length == static_cast<size_t>(width) * height * 4) {
            image = juce::Image(juce::Image::ARGB, width, height, false, juce::SoftwareImageType());
            juce::Image::BitmapData data(image, juce::Image::BitmapData::writeOnly);
            auto* src = frame.pixels;
            for (int y = 0; y < height; ++y) {
                auto* dst = reinterpret_cast<juce::PixelARGB*>(data.getLinePointer(y));
                for (int x = 0; x < width; ++x, src += 4) {
                    dst[x].setARGB(src[3], src[0], src[1], src[2]);
                    dst[x].premultiply();
                }
            }
        }
        release(&frame);
        return image;
    }

    juce::Image lookup(const juce::String& markup, int w, int h, float scale) {
        auto key =
            (juce::String(w) + "/" + juce::String(h) + "/" + juce::String(scale, 3) + "/" + markup)
                .toStdString();
        if (auto found = cache.find(key); found != cache.end()) {
            recent.splice(recent.begin(), recent, found->second.position);
            return found->second.image;
        }
        auto image = raster(markup, w, h, scale);
        if (image.isNull()) {
            ready = false;
            return {};
        }
        bytes += static_cast<size_t>(w) * h * 4;
        recent.push_front(key);
        cache.emplace(key, Entry{image, recent.begin()});
        while (bytes > 32 * 1024 * 1024 || cache.size() > 1024) {
            auto oldest = cache.find(recent.back());
            const auto& old = oldest->second.image;
            bytes -= static_cast<size_t>(old.getWidth()) * old.getHeight() * 4;
            cache.erase(oldest);
            recent.pop_back();
        }
        return image;
    }
};

Renderer& renderer() {
    static Renderer instance;
    return instance;
}

// Inter is bundled with Ruin. Leave other scripts and symbol fonts to JUCE's fallback chain.
bool supported(const juce::String& s) {
    return s.length() <= 512 && s.getNumBytesAsUTF8() == static_cast<size_t>(s.length()) &&
           !s.containsAnyOf("\r\n");
}
}  // namespace

bool available() {
    auto* manager = juce::MessageManager::getInstanceWithoutCreating();
    return manager && manager->isThisTheMessageThread() && renderer().ready;
}

namespace {
struct Layout {
    std::shared_ptr<void> doc;
    std::vector<Rect> cells;
    std::vector<uint64_t> nodes;
};
bool resolve(Rect bounds, Axis axis, std::span<const int> sizes, std::span<Rect> slots, int gap,
             const juce::Point<int>* point, int* target) {
    if (bounds.isEmpty() || sizes.empty() || (!point && sizes.size() != slots.size()) ||
        sizes.size() > 128 || gap < 0 || gap > 4096 || !available())
        return false;
    const bool rowAxis = axis == Axis::row;
    const int extent = rowAxis ? bounds.getWidth() : bounds.getHeight();
    // Build markup only for new geometry, never for a repeated pointer move.
    std::string key;
    const int info[] = {bounds.getWidth(), bounds.getHeight(), gap, static_cast<int>(axis)};
    key.append(reinterpret_cast<const char*>(info), sizeof(info));
    key.append(reinterpret_cast<const char*>(sizes.data()), sizes.size_bytes());
    auto& api = renderer();
    static std::unordered_map<std::string, Layout> layouts;
    auto entry = layouts.find(key);
    if (entry == layouts.end()) {
        int fixed = gap * (static_cast<int>(sizes.size()) - 1);
        int weight = 0;
        juce::String body = "<div class='surface flow " +
                            juce::String(rowAxis ? "across" : "down") +
                            "' style='gap:" + juce::String(gap) + "px'>";
        for (size_t i = 0; i < sizes.size(); ++i) {
            const int size = sizes[i];
            if (size < -4096 || size > 65536)
                return false;
            fixed += juce::jmax(0, size);
            weight += juce::jmax(0, -size);
            const auto basis =
                size < 0 ? juce::String(-size) + " 1 0px" : "0 0 " + juce::String(size) + "px";
            body << "<div id='cell" << static_cast<int>(i) << "' style='flex:" << basis
                 << "'></div>";
        }
        if (fixed > extent || (weight && fixed == extent))
            return false;
        body << "</div>";
        const auto page = "<style>" + api.css + "</style>" + body;
        auto* doc = api.parse(page.toRawUTF8(), page.getNumBytesAsUTF8());
        if (!doc)
            return false;
        api.update(doc, bounds.getWidth(), bounds.getHeight(), 1.f);
        Layout layout;
        layout.doc = std::shared_ptr<void>(doc, api.destroy);
        auto& cells = layout.cells;
        int cursor = 0;
        for (size_t i = 0; i < sizes.size(); ++i) {
            juce::String id = "cell" + juce::String(static_cast<int>(i));
            Box box{};
            auto node = api.element(doc, id.toRawUTF8(), id.getNumBytesAsUTF8());
            if (!node || api.rect(doc, node, &box) != 0)
                break;
            auto area =
                juce::Rectangle<float>(box.x, box.y, box.width, box.height).toNearestIntEdges();
            int size = rowAxis ? area.getWidth() : area.getHeight();
            if ((rowAxis ? area.getX() : area.getY()) != cursor ||
                (rowAxis ? area.getY() : area.getX()) != 0 ||
                (rowAxis ? area.getHeight() : area.getWidth()) !=
                    (rowAxis ? bounds.getHeight() : bounds.getWidth()) ||
                (sizes[i] >= 0 ? size != sizes[i] : size <= 0) || cursor + size > extent)
                break;
            layout.nodes.push_back(node);
            cells.push_back(area);
            cursor += size + gap;
        }
        if (cells.size() != sizes.size() || (weight && cursor - gap != extent))
            return false;
        if (layouts.size() >= 32)
            layouts.clear();
        entry = layouts.emplace(key, std::move(layout)).first;
    }
    const auto& layout = entry->second;
    if (point) {
        const auto local = *point - bounds.getPosition();
        const auto node = api.hitTest(layout.doc.get(), local.x + .5f, local.y + .5f);
        for (size_t i = 0; i < layout.nodes.size(); ++i)
            if (layout.nodes[i] == node) {
                *target = static_cast<int>(i);
                break;
            }
    } else {
        for (size_t i = 0; i < sizes.size(); ++i)
            slots[i] = layout.cells[i].translated(bounds.getX(), bounds.getY());
    }
    return true;
}
}  // namespace

bool flow(Rect bounds, Axis axis, std::span<const int> sizes, std::span<Rect> slots, int gap) {
    return resolve(bounds, axis, sizes, slots, gap, nullptr, nullptr);
}

int hit(Rect bounds, Axis axis, std::span<const int> sizes, juce::Point<int> point, int gap) {
    int target = -1;
    if (bounds.contains(point))
        resolve(bounds, axis, sizes, {}, gap, &point, &target);
    return target;
}

int pitchRow(int y, int height, int rows) {
    if (height <= 0 || rows <= 0)
        return 0;
    y = juce::jlimit(0, height * rows - 1, y);
    // Bound the retained layout to one octave even for the unfolded 128-key view.
    const int group = 12 * height;
    const int start = y / group;
    std::array<int, 12> keys;
    keys.fill(height);
    const int index = hit({0, 0, 8, group}, Axis::column, keys, {4, y % group});
    return index < 0 ? y / height : start * 12 + index;
}

Grips grips(int width, int edge, bool inclusiveEnd) {
    // A short event still needs a draggable centre. Keep each target disjoint.
    const int cap = juce::jmax(0, width / 3);
    return {width, juce::jlimit(0, cap, edge), juce::jlimit(0, cap, edge - (inclusiveEnd ? 0 : 1))};
}

Part Grips::at(int x) const {
    // Normalize the interior to one column. Deep zoom does not allocate a document
    // per note length or change the grab width at the ends.
    if (x >= 0 && x < width && left && right && available()) {
        const std::array<int, 3> widths{left, -1, right};
        const int local = x < left ? x : x >= width - right ? left + 1 + x - (width - right) : left;
        const int item = hit({0, 0, left + 1 + right, 8}, Axis::row, widths, {local, 4});
        if (item >= 0)
            return static_cast<Part>(item);
    }
    return x < left ? Part::start : x >= width - right ? Part::end : Part::move;
}

bool browserFilters(juce::Rectangle<int> area, std::array<juce::Rectangle<int>, 4>& result) {
    if (area.getWidth() < 96 || area.getHeight() < 8 || !available())
        return false;
    auto& api = renderer();
    const auto page =
        "<style>" + api.css +
        "</style><div class=\"surface filters\">"
        "<div id=\"a\"></div><div id=\"i\"></div><div id=\"f\"></div><div id=\"s\"></div></div>";
    auto* doc = api.parse(page.toRawUTF8(), page.getNumBytesAsUTF8());
    if (!doc)
        return false;
    api.update(doc, static_cast<uint32_t>(area.getWidth()), static_cast<uint32_t>(area.getHeight()),
               1.f);
    const char ids[] = "aifs";
    int left = area.getX();
    bool valid = true;
    for (size_t i = 0; i < result.size(); ++i) {
        Box box{};
        const auto node = api.element(doc, ids + i, 1);
        if (!node || api.rect(doc, node, &box) != 0) {
            valid = false;
            break;
        }
        auto item = juce::Rectangle<float>(box.x, box.y, box.width, box.height)
                        .toNearestIntEdges()
                        .translated(area.getX(), area.getY());
        if (!area.contains(item) || item.getX() < left || item.isEmpty()) {
            valid = false;
            break;
        }
        left = item.getRight();
        result[i] = item;
    }
    api.destroy(doc);
    return valid;
}

juce::String colour(juce::Colour value) {
    auto argb = value.toDisplayString(true);
    return "#" + argb.substring(2) + argb.substring(0, 2);
}

juce::String escape(const juce::String& text) {
    return text.replace("&", "&amp;")
        .replace("<", "&lt;")
        .replace(">", "&gt;")
        .replace("\"", "&quot;")
        .replace("'", "&#39;");
}

bool draw(juce::Graphics& g, juce::Rectangle<int> bounds, const juce::String& classes,
          const juce::String& content, const juce::String& style) {
    if (bounds.isEmpty() || !available())
        return false;
    if (!g.clipRegionIntersects(bounds))
        return true;
    const auto scale = juce::jlimit(1.f, 3.f, g.getInternalContext().getPhysicalPixelScaleFactor());
    const int w = juce::roundToInt(bounds.getWidth() * scale);
    const int h = juce::roundToInt(bounds.getHeight() * scale);
    if (w > 8192 || h > 4096 || w * h > 1024 * 1024)
        return false;
    auto markup =
        "<div class=\"surface " + classes + "\" style=\"" + style + "\">" + content + "</div>";
    auto image = renderer().lookup(markup, w, h, scale);
    if (image.isNull())
        return false;
    juce::Graphics::ScopedSaveState state(g);
    g.setOpacity(1.f);
    g.drawImage(image, bounds.toFloat(), juce::RectanglePlacement::stretchToFit);
    return true;
}

// Render long tracks and full-window surfaces from a small CSS tile. Resizing and meter
// movement change the destination only. Corners and borders keep their physical width.
void surface(juce::Graphics& g, Rect area, Surface role, juce::Colour fill, juce::Colour edge,
             int radius) {
    if (area.isEmpty() || !g.clipRegionIntersects(area))
        return;
    juce::Graphics::ScopedSaveState save(g);
    radius = juce::jlimit(0, juce::jmin(area.getWidth(), area.getHeight()) / 2, radius);
    if (available()) {
        static constexpr const char* names[] = {"panel", "rail",      "well",  "raised", "clip",
                                                "note",  "selection", "meter", "fader"};
        const int pad = edge.isTransparent() && !radius ? 0 : radius + 1;
        const int w = juce::jmin(area.getWidth(), pad * 2 + 8);
        const int h = juce::jmin(area.getHeight(), pad * 2 + 32);
        const auto scale =
            juce::jlimit(1.f, 3.f, g.getInternalContext().getPhysicalPixelScaleFactor());
        const juce::String markup = "<div class='surface skin " +
                                    juce::String(names[static_cast<int>(role)]) +
                                    "' style='--base:" + colour(fill) + ";--edge:" + colour(edge) +
                                    ";border-radius:" + juce::String(radius) + "px'></div>";
        auto tile = renderer().lookup(markup, juce::roundToInt(w * scale),
                                      juce::roundToInt(h * scale), scale);
        if (tile.isValid()) {
            g.setOpacity(1.f);
            if (w == area.getWidth() && h == area.getHeight()) {
                g.drawImage(tile, area.toFloat(), juce::RectanglePlacement::stretchToFit);
                return;
            }
            const int px = w == area.getWidth() ? 0 : pad;
            const int py = h == area.getHeight() ? 0 : pad;
            const int sx = juce::roundToInt(px * scale), sy = juce::roundToInt(py * scale);
            const int dx[] = {area.getX(), area.getX() + px, area.getRight() - px, area.getRight()};
            const int dy[] = {area.getY(), area.getY() + py, area.getBottom() - py,
                              area.getBottom()};
            const int tx[] = {0, sx, tile.getWidth() - sx, tile.getWidth()};
            const int ty[] = {0, sy, tile.getHeight() - sy, tile.getHeight()};
            for (int y = 0; y < 3; ++y)
                for (int x = 0; x < 3; ++x)
                    if (dx[x + 1] > dx[x] && dy[y + 1] > dy[y])
                        g.drawImage(tile, dx[x], dy[y], dx[x + 1] - dx[x], dy[y + 1] - dy[y], tx[x],
                                    ty[y], tx[x + 1] - tx[x], ty[y + 1] - ty[y]);
            return;
        }
    }
    g.setColour(fill);
    if (radius)
        g.fillRoundedRectangle(area.toFloat(), static_cast<float>(radius));
    else
        g.fillRect(area);
    if (!edge.isTransparent()) {
        g.setColour(edge);
        g.drawRoundedRectangle(area.toFloat().reduced(.5f), static_cast<float>(radius), 1.f);
    }
}

namespace {
bool mask(juce::Graphics& g, juce::Rectangle<float> r, const juce::String& markup) {
    if (r.isEmpty() || !g.clipRegionIntersects(r.getSmallestIntegerContainer()))
        return true;
    const float scale =
        juce::jlimit(1.f, 3.f, g.getInternalContext().getPhysicalPixelScaleFactor());
    const int w = juce::roundToInt(r.getWidth() * scale),
              h = juce::roundToInt(r.getHeight() * scale);
    if (w < 1 || h < 1 || w > 4096 || h > 2048 || w * h > 262144)
        return false;
    auto image = renderer().lookup(markup, w, h, scale);
    if (image.isNull())
        return false;
    g.drawImage(image, r, juce::RectanglePlacement::stretchToFit, true);
    return true;
}

bool glyphs(juce::Graphics& g, const juce::String& s, juce::Rectangle<float> r,
            juce::Justification j, bool ellipsis) {
    if (s.isEmpty() || r.isEmpty() || !g.clipRegionIntersects(r.getSmallestIntegerContainer()))
        return true;
    if (!available() || !supported(s) || s.containsChar('\t'))
        return false;
    const auto font = g.getCurrentFont();
    // Preserve explicit symbol faces, tabular readouts, emphasis and localized runs.
    const auto family = font.getTypefaceName();
    if (font.isItalic() || font.isUnderlined() || family.containsIgnoreCase("mono") ||
        family.containsIgnoreCase("symbol") || family.containsIgnoreCase("icon"))
        return false;
    const auto vertical = j.testFlags(juce::Justification::top)      ? "flex-start"
                          : j.testFlags(juce::Justification::bottom) ? "flex-end"
                                                                     : "center";
    const auto horizontal = j.testFlags(juce::Justification::right)                 ? "end"
                            : j.testFlags(juce::Justification::horizontallyCentred) ? "centre"
                                                                                    : "";
    const juce::String markup =
        "<div class='surface line " + juce::String(horizontal) +
        "' style='align-items:" + vertical +
        ";color:#fff;font-size:" + juce::String(font.getHeight() * .86f, 2) +
        "px;font-weight:" + (font.isBold() ? "650" : "450") + "'><div class='literal" +
        (ellipsis ? " ellipsis" : "") + "'>" + escape(s) + "</div></div>";
    return mask(g, r, markup);
}
}  // namespace

void drawText(juce::Graphics& g, const juce::String& s, juce::Rectangle<float> r,
              juce::Justification j, bool ellipsis) {
    if (!glyphs(g, s, r, j, ellipsis))
        g.drawText(s, r, j, ellipsis);
}
void drawFittedText(juce::Graphics& g, const juce::String& s, Rect r, juce::Justification j,
                    int lines, float minScale) {
    if (lines != 1 || minScale > 0.f || !glyphs(g, s, r.toFloat(), j, true))
        g.drawFittedText(s, r, j, lines, minScale);
}
void fillRoundedRectangle(juce::Graphics& g, juce::Rectangle<float> r, float radius) {
    if (r.isEmpty() || !g.clipRegionIntersects(r.getSmallestIntegerContainer()))
        return;
    if (!available() || r.getWidth() < 3 || r.getHeight() < 3 ||
        !mask(g, r,
              "<div class='surface' style='background:#fff;border-radius:" +
                  juce::String(radius, 2) + "px'></div>"))
        g.fillRoundedRectangle(r, radius);
}
void fillAll(juce::Graphics& g, juce::Colour colour) {
    if (!available())
        return g.fillAll(colour);
    surface(g, g.getClipBounds(), Surface::panel, colour);
}

bool label(juce::Graphics& g, juce::Rectangle<int> bounds, const juce::String& text,
           juce::Colour ink, float pixels, bool bold, bool centred) {
    if (!supported(text))
        return false;
    return draw(g, bounds, centred ? "line centre" : "line",
                "<div class=\"title\">" + escape(text) + "</div>",
                "color:" + colour(ink) + ";font-size:" + juce::String(pixels, 1) +
                    "px;font-weight:" + (bold ? "650" : "450"));
}

bool face(juce::Graphics& g, juce::Rectangle<int> bounds, juce::Colour fill, juce::Colour edge,
          int radius) {
    return draw(g, bounds, "face", {},
                "background:" + colour(fill) + ";border-color:" + colour(edge) +
                    ";border-radius:" + juce::String(radius) + "px");
}

bool pair(juce::Graphics& g, juce::Rectangle<int> bounds, const juce::String& name,
          const juce::String& detail, juce::Colour detailColour) {
    if (!supported(name) || !supported(detail))
        return false;
    return draw(g, bounds, "gallery",
                "<div class=\"title\">" + escape(name) + "</div><div class=\"title maker\">" +
                    escape(detail) + "</div>",
                "color:" + colour(ActiveTheme::getTextColour()) +
                    ";--muted:" + colour(detailColour));
}

bool command(juce::Graphics& g, juce::Rectangle<int> bounds, const juce::String& category,
             const juce::String& title, const juce::String& shortcut) {
    if (!supported(category) || !supported(title) || !supported(shortcut))
        return false;
    return draw(g, bounds, "line finder",
                "<div class=\"group key\">" + escape(category) + "</div><div class=\"title\">" +
                    escape(title) + "</div><div class=\"key\">" + escape(shortcut) + "</div>",
                "color:" + colour(ActiveTheme::getTextColour()) +
                    ";--muted:" + colour(ActiveTheme::getSecondaryTextColour()));
}

bool row(juce::Graphics& g, juce::Rectangle<int> bounds, const juce::String& name,
         const juce::String& detail, bool emphasis, const juce::String& alias) {
    if (!supported(name) || !supported(detail) || !supported(alias) || bounds.getWidth() < 70)
        return false;
    auto content = "<div class=\"title\">" + escape(name) + "</div>";
    if (alias.isNotEmpty())
        content += "<div class=\"alias\">@" + escape(alias) + "</div>";
    content += "<div class=\"badge\">" + escape(detail) + "</div>";
    return draw(g, bounds, emphasis ? "line entry strong" : "line entry", content,
                "color:" + colour(ActiveTheme::getTextColour()) +
                    ";--muted:" + colour(ActiveTheme::getSecondaryTextColour()) +
                    ";--tint:" + colour(ActiveTheme::getAccentColour().withAlpha(0.12f)));
}
}  // namespace magda::ruin
