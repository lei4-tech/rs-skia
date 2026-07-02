if(NOT DEFINED VCPKG_EXPORT_ROOT)
    set(VCPKG_EXPORT_ROOT "$ENV{VCPKG_EXPORT_ROOT}")
endif()

if(NOT VCPKG_EXPORT_ROOT)
    message(FATAL_ERROR "
    Please set the environment variable VCPKG_EXPORT_ROOT（Team Unified Configuration）
    Windows: D:\\vcpkg-export
    Linux:   /opt/vcpkg-export
    macOS:   /Users/Shared/vcpkg-export
    ")
endif()

if(WIN32)
    set(VCPKG_OS "windows")
elseif(UNIX AND NOT APPLE)
    set(VCPKG_OS "linux")
elseif(APPLE)
    set(VCPKG_OS "osx")
endif()

message(STATUS "Detecting system architecture directly from OS...")
execute_process(
    COMMAND uname -m
    OUTPUT_VARIABLE HOST_REAL_ARCH
    OUTPUT_STRIP_TRAILING_WHITESPACE
)

message(STATUS "Host architecture from uname: ${HOST_REAL_ARCH}")
if(HOST_REAL_ARCH MATCHES "arm64|aarch64")
    set(VCPKG_ARCH "arm64")
else()
    set(VCPKG_ARCH "x64")
endif()

set(VCPKG_TRIPLET_BASE "${VCPKG_ARCH}-${VCPKG_OS}")

if(VCPKG_STATIC)
    set(VCPKG_TRIPLET "${VCPKG_TRIPLET_BASE}-static" CACHE STRING "" FORCE)
else()
    set(VCPKG_TRIPLET "${VCPKG_TRIPLET_BASE}" CACHE STRING "" FORCE)
endif()

set(PROJECT_TRIPLET_DIR "${CMAKE_CURRENT_LIST_DIR}/triplets")
if(EXISTS "${PROJECT_TRIPLET_DIR}")
    set(VCPKG_OVERLAY_TRIPLETS ${PROJECT_TRIPLET_DIR} CACHE PATH "" FORCE)
    message(STATUS "✅ loaded triplet directory: ${PROJECT_TRIPLET_DIR}")
endif()

set(CMAKE_TOOLCHAIN_FILE
    "${VCPKG_EXPORT_ROOT}/scripts/buildsystems/vcpkg.cmake"
    CACHE PATH "" FORCE
)

set(VCPKG_INSTALLED_DIR "${VCPKG_EXPORT_ROOT}/installed" CACHE PATH "" FORCE)
set(VCPKG_TARGET_TRIPLET ${VCPKG_TRIPLET} CACHE STRING "" FORCE)

if(MSVC)
    set(CMAKE_MAP_IMPORTED_CONFIG_DEBUG Debug Release)
    set(CMAKE_MAP_IMPORTED_CONFIG_RELEASE Release Debug)
endif()

message(STATUS "")
message(STATUS "========================================")
message(STATUS "  Team Unified vcpkg Configuration (Cross-Platform)")
message(STATUS "========================================")
message(STATUS "  Root Directory: ${VCPKG_EXPORT_ROOT}")
message(STATUS "  System: ${VCPKG_OS} | Architecture: ${VCPKG_ARCH}")
message(STATUS "  Triplet: ${VCPKG_TRIPLET}")
message(STATUS "  Static Linking: ${VCPKG_STATIC}")
message(STATUS "  Toolchain Path: ${CMAKE_TOOLCHAIN_FILE}")
message(STATUS "========================================")
message(STATUS "")