#include "gpu.hpp"
#include <memory>
#include <stdexcept>
#include <string>

void require(bool ok, const char* operation) {
    if (!ok) throw std::runtime_error(std::string(operation) + ": " + SDL_GetError());
}

Gpu::Gpu(bool hidden_window) {
    require(SDL_Init(SDL_INIT_VIDEO), "Initialize video");
    device = SDL_CreateGPUDevice(shader_format, false, driver);
    if (!device) {
        throw std::runtime_error(std::string("Cannot initialize ") + driver + ". Check GPU and driver support. " + SDL_GetError());
    }
    window = SDL_CreateWindow("OpenEM4", 960, 640, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY |
                              (hidden_window ? SDL_WINDOW_HIDDEN : 0));
    require(window, "Create window");
    claimed = SDL_ClaimWindowForGPUDevice(device, window);
    if (!claimed) {
        throw std::runtime_error(std::string(driver) + " cannot present to an SDL " + SDL_GetCurrentVideoDriver() + " window. " + SDL_GetError());
    }
}

Gpu::~Gpu() {
    if (device) {
        SDL_WaitForGPUIdle(device);
        if (claimed) SDL_ReleaseWindowFromGPUDevice(device, window);
        SDL_DestroyGPUDevice(device);
    }
    if (window) SDL_DestroyWindow(window);
    SDL_Quit();
}

SDL_GPUShader* Gpu::shader(const char* name, SDL_GPUShaderStage stage, Uint32 samplers, Uint32 uniform_buffers) const {
    const bool metal = shader_format == SDL_GPU_SHADERFORMAT_MSL;
    const char* base = SDL_GetBasePath();
    require(base, "Locate executable");
    const std::string path = std::string(base) + "shaders/" + name + (stage == SDL_GPU_SHADERSTAGE_VERTEX ? ".vertex." : ".fragment.") + (metal ? "msl" : "dxil");
    size_t size{};
    const std::unique_ptr<void, decltype(&SDL_free)> code(SDL_LoadFile(path.c_str(), &size), SDL_free);
    require(code != nullptr, path.c_str());
    SDL_GPUShaderCreateInfo info{};
    info.code = static_cast<const Uint8*>(code.get());
    info.code_size = size;
    info.entrypoint = metal ? "main0" : "main";
    info.format = shader_format;
    info.stage = stage;
    info.num_samplers = samplers;
    info.num_uniform_buffers = uniform_buffers;
    SDL_GPUShader* result = SDL_CreateGPUShader(device, &info);
    require(result, path.c_str());
    return result;
}
