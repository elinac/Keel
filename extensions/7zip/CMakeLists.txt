cmake_minimum_required(VERSION 3.25)
project(Keel7Zip LANGUAGES CXX)
# The official Keel 7-Zip extension. Build in an x64 MSVC environment:
#   cmake -S extensions/7zip -B build-extensions/7zip -G Ninja -DKEEL_7ZIP_DIR=C:/path/with/7z.dll
#   cmake --build build-extensions/7zip
set(KEEL_SDK_INCLUDE "${CMAKE_CURRENT_LIST_DIR}/../../sdk/native/include" CACHE PATH "Public SDK headers")
set(KEEL_7ZIP_DIR "" CACHE PATH "Directory containing x64 7z.dll and License.txt (7-Zip 26.00)")
foreach(file 7z.dll License.txt)
    if(NOT EXISTS "${KEEL_7ZIP_DIR}/${file}")
        message(FATAL_ERROR "KEEL_7ZIP_DIR must contain ${file}")
    endif()
    configure_file("${KEEL_7ZIP_DIR}/${file}" "${CMAKE_CURRENT_BINARY_DIR}/${file}" COPYONLY)
endforeach()
configure_file("${CMAKE_CURRENT_LIST_DIR}/NOTICE.txt" "${CMAKE_CURRENT_BINARY_DIR}/NOTICE.txt" COPYONLY)
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/7z.lib"
    COMMAND "${CMAKE_AR}" /nologo /machine:x64 "/def:${CMAKE_CURRENT_LIST_DIR}/7z.def" "/out:${CMAKE_CURRENT_BINARY_DIR}/7z.lib"
    DEPENDS 7z.def VERBATIM)
add_custom_target(keel_7zip_import DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/7z.lib")

file(GLOB KEEL_PUBLIC_HEADERS CONFIGURE_DEPENDS "${KEEL_SDK_INCLUDE}/keel/*.h" "${KEEL_SDK_INCLUDE}/keel/*.hpp")
set(ENGINE_SOURCES engine.cpp)
set(PLUGIN_SOURCES plugin.cpp text.cpp settings.cpp jobs.cpp dialogs.cpp)

add_library(keel_7zip_engine STATIC ${ENGINE_SOURCES})
add_dependencies(keel_7zip_engine keel_7zip_import)
target_compile_features(keel_7zip_engine PUBLIC cxx_std_20)
target_compile_options(keel_7zip_engine PRIVATE /W4 /permissive- /utf-8)
target_compile_definitions(keel_7zip_engine PUBLIC UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
target_link_libraries(keel_7zip_engine PUBLIC "${CMAKE_CURRENT_BINARY_DIR}/7z.lib" ole32 oleaut32 uuid bcrypt)

add_library(keel_7zip SHARED ${PLUGIN_SOURCES})
set_source_files_properties(${PLUGIN_SOURCES} PROPERTIES OBJECT_DEPENDS "${KEEL_PUBLIC_HEADERS}")
target_include_directories(keel_7zip PRIVATE "${KEEL_SDK_INCLUDE}")
target_compile_options(keel_7zip PRIVATE /W4 /permissive- /utf-8)
target_link_libraries(keel_7zip PRIVATE keel_7zip_engine user32 shell32)

option(KEEL_7ZIP_TESTS "Build the engine round-trip test" ON)
if(KEEL_7ZIP_TESTS)
    add_executable(keel_7zip_engine_test engine_test.cpp)
    target_compile_options(keel_7zip_engine_test PRIVATE /W4 /permissive- /utf-8)
    target_link_libraries(keel_7zip_engine_test PRIVATE keel_7zip_engine)
endif()
