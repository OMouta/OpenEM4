cmake_minimum_required(VERSION 3.25)
project(OpenEM4 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(WIN32 AND MSVC AND CMAKE_SIZEOF_VOID_P EQUAL 8 AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(AMD64|amd64|x86_64)$")
  set(shader_format dxil)
elseif(APPLE AND CMAKE_SYSTEM_PROCESSOR STREQUAL "arm64")
  set(shader_format msl)
else()
  message(FATAL_ERROR "Use an x64 MSVC developer prompt or a native Apple Silicon toolchain.")
endif()

# The sanitize preset sets this to address,undefined. Every target is built with the sanitizers,
# the fetched libraries too, so that what libc++ and the sanitizer runtimes check agrees across the
# program. MSVC has only AddressSanitizer.
set(OPENEM4_SANITIZERS "" CACHE STRING "Sanitizers for every target, as -fsanitize takes them, such as address,undefined")
if(OPENEM4_SANITIZERS)
  if(MSVC)
    if(NOT OPENEM4_SANITIZERS STREQUAL "address")
      message(FATAL_ERROR "MSVC has only the address sanitizer.")
    endif()
    add_compile_options(/fsanitize=address /Zi)
  else()
    add_compile_options(-fsanitize=${OPENEM4_SANITIZERS} -fno-omit-frame-pointer -g)
    add_link_options(-fsanitize=${OPENEM4_SANITIZERS})
  endif()
endif()

include(FetchContent)
set(SDL_SHARED OFF)
set(SDL_STATIC ON)
set(SDL_TEST_LIBRARY OFF)
FetchContent_Declare(SDL URL https://codeload.github.com/libsdl-org/SDL/tar.gz/f00dc919ca35b9756316e86c4777392de442f9b2)
FetchContent_Declare(Catch2 URL https://codeload.github.com/catchorg/Catch2/tar.gz/5010924c4d8e912e64fd64a11819eecacf572c06)
# Only the inflate sources are compiled, so zlib's own build files are skipped.
FetchContent_Declare(zlib URL https://codeload.github.com/madler/zlib/tar.gz/99623ef7097352da7993ba614161fd6a311e046e SOURCE_SUBDIR unused)
# Flecs 4.2.0 and EnTT 4.0.0, compared for the entity store (T07). The world is built on EnTT;
# Flecs is kept for the tests and the ECS benchmark only.
FetchContent_Declare(flecs URL https://codeload.github.com/SanderMertens/flecs/tar.gz/6566d4b7bdc597d0b74d5e0a4104d4ae6ac49402 SOURCE_SUBDIR unused)
FetchContent_Declare(entt URL https://codeload.github.com/skypjack/entt/tar.gz/85c6bba014049b5de8fad49d25424df2f1f6a8c1 SOURCE_SUBDIR unused)
# Dear ImGui 1.93.1, for the viewer's debug overlay.
FetchContent_Declare(imgui URL https://codeload.github.com/ocornut/imgui/tar.gz/1ddd7ee13d12cf2663ca175141e38398fab39711 SOURCE_SUBDIR unused)
# stb_image 2.34, for the JPEG textures mod models name. Only its JPEG decoder is compiled.
FetchContent_Declare(stb URL https://codeload.github.com/nothings/stb/tar.gz/6b5799bae8a1fe3792691ef4b72ae26434c3e799 SOURCE_SUBDIR unused)
# Recast & Detour 1.6.0, for walkable navigation (T08).
FetchContent_Declare(recastnavigation URL https://codeload.github.com/recastnavigation/recastnavigation/tar.gz/6dc1667f580357e8a2154c28b7867bea7e8ad3a7 SOURCE_SUBDIR unused)
# miniaudio 0.11.26, for music, speech and sound (T09).
FetchContent_Declare(miniaudio URL https://codeload.github.com/mackron/miniaudio/tar.gz/877ea4a7c2601c7b0f2a44e83dfac42e6470fea6 SOURCE_SUBDIR unused)
# pl_mpeg at a revision of December 2025, for the game's MPEG-1 videos.
FetchContent_Declare(pl_mpeg URL https://codeload.github.com/phoboslab/pl_mpeg/tar.gz/c871f2be022ece7ef4f64230b4fb8e1fb9eb6023 SOURCE_SUBDIR unused)
FetchContent_MakeAvailable(SDL Catch2 zlib flecs entt imgui stb recastnavigation miniaudio pl_mpeg)
# Jolt Physics 5.7.0, for contact between movers (T08). Only the library: as a subproject its
# build file adds no samples, tests or viewer. Results are the same on every platform and compiler
# (CROSS_PLATFORM_DETERMINISTIC, which also turns off FMA). On x86-64 it uses SSE2 alone, which
# every x86-64 processor has; Windows 11 does not require AVX, AVX2, LZCNT, TZCNT or F16C, and its
# build file sets no instruction set under Ninja anyway. ARM64 uses NEON without options. No GPU
# compute, debug renderer, profiler or object streams; the dynamic MSVC runtime, as the rest of the
# build; no link-time optimisation; its own warnings not errors.
set(CROSS_PLATFORM_DETERMINISTIC ON)
foreach(option USE_SSE4_1 USE_SSE4_2 USE_AVX USE_AVX2 USE_AVX512 USE_LZCNT USE_TZCNT USE_F16C USE_FMADD JPH_USE_DX12 JPH_USE_VK JPH_USE_MTL JPH_USE_CPU_COMPUTE
    DEBUG_RENDERER_IN_DEBUG_AND_RELEASE PROFILER_IN_DEBUG_AND_RELEASE ENABLE_OBJECT_STREAM USE_STATIC_MSVC_RUNTIME_LIBRARY INTERPROCEDURAL_OPTIMIZATION
    ENABLE_ALL_WARNINGS GENERATE_DEBUG_SYMBOLS FLOATING_POINT_EXCEPTIONS_ENABLED ENABLE_INSTALL)
  set(${option} OFF)
endforeach()
FetchContent_Declare(JoltPhysics URL https://codeload.github.com/jrouwe/JoltPhysics/tar.gz/cf16769bb0ede9c45d57d06068ff0689e9702f5c SOURCE_SUBDIR Build SYSTEM)
FetchContent_MakeAvailable(JoltPhysics)

set(OPENEM4_SHADER_DIR "" CACHE PATH "Optional directory of precompiled shaders")
set(output_dir "${CMAKE_CURRENT_BINARY_DIR}/bin")
set(shader_outputs)
foreach(shader model sprite)
  foreach(stage vertex fragment)
    set(name "${shader}.${stage}.${shader_format}")
    set(output "${output_dir}/shaders/${name}")
    if(OPENEM4_SHADER_DIR)
      set(input "${OPENEM4_SHADER_DIR}/${name}")
      add_custom_command(OUTPUT "${output}" COMMAND ${CMAKE_COMMAND} -E make_directory "${output_dir}/shaders"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${input}" "${output}" DEPENDS "${input}" VERBATIM)
    else()
      find_program(SHADERCROSS shadercross REQUIRED)
      set(input "${CMAKE_CURRENT_SOURCE_DIR}/shaders/${shader}.${stage}.hlsl")
      add_custom_command(OUTPUT "${output}" COMMAND ${CMAKE_COMMAND} -E make_directory "${output_dir}/shaders"
        COMMAND "${SHADERCROSS}" "${input}" -t ${stage} -o "${output}" DEPENDS "${input}" "${SHADERCROSS}" VERBATIM)
    endif()
    list(APPEND shader_outputs "${output}")
  endforeach()
endforeach()

add_executable(openem4 src/main.cpp src/gpu.cpp src/loader.cpp src/model_view.cpp src/hud.cpp src/hud_buttons.cpp src/menu.cpp src/overlay.cpp src/play.cpp src/video.cpp src/viewer.cpp ${shader_outputs})
set_target_properties(openem4 PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${output_dir}")
target_include_directories(openem4 PRIVATE src)
target_link_libraries(openem4 PRIVATE SDL3::SDL3 openem4_content openem4_audio imgui pl_mpeg)
configure_file("${sdl_SOURCE_DIR}/LICENSE.txt" "${output_dir}/licenses/SDL.txt" COPYONLY)

# The core and the SDL3 and SDL GPU backends; no demo window.
add_library(imgui STATIC "${imgui_SOURCE_DIR}/imgui.cpp" "${imgui_SOURCE_DIR}/imgui_draw.cpp" "${imgui_SOURCE_DIR}/imgui_tables.cpp"
  "${imgui_SOURCE_DIR}/imgui_widgets.cpp" "${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp" "${imgui_SOURCE_DIR}/backends/imgui_impl_sdlgpu3.cpp")
target_include_directories(imgui SYSTEM PUBLIC "${imgui_SOURCE_DIR}" "${imgui_SOURCE_DIR}/backends")
target_link_libraries(imgui PUBLIC SDL3::SDL3)
configure_file("${imgui_SOURCE_DIR}/LICENSE.txt" "${output_dir}/licenses/Dear ImGui.txt" COPYONLY)

add_library(openem4_content STATIC src/content/bytes.cpp src/content/dds.cpp src/content/dialog.cpp src/content/e4m.cpp src/content/e4p.cpp src/content/effect.cpp
  src/content/eft.cpp src/content/files.cpp src/content/fire.cpp src/content/jpeg.cpp src/content/map.cpp src/content/packed.cpp src/content/prototype.cpp
  src/content/font.cpp src/content/keys.cpp src/content/router.cpp src/content/strings.cpp src/content/terrain_rules.cpp src/content/tga.cpp src/content/units.cpp src/content/v3o.cpp src/content/video.cpp src/content/vmo.cpp src/content/xml.cpp src/scene/animation.cpp src/scene/batch.cpp src/scene/light.cpp src/scene/material.cpp src/scene/mesh.cpp
  src/scene/particles.cpp src/scene/pick.cpp src/scene/sprite.cpp src/scene/visibility.cpp src/script/host.cpp src/script/lexer.cpp src/script/parser.cpp src/script/runtime.cpp
  src/game/animate.cpp src/game/collision.cpp src/game/fire.cpp src/game/freeplay.cpp src/game/gangster.cpp src/game/navigation.cpp src/game/rigid.cpp src/game/save.cpp src/game/session.cpp src/game/trains.cpp src/game/walk.cpp src/game/world.cpp src/jobs/scheduler.cpp
  "${zlib_SOURCE_DIR}/adler32.c" "${zlib_SOURCE_DIR}/crc32.c" "${zlib_SOURCE_DIR}/inffast.c"
  "${zlib_SOURCE_DIR}/inflate.c" "${zlib_SOURCE_DIR}/inftrees.c" "${zlib_SOURCE_DIR}/zutil.c")
target_include_directories(openem4_content PUBLIC src PRIVATE "${zlib_SOURCE_DIR}")
target_include_directories(openem4_content SYSTEM PRIVATE "${stb_SOURCE_DIR}")
target_link_libraries(openem4_content PUBLIC entt recast PRIVATE Jolt pl_mpeg)
# Finding the installation, its profiles and the per-user settings.
target_sources(openem4_content PRIVATE src/install/installation.cpp src/install/sha256.cpp)
# walk.cpp inlines Detour's arithmetic and collision.cpp Jolt's, so they are built as those are.
# Jolt's compile definitions reach this library's sources through the Jolt target.
if(NOT MSVC)
  set_source_files_properties(src/game/walk.cpp src/game/collision.cpp PROPERTIES COMPILE_OPTIONS -ffp-contract=off)
endif()
configure_file("${zlib_SOURCE_DIR}/LICENSE" "${output_dir}/licenses/zlib.txt" COPYONLY)
configure_file("${stb_SOURCE_DIR}/LICENSE" "${output_dir}/licenses/stb.txt" COPYONLY)

# The core, the C++ API and cached queries; no systems, pipeline, reflection, scripting or REST.
# Without query plans, 4.2.0's sorted queries return whole tables where they should return
# slices, repeating entities that span tables.
add_library(flecs STATIC "${flecs_SOURCE_DIR}/distr/flecs.c")
target_include_directories(flecs SYSTEM PUBLIC "${flecs_SOURCE_DIR}/distr")
target_compile_definitions(flecs PUBLIC FLECS_CUSTOM_BUILD FLECS_CPP FLECS_CACHED_QUERIES FLECS_QUERY_PLANS FLECS_OS_API_IMPL)
configure_file("${flecs_SOURCE_DIR}/LICENSE" "${output_dir}/licenses/Flecs.txt" COPYONLY)
add_library(entt INTERFACE)
target_include_directories(entt SYSTEM INTERFACE "${entt_SOURCE_DIR}/src")
configure_file("${entt_SOURCE_DIR}/LICENSE" "${output_dir}/licenses/EnTT.txt" COPYONLY)

# Recast builds navigation meshes and Detour searches them. Recast's layers and detail meshes,
# DetourCrowd, DetourTileCache, the debug utilities and the demo are not built. Queries use a
# filter of their own and 64-bit polygon references. Clang may fuse a product and a sum into one
# rounding where MSVC rounds twice; -ffp-contract=off keeps both, so the platforms agree.
set(recast_dir "${recastnavigation_SOURCE_DIR}")
add_library(recast STATIC "${recast_dir}/Recast/Source/Recast.cpp" "${recast_dir}/Recast/Source/RecastAlloc.cpp" "${recast_dir}/Recast/Source/RecastArea.cpp"
  "${recast_dir}/Recast/Source/RecastAssert.cpp" "${recast_dir}/Recast/Source/RecastContour.cpp" "${recast_dir}/Recast/Source/RecastFilter.cpp"
  "${recast_dir}/Recast/Source/RecastMesh.cpp" "${recast_dir}/Recast/Source/RecastRasterization.cpp" "${recast_dir}/Recast/Source/RecastRegion.cpp"
  "${recast_dir}/Detour/Source/DetourAlloc.cpp" "${recast_dir}/Detour/Source/DetourAssert.cpp" "${recast_dir}/Detour/Source/DetourCommon.cpp"
  "${recast_dir}/Detour/Source/DetourNavMesh.cpp" "${recast_dir}/Detour/Source/DetourNavMeshBuilder.cpp" "${recast_dir}/Detour/Source/DetourNavMeshQuery.cpp"
  "${recast_dir}/Detour/Source/DetourNode.cpp")
target_include_directories(recast SYSTEM PUBLIC "${recast_dir}/Recast/Include" "${recast_dir}/Detour/Include")
target_compile_definitions(recast PUBLIC DT_VIRTUAL_QUERYFILTER DT_POLYREF64)
if(NOT MSVC)
  target_compile_options(recast PRIVATE -ffp-contract=off)
endif()
# With 64-bit polygon references a dtLink needs 8-byte alignment, and Detour lays out tile data in
# steps of 4 bytes. The undefined behaviour sanitizer reports each access; Detour is left as it is.
if(OPENEM4_SANITIZERS MATCHES "undefined")
  target_compile_options(recast PRIVATE -fno-sanitize=alignment)
endif()
configure_file("${recast_dir}/License.txt" "${output_dir}/licenses/Recast Navigation.txt" COPYONLY)
configure_file("${joltphysics_SOURCE_DIR}/LICENSE" "${output_dir}/licenses/Jolt Physics.txt" COPYONLY)

# miniaudio and the stb_vorbis it ships, compiled once in src/audio/miniaudio.c, which states the
# parts left out. miniaudio picks the platform's backends itself. On Apple it is given the audio
# frameworks rather than loading them at run time.
add_library(miniaudio STATIC src/audio/miniaudio.c)
target_include_directories(miniaudio SYSTEM PUBLIC "${miniaudio_SOURCE_DIR}")
if(APPLE)
  target_link_libraries(miniaudio PRIVATE "-framework CoreFoundation" "-framework CoreAudio" "-framework AudioToolbox")
endif()
configure_file("${miniaudio_SOURCE_DIR}/LICENSE" "${output_dir}/licenses/miniaudio.txt" COPYONLY)
# The game's videos. The notice is in the header, which names the licence without its text.
add_library(pl_mpeg STATIC src/pl_mpeg.c)
target_include_directories(pl_mpeg SYSTEM PUBLIC "${pl_mpeg_SOURCE_DIR}")
configure_file("${pl_mpeg_SOURCE_DIR}/pl_mpeg.h" "${output_dir}/licenses/pl_mpeg.txt" COPYONLY)
# Music, sound and speech from the content roots, fed by a session's presentation calls.
add_library(openem4_audio STATIC src/audio/formats.cpp src/audio/player.cpp)
target_link_libraries(openem4_audio PUBLIC openem4_content PRIVATE miniaudio)

enable_testing()
add_executable(openem4_tests tests/batch.cpp tests/camera.cpp tests/contact.cpp tests/content.cpp tests/ecs.cpp tests/game.cpp tests/gangster.cpp tests/heap.cpp tests/jobs.cpp tests/loading.cpp tests/missions.cpp tests/pick.cpp tests/rigid.cpp tests/runtime.cpp tests/save.cpp tests/script.cpp
  tests/shaders.cpp tests/ui.cpp tests/visibility.cpp)
target_link_libraries(openem4_tests PRIVATE Catch2::Catch2WithMain openem4_content flecs entt)
target_sources(openem4_tests PRIVATE tests/install.cpp src/hud_buttons.cpp)
target_include_directories(openem4_tests PRIVATE src)
target_compile_definitions(openem4_tests PRIVATE OPENEM4_SHADER_FORMAT="${shader_format}")
add_dependencies(openem4_tests openem4)
target_sources(openem4_tests PRIVATE tests/audio.cpp)
target_link_libraries(openem4_tests PRIVATE openem4_audio)
# AddressSanitizer gives stack frames redzones, so the script runtime's bound on its native stack
# cannot hold in that build. The normal build checks it.
if(OPENEM4_SANITIZERS MATCHES "address")
  add_test(NAME openem4_tests COMMAND openem4_tests "~Deep nesting stops at a fixed depth inside a bounded native stack")
else()
  add_test(NAME openem4_tests COMMAND openem4_tests)
endif()
set_tests_properties(openem4_tests PROPERTIES WORKING_DIRECTORY "${output_dir}")

# The T07 entity-store benchmark. The test runs its smallest tier, failing on a check, never on a time.
add_executable(openem4_ecs bench/ecs.cpp bench/ecs_entt.cpp bench/ecs_flecs.cpp)
target_link_libraries(openem4_ecs PRIVATE flecs entt)
add_test(NAME openem4_ecs COMMAND openem4_ecs 1000 --ticks 100 --repetitions 3)
