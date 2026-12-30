# STM8: step by step

This guide programs an **STM8L151G6**. It loads a program file and a data file, turns on read-out protection, programs
one chip after another in automatic mode, and saves everything as a project for next time.

[Guide overview](README.md) · [STM32 guide](STM32.md)

1. [Connect the ST-LINK and choose the device](#1-connect-the-st-link-and-choose-the-device)
2. [Load the program file](#2-load-the-program-file)
3. [Load the data file (EEPROM)](#3-load-the-data-file-eeprom)
4. [Turn on read-out protection](#4-turn-on-read-out-protection)
5. [Test the connection](#5-test-the-connection)
6. [Program one chip](#6-program-one-chip)
7. [Program one chip after another](#7-program-one-chip-after-another)
8. [Save the project](#8-save-the-project)
9. [Next time](#9-next-time)
10. [If something goes wrong](#if-something-goes-wrong)

---

## 1. Connect the ST-LINK and choose the device

Plug the ST-LINK into USB and wire it to the board: **SWIM**, **NRST**, **GND** and **VDD**.
It needs ST's USB driver ([details](README.md#before-the-first-use)).

1. Choose **STM8** at the top right.
2. **Probe** shows your ST-LINK. If you have several, pick one. ⟳ searches again.
3. **Target device** shows the selected chip.

![STM8 workspace with the Probe and Target device boxes](images/stm8_01_start.png)

Click in the **Target device** box, type part of the name, for example `L151`, and pick **STM8L151G6**.

![Typing L151 filters the device list; STM8L151G6 is highlighted](images/stm8_02_device_search.png)

The card below shows the size of its memories. Point at it for the addresses.

![STM8L151G6 selected, with the size of its memories](images/stm8_03_device_selected.png)

## 2. Load the program file

Click **Open** (`Ctrl+O`) and choose your firmware (`.hex`, `.s19`, `.elf` or `.bin`), or drop the file on the window.
**Loaded** shows how many bytes the file holds.

![Open in the toolbar; the program memory shows the loaded firmware](images/stm8_04_program_file.png)

## 3. Load the data file (EEPROM)

1. Click **Open** again and choose your EEPROM file. The addresses in the file decide where the data goes
   (`0x1000…` is the data EEPROM of this device).
2. Open the **Data EEPROM** tab to check it.
3. **Loaded** shows the bytes of the data file.

![Open again; the Data EEPROM tab shows the loaded data file](images/stm8_05_data_file.png)

> **`.bin` files have no addresses**, so **Open** puts them into the program memory. Load a `.bin` data file with
> **Load…** on the **Data EEPROM** tab instead.

## 4. Turn on read-out protection

Skip this step if nobody needs to be kept from reading your firmware.

1. Open the **Option bytes** tab.
2. Under **OPT0, Read-out protection**, choose **Enabled — memory read-out blocked**.

![Option bytes tab with the read-out protection list open](images/stm8_06_rop_choose.png)

A red banner confirms it. Then tick **Option bytes** under **What to program**. Only ticked memories are programmed,
and the option bytes are off by default.

![Read-out protection enabled, warning shown, Option bytes ticked](images/stm8_07_rop_set.png)

> A protected chip cannot be read or changed until the protection is removed, and removing it erases the whole chip.

## 5. Test the connection

Click **Test connection** (`F9`). You see the ST-LINK, the target voltage if the probe can measure it, and whether the chip
is protected.

![Test connection button and its result](images/stm8_08_test.png)

## 6. Program one chip

Press **Program & Verify** (`F5`). The app writes the ticked memories, reads them back to check them and starts the firmware.

![Program & Verify with its result, and More options](images/stm8_16_single.png)

If the option bytes turn on protection, you are asked to confirm it once. **More options** contains:

| Option | What it does |
|---|---|
| **Erase before programming** | Also removes old data outside your files |
| **Blank check before programming** | Stops if the chip is not empty |
| **Remove read-out protection if set** | Unlocks a protected chip without asking. This erases it. On by default |
| **High speed SWIM** | Faster. Turn it off with long wires or low voltage |
| **If verify fails** | *Finish, then report* marks the wrong bytes in red. *Stop the sequence* stops at the first difference |

## 7. Program one chip after another

Open the **Production panel** with `Ctrl+P` or in the **View** menu.

![View menu, Production panel](images/stm8_09_production_menu.png)

Click **Automatic mode** (`Ctrl+M`). The app now waits for a chip and programs it as soon as the pins touch it.
With protection turned on, confirm once with **Protect device**. It does not ask again for the same option bytes.

![Automatic mode is on; confirmation to enable read-out protection](images/stm8_10_auto_confirm.png)

After each chip you see the result, and the counters go up. Take the chip off and touch the next one.
Click the button again to stop.

![Two chips programmed: PASS, remove the chip; two passed, none failed](images/stm8_11_auto_pass.png)

Without automatic mode, press **Program next board** or the space bar for each chip.
**Write a serial number** gives every chip its own number; it counts up only after a chip has passed.

## 8. Save the project

Choose **File › Save project** (`Ctrl+Shift+S`) and give it a name, for example `MyProduct.astp`.

![File menu, Save project](images/stm8_12_save_menu.png)

The title bar now shows the project name.

![The title bar shows the project name](images/stm8_13_saved.png)

A project remembers the device, where the program and data files are, the option bytes with the protection, what to program
with all options, and the serial number settings. The next serial number is saved in it after every chip, so no number is used twice.

## 9. Next time

Choose **File › Open project…** (`Ctrl+Shift+O`), or pick it from **File › Open recent**.

![File menu, Open project](images/stm8_14_open_menu.png)

Everything is back. Check that your ST-LINK shows under **Probe**, then start **Automatic mode** or press `F5`.

![Project opened: device, files and settings restored](images/stm8_15_ready.png)

> The project stores where the files are, not a copy of them. Keep them in the same place. If you replace a file with a new
> build of the same name, the project uses the new one the next time it is opened.

## If something goes wrong

| What you see | What to do |
|---|---|
| No ST-LINK under **Probe** | Plug it into another USB port, press ⟳. Install ST's driver if it still does not appear |
| *No answer from the device* | Check SWIM, NRST, GND and VDD, and that the board has power. Turn off **High speed SWIM** |
| *Device is read-out protected* | **Unlock & Program** removes the protection. The program memory and the EEPROM are erased |
| **Program & Verify** is grey | The line above it says what is missing |
| Bytes in red | They differ from the device. The log lists the addresses |
