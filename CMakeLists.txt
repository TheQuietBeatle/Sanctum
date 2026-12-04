cmake_minimum_required(VERSION 3.16)
project(SanctumNavigation LANGUAGES C CXX)

# Reusable navigation and overlay logic; this library does not need a window system.
add_library(sanctum_navigation
    src/NavigationController.cpp
    src/ViewOverlay.cpp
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

# Interactive OpenGL 3.3 demo. GLFW and GLM are downloaded on the first configure;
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

    FetchContent_MakeAvailable(glfw glm)

    add_library(glad STATIC third_party/glad/src/gl.c)
    target_include_directories(glad PUBLIC third_party/glad/include)

    add_executable(sanctum_navigation_demo
        src/NavigationDemoGL.cpp
        src/Texture.cpp
    )
    target_include_directories(sanctum_navigation_demo PRIVATE src third_party/stb)
    target_link_libraries(sanctum_navigation_demo PRIVATE sanctum_navigation glad glfw glm::glm)
    # Copy floor textures next to the executable so they are loaded via a relative path.
    add_custom_command(TARGET sanctum_navigation_demo POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_CURRENT_SOURCE_DIR}/src/textures"
            "$<TARGET_FILE_DIR:sanctum_navigation_demo>/textures"
        COMMENT "Copying floor textures next to sanctum_navigation_demo"
    )
endif()
