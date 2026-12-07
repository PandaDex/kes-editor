cmake_minimum_required(VERSION 3.16)
project(Forge VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets OpenGL OpenGLWidgets)

# The editor links the engine itself (renderer, asset loaders), so it is built from the engine's
# root CMakeLists (KES_BUILD_EDITOR), never on its own.
if(NOT TARGET engine)
    message(FATAL_ERROR "The KES Editor is built by the engine build: configure the repository root with KES_BUILD_EDITOR=ON")
endif()
set(KES_ENGINE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../engine")
get_filename_component(KES_ROOT_DIR "${KES_ENGINE_DIR}/.." ABSOLUTE)

add_library(forge_engine INTERFACE)
target_link_libraries(forge_engine INTERFACE engine)
target_compile_definitions(forge_engine INTERFACE _CRT_SECURE_NO_WARNINGS NOMINMAX)

# Asset importers (models, textures, HDR environments, sounds), run in-process by Assets > Import.
file(GLOB FORGE_IMPORTER_SOURCES CONFIGURE_DEPENDS importer/*.cpp importer/*.h)
add_library(forge_importer STATIC ${FORGE_IMPORTER_SOURCES})
target_include_directories(forge_importer PUBLIC importer)
target_include_directories(forge_importer PRIVATE "${KES_ROOT_DIR}/external/cgltf")
target_include_directories(forge_importer SYSTEM PRIVATE "${KES_ROOT_DIR}/external/stb" "${KES_ROOT_DIR}/external/dr_libs")
target_link_libraries(forge_importer PUBLIC forge_engine)

# Everything but main(): the editor shell, the framework (src/framework) and the editor
# modules (src/modules). Tests link it too.
file(GLOB_RECURSE FORGE_SOURCES CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM FORGE_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp")
add_library(forge_core STATIC ${FORGE_SOURCES})
target_include_directories(forge_core PUBLIC src)
target_link_libraries(forge_core PUBLIC forge_engine forge_importer Qt6::Core Qt6::Gui Qt6::Widgets Qt6::OpenGL Qt6::OpenGLWidgets RmlUi::Core)
target_compile_definitions(forge_core PUBLIC FORGE_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
    KES_ENGINE_ASSETS_DIR="${KES_ENGINE_DIR}/assets" FORGE_VERSION="${PROJECT_VERSION}")

if(WIN32)
    add_executable(forge WIN32 src/main.cpp ./resource/app.rc)
else()
    add_executable(forge src/main.cpp)
endif()
target_link_libraries(forge PRIVATE forge_core)
bundle_runtime_libs(forge)
# The 3D views render with the engine; its shaders sit next to kes-editor.exe.
kes_deploy_shaders(forge engine_shaders content/engine/shaders)
# Shader sources too: the Shader Graph preview compiles against kes_common.slang at runtime
file(GLOB _forge_engine_slang CONFIGURE_DEPENDS "${KES_ENGINE_DIR}/shaders/*.slang")
add_custom_command(TARGET forge POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${_forge_engine_slang} "$<TARGET_FILE_DIR:forge>/content/engine/shaders"
    VERBATIM)
if(WIN32)
    # Qt plugins (platforms, styles, image formats) next to kes-editor.exe
    find_program(FORGE_WINDEPLOYQT windeployqt6 windeployqt HINTS "${Qt6_DIR}/../../../bin" NO_DEFAULT_PATH)
    if(FORGE_WINDEPLOYQT)
        add_custom_command(TARGET forge POST_BUILD
            COMMAND "${FORGE_WINDEPLOYQT}" --no-compiler-runtime --no-translations "$<TARGET_FILE:forge>"
            VERBATIM)
    else()
        message(WARNING "windeployqt not found next to Qt; Qt DLLs will not be deployed next to kes-editor")
    endif()
endif()
set_target_properties(forge PROPERTIES OUTPUT_NAME "kes-editor")

qt_add_resources(forge "forge_brand"
    PREFIX "/brand"
    BASE resource/brand
    FILES resource/brand/icon-light.png resource/brand/logo-light.png resource/brand/splash.png
)


if(MSVC)
    foreach(target forge_importer forge_core forge)
        target_compile_options(${target} PRIVATE /utf-8)
    endforeach()
endif()

# Tracked per file so editing a .dec updates the exe folder without relinking forge.
# The folder is spelled out because $<TARGET_FILE_DIR:forge> would make this depend on forge.
get_property(forge_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(forge_multi_config)
    set(forge_exe_dir "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>")
else()
    set(forge_exe_dir "${CMAKE_CURRENT_BINARY_DIR}")
endif()
file(GLOB forge_entity_files CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/entities/*.dec")
set(forge_entity_outputs)
foreach(src IN LISTS forge_entity_files)
    get_filename_component(name "${src}" NAME)
    set(dst "${forge_exe_dir}/entities/${name}")
    add_custom_command(OUTPUT "${dst}"
        COMMAND ${CMAKE_COMMAND} -E copy "${src}" "${dst}"
        DEPENDS "${src}"
        VERBATIM)
    list(APPEND forge_entity_outputs "${dst}")
endforeach()
add_custom_target(forge_entities DEPENDS ${forge_entity_outputs})
add_dependencies(forge forge_entities)
# Engine UI assets (/engine/ui/...) for the .rml preview when Forge runs away from the source tree
add_custom_command(TARGET forge POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_directory ${KES_ENGINE_DIR}/assets/engine/ui $<TARGET_FILE_DIR:forge>/engine-assets/engine/ui)

include(CTest)
if(BUILD_TESTING)
    foreach(test shadergraph_test modeleditor_test animstatemachine_test localization_test project_test particles_test rmlpreview_test particleview_test assetbrowser_test layout_test assetdrop_test texture_test physmat_test importer_test enginescene_test)
        add_executable(forge_${test} tests/${test}.cpp)
        target_link_libraries(forge_${test} PRIVATE forge_core)
        bundle_runtime_libs(forge_${test})
        target_compile_definitions(forge_${test} PRIVATE KES_GAME_CONTENT="${CMAKE_CURRENT_SOURCE_DIR}/../../game/content")
        if(MSVC)
            target_compile_options(forge_${test} PRIVATE /utf-8)
        endif()
        add_test(NAME forge_${test} COMMAND forge_${test})
        if(WIN32)
            set_tests_properties(forge_${test} PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${Qt6_DIR}/../../../bin")
        endif()
    endforeach()
endif()
