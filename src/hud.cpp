#include "hud.hpp"
#include "content/dds.hpp"
#include "content/error.hpp"
#include "content/tga.hpp"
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

float advance(const content::FontDef& font, std::uint32_t code, float spacing) {
    const content::Glyph* glyph = font.find(code);
    return glyph ? static_cast<float>(glyph->right - glyph->left) + spacing : 0;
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
                  .height = 0};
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

float UiPainter::text_width(const Font& font, std::string_view text, float spacing) {
    float width = 0;
    for (const std::uint32_t code : codes_of(text)) width += advance(font.def, code, spacing);
    return width;
}

std::vector<std::string> UiPainter::lines(const Font& font, std::string_view text, float spacing, float width) {
    std::vector<std::string> out;
    for (std::size_t start = 0;;) {
        const std::size_t end = std::min(text.find("\\n", start), text.size());
        const std::string_view paragraph = text.substr(start, end - start);
        std::string line;
        for (std::size_t at = 0; at <= paragraph.size();) {
            const std::size_t space = std::min(paragraph.find(' ', at), paragraph.size());
            const std::string_view word = paragraph.substr(at, space - at);
            const std::string joined = line.empty() ? std::string(word) : line + " " + std::string(word);
            if (width > 0 && !line.empty() && text_width(font, joined, spacing) > width) {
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

void UiPainter::draw_text(ImDrawList& list, const Font& font, std::string_view line, ImVec2 at, ImU32 colour, float spacing) {
    const ImTextureRef texture(static_cast<ImTextureID>(reinterpret_cast<intptr_t>(font.atlas.texture)));
    float x = std::round(at.x);
    const float y = std::round(at.y);
    for (const std::uint32_t code : codes_of(line)) {
        const content::Glyph* glyph = font.def.find(code);
        if (!glyph) continue;
        const float w = static_cast<float>(glyph->right - glyph->left), h = static_cast<float>(glyph->bottom - glyph->top);
        list.AddImage(texture, {x, y}, {x + w, y + h}, {glyph->left / font.atlas.width, glyph->top / font.atlas.height},
                      {glyph->right / font.atlas.width, glyph->bottom / font.atlas.height}, colour);
        x += w + spacing;
    }
}
