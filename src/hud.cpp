#include "hud.hpp"
#include "content/dds.hpp"
#include "content/error.hpp"
#include "content/tga.hpp"
#include "content/units.hpp"
#include "gpu.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>

namespace {
std::string lower(std::string_view text) {
    std::string out(text);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

// The next character of UTF-8 text, or U+FFFD for a byte that starts none.
std::uint32_t next_code(std::string_view text, std::size_t& at) {
    const auto byte = [&](std::size_t i) { return static_cast<std::uint32_t>(static_cast<unsigned char>(text[i])); };
    const std::uint32_t first = byte(at++);
    if (first < 0x80) return first;
    const int extra = first >= 0xF0 ? 3 : first >= 0xE0 ? 2 : first >= 0xC0 ? 1 : 0;
    if (extra == 0 || at + static_cast<std::size_t>(extra) > text.size()) return 0xFFFD;
    std::uint32_t code = first & (0x3F >> extra);
    for (int i = 0; i < extra; ++i) code = code << 6 | (byte(at++) & 0x3F);
    return code;
}

// Characters to draw of a line, without the marks: U+00A7 followed by "(n)" or "{name}".
std::vector<std::uint32_t> codes_of(std::string_view line) {
    std::vector<std::uint32_t> codes;
    for (std::size_t at = 0; at < line.size();) {
        const std::uint32_t code = next_code(line, at);
        if (code == 0xA7 && at < line.size() && (line[at] == '(' || line[at] == '{')) {
            const std::size_t end = line.find(line[at] == '(' ? ')' : '}', at);
            if (end != std::string_view::npos) {
                at = end + 1;
                continue;
            }
        }
        codes.push_back(code);
    }
    return codes;
}

// A colour as the UI files write it, "rrggbb" or "rrggbb:aa", or fallback if absent or not so.
ImU32 colour_of(const std::string* text, ImU32 fallback = IM_COL32_WHITE) {
    if (!text) return fallback;
    const auto hex = [&](std::size_t at, std::size_t count) {
        unsigned value = 0;
        for (std::size_t i = at; i < at + count; ++i) {
            const char c = static_cast<char>(std::tolower(static_cast<unsigned char>((*text)[i])));
            if (!std::isxdigit(static_cast<unsigned char>(c))) return -1;
            value = value * 16 + static_cast<unsigned>(c <= '9' ? c - '0' : c - 'a' + 10);
        }
        return static_cast<int>(value);
    };
    if (text->size() != 6 && !(text->size() == 9 && (*text)[6] == ':')) return fallback;
    const int r = hex(0, 2), g = hex(2, 2), b = hex(4, 2), a = text->size() == 9 ? hex(7, 2) : 0xFF;
    if (r < 0 || g < 0 || b < 0 || a < 0) return fallback;
    return IM_COL32(r, g, b, a);
}

float advance(const UiPainter::Font& font, std::uint32_t code, float spacing, float scale) {
    const content::Glyph* glyph = font.def.find(code);
    return glyph ? (static_cast<float>(glyph->right - glyph->left) * scale + spacing) * font.stretch : 0;
}
}

UiPainter::UiPainter(SDL_GPUDevice* device, std::vector<std::filesystem::path> roots) : device_(device), roots_(std::move(roots)) {}

UiPainter::~UiPainter() {
    // Frames still drawing them must finish first.
    SDL_WaitForGPUIdle(device_);
    for (auto& [name, image] : images_) {
        if (image.texture) SDL_ReleaseGPUTexture(device_, image.texture);
    }
}

const UiPainter::Image* UiPainter::image(std::string_view logical) {
    const std::string key = lower(logical);
    if (const auto found = images_.find(key); found != images_.end()) return found->second.texture ? &found->second : nullptr;
    std::string name(logical);
    if (key.ends_with(".dds") || key.ends_with(".tga")) {
        const std::string other = name.substr(0, name.size() - 4) + (key.ends_with(".dds") ? ".tga" : ".dds");
        if (content::trace_logical(roots_, name).selected.empty() && !content::trace_logical(roots_, other).selected.empty()) name = other;
    }
    return load(name, key);
}

const UiPainter::Image* UiPainter::load(const std::string& logical, const std::string& key) {
    Image& image = images_[key];
    SDL_GPUTextureFormat format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    std::vector<std::byte> pixels;
    Uint32 width = 0, height = 0;
    try {
        content::read_logical(roots_, logical, [&](const std::vector<std::byte>& data) {
            if (lower(logical).ends_with(".tga")) {
                content::TgaImage tga = content::read_tga(data);
                width = tga.width;
                height = tga.height;
                pixels.resize(tga.pixels.size());
                std::memcpy(pixels.data(), tga.pixels.data(), pixels.size());
                return;
            }
            const content::DdsImage dds = content::read_dds(data);
            if (dds.levels.empty()) throw content::Error("the image holds no level");
            width = dds.levels[0].width;
            height = dds.levels[0].height;
            if (dds.info.four_cc.empty()) {
                const std::vector<std::uint8_t> rgba = content::read_dds_rgba(data, dds, 0);
                pixels.resize(rgba.size());
                std::memcpy(pixels.data(), rgba.data(), pixels.size());
                return;
            }
            if (dds.info.four_cc == "DXT1") format = SDL_GPU_TEXTUREFORMAT_BC1_RGBA_UNORM;
            else if (dds.info.four_cc == "DXT3") format = SDL_GPU_TEXTUREFORMAT_BC2_RGBA_UNORM;
            else if (dds.info.four_cc == "DXT5") format = SDL_GPU_TEXTUREFORMAT_BC3_RGBA_UNORM;
            else throw content::Error("a UI image in " + dds.info.four_cc + " is not supported");
            if (width % 4 != 0 || height % 4 != 0) throw content::Error("a block-compressed UI image must be a whole number of blocks");
            const auto first = data.begin() + static_cast<std::ptrdiff_t>(dds.levels[0].offset);
            pixels.assign(first, first + static_cast<std::ptrdiff_t>(dds.levels[0].size));
        });
        if (!SDL_GPUTextureSupportsFormat(device_, format, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_SAMPLER)) throw content::Error(logical + ": the GPU cannot sample its format");
    } catch (const content::Error& error) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "UI image not drawn: %s", error.what());
        return nullptr;
    }

    SDL_GPUTextureCreateInfo info{};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = format;
    info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    info.width = width;
    info.height = height;
    info.layer_count_or_depth = info.num_levels = 1;
    SDL_GPUTexture* texture = SDL_CreateGPUTexture(device_, &info);
    require(texture, "Create UI texture");
    SDL_GPUTransferBufferCreateInfo staging_info{};
    staging_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    staging_info.size = static_cast<Uint32>(pixels.size());
    SDL_GPUTransferBuffer* staging = SDL_CreateGPUTransferBuffer(device_, &staging_info);
    require(staging, "Create UI texture staging");
    void* memory = SDL_MapGPUTransferBuffer(device_, staging, false);
    require(memory, "Map UI texture staging");
    std::memcpy(memory, pixels.data(), pixels.size());
    SDL_UnmapGPUTransferBuffer(device_, staging);
    // Its own command buffer, submitted at once, so the upload runs before the frame that draws it.
    SDL_GPUCommandBuffer* commands = SDL_AcquireGPUCommandBuffer(device_);
    require(commands, "Acquire UI texture upload");
    SDL_GPUCopyPass* pass = SDL_BeginGPUCopyPass(commands);
    SDL_GPUTextureTransferInfo source{};
    source.transfer_buffer = staging;
    SDL_GPUTextureRegion region{};
    region.texture = texture;
    region.w = width;
    region.h = height;
    region.d = 1;
    SDL_UploadToGPUTexture(pass, &source, &region, false);
    SDL_EndGPUCopyPass(pass);
    require(SDL_SubmitGPUCommandBuffer(commands), "Submit UI texture upload");
    SDL_ReleaseGPUTransferBuffer(device_, staging);
    image = {.texture = texture, .width = static_cast<float>(width), .height = static_cast<float>(height)};
    return &image;
}

