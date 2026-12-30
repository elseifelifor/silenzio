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
    "${ROOT}/CS2/Include/Silenzio/Gui/OverlayWidgets.cpp"
    "${ROOT}/CS2/Include/Silenzio/Config/ConfigCodec.cpp"
    "${ROOT}/CS2/Include/Silenzio/Skins/SkinCatalog.cpp"
    "${ROOT}/CS2/Include/Silenzio/Skins/SkinChanger.cpp"
    "${ROOT}/CS2/Include/Silenzio/Skins/SkinOffsets.cpp"
    "${ROOT}/CS2/Include/Silenzio/Skins/SkinGameThread.cpp"
    "${ROOT}/CS2/Include/Silenzio/Skins/SkinRuntime.cpp"

    "${ROOT}/CS2/Include/Silenzio/ESP/ESP.cpp"
    "${ROOT}/CS2/Include/Silenzio/ESP/OffsetDumper.cpp"
    "${ROOT}/CS2/Include/Silenzio/ESP/GameRadar.cpp"
    "${ROOT}/CS2/Include/Silenzio/ESP/AudioRuntime.cpp"
    "${ROOT}/CS2/Include/Silenzio/ESP/KillFx.cpp"
    "${ROOT}/CS2/Include/Silenzio/ESP/WorldEsp.cpp"
    "${ROOT}/CS2/Include/Silenzio/ESP/VisualsRuntime.cpp"
    "${ROOT}/CS2/Include/Silenzio/ESP/MaterialChams.cpp"
    "${ROOT}/CS2/Include/Silenzio/ESP/ViewRuntime.cpp"

    "${ROOT}/CS2/Include/Silenzio/Studio/FeatureCatalog.cpp"
    "${ROOT}/CS2/Include/Silenzio/Studio/StudioUi.cpp"
    "${ROOT}/CS2/Include/Silenzio/Studio/StudioDispatch.cpp"
    "${ROOT}/CS2/Include/Silenzio/Studio/StudioScenesCombat.cpp"
    "${ROOT}/CS2/Include/Silenzio/Studio/StudioInspectorsCombat.cpp"
    "${ROOT}/CS2/Include/Silenzio/Studio/StudioScenesVisual.cpp"
    "${ROOT}/CS2/Include/Silenzio/Studio/StudioInspectorsVisual.cpp"
    "${ROOT}/CS2/Include/Silenzio/Studio/StudioScenesMisc.cpp"
    "${ROOT}/CS2/Include/Silenzio/Studio/StudioInspectorsMisc.cpp"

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
    SILENZIO_SOURCE_DIR="${ROOT}"
)

if(MSVC)
    target_compile_options(Silenzio PRIVATE /W4 /permissive- /EHsc /utf-8)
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
    windowscodecs
    ole32
    dcomp
)

# Copy every runtime resource next to the .exe (fonts, models, optional grenades.json).
set(SILENZIO_RESOURCES
    "Roboto-Regular.ttf"
    "Roboto-Bold.ttf"
    "fa-solid-900.ttf"
    "cs2_standard.obj"
    "t_character.obj"
    "ak47_counter_strike_2.obj"
)

set(SILENZIO_RESOURCE_ARGS)
foreach(_res IN LISTS SILENZIO_RESOURCES)
    set(_src "${ROOT}/CS2/Resources/${_res}")
    if(NOT EXISTS "${_src}" AND _res STREQUAL "cs2_standard.obj")
        set(_src "${ROOT}/CS2/Resources/Models/cs2_standard.obj")
    endif()
    if(NOT EXISTS "${_src}" AND _res STREQUAL "cs2_standard.obj")
        set(_src "${ROOT}/CS2/Resources/Models/T_model.obj")
    endif()
    if(EXISTS "${_src}")
        set(_dst_name "${_res}")
        if(_res STREQUAL "cs2_standard.obj" AND NOT _src MATCHES "cs2_standard\\.obj$")
            set(_dst_name "cs2_standard.obj")
        endif()
        list(APPEND SILENZIO_RESOURCE_ARGS
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                    "${_src}"
                    "$<TARGET_FILE_DIR:Silenzio>/Resources/${_dst_name}")
        message(STATUS "Resource: ${_src}")
    else()
        message(WARNING "Resource missing: ${_res}")
    endif()
endforeach()

