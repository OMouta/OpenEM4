#pragma once
#include "gpu.hpp"
#include "jobs/scheduler.hpp"
#include "loader.hpp"
#include "scene/animation.hpp"
#include "scene/batch.hpp"
#include "scene/camera.hpp"
#include "scene/light.hpp"
#include "scene/material.hpp"
#include "scene/math.hpp"
#include "scene/particles.hpp"
#include "scene/pick.hpp"
#include "scene/sprite.hpp"
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// Draws prototypes placed in a scene with their lights and particle effects, and a map's terrain
// under them, from what a load hands over.
//
// SDL keeps a released buffer or texture until every submitted command buffer that uses it has
// finished, on Direct3D 12 and on Metal: each command buffer counts the ones it records, and
// SDL destroys a released one at a later submit or wait once no command buffer holds it. Only
// the handle dies at once. So the scene releases its buffers and textures as soon as no command
// buffer still being recorded will use them, without waiting for the GPU.
class ModelView {
public:
    // Frames pose moving parts and simulate particles on the scheduler's free workers as well as
    // the calling thread.
    ModelView(const Gpu& gpu, SDL_GPUTextureFormat color_format, jobs::Scheduler& scheduler);
    ~ModelView();
    ModelView(const ModelView&) = delete;
    ModelView& operator=(const ModelView&) = delete;

    struct Uploaded {
        std::size_t resources = 0;  // Textures and buffers created.
        bool finished = false;      // The load's last item was among them.
        std::string error;          // Why the load failed, if it did.
    };
    // Applies an item a load hands over: creates the texture or buffer it carries, whose data waits
    // for record_uploads, or adds its model or placed instance. Returns the instance a Place made,
    // numbered from 0 in the order placed, or load::none for any other item and for a model with
    // nothing to draw.
    std::size_t apply(load::Item item);
    // How many textures, buffers and models the scene holds: what a further load numbers after.
    load::Numbers numbers() const { return {.textures = textures_.size(), .buffers = buffers_.size(), .models = models_.size()}; }
    // Records the copies of the data of every texture and buffer created since the last call into
    // one copy pass on commands, through one transfer buffer, and returns what has been applied
    // since then.
    Uploaded record_uploads(SDL_GPUCommandBuffer* commands);
    // Releases every texture and buffer of the scene and empties it, ready for another load. Call
    // it only between frames.
    void clear();

    // A camera that frames everything placed so far.
    scene::OrbitCamera framing_camera() const;

