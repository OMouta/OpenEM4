#include "triangle.hpp"
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <algorithm>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {
void require(bool ok, const char* operation) {
    if (!ok) throw std::runtime_error(std::string(operation) + ": " + SDL_GetError());
}

struct Renderer {
    SDL_GPUDevice* device{};
    SDL_Window* window{};
    bool claimed{};
    SDL_GPUShader* vertex{};
    SDL_GPUShader* fragment{};
    SDL_GPUGraphicsPipeline* pipeline{};
    SDL_GPUTexture* texture{};
    SDL_GPUSampler* sampler{};
    SDL_GPUTransferBuffer* upload{};

    ~Renderer() {
        if (device) {
            SDL_WaitForGPUIdle(device);
            if (upload) SDL_ReleaseGPUTransferBuffer(device, upload);
            if (texture) SDL_ReleaseGPUTexture(device, texture);
            if (sampler) SDL_ReleaseGPUSampler(device, sampler);
            if (pipeline) SDL_ReleaseGPUGraphicsPipeline(device, pipeline);
            if (fragment) SDL_ReleaseGPUShader(device, fragment);
            if (vertex) SDL_ReleaseGPUShader(device, vertex);
            if (claimed) SDL_ReleaseWindowFromGPUDevice(device, window);
            SDL_DestroyGPUDevice(device);
        }
        if (window) SDL_DestroyWindow(window);
        SDL_Quit();
    }

    SDL_GPUShader* shader(SDL_GPUShaderStage stage, SDL_GPUShaderFormat format) {
        const bool vs = stage == SDL_GPU_SHADERSTAGE_VERTEX;
        const bool metal = format == SDL_GPU_SHADERFORMAT_MSL;
        const char* base = SDL_GetBasePath();
        require(base, "Locate executable");
        std::string path = std::string(base) + "shaders/triangle." + (vs ? "vertex." : "fragment.") + (metal ? "msl" : "dxil");
        size_t size{};
        std::unique_ptr<void, decltype(&SDL_free)> code(SDL_LoadFile(path.c_str(), &size), SDL_free);
        require(code != nullptr, path.c_str());
        SDL_GPUShaderCreateInfo info{};
        info.code = static_cast<const Uint8*>(code.get());
        info.code_size = size;
        info.entrypoint = metal ? "main0" : "main";
        info.format = format;
        info.stage = stage;
        info.num_samplers = vs ? 0 : 1;
        auto* result = SDL_CreateGPUShader(device, &info);
        require(result, path.c_str());
        return result;
    }

    void init(bool smoke) {
        require(SDL_Init(SDL_INIT_VIDEO), "Initialize video");
#ifdef _WIN32
        constexpr auto format = SDL_GPU_SHADERFORMAT_DXIL;
        constexpr auto driver = "direct3d12";
#else
        constexpr auto format = SDL_GPU_SHADERFORMAT_MSL;
        constexpr auto driver = "metal";
#endif
        device = SDL_CreateGPUDevice(format, false, driver);
        if (!device) {
            throw std::runtime_error(std::string("Cannot initialize ") + driver +
                ". Check GPU and driver support. " + SDL_GetError());
        }
        window = SDL_CreateWindow("OpenEM4", 960, 640, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY |
                                  (smoke ? SDL_WINDOW_HIDDEN : 0));
        require(window, "Create window");
        claimed = SDL_ClaimWindowForGPUDevice(device, window);
        if (!claimed) {
            throw std::runtime_error(std::string(driver) + " cannot present to an SDL " +
                SDL_GetCurrentVideoDriver() + " window. " + SDL_GetError());
        }
        vertex = shader(SDL_GPU_SHADERSTAGE_VERTEX, format);
        fragment = shader(SDL_GPU_SHADERSTAGE_FRAGMENT, format);
        SDL_GPUColorTargetDescription target{};
        target.format = smoke ? SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM : SDL_GetGPUSwapchainTextureFormat(device, window);
        SDL_GPUGraphicsPipelineCreateInfo desc{};
        desc.vertex_shader = vertex;
        desc.fragment_shader = fragment;
        desc.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        desc.target_info.color_target_descriptions = &target;
        desc.target_info.num_color_targets = 1;
        pipeline = SDL_CreateGPUGraphicsPipeline(device, &desc);
        require(pipeline, "Create triangle pipeline");
        SDL_GPUTextureCreateInfo tex{};
        tex.type = SDL_GPU_TEXTURETYPE_2D;
        tex.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        tex.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
        tex.width = triangle::width;
        tex.height = triangle::height;
        tex.layer_count_or_depth = tex.num_levels = 1;
        texture = SDL_CreateGPUTexture(device, &tex);
        require(texture, "Create triangle texture");
        SDL_GPUSamplerCreateInfo sample{};
        sampler = SDL_CreateGPUSampler(device, &sample);
        require(sampler, "Create nearest sampler");
        SDL_GPUTransferBufferCreateInfo staging{};
        staging.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
        staging.size = static_cast<Uint32>(triangle::rgba.size());
        upload = SDL_CreateGPUTransferBuffer(device, &staging);
        require(upload, "Create texture staging buffer");
        auto* memory = SDL_MapGPUTransferBuffer(device, upload, false);
        require(memory, "Map texture staging buffer");
        std::memcpy(memory, triangle::rgba.data(), triangle::rgba.size());
        SDL_UnmapGPUTransferBuffer(device, upload);
        auto* cmd = SDL_AcquireGPUCommandBuffer(device);
        require(cmd, "Acquire upload command buffer");
        auto* copy = SDL_BeginGPUCopyPass(cmd);
        SDL_GPUTextureTransferInfo source{};
        source.transfer_buffer = upload;
        SDL_GPUTextureRegion dest{};
        dest.texture = texture;
        dest.w = tex.width;
        dest.h = tex.height;
        dest.d = 1;
        SDL_UploadToGPUTexture(copy, &source, &dest, false);
        SDL_EndGPUCopyPass(copy);
        require(SDL_SubmitGPUCommandBuffer(cmd), "Submit texture upload");
    }

    void draw(SDL_GPUCommandBuffer* cmd, SDL_GPUTexture* surface) {
        SDL_GPUColorTargetInfo target{};
        target.texture = surface;
        target.clear_color = {0, 0, 0, 1};
        target.load_op = SDL_GPU_LOADOP_CLEAR;
        target.store_op = SDL_GPU_STOREOP_STORE;
        auto* pass = SDL_BeginGPURenderPass(cmd, &target, 1, nullptr);
        SDL_BindGPUGraphicsPipeline(pass, pipeline);
        SDL_GPUTextureSamplerBinding binding{texture, sampler};
        SDL_BindGPUFragmentSamplers(pass, 0, &binding, 1);
        SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
        SDL_EndGPURenderPass(pass);
    }

    void check_pixels(Uint32 width, Uint32 height) {
        SDL_GPUTextureCreateInfo info{};
        info.type = SDL_GPU_TEXTURETYPE_2D;
        info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
        info.width = width;
        info.height = height;
        info.num_levels = info.layer_count_or_depth = 1;
        auto* target = SDL_CreateGPUTexture(device, &info);
        require(target, "Create test render target");
        SDL_GPUTransferBufferCreateInfo staging{};
        staging.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
        staging.size = width * height * 4;
        auto* readback = SDL_CreateGPUTransferBuffer(device, &staging);
        require(readback, "Create readback buffer");
        auto* cmd = SDL_AcquireGPUCommandBuffer(device);
        require(cmd, "Acquire readback command buffer");
        draw(cmd, target);
        auto* copy = SDL_BeginGPUCopyPass(cmd);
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
        auto* pixels = static_cast<const Uint8*>(SDL_MapGPUTransferBuffer(device, readback, false));
        require(pixels, "Read test pixels");
        bool found[4]{};
        bool background = pixels[0] == 0 && pixels[1] == 0 && pixels[2] == 0;
        for (Uint32 i = 0; i < width * height; ++i) {
            for (int color = 0; color < 4; ++color) {
                if (std::memcmp(pixels + i * 4, triangle::rgba.data() + color * 4, 4) == 0) found[color] = true;
            }
        }
        SDL_UnmapGPUTransferBuffer(device, readback);
        SDL_ReleaseGPUTransferBuffer(device, readback);
        SDL_ReleaseGPUTexture(device, target);
        if (!background || !std::all_of(found, found + 4, [](bool v){ return v; }))
            throw std::runtime_error("Triangle readback is missing the background or a texture color");
    }

    void play() {
        for (;;) {
            SDL_Event event;
            while (SDL_PollEvent(&event)) {
                if (event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) return;
                if (event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_ESCAPE) return;
            }
            auto* cmd = SDL_AcquireGPUCommandBuffer(device);
            require(cmd, "Acquire frame command buffer");
            SDL_GPUTexture* surface{};
            require(SDL_WaitAndAcquireGPUSwapchainTexture(cmd, window, &surface, nullptr, nullptr), "Acquire swapchain");
            if (surface) draw(cmd, surface);
            require(SDL_SubmitGPUCommandBuffer(cmd), "Present");
            if (!surface) SDL_Delay(16);
        }
    }
};
}

int main(int argc, char** argv) {
    const bool smoke = argc == 2 && std::string_view(argv[1]) == "--smoke-test";
    try {
        Renderer renderer;
        renderer.init(smoke);
        if (smoke) {
            renderer.check_pixels(128, 128);
            require(SDL_SetWindowSize(renderer.window, 640, 360), "Resize test window");
            require(SDL_SyncWindow(renderer.window), "Synchronize test window");
            int width{}, height{};
            require(SDL_GetWindowSizeInPixels(renderer.window, &width, &height), "Get drawable size");
            if (width <= 0 || height <= 0) throw std::runtime_error("Empty drawable after resize");
            renderer.check_pixels(256, 128);
            SDL_Log("Verified textured triangle on %s; resized drawable %dx%d",
                    SDL_GetGPUDeviceDriver(renderer.device), width, height);
        } else {
            renderer.play();
        }
        return 0;
    } catch (const std::exception& error) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "%s", error.what());
        return 1;
    }
}