if(EXISTS "${ROOT}/CS2/Resources/grenades.json")
    list(APPEND SILENZIO_RESOURCE_ARGS
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "${ROOT}/CS2/Resources/grenades.json"
                "$<TARGET_FILE_DIR:Silenzio>/Resources/grenades.json")
    message(STATUS "Resource: grenades.json")
else()
    message(STATUS "grenades.json not found in CS2/Resources - the grenade helper stays empty until it exists")
endif()

if(EXISTS "${ROOT}/CS2/Resources/weapons")
    list(APPEND SILENZIO_RESOURCE_ARGS
        COMMAND "${CMAKE_COMMAND}" -E copy_directory
                "${ROOT}/CS2/Resources/weapons"
                "$<TARGET_FILE_DIR:Silenzio>/Resources/weapons")
    message(STATUS "Resource dir: weapons")
endif()

if(EXISTS "${ROOT}/CS2/Resources/Skins")
    list(APPEND SILENZIO_RESOURCE_ARGS
        COMMAND "${CMAKE_COMMAND}" -E copy_directory
                "${ROOT}/CS2/Resources/Skins"
                "$<TARGET_FILE_DIR:Silenzio>/Resources/Skins")
    message(STATUS "Resource dir: Skins")
endif()

add_custom_command(TARGET Silenzio POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E make_directory
            "$<TARGET_FILE_DIR:Silenzio>/Resources"
    ${SILENZIO_RESOURCE_ARGS}
    VERBATIM
)

# Offline trainer for the recoil MLP:  cmake --build build --target nn_train
add_executable(nn_train "${ROOT}/CS2/Tools/nn_train.cpp")
target_include_directories(nn_train PRIVATE "${ROOT}/CS2/Include")
if(MSVC)
    target_compile_options(nn_train PRIVATE /W4 /permissive- /utf-8)
else()
    target_compile_options(nn_train PRIVATE -Wall -Wextra)
endif()

# Manual run: reads <exe dir>/nn_data/*.jsonl, rewrites NnWeightsRecoil.h only on a win.
add_custom_target(run_nn_train
    COMMAND nn_train "$<TARGET_FILE_DIR:nn_train>/nn_data" --out "${ROOT}/CS2/Include/Silenzio/Nn/NnWeightsRecoil.h"
    WORKING_DIRECTORY "${ROOT}"
    DEPENDS nn_train
    VERBATIM)

# Offline trainer for the pro-demo target ranker:  cmake --build build --target ranker_train
add_executable(ranker_train "${ROOT}/CS2/Tools/ranker_train.cpp")
target_include_directories(ranker_train PRIVATE "${ROOT}/CS2/Include")
if(MSVC)
    target_compile_options(ranker_train PRIVATE /W4 /permissive- /utf-8)
else()
    target_compile_options(ranker_train PRIVATE -Wall -Wextra)
endif()

# Manual run: reads CS2/Tools/ranker_data/*.jsonl, rewrites NnWeightsRanker.h only on a win.
set(SILENZIO_RANKER_DATA "${ROOT}/CS2/Tools/ranker_data" CACHE PATH "JSONL directory for ranker_train")
add_custom_target(run_ranker_train
    COMMAND ranker_train "${SILENZIO_RANKER_DATA}" --out "${ROOT}/CS2/Include/Silenzio/Nn/NnWeightsRanker.h"
    WORKING_DIRECTORY "${ROOT}"
    DEPENDS ranker_train
    VERBATIM)