const UiPainter::Font* UiPainter::font(std::string_view logical) {
    const std::string key = lower(logical);
    if (const auto found = fonts_.find(key); found != fonts_.end()) return &found->second;
    if (font_failed_.contains(key)) return nullptr;
    const Image* atlas = image(std::string(logical) + ".dds");
    try {
        if (!atlas) throw content::Error(std::string(logical) + ".dds is not drawn");
        Font font{.def = content::read_logical(roots_, std::string(logical) + ".def", [](const std::vector<std::byte>& data) { return content::read_font_def(data); }),
                  .atlas = *atlas,
                  .height = 0,
                  .stretch = stretch_};
        font.height = static_cast<float>(font.def.glyphs.front().bottom - font.def.glyphs.front().top);
        return &fonts_.emplace(key, std::move(font)).first->second;
    } catch (const content::Error& error) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Font not drawn: %s", error.what());
        font_failed_[key] = true;
        return nullptr;
    }
}

void UiPainter::draw_image(ImDrawList& list, const Image& image, ImVec2 low, ImVec2 high, ImU32 colour, ImVec2 size) {
    const float wide = size.x > 0 ? size.x : image.width, high_texels = size.y > 0 ? size.y : image.height;
    const ImVec2 uv1{(high.x - low.x) / wide, (high.y - low.y) / high_texels};
    list.AddImage(ImTextureRef(static_cast<ImTextureID>(reinterpret_cast<intptr_t>(image.texture))), low, high, {0, 0}, uv1, colour);
}

