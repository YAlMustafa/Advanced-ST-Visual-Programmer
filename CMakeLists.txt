cmake_minimum_required(VERSION 3.21)
project(ASTProgrammer VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets)

# ---------------------------------------------------------------------------
# Core library: file formats, device database, STM8 flash algorithms, probes.
# No Qt Widgets dependency so it can be unit-tested headless.
# ---------------------------------------------------------------------------
add_library(astcore STATIC
    src/core/HexFile.h        src/core/HexFile.cpp
    src/core/Device.h         src/core/Device.cpp
    src/core/OptionBytes.h    src/core/OptionBytes.cpp
    src/core/MemoryArea.h     src/core/MemoryArea.cpp
    src/hw/SwimLink.h
    src/hw/Stm8Target.h       src/hw/Stm8Target.cpp
    src/hw/Simulator.h        src/hw/Simulator.cpp
    src/hw/StLink.h           src/hw/StLink.cpp
    src/hw/UsbDevice.h        src/hw/UsbDevice.cpp
    src/hw/Probe.h            src/hw/Probe.cpp
)
target_include_directories(astcore PUBLIC src)
target_link_libraries(astcore PUBLIC Qt6::Core)
if(WIN32)
    target_link_libraries(astcore PUBLIC winusb setupapi)
endif()

# ---------------------------------------------------------------------------
# Desktop application
# ---------------------------------------------------------------------------
option(AST_BUILD_APP "Build the desktop application" ON)
if(AST_BUILD_APP)
qt_add_executable(ASTProgrammer
    src/main.cpp
    src/app/Session.h         src/app/Session.cpp
    src/app/JobRunner.h       src/app/JobRunner.cpp
    src/ui/Theme.h            src/ui/Theme.cpp
    src/ui/Icons.h            src/ui/Icons.cpp
    src/ui/HexView.h          src/ui/HexView.cpp
    src/ui/MemoryPage.h       src/ui/MemoryPage.cpp
    src/ui/OptionBytesView.h  src/ui/OptionBytesView.cpp
    src/ui/LogView.h          src/ui/LogView.cpp
    src/ui/CommandPalette.h   src/ui/CommandPalette.cpp
    src/ui/TargetPanel.h      src/ui/TargetPanel.cpp
    src/ui/ProductionPanel.h  src/ui/ProductionPanel.cpp
    src/ui/MainWindow.h       src/ui/MainWindow.cpp
)
target_link_libraries(ASTProgrammer PRIVATE astcore Qt6::Widgets)
set_target_properties(ASTProgrammer PROPERTIES WIN32_EXECUTABLE ON)
# Application icon: PNGs for the window/title bar, .ico embedded in the exe.
# Regenerate both with: python tools/make_icon.py
qt_add_resources(ASTProgrammer "appicon"
    PREFIX "/"
    BASE resources
    FILES
        resources/icons/app_16.png  resources/icons/app_20.png  resources/icons/app_24.png
        resources/icons/app_32.png  resources/icons/app_40.png  resources/icons/app_48.png
        resources/icons/app_64.png  resources/icons/app_128.png resources/icons/app_256.png
        resources/icons/app_512.png
)
if(MINGW)
    # windres mangles target include paths containing spaces, so compile the
    # .rc on its own (it needs no includes) and link the resulting object.
    set(_app_rc_obj ${CMAKE_CURRENT_BINARY_DIR}/app_rc.obj)
    add_custom_command(
        OUTPUT ${_app_rc_obj}
        COMMAND ${CMAKE_RC_COMPILER} -O coff -i app.rc -o ${_app_rc_obj}
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/resources
        DEPENDS resources/app.rc resources/app.ico
        COMMENT "Compiling application icon resource"
        VERBATIM)
    set_source_files_properties(${_app_rc_obj} PROPERTIES EXTERNAL_OBJECT TRUE GENERATED TRUE)
    target_sources(ASTProgrammer PRIVATE ${_app_rc_obj})
elseif(WIN32)
    target_sources(ASTProgrammer PRIVATE resources/app.rc)
endif()
endif()

# Developer tool that renders the usage-guide screenshots (docs/guide); not shipped.
option(AST_BUILD_GUIDE "Build the guide screenshot tool" OFF)
if(AST_BUILD_APP AND AST_BUILD_GUIDE)
    get_target_property(_app_sources ASTProgrammer SOURCES)
    list(FILTER _app_sources EXCLUDE REGEX "(main\.cpp|\.rc|\.obj|qrc_.*)$")
    qt_add_executable(astguide tools/guide_shots.cpp ${_app_sources})
    target_include_directories(astguide PRIVATE src)
    target_link_libraries(astguide PRIVATE astcore Qt6::Widgets)
    qt_add_resources(astguide "guideicon"
        PREFIX "/"
        BASE resources
        FILES
            resources/icons/app_16.png  resources/icons/app_20.png  resources/icons/app_24.png
            resources/icons/app_32.png  resources/icons/app_40.png  resources/icons/app_48.png
            resources/icons/app_64.png  resources/icons/app_128.png resources/icons/app_256.png
            resources/icons/app_512.png
    )
endif()

# ---------------------------------------------------------------------------
# Command-line programmer (same core as the GUI; for scripts and production lines)
# ---------------------------------------------------------------------------
add_executable(astprog src/cli/astprog.cpp)
target_link_libraries(astprog PRIVATE astcore)

# ---------------------------------------------------------------------------
# Tests (headless): file formats + flash algorithm against the simulator
# ---------------------------------------------------------------------------
enable_testing()
add_executable(astcore_tests tests/core_tests.cpp)
target_link_libraries(astcore_tests PRIVATE astcore)
add_test(NAME core COMMAND astcore_tests)
