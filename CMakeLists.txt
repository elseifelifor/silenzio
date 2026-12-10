cmake_minimum_required(VERSION 3.16)
project(Silenzio LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Корневая папка проекта
set(ROOT "${CMAKE_CURRENT_SOURCE_DIR}")
set(IMGUI_DIR "${ROOT}/imgui")

set(IMGUI_SOURCES
    "${IMGUI_DIR}/imgui.cpp"
    "${IMGUI_DIR}/imgui_draw.cpp"
    "${IMGUI_DIR}/imgui_tables.cpp"
    "${IMGUI_DIR}/imgui_widgets.cpp"
    "${IMGUI_DIR}/imgui_impl_win32.cpp"
    "${IMGUI_DIR}/imgui_impl_dx11.cpp"
)

add_executable(Silenzio
    "${ROOT}/CS2/Source/main.cpp"

    "${ROOT}/CS2/Include/Silenzio/Memory/Memory.cpp"

    "${ROOT}/CS2/Include/Silenzio/Gui/Gui.cpp"
    "${ROOT}/CS2/Include/Silenzio/Gui/Preview3D.cpp"

    "${ROOT}/CS2/Include/Silenzio/ESP/ESP.cpp"
    "${ROOT}/CS2/Include/Silenzio/ESP/OffsetDumper.cpp"

    ${IMGUI_SOURCES}
)

target_include_directories(Silenzio PRIVATE
    "${ROOT}/CS2/Include"
    "${IMGUI_DIR}"
)

target_compile_definitions(Silenzio PRIVATE
    UNICODE
    _UNICODE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
)

if(MSVC)
    target_compile_options(Silenzio PRIVATE /W4 /permissive- /EHsc)
    set_target_properties(Silenzio PROPERTIES WIN32_EXECUTABLE FALSE)
else()
    target_compile_options(Silenzio PRIVATE -Wall -Wextra)
endif()

target_link_libraries(Silenzio PRIVATE
    user32
    kernel32
    gdi32
    d3d11
    dxgi
    d3dcompiler
    dwmapi
)

# Создать Resources рядом с .exe и скопировать шрифт.
add_custom_command(TARGET Silenzio POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E make_directory
            "$<TARGET_FILE_DIR:Silenzio>/Resources"

    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${ROOT}/CS2/Resources/Roboto-Regular.ttf"
            "$<TARGET_FILE_DIR:Silenzio>/Resources/Roboto-Regular.ttf"

    VERBATIM
)

# Найти OBJ в папках, предложенных ранее.
# В выходной папке он будет называться cs2_standard.obj —
# это имя ожидает загрузчик в Gui.cpp.
set(CHARACTER_OBJ_SOURCE "")

if(EXISTS "${ROOT}/CS2/Resources/Models/T_model.obj")
    set(CHARACTER_OBJ_SOURCE
        "${ROOT}/CS2/Resources/Models/T_model.obj")
elseif(EXISTS "${ROOT}/CS2/Resources/Models/cs2_standard.obj")
    set(CHARACTER_OBJ_SOURCE
        "${ROOT}/CS2/Resources/Models/cs2_standard.obj")
elseif(EXISTS "${ROOT}/CS2/Resources/cs2_standard.obj")
    set(CHARACTER_OBJ_SOURCE
        "${ROOT}/CS2/Resources/cs2_standard.obj")
endif()

if(CHARACTER_OBJ_SOURCE)
    add_custom_command(TARGET Silenzio POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E make_directory
                "$<TARGET_FILE_DIR:Silenzio>/Resources"

        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "${CHARACTER_OBJ_SOURCE}"
                "$<TARGET_FILE_DIR:Silenzio>/Resources/cs2_standard.obj"

        VERBATIM
    )
    message(STATUS "Character OBJ: ${CHARACTER_OBJ_SOURCE}")
else()
    message(WARNING
        "Character OBJ not found. Put it in "
        "CS2/Resources/Models/T_model.obj or "
        "CS2/Resources/cs2_standard.obj")
endif()

# grenades.json is NOT shipped with this repo. When it exists it is copied next to the exe.
if(EXISTS "${ROOT}/CS2/Resources/grenades.json")
    add_custom_command(TARGET Silenzio POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E make_directory
                "$<TARGET_FILE_DIR:Silenzio>/Resources"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "${ROOT}/CS2/Resources/grenades.json"
                "$<TARGET_FILE_DIR:Silenzio>/Resources/grenades.json"
        VERBATIM
    )
else()
    message(STATUS "grenades.json not found in CS2/Resources - the grenade helper stays empty until it exists")
endif()

# Pure-math tests (no game, no Windows API):  cmake -DSILENZIO_BUILD_TESTS=ON ..
option(SILENZIO_BUILD_TESTS "Build the AimMath / grenade JSON tests" OFF)
if(SILENZIO_BUILD_TESTS)
    add_executable(aimmath_test "${ROOT}/CS2/Tests/aimmath_test.cpp")
    target_include_directories(aimmath_test PRIVATE "${ROOT}/CS2/Include/Silenzio")
    add_executable(grenade_json_test "${ROOT}/CS2/Tests/grenade_json_test.cpp")
    target_include_directories(grenade_json_test PRIVATE "${ROOT}/CS2/Include/Silenzio/Misc")
endif()