# Pure-math tests (no game, no Windows API):  cmake -DSILENZIO_BUILD_TESTS=ON ..
option(SILENZIO_BUILD_TESTS "Build the AimMath / grenade JSON / visibility / NN tests" OFF)
if(SILENZIO_BUILD_TESTS)
    enable_testing()
    add_executable(aimmath_test "${ROOT}/CS2/Tests/aimmath_test.cpp")
    target_include_directories(aimmath_test PRIVATE "${ROOT}/CS2/Include/Silenzio")
    add_test(NAME aimmath_test COMMAND aimmath_test)
    add_executable(grenade_json_test "${ROOT}/CS2/Tests/grenade_json_test.cpp")
    target_include_directories(grenade_json_test PRIVATE "${ROOT}/CS2/Include/Silenzio/Misc")
    add_test(NAME grenade_json_test COMMAND grenade_json_test)
    add_executable(visibility_test "${ROOT}/CS2/Tests/visibility_test.cpp")
    target_include_directories(visibility_test PRIVATE "${ROOT}/CS2/Include")
    if(MSVC)
        target_compile_options(visibility_test PRIVATE /W4 /permissive- /utf-8)
    else()
        target_compile_options(visibility_test PRIVATE -Wall -Wextra)
    endif()
    add_test(NAME visibility_test COMMAND visibility_test)
    add_executable(nn_test "${ROOT}/CS2/Tests/nn_test.cpp")
    target_include_directories(nn_test PRIVATE "${ROOT}/CS2/Include")
    if(MSVC)
        target_compile_options(nn_test PRIVATE /W4 /permissive- /utf-8)
    else()
        target_compile_options(nn_test PRIVATE -Wall -Wextra)
    endif()
    add_test(NAME nn_test COMMAND nn_test)
    add_executable(recoil_punch_test "${ROOT}/CS2/Tests/recoil_punch_test.cpp")
    target_include_directories(recoil_punch_test PRIVATE "${ROOT}/CS2/Include")
    if(MSVC)
        target_compile_options(recoil_punch_test PRIVATE /W4 /permissive- /utf-8)
    else()
        target_compile_options(recoil_punch_test PRIVATE -Wall -Wextra)
    endif()
    add_test(NAME recoil_punch_test COMMAND recoil_punch_test)
    add_executable(esplayout_test "${ROOT}/CS2/Tests/esplayout_test.cpp")
    target_include_directories(esplayout_test PRIVATE "${ROOT}/CS2/Include")
    if(MSVC)
        target_compile_options(esplayout_test PRIVATE /W4 /permissive- /utf-8)
    else()
        target_compile_options(esplayout_test PRIVATE -Wall -Wextra)
    endif()
    add_test(NAME esplayout_test COMMAND esplayout_test)
    add_executable(pure_helpers_test "${ROOT}/CS2/Tests/pure_helpers_test.cpp")
    target_include_directories(pure_helpers_test PRIVATE "${ROOT}/CS2/Include")
    if(MSVC)
        target_compile_options(pure_helpers_test PRIVATE /W4 /permissive- /utf-8)
    else()
        target_compile_options(pure_helpers_test PRIVATE -Wall -Wextra)
    endif()
    add_test(NAME pure_helpers_test COMMAND pure_helpers_test)
    add_executable(keybind_test "${ROOT}/CS2/Tests/keybind_test.cpp")
    target_include_directories(keybind_test PRIVATE "${ROOT}/CS2/Include")
    if(MSVC)
        target_compile_options(keybind_test PRIVATE /W4 /permissive- /utf-8)
    else()
        target_compile_options(keybind_test PRIVATE -Wall -Wextra)
    endif()
    if(WIN32)
        target_link_libraries(keybind_test PRIVATE user32)
    endif()
    add_test(NAME keybind_test COMMAND keybind_test)
    add_executable(aim_activation_test "${ROOT}/CS2/Tests/aim_activation_test.cpp")
    target_include_directories(aim_activation_test PRIVATE "${ROOT}/CS2/Include")
    if(MSVC)
        target_compile_options(aim_activation_test PRIVATE /W4 /permissive- /utf-8)
    else()
        target_compile_options(aim_activation_test PRIVATE -Wall -Wextra)
    endif()
    add_test(NAME aim_activation_test COMMAND aim_activation_test)

    function(silenzio_add_test NAME)
        add_executable(${NAME} ${ARGN})
        target_include_directories(${NAME} PRIVATE "${ROOT}/CS2/Include")
        target_compile_definitions(${NAME} PRIVATE SILENZIO_SOURCE_DIR="${ROOT}")
        if(MSVC)
            target_compile_options(${NAME} PRIVATE /W4 /permissive- /utf-8)
        else()
            target_compile_options(${NAME} PRIVATE -Wall -Wextra)
        endif()
        if(WIN32)
            target_link_libraries(${NAME} PRIVATE user32)
        endif()
        add_test(NAME ${NAME} COMMAND ${NAME})
    endfunction()

    silenzio_add_test(weapon_profiles_test "${ROOT}/CS2/Tests/weapon_profiles_test.cpp")
    silenzio_add_test(trusted_mode_test "${ROOT}/CS2/Tests/trusted_mode_test.cpp")
    silenzio_add_test(search_index_test "${ROOT}/CS2/Tests/search_index_test.cpp")
    silenzio_add_test(bomb_timer_test "${ROOT}/CS2/Tests/bomb_timer_test.cpp")
    silenzio_add_test(hud_layout_test "${ROOT}/CS2/Tests/hud_layout_test.cpp")
    silenzio_add_test(misc_groups_test "${ROOT}/CS2/Tests/misc_groups_test.cpp")
    silenzio_add_test(policy_net_test "${ROOT}/CS2/Tests/policy_net_test.cpp")
    silenzio_add_test(config_codec_test "${ROOT}/CS2/Tests/config_codec_test.cpp"
                      "${ROOT}/CS2/Include/Silenzio/Config/ConfigCodec.cpp"
                      "${ROOT}/CS2/Include/Silenzio/Skins/SkinCatalog.cpp")
    silenzio_add_test(config_store_test "${ROOT}/CS2/Tests/config_store_test.cpp"
                      "${ROOT}/CS2/Include/Silenzio/Config/ConfigCodec.cpp"
                      "${ROOT}/CS2/Include/Silenzio/Skins/SkinCatalog.cpp")
    silenzio_add_test(preview3d_test "${ROOT}/CS2/Tests/preview3d_test.cpp"
                      "${ROOT}/CS2/Include/Silenzio/Gui/Preview3D.cpp")
    silenzio_add_test(skins_catalog_test "${ROOT}/CS2/Tests/skins_catalog_test.cpp"
                      "${ROOT}/CS2/Include/Silenzio/Skins/SkinCatalog.cpp")
    silenzio_add_test(skins_icons_test "${ROOT}/CS2/Tests/skins_icons_test.cpp"
                      "${ROOT}/CS2/Include/Silenzio/Skins/SkinCatalog.cpp")
    silenzio_add_test(skins_config_test "${ROOT}/CS2/Tests/skins_config_test.cpp"
                      "${ROOT}/CS2/Include/Silenzio/Config/ConfigCodec.cpp"
                      "${ROOT}/CS2/Include/Silenzio/Skins/SkinCatalog.cpp")
    silenzio_add_test(skins_runtime_test "${ROOT}/CS2/Tests/skins_runtime_test.cpp"
                      "${ROOT}/CS2/Include/Silenzio/Skins/SkinCatalog.cpp"
                      "${ROOT}/CS2/Include/Silenzio/Skins/SkinChanger.cpp")
    silenzio_add_test(skins_gloves_test "${ROOT}/CS2/Tests/skins_gloves_test.cpp"
                      "${ROOT}/CS2/Include/Silenzio/Skins/SkinCatalog.cpp"
                      "${ROOT}/CS2/Include/Silenzio/Skins/SkinRuntime.cpp"
                      "${ROOT}/CS2/Include/Silenzio/Skins/SkinOffsets.cpp"
                      "${ROOT}/CS2/Include/Silenzio/Skins/SkinGameThread.cpp"
                      "${ROOT}/CS2/Include/Silenzio/Memory/Memory.cpp")
    silenzio_add_test(plan2_test "${ROOT}/CS2/Tests/plan2_test.cpp")
    silenzio_add_test(grenade_trajectory_test "${ROOT}/CS2/Tests/grenade_trajectory_test.cpp")
    silenzio_add_test(studio_catalog_test "${ROOT}/CS2/Tests/studio_catalog_test.cpp"
                      "${ROOT}/CS2/Include/Silenzio/Studio/FeatureCatalog.cpp")
    if(NOT MSVC)
        set_source_files_properties("${ROOT}/CS2/Include/Silenzio/Gui/Preview3D.cpp"
            PROPERTIES COMPILE_OPTIONS "-O2")
    endif()

    # Optional external trainer tests: Python/PyTorch are NOT required to build
    # the C++ project or runtime; add the test only when the environment has them.
    find_program(SILENZIO_PYTHON NAMES python3 python)
    if(SILENZIO_PYTHON)
        execute_process(
            COMMAND "${SILENZIO_PYTHON}" -c "import torch, numpy"
            RESULT_VARIABLE SILENZIO_PY_DEPS_OK
            OUTPUT_QUIET ERROR_QUIET)
        if(SILENZIO_PY_DEPS_OK EQUAL 0)
            add_test(NAME ai_tools_test
                     COMMAND "${SILENZIO_PYTHON}" -m unittest discover -s train/tests -p "test_*.py")
            set_tests_properties(ai_tools_test PROPERTIES
                WORKING_DIRECTORY "${ROOT}/CS2/Tools")
            message(STATUS "AI trainer tests enabled (Python + PyTorch found)")
        else()
            message(STATUS "AI trainer tests skipped (Python/PyTorch not available)")
        endif()
    endif()
endif()
