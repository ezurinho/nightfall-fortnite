cmake_minimum_required(VERSION 3.21)
project(nightfall LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Dependencies are vendored under third_party/ so the build works offline.
set(IMGUI_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui")

add_library(imgui_lib STATIC
    ${IMGUI_DIR}/imgui.cpp
    ${IMGUI_DIR}/imgui_draw.cpp
    ${IMGUI_DIR}/imgui_tables.cpp
    ${IMGUI_DIR}/imgui_widgets.cpp
    ${IMGUI_DIR}/backends/imgui_impl_dx11.cpp
    ${IMGUI_DIR}/backends/imgui_impl_win32.cpp
)
target_include_directories(imgui_lib PUBLIC ${IMGUI_DIR} ${IMGUI_DIR}/backends)

add_executable(nightfall
    src/main.cpp
    src/config.cpp
    src/gameplay.cpp
    src/render.cpp
    src/modes.cpp
    src/selfupdate.cpp
    src/fonts_poppins.cpp
)
target_include_directories(nightfall PRIVATE src third_party/json)
target_link_libraries(nightfall PRIVATE imgui_lib d3d11 dxgi dwmapi user32 gdi32 shell32 urlmon ole32 winhttp bcrypt advapi32 winmm)

add_executable(nightfall-tests tests.cpp src/config.cpp src/selfupdate.cpp)
target_include_directories(nightfall-tests PRIVATE src third_party/json)
target_link_libraries(nightfall-tests PRIVATE user32 winhttp bcrypt)

if (MSVC)
    target_compile_options(nightfall PRIVATE /W4 /permissive- /utf-8 /EHsc)
    target_compile_options(nightfall-tests PRIVATE /W4 /permissive- /utf-8 /EHsc)
    target_compile_definitions(nightfall PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX WIN32_LEAN_AND_MEAN)
    target_compile_definitions(nightfall-tests PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX WIN32_LEAN_AND_MEAN)
else()
    target_compile_options(nightfall PRIVATE -Wall -Wextra)
    target_compile_options(nightfall-tests PRIVATE -Wall -Wextra)
endif()

add_custom_command(TARGET nightfall POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        ${CMAKE_CURRENT_SOURCE_DIR}/offsets.json
        $<TARGET_FILE_DIR:nightfall>/offsets.json)
