#include "overlay.hpp"
#include "imgui.h"
#include "imgui_impl_sdl3.h"
#include "imgui_impl_sdlgpu3.h"
#include <algorithm>

Overlay::Overlay(const Gpu& gpu, SDL_GPUTextureFormat color_format, SDL_Window* window) : device_(gpu.device), window_(window) {
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    if (window_) ImGui_ImplSDL3_InitForSDLGPU(window_);
    ImGui_ImplSDLGPU3_InitInfo info;
    info.Device = device_;
    info.ColorTargetFormat = color_format;
    ImGui_ImplSDLGPU3_Init(&info);
}

Overlay::~Overlay() {
    // On Metal SDL frees the backend's samplers and pipeline at once, so frames using them must finish first.
    SDL_WaitForGPUIdle(device_);
    ImGui_ImplSDLGPU3_Shutdown();
    if (window_) ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
}

bool Overlay::take(const SDL_Event& event) {
    if (event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_F11) {
        if (!event.key.repeat) {
            visible_ = !visible_;
            last_frame_ = 0;  // Frame times start again when it shows.
        }
        return true;
    }
    if (!visible_ && !panel_) return false;
    if (window_) {
        ImGui_ImplSDL3_ProcessEvent(&event);
    } else {
        // Given straight to Dear ImGui: its SDL backend would capture the system's mouse while a
        // button is held.
        ImGuiIO& io = ImGui::GetIO();
        if (event.type == SDL_EVENT_MOUSE_MOTION) io.AddMousePosEvent(event.motion.x, event.motion.y);
        if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_UP) {
            io.AddMousePosEvent(event.button.x, event.button.y);
            if (event.button.button >= 1 && event.button.button <= 3) {
                // SDL numbers the left, middle and right buttons 1 to 3; Dear ImGui left, right, middle from 0.
                constexpr int buttons[]{0, 2, 1};
                io.AddMouseButtonEvent(buttons[event.button.button - 1], event.type == SDL_EVENT_MOUSE_BUTTON_DOWN);
            }
        }
    }
    switch (event.type) {
    case SDL_EVENT_MOUSE_MOTION:
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
    case SDL_EVENT_MOUSE_WHEEL:
        return ImGui::GetIO().WantCaptureMouse;
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
        return ImGui::GetIO().WantCaptureKeyboard;
    default:
        return false;
    }
}

bool Overlay::wants_keyboard() const { return visible_ && ImGui::GetIO().WantCaptureKeyboard; }

