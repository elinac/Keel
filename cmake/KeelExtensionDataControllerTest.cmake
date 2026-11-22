add_executable(keel_extension_data_controller_test
    src/bench/extension_data_controller_test.cpp src/ui/extension_data_controller.cpp)
target_compile_options(keel_extension_data_controller_test PRIVATE /W4 /permissive- /utf-8)
