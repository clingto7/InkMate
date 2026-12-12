cmake_minimum_required(VERSION 3.21)
project(InkMatePrototype VERSION 0.1.0 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
find_package(Qt6 REQUIRED COMPONENTS Widgets Network PrintSupport)
include(CTest)
execute_process(
    COMMAND git rev-parse HEAD
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/../.."
    OUTPUT_VARIABLE INKMATE_BUILD_COMMIT_FULL
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET
)
execute_process(
    COMMAND git rev-parse --short=12 HEAD
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/../.."
    OUTPUT_VARIABLE INKMATE_BUILD_COMMIT
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET
)
if(NOT INKMATE_BUILD_COMMIT)
    set(INKMATE_BUILD_COMMIT "unknown")
endif()
if(NOT INKMATE_BUILD_COMMIT_FULL)
    set(INKMATE_BUILD_COMMIT_FULL "unknown")
endif()
set(INKMATE_BUILD_VERSION "${PROJECT_VERSION}-dev" CACHE STRING "InkMate build version")
set(INKMATE_BUILD_CHANNEL "development" CACHE STRING "InkMate build channel")
file(WRITE "${CMAKE_BINARY_DIR}/build-info.txt"
    "version=${INKMATE_BUILD_VERSION}\ncommit=${INKMATE_BUILD_COMMIT_FULL}\nchannel=${INKMATE_BUILD_CHANNEL}\n"
)

add_library(InkMateBuildMetadata STATIC buildmetadata.cpp)
target_include_directories(InkMateBuildMetadata PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_definitions(InkMateBuildMetadata PRIVATE
    INKMATE_BUILD_VERSION="${INKMATE_BUILD_VERSION}"
    INKMATE_BUILD_COMMIT="${INKMATE_BUILD_COMMIT}"
    INKMATE_BUILD_CHANNEL="${INKMATE_BUILD_CHANNEL}"
)

set(INKMATE_DESK_SOURCES tutor.cpp triallog.cpp paper.cpp annotation.cpp brush.cpp paperdialog.cpp providerdialog.cpp localbackend.cpp livecontext.cpp privatepython.cpp pdfdocument.cpp pdfexport.cpp recovery.cpp viewtransform.cpp classroomverification.cpp)

# A selected derivative bundle is generated once on the authoring Mac and
# checked in here. Target builds only consume the ready-to-use native assets.
set(INKMATE_ICON_DIR "${CMAKE_CURRENT_SOURCE_DIR}/icons" CACHE PATH "Prepared selected icon derivative bundle")
set(INKMATE_ICON_SOURCES)
set(INKMATE_ICON_PNG "${INKMATE_ICON_DIR}/hicolor/256x256/apps/inkmate.png")
if(APPLE)
    set(INKMATE_MAC_ICON "${INKMATE_ICON_DIR}/InkMate.icns")
    set_source_files_properties("${INKMATE_MAC_ICON}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    list(APPEND INKMATE_ICON_SOURCES "${INKMATE_MAC_ICON}")
elseif(WIN32)
    enable_language(RC)
    set(INKMATE_WINDOWS_ICON "${INKMATE_ICON_DIR}/InkMate.ico")
    configure_file(InkMateIcon.rc.in InkMateIcon.rc @ONLY)
    set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/InkMateIcon.rc"
        PROPERTIES OBJECT_DEPENDS "${INKMATE_WINDOWS_ICON}")
    list(APPEND INKMATE_ICON_SOURCES "${CMAKE_CURRENT_BINARY_DIR}/InkMateIcon.rc")
endif()

add_executable(InkMatePrototype MACOSX_BUNDLE WIN32 main.cpp ${INKMATE_DESK_SOURCES} ${INKMATE_ICON_SOURCES})
set_source_files_properties("${INKMATE_ICON_PNG}" PROPERTIES QT_RESOURCE_ALIAS "app-icon.png")
qt_add_resources(InkMatePrototype app_icon PREFIX "/inkmate" FILES "${INKMATE_ICON_PNG}")
if(UNIX AND NOT APPLE)
    install(DIRECTORY "${INKMATE_ICON_DIR}/hicolor/" DESTINATION "share/icons/hicolor")
endif()
target_link_libraries(InkMatePrototype PRIVATE Qt6::Widgets Qt6::Network Qt6::PrintSupport)
target_link_libraries(InkMatePrototype PRIVATE InkMateBuildMetadata)
set_target_properties(InkMatePrototype PROPERTIES
    MACOSX_BUNDLE_BUNDLE_NAME "墨伴"
    MACOSX_BUNDLE_GUI_IDENTIFIER "org.inkmate.desktop"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "${INKMATE_BUILD_VERSION}"
    MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
)
if(APPLE)
    set_target_properties(InkMatePrototype PROPERTIES MACOSX_BUNDLE_ICON_FILE "InkMate.icns")
    set_target_properties(InkMatePrototype PROPERTIES INSTALL_RPATH "@executable_path/../Frameworks")
elseif(UNIX)
    set_target_properties(InkMatePrototype PROPERTIES INSTALL_RPATH "$ORIGIN/../lib")
endif()

set(INKMATE_OCR_PYTHON "python3" CACHE STRING "Python interpreter with rapidocr and onnxruntime")
target_compile_definitions(InkMatePrototype PRIVATE OCR_PYTHON="${INKMATE_OCR_PYTHON}")
qt_add_resources(InkMatePrototype ocr_worker PREFIX "/inkmate" FILES ocr.py)
qt_add_resources(InkMatePrototype pdf_worker PREFIX "/inkmate" FILES pdf_worker.py)

if(BUILD_TESTING)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    add_executable(InkMateRegression tests/regression.cpp ${INKMATE_DESK_SOURCES})
    target_link_libraries(InkMateRegression PRIVATE Qt6::Widgets Qt6::Network Qt6::PrintSupport Qt6::Test InkMateBuildMetadata)
    target_compile_definitions(InkMateRegression PRIVATE OCR_PYTHON="${INKMATE_OCR_PYTHON}")
    target_compile_definitions(InkMateRegression PRIVATE INKMATE_TEST_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures")
    qt_add_resources(InkMateRegression ocr_worker PREFIX "/inkmate" FILES ocr.py)
    qt_add_resources(InkMateRegression pdf_worker PREFIX "/inkmate" FILES pdf_worker.py)
    add_test(NAME desktop-tutor-card COMMAND InkMateRegression --verify-card)
    set_tests_properties(desktop-tutor-card PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 90)
    add_test(NAME desktop-tutor-async COMMAND InkMateRegression --verify-tutor)
    add_test(NAME desktop-trial-log COMMAND InkMateRegression --verify-trial)
    set_tests_properties(desktop-tutor-async desktop-trial-log PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 45)
    add_test(NAME desktop-regression COMMAND InkMateRegression)
    set_tests_properties(desktop-regression PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    add_test(NAME desktop-toolbar-ui-regression COMMAND InkMateRegression --verify-toolbar)
    set_tests_properties(desktop-toolbar-ui-regression PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    add_test(NAME desktop-navigation-roundtrip COMMAND InkMateRegression --verify-view-navigation)
    set_tests_properties(desktop-navigation-roundtrip PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    add_executable(InkMateBrushesRegression tests/brushes.cpp paper.cpp annotation.cpp brush.cpp)
    target_link_libraries(InkMateBrushesRegression PRIVATE Qt6::Widgets Qt6::Test)
    add_test(NAME desktop-brushes-regression COMMAND InkMateBrushesRegression)
    set_tests_properties(desktop-brushes-regression PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    add_executable(InkMateBuildMetadataTest tests/buildmetadata.cpp)
    target_link_libraries(InkMateBuildMetadataTest PRIVATE InkMateBuildMetadata)
    add_test(NAME build-metadata COMMAND InkMateBuildMetadataTest)

    add_executable(InkMateShortcutsRegression tests/shortcuts.cpp ${INKMATE_DESK_SOURCES})
    target_link_libraries(InkMateShortcutsRegression PRIVATE Qt6::Widgets Qt6::Network Qt6::PrintSupport Qt6::Test InkMateBuildMetadata)
    target_compile_definitions(InkMateShortcutsRegression PRIVATE OCR_PYTHON="${INKMATE_OCR_PYTHON}")
    qt_add_resources(InkMateShortcutsRegression ocr_worker PREFIX "/inkmate" FILES ocr.py)
    qt_add_resources(InkMateShortcutsRegression pdf_worker PREFIX "/inkmate" FILES pdf_worker.py)
    add_test(NAME desktop-shortcuts-regression COMMAND InkMateShortcutsRegression)
    set_tests_properties(desktop-shortcuts-regression PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    add_executable(InkMatePdfRegression tests/pdfdocument.cpp paper.cpp annotation.cpp brush.cpp pdfdocument.cpp pdfexport.cpp privatepython.cpp)
    set_target_properties(InkMatePdfRegression PROPERTIES AUTOMOC ON)
    target_link_libraries(InkMatePdfRegression PRIVATE Qt6::Widgets Qt6::PrintSupport Qt6::Test)
    target_compile_definitions(InkMatePdfRegression PRIVATE OCR_PYTHON="${INKMATE_OCR_PYTHON}")
    qt_add_resources(InkMatePdfRegression pdf_worker PREFIX "/inkmate" FILES pdf_worker.py)
    add_test(NAME desktop-pdf-regression COMMAND InkMatePdfRegression)
    set_tests_properties(desktop-pdf-regression PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    add_executable(InkMateNotebookV3Test tests/notebook_v3.cpp recovery.cpp paper.cpp annotation.cpp brush.cpp pdfdocument.cpp pdfexport.cpp privatepython.cpp)
    set_target_properties(InkMateNotebookV3Test PROPERTIES AUTOMOC ON)
    target_link_libraries(InkMateNotebookV3Test PRIVATE Qt6::Widgets Qt6::PrintSupport Qt6::Test)
    target_compile_definitions(InkMateNotebookV3Test PRIVATE INKMATE_REPO_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/../.." OCR_PYTHON="${INKMATE_OCR_PYTHON}")
    qt_add_resources(InkMateNotebookV3Test pdf_worker PREFIX "/inkmate" FILES pdf_worker.py)
    add_test(NAME desktop-notebook-v3 COMMAND InkMateNotebookV3Test)
    set_tests_properties(desktop-notebook-v3 PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    add_executable(InkMatePdfUiRegression tests/pdf_import_ui.cpp ${INKMATE_DESK_SOURCES})
    target_link_libraries(InkMatePdfUiRegression PRIVATE Qt6::Widgets Qt6::Network Qt6::PrintSupport Qt6::Test InkMateBuildMetadata)
    target_compile_definitions(InkMatePdfUiRegression PRIVATE OCR_PYTHON="${INKMATE_OCR_PYTHON}")
    qt_add_resources(InkMatePdfUiRegression ocr_worker PREFIX "/inkmate" FILES ocr.py)
    qt_add_resources(InkMatePdfUiRegression pdf_worker PREFIX "/inkmate" FILES pdf_worker.py)
    add_test(NAME desktop-pdf-ui-regression COMMAND InkMatePdfUiRegression)
    set_tests_properties(desktop-pdf-ui-regression PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 120)

    add_executable(InkMateRecoveryProcessTest tests/recovery_process.cpp ${INKMATE_DESK_SOURCES})
    target_link_libraries(InkMateRecoveryProcessTest PRIVATE Qt6::Widgets Qt6::Network Qt6::PrintSupport Qt6::Test InkMateBuildMetadata)
    target_compile_definitions(InkMateRecoveryProcessTest PRIVATE OCR_PYTHON="${INKMATE_OCR_PYTHON}")
    qt_add_resources(InkMateRecoveryProcessTest ocr_worker PREFIX "/inkmate" FILES ocr.py)
    add_test(NAME desktop-recovery-process COMMAND InkMateRecoveryProcessTest)
    set_tests_properties(desktop-recovery-process PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()

install(TARGETS InkMatePrototype
    BUNDLE DESTINATION .
    RUNTIME DESTINATION bin
)
install(FILES "${CMAKE_BINARY_DIR}/build-info.txt" DESTINATION .)
qt_generate_deploy_app_script(
    TARGET InkMatePrototype
    OUTPUT_SCRIPT INKMATE_DEPLOY_SCRIPT
    NO_TRANSLATIONS
)
install(SCRIPT "${INKMATE_DEPLOY_SCRIPT}")
