# Qt desktop GUI. Included from the root CMakeLists.txt, which already defines
# the shared `filerelic_core` library (the GUI no longer builds its own copy).

# Standard CMake automoc keeps this compatible with Qt 6.2 (Ubuntu 22.04).
set(CMAKE_AUTOMOC ON)

qt_add_executable(filerelic-gui
    WIN32 MACOSX_BUNDLE
    main.cpp
    main_window.cpp
    main_window.h
    pdf_report.cpp
    pdf_report.h
)

target_link_libraries(filerelic-gui PRIVATE filerelic_core Qt6::Widgets Qt6::Concurrent)


if(APPLE)
    set(gui_install_dir "${CMAKE_INSTALL_PREFIX}/filerelic-gui.app/Contents/MacOS")
else()
    set(gui_install_dir "${CMAKE_INSTALL_FULL_BINDIR}")
endif()
file(RELATIVE_PATH report_helper_relative "${gui_install_dir}"
    "${CMAKE_INSTALL_FULL_DATADIR}/filerelic/tools/export_case_report.py")
target_compile_definitions(filerelic-gui PRIVATE
    FILERELIC_REPORT_HELPER_SOURCE="${PROJECT_SOURCE_DIR}/tools/export_case_report.py"
    FILERELIC_REPORT_HELPER_RELATIVE="${report_helper_relative}"
)

set_target_properties(filerelic-gui PROPERTIES
    MACOSX_BUNDLE_GUI_IDENTIFIER "io.github.iota-nik.FileRelic"
    MACOSX_BUNDLE_BUNDLE_NAME "FileRelic"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}")
install(TARGETS filerelic-gui
    BUNDLE DESTINATION .
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")

if(WIN32 OR APPLE)
    option(FILERELIC_DEPLOY_QT "Deploy Qt libraries and platform plugins during installation" ON)
    if(FILERELIC_DEPLOY_QT)
        if(Qt6_VERSION VERSION_LESS 6.5)
            message(FATAL_ERROR "Desktop packaging requires Qt 6.5+ on Windows/macOS. For a development-only build use -DFILERELIC_DEPLOY_QT=OFF.")
        endif()
        qt_generate_deploy_app_script(TARGET filerelic-gui OUTPUT_SCRIPT deploy_gui)
        install(SCRIPT "${deploy_gui}")
    endif()
elseif(UNIX)
    install(FILES "${PROJECT_SOURCE_DIR}/packaging/io.github.iota_nik.FileRelic.desktop"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/applications")
endif()

find_package(Qt6 QUIET COMPONENTS Test)
if(Qt6Test_FOUND)
    add_executable(gui-ext4-test
        ../tests/gui_ext4_test.cpp
        main_window.cpp
        main_window.h
        pdf_report.cpp
        pdf_report.h
    )
    target_include_directories(gui-ext4-test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    target_compile_definitions(gui-ext4-test PRIVATE
        FILERELIC_REPORT_HELPER_SOURCE="${PROJECT_SOURCE_DIR}/tools/export_case_report.py"
        FILERELIC_REPORT_HELPER_RELATIVE="${report_helper_relative}"
    )
    target_link_libraries(gui-ext4-test PRIVATE filerelic_core Qt6::Widgets Qt6::Concurrent Qt6::Test)
    add_test(NAME gui-ext4-offscreen
        COMMAND gui-ext4-test "${PROJECT_SOURCE_DIR}/testdata/practice-fs-ext4.raw" "${CMAKE_BINARY_DIR}")
    set_tests_properties(gui-ext4-offscreen PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    if(UNIX AND TARGET ntfs-read-test)
        add_test(NAME gui-ntfs-offscreen
            COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/tests/run_ntfs_fixture.py
                $<TARGET_FILE:gui-ext4-test> --ntfs)
        set_tests_properties(gui-ntfs-offscreen PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    endif()
    add_test(NAME gui-pdf-report
        COMMAND filerelic-gui --export-pdf "${CMAKE_BINARY_DIR}/cli-report-smoke.json" "${CMAKE_BINARY_DIR}/cli-report-smoke.pdf")
    set_tests_properties(gui-pdf-report PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" DEPENDS cli-report-smoke)
endif()
