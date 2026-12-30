# STM32: step by step

This guide programs an **STM32F4** through an ST-LINK, protects it, and programs one board after another. Other STM32
devices and connections work the same way.

[Guide overview](README.md) · [STM8 guide](STM8.md)

1. [Connect the board](#1-connect-the-board)
2. [Add the firmware](#2-add-the-firmware)
3. [Program](#3-program)
4. [Turn on read-out protection](#4-turn-on-read-out-protection)
5. [Program one board after another](#5-program-one-board-after-another)
6. [Save a project](#6-save-a-project)
7. [Look at the memory](#7-look-at-the-memory)
8. [Find out why a firmware crashed](#8-find-out-why-a-firmware-crashed)
9. [See the output of printf](#9-see-the-output-of-printf)
10. [Other connections](#10-other-connections)
11. [If the device does not answer](#11-if-the-device-does-not-answer)
12. [Command line](#12-command-line)

---

## 1. Connect the board

Wire the ST-LINK to **SWDIO**, **SWCLK** and **GND**, and to **NRST** if you can. Power the board and plug the ST-LINK into USB.

1. Choose **STM32** at the top right.
2. **Connection** shows your ST-LINK as soon as it is plugged in.
3. The page in the middle waits for your firmware.

![STM32 workspace: connection on the left, drop area for the firmware](images/stm32_01_start.png)

You do not have to choose the device: the app finds out which one it is. You do not have to press **Connect** either, because
programming connects by itself.

**Settings** can usually stay as they are:

![Settings of the debug connection](images/stm32_02_settings.png)

| Setting | Meaning |
|---|---|
| **Port** | SWD needs only two wires. JTAG works as well |
| **Speed** | The highest clock to use. Lower it for long wires |
| **Mode** | *Normal* is right for most boards. *Under reset* reaches a firmware that sleeps or switches the debug pins off. *Hot plug* does not disturb the running firmware |
| **Reset** | How the device is reset |
| **Access port** | Only for devices with several cores |

## 2. Add the firmware

Drop the file on the window or click **Add files** (`Ctrl+O`). HEX, S19, BIN and ELF files work.
Several files at once are fine, for example a bootloader and an application. Only ticked files are written.
The app remembers the files and most settings for the next start. To keep everything together, [save a project](#6-save-a-project).

![The firmware file in the list, and the button that is now ready](images/stm32_04_file.png)

> **`.bin` files have no addresses.** Set the address in the list. `0x08000000` is the start of the flash.

## 3. Program

Press **Program & Verify** (`F5`).

![After programming: result, device and flash sectors](images/stm32_05_done.png)

1. The button does everything: connect, erase, write, check and start the firmware.
2. The result appears right above it.
3. The card shows the device that was found.
4. The map shows the sectors of the flash. Green ones are verified.

Four settings are always visible under **When programming**:

| Setting | What it does |
|---|---|
| **Write only what changed** | Leaves sectors alone that already hold the right data. An unchanged firmware takes only a moment |
| **Verify** | Compares the flash with your file |
| **Start the firmware when done** | Resets the device afterwards |
| **Program again when a file changes** | Programs after every build, without a key press |

The rest is under **More options**:

![More options for programming](images/stm32_06_options.png)

| Option | What it does |
|---|---|
| **Erase the whole chip first** | Also removes data outside your files |
| **Keep other data in shared sectors** | Writes back what your file does not cover in a sector |
| **Verify byte by byte** | Reads everything back instead of comparing checksums |
| **Remove read-out protection if set** | Unlocks a protected device. This erases its whole flash |
| **Option bytes** | Settings that are written after the firmware ([step 4](#4-turn-on-read-out-protection)) |
| **External memory** | The loader for a flash chip on your board |

## 4. Turn on read-out protection

Skip this step if nobody needs to be kept from reading your firmware.

1. Open the **Option bytes** tab. It shows all settings of the device with their meaning.
2. Set **RDP** to **Level 1**.
3. **Use when programming** protects every board you program from now on, right after its firmware.
4. **Apply** changes only the board that is connected. You see a list of the changes and confirm it.

![Option bytes with RDP set to level 1](images/stm32_07_protect.png)

> **Never choose level 2 unless you really mean it.** It is permanent: nobody can program or debug the device again, not even you.
> The app asks for a separate confirmation for everything that cannot be undone.

A protected device shows it in the card on the left. **Remove protection…** unlocks it again and erases the whole flash.

![A protected device with the Remove protection button](images/stm32_08_protected.png)

## 5. Program one board after another

Open the **Production** tab.

![Production: three boards passed, serial numbers counted up](images/stm32_12_production.png)

1. Turn on **Automatic mode** (`Ctrl+M`). Every board is programmed once, as soon as it is connected. Without automatic mode,
   press `F5` for each board.
2. The large field shows **PASS** or **FAIL**. Take the board off and connect the next one.
3. The counters and the history show how many boards passed.
4. **Write a serial number** gives every board its own number at the address you choose. It counts up only after a board has passed.

## 6. Save a project

Set everything up once and choose **File › Save project** (`Ctrl+Shift+S`), for example as `MyProduct.astp`. The title bar then shows
its name.

![File menu, Save project and Open project](images/stm32_14_project.png)

A project remembers where the firmware files are, all options for programming, the option bytes with the protection, the settings of
the connection and the serial number settings.

**Next time**, choose **File › Open project…** (`Ctrl+Shift+O`) or **File › Open recent**. Check that your ST-LINK shows under
**Connection**, then start **Automatic mode** or press `F5`.

> The project stores where the files are, not a copy of them. Keep them in the same place. If you replace a file with a new
> build of the same name, the project uses the new one.

With serial numbers, the next number is saved in the project after every board, so no number is used twice.

## 7. Look at the memory

Open the **Memory** tab.

![Memory page with a part of the flash](images/stm32_09_memory.png)

1. Enter an address and a size, for example `0x400` or `64K`, or choose a memory in the list on the left.
2. Press **Read** (`F6`).
3. **Live** reads again and again while the firmware runs, for example to watch a variable in RAM.
4. **Compare with file…** marks every byte that differs from a file.

You can type into the bytes and write them back with **Write changes**. Other data in the same flash sector is kept.
**Save as…** saves what you see as HEX, S19 or BIN. **Read all** in the toolbar reads the whole flash, for example for a backup.

## 8. Find out why a firmware crashed

Open the **Core** tab. It needs an ST-LINK or a J-Link.

![Core page with registers and fault analysis](images/stm32_10_core.png)

1. **Halt** stops the core. **Step** (`F10`) executes one instruction, **Run** continues.
2. The registers of the stopped core. Double-click a value to change it. **PC** is where the firmware is now, **LR** where it came from.
3. **Fault analysis** explains a hard fault in words.

To examine a device that has already crashed, set *Mode* to **Hot plug** before you connect. A reset would erase the traces.

## 9. See the output of printf

The **SWO console** shows what your firmware sends with `ITM_SendChar`. You need an ST-LINK whose **SWO** wire is connected and a
Cortex-M3 or higher. Set **Core clock** to the clock of your firmware (`SystemCoreClock`) and press **Start**.
If the text is garbled, this value is wrong.

![SWO console with the output of a firmware](images/stm32_11_swo.png)

## 10. Other connections

Choose them in the same **Connection** list.

| Connection | What you need |
|---|---|
| **ST-LINK** (V2, V2-1, V3) | ST's USB driver |
| **J-Link** | SEGGER's J-Link software, or an installed STM32CubeProgrammer |
| **UART** | A USB-serial adapter on the bootloader pins of the device, with TX and RX crossed |
| **USB bootloader (DFU)** | The USB connector of the device, and the WinUSB driver |
| **I2C, SPI, CAN** | The bridge connector of an STLINK-V3, and an installed STM32CubeProgrammer |
| **Simulator** | Nothing |

All except the debug probes and the simulator use the bootloader inside the device. Start it first: set **BOOT0** high and reset the board.
Memory, option bytes and production work there too; **Core** and **SWO console** need a debug probe.

For **UART**, choose the COM port and, under **Settings**, the baud rate. If DTR and RTS of your adapter are wired to BOOT0 and NRST,
the app can start the bootloader by itself: choose the wiring under **Bootloader**.

![UART connection with its settings](images/stm32_03_uart.png)

## 11. If the device does not answer

![Connection failed: reason, settings and Try again](images/stm32_13_no_answer.png)

1. The red field says what is wrong. Check the wires and the power of the board first.
2. Open **Settings**, set *Mode* to **Under reset** (needs the NRST wire), and try a lower *Speed*.
3. Press **Try again**.

| What you see | What to do |
|---|---|
| No ST-LINK in the list | Plug it into another USB port, press ⟳. Install ST's driver if it still does not appear |
| *The target has no power* | The probe measures the voltage of the board but usually does not supply it. Connect the power supply |
| *The STM32 device files were not found* | Install STM32CubeProgrammer, or put the folder `stm32pack` next to the program |
| The device is read-out protected | **Remove protection…** in the card. The whole flash is erased |
| **Program & Verify** is grey | The line above it says what is missing |

## 12. Command line

```powershell
astprog stm32 connections
astprog stm32 info
astprog stm32 program boot.bin@0x08000000 app.hex --set RDP=0xBB
astprog stm32 read -o backup.bin --address 0x08000000 --size 64K
astprog stm32 program app.hex -c COM5 --baud 230400
astprog stm32 --help
```

Exit codes: 0 = done, 1 = error, 2 = the device differs from the file or is not blank, 3 = cancelled.
With several probes connected, choose one with `-c`. The tool never guesses.

## Not supported

Secure firmware install (SFI/HSM), signing and SD-card/eMMC layouts for STM32MP and STM32N6, debug authentication
with certificates or passwords, firmware upgrade of ST-LINK probes, and the wireless stack of the STM32WB (FUS).
Use STM32CubeProgrammer for these.
