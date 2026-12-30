# AST Programmer guide

AST Programmer has two workspaces. Choose with **STM8 | STM32** at the top right
(`Ctrl+Shift+8` and `Ctrl+Shift+3`). The app opens where you left it.

| Guide | What it shows |
|---|---|
| **[STM8](STM8.md)** | Program an STM8L151G6: program and data file, read-out protection, one chip after another, projects |
| **[STM32](STM32.md)** | Program an STM32F4: connections, firmware, protection, memory, debugging, one board after another, projects |

## The window

Both workspaces are built the same way:

- **Left:** what you program and how it is connected. The large button at the bottom, **Program & Verify** (`F5`),
  does the whole job. If something is missing, the line above it says what to do next. While it works you see the
  progress and **Cancel** there, and afterwards the result.
- **Middle:** pages for the firmware, the memory and the option bytes.
- **Bottom:** the log. When something fails, **Show details in the log** takes you to the reason.

Useful everywhere:

| Key | Action |
|---|---|
| `F5` | Program & Verify |
| `F9` | STM8: test the connection. STM32: connect or disconnect |
| `Ctrl+O` | Open or add a firmware file. You can also drop it on the window |
| `Ctrl+M` | Automatic mode: program every new chip or board |
| `Ctrl+K` | Search all commands |
| `F1` | All keyboard shortcuts |
| `Esc` | Cancel |

**No hardware at hand?** Choose **Simulator** as the probe or connection. It behaves like a real chip, so you can try
every step of these guides. The files used in the guides are in [`example/`](example).

## Before the first use

An ST-LINK needs ST's USB driver (`stsw-link009`). It is already there if you have STM32CubeProgrammer or another ST tool.
What else you may need, for example for a J-Link, is listed under
[What you have to install yourself](../../README.md#what-you-have-to-install-yourself).

---

## The guide as web pages

The same guide is here as HTML, to read without internet or to print: download the repository and open
`docs/guide/index.html`. The pages need the `images` folder next to them.

They are made from the `.md` files. After changing one of these, run:

```powershell
python tools\make_guide_html.py
```

## Updating the pictures

A small tool (`astguide`) drives the real app off-screen and takes the pictures, so they always match the current version.
It never touches connected hardware: the ST-LINK in the pictures is the simulator under another name, and the text in the SWO console
and the register values are examples.

```powershell
cmake -S . -B build -DAST_BUILD_GUIDE=ON
cmake --build build --target astguide
$env:QT_QPA_FONTDIR = "C:\Windows\Fonts"
foreach ($f in "stm8", "stm32") {
    .\build\astguide.exe -platform offscreen:configfile=tools/guide_screen.json $f build\guide\$f docs\guide\example
    python tools\annotate_guide.py build\guide\$f docs\guide\images
}
```
