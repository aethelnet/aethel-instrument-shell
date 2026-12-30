cmake_minimum_required(VERSION 3.20)
project(aethel_formel VERSION 1.0.0 LANGUAGES C CXX)
if (APPLE)
    enable_language(OBJCXX)
endif()

# ============================================================================
# X01 · Aethel FORMEL (Synth) + Aethel FORMEL FX (Audio Effect)
# Both share 100% identical C++20 compiler, VM, ADAA, 8x OS & CAD UI engine!
# ============================================================================

# --- 1. Aethel FORMEL (8-Voice Polyphonic Math Synth) ---
set(FORMEL_NAME "Aethel FORMEL")
set(FORMEL_LV2_DIR "${CMAKE_BINARY_DIR}/plugins/assets/aethel_formel.lv2")

set(AETHEL_FM_SOURCES aethel_formel.cpp)
if (APPLE)
    list(APPEND AETHEL_FM_SOURCES ../aethel_cad_ui/aethel_gui_cocoa.mm)
    set_source_files_properties(../aethel_cad_ui/aethel_gui_cocoa.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
endif()

add_library(aethel_formel-impl STATIC ${AETHEL_FM_SOURCES})
if (APPLE)
    target_compile_definitions(aethel_formel-impl PRIVATE AETHEL_COCOA_VIEW_CLASS=AethelCadViewFormel)
endif()
target_include_directories(aethel_formel-impl PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/../../include
    ${CMAKE_CURRENT_SOURCE_DIR}/../..
    ${CLAP_INCLUDE_DIR}
)
set_target_properties(aethel_formel-impl PROPERTIES POSITION_INDEPENDENT_CODE ON)
if (APPLE)
    target_link_libraries(aethel_formel-impl PUBLIC "-framework Cocoa" "-framework CoreGraphics" "-framework Foundation")
elseif (WIN32)
    target_link_libraries(aethel_formel-impl PUBLIC user32 gdi32)
else()
    target_link_libraries(aethel_formel-impl PUBLIC ${CMAKE_DL_LIBS})
endif()

add_library(aethel_formel_lv2 MODULE aethel_formel_lv2.cpp)
target_include_directories(aethel_formel_lv2 PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../../include
    ${CMAKE_CURRENT_SOURCE_DIR}/../..
)
set_target_properties(aethel_formel_lv2 PROPERTIES
    PREFIX "" OUTPUT_NAME "aethel_formel"
    C_VISIBILITY_PRESET hidden CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON
    LIBRARY_OUTPUT_DIRECTORY "${FORMEL_LV2_DIR}" RUNTIME_OUTPUT_DIRECTORY "${FORMEL_LV2_DIR}"
    LIBRARY_OUTPUT_DIRECTORY_RELEASE "${FORMEL_LV2_DIR}" RUNTIME_OUTPUT_DIRECTORY_RELEASE "${FORMEL_LV2_DIR}"
)
if (WIN32)
    set(AETHEL_LV2_BINARY_NAME "aethel_formel.dll")
elseif (APPLE)
    set(AETHEL_LV2_BINARY_NAME "aethel_formel.dylib")
else()
    set(AETHEL_LV2_BINARY_NAME "aethel_formel.so")
endif()
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/lv2/manifest.ttl.in" "${CMAKE_CURRENT_BINARY_DIR}/manifest.ttl" @ONLY)
add_custom_command(
    OUTPUT "${FORMEL_LV2_DIR}/manifest.ttl" "${FORMEL_LV2_DIR}/aethel_formel.ttl"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${FORMEL_LV2_DIR}"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_BINARY_DIR}/manifest.ttl" "${FORMEL_LV2_DIR}/manifest.ttl"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/lv2/aethel_formel.ttl" "${FORMEL_LV2_DIR}/aethel_formel.ttl"
    DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/manifest.ttl" "${CMAKE_CURRENT_SOURCE_DIR}/lv2/aethel_formel.ttl"
)
add_custom_target(aethel_formel_lv2_metadata DEPENDS "${FORMEL_LV2_DIR}/manifest.ttl" "${FORMEL_LV2_DIR}/aethel_formel.ttl")
add_dependencies(aethel_formel_lv2 aethel_formel_lv2_metadata)

# --- 2. Aethel FORMEL FX (Stereo Math DSP Effect + MIDI Sidechain) ---
set(FORMEL_FX_NAME "Aethel FORMEL FX")
set(FORMEL_FX_LV2_DIR "${CMAKE_BINARY_DIR}/plugins/assets/aethel_formel_fx.lv2")

set(AETHEL_FMFX_SOURCES aethel_formel_fx.cpp)
if (APPLE)
    list(APPEND AETHEL_FMFX_SOURCES ../aethel_cad_ui/aethel_gui_cocoa.mm)
    set_source_files_properties(../aethel_cad_ui/aethel_gui_cocoa.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
endif()

add_library(aethel_formel_fx-impl STATIC ${AETHEL_FMFX_SOURCES})
if (APPLE)
    target_compile_definitions(aethel_formel_fx-impl PRIVATE AETHEL_COCOA_VIEW_CLASS=AethelCadViewFormelFx)
endif()
target_include_directories(aethel_formel_fx-impl PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/../../include
    ${CMAKE_CURRENT_SOURCE_DIR}/../..
    ${CLAP_INCLUDE_DIR}
)
set_target_properties(aethel_formel_fx-impl PROPERTIES POSITION_INDEPENDENT_CODE ON)
if (APPLE)
    target_link_libraries(aethel_formel_fx-impl PUBLIC "-framework Cocoa" "-framework CoreGraphics" "-framework Foundation")
elseif (WIN32)
    target_link_libraries(aethel_formel_fx-impl PUBLIC user32 gdi32)
else()
    target_link_libraries(aethel_formel_fx-impl PUBLIC ${CMAKE_DL_LIBS})
endif()

add_library(aethel_formel_fx_lv2 MODULE aethel_formel_fx_lv2.cpp)
target_include_directories(aethel_formel_fx_lv2 PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../../include
    ${CMAKE_CURRENT_SOURCE_DIR}/../..
)
set_target_properties(aethel_formel_fx_lv2 PROPERTIES
    PREFIX "" OUTPUT_NAME "aethel_formel_fx"
    C_VISIBILITY_PRESET hidden CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON
    LIBRARY_OUTPUT_DIRECTORY "${FORMEL_FX_LV2_DIR}" RUNTIME_OUTPUT_DIRECTORY "${FORMEL_FX_LV2_DIR}"
    LIBRARY_OUTPUT_DIRECTORY_RELEASE "${FORMEL_FX_LV2_DIR}" RUNTIME_OUTPUT_DIRECTORY_RELEASE "${FORMEL_FX_LV2_DIR}"
)
if (WIN32)
    set(AETHEL_LV2_FX_BINARY_NAME "aethel_formel_fx.dll")
elseif (APPLE)
    set(AETHEL_LV2_FX_BINARY_NAME "aethel_formel_fx.dylib")
else()
    set(AETHEL_LV2_FX_BINARY_NAME "aethel_formel_fx.so")
endif()
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/lv2_fx/manifest.ttl.in" "${CMAKE_CURRENT_BINARY_DIR}/manifest_fx.ttl" @ONLY)
add_custom_command(
    OUTPUT "${FORMEL_FX_LV2_DIR}/manifest.ttl" "${FORMEL_FX_LV2_DIR}/aethel_formel_fx.ttl"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${FORMEL_FX_LV2_DIR}"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_BINARY_DIR}/manifest_fx.ttl" "${FORMEL_FX_LV2_DIR}/manifest.ttl"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/lv2_fx/aethel_formel_fx.ttl" "${FORMEL_FX_LV2_DIR}/aethel_formel_fx.ttl"
    DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/manifest_fx.ttl" "${CMAKE_CURRENT_SOURCE_DIR}/lv2_fx/aethel_formel_fx.ttl"
)
add_custom_target(aethel_formel_fx_lv2_metadata DEPENDS "${FORMEL_FX_LV2_DIR}/manifest.ttl" "${FORMEL_FX_LV2_DIR}/aethel_formel_fx.ttl")
add_dependencies(aethel_formel_fx_lv2 aethel_formel_fx_lv2_metadata)

# --- CLAP / VST3 / AUv2 Wrapping ---
if (AETHEL_HAS_CLAP_WRAPPER)
    foreach(IMPL_T aethel_formel-impl aethel_formel_fx-impl)
        target_include_directories(${IMPL_T} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/../../third_party/clap-wrapper/include)
        target_compile_definitions(${IMPL_T} PUBLIC AETHEL_HAS_CLAP_WRAPPER=1)
        target_link_libraries(${IMPL_T} PUBLIC clap clap-wrapper-extensions)
    endforeach()

    set(AETHEL_FM_FORMATS CLAP VST3)
    if (APPLE AND AETHEL_HAS_AUV2)
        list(APPEND AETHEL_FM_FORMATS AUV2)
    endif()

    make_clapfirst_plugins(
        TARGET_NAME aethel_formel
        IMPL_TARGET aethel_formel-impl
        OUTPUT_NAME "${FORMEL_NAME}"
        ENTRY_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/aethel_formel_entry.cpp"
        BUNDLE_IDENTIFIER "org.aethel.audio.formel"
        BUNDLE_VERSION ${PROJECT_VERSION}
        AUV2_MANUFACTURER_NAME "Aethel Audio"
        AUV2_MANUFACTURER_CODE "Aeth"
        AUV2_SUBTYPE_CODE "Frml"
        AUV2_INSTRUMENT_TYPE "aumu"
        COPY_AFTER_BUILD FALSE
        PLUGIN_FORMATS ${AETHEL_FM_FORMATS}
        ASSET_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins/assets"
    )

    make_clapfirst_plugins(
        TARGET_NAME aethel_formel_fx
        IMPL_TARGET aethel_formel_fx-impl
        OUTPUT_NAME "${FORMEL_FX_NAME}"
        ENTRY_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/aethel_formel_fx_entry.cpp"
        BUNDLE_IDENTIFIER "org.aethel.audio.formel.fx"
        BUNDLE_VERSION ${PROJECT_VERSION}
        AUV2_MANUFACTURER_NAME "Aethel Audio"
        AUV2_MANUFACTURER_CODE "Aeth"
        AUV2_SUBTYPE_CODE "Fmlx"
        AUV2_INSTRUMENT_TYPE "aufx"
        COPY_AFTER_BUILD FALSE
        PLUGIN_FORMATS ${AETHEL_FM_FORMATS}
        ASSET_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins/assets"
    )
else()
    add_library(aethel_formel_clap MODULE aethel_formel_entry.cpp)
    target_link_libraries(aethel_formel_clap PRIVATE aethel_formel-impl)
    target_include_directories(aethel_formel_clap PRIVATE ${CLAP_INCLUDE_DIR})
    set_target_properties(aethel_formel_clap PROPERTIES
        OUTPUT_NAME "${FORMEL_NAME}" LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins/assets"
        PREFIX "" SUFFIX ".clap"
    )

    add_library(aethel_formel_fx_clap MODULE aethel_formel_fx_entry.cpp)
    target_link_libraries(aethel_formel_fx_clap PRIVATE aethel_formel_fx-impl)
    target_include_directories(aethel_formel_fx_clap PRIVATE ${CLAP_INCLUDE_DIR})
    set_target_properties(aethel_formel_fx_clap PROPERTIES
        OUTPUT_NAME "${FORMEL_FX_NAME}" LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins/assets"
        PREFIX "" SUFFIX ".clap"
    )
endif()