    // Moves a placed instance and shows or hides it, from the next draw. Its surfaces keep the
    // order the scene batched them in where they were placed, which decides only which of two
    // surfaces meeting at one depth shows.
    void pose(std::size_t instance, const scene::Mat4& world_from_model, bool shown);
    // Draws what is drawn with an image file's texture with another, which outlives that, or with its
    // own again for null: a screen that plays a video.
    void replace_texture(const std::filesystem::path& file, SDL_GPUTexture* with);
    // Turns a part of an instance in its own space and shows or hides it, whatever pose does to the
    // whole: a door that opens, a cannon that aims, or a flame that is out.
    void pose_part(std::size_t instance, std::size_t part, const scene::Mat4& turn, bool shown);
    // The model that draws an instance.
    const load::Model& model(std::size_t instance) const { return models_.at(instances_.at(instance).model); }
    // Where a bone of an instance placed alone stood in its model's space when it was last drawn, or
    // nothing if it has no such bone or was not in view yet.
    std::optional<scene::Mat4> bone(std::size_t instance, std::string_view name) const;
    // Has an instance placed alone play the first of the names its skeletal parts have an animation
    // for, from the next draw on, or their prototype's own if they have none of them. Playing it
    // already, it goes on, unless the animation plays once and take has changed since. The first
    // animation of an instance blends from nothing: one that repeats starts somewhere in it, so that
    // a crowd does not move in step, and one that plays once starts at its end if settled, as on a
    // person who lay there before the scene showed it.
    void play(std::size_t instance, std::span<const std::string_view> names, float speed, std::int64_t take, bool settled);
    // The light types switched on for one instance, as content::LightType bits, beside those every
    // draw switches on: a vehicle's blue lights a script switched.
    void set_lights(std::size_t instance, std::uint32_t types) { instances_.at(instance).switched = types; }
    // The box around an instance's parts where it stands now, in the pose their meshes were built
    // in, or were last drawn in if placed alone; empty for one without a mesh.
    scene::Box bounds(std::size_t instance) const;
    // The box around its parts in the pose their meshes were built in, in its model's own space,
    // which does not turn with it.
    scene::Box model_bounds(std::size_t instance) const;
    // The shown instances, other than the terrain, with a part whose box a ray enters, nearest
    // first by where it enters them. Parts are tested by the boxes that bounds gives, not by their
    // triangles: an animated person's box around every pose is several times their size.
    std::vector<std::size_t> pick(const scene::Ray& ray) const;
    // A texture mixed by its alpha over the scene's ground, as the ring under a selected unit:
    // triangles in the world, hidden by what stands before them, and the point that orders them among
    // the blended surfaces. The texture must last until the frame is submitted.
    struct Decal {
        SDL_GPUTexture* texture = nullptr;
        std::vector<scene::SpriteVertex> vertices;
        scene::Vec3 centre{};
    };
    // Draws the scene with every animation and flashing light at the given time, the lights of
    // the types switched on for all and those switched on for each instance, and the decals.
    void draw(SDL_GPUCommandBuffer* commands, SDL_GPUTexture* color, Uint32 width, Uint32 height, const scene::OrbitCamera& camera, float seconds,
              const scene::LightSwitches& lights, std::span<const Decal> decals = {});

    // What the scene has uploaded since it was last cleared, and what it holds now.
    struct UploadStats {
        std::size_t buffers = 0, buffer_bytes = 0;
        std::size_t textures = 0, texture_bytes = 0;
        std::size_t staging_bytes = 0, largest_staging = 0;  // In all, and in the largest frame's transfer buffer.
        std::size_t frames = 0;                              // Calls to upload that created resources.
        std::size_t live_buffers = 0, live_textures = 0;
    };
    UploadStats upload_stats() const;

    // What the last draw had placed, drew and left out as out of view. Draw calls are counted as
    // they are issued: one for the surfaces of placed parts that share a mesh, texture and
    // pipeline, one for each blended surface, and one for each run of sprites, which is a
    // particle layer, a corona or a light's lit polygons.
    struct DrawStats {
        std::size_t objects = 0;          // Placed, not counting the terrain.
        std::size_t objects_in_view = 0;  // With a part, layer or light in view.
        std::size_t calls[3]{};           // Draw calls of surfaces by blend: opaque, cut out, blended.
        std::size_t surfaces[3]{};        // Surfaces drawn by blend.
        std::size_t sprites = 0;          // Draw calls.
        std::size_t pipelines = 0;        // Pipelines bound.
        bool placed_order = false;        // Opaque and cut-out surfaces drew in the order placed, unbatched.
        std::size_t particle_layers = 0, particles = 0, coronas = 0, lit = 0;
        std::size_t culled_parts = 0, culled_layers = 0, culled_lights = 0;  // Lights that are on.
    };
    const DrawStats& draw_stats() const { return drawn_; }

    // Where the last draw's time went on the calling thread, in nanoseconds: posing moving parts
    // and recording their upload, simulating particles and building their sprites, building the
    // draw list, culling, ordering it, uploading sprite vertices, and recording the draws.
    struct FrameTimes {
        Uint64 pose = 0, particles = 0, list = 0, cull = 0, order = 0, upload = 0, record = 0;
        Uint64 total() const { return pose + particles + list + cull + order + upload + record; }
    };
    const FrameTimes& frame_times() const { return times_; }

private:
    // A run of a vector's elements, [first, end).
    struct Run {
        std::size_t first, end;
    };
    struct Instance {
        std::size_t model;
        scene::Mat4 world_from_model;
        // What it placed in placed_parts_, placed_layers_, placed_lights_ and blended_surfaces_.
        Run parts, layers, lights, blended;
        bool hidden = false;
        std::uint32_t switched = 0;  // Light types switched on for it alone (set_lights).
    };

