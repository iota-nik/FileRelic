cmake_minimum_required(VERSION 3.16)

project(FileRelic VERSION 0.1.0 LANGUAGES CXX)

include(GNUInstallDirs)
if(MSVC)
    # The UI and reports include Unicode text in UTF-8 source files.
    add_compile_options(/utf-8)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# --- Core library: everything that inspects an image. CLI and GUI both link it.
add_library(filerelic_core STATIC
    src/image_source.cpp
    src/volume_metadata.cpp
    src/sha256.cpp
    src/ext_reader.cpp
    src/filesystem_probe.cpp
    src/partition_scanner.cpp
    src/report_format.cpp
    src/report_sections.cpp
    src/report_text.cpp
    src/case_manifest.cpp
    src/ntfs_adapter.cpp
    src/image_inspector.cpp
    src/volume_access.cpp
)
target_include_directories(filerelic_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)

# TSK is optional so ext-only builds remain usable on systems without the
# development package. When present, NTFS inventory is enabled automatically.
option(FILERELIC_ENABLE_TSK "Enable TSK-backed NTFS inventory when available" ON)
option(FILERELIC_REQUIRE_TSK "Fail configuration when NTFS inventory is unavailable" OFF)
set(TSK_FOUND FALSE)
if(FILERELIC_ENABLE_TSK)
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(TSK QUIET IMPORTED_TARGET tsk>=4.11.1)
    endif()
endif()
if(TSK_FOUND)
    target_link_libraries(filerelic_core PRIVATE PkgConfig::TSK)
    target_compile_definitions(filerelic_core PRIVATE FILERELIC_WITH_TSK=1)
    message(STATUS "The Sleuth Kit ${TSK_VERSION} found - NTFS inventory enabled")
elseif(FILERELIC_REQUIRE_TSK)
    message(FATAL_ERROR "NTFS inventory requires FILERELIC_ENABLE_TSK and tsk >= 4.11.1 via pkg-config")
else()
    target_compile_definitions(filerelic_core PRIVATE FILERELIC_WITH_TSK=0)
    message(STATUS "The Sleuth Kit not found - NTFS inventory disabled")
endif()

# --- Command-line program.
add_executable(filerelic src/cli_main.cpp)
target_link_libraries(filerelic PRIVATE filerelic_core)
target_compile_definitions(filerelic PRIVATE FILERELIC_VERSION="${PROJECT_VERSION}")