void Overlay::draw(SDL_GPUCommandBuffer* commands, SDL_GPUTexture* color, Uint32 width, Uint32 height, const LoadFigures& load, const ModelView::DrawStats& drawn,
                   const ModelView::FrameTimes& times, const std::function<void()>& panel) {
    if (panel) panel_ = true;
    // The mean frame time and rate over a second, and the slowest frame in it. The first frame's
    // interval shows until a second has passed.
    const Uint64 now = SDL_GetTicksNS();
    const Uint64 interval = last_frame_ ? now - last_frame_ : 0;
    const Uint64 cpu[cpu_parts]{times.pose, times.particles, times.list, times.cull, times.order, times.upload, times.record};
    if (last_frame_) {
        ++span_frames_;
        span_slowest_ = std::max(span_slowest_, interval);
    } else {
        span_start_ = now;
        span_frames_ = span_slowest_ = 0;
        fps_ = 0;
        span_cpu_frames_ = 0;
        std::ranges::fill(span_cpu_, 0);
        for (std::size_t i = 0; i < cpu_parts; ++i) cpu_ms_[i] = static_cast<double>(cpu[i]) / 1e6;
    }
    last_frame_ = now;
    ++span_cpu_frames_;
    for (std::size_t i = 0; i < cpu_parts; ++i) span_cpu_[i] += cpu[i];
    if (span_frames_ > 0 && (now - span_start_ >= 1'000'000'000 || fps_ == 0)) {
        const double seconds = static_cast<double>(now - span_start_) / 1e9;
        fps_ = static_cast<double>(span_frames_) / seconds;
        frame_ms_ = seconds * 1000 / static_cast<double>(span_frames_);
        slowest_ms_ = static_cast<double>(span_slowest_) / 1e6;
        span_start_ = now;
        span_frames_ = span_slowest_ = 0;
        for (std::size_t i = 0; i < cpu_parts; ++i) cpu_ms_[i] = static_cast<double>(span_cpu_[i]) / 1e6 / static_cast<double>(span_cpu_frames_);
        span_cpu_frames_ = 0;
        std::ranges::fill(span_cpu_, 0);
    }

    ImGuiIO& io = ImGui::GetIO();
    if (window_) {
        ImGui_ImplSDL3_NewFrame();
        // Windows gives a display's scale apart from the pixel density; macOS gives it as the density.
        ImGui::GetStyle().FontScaleDpi = SDL_GetWindowDisplayScale(window_) / io.DisplayFramebufferScale.x;
    } else {
        io.DisplaySize = {static_cast<float>(width) / density_, static_cast<float>(height) / density_};
        io.DisplayFramebufferScale = {density_, density_};
        io.DeltaTime = interval > 0 ? static_cast<float>(static_cast<double>(interval) / 1e9) : 1.0f / 60;
    }
    ImGui_ImplSDLGPU3_NewFrame();
    ImGui::NewFrame();
    ImGui::SetNextWindowPos({8, 8});
    ImGui::SetNextWindowBgAlpha(0.7f);
    constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
                                       ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoMove;
    if (visible_ && ImGui::Begin("Overlay", nullptr, flags)) {
        constexpr double mib = 1 << 20;
        // The font is fixed-width, so fixed-width fields keep the columns, and the panel's size,
        // from moving as the numbers change.
        ImGui::Text("Frame    %8.2f ms       %8.1f fps", frame_ms_, fps_);
        ImGui::Text("Slowest  %8.2f ms", slowest_ms_);
        double cpu_total = 0;
        for (const double ms : cpu_ms_) cpu_total += ms;
        constexpr const char* cpu_names[cpu_parts]{"pose", "particles", "list", "cull", "order", "upload", "record"};
        ImGui::Text("Scene    %8.2f ms       %8.2f ms %s", cpu_total, cpu_ms_[0], cpu_names[0]);
        for (std::size_t i = 1; i < cpu_parts; ++i) ImGui::Text("                           %8.2f ms %s", cpu_ms_[i], cpu_names[i]);
        ImGui::Separator();
        ImGui::Text("%-9s%8.2f s", load.loaded ? "Loaded" : "Loading", static_cast<double>(load.nanoseconds) / 1e9);
        ImGui::Text("Uploads  %8zu frames   %8.1f ms slowest", load.frames, static_cast<double>(load.longest_upload) / 1e6);
        ImGui::Text("Buffers  %8zu          %8.1f MiB", load.uploads.buffers, static_cast<double>(load.uploads.buffer_bytes) / mib);
        ImGui::Text("Textures %8zu          %8.1f MiB", load.uploads.textures, static_cast<double>(load.uploads.texture_bytes) / mib);
        ImGui::Text("Staging  %8.1f MiB      %8.1f MiB largest", static_cast<double>(load.uploads.staging_bytes) / mib,
                    static_cast<double>(load.uploads.largest_staging) / mib);
        ImGui::Text("Waiting  %8.1f MiB peak %8zu loader waits", static_cast<double>(load.waiting_peak) / mib, load.loader_waits);
        ImGui::Text("Ahead    %8.1f MiB peak %8zu decoder waits", static_cast<double>(load.ahead_peak) / mib, load.ahead_waits);
        ImGui::Text("Memory   %8.0f MiB      %8.0f MiB peak", load.memory, load.peak_memory);
        ImGui::Separator();
        ImGui::Text("Objects  %8zu          %8zu in view", drawn.objects, drawn.objects_in_view);
        ImGui::Text("Draws    %8zu          %8zu opaque", drawn.calls[0] + drawn.calls[1] + drawn.calls[2] + drawn.sprites, drawn.calls[0]);
        ImGui::Text("                           %8zu cut-out", drawn.calls[1]);
        ImGui::Text("                           %8zu blended", drawn.calls[2]);
        ImGui::Text("                           %8zu sprites", drawn.sprites);
        ImGui::Text("Surfaces %8zu          %8zu opaque", drawn.surfaces[0] + drawn.surfaces[1] + drawn.surfaces[2], drawn.surfaces[0]);
        ImGui::Text("                           %8zu cut-out", drawn.surfaces[1]);
        ImGui::Text("                           %8zu blended", drawn.surfaces[2]);
        ImGui::Text("Pipelines%8zu          %s", drawn.pipelines, drawn.placed_order ? "in placed order" : "batched");
        ImGui::Text("Effects  %8zu layers   %8zu particles", drawn.particle_layers, drawn.particles);
        ImGui::Text("Lights   %8zu coronas  %8zu lit", drawn.coronas, drawn.lit);
        ImGui::Text("Culled   %8zu parts    %8zu layers", drawn.culled_parts, drawn.culled_layers);
        ImGui::Text("                           %8zu lights", drawn.culled_lights);
    }
    if (visible_) ImGui::End();
    if (panel) panel();
    ImGui::Render();

    ImDrawData* data = ImGui::GetDrawData();
    ImGui_ImplSDLGPU3_PrepareDrawData(data, commands);
    SDL_GPUColorTargetInfo target{};
    target.texture = color;
    target.load_op = SDL_GPU_LOADOP_LOAD;
    target.store_op = SDL_GPU_STOREOP_STORE;
    SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(commands, &target, 1, nullptr);
    ImGui_ImplSDLGPU3_RenderDrawData(data, commands, pass);
    SDL_EndGPURenderPass(pass);
}
