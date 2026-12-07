cmake_minimum_required(VERSION 3.16)
project(SanctumNavigation LANGUAGES C CXX)

# Reusable navigation and overlay logic; this library does not need a window system.
add_library(sanctum_navigation
    src/NavigationController.cpp
    src/ViewOverlay.cpp
    src/DoomStalker.cpp
    src/StormSystem.cpp
    src/Interactable.cpp
    src/SceneModels.cpp
    src/CaveCeiling.cpp
)
target_include_directories(sanctum_navigation PUBLIC include)
target_compile_features(sanctum_navigation PUBLIC cxx_std_17)

include(CTest)
if(BUILD_TESTING)
    # Headless behavior tests run without opening the interactive demo.
    add_executable(sanctum_navigation_tests tests/NavigationControllerTests.cpp)
    target_link_libraries(sanctum_navigation_tests PRIVATE sanctum_navigation)
    add_test(NAME sanctum_navigation_tests COMMAND sanctum_navigation_tests)
endif()

# Interactive OpenGL 3.3 demo. GLFW, GLM and Assimp are downloaded on the first configure;
# glad (the GL loader) and stb (image loading, HUD font) are vendored in third_party/.
option(SANCTUM_BUILD_DEMO "Build the OpenGL navigation demo" ON)
if(SANCTUM_BUILD_DEMO)
    include(FetchContent)
    if(POLICY CMP0135)
        cmake_policy(SET CMP0135 NEW)
    endif()

    set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
    set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(glfw
        URL https://github.com/glfw/glfw/releases/download/3.4/glfw-3.4.zip)

    set(GLM_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(GLM_BUILD_INSTALL OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(glm
        URL https://github.com/g-truc/glm/archive/refs/tags/1.0.1.zip)

    # Assimp (pinned) loads the .obj/.fbx/.gltf models; only those three importers are built.
    set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
    set(ASSIMP_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(ASSIMP_BUILD_ASSIMP_TOOLS OFF CACHE BOOL "" FORCE)
    set(ASSIMP_BUILD_SAMPLES OFF CACHE BOOL "" FORCE)
    set(ASSIMP_INSTALL OFF CACHE BOOL "" FORCE)
    set(ASSIMP_NO_EXPORT ON CACHE BOOL "" FORCE)
    set(ASSIMP_WARNINGS_AS_ERRORS OFF CACHE BOOL "" FORCE)
    set(ASSIMP_INJECT_DEBUG_POSTFIX OFF CACHE BOOL "" FORCE)
    set(ASSIMP_BUILD_ZLIB ON CACHE BOOL "" FORCE)
    set(ASSIMP_BUILD_USE_CCACHE OFF CACHE BOOL "" FORCE) # its global ccache launcher breaks NMake/MSVC builds
    set(ASSIMP_BUILD_ALL_IMPORTERS_BY_DEFAULT OFF CACHE BOOL "" FORCE)
    set(ASSIMP_BUILD_OBJ_IMPORTER ON CACHE BOOL "" FORCE)
    set(ASSIMP_BUILD_FBX_IMPORTER ON CACHE BOOL "" FORCE)
    set(ASSIMP_BUILD_GLTF_IMPORTER ON CACHE BOOL "" FORCE)
    FetchContent_Declare(assimp
        URL https://github.com/assimp/assimp/archive/refs/tags/v5.4.3.zip)

    # miniaudio (pinned, one header) decodes and plays the sound files. Only the header is used:
    # SOURCE_SUBDIR names a folder that does not exist, so its own CMake project is not built.
    FetchContent_Declare(miniaudio
        URL https://github.com/mackron/miniaudio/archive/refs/tags/0.11.22.zip
        SOURCE_SUBDIR header-only)

    FetchContent_MakeAvailable(glfw glm assimp miniaudio)

    add_library(glad STATIC third_party/glad/src/gl.c)
    target_include_directories(glad PUBLIC third_party/glad/include)

    add_executable(sanctum_navigation_demo
        src/NavigationDemoGL.cpp
        src/Texture.cpp
        src/Model.cpp
        src/Animator.cpp
        src/RoomBuilder.cpp
        src/AudioSystem.cpp
        src/StormAudio.cpp
    )
    target_include_directories(sanctum_navigation_demo PRIVATE src third_party/stb ${miniaudio_SOURCE_DIR})
    target_link_libraries(sanctum_navigation_demo PRIVATE sanctum_navigation glad glfw glm::glm assimp::assimp)
    # The location pictures are also looked up in the source tree, so a photo dropped into
    # assets/textures/locations shows on the next run without a rebuild.
    target_compile_definitions(sanctum_navigation_demo PRIVATE
        SANCTUM_SOURCE_ASSETS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets")
    # Copy assets/ next to the executable so every file is loaded relative to the exe.
    add_custom_command(TARGET sanctum_navigation_demo POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_CURRENT_SOURCE_DIR}/assets"
            "$<TARGET_FILE_DIR:sanctum_navigation_demo>/assets"
        COMMENT "Copying assets next to sanctum_navigation_demo"
    )
endif()
