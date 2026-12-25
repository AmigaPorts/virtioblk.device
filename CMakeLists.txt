# SPDX-License-Identifier: MPL-2.0
cmake_minimum_required(VERSION 3.14.0)
project(virtioblk.device LANGUAGES C VERSION 1.0)

set(CMAKE_MODULE_PATH "${PROJECT_SOURCE_DIR}/cmake")

include(CPM-init)

get_verstring(VERSTRING)

if(NOT TARGET pcie)
    CPMGetPackage(pcie.library)
endif()

# Code that AmigaOS 3 and 4 can share; include/private/platform.h has the differences.
set(SHARED_SOURCES
    src/hardware.c
    src/queue.c
    src/io.c
    src/scsi.c
    src/partition.c
    src/rdb_reader.c
    src/memory.c
)

# Or GCC turns the loops of memset() and memcpy() into calls to themselves.
set_source_files_properties(src/memory.c PROPERTIES COMPILE_OPTIONS "-fno-tree-loop-distribute-patterns")

# There is no AmigaOS 4 driver yet. Building the shared half keeps one possible.
if(AMIGAOS4)
    add_library(virtioblk_shared STATIC ${SHARED_SOURCES})
    target_include_directories(virtioblk_shared PRIVATE include/private)
    target_compile_definitions(virtioblk_shared PRIVATE __USE_INLINE__ __NOGLOBALIFACE__ __USE_OLD_TIMEVAL__)
    target_link_libraries(virtioblk_shared PRIVATE pcie gcc)
    target_compile_options(virtioblk_shared PRIVATE -O2 -ffreestanding -fno-common -msdata=none -Wall -Wextra -Werror)
    return()
endif()

option(VIRTIOBLK_DEBUG "Enable Exec raw serial diagnostics (requires a configured serial backend)" OFF)

# Set default install prefix to ./install subdirectory
if(CMAKE_INSTALL_PREFIX_INITIALIZED_TO_DEFAULT)
    set(CMAKE_INSTALL_PREFIX "${CMAKE_SOURCE_DIR}/install" CACHE PATH "Install path" FORCE)
endif()

# end.c marks the end of the module and must stay last.
add_executable(virtioblk.device
    src/main.c
    src/init.c
    src/beginio.c
    src/unit_task.c
    src/transport.c
    ${SHARED_SOURCES}
    src/container.c
    src/rdb.c
    src/hunk.c
    src/end.c
)

if(VIRTIOBLK_DEBUG)
    target_compile_definitions(virtioblk.device PRIVATE VIRTIOBLK_DEBUG)
endif()

target_include_directories(virtioblk.device PRIVATE include/private)
target_compile_definitions(virtioblk.device PRIVATE
    VERSION_STRING="${VERSTRING}"
    LIBRARY_VERSION=${PROJECT_VERSION_MAJOR}
    LIBRARY_REVISION=${PROJECT_VERSION_MINOR}
    LIBRARY_NAME="${PROJECT_NAME}"
)
set_property(TARGET virtioblk.device APPEND PROPERTY LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/ldscript.lds")
# The toolchain provides a 68020 libgcc multilib, also usable by 68040 code.
# Selecting -m68040 at link time falls back to its default 68000 runtime.
target_link_options(virtioblk.device PRIVATE -m68020 -nostdlib -nostartfiles -Wall -Wextra -s
    "-Wl,-T${CMAKE_CURRENT_SOURCE_DIR}/ldscript.lds"
    "-Wl,-Map,${CMAKE_CURRENT_BINARY_DIR}/virtioblk.device.map")
target_compile_options(virtioblk.device PRIVATE -O2 -m68040 -fomit-frame-pointer
    -ffreestanding -fno-builtin -fno-common -Wall -Wextra -Werror)
set_source_files_properties(src/beginio.c PROPERTIES COMPILE_OPTIONS "-fcall-saved-d1;-fcall-saved-a0;-fcall-saved-a1")

target_link_libraries(virtioblk.device PRIVATE pcie gcc)
check_rom(virtioblk.device virtioblk.device)
bin_to_header(virtioblk.device)

add_executable(BlockTest tests/blocktest.c)
target_compile_options(BlockTest PRIVATE -O2 -m68020 -noixemul -Wall -Wextra -Werror)
target_link_options(BlockTest PRIVATE -m68020 -noixemul)

add_project_info(
    "virtioblk.device for AmigaOS 3.x"
    "1274906+sidick@users.noreply.github.com (Simon Dick)"
    "driver/other"
    "m68k-amigaos"
)
add_aminet_readme_generator(virtioblk.device "virtioblk.device.readme")

install(PROGRAMS ${CMAKE_CURRENT_BINARY_DIR}/virtioblk.device DESTINATION Devs)
install(FILES README.md SOURCES.md LICENSE DESTINATION Documentation/virtioblk.device)
