cmake_minimum_required(VERSION 3.21)
project(InkMatePrototype VERSION 0.1.0 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
find_package(Qt6 REQUIRED COMPONENTS Widgets Network)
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

set(INKMATE_PRIVATE_PYTHON_SOURCE)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/privatepython.cpp")
    list(APPEND INKMATE_PRIVATE_PYTHON_SOURCE privatepython.cpp)
elseif(NOT BUILD_TESTING)
    message(FATAL_ERROR "The packaged Python runtime helper is required for non-test builds")
endif()

function(inkmate_configure_python target)
    if(INKMATE_PRIVATE_PYTHON_SOURCE)
        target_sources(${target} PRIVATE ${INKMATE_PRIVATE_PYTHON_SOURCE})
        target_compile_definitions(${target} PRIVATE INKMATE_HAS_PRIVATE_PYTHON)
    else()
        target_compile_definitions(${target} PRIVATE INKMATE_TEST_PYTHON_FALLBACK)
    endif()
endfunction()

add_executable(InkMatePrototype MACOSX_BUNDLE WIN32 main.cpp paper.cpp paperdialog.cpp livecontext.cpp pdfdocument.cpp)
inkmate_configure_python(InkMatePrototype)
target_link_libraries(InkMatePrototype PRIVATE Qt6::Widgets Qt6::Network)
target_link_libraries(InkMatePrototype PRIVATE InkMateBuildMetadata)
set_target_properties(InkMatePrototype PROPERTIES MACOSX_BUNDLE_BUNDLE_NAME "墨伴")
if(APPLE)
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
    add_executable(InkMateRegression tests/regression.cpp paper.cpp paperdialog.cpp livecontext.cpp pdfdocument.cpp)
    inkmate_configure_python(InkMateRegression)
    target_link_libraries(InkMateRegression PRIVATE Qt6::Widgets Qt6::Network Qt6::Test InkMateBuildMetadata)
    target_compile_definitions(InkMateRegression PRIVATE OCR_PYTHON="${INKMATE_OCR_PYTHON}")
    target_compile_definitions(InkMateRegression PRIVATE INKMATE_TEST_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures")
    qt_add_resources(InkMateRegression ocr_worker PREFIX "/inkmate" FILES ocr.py)
    qt_add_resources(InkMateRegression pdf_worker PREFIX "/inkmate" FILES pdf_worker.py)
    add_test(NAME desktop-regression COMMAND InkMateRegression)
    set_tests_properties(desktop-regression PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    add_executable(InkMateBuildMetadataTest tests/buildmetadata.cpp)
    target_link_libraries(InkMateBuildMetadataTest PRIVATE InkMateBuildMetadata)
    add_test(NAME build-metadata COMMAND InkMateBuildMetadataTest)

    add_executable(InkMateShortcutsRegression tests/shortcuts.cpp paper.cpp paperdialog.cpp livecontext.cpp pdfdocument.cpp)
    inkmate_configure_python(InkMateShortcutsRegression)
    target_link_libraries(InkMateShortcutsRegression PRIVATE Qt6::Widgets Qt6::Network Qt6::Test InkMateBuildMetadata)
    target_compile_definitions(InkMateShortcutsRegression PRIVATE OCR_PYTHON="${INKMATE_OCR_PYTHON}")
    qt_add_resources(InkMateShortcutsRegression ocr_worker PREFIX "/inkmate" FILES ocr.py)
    qt_add_resources(InkMateShortcutsRegression pdf_worker PREFIX "/inkmate" FILES pdf_worker.py)
    add_test(NAME desktop-shortcuts-regression COMMAND InkMateShortcutsRegression)
    set_tests_properties(desktop-shortcuts-regression PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    add_executable(InkMatePdfRegression tests/pdfdocument.cpp paper.cpp pdfdocument.cpp)
    set_target_properties(InkMatePdfRegression PROPERTIES AUTOMOC ON)
    inkmate_configure_python(InkMatePdfRegression)
    target_link_libraries(InkMatePdfRegression PRIVATE Qt6::Widgets Qt6::Test)
    target_compile_definitions(InkMatePdfRegression PRIVATE OCR_PYTHON="${INKMATE_OCR_PYTHON}")
    qt_add_resources(InkMatePdfRegression pdf_worker PREFIX "/inkmate" FILES pdf_worker.py)
    add_test(NAME desktop-pdf-regression COMMAND InkMatePdfRegression)
    set_tests_properties(desktop-pdf-regression PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    add_executable(InkMatePdfUiRegression tests/pdf_import_ui.cpp paper.cpp paperdialog.cpp livecontext.cpp pdfdocument.cpp)
    inkmate_configure_python(InkMatePdfUiRegression)
    target_link_libraries(InkMatePdfUiRegression PRIVATE Qt6::Widgets Qt6::Network Qt6::Test InkMateBuildMetadata)
    target_compile_definitions(InkMatePdfUiRegression PRIVATE OCR_PYTHON="${INKMATE_OCR_PYTHON}")
    qt_add_resources(InkMatePdfUiRegression ocr_worker PREFIX "/inkmate" FILES ocr.py)
    qt_add_resources(InkMatePdfUiRegression pdf_worker PREFIX "/inkmate" FILES pdf_worker.py)
    add_test(NAME desktop-pdf-ui-regression COMMAND InkMatePdfUiRegression)
    set_tests_properties(desktop-pdf-ui-regression PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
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
