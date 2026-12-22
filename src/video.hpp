#pragma once
#include "gpu.hpp"
#include <SDL3/SDL.h>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

struct plm_t;

// One of the game's videos, an MPEG-1 program stream such as base:Video/Intro.mpg, decoded into a
// texture as it plays. Its sound is audio::Player::play_video's.
class Video {
public:
    // Throws content::Error if no root holds the file or it holds no MPEG-1 video.
    Video(const Gpu& gpu, const std::vector<std::filesystem::path>& roots, const std::string& logical, bool repeat);
    ~Video();
    Video(const Video&) = delete;
    Video& operator=(const Video&) = delete;

    // Decodes up to now, the first call being the video's start, or so many seconds further, and
    // records the upload of the frame that shows. Call it before the render pass that draws the
    // texture.
    void advance(SDL_GPUCommandBuffer* commands);
    void advance(SDL_GPUCommandBuffer* commands, double seconds);
    bool ended() const;

    SDL_GPUTexture* texture = nullptr;
    Uint32 width = 0, height = 0;

private:
    SDL_GPUDevice* device_;
    std::vector<std::byte> data_;
    std::unique_ptr<plm_t, void (*)(plm_t*)> decoder_;
    std::vector<std::uint8_t> pixels_;  // RGBA.
    bool decoded_ = false;              // pixels_ holds a frame not yet uploaded.
    SDL_GPUTransferBuffer* staging_ = nullptr;
    Uint64 last_ = 0;
};