    // A run of sprite vertices drawn with one texture, such as one corona.
    struct SpriteDraw {
        Uint32 first_vertex;
        Uint32 vertex_count;
        SDL_GPUTexture* texture;
        scene::Blend blend;  // alpha_blend or additive.
    };

    // A vertex buffer refilled every frame through a transfer buffer of the same size.
    struct FrameBuffer {
        SDL_GPUBuffer* buffer{};
        SDL_GPUTransferBuffer* staging{};
        Uint32 capacity{};  // In bytes, of both.
    };

    std::size_t place(const load::Place& place);
    SDL_GPUTexture* texture(std::size_t number) const {
        if (const auto found = replaced_.find(number); found != replaced_.end()) return found->second;
        return number == load::grey ? fallback_texture_ : textures_[number];
    }
    SDL_GPUTexture* solid_texture(const Uint8 (&rgba)[4]);
    SDL_GPUBuffer* vertex_buffer(std::size_t number) const { return number < first_figure ? buffers_[number] : figures_[number - first_figure].buffer; }
    void upload_poses(SDL_GPUCommandBuffer* commands, float seconds);
    // Maps a frame buffer's staging for size bytes, growing both first if they are smaller.
    std::byte* map(FrameBuffer& frame, Uint32 size);
    // Unmaps it and records the copy of size bytes into the buffer.
    void upload(SDL_GPUCommandBuffer* commands, const FrameBuffer& frame, Uint32 size);
    // Uploads the runs one after another.
    void upload_sprites(SDL_GPUCommandBuffer* commands, std::span<const std::span<const scene::SpriteVertex>> runs);

