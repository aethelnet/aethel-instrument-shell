cmake_minimum_required(VERSION 3.20)
project(aethel_liquid_ode VERSION 1.0.0 LANGUAGES C CXX)
if (APPLE)
    enable_language(OBJCXX)
endif()

set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(PRODUCT_NAME "Aethel Liquid ODE")
set(LV2_BUNDLE_DIR "${CMAKE_BINARY_DIR}/plugins/assets/aethel_liquid_ode.lv2")

# Step 1: Implementation Static Library (CLAP / VST3 / AUv2 + Anti-Skeuomorphic CAD UI)
set(AETHEL_ODE_IMPL_SOURCES aethel_liquid_ode.cpp)
if (APPLE)
    list(APPEND AETHEL_ODE_IMPL_SOURCES ../aethel_cad_ui/aethel_gui_cocoa.mm)
    set_source_files_properties(../aethel_cad_ui/aethel_gui_cocoa.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
endif()
add_library(aethel_liquid_ode-impl STATIC ${AETHEL_ODE_IMPL_SOURCES})
if (APPLE)
    target_compile_definitions(aethel_liquid_ode-impl PRIVATE AETHEL_COCOA_VIEW_CLASS=AethelCadViewLiquidOde)
endif()

target_include_directories(aethel_liquid_ode-impl PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/../../include
    ${CMAKE_CURRENT_SOURCE_DIR}/../..
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CLAP_INCLUDE_DIR}
)
set_target_properties(aethel_liquid_ode-impl PROPERTIES POSITION_INDEPENDENT_CODE ON)
if (APPLE)
    target_link_libraries(aethel_liquid_ode-impl PUBLIC "-framework Cocoa" "-framework CoreGraphics" "-framework Foundation")
elseif (WIN32)
    target_link_libraries(aethel_liquid_ode-impl PUBLIC user32 gdi32)
else()
    target_link_libraries(aethel_liquid_ode-impl PUBLIC ${CMAKE_DL_LIBS})
endif()

# Step 2: Native LV2 Bundle (zero external LV2 SDK dependency, shared DSP core)
add_library(aethel_liquid_ode_lv2 MODULE aethel_liquid_ode_lv2.cpp)
target_include_directories(aethel_liquid_ode_lv2 PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../../include
    ${CMAKE_CURRENT_SOURCE_DIR}
)
set_target_properties(aethel_liquid_ode_lv2 PROPERTIES
    PREFIX ""
    OUTPUT_NAME "aethel_liquid_ode"
    C_VISIBILITY_PRESET hidden
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
    LIBRARY_OUTPUT_DIRECTORY "${LV2_BUNDLE_DIR}"
    RUNTIME_OUTPUT_DIRECTORY "${LV2_BUNDLE_DIR}"
    LIBRARY_OUTPUT_DIRECTORY_RELEASE "${LV2_BUNDLE_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${LV2_BUNDLE_DIR}"
)
if (WIN32)
    set(AETHEL_LV2_BINARY_NAME "aethel_liquid_ode.dll")
elseif (APPLE)
    set(AETHEL_LV2_BINARY_NAME "aethel_liquid_ode.dylib")
else()
    set(AETHEL_LV2_BINARY_NAME "aethel_liquid_ode.so")
endif()
configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/lv2/manifest.ttl.in"
    "${CMAKE_CURRENT_BINARY_DIR}/manifest.ttl"
    @ONLY
)
add_custom_command(
    OUTPUT
        "${LV2_BUNDLE_DIR}/manifest.ttl"
        "${LV2_BUNDLE_DIR}/aethel_liquid_ode.ttl"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${LV2_BUNDLE_DIR}"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_BINARY_DIR}/manifest.ttl"
        "${LV2_BUNDLE_DIR}/manifest.ttl"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/lv2/aethel_liquid_ode.ttl"
        "${LV2_BUNDLE_DIR}/aethel_liquid_ode.ttl"
    DEPENDS
        "${CMAKE_CURRENT_BINARY_DIR}/manifest.ttl"
        "${CMAKE_CURRENT_SOURCE_DIR}/lv2/aethel_liquid_ode.ttl"
    COMMENT "Bundling Aethel Liquid ODE LV2 metadata"
)
add_custom_target(aethel_liquid_ode_lv2_metadata
    DEPENDS
        "${LV2_BUNDLE_DIR}/manifest.ttl"
        "${LV2_BUNDLE_DIR}/aethel_liquid_ode.ttl"
)
add_dependencies(aethel_liquid_ode_lv2 aethel_liquid_ode_lv2_metadata)

