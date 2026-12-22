#include "video.hpp"
#include "content/files.hpp"
#include "pl_mpeg.h"
#include <algorithm>
#include <cstring>

Video::Video(const Gpu& gpu, const std::vector<std::filesystem::path>& roots, const std::string& logical, bool repeat)
    : device_(gpu.device), decoder_(nullptr, plm_destroy) {
    data_ = content::read_logical(roots, logical, [](std::vector<std::byte> bytes) { return bytes; });
    decoder_.reset(plm_create_with_memory(reinterpret_cast<std::uint8_t*>(data_.data()), data_.size(), false));
    width = static_cast<Uint32>(plm_get_width(decoder_.get()));
    height = static_cast<Uint32>(plm_get_height(decoder_.get()));
    if (width == 0 || height == 0) throw content::Error(logical + " holds no MPEG-1 video");
    pixels_.assign(std::size_t{width} * height * 4, 0xFF);
    plm_set_audio_enabled(decoder_.get(), false);
    plm_set_loop(decoder_.get(), repeat);
    plm_set_video_decode_callback(
        decoder_.get(),
        [](plm_t*, plm_frame_t* frame, void* self) {
            Video& video = *static_cast<Video*>(self);
            plm_frame_to_rgba(frame, video.pixels_.data(), static_cast<int>(video.width * 4));
            video.decoded_ = true;
        },
        this);

    SDL_GPUTextureCreateInfo info{};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    info.width = width;
    info.height = height;
    info.layer_count_or_depth = info.num_levels = 1;
    texture = SDL_CreateGPUTexture(device_, &info);
    require(texture, "Create video texture");
    SDL_GPUTransferBufferCreateInfo staging{};
    staging.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    staging.size = static_cast<Uint32>(pixels_.size());
    staging_ = SDL_CreateGPUTransferBuffer(device_, &staging);
    require(staging_, "Create video staging buffer");
}

Video::~Video() {
    if (staging_) SDL_ReleaseGPUTransferBuffer(device_, staging_);
    if (texture) SDL_ReleaseGPUTexture(device_, texture);
}

void Video::advance(SDL_GPUCommandBuffer* commands) {
    const Uint64 now = SDL_GetTicksNS();
    advance(commands, last_ ? static_cast<double>(now - last_) / 1e9 : 0);
    last_ = now;
}

void Video::advance(SDL_GPUCommandBuffer* commands, double seconds) {
    // The decoder gives the frames before the time it is taken to, so a start takes it just past the
    // first frame.
    if (seconds > 0 || plm_get_time(decoder_.get()) == 0) plm_decode(decoder_.get(), std::max(seconds, 0.001));
    if (!decoded_) return;
    decoded_ = false;
    void* memory = SDL_MapGPUTransferBuffer(device_, staging_, true);
    require(memory, "Map video staging buffer");
    std::memcpy(memory, pixels_.data(), pixels_.size());
    SDL_UnmapGPUTransferBuffer(device_, staging_);
    SDL_GPUCopyPass* pass = SDL_BeginGPUCopyPass(commands);
    SDL_GPUTextureTransferInfo source{};
    source.transfer_buffer = staging_;
    SDL_GPUTextureRegion region{};
    region.texture = texture;
    region.w = width;
    region.h = height;
    region.d = 1;
    SDL_UploadToGPUTexture(pass, &source, &region, true);
    SDL_EndGPUCopyPass(pass);
}

bool Video::ended() const { return plm_has_ended(decoder_.get()) != 0; }
