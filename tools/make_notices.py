"""Write the licence texts of the open-source parts shipped with AST Programmer into licenses/.

Run it again after changing the Qt or MinGW version (needs the Qt sources from the Qt installer):
    python tools/make_notices.py [C:/Qt/6.10.1] [C:/Qt/Tools/mingw1310_64]
"""
import json
import re
import shutil
import subprocess
import sys
from pathlib import Path

QT = Path(sys.argv[1] if len(sys.argv) > 1 else "C:/Qt/6.10.1")
MINGW = Path(sys.argv[2] if len(sys.argv) > 2 else "C:/Qt/Tools/mingw1310_64")
SRC = QT / "Src"
OUT = Path(__file__).resolve().parent.parent / "licenses"
VERSION = QT.name
SERIES = VERSION.rsplit(".", 1)[0]

# The Qt modules in the portable folder. Parts for other systems, tests and unused modules are left out.
MODULES = ["qtbase/src", "qtsvg/src", "qtimageformats/src"]
SKIP_DIRS = {"wayland", "android", "xcb", "testlib", "testinternal", "gradle", "cocoa", "dbus", "sqlite", "wasm", "forkfd"}
SKIP_IDS = {"qeventdispatcher_cf"}  # macOS only


def text(path):
    return path.read_text(encoding="utf-8", errors="replace").replace("\r\n", "\n").strip("\n")


def as_list(value):
    return [] if not value else [value] if isinstance(value, str) else list(value)


def third_party():
    """Every third-party component of the shipped Qt modules: (heading, body), and the generic licences they name."""
    parts, generic = [], {}
    for module in MODULES:
        root = SRC / module
        files = sorted(root.rglob("qt_attribution.json"))
        if not files:
            sys.exit(f"No Qt sources in {root}: install the 'Sources' component of Qt {VERSION}")
        for file in files:
            if SKIP_DIRS & set(file.relative_to(root).parts):
                continue
            data = json.loads(text(file), strict=False)
            for item in data if isinstance(data, list) else [data]:
                if item.get("Id") in SKIP_IDS:
                    continue
                lines = [f"Used for:  {item.get('QtUsage', '').strip()}", f"Licence:   {item['License']} ({item['LicenseId']})"]
                if item.get("Homepage"):
                    lines.append(f"Homepage:  {item['Homepage']}")
                holders = as_list(item.get("Copyright"))
                if item.get("CopyrightFile"):
                    holders.append(text(file.parent / item["CopyrightFile"]))
                lines += ["", *holders]
                own = as_list(item.get("LicenseFile")) + as_list(item.get("LicenseFiles"))
                for name in own:
                    lines += ["", text(file.parent / name)]
                if not own:
                    for spdx in re.findall(r"[\w.+-]+", re.sub(r"\b(AND|OR|WITH)\b", " ", item["LicenseId"])):
                        generic[spdx] = text(SRC / module.split("/")[0] / "LICENSES" / f"{spdx}.txt")
                    lines += ["", "The licence text is at the end of this file."]
                parts.append((f"{item['Name']} {item.get('Version', '')}".strip(), "\n".join(lines)))
    return parts, generic


def main():
    gcc = subprocess.run([MINGW / "bin/gcc.exe", "-dumpfullversion"], capture_output=True, text=True, check=True).stdout.strip()
    OUT.mkdir(exist_ok=True)

    rule = "=" * 100
    parts, generic = third_party()
    body = [f"Third-party components inside Qt {VERSION}", "",
            "Qt contains the components below. This list was made from the attribution files in Qt's own source code.", ""]
    body += [f"  - {name}" for name, _ in parts]
    for name, content in parts + [(f"Licence text: {k}", v) for k, v in sorted(generic.items())]:
        body += ["", rule, name, rule, "", content]
    (OUT / "Qt-third-party.txt").write_text("\n".join(body) + "\n", encoding="utf-8", newline="\n")

    lic = MINGW / "licenses"
    for source, target in [
        (SRC / "qtbase/LICENSES/LGPL-3.0-only.txt", "LGPL-3.0.txt"),
        (lic / "gcc/COPYING3", "GPL-3.0.txt"),
        (lic / "gcc/COPYING.RUNTIME", "GCC-runtime-exception.txt"),
        (lic / "mingw-w64/COPYING.MinGW-w64-runtime.txt", "mingw-w64-runtime.txt"),
        (lic / "winpthreads/COPYING", "winpthreads.txt"),
    ]:
        shutil.copyfile(source, OUT / target)

    (OUT / "THIRD-PARTY-NOTICES.txt").write_text(f"""\
AST Programmer - third-party notices
====================================

AST Programmer's own code is Copyright (C) 2026 Y. AlMustafa, under the MIT licence:
AST-Programmer-LICENSE.txt here, or LICENSE in the source code. That licence does not cover the parts
made by others below. Each of them keeps its own licence.


Qt {VERSION}
---------
Files:    Qt6*.dll and the plugins in the folders generic, iconengines, imageformats, networkinformation,
          platforms, styles and tls
Owner:    Copyright (C) The Qt Company Ltd. and other contributors
Licence:  GNU Lesser General Public License version 3: LGPL-3.0.txt, which adds to GPL-3.0.txt
Source:   https://download.qt.io/archive/qt/{SERIES}/{VERSION}/single/

This program uses the Qt libraries under the LGPL version 3. Qt is used unmodified and as separate DLL
files, so you may replace them with your own compatible build of Qt. You may modify Qt for your own use
and reverse engineer the program to debug such modifications.

Qt itself contains components by others. They are listed with their licences in Qt-third-party.txt.
Among them:
  - Portions of this software are copyright (C) The FreeType Project (https://freetype.org).
    All rights reserved.
  - This software is based in part on the work of the Independent JPEG Group.


GCC runtime libraries {gcc}
----------------------------
Files:    libgcc_s_seh-1.dll, libstdc++-6.dll
Owner:    Copyright (C) Free Software Foundation, Inc.
Licence:  GNU General Public License version 3 (GPL-3.0.txt) with the GCC Runtime Library Exception
          version 3.1 (GCC-runtime-exception.txt)
Source:   https://ftp.gnu.org/gnu/gcc/gcc-{gcc}/


MinGW-w64 runtime and winpthreads
---------------------------------
Files:    libwinpthread-1.dll, and start-up code inside the programs
Owner:    Copyright (C) the mingw-w64 project and others
Licence:  mingw-w64-runtime.txt, winpthreads.txt
Source:   https://www.mingw-w64.org/source/


STM32 device files (not open source)
------------------------------------
Files:    everything in the folder stm32pack, if it is there
Owner:    STMicroelectronics
Licence:  SLA0048: stm32pack\\LICENSE-STMicroelectronics-SLA0048.txt

These files may only be used with devices made by or for STMicroelectronics, must stay together with
their licence text, and must not be placed under an open-source licence. AST Programmer is not made,
approved or endorsed by STMicroelectronics.


Not included
------------
STM32CubeProgrammer with its command-line tool (STMicroelectronics), the J-Link software (SEGGER) and the
USB drivers do not come with this program. Users who need them install them themselves, under the
licences of those companies.
""", encoding="utf-8", newline="\n")
    print(f"{len(parts)} Qt components, {len(generic)} shared licence texts -> {OUT}")


if __name__ == "__main__":
    main()