float UiPainter::text_width(const Font& font, std::string_view text, float spacing, float scale) {
    float width = 0;
    for (const std::uint32_t code : codes_of(text)) width += advance(font, code, spacing, scale);
    return width;
}

std::vector<std::string> UiPainter::lines(const Font& font, std::string_view text, float spacing, float width, float scale) {
    std::vector<std::string> out;
    for (std::size_t start = 0;;) {
        const std::size_t end = std::min(text.find("\\n", start), text.size());
        const std::string_view paragraph = text.substr(start, end - start);
        std::string line;
        for (std::size_t at = 0; at <= paragraph.size();) {
            const std::size_t space = std::min(paragraph.find(' ', at), paragraph.size());
            const std::string_view word = paragraph.substr(at, space - at);
            const std::string joined = line.empty() ? std::string(word) : line + " " + std::string(word);
            if (width > 0 && !line.empty() && text_width(font, joined, spacing, scale) > width) {
                out.push_back(std::move(line));
                line = std::string(word);
            } else {
                line = joined;
            }
            at = space + 1;
        }
        out.push_back(std::move(line));
        if (end == text.size()) return out;
        start = end + 2;
    }
}

void UiPainter::draw_text(ImDrawList& list, const Font& font, std::string_view line, ImVec2 at, ImU32 colour, float spacing, float scale) {
    const ImTextureRef texture(static_cast<ImTextureID>(reinterpret_cast<intptr_t>(font.atlas.texture)));
    float x = std::round(at.x);
    const float y = std::round(at.y);
    for (const std::uint32_t code : codes_of(line)) {
        const content::Glyph* glyph = font.def.find(code);
        if (!glyph) continue;
        const float w = static_cast<float>(glyph->right - glyph->left) * scale, h = static_cast<float>(glyph->bottom - glyph->top) * scale;
        list.AddImage(texture, {x, y}, {x + w * font.stretch, y + h}, {glyph->left / font.atlas.width, glyph->top / font.atlas.height},
                      {glyph->right / font.atlas.width, glyph->bottom / font.atlas.height}, colour);
        x += (w + spacing) * font.stretch;
    }
}

const content::UiElement* UiPainter::dialog(std::string_view logical) {
    const std::string key = lower(logical);
    if (const auto found = dialogs_.find(key); found != dialogs_.end()) return found->second ? &*found->second : nullptr;
    std::optional<content::UiElement>& kept = dialogs_[key];
    const auto read = [&](const std::string& name) { return content::read_logical(roots_, name, [](const std::vector<std::byte>& data) { return content::read_ui(data); }); };
    try {
        const content::UiFile file = read(std::string(logical));
        content::UiDefines defines;
        for (const std::string& sheet : file.stylesheets) {
            for (const auto& [id, attributes] : read(sheet).defines) defines.insert_or_assign(id, attributes);
        }
        for (const auto& [id, attributes] : file.defines) defines.insert_or_assign(id, attributes);
        kept = content::resolve(file.root, defines);
        content::place(*kept, 0, 0);  // Its numbers read, so drawing it cannot throw.
        dialog_defines_[key] = std::move(defines);
    } catch (const content::Error& error) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Dialog not drawn: %s", error.what());
        kept.reset();
    }
    return kept ? &*kept : nullptr;
}

const content::UiDefines* UiPainter::defines(std::string_view logical) {
    if (!dialog(logical)) return nullptr;
    return &dialog_defines_.at(lower(logical));
}

std::string UiPainter::unit_folder(std::string_view id) {
    if (!units_read_) {
        units_read_ = true;
        // Each root's own, the earlier root's kept where two hold one ID, as the resolver prefers it.
        for (const std::filesystem::path& root : roots_) {
            const std::filesystem::path directory = root / "Units";
            std::error_code error;
            if (!std::filesystem::is_directory(directory, error)) continue;
            for (const std::filesystem::directory_entry& entry : std::filesystem::recursive_directory_iterator(directory, error)) {
                if (!entry.is_regular_file() || lower(entry.path().filename().string()) != "unit.xml") continue;
                try {
                    const std::string folder = entry.path().parent_path().lexically_relative(root).generic_string();
                    const content::Unit unit = content::read_unit(content::read_file(entry.path()));
                    unit_folders_.try_emplace(lower(unit.id), "mod:" + folder + "/");
                } catch (const content::Error& failure) {
                    SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Unit file not read for its images: %s", failure.what());
                }
            }
        }
    }
    const auto found = unit_folders_.find(lower(id));
    return found == unit_folders_.end() ? std::string() : found->second;
}

