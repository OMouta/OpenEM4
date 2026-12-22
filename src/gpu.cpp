#include "gpu.hpp"
#include <memory>
#include <stdexcept>
#include <string>

void require(bool ok, const char* operation) {
    if (!ok) throw std::runtime_error(std::string(operation) + ": " + SDL_GetError());
}

Gpu::Gpu(bool hidden_window, int width, int height) {
    require(SDL_Init(SDL_INIT_VIDEO), "Initialize video");
    device = SDL_CreateGPUDevice(shader_format | overlay_shader_format, false, driver);
    // Offered DXBC, SDL also creates a Direct3D 12 device without shader model 6, which runs no DXIL.
    if (!device || !(SDL_GetGPUShaderFormats(device) & shader_format)) {
        throw std::runtime_error(std::string("Cannot initialize ") + driver + ". Check GPU and driver support. " + SDL_GetError());
    }
    window = SDL_CreateWindow("OpenEM4", width, height, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY |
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
        for (SDL_GPUFence* fence : fences_) SDL_ReleaseGPUFence(device, fence);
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

std::vector<Uint8> Gpu::render_offscreen(Uint32 width, Uint32 height, const std::function<void(SDL_GPUCommandBuffer*, SDL_GPUTexture*)>& draw) const {
    SDL_GPUTextureCreateInfo info{};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    info.width = width;
    info.height = height;
    info.num_levels = info.layer_count_or_depth = 1;
    SDL_GPUTexture* target = SDL_CreateGPUTexture(device, &info);
    require(target, "Create offscreen render target");
    SDL_GPUTransferBufferCreateInfo staging{};
    staging.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
    staging.size = width * height * 4;
    SDL_GPUTransferBuffer* readback = SDL_CreateGPUTransferBuffer(device, &staging);
    require(readback, "Create readback buffer");

    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device);
    require(cmd, "Acquire readback command buffer");
    draw(cmd, target);
    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTextureRegion src{};
    src.texture = target;
    src.w = width;
    src.h = height;
    src.d = 1;
    SDL_GPUTextureTransferInfo dst{};
    dst.transfer_buffer = readback;
    SDL_DownloadFromGPUTexture(copy, &src, &dst);
    SDL_EndGPUCopyPass(copy);
    require(SDL_SubmitGPUCommandBuffer(cmd), "Submit readback");
    require(SDL_WaitForGPUIdle(device), "Wait for readback");

    const auto* mapped = static_cast<const Uint8*>(SDL_MapGPUTransferBuffer(device, readback, false));
    require(mapped, "Read offscreen pixels");
    std::vector<Uint8> pixels(mapped, mapped + staging.size);
    SDL_UnmapGPUTransferBuffer(device, readback);
    SDL_ReleaseGPUTransferBuffer(device, readback);
    SDL_ReleaseGPUTexture(device, target);
    return pixels;
}

void Gpu::submit_frame(SDL_GPUCommandBuffer* commands) {
    SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(commands);
    require(fence, "Submit frame");
    fences_.push_back(fence);
    while (fences_.size() > frames_in_flight) {
        require(SDL_WaitForGPUFences(device, true, &fences_.front(), 1), "Wait for frame");
        SDL_ReleaseGPUFence(device, fences_.front());
        fences_.pop_front();
    }
}

void Gpu::present_without_vsync() {
    // Mailbox, where a driver has no immediate mode, shows the latest finished frame at each refresh.
    for (const SDL_GPUPresentMode mode : {SDL_GPU_PRESENTMODE_IMMEDIATE, SDL_GPU_PRESENTMODE_MAILBOX}) {
        if (!SDL_WindowSupportsGPUPresentMode(device, window, mode)) continue;
        require(SDL_SetGPUSwapchainParameters(device, window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, mode), "Present without vsync");
        return;
    }
    throw std::runtime_error(std::string(driver) + " cannot present to this window without vsync");
}

bool Gpu::present_loop(const std::function<bool(const SDL_Event&)>& on_event,
                       const std::function<bool(SDL_GPUCommandBuffer*, SDL_GPUTexture*, Uint32, Uint32)>& draw) {
    for (bool going = true; going;) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) return false;
            if (!on_event(event)) return true;
        }
        SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device);
        require(cmd, "Acquire frame command buffer");
        SDL_GPUTexture* surface{};
        Uint32 width{}, height{};
        require(SDL_WaitAndAcquireGPUSwapchainTexture(cmd, window, &surface, &width, &height), "Acquire swapchain");
        if (surface) going = draw(cmd, surface, width, height);
        submit_frame(cmd);
        if (!surface) SDL_Delay(16);
    }
    return true;
}
