get_filename_component(KEEL_NATIVE_DISPATCH_ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
add_executable(keel_native_dispatch_test
    "${KEEL_NATIVE_DISPATCH_ROOT}/src/bench/native_dispatch_test.cpp"
    "${KEEL_NATIVE_DISPATCH_ROOT}/src/app/extensions/native/dispatch_adapter.cpp")
target_compile_features(keel_native_dispatch_test PRIVATE cxx_std_20)
target_compile_definitions(keel_native_dispatch_test PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(keel_native_dispatch_test PRIVATE user32)
if(MSVC)
    target_compile_options(keel_native_dispatch_test PRIVATE /W4 /permissive- /utf-8)
endif()
