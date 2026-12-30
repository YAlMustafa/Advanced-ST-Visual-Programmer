cmake_minimum_required(VERSION 3.21)
project(ASTProgrammer VERSION 1.1.0 LANGUAGES CXX)
configure_file(resources/Version.h.in generated/Version.h @ONLY)
configure_file(resources/app.rc.in generated/app.rc @ONLY)
configure_file(resources/app.ico generated/app.ico COPYONLY)
include_directories(${CMAKE_CURRENT_BINARY_DIR}/generated)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets SerialPort)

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
    # STM32
    src/core/ElfFile.h        src/core/ElfFile.cpp
    src/stm32/Stm32Db.h       src/stm32/Stm32Db.cpp
    src/stm32/FlashLoader.h   src/stm32/FlashLoader.cpp
    src/stm32/Target.h        src/stm32/Target.cpp
    src/stm32/DebugLink.h     src/stm32/DebugLink.cpp
    src/stm32/CortexTarget.h  src/stm32/CortexTarget.cpp
    src/stm32/StLinkDebug.h   src/stm32/StLinkDebug.cpp
    src/stm32/JLinkDebug.h    src/stm32/JLinkDebug.cpp
    src/stm32/BootTarget.h    src/stm32/BootTarget.cpp
    src/stm32/UartBoot.h      src/stm32/UartBoot.cpp
    src/stm32/DfuBoot.h       src/stm32/DfuBoot.cpp
    src/stm32/CliTarget.h     src/stm32/CliTarget.cpp
    src/stm32/Connections.h   src/stm32/Connections.cpp
    src/stm32/ProgramJob.h    src/stm32/ProgramJob.cpp
    src/stm32/Swo.h           src/stm32/Swo.cpp
    src/stm32/ArmEmu.h        src/stm32/ArmEmu.cpp
    src/stm32/SimChip.h       src/stm32/SimChip.cpp
)
target_include_directories(astcore PUBLIC src)
target_link_libraries(astcore PUBLIC Qt6::Core PRIVATE Qt6::SerialPort)
if(WIN32)
    target_link_libraries(astcore PUBLIC winusb setupapi winmm)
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
    src/ui32/Engine.h src/ui32/Engine.cpp
    src/ui32/SectorMap.h src/ui32/SectorMap.cpp
    src/ui32/ConnectPanel.h src/ui32/ConnectPanel.cpp
    src/ui32/ProgramPage.h src/ui32/ProgramPage.cpp
    src/ui32/MemoryPage32.h src/ui32/MemoryPage32.cpp
    src/ui32/OptionsPage.h src/ui32/OptionsPage.cpp
    src/ui32/CorePage.h src/ui32/CorePage.cpp
    src/ui32/TracePage.h src/ui32/TracePage.cpp
    src/ui32/ProductionPage.h src/ui32/ProductionPage.cpp
    src/ui32/Stm32Window.h src/ui32/Stm32Window.cpp
    src/ui32/ShellWindow.h src/ui32/ShellWindow.cpp
    src/ui/Ui.h
    src/ui/Widgets.h src/ui/Widgets.cpp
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
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/generated
        DEPENDS ${CMAKE_CURRENT_BINARY_DIR}/generated/app.rc resources/app.ico
        COMMENT "Compiling application icon resource"
        VERBATIM)
    set_source_files_properties(${_app_rc_obj} PROPERTIES EXTERNAL_OBJECT TRUE GENERATED TRUE)
    target_sources(ASTProgrammer PRIVATE ${_app_rc_obj})
elseif(WIN32)
    target_sources(ASTProgrammer PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/generated/app.rc)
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

# Drives the real STM32 window on the simulator: pages, jobs, cancel, and that it never stops responding.
if(AST_BUILD_APP)
    get_target_property(_ui_sources ASTProgrammer SOURCES)
    list(FILTER _ui_sources EXCLUDE REGEX "(main\\.cpp|\\.rc|\\.obj|qrc_.*)$")
    qt_add_executable(ui32_tests tests/ui32_tests.cpp ${_ui_sources})
    target_include_directories(ui32_tests PRIVATE src)
    target_link_libraries(ui32_tests PRIVATE astcore Qt6::Widgets)
endif()

# ---------------------------------------------------------------------------
# Command-line programmer (same core as the GUI; for scripts and production lines)
# ---------------------------------------------------------------------------
add_executable(astprog src/cli/astprog.cpp src/cli/astprog32.cpp src/cli/Console.h)
target_link_libraries(astprog PRIVATE astcore)

# ---------------------------------------------------------------------------
# Tests (headless): file formats + flash algorithm against the simulator
# ---------------------------------------------------------------------------
enable_testing()
add_executable(astcore_tests tests/core_tests.cpp)
target_link_libraries(astcore_tests PRIVATE astcore)
add_test(NAME core COMMAND astcore_tests)

# STM32: device database, every flash loader on the simulated core, programming sequences.
# Needs ST's device files (stm32pack or an installed STM32CubeProgrammer); skipped without them.
add_executable(stm32_tests tests/stm32_tests.cpp)
target_link_libraries(stm32_tests PRIVATE astcore)
# In independent parts, so that "ctest --parallel 8" runs them at the same time.
foreach(_part RANGE 0 7)
    add_test(NAME stm32_${_part} COMMAND stm32_tests ${_part}/8)
endforeach()
if(AST_BUILD_APP)
    add_test(NAME ui32 COMMAND ui32_tests)
    # No window on the screen. The test measures delays, so nothing else may run next to it.
    set_tests_properties(ui32 PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QPA_FONTDIR=$ENV{SystemRoot}/Fonts" RUN_SERIAL TRUE TIMEOUT 180)
endif()
