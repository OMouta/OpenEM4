#pragma once
#include <SDL3/SDL.h>

// Throws std::runtime_error with SDL's error text when ok is false.
void require(bool ok, const char* operation);

// The GPU device and the window it presents to.
struct Gpu {
#ifdef _WIN32
    static constexpr SDL_GPUShaderFormat shader_format = SDL_GPU_SHADERFORMAT_DXIL;
    static constexpr const char* driver = "direct3d12";
#else
    static constexpr SDL_GPUShaderFormat shader_format = SDL_GPU_SHADERFORMAT_MSL;
    static constexpr const char* driver = "metal";
#endif

    SDL_GPUDevice* device{};
    SDL_Window* window{};
    bool claimed{};

    explicit Gpu(bool hidden_window);
    ~Gpu();
    Gpu(const Gpu&) = delete;
    Gpu& operator=(const Gpu&) = delete;

    // Loads shaders/<name>.<stage>.<dxil|msl> from beside the executable.
    SDL_GPUShader* shader(const char* name, SDL_GPUShaderStage stage, Uint32 samplers, Uint32 uniform_buffers) const;
};
