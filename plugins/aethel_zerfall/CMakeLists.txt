cmake_minimum_required(VERSION 3.20)
project(aethel_zerfall VERSION 1.0.0 LANGUAGES C CXX)
if (APPLE)
    enable_language(OBJCXX)
endif()

set(PRODUCT_NAME "Aethel ZERFALL")
set(LV2_BUNDLE_DIR "${CMAKE_BINARY_DIR}/plugins/assets/aethel_zerfall.lv2")

set(AETHEL_ZF_IMPL_SOURCES aethel_zerfall.cpp)
if (APPLE)
    list(APPEND AETHEL_ZF_IMPL_SOURCES ../aethel_cad_ui/aethel_gui_cocoa.mm)
    set_source_files_properties(../aethel_cad_ui/aethel_gui_cocoa.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
endif()

add_library(aethel_zerfall-impl STATIC ${AETHEL_ZF_IMPL_SOURCES})
if (APPLE)
    target_compile_definitions(aethel_zerfall-impl PRIVATE AETHEL_COCOA_VIEW_CLASS=AethelCadViewZerfall)
endif()
target_include_directories(aethel_zerfall-impl PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/../../include
    ${CMAKE_CURRENT_SOURCE_DIR}/../..
    ${CLAP_INCLUDE_DIR}
)
set_target_properties(aethel_zerfall-impl PROPERTIES POSITION_INDEPENDENT_CODE ON)
if (APPLE)
    target_link_libraries(aethel_zerfall-impl PUBLIC "-framework Cocoa" "-framework CoreGraphics" "-framework Foundation")
elseif (WIN32)
    target_link_libraries(aethel_zerfall-impl PUBLIC user32 gdi32)
else()
    target_link_libraries(aethel_zerfall-impl PUBLIC ${CMAKE_DL_LIBS})
endif()

add_library(aethel_zerfall_lv2 MODULE aethel_zerfall_lv2.cpp)
target_include_directories(aethel_zerfall_lv2 PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../../include
    ${CMAKE_CURRENT_SOURCE_DIR}/../..
)
set_target_properties(aethel_zerfall_lv2 PROPERTIES
    PREFIX ""
    OUTPUT_NAME "aethel_zerfall"
    C_VISIBILITY_PRESET hidden
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
    LIBRARY_OUTPUT_DIRECTORY "${LV2_BUNDLE_DIR}"
    RUNTIME_OUTPUT_DIRECTORY "${LV2_BUNDLE_DIR}"
    LIBRARY_OUTPUT_DIRECTORY_RELEASE "${LV2_BUNDLE_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${LV2_BUNDLE_DIR}"
)

if (WIN32)
    set(AETHEL_LV2_BINARY_NAME "aethel_zerfall.dll")
elseif (APPLE)
    set(AETHEL_LV2_BINARY_NAME "aethel_zerfall.dylib")
else()
    set(AETHEL_LV2_BINARY_NAME "aethel_zerfall.so")
endif()
configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/lv2/manifest.ttl.in"
    "${CMAKE_CURRENT_BINARY_DIR}/manifest.ttl"
    @ONLY
)
add_custom_command(
    OUTPUT "${LV2_BUNDLE_DIR}/manifest.ttl" "${LV2_BUNDLE_DIR}/aethel_zerfall.ttl"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${LV2_BUNDLE_DIR}"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_BINARY_DIR}/manifest.ttl" "${LV2_BUNDLE_DIR}/manifest.ttl"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/lv2/aethel_zerfall.ttl" "${LV2_BUNDLE_DIR}/aethel_zerfall.ttl"
    DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/manifest.ttl" "${CMAKE_CURRENT_SOURCE_DIR}/lv2/aethel_zerfall.ttl"
    COMMENT "Bundling Aethel ZERFALL LV2 metadata"
)
add_custom_target(aethel_zerfall_lv2_metadata DEPENDS "${LV2_BUNDLE_DIR}/manifest.ttl" "${LV2_BUNDLE_DIR}/aethel_zerfall.ttl")
add_dependencies(aethel_zerfall_lv2 aethel_zerfall_lv2_metadata)

if (AETHEL_HAS_CLAP_WRAPPER)
    target_include_directories(aethel_zerfall-impl PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/../../third_party/clap-wrapper/include
    )
    target_compile_definitions(aethel_zerfall-impl PUBLIC AETHEL_HAS_CLAP_WRAPPER=1)
    target_link_libraries(aethel_zerfall-impl PUBLIC clap clap-wrapper-extensions)

    set(AETHEL_ZF_FORMATS CLAP VST3)
    if (APPLE AND AETHEL_HAS_AUV2)
        list(APPEND AETHEL_ZF_FORMATS AUV2)
    endif()

    make_clapfirst_plugins(
        TARGET_NAME aethel_zerfall
        IMPL_TARGET aethel_zerfall-impl
        OUTPUT_NAME "${PRODUCT_NAME}"
        ENTRY_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/aethel_zerfall_entry.cpp"
        BUNDLE_IDENTIFIER "org.aethel.audio.zerfall"
        BUNDLE_VERSION ${PROJECT_VERSION}
        AUV2_MANUFACTURER_NAME "Aethel Audio"
        AUV2_MANUFACTURER_CODE "Aeth"
        AUV2_SUBTYPE_CODE "Zrfl"
        AUV2_INSTRUMENT_TYPE "aufx"
        COPY_AFTER_BUILD FALSE
        PLUGIN_FORMATS ${AETHEL_ZF_FORMATS}
        ASSET_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins/assets"
    )

    add_custom_target(install_aethel_zerfall
        COMMAND ${CMAKE_COMMAND} -E make_directory "$ENV{HOME}/.vst3"
        COMMAND ${CMAKE_COMMAND} -E make_directory "$ENV{HOME}/.clap"
        COMMAND ${CMAKE_COMMAND} -E make_directory "$ENV{HOME}/.lv2"
        COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_BINARY_DIR}/plugins/assets/${PRODUCT_NAME}.vst3" "$ENV{HOME}/.vst3/${PRODUCT_NAME}.vst3"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_BINARY_DIR}/plugins/assets/${PRODUCT_NAME}.clap" "$ENV{HOME}/.clap/${PRODUCT_NAME}.clap"
        COMMAND ${CMAKE_COMMAND} -E copy_directory "${LV2_BUNDLE_DIR}" "$ENV{HOME}/.lv2/aethel_zerfall.lv2"
        DEPENDS aethel_zerfall_all aethel_zerfall_lv2
        COMMENT "Installing Aethel ZERFALL (CLAP, VST3, LV2)"
    )
else()
    add_library(aethel_zerfall_clap MODULE aethel_zerfall_entry.cpp)
    target_link_libraries(aethel_zerfall_clap PRIVATE aethel_zerfall-impl)
    target_include_directories(aethel_zerfall_clap PRIVATE ${CLAP_INCLUDE_DIR})
    set_target_properties(aethel_zerfall_clap PROPERTIES
        OUTPUT_NAME "${PRODUCT_NAME}"
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins/assets"
        PREFIX "" SUFFIX ".clap"
    )
endif()
