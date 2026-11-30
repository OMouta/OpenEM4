#include "triangle.hpp"
#include "gpu.hpp"
#include <algorithm>
#include <cstring>
#include <stdexcept>
#include <vector>

namespace {
// The authored textured triangle that proves the device, shaders and presentation work.
struct Triangle {
    const Gpu& gpu;
    SDL_GPUGraphicsPipeline* pipeline{};
    SDL_GPUTexture* texture{};
    SDL_GPUSampler* sampler{};

    Triangle(const Gpu& gpu, SDL_GPUTextureFormat color_format) : gpu(gpu) {
        SDL_GPUShader* vertex = gpu.shader("triangle", SDL_GPU_SHADERSTAGE_VERTEX, 0, 0);
        SDL_GPUShader* fragment = gpu.shader("triangle", SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0);
        SDL_GPUColorTargetDescription target{};
        target.format = color_format;
        SDL_GPUGraphicsPipelineCreateInfo desc{};
        desc.vertex_shader = vertex;
        desc.fragment_shader = fragment;
        desc.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        desc.target_info.color_target_descriptions = &target;
        desc.target_info.num_color_targets = 1;
        pipeline = SDL_CreateGPUGraphicsPipeline(gpu.device, &desc);
        SDL_ReleaseGPUShader(gpu.device, vertex);
        SDL_ReleaseGPUShader(gpu.device, fragment);
        require(pipeline, "Create triangle pipeline");

        SDL_GPUTextureCreateInfo tex{};
        tex.type = SDL_GPU_TEXTURETYPE_2D;
        tex.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        tex.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
        tex.width = triangle::width;
        tex.height = triangle::height;
        tex.layer_count_or_depth = tex.num_levels = 1;
        texture = SDL_CreateGPUTexture(gpu.device, &tex);
        require(texture, "Create triangle texture");
        SDL_GPUSamplerCreateInfo sample{};
        sampler = SDL_CreateGPUSampler(gpu.device, &sample);
        require(sampler, "Create nearest sampler");

        SDL_GPUTransferBufferCreateInfo staging{};
        staging.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
        staging.size = static_cast<Uint32>(triangle::rgba.size());
        SDL_GPUTransferBuffer* upload = SDL_CreateGPUTransferBuffer(gpu.device, &staging);
        require(upload, "Create texture staging buffer");
        void* memory = SDL_MapGPUTransferBuffer(gpu.device, upload, false);
        require(memory, "Map texture staging buffer");
        std::memcpy(memory, triangle::rgba.data(), triangle::rgba.size());
        SDL_UnmapGPUTransferBuffer(gpu.device, upload);
        SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(gpu.device);
        require(cmd, "Acquire upload command buffer");
        SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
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
        SDL_ReleaseGPUTransferBuffer(gpu.device, upload);
    }

    ~Triangle() {
        SDL_WaitForGPUIdle(gpu.device);
        if (texture) SDL_ReleaseGPUTexture(gpu.device, texture);
        if (sampler) SDL_ReleaseGPUSampler(gpu.device, sampler);
        if (pipeline) SDL_ReleaseGPUGraphicsPipeline(gpu.device, pipeline);
    }

    void draw(SDL_GPUCommandBuffer* cmd, SDL_GPUTexture* surface) const {
        SDL_GPUColorTargetInfo target{};
        target.texture = surface;
        target.clear_color = {0, 0, 0, 1};
        target.load_op = SDL_GPU_LOADOP_CLEAR;
        target.store_op = SDL_GPU_STOREOP_STORE;
        SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(cmd, &target, 1, nullptr);
        SDL_BindGPUGraphicsPipeline(pass, pipeline);
        const SDL_GPUTextureSamplerBinding binding{texture, sampler};
        SDL_BindGPUFragmentSamplers(pass, 0, &binding, 1);
        SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
        SDL_EndGPURenderPass(pass);
    }
};

void check_triangle(const Gpu& gpu, const Triangle& scene, Uint32 width, Uint32 height) {
    const std::vector<Uint8> pixels = gpu.render_offscreen(width, height, [&](SDL_GPUCommandBuffer* cmd, SDL_GPUTexture* target) { scene.draw(cmd, target); });
    bool found[4]{};
    const bool background = pixels[0] == 0 && pixels[1] == 0 && pixels[2] == 0;
    for (Uint32 i = 0; i < width * height; ++i) {
        for (int color = 0; color < 4; ++color) {
            if (std::memcmp(pixels.data() + i * 4, triangle::rgba.data() + color * 4, 4) == 0) found[color] = true;
        }
    }
    if (!background || !std::all_of(found, found + 4, [](bool v) { return v; })) {
        throw std::runtime_error("Triangle readback is missing the background or a texture color");
    }
}
}

namespace triangle {
void show() {
    const Gpu gpu(false);
    const Triangle scene(gpu, SDL_GetGPUSwapchainTextureFormat(gpu.device, gpu.window));
    gpu.present_loop([](const SDL_Event&) {}, [&](SDL_GPUCommandBuffer* cmd, SDL_GPUTexture* surface, Uint32, Uint32) { scene.draw(cmd, surface); });
}

void smoke_test() {
    const Gpu gpu(true);
    const Triangle scene(gpu, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);
    check_triangle(gpu, scene, 128, 128);
    require(SDL_SetWindowSize(gpu.window, 640, 360), "Resize test window");
    require(SDL_SyncWindow(gpu.window), "Synchronize test window");
    int width{}, height{};
    require(SDL_GetWindowSizeInPixels(gpu.window, &width, &height), "Get drawable size");
    if (width <= 0 || height <= 0) throw std::runtime_error("Empty drawable after resize");
    check_triangle(gpu, scene, 256, 128);
    SDL_Log("Verified textured triangle on %s; resized drawable %dx%d", SDL_GetGPUDeviceDriver(gpu.device), width, height);
}
}