if (AETHEL_HAS_CLAP_WRAPPER)
    target_include_directories(aethel_liquid_ode-impl PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/../../third_party/clap-wrapper/include
    )
    target_compile_definitions(aethel_liquid_ode-impl PUBLIC AETHEL_HAS_CLAP_WRAPPER=1)
    target_link_libraries(aethel_liquid_ode-impl PUBLIC clap clap-wrapper-extensions)

    # Assemble CLAP + VST3 (+ AUv2 .component on macOS when AudioUnitSDK is present)
    set(AETHEL_PLUGIN_FORMATS CLAP VST3)
    if (APPLE AND AETHEL_HAS_AUV2)
        list(APPEND AETHEL_PLUGIN_FORMATS AUV2)
    endif()

    make_clapfirst_plugins(
        TARGET_NAME aethel_liquid_ode
        IMPL_TARGET aethel_liquid_ode-impl
        OUTPUT_NAME "${PRODUCT_NAME}"
        ENTRY_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/aethel_liquid_ode_entry.cpp"
        BUNDLE_IDENTIFIER "org.aethel.audio.liquid-ode"
        BUNDLE_VERSION ${PROJECT_VERSION}
        AUV2_MANUFACTURER_NAME "Aethel Audio"
        AUV2_MANUFACTURER_CODE "Aeth"
        AUV2_SUBTYPE_CODE "LqOd"
        AUV2_INSTRUMENT_TYPE "aufx"
        COPY_AFTER_BUILD FALSE
        PLUGIN_FORMATS ${AETHEL_PLUGIN_FORMATS}
        ASSET_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins/assets"
    )

    add_custom_target(install_aethel_plugins
        COMMAND ${CMAKE_COMMAND} -E make_directory "$ENV{HOME}/.vst3"
        COMMAND ${CMAKE_COMMAND} -E make_directory "$ENV{HOME}/.vst/vst3"
        COMMAND ${CMAKE_COMMAND} -E make_directory "$ENV{HOME}/.clap"
        COMMAND ${CMAKE_COMMAND} -E make_directory "$ENV{HOME}/.lv2"
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_BINARY_DIR}/plugins/assets/${PRODUCT_NAME}.vst3"
            "$ENV{HOME}/.vst3/${PRODUCT_NAME}.vst3"
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_BINARY_DIR}/plugins/assets/${PRODUCT_NAME}.vst3"
            "$ENV{HOME}/.vst/vst3/${PRODUCT_NAME}.vst3"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_BINARY_DIR}/plugins/assets/${PRODUCT_NAME}.clap"
            "$ENV{HOME}/.clap/${PRODUCT_NAME}.clap"
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${LV2_BUNDLE_DIR}"
            "$ENV{HOME}/.lv2/aethel_liquid_ode.lv2"
        DEPENDS aethel_liquid_ode_all aethel_liquid_ode_lv2
        COMMENT "Installing Aethel Liquid ODE (CLAP, VST3, LV2)"
    )
else()
    # Pure native CLAP module (zero external VST3/clap-wrapper dependency)
    add_library(aethel_liquid_ode_clap MODULE
        aethel_liquid_ode_entry.cpp
    )
    target_link_libraries(aethel_liquid_ode_clap PRIVATE aethel_liquid_ode-impl)
    target_include_directories(aethel_liquid_ode_clap PRIVATE ${CLAP_INCLUDE_DIR})

    set_target_properties(aethel_liquid_ode_clap PROPERTIES
        OUTPUT_NAME "${PRODUCT_NAME}"
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins/assets"
    )
    if (APPLE)
        set_target_properties(aethel_liquid_ode_clap PROPERTIES
            BUNDLE TRUE
            BUNDLE_EXTENSION "clap"
            MACOSX_BUNDLE_INFO_STRING "${PRODUCT_NAME}"
            MACOSX_BUNDLE_GUI_IDENTIFIER "org.aethel.audio.liquid-ode"
            MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
            MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
        )
    else()
        set_target_properties(aethel_liquid_ode_clap PROPERTIES
            PREFIX ""
            SUFFIX ".clap"
        )
    endif()

    add_custom_target(install_aethel_plugins
        COMMAND ${CMAKE_COMMAND} -E make_directory "$ENV{HOME}/.clap"
        COMMAND ${CMAKE_COMMAND} -E make_directory "$ENV{HOME}/.lv2"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_BINARY_DIR}/plugins/assets/${PRODUCT_NAME}.clap"
            "$ENV{HOME}/.clap/${PRODUCT_NAME}.clap"
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${LV2_BUNDLE_DIR}"
            "$ENV{HOME}/.lv2/aethel_liquid_ode.lv2"
        DEPENDS aethel_liquid_ode_clap aethel_liquid_ode_lv2
        COMMENT "Installing Aethel Liquid ODE (CLAP, LV2)"
    )
endif()
