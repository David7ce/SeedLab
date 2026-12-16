cmake_minimum_required(VERSION 3.28)
project(reality_engine VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

include(FetchContent)
set(FETCHCONTENT_QUIET ON)

set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
FetchContent_Declare(SDL3 GIT_REPOSITORY https://github.com/libsdl-org/SDL GIT_TAG release-3.4.22 GIT_SHALLOW ON EXCLUDE_FROM_ALL SYSTEM)
FetchContent_Declare(VulkanHeaders GIT_REPOSITORY https://github.com/KhronosGroup/Vulkan-Headers GIT_TAG vulkan-sdk-1.4.370.0 GIT_SHALLOW ON EXCLUDE_FROM_ALL SYSTEM)
# Header-only use: SOURCE_SUBDIR points nowhere so their own build files are not processed.
FetchContent_Declare(volk GIT_REPOSITORY https://github.com/zeux/volk GIT_TAG vulkan-sdk-1.4.370.0 GIT_SHALLOW ON SOURCE_SUBDIR none)
FetchContent_Declare(miniaudio GIT_REPOSITORY https://github.com/mackron/miniaudio GIT_TAG 0.11.26 GIT_SHALLOW ON SOURCE_SUBDIR none)
FetchContent_MakeAvailable(SDL3 VulkanHeaders volk miniaudio)

find_program(SLANGC slangc HINTS "${PROJECT_SOURCE_DIR}/tools/slang/bin" "$ENV{VULKAN_SDK}/Bin" "$ENV{VULKAN_SDK}/bin" REQUIRED)

add_executable(reality-engine src/main.cpp src/renderer.cpp src/vk.cpp src/audio.cpp)
target_link_libraries(reality-engine PRIVATE SDL3::SDL3-static Vulkan::Headers ${CMAKE_DL_LIBS})
target_include_directories(reality-engine SYSTEM PRIVATE "${volk_SOURCE_DIR}" "${miniaudio_SOURCE_DIR}")
target_compile_definitions(reality-engine PRIVATE VK_NO_PROTOTYPES)
if(WIN32)
    target_compile_definitions(reality-engine PRIVATE VK_USE_PLATFORM_WIN32_KHR NOMINMAX)
endif()
if(MSVC)
    target_compile_options(reality-engine PRIVATE /W4 /permissive- /utf-8)
else()
    target_compile_options(reality-engine PRIVATE -Wall -Wextra -Wno-missing-field-initializers)
endif()

# One SPIR-V file per entry point, next to the executable.
set(SPV_DIR "$<TARGET_FILE_DIR:reality-engine>/shaders")
set(SPV_OUT "${PROJECT_BINARY_DIR}/shaders")
set(SPIRV_FILES)
function(add_shader module entry)
    set(out "${SPV_OUT}/${module}.${entry}.spv")
    add_custom_command(OUTPUT "${out}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${SPV_OUT}"
        COMMAND "${SLANGC}" "${PROJECT_SOURCE_DIR}/shaders/${module}.slang" -I "${PROJECT_SOURCE_DIR}/shaders"
                -target spirv -profile spirv_1_5 -entry ${entry} -stage compute -fvk-use-entrypoint-name -O2 -o "${out}"
        DEPENDS "shaders/${module}.slang" shaders/common.slang
        VERBATIM)
    set(SPIRV_FILES ${SPIRV_FILES} "${out}" PARENT_SCOPE)
endfunction()
add_shader(noise bake)
add_shader(noise flow)
add_shader(particles init)
add_shader(particles simulate)
add_shader(particles splat)
add_shader(scene cone)
add_shader(scene main)
add_shader(volume main)
add_shader(post down)
add_shader(post up)
add_shader(post composite)
add_custom_target(shaders ALL DEPENDS ${SPIRV_FILES}
    COMMAND "${CMAKE_COMMAND}" -E copy_directory "${SPV_OUT}" "${SPV_DIR}")
add_dependencies(shaders reality-engine)

enable_testing()
add_executable(music-test src/music_test.cpp)
add_test(NAME music COMMAND music-test)
