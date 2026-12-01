#pragma once
#include "gpu.hpp"
#include "model_view.hpp"
#include <SDL3/SDL.h>
#include <cstddef>

// What a scene's load has done so far: the figures the viewer logs once it has loaded.
struct LoadFigures {
    bool loaded = false;
    Uint64 nanoseconds = 0;  // Since the load started.
    ModelView::UploadStats uploads;
    std::size_t frames = 0;           // That uploaded something.
    Uint64 longest_upload = 0;        // In nanoseconds.
    std::size_t waiting_peak = 0, loader_waits = 0;  // Decoded resources waiting for upload, in bytes.
    std::size_t ahead_peak = 0, ahead_waits = 0;     // Models decoded ahead of their turn, in bytes.
    double memory = 0, peak_memory = 0;               // Of the process, in MiB.
};

// A Dear ImGui panel over the viewer's frames, with frame times, the load's figures and what the
// last frame drew. F1 shows or hides it. Without a window, as for a capture, it draws at the
// target's size and takes no input.
class Overlay {
public:
    Overlay(const Gpu& gpu, SDL_GPUTextureFormat color_format, SDL_Window* window);
    ~Overlay();
    Overlay(const Overlay&) = delete;
    Overlay& operator=(const Overlay&) = delete;

    // Shows or hides the overlay on F1 and passes other events to Dear ImGui. Returns whether the
    // overlay took the event: F1, or mouse or keyboard input that Dear ImGui wants.
    bool take(const SDL_Event& event);
    // Whether held keys belong to Dear ImGui rather than the camera.
    bool wants_keyboard() const;
    bool visible() const { return visible_; }
    // Builds the overlay and draws it over color, after the scene's render pass.
    void draw(SDL_GPUCommandBuffer* commands, SDL_GPUTexture* color, Uint32 width, Uint32 height, const LoadFigures& load, const ModelView::DrawStats& drawn,
              const ModelView::FrameTimes& times);

private:
    SDL_GPUDevice* device_;
    SDL_Window* window_;
    bool visible_ = true;
    // Intervals between frames and the scene's CPU time, gathered a second at a time.
    Uint64 last_frame_ = 0, span_start_ = 0, span_slowest_ = 0;
    std::size_t span_frames_ = 0;
    double frame_ms_ = 0, fps_ = 0, slowest_ms_ = 0;  // Of the last second gathered.
    static constexpr std::size_t cpu_parts = 7;      // As in ModelView::FrameTimes.
    Uint64 span_cpu_[cpu_parts]{};
    std::size_t span_cpu_frames_ = 0;
    double cpu_ms_[cpu_parts]{};  // Means of the last second gathered, or the first frame's.
};
