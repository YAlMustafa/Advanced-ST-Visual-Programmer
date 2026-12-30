# AST Programmer

A modern programming workstation for **STM8 and STM32**: a replacement for ST Visual Programmer (STVP) and,
for everyday work, STM32CubeProgrammer.
It is written in C++17 with Qt 6 Widgets.

**It has its own drivers.** The app talks to ST-LINK/V2, V2-1 and V3 probes over USB itself, using
the Windows WinUSB API and the SWIM protocol. For STM8 it needs no STVP, no `STVP_CmdLine.exe`, no ST DLLs and no libusb.
For STM32 it speaks SWD/JTAG, UART and USB DFU itself and uses [device files by ST](#stm32-device-files).

**[Download the latest release](https://github.com/YAlMustafa/Advanced-ST-Visual-Programmer/releases/latest)** for Windows 10 and 11 (64-bit):
the setup file, or a portable zip that runs without installation. See also
[what you have to install yourself](#what-you-have-to-install-yourself).

**New here?** The [guide](docs/guide/README.md) shows every step with pictures: [STM8](docs/guide/STM8.md) and
[STM32](docs/guide/STM32.md), from connecting the ST-LINK to programming one board after another.

[![Programming STM8 chips one after another](docs/guide/images/stm8_11_auto_pass.png)](docs/guide/STM8.md)

## STM32

Switch with **STM8 | STM32** at the top right. See the [STM32 guide](docs/guide/STM32.md).

[![Programming an STM32](docs/guide/images/stm32_05_done.png)](docs/guide/STM32.md)

| Area | What you get |
|---|---|
| **Connections** | ST-LINK V2/V2-1/V3 (SWD and JTAG), J-Link, UART and USB DFU bootloaders. I2C, SPI and CAN through an STLINK-V3 and ST's command-line tool. A simulator. |
| **Devices** | All 106 device types in ST's database, found automatically. 101 of them have internal flash; for STM32MP and N6 only memory access and external loaders. |
| **Never blocks** | All hardware access runs on its own thread. You can cancel at any time, and an unplugged or stuck probe never freezes the window. |
| **Fast** | The device compares its flash with your files itself, and only changed sectors are written. |
| **Files** | Several HEX, S19, BIN and ELF files at once, and programming again after every build. |
| **Tools** | Memory editor with live view, option bytes with descriptions, core registers and fault analysis, SWO console, external flash loaders, production mode with serial numbers. |
| **Command line** | `astprog stm32 --help` |

**Tested so far:** every flash algorithm on a simulated core, and the UART and USB protocols against simulated bootloaders.
Not yet tested with real probes and boards; try a spare board first.

### STM32 device files

The device descriptions and flash algorithms come from STMicroelectronics (licence SLA0048) and are not part of this
repository. The app finds them in an installed STM32CubeProgrammer, or in the folder `stm32pack` next to the program.
`build.ps1 -Deploy` creates that folder, with the licence text. If you pass the program on, keep that text with it. The files
may only be used with devices made by or for STMicroelectronics.

## What you have to install yourself

These programs belong to other companies and are **not included**. Install only what your connection needs:

| You want to use | Install | From |
|---|---|---|
| ST-LINK | ST's USB driver, `stsw-link009`. Not needed if STM32CubeProgrammer or another ST tool already installed it. | [st.com](https://www.st.com/en/development-tools/stsw-link009.html) |
| J-Link | SEGGER's J-Link Software, which contains `JLink_x64.dll` | [segger.com](https://www.segger.com/downloads/jlink/) |
| I2C, SPI or CAN (with an STLINK-V3) | STM32CubeProgrammer, for its command-line tool | [st.com](https://www.st.com/en/development-tools/stm32cubeprog.html) |
| STM32, if there is no `stm32pack` folder next to the program (for example when you build it yourself) | STM32CubeProgrammer, for its [device files](#stm32-device-files) | [st.com](https://www.st.com/en/development-tools/stm32cubeprog.html) |

STM8 needs only the ST-LINK driver. UART and the simulator need nothing. USB (DFU) needs the WinUSB driver for the device.
The app finds these programs by itself in their usual folders. Each has its own licence, which you accept when you install it.

## Features (STM8)

| Area | What you get |
|---|---|
| **Hardware** | Native ST-LINK SWIM driver: connect under reset, low/high-speed SWIM, target voltage readout, probe auto-detection. |
| **Simulator** | A virtual STM8 with an emulated flash controller (unlock keys, EOP, UBC write protection, ROP mass erase). You can try every feature without a board. |
| **Devices** | 60+ parts: STM8S001/003/005/007/103/105/207/208/903, STM8AF, STM8L05x/15x. Each has its memory map, flash registers and block size. You can search the list. |
| **Files** | Intel HEX, Motorola S19/S28/S37 and binary. One combined HEX is split into Flash, EEPROM and option bytes by address automatically. Drag & drop is supported. |
| **Hex editor** | Custom-painted and virtualised. Hex and ASCII panes, nibble editing, undo/redo, paste, fill, find, go-to and copy as a C array. Colours: amber = edited, red = differs from the device, dim = not loaded. A minimap shows where the data is. |
| **Option bytes** | Readable controls for every option bit: watchdogs, clocks, AFR remaps, UBC, bootloader and BOR. Complement bytes stay correct automatically. A raw table compares your values with the device. Enabling ROP shows a warning and asks you to confirm. |
| **Operations** | Read, Program, Verify, Erase, Blank check, Remove read-out protection, and a one-key **Program & Verify** sequence (optional erase, blank check, verify, reset & run). |
| **Read-out protection** | **Manual:** **Remove protection…** in the left panel, shown when the device is protected (or *Target ▸ Remove read-out protection…*). **Automatic:** *Remove read-out protection if set* under **More options** is on by default, so a protected chip is unlocked with no confirmation. With it off, programming a protected chip asks *Unlock & Program?* instead of failing. **Where protection ends up:** with **Option bytes** ticked, the ROP byte from the Option bytes tab is written, so set it there to protect every chip you program (the app asks once to confirm, not for every chip). Without Option bytes ticked, protection ends as it started: a protected chip is unlocked, programmed, verified and protected again. If a run fails, a chip that was protected is protected again. Unlocking mass-erases flash and EEPROM. The app then reconnects under reset and checks that protection is really gone. CLI: `astprog unprotect -d DEV`, or `astprog program ... --unprotect`. The latter restores protection afterwards unless you add `--leave-unprotected`. |
| **Verify differences** | Each area is compared byte by byte, and the log lists every differing address range. **If verify fails**, under **More options**, chooses what happens next. **Finish, then report** (the default) verifies the remaining areas, finishes the sequence (option bytes, reset & run), marks the bad bytes in red, jumps to the first one and reports the failure at the end. **Stop the sequence** aborts at the first area that differs. |
| **Production** | In the Production panel (Ctrl+P), Space or F5 programs the next board. Pass/fail/yield counters, a history list, and automatic **serial-number injection** (any address, 1–8 bytes, either byte order, custom step). |
| **UX** | Command palette (Ctrl+K), dark and light themes, dockable panels, a log with filters, projects (`.astp`), recent files, checksums (SUM16 like STVP, plus CRC32). Long operations run in the background and can be cancelled. |

## Building

You need Qt 6 (MinGW kit, with the *Serial Port* module), CMake ≥ 3.21 and Ninja. All of these come with the Qt online installer.

```powershell
.\build.ps1            # build the app and the tests, then run the tests
.\build.ps1 -Deploy    # also make a portable folder: dist\ASTProgrammer (with stm32pack)
```

The default paths are `C:\Qt\6.10.1\mingw_64` and `C:\Qt\Tools\mingw1310_64`. Override them with `-QtDir` / `-MinGW` if your install differs.

## Using a real ST-LINK

1. The probe has to use the **WinUSB** driver. ST's standard "ST-LINK USB driver" package (`stsw-link009`) already sets that up.
   If the app reports a WinUSB error, install that driver or bind WinUSB with Zadig.
2. Wire SWIM, GND, NRST and VDD (the probe uses VDD to measure the target voltage).
3. Click ⟳ in **Target ▸ Probe**, pick the probe, and press **Test connection** (F9).
4. Load firmware (Ctrl+O, or drop a file on the window) and press **F5**.

If the link is unreliable (long wires, 3.3 V boards), turn off **High speed SWIM** under **More options**.

### Automatic mode (one chip after another)

**Target ▸ Automatic mode** (Ctrl+M), or the **Automatic mode** button in the Production panel, programs every chip as soon as it is
connected, with no clicks. Load the firmware, turn automatic mode on, then touch the chips to the probe one after another:

1. The probe checks for a chip four times a second (a connect under reset, like programming does).
2. A chip has to answer twice in a row (so contact bounce is ignored); then the ticked areas are programmed and verified.
3. The panel shows **PASS** (or **FAIL**, with a beep). That chip is not programmed again.
4. Once the chip has been away for three checks in a row, the app is ready for the next one.

Turn it off with the same button. The command line can do the same check: `astprog detect -d STM8L151G6` prints
PRESENT/ABSENT once, and `astprog watch -d STM8L151G6 -v` prints every change (add `-v` to see why a check failed).

## Keyboard (STM8)

| Key | Action |
|---|---|
| F5 | Program & Verify what is ticked in the left panel |
| F6 / Ctrl+R | Read the current area / read everything |
| F7 / F8 | Program the current area / verify |
| F9 | Test connection |
| Ctrl+K | Command palette |
| Ctrl+G / Ctrl+F | Go to address / find bytes |
| Ctrl+1/2/3 | Flash / EEPROM / option bytes |
| Ctrl+Shift+C | Copy the selection as a C array |
| Ctrl+P / Ctrl+M | Production panel / automatic mode |
| Ctrl+Shift+8 / Ctrl+Shift+3 | STM8 / STM32 |
| F1 | All shortcuts of the current workspace |
| Esc | Cancel the running operation |

## Project layout

```
src/core   file formats, device database, option-byte definitions, memory buffers (no GUI)
src/hw     WinUSB transport, ST-LINK protocol, STM8 flash algorithms, simulator
src/stm32  STM32: device database, flash loaders, ST-LINK/J-Link/UART/DFU, option bytes, core emulator for tests
src/app    session model, background job runner
src/ui32   STM32 workspace, and the window that holds both workspaces
src/cli    command-line tool (astprog)
src/ui     Qt widgets: hex view, option bytes, target/production panels, log, palette
tests      headless tests: the flash algorithms run against the simulator for each device family; ui32_tests drives the STM32 window
licenses   licence texts of Qt and the GCC runtime
tools      icon generator, licence text collector (make_notices.py), guide screenshot tool (astguide) and annotator,
           guide web pages (make_guide_html.py)
docs/guide step-by-step guides for STM8 and STM32, with pictures; index.html is the same guide as web pages
installer  Inno Setup script
```

## Licence

AST Programmer's own code is open source under the [MIT licence](LICENSE). Parts made by others keep their own licences:

| Part | Licence |
|---|---|
| Qt | LGPL version 3 |
| GCC and MinGW-w64 runtime | GPL version 3 with the GCC Runtime Library Exception, and permissive licences |
| STM32 device files (`stm32pack`, not in this repository) | SLA0048 by STMicroelectronics: not open source, only for ST devices |

The texts and links to the source code are in [licenses](licenses/THIRD-PARTY-NOTICES.txt). `build.ps1 -Deploy` puts them into the
portable folder; keep them there when you pass the program on. After changing the Qt version, run `python tools/make_notices.py`.

AST Programmer is not made, approved or endorsed by STMicroelectronics.

## Command-line options

`ASTProgrammer.exe [file]` opens a `.hex`/`.s19`/`.bin`/`.astp` file.
`--demo` loads sample data and runs a simulated program & verify.
`--light` starts in the light theme.
`--screenshot out.png` saves a screenshot and exits (used for automated UI checks).
`--sim-fault 9A10,4045` makes the simulator ignore writes to those addresses, like defective cells. Use it to see how verify behaves.
`--device STM8L151G6` selects the target device at startup.
`--auto` turns automatic mode on at startup (load the files on the same command line).
`--stop-on-diff` starts with **If verify fails = Stop the sequence**.
`--stm32` / `--stm8` opens that workspace.
`--connection stlink` (or `COM5`, `sim`, part of a serial number) selects the STM32 connection.