enable_testing()
find_package(Python3 QUIET COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
    add_test(NAME volume-superblock-metadata
        COMMAND ${Python3_EXECUTABLE} "${PROJECT_SOURCE_DIR}/tests/volume_metadata_test.py"
                $<TARGET_FILE:filerelic>)
    add_test(NAME cli-sigint-handling
        COMMAND ${Python3_EXECUTABLE} "${PROJECT_SOURCE_DIR}/tests/cli_sigint_test.py"
                $<TARGET_FILE:filerelic> "${PROJECT_SOURCE_DIR}/testdata/practice-fs-ext4.raw")
endif()
add_executable(cancellation-test tests/cancellation_test.cpp)
target_link_libraries(cancellation-test PRIVATE filerelic_core)
add_test(NAME bounded-source-cancellation COMMAND cancellation-test
    "${PROJECT_SOURCE_DIR}/testdata/practice-fs-ext4.raw")

add_executable(ext-hardening-test tests/ext_hardening_test.cpp)
target_link_libraries(ext-hardening-test PRIVATE filerelic_core)
if(MSVC)
    target_compile_options(ext-hardening-test PRIVATE /UNDEBUG)
else()
    target_compile_options(ext-hardening-test PRIVATE -UNDEBUG)
endif()
add_test(NAME ext-hardening COMMAND ext-hardening-test
    "${PROJECT_SOURCE_DIR}/testdata/practice-fs-ext4.raw")

add_test(NAME cli-report-smoke
    COMMAND filerelic report ${CMAKE_CURRENT_SOURCE_DIR}/testdata/practice-fs-ext4.raw
            ${CMAKE_CURRENT_BINARY_DIR}/cli-report-smoke.json)
add_executable(case-manifest-test tests/case_manifest_test.cpp)
target_link_libraries(case-manifest-test PRIVATE filerelic_core)
# The existing manifest test uses assert(), including in CI's release build.
if(MSVC)
    target_compile_options(case-manifest-test PRIVATE /UNDEBUG)
else()
    target_compile_options(case-manifest-test PRIVATE -UNDEBUG)
endif()
add_test(NAME case-manifest-actions COMMAND case-manifest-test)

if(TSK_FOUND)
    find_program(MKNTFS_EXECUTABLE mkntfs)
    if(MKNTFS_EXECUTABLE AND Python3_Interpreter_FOUND)
        add_test(NAME ntfs-tsk-inventory
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/ntfs_tsk_integration_test.py
                $<TARGET_FILE:filerelic> ${MKNTFS_EXECUTABLE})
        find_program(NTFSCP_EXECUTABLE ntfscp)
        if(NTFSCP_EXECUTABLE)
            add_executable(ntfs-read-test tests/ntfs_read_test.cpp)
            target_link_libraries(ntfs-read-test PRIVATE filerelic_core)
            if(MSVC)
                target_compile_options(ntfs-read-test PRIVATE /UNDEBUG)
            else()
                target_compile_options(ntfs-read-test PRIVATE -UNDEBUG)
            endif()
            add_test(NAME ntfs-tsk-read
                COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_ntfs_fixture.py
                    $<TARGET_FILE:ntfs-read-test>)
            find_program(FLS_EXECUTABLE fls)
            find_program(ISTAT_EXECUTABLE istat)
            find_program(ICAT_EXECUTABLE icat)
            find_program(CMP_EXECUTABLE cmp)
            find_program(SHA256SUM_EXECUTABLE sha256sum)
            if(FLS_EXECUTABLE AND ISTAT_EXECUTABLE AND ICAT_EXECUTABLE
                    AND CMP_EXECUTABLE AND SHA256SUM_EXECUTABLE)
                add_test(NAME ntfs-tsk-content
                    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_ntfs_fixture.py
                        ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_ntfs.py
                        $<TARGET_FILE:filerelic>)
                find_program(NTFSTRUNCATE_EXECUTABLE ntfstruncate)
                if(NTFSTRUNCATE_EXECUTABLE)
                    add_test(NAME ntfs-tsk-special-streams
                        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_ntfs_fixture.py
                            ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/ntfs_special_streams_test.py
                            $<TARGET_FILE:filerelic>)
                endif()
            endif()
        endif()
    endif()
endif()

target_compile_definitions(filerelic_core PUBLIC FILERELIC_VERSION="${PROJECT_VERSION}")

# --- Optional Qt desktop GUI. Built automatically when Qt 6 is installed;
# otherwise the CLI still builds. Turn it off with -DFILERELIC_BUILD_GUI=OFF.
option(FILERELIC_BUILD_GUI "Build the Qt desktop GUI when Qt 6 is available" ON)
option(FILERELIC_REQUIRE_GUI "Fail configuration when the desktop application is unavailable" OFF)
if(FILERELIC_BUILD_GUI)
    find_package(Qt6 QUIET COMPONENTS Widgets Concurrent)
    if(Qt6_FOUND)
        add_subdirectory(gui)
    else()
        message(STATUS "Qt 6 (Widgets, Concurrent) not found - building the CLI only")
    endif()
endif()


if(FILERELIC_REQUIRE_GUI AND NOT TARGET filerelic-gui)
    message(FATAL_ERROR "Desktop packaging requires FILERELIC_BUILD_GUI and Qt 6 Widgets/Concurrent")
endif()

install(TARGETS filerelic RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
file(RELATIVE_PATH demo_install_path "${CMAKE_INSTALL_FULL_BINDIR}"
    "${CMAKE_INSTALL_FULL_DATADIR}/filerelic/testdata")
target_compile_definitions(filerelic PRIVATE FILERELIC_DEMO_RELATIVE_PATH="${demo_install_path}")
install(DIRECTORY testdata/ DESTINATION "${CMAKE_INSTALL_DATADIR}/filerelic/testdata"
    FILES_MATCHING PATTERN "practice-*.raw" PATTERN "README.md")
install(FILES tools/export_case_report.py DESTINATION "${CMAKE_INSTALL_DATADIR}/filerelic/tools")
install(FILES README.md docs/CASE_REPORT.md docs/PACKAGING.md DESTINATION "${CMAKE_INSTALL_DOCDIR}")

set(CPACK_PACKAGE_NAME "FileRelic")
set(CPACK_PACKAGE_VENDOR "FileRelic")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Read-only disk image inspection and file recovery")
set(CPACK_PACKAGE_CONTACT "FileRelic maintainers <iota-nik@users.noreply.github.com>")
set(CPACK_PACKAGE_HOMEPAGE_URL "https://github.com/iota-nik/FileRelic")
if(WIN32)
    set(CPACK_GENERATOR "ZIP")
elseif(APPLE)
    set(CPACK_GENERATOR "TGZ")
elseif(EXISTS "/etc/debian_version")
    set(CPACK_GENERATOR "DEB")
    set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
    set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
    if(TARGET filerelic-gui)
        set(CPACK_DEBIAN_PACKAGE_DEPENDS "qt6-qpa-plugins")
    endif()
else()
    set(CPACK_GENERATOR "TGZ")
endif()
include(CPack)
