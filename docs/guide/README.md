# AST Programmer: step-by-step guide

This guide programs an **STM8L151G6**. It loads a program file and a data file, turns on
read-out protection, programs chips one after another in auto mode, and saves everything as a
project so it is ready to use next time.

---

## 1. Connect the ST-LINK and choose the device

Plug the ST-LINK into USB and wire it to the board: **SWIM**, **NRST**, **GND** and **VDD**.
The app finds it by itself, so no driver from ST is needed.

1. **Probe** at the top of the left panel shows your ST-LINK (here an ST-LINK/V2). If you have
   several, pick one; ⟳ scans USB again.
2. **Target device** shows the selected chip.

![Main window: the Probe and Target device boxes in the left panel](images/01_start.png)

Choose the chip:

1. Click in the **Target device** box and type part of the name, for example `L151`. The list
   shows only the devices that match.
2. Click **STM8L151G6**.

![Typing L151 filters the device list; STM8L151G6 is highlighted](images/02_device_search.png)

The card under the box shows the memory map of the device: 32 KB flash at `0x8000`, 1 KB EEPROM
at `0x1000`, and the option bytes at `0x4800`.

![STM8L151G6 selected, with its memory map](images/03_device_selected.png)

## 2. Load the program file

Click **Open** in the toolbar (or press `Ctrl+O`) and choose your firmware file (`.hex`, `.s19`
or `.bin`). The program memory view shows the data, and **Loaded** shows how many bytes the file
holds.

![Open in the toolbar; Program Memory shows the loaded firmware](images/04_program_file.png)

## 3. Load the data file (EEPROM)

Load the data file the same way as the program file:

1. Click **Open** in the toolbar again and choose your EEPROM file. You don't need to say where
   it goes: the app reads the addresses in the file and puts the data in the right memory
   (`0x1000…` is the data EEPROM on this device).
2. To check it, open the **Data EEPROM** tab.
3. **Loaded** shows the bytes from the data file.

![Open again; the Data EEPROM tab shows the loaded data file](images/05_data_file.png)

> **Only for `.bin` data files:** a `.bin` file has no addresses, so **Open** puts it in program
> memory. Load a `.bin` EEPROM file with **Load** in the **Data EEPROM** tab instead. `.hex` and
> `.s19` files always go to the right place with **Open**.

## 4. Turn on the security bit (read-out protection)

1. Open the **Option Bytes** tab.
2. Under **OPT0 – Read-out protection**, choose **Enabled — memory read-out blocked**.

![Option Bytes tab, read-out protection list open](images/06_rop_choose.png)

The red banner confirms that protection is on in this configuration. Then:

3. In **Program sequence** (left panel), tick **Option Bytes**. Only ticked areas are
   programmed, and the option bytes are off by default.

![Read-out protection enabled, warning shown, Option Bytes ticked](images/07_rop_set.png)

> On STM8L, `0xAA` in OPT0 means *not protected*, and any other value means *protected*. A
> protected chip cannot be read back or changed until protection is removed, and removing it
> erases the whole chip. **Unlock read-out protection automatically** (on by default) does this
> for you when you program a chip that is already protected.

## 5. Test the connection

Click **Test** (or press `F9`). The box next to it shows the ST-LINK and its firmware, the
target voltage (when the probe can measure it) and whether the chip is protected. If it shows an error, check the
wiring (SWIM, NRST, GND, VDD) and the board's power.

![Test button and the connection result](images/08_test.png)

## 6. Program in auto mode

Click **Auto mode** in the **Production** panel (or press `Ctrl+M`). The app waits for a chip and
programs it as soon as the pins touch it: program memory, data EEPROM and option bytes, each one
verified.

The first time, the app asks you to confirm read-out protection. Click **Protect device**. It
does not ask again for the same option bytes.

![Auto mode on; confirmation to enable read-out protection](images/09_auto_confirm.png)

After each chip you see the result, and the **Pass / Fail / Yield** counters and the history
update. Remove the chip and touch the next one. Click **Auto mode** again to stop.

![Two chips programmed: ✓ PASS — remove the chip, PASS 2, FAIL 0, yield 100 %](images/10_auto_pass.png)

To program a single board without auto mode, press **Program next board** or `F5`.

## 7. Save the project

Choose **File › Save project** (`Ctrl+Shift+S`) and give it a name, for example `MyProduct.astp`.

![File menu, Save project](images/11_save_menu.png)

The title bar now shows the project name.

![Title bar shows the project name after saving](images/12_saved.png)

A project remembers:

- the device (STM8L151G6)
- the program file and the data file (their locations on disk)
- the option bytes, including read-out protection
- the program sequence (ticked areas, verify, erase, reset & run, auto-unlock)
- serial-number settings

## 8. Next time: open the project, ready to go

Choose **File › Open project…** (`Ctrl+Shift+O`), or pick it from **File › Open recent**.

![File menu, Open project](images/13_open_menu.png)

Everything comes back: device, files, option bytes and sequence. The app also remembers your
ST-LINK. Check that it shows under **Probe**, then start **Auto mode** and program the next batch.

![Project opened: device, files and sequence restored, ready for auto mode](images/14_ready.png)

> The project stores where the `.hex` files are, not a copy of them. Keep them in the same place.
> If you replace a file with a new build of the same name, the project uses the new firmware the
> next time it is opened.

---

## Updating these screenshots

The pictures are made by a small tool (`astguide`) that drives the real app off-screen, so they
always match the current version. It never touches connected hardware. The probe in the pictures
is the app's built-in test target, presented as an ST-LINK/V2, and real USB probes are not opened.

```powershell
cmake -S . -B build -DAST_BUILD_GUIDE=ON
cmake --build build --target astguide
$env:QT_QPA_FONTDIR = "C:\Windows\Fonts"
.\build\astguide.exe -platform offscreen:configfile=tools/guide_screen.json build\guide docs\guide\example
python tools\annotate_guide.py build\guide docs\guide\images
```

The example files used are in [`example/`](example).
