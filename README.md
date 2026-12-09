# AST Programmer

A modern STM8 programming workstation and a replacement for ST Visual Programmer (STVP).
It is written in C++17 with Qt 6 Widgets.

Developed by **Y. AlMustafa**.

**It works without ST software.** The app talks to ST-LINK/V2, V2-1 and V3 probes over USB itself, using
the Windows WinUSB API and the SWIM protocol. It needs no STVP, no `STVP_CmdLine.exe`, no ST DLLs and no libusb.

**New here?** The [step-by-step guide](docs/guide/README.md) walks through choosing a device, loading
the program and data files, enabling read-out protection, auto mode and saving a project, with
screenshots.

[![Programming two chips in auto mode](docs/guide/images/10_auto_pass.png)](docs/guide/README.md)

## Features

| Area | What you get |
|---|---|
| **Hardware** | Native ST-LINK SWIM driver: connect under reset, low/high-speed SWIM, target voltage readout, probe auto-detection. |
| **Simulator** | A virtual STM8 with an emulated flash controller (unlock keys, EOP, UBC write protection, ROP mass erase). You can try every feature without a board. |
| **Devices** | 60+ parts: STM8S001/003/005/007/103/105/207/208/903, STM8AF, STM8L05x/15x. Each has its memory map, flash registers and block size. You can search the list. |
| **Files** | Intel HEX, Motorola S19/S28/S37 and binary. One combined HEX is split into Flash, EEPROM and option bytes by address automatically. Drag & drop is supported. |
| **Hex editor** | Custom-painted and virtualised. Hex and ASCII panes, nibble editing, undo/redo, paste, fill, find, go-to and copy as a C array. Colours: amber = edited, red = differs from the device, dim = not loaded. A minimap shows where the data is. |
| **Option bytes** | Readable controls for every option bit: watchdogs, clocks, AFR remaps, UBC, bootloader and BOR. Complement bytes stay correct automatically. A raw table compares your values with the device. Enabling ROP shows a warning and asks you to confirm. |
| **Operations** | Read, Program, Verify, Erase, Blank check, Unlock read-out protection, and a one-key **Program & Verify** sequence (optional erase, blank check, verify, reset & run). |
| **Read-out protection** | **Manual:** the **Unlock** button in the sidebar (or *Target ▸ Unlock read-out protection…*). **Automatic:** *Unlock read-out protection automatically* in the program sequence is on by default, so a protected chip is unlocked with no confirmation. With it off, programming a protected chip asks *Unlock & Program?* instead of failing. **Where protection ends up:** with **Option Bytes** ticked, the ROP byte from the Option Bytes tab is written, so set it there to protect every chip you program (the app asks once to confirm, not for every chip). Without Option Bytes ticked, protection ends as it started: a protected chip is unlocked, programmed, verified and protected again. If a run fails, a chip that was protected is protected again. Unlocking mass-erases flash and EEPROM. The app then reconnects under reset and checks that protection is really gone. CLI: `astprog unprotect -d DEV`, or `astprog program ... --unprotect`. The latter restores protection afterwards unless you add `--leave-unprotected`. |
| **Verify differences** | Each area is compared byte by byte, and the log lists every differing address range. The sidebar's **On difference** setting chooses what happens next. **Continue & highlight** (the default) verifies the remaining areas, finishes the sequence (option bytes, reset & run), marks the bad bytes in red, jumps to the first one and reports the failure at the end. **Stop the sequence** aborts at the first area that differs. |
| **Production** | Space or F5 programs the next board. Pass/fail/yield counters, a history list, and automatic **serial-number injection** (any address, 1–8 bytes, either byte order, custom step). |
| **UX** | Command palette (Ctrl+K), dark and light themes, dockable panels, a log with filters, projects (`.astp`), recent files, checksums (SUM16 like STVP, plus CRC32). Long operations run in the background and can be cancelled. |

## Building

You need Qt 6 (MinGW kit), CMake ≥ 3.21 and Ninja. All of these come with the Qt online installer.

```powershell
.\build.ps1            # build the app and the tests, then run the tests
.\build.ps1 -Deploy    # also make a portable folder: dist\ASTProgrammer
```

The default paths are `C:\Qt\6.10.1\mingw_64` and `C:\Qt\Tools\mingw1310_64`. Override them with `-QtDir` / `-MinGW` if your install differs.

## Using a real ST-LINK

1. The probe has to use the **WinUSB** driver. ST's standard "ST-LINK USB driver" package (`stsw-link009`) already sets that up.
   If the app reports a WinUSB error, install that driver or bind WinUSB with Zadig.
2. Wire SWIM, GND, NRST and VDD (the probe uses VDD to measure the target voltage).
3. Click ⟳ in **Target ▸ Probe**, pick the probe, and press **Test** (F9).
4. Load firmware (Ctrl+O, or drop a file on the window) and press **F5**.

If the link is unreliable (long wires, 3.3 V boards), turn off **High-speed SWIM** in the sidebar.

### Auto mode (one chip after another)

**Target ▸ Auto mode** (Ctrl+M), or the **Auto mode** button in the Production panel, programs every chip as soon as it is
connected, with no clicks. Load the firmware, turn auto mode on, then touch the chips to the probe one after another:

1. The probe checks for a chip four times a second (a connect under reset, like programming does).
2. A chip has to answer twice in a row (so contact bounce is ignored); then the ticked areas are programmed and verified.
3. The panel shows **PASS** (or **FAIL**, with a beep). That chip is not programmed again.
4. Once the chip has been away for three checks in a row, auto mode is ready for the next one.

Turn it off with the same button. The command line can do the same check: `astprog detect -d STM8L151G6` prints
PRESENT/ABSENT once, and `astprog watch -d STM8L151G6 -v` prints every change (add `-v` to see why a check failed).

## Keyboard

| Key | Action |
|---|---|
| F5 | Program & Verify the areas ticked in the sidebar |
| F6 / Ctrl+R | Read the current area / read everything |
| F7 / F8 | Program the current area / verify |
| F9 | Test connection |
| Ctrl+K | Command palette |
| Ctrl+G / Ctrl+F | Go to address / find bytes |
| Ctrl+1/2/3 | Flash / EEPROM / option bytes |
| Ctrl+Shift+C | Copy the selection as a C array |
| Esc | Cancel the running operation |

## Project layout

```
src/core   file formats, device database, option-byte definitions, memory buffers (no GUI)
src/hw     WinUSB transport, ST-LINK protocol, STM8 flash algorithms, simulator
src/app    session model, background job runner
src/ui     Qt widgets: hex view, option bytes, target/production panels, log, palette
tests      headless tests: the flash algorithms run against the simulator for each device family
tools      icon generator, guide screenshot tool (astguide) and annotator
docs/guide step-by-step usage guide with screenshots
installer  Inno Setup script
```

## Command-line options

`ASTProgrammer.exe [file]` opens a `.hex`/`.s19`/`.bin`/`.astp` file.
`--demo` loads sample data and runs a simulated program & verify.
`--light` starts in the light theme.
`--screenshot out.png` saves a screenshot and exits (used for automated UI checks).
`--sim-fault 9A10,4045` makes the simulator ignore writes to those addresses, like defective cells. Use it to see how verify behaves.
`--device STM8L151G6` selects the target device at startup.
`--auto` turns auto mode on at startup (load the files on the same command line).
`--stop-on-diff` starts with **On difference = Stop the sequence**.
