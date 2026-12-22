#pragma once
#include <SDL3/SDL.h>
#include <deque>
#include <functional>
#include <vector>

// Throws std::runtime_error with SDL's error text when ok is false.
void require(bool ok, const char* operation);

// The GPU device and the window it presents to.
struct Gpu {
    // Dear ImGui's SDL GPU backend, which draws the overlay, brings its own shaders: DXBC on
    // Direct3D 12, and metallib on Metal, since SDL's Metal driver always offers it.
#ifdef _WIN32
    static constexpr SDL_GPUShaderFormat shader_format = SDL_GPU_SHADERFORMAT_DXIL;
    static constexpr SDL_GPUShaderFormat overlay_shader_format = SDL_GPU_SHADERFORMAT_DXBC;
    static constexpr const char* driver = "direct3d12";
#else
    static constexpr SDL_GPUShaderFormat shader_format = SDL_GPU_SHADERFORMAT_MSL;
    static constexpr SDL_GPUShaderFormat overlay_shader_format = SDL_GPU_SHADERFORMAT_METALLIB;
    static constexpr const char* driver = "metal";
#endif

    SDL_GPUDevice* device{};
    SDL_Window* window{};
    bool claimed{};

    explicit Gpu(bool hidden_window, int width = 960, int height = 640);
    ~Gpu();
    Gpu(const Gpu&) = delete;
    Gpu& operator=(const Gpu&) = delete;

    // Loads shaders/<name>.<stage>.<dxil|msl> from beside the executable.
    SDL_GPUShader* shader(const char* name, SDL_GPUShaderStage stage, Uint32 samplers, Uint32 uniform_buffers) const;

    // Draws into an offscreen RGBA target and returns its pixels, top row first.
    std::vector<Uint8> render_offscreen(Uint32 width, Uint32 height, const std::function<void(SDL_GPUCommandBuffer*, SDL_GPUTexture*)>& draw) const;

    // Submits a frame's commands, then waits until at most frames_in_flight submitted frames are
    // unfinished, so that what frames hold until they finish, such as staging memory, stays
    // bounded with or without a swapchain to pace them.
    static constexpr std::size_t frames_in_flight = 2;
    void submit_frame(SDL_GPUCommandBuffer* commands);

    // Shows the window's frames as they finish instead of at the display's refresh, which is the
    // default and holds the frame rate to the display's. Frames may tear.
    void present_without_vsync();

    // Presents frames until the window closes, or on_event or draw returns false. draw gets the
    // swapchain texture and its size in pixels. Returns false if the window closed.
    bool present_loop(const std::function<bool(const SDL_Event&)>& on_event,
                      const std::function<bool(SDL_GPUCommandBuffer*, SDL_GPUTexture*, Uint32, Uint32)>& draw);

private:
    std::deque<SDL_GPUFence*> fences_;  // Of submitted frames, oldest first.
};