    SDL_GPUDevice* device_;
    jobs::Scheduler& scheduler_;
    // By blend, then whether the surface is two-sided.
    SDL_GPUGraphicsPipeline* pipelines_[3][2]{};
    SDL_GPUGraphicsPipeline* sprite_pipelines_[2]{};  // Mixed by alpha, then added.
    SDL_GPUTexture* white_texture_{};
    FrameBuffer sprites_, instance_data_;
    SDL_GPUSampler* repeat_sampler_{};
    SDL_GPUSampler* clamp_sampler_{};
    SDL_GPUTexture* fallback_texture_{};
    SDL_GPUTransferBuffer* pose_staging_{};
    Uint32 pose_staging_size_{};
    SDL_GPUTexture* depth_{};
    SDL_GPUTextureFormat depth_format_{};
    Uint32 depth_width_{}, depth_height_{};
    // The scene, by the numbers the load gave them.
    std::vector<SDL_GPUTexture*> textures_;
    std::vector<std::filesystem::path> texture_files_;  // Of each texture, empty if it has none.
    std::map<std::size_t, SDL_GPUTexture*> replaced_;   // By the texture's number.
    std::vector<SDL_GPUBuffer*> buffers_;
    // Textures and buffers created since the last record_uploads, with their data.
    struct Copy {
        load::Item item;
        std::size_t number;  // Of the texture or buffer created for it.
    };
    std::vector<Copy> copies_;
    Uploaded applied_;
    std::vector<load::Model> models_;
    // The part that poses each moving vertex buffer, where its vertices go in the staging, and
    // the time it last posed them.
    struct Poser {
        std::size_t model, part;
        Uint32 offset;
        float seconds;
    };
    std::vector<Poser> posers_;
    std::vector<std::size_t> poser_of_buffer_;  // By buffer number, or load::none.
    std::vector<std::size_t> due_posers_;       // This frame's.
    // A skeletal part of an instance placed alone, which has vertices of its own.
    struct Figure {
        std::shared_ptr<const load::Rig> rig;
        SDL_GPUBuffer* buffer = nullptr;
        std::vector<scene::Vertex> vertices;
        std::vector<scene::Mat4> bones;  // As last posed, in the part's space.
        scene::ClipPlayer player;
        std::vector<std::string> asked;  // The names it was last given to play, and the one it plays.
        const content::VmoAnimation* playing = nullptr;
        bool once = false;
        std::int64_t take = 0;
        scene::Box shape, reach;  // Around the vertices, and around every pose of the animation.
        bool wanted = false, posed = false;  // In view this frame, and posed since it last moved.
        Uint32 offset = 0;
    };
    // The vertex buffers of figures are numbered from here, apart from those the loads number.
    static constexpr std::size_t first_figure = load::none / 2;
    std::vector<Figure> figures_;
    float figures_at_ = 0;  // The time of the last draw.
    std::vector<Instance> instances_;
    // What each placement draws, in the order placed, with boxes in the world around what it
    // can draw at any time. A part's box is empty for an effect, whose layers have their own.
    struct PlacedPart {
        std::size_t instance, model, part;
        std::size_t vertices;  // The number of the buffer it draws from.
        scene::Mat4 world_from_part;
        scene::Box bounds;
        scene::Mat4 turn;  // As pose_part left it.
        bool hidden = false;
    };
    struct PlacedLayer {
        std::size_t placed_part, layer;
        std::uint32_t seed;
        scene::Box bounds;
    };
    struct PlacedLight {
        std::size_t placed_part, light;
        scene::Box bounds;
    };
    std::vector<PlacedPart> placed_parts_;
    bool hidden(const PlacedPart& part) const { return part.hidden || instances_[part.instance].hidden; }
    scene::Box shape(const PlacedPart& part) const;  // Its part's shape, in the world.
    scene::Box reach(const PlacedPart& part) const;  // What its part can fill at any time, in the world.
    std::vector<PlacedLayer> placed_layers_;  // Only layers with a texture.
    std::vector<PlacedLight> placed_lights_;
    // The surfaces of placed parts with a box, in the order placed: opaque and cut-out ones with the
    // placed part of each, and blended ones with their centres in the world.
    std::vector<scene::SurfaceKey> surface_keys_;
    std::vector<std::size_t> surface_parts_;
    struct BlendedSurface {
        std::size_t placed_part, group;
        scene::Vec3 centre;
    };
    std::vector<BlendedSurface> blended_surfaces_;
    std::vector<char> part_visible_, light_visible_, poser_wanted_;  // This frame's.
    // A placed layer in view, simulated for a frame.
    struct ParticleLayer {
        std::size_t placed = 0;
        std::vector<scene::SpriteVertex> vertices;  // Far to near.
        scene::Vec3 centre{};                       // Of the particles.
        std::size_t particles = 0, first_vertex = 0;
    };
    std::vector<ParticleLayer> layers_;  // Kept between frames for their vertices' memory.
    // Every opaque and cut-out surface placed, numbered as in surface_keys_; a frame draws those in
    // view. Surfaces within 16 units of each other keep the order they were placed in. A view whose
    // depth steps span that, such as one 100 units from its target that sees 20,000 units away,
    // draws in the order placed.
    scene::SurfaceBatches batches_{16};
    scene::Vec3 low_{1e30f, 1e30f, 1e30f}, high_{-1e30f, -1e30f, -1e30f};  // Everything placed, for the clip planes.
    // What framing_camera frames: the terrain if the scene has one, otherwise everything placed.
    scene::Vec3 frame_low_{1e30f, 1e30f, 1e30f}, frame_high_{-1e30f, -1e30f, -1e30f};
    std::size_t ground_ = load::none;  // The instance that is the terrain.
    UploadStats stats_;
    DrawStats drawn_;
    FrameTimes times_;
};
