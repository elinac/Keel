# libcurl (FTP/FTPS, Windows Schannel, static). Pinned tag for reproducible builds.
include(FetchContent)

set(PULSE_LIBCURL_VERSION "8.11.1" CACHE STRING "libcurl release version (e.g. 8.11.1)")
set(PULSE_LIBCURL_SOURCE_DIR "" CACHE PATH
    "Optional local libcurl source tree; skips FetchContent download when set")

set(_pulse_curl_prev_build_shared_libs "${BUILD_SHARED_LIBS}")
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(BUILD_CURL_EXE OFF CACHE BOOL "" FORCE)
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(CURL_ENABLE_SSL ON CACHE BOOL "" FORCE)
set(CURL_USE_SCHANNEL ON CACHE BOOL "" FORCE)
set(CURL_USE_OPENSSL OFF CACHE BOOL "" FORCE)
set(CMAKE_USE_OPENSSL OFF CACHE BOOL "" FORCE)
set(CURL_DISABLE_LDAP ON CACHE BOOL "" FORCE)
set(CURL_DISABLE_LDAPS ON CACHE BOOL "" FORCE)
set(CURL_DISABLE_TELNET ON CACHE BOOL "" FORCE)
set(CURL_DISABLE_DICT ON CACHE BOOL "" FORCE)
set(CURL_DISABLE_FILE ON CACHE BOOL "" FORCE)
set(CURL_DISABLE_TFTP ON CACHE BOOL "" FORCE)
set(CURL_DISABLE_RTSP ON CACHE BOOL "" FORCE)
set(CURL_DISABLE_POP3 ON CACHE BOOL "" FORCE)
set(CURL_DISABLE_IMAP ON CACHE BOOL "" FORCE)
set(CURL_DISABLE_SMTP ON CACHE BOOL "" FORCE)
set(CURL_DISABLE_GOPHER ON CACHE BOOL "" FORCE)
set(CURL_DISABLE_SMB ON CACHE BOOL "" FORCE)
set(CURL_DISABLE_MQTT ON CACHE BOOL "" FORCE)
set(CURL_ZLIB OFF CACHE BOOL "" FORCE)
set(CURL_BROTLI OFF CACHE BOOL "" FORCE)
set(CURL_ZSTD OFF CACHE BOOL "" FORCE)
set(ENABLE_ARES OFF CACHE BOOL "" FORCE)
set(CURL_USE_LIBPSL OFF CACHE BOOL "" FORCE)

if(PULSE_LIBCURL_SOURCE_DIR)
    if(NOT EXISTS "${PULSE_LIBCURL_SOURCE_DIR}/CMakeLists.txt")
        message(FATAL_ERROR
            "PULSE_LIBCURL_SOURCE_DIR does not contain CMakeLists.txt (${PULSE_LIBCURL_SOURCE_DIR})")
    endif()
    set(libcurl_SOURCE_DIR "${PULSE_LIBCURL_SOURCE_DIR}" CACHE PATH "" FORCE)
    set(libcurl_BINARY_DIR "${CMAKE_BINARY_DIR}/_deps/libcurl-build" CACHE PATH "" FORCE)
    file(MAKE_DIRECTORY "${libcurl_BINARY_DIR}")
    message(STATUS "Using libcurl source tree: ${libcurl_SOURCE_DIR}")
    add_subdirectory("${libcurl_SOURCE_DIR}" "${libcurl_BINARY_DIR}" EXCLUDE_FROM_ALL)
else()
    string(REPLACE "." "_" _pulse_curl_release_tag "${PULSE_LIBCURL_VERSION}")
    FetchContent_Declare(
        libcurl
        URL      https://github.com/curl/curl/releases/download/curl-${_pulse_curl_release_tag}/curl-${PULSE_LIBCURL_VERSION}.tar.xz
        URL_HASH SHA256=c7ca7db48b0909743eaef34250da02c19bc61d4f1dcedd6603f109409536ab56
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
    message(STATUS "Fetching libcurl ${PULSE_LIBCURL_VERSION} via FetchContent (release tarball)…")
    FetchContent_MakeAvailable(libcurl)
endif()

if(NOT EXISTS "${libcurl_SOURCE_DIR}/CMakeLists.txt")
    message(FATAL_ERROR
        "libcurl FetchContent failed: expected ${libcurl_SOURCE_DIR}/CMakeLists.txt.\n"
        "Check network access to https://github.com/curl/curl/releases and version ${PULSE_LIBCURL_VERSION}.\n"
        "Prefetch curl-${PULSE_LIBCURL_VERSION}.tar.xz or change PULSE_LIBCURL_VERSION.")
endif()

if(NOT TARGET CURL::libcurl AND NOT TARGET libcurl)
    message(FATAL_ERROR
        "libcurl was fetched but no CMake target was produced (expected CURL::libcurl).\n"
        "Release ${PULSE_LIBCURL_VERSION} may be incompatible with this project's CMake options.")
endif()

if(MSVC)
    foreach(_curl_target IN ITEMS libcurl libcurl_static)
        if(TARGET ${_curl_target})
            get_target_property(_pulse_curl_aliased ${_curl_target} ALIASED_TARGET)
            if(_pulse_curl_aliased)
                continue()
            endif()
            set_property(TARGET ${_curl_target} PROPERTY MSVC_RUNTIME_LIBRARY
                "${CMAKE_MSVC_RUNTIME_LIBRARY}")
        endif()
    endforeach()
endif()

set(BUILD_SHARED_LIBS "${_pulse_curl_prev_build_shared_libs}" CACHE BOOL "" FORCE)

if(TARGET CURL::libcurl)
    set(PULSE_LIBCURL_TARGET CURL::libcurl)
elseif(TARGET libcurl_static)
    set(PULSE_LIBCURL_TARGET libcurl_static)
else()
    set(PULSE_LIBCURL_TARGET libcurl)
endif()

function(pulse_link_libcurl target)
    target_link_libraries(${target} PRIVATE ${PULSE_LIBCURL_TARGET})
    if(TARGET libcurl OR TARGET libcurl_static)
        target_compile_definitions(${target} PRIVATE CURL_STATICLIB)
    endif()
endfunction()