const content::Portrait* UiPainter::portrait(std::string_view prototype) {
    if (!portraits_) {
        portraits_.emplace();
        try {
            portraits_ = content::read_logical(roots_, "mod:Specs/portraits.xml", [](const std::vector<std::byte>& data) { return content::read_portraits(data); });
        } catch (const content::Error& error) {
            SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Units shown without pictures: %s", error.what());
        }
    }
    const auto found = portraits_->find(lower(prototype));
    return found == portraits_->end() ? nullptr : &found->second;
}

void UiPainter::stretch_text(float stretch) {
    stretch_ = stretch;
    for (auto& [name, font] : fonts_) font.stretch = stretch;
}

void UiPainter::draw(ImDrawList& list, const content::UiPlaced& placed, const content::GameStrings& strings, std::string_view state, const std::string* text) {
    const content::UiElement& element = *placed.element;
    const content::UiElement* look = &element;
    if (element.kind == "button" || element.kind == "togglebutton" || element.kind == "prev" || element.kind == "next") {
        look = element.child(state);
        if (!look) look = element.child("normal");
        if (!look) return;
        // Some buttons of the main menu hold a state's image and text as elements of their own.
        for (const content::UiPlaced& part : content::place(*look, placed.x, placed.y)) {
            if (part.element != look) draw(list, part, strings);
        }
    }
    if (const std::string* name = look->attribute("image")) {
        if (const Image* shown = image(*name)) {
            const float width = placed.width > 0 ? placed.width : shown->width, height = placed.height > 0 ? placed.height : shown->height;
            const ImVec2 size{look->number("imagewidth"), look->number("imageheight")};
            draw_image(list, *shown, {placed.x, placed.y}, {placed.x + width, placed.y + height}, colour_of(look->attribute("imagecolor")),
                       {size.x > 0 ? size.x : 0, size.y > 0 ? size.y : 0});
        }
    }
    const std::string* own = text ? text : look->attribute("text");
    // The results' buttons give their text in the normal state alone.
    if (const content::UiElement* normal = look != &element && !own ? element.child("normal") : nullptr) own = normal->attribute("text");
    if (!own || own->empty()) return;
    const std::string* found = strings.find(*own);
    draw_text_in(list, *look, placed, found ? *found : *own);
}

void UiPainter::draw_text_in(ImDrawList& list, const content::UiElement& style, const content::UiPlaced& placed, std::string_view text) {
    const float left = style.number("textmarginleft"), top = style.number("textmargintop");
    const content::UiPlaced rect{.element = placed.element, .x = placed.x + left, .y = placed.y + top,
                                 .width = placed.width - left - style.number("textmarginright"), .height = placed.height - top - style.number("textmarginbottom")};
    const std::string* name = style.attribute("font");
    const Font* shown = name ? font(*name) : nullptr;
    if (!shown) return;
    const float spacing = style.number("charspaceh") / 10, scale = style.number("textheight", 1);
    const std::string* single = style.attribute("singleline");
    const bool one_line = single && (*single == "1" || lower(*single) == "true");
    const std::vector<std::string> broken = lines(*shown, text, spacing, one_line ? 0 : rect.width, scale);
    const std::string* colour = style.attribute("color");
    if (!colour) colour = style.attribute("textcolor");
    const std::string* across = style.attribute("texthalign");
    const std::string* down = style.attribute("textvalign");
    const float line_height = shown->height * scale + style.number("charspacev") / 10;
    const float total = line_height * static_cast<float>(broken.size());
    float y = rect.y;
    if (down && *down == "center") y += (rect.height - total) / 2;
    else if (down && *down == "bottom") y += rect.height - total;
    for (const std::string& line : broken) {
        const float width = text_width(*shown, line, spacing, scale);
        float x = rect.x;
        if (across && *across == "center") x += (rect.width - width) / 2;
        else if (across && *across == "right") x += rect.width - width;
        draw_text(list, *shown, line, {x, y}, colour_of(colour), spacing, scale);
        y += line_height;
    }
}
