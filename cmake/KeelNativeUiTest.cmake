# Include after KEEL_EXTENSION_PANEL_RENDER_SOURCES and keel_enable_lumatext are defined.
if(NOT DEFINED KEEL_EXTENSION_PANEL_RENDER_SOURCES)
    message(FATAL_ERROR "Native UI tests require the existing Keel panel renderer source set")
endif()
add_executable(keel_native_ui_test
    src/bench/native_sdk/ui_adapter_test.cpp
    src/app/extensions/native/ui_adapter.cpp src/app/extensions/native/ui_data_adapter.cpp
    src/app/extensions/native/ui_model.cpp
    ${KEEL_EXTENSION_PANEL_RENDER_SOURCES}
    src/app/extensions/ui_tree.cpp src/common/json_value.cpp)
target_compile_features(keel_native_ui_test PRIVATE cxx_std_20)
target_compile_definitions(keel_native_ui_test PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(keel_native_ui_test PRIVATE
    d3d11 d2d1 dwrite dxgi dcomp dwmapi shcore ole32 oleacc oleaut32 windowscodecs comctl32 keel_localization)
keel_enable_lumatext(keel_native_ui_test)
if(MSVC)
    target_compile_options(keel_native_ui_test PRIVATE /W4 /permissive- /utf-8)
endif()
