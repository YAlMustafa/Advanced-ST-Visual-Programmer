# Programming STM32 devices

Switch to the STM32 workspace with **STM8 | STM32** at the top right (Ctrl+Shift+3, and Ctrl+Shift+8 to go back).
The app opens where you left it.

## 1. Choose the connection

Probes and ports appear in the panel on the left as soon as they are plugged in.

| Connection | What you need |
|---|---|
| **ST-LINK** (V2, V2-1, V3) | SWDIO, SWCLK, GND, and NRST if possible. JTAG works as well. ST's USB driver has to be installed. |
| **J-Link** | SEGGER's J-Link software, or an installed STM32CubeProgrammer (it contains the library). |
| **UART** | Any USB-serial adapter on the bootloader pins of the device, with BOOT0 high. Adapters whose DTR/RTS lines are wired to NRST and BOOT0 can start the bootloader by themselves. |
| **USB (DFU)** | The USB connector of the device, with BOOT0 high. The WinUSB driver is needed. |
| **I2C, SPI, CAN** | The bridge connector of a STLINK-V3 and an installed STM32CubeProgrammer, whose command-line tool does the work. |
| **Simulator** | Nothing. A virtual STM32 to try everything out. |

You do not have to choose the device: it is detected when you connect.

**The device does not answer?** Set *Mode* to **Under reset**. That also reaches firmware that sleeps or switches the debug pins off.
**Hot plug** connects without disturbing the running firmware.

## 2. Program

![Programming](images/stm32_programming.png)

1. Drop one or more files on the window (HEX, S19, BIN, ELF). For BIN files, set the address in the list.
2. Press **F5**. The app connects by itself if necessary.

Only sectors whose content really changed are erased and written. The device compares them itself, so an unchanged
firmware takes only a moment. **Program again when a file changes** programs after every build.

*Option bytes* takes settings such as `RDP=0xBB, BOR_LEV=2`, which are written after the firmware.
*External memory…* selects one of ST's loaders for the flash chip on your board.

## 3. Memory

![Memory](images/stm32_memory.png)

Read, edit and write any address. Changes to flash keep the rest of the sector. **Live** shows variables in RAM
while the firmware runs. **Compare with file…** marks the differences.

## 4. Option bytes

![Option bytes](images/stm32_options.png)

All option bytes of the device, with their meaning. Changes are written together and checked.
Settings that can **never** be undone, such as read-out protection level 2, have to be confirmed separately.

## 5. Core and SWO console

*Core* halts, steps and resets the core, shows and changes its registers, and explains hard faults.
*SWO console* shows `printf` output sent with `ITM_SendChar` (ST-LINK with the SWO pin connected, Cortex-M3 and higher).

## 6. Production

![Production](images/stm32_production.png)

Automatic mode (Ctrl+M) programs each board once as soon as it is connected. A serial number can be written to
any address; it counts up only after a board has passed.

## Command line

```powershell
astprog stm32 connections
astprog stm32 info
astprog stm32 program boot.bin@0x08000000 app.hex --set RDP=0xBB
astprog stm32 read -o backup.bin --address 0x08000000 --size 64K
astprog stm32 program app.hex -c COM5 --baud 230400
astprog stm32 --help
```

Exit codes: 0 = done, 1 = error, 2 = the device differs from the file or is not blank, 3 = cancelled.
With several probes connected the tool asks you to choose one with `-c` and never guesses.

## Not supported

Secure firmware install (SFI/HSM), signing and SD-card/eMMC layouts for STM32MP and STM32N6, debug authentication
with certificates or passwords, firmware upgrade of ST-LINK probes, and the wireless stack of the STM32WB (FUS).
Use STM32CubeProgrammer for these.
