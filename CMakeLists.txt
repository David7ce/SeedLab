cmake_minimum_required(VERSION 3.28)
project(seedlab VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Regenerable tool/dependency cache: outside the repo and file-sync trees by default.
if(DEFINED ENV{SEEDLAB_CACHE_DIR} AND NOT "$ENV{SEEDLAB_CACHE_DIR}" STREQUAL "")
    file(TO_CMAKE_PATH "$ENV{SEEDLAB_CACHE_DIR}" SEEDLAB_CACHE_DIR)
elseif(WIN32)
    file(TO_CMAKE_PATH "$ENV{LOCALAPPDATA}/SeedLab/cache" SEEDLAB_CACHE_DIR)
elseif(DEFINED ENV{XDG_CACHE_HOME} AND NOT "$ENV{XDG_CACHE_HOME}" STREQUAL "")
    file(TO_CMAKE_PATH "$ENV{XDG_CACHE_HOME}/seedlab" SEEDLAB_CACHE_DIR)
else()
    file(TO_CMAKE_PATH "$ENV{HOME}/.cache/seedlab" SEEDLAB_CACHE_DIR)
endif()
message(STATUS "SeedLab tool cache: ${SEEDLAB_CACHE_DIR}")

include(FetchContent)
set(FETCHCONTENT_QUIET ON)
set(FETCHCONTENT_BASE_DIR "${SEEDLAB_CACHE_DIR}/fetchcontent" CACHE PATH "SeedLab dependency cache" FORCE)

set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
FetchContent_Declare(SDL3 GIT_REPOSITORY https://github.com/libsdl-org/SDL GIT_TAG release-3.4.22 GIT_SHALLOW ON EXCLUDE_FROM_ALL SYSTEM)
FetchContent_Declare(VulkanHeaders GIT_REPOSITORY https://github.com/KhronosGroup/Vulkan-Headers GIT_TAG vulkan-sdk-1.4.370.0 GIT_SHALLOW ON EXCLUDE_FROM_ALL SYSTEM)
# Header-only use: SOURCE_SUBDIR points nowhere so their own build files are not processed.
FetchContent_Declare(volk GIT_REPOSITORY https://github.com/zeux/volk GIT_TAG vulkan-sdk-1.4.370.0 GIT_SHALLOW ON SOURCE_SUBDIR none)
FetchContent_MakeAvailable(SDL3 VulkanHeaders volk)

find_package(Threads REQUIRED)
find_program(SLANGC slangc HINTS "${SEEDLAB_CACHE_DIR}/slang/bin" "${PROJECT_SOURCE_DIR}/tools/slang/bin"
             "$ENV{VULKAN_SDK}/Bin" "$ENV{VULKAN_SDK}/bin" REQUIRED)

function(seedlab_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /permissive- /utf-8)
        target_compile_definitions(${target} PRIVATE _CRT_SECURE_NO_WARNINGS)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wno-missing-field-initializers)
    endif()
endfunction()

# Core: pure logic without windowing, Vulkan or graphics dependencies.
add_library(seedlab_core STATIC
    src/core/hash.cpp
    src/core/json.cpp
    src/core/rng.cpp
    src/seed/seed.cpp
    src/synthesis/landscape.cpp
    src/synthesis/shallow.cpp
    src/synthesis/generate.cpp
    src/synthesis/authoring.cpp
    src/synthesis/explore.cpp
    src/synthesis/breed.cpp
    src/synthesis/difference.cpp
    src/runtime/cpu_renderer.cpp
    src/optimization/metrics.cpp
)
target_include_directories(seedlab_core PUBLIC "${PROJECT_SOURCE_DIR}/src")
target_compile_definitions(seedlab_core PUBLIC SEEDLAB_VERSION="${PROJECT_VERSION}")
target_link_libraries(seedlab_core PUBLIC Threads::Threads)
seedlab_warnings(seedlab_core)

# GPU: Vulkan device, compute renderer, runtime session, benchmark and experiment.
add_library(seedlab_gpu STATIC
    src/graphics/vk.cpp
    src/graphics/gpu_renderer.cpp
    src/runtime/session.cpp
    src/optimization/benchmark.cpp
    src/optimization/energy.cpp
    src/optimization/experiment.cpp
    src/synthesis/synthesize.cpp
)
target_link_libraries(seedlab_gpu PUBLIC seedlab_core SDL3::SDL3-static Vulkan::Headers ${CMAKE_DL_LIBS})
target_include_directories(seedlab_gpu SYSTEM PUBLIC "${volk_SOURCE_DIR}")
target_compile_definitions(seedlab_gpu PUBLIC VK_NO_PROTOTYPES)
if(WIN32)
    target_compile_definitions(seedlab_gpu PUBLIC VK_USE_PLATFORM_WIN32_KHR NOMINMAX)
endif()
seedlab_warnings(seedlab_gpu)

add_executable(seedlab src/cli/main.cpp)
target_link_libraries(seedlab PRIVATE seedlab_gpu)
seedlab_warnings(seedlab)

# One SPIR-V file per entry point, copied next to the executable.
set(SPV_OUT "${PROJECT_BINARY_DIR}/shaders")
set(SPV_DIR "$<TARGET_FILE_DIR:seedlab>/shaders")
set(SPIRV_FILES)
function(add_shader_source source output_name entry)
    set(out "${SPV_OUT}/${output_name}.spv")
    add_custom_command(OUTPUT "${out}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${SPV_OUT}"
        COMMAND "${SLANGC}" "${PROJECT_SOURCE_DIR}/shaders/${source}" -I "${PROJECT_SOURCE_DIR}/shaders"
                -target spirv -profile spirv_1_5 -entry ${entry} -stage compute -fvk-use-entrypoint-name -O2 ${ARGN} -o "${out}"
        DEPENDS "shaders/${source}" shaders/common.slang
        VERBATIM)
    set(SPIRV_FILES ${SPIRV_FILES} "${out}" PARENT_SCOPE)
endfunction()
add_shader_source(landscape.slang landscape.main main)
add_shader_source(landscape.slang landscape_world.main main -DSEEDLAB_WORLD=1)
add_shader_source(landscape.slang landscape_geo.main main -DSEEDLAB_WORLD=1 -DSEEDLAB_GEOMETRY=1)
add_shader_source(landscape.slang landscape_next.main main -DSEEDLAB_WORLD=1 -DSEEDLAB_GEOMETRY=1 -DSEEDLAB_NEXT=1)
add_shader_source(landscape.slang landscape_fast.main main -DSEEDLAB_WORLD=1 -DSEEDLAB_GEOMETRY=1 -DSEEDLAB_NEXT=1 -DSEEDLAB_HEIGHT_CACHE=1)
add_shader_source(shallow.slang shallow.simulate simulate)
add_shader_source(objects.slang objects.simulate simulate)
add_custom_target(shaders ALL DEPENDS ${SPIRV_FILES}
    COMMAND "${CMAKE_COMMAND}" -E copy_directory "${SPV_OUT}" "${SPV_DIR}")
add_dependencies(shaders seedlab)

enable_testing()
function(add_seedlab_test name source)
    add_executable(${name} ${source})
    target_link_libraries(${name} PRIVATE seedlab_core)
    target_compile_definitions(${name} PRIVATE SEEDLAB_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
    seedlab_warnings(${name})
    add_test(NAME ${name} COMMAND ${name})
endfunction()

add_seedlab_test(core-tests tests/core_tests.cpp)
add_seedlab_test(seed-tests tests/seed_tests.cpp)
add_seedlab_test(synthesis-tests tests/synthesis_tests.cpp)
add_seedlab_test(optimization-tests tests/optimization_tests.cpp)

add_executable(backend-check tests/backend_check.cpp)
target_link_libraries(backend-check PRIVATE seedlab_gpu)
target_compile_definitions(backend-check PRIVATE SEEDLAB_SHADER_DIR="${PROJECT_BINARY_DIR}/shaders")
seedlab_warnings(backend-check)
add_dependencies(backend-check shaders)
add_test(NAME backend-cpu-gpu-match COMMAND backend-check "${PROJECT_SOURCE_DIR}/seeds/landscape.seed.json")
set_tests_properties(backend-cpu-gpu-match PROPERTIES SKIP_RETURN_CODE 77)
add_test(NAME backend-cpu-gpu-coast COMMAND backend-check "${PROJECT_SOURCE_DIR}/seeds/coast.seed.json")
set_tests_properties(backend-cpu-gpu-coast PROPERTIES SKIP_RETURN_CODE 77)
add_test(NAME backend-cpu-gpu-swell COMMAND backend-check "${PROJECT_SOURCE_DIR}/seeds/swell.seed.json")
set_tests_properties(backend-cpu-gpu-swell PROPERTIES SKIP_RETURN_CODE 77)
add_test(NAME backend-cpu-gpu-shallow COMMAND backend-check "${PROJECT_SOURCE_DIR}/seeds/shallow.seed.json" "1.0")
set_tests_properties(backend-cpu-gpu-shallow PROPERTIES SKIP_RETURN_CODE 77)
add_test(NAME backend-cpu-gpu-currents COMMAND backend-check "${PROJECT_SOURCE_DIR}/seeds/currents.seed.json" "3.0")
set_tests_properties(backend-cpu-gpu-currents PROPERTIES SKIP_RETURN_CODE 77)
add_test(NAME backend-cpu-gpu-optics COMMAND backend-check "${PROJECT_SOURCE_DIR}/seeds/optics.seed.json" "3.0")
set_tests_properties(backend-cpu-gpu-optics PROPERTIES SKIP_RETURN_CODE 77)
add_test(NAME backend-cpu-gpu-world COMMAND backend-check "${PROJECT_SOURCE_DIR}/seeds/world.seed.json" "3.0")
set_tests_properties(backend-cpu-gpu-world PROPERTIES SKIP_RETURN_CODE 77)
add_test(NAME backend-cpu-gpu-geometry COMMAND backend-check "${PROJECT_SOURCE_DIR}/seeds/geometry.seed.json" "3.0")
set_tests_properties(backend-cpu-gpu-geometry PROPERTIES SKIP_RETURN_CODE 77)
add_test(NAME backend-cpu-gpu-volcano COMMAND backend-check "${PROJECT_SOURCE_DIR}/seeds/volcano.seed.json" "3.0")
set_tests_properties(backend-cpu-gpu-volcano PROPERTIES SKIP_RETURN_CODE 77)
add_test(NAME backend-cpu-gpu-erosion COMMAND backend-check "${PROJECT_SOURCE_DIR}/seeds/erosion.seed.json" "3.0")
set_tests_properties(backend-cpu-gpu-erosion PROPERTIES SKIP_RETURN_CODE 77)
add_test(NAME backend-cpu-gpu-rings COMMAND backend-check "${PROJECT_SOURCE_DIR}/seeds/rings_rain.seed.json" "2.0")
set_tests_properties(backend-cpu-gpu-rings PROPERTIES SKIP_RETURN_CODE 77)
add_test(NAME backend-cpu-gpu-undersea-cave COMMAND backend-check "${PROJECT_SOURCE_DIR}/seeds/undersea_cave.seed.json" "3.0")
set_tests_properties(backend-cpu-gpu-undersea-cave PROPERTIES SKIP_RETURN_CODE 77)
add_test(NAME backend-cpu-gpu-archipelago COMMAND backend-check "${PROJECT_SOURCE_DIR}/seeds/archipelago.seed.json" "3.0")
set_tests_properties(backend-cpu-gpu-archipelago PROPERTIES SKIP_RETURN_CODE 77)
add_test(NAME backend-cpu-gpu-glacier COMMAND backend-check "${PROJECT_SOURCE_DIR}/seeds/glacier.seed.json" "3.0")
set_tests_properties(backend-cpu-gpu-glacier PROPERTIES SKIP_RETURN_CODE 77)
add_test(NAME backend-cpu-gpu-canyon COMMAND backend-check "${PROJECT_SOURCE_DIR}/seeds/canyon.seed.json" "3.0")
set_tests_properties(backend-cpu-gpu-canyon PROPERTIES SKIP_RETURN_CODE 77)
add_test(NAME backend-cpu-gpu-archipelago-cached COMMAND backend-check "${PROJECT_SOURCE_DIR}/seeds/archipelago_cached.seed.json" "3.0")
set_tests_properties(backend-cpu-gpu-archipelago-cached PROPERTIES SKIP_RETURN_CODE 77)
add_test(NAME backend-cpu-gpu-glacier-cached COMMAND backend-check "${PROJECT_SOURCE_DIR}/seeds/glacier_cached.seed.json" "3.0")
set_tests_properties(backend-cpu-gpu-glacier-cached PROPERTIES SKIP_RETURN_CODE 77)

add_executable(aa-check tests/aa_check.cpp)
target_link_libraries(aa-check PRIVATE seedlab_core)
seedlab_warnings(aa-check)
add_test(NAME aa-quality-check COMMAND aa-check "${PROJECT_SOURCE_DIR}/seeds/landscape.seed.json")

add_executable(hud-tests tests/hud_test.cpp)
target_link_libraries(hud-tests PRIVATE seedlab_core)
seedlab_warnings(hud-tests)
add_test(NAME hud-tests COMMAND hud-tests)

add_executable(synthesis-engine-tests tests/synthesis_engine_tests.cpp)
target_link_libraries(synthesis-engine-tests PRIVATE seedlab_gpu)
target_compile_definitions(synthesis-engine-tests PRIVATE SEEDLAB_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
seedlab_warnings(synthesis-engine-tests)
add_test(NAME synthesis-engine-tests COMMAND synthesis-engine-tests)

if(MSVC AND WIN32)
    add_executable(seedlab64k intro64k/main.cpp)
    target_include_directories(seedlab64k PRIVATE "${PROJECT_SOURCE_DIR}/intro64k")
    target_link_libraries(seedlab64k PRIVATE Vulkan::Headers user32 kernel32)
    target_compile_options(seedlab64k PRIVATE /O1 /GS- /GR- /EHs-c- /Oi- /Zl /utf-8 /W3)
    target_link_options(seedlab64k PRIVATE /ENTRY:entry /SUBSYSTEM:WINDOWS /NODEFAULTLIB /OPT:REF /OPT:ICF
                        /FILEALIGN:512 /MANIFEST:NO /INCREMENTAL:NO /DEBUG:NONE)
    add_test(NAME intro64k-size COMMAND "${CMAKE_COMMAND}" "-DBINARY=$<TARGET_FILE:seedlab64k>"
             -P "${PROJECT_SOURCE_DIR}/intro64k/check_size.cmake")
endif()
