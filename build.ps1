# Build AST Programmer with the Qt MinGW kit.
#   .\build.ps1              -> Release build of app + tests
#   .\build.ps1 -CoreOnly    -> core library + tests only
#   .\build.ps1 -Deploy      -> also copy Qt runtime into dist\ (portable folder)
#
# STM32 support needs device files by STMicroelectronics. They are not part of this repository: -Deploy
# copies them, with their licence (SLA0048), from an installed STM32CubeProgrammer into "stm32pack".
param(
    [string]$QtDir = "C:\Qt\6.10.1\mingw_64",
    [string]$MinGW = "C:\Qt\Tools\mingw1310_64",
    [string]$Ninja = "C:\Qt\Tools\Ninja",
    [string]$Config = "Release",
    [switch]$CoreOnly,
    [switch]$Deploy,
    [switch]$Installer,
    [string]$CubeProgrammer = "C:\Program Files\STMicroelectronics\STM32Cube\STM32CubeProgrammer",
    [string]$DistDir = "",
    [string]$Iscc = "C:\Program Files\Inno Setup 7\ISCC.exe"
)
$ErrorActionPreference = "Stop"
$root = $PSScriptRoot
$env:PATH = "$MinGW\bin;$Ninja;$QtDir\bin;$env:PATH"
$build = Join-Path $root "build"
$app = if ($CoreOnly) { "OFF" } else { "ON" }

cmake -S $root -B $build -G Ninja "-DCMAKE_BUILD_TYPE=$Config" "-DCMAKE_PREFIX_PATH=$QtDir" "-DAST_BUILD_APP=$app"
if ($LASTEXITCODE) { exit $LASTEXITCODE }
cmake --build $build --parallel
if ($LASTEXITCODE) { exit $LASTEXITCODE }

ctest --test-dir $build --parallel 8 --output-on-failure
if ($LASTEXITCODE) { Write-Warning "Tests failed"; exit $LASTEXITCODE }

if ($Deploy -and -not $CoreOnly) {
    $ErrorActionPreference = "Continue"   # windeployqt prints harmless warnings on stderr
    $dist = if ($DistDir) { $DistDir } else { Join-Path $root "dist\ASTProgrammer" }
    New-Item -ItemType Directory -Force $dist | Out-Null
    Copy-Item (Join-Path $build "ASTProgrammer.exe") $dist -Force
    Copy-Item (Join-Path $build "astprog.exe") $dist -Force
    & "$QtDir\bin\windeployqt.exe" --release --no-translations --no-system-d3d-compiler --no-opengl-sw --exclude-plugins qpdf (Join-Path $dist "ASTProgrammer.exe")
    # Qt's PDF module is not used; older builds put it here. It would need the licences of all of PDFium too.
    Remove-Item (Join-Path $dist "Qt6Pdf.dll"), (Join-Path $dist "imageformats\qpdf.dll") -ErrorAction SilentlyContinue
    foreach ($dll in "libgcc_s_seh-1.dll", "libstdc++-6.dll", "libwinpthread-1.dll") {
        Copy-Item (Join-Path "$MinGW\bin" $dll) $dist -Force
    }
    # Guard against partially written DLLs (file locks / antivirus during copy)
    foreach ($f in Get-ChildItem $dist -Filter *.dll) {
        $src = @("$QtDir\bin\$($f.Name)", "$MinGW\bin\$($f.Name)") | Where-Object { Test-Path $_ } | Select-Object -First 1
        if ($src -and (Get-FileHash $src).Hash -ne (Get-FileHash $f.FullName).Hash) {
            Write-Warning "Re-copying corrupted $($f.Name)"
            Copy-Item $src $dist -Force
        }
    }
    # Licence of this program, and licence texts of Qt and the GCC runtime, which must go with the DLLs.
    $licenses = Join-Path $dist "licenses"
    New-Item -ItemType Directory -Force $licenses | Out-Null
    Copy-Item (Join-Path $root "licenses\*.txt") $licenses -Force -ErrorAction Stop
    Copy-Item (Join-Path $root "LICENSE") (Join-Path $licenses "AST-Programmer-LICENSE.txt") -Force -ErrorAction Stop
    $qtVersion = (& "$QtDir\bin\qmake.exe" -query QT_VERSION)
    if (-not (Select-String -Path (Join-Path $licenses "THIRD-PARTY-NOTICES.txt") -Pattern "Qt $qtVersion" -SimpleMatch -Quiet)) {
        Write-Warning "licenses\ was not made for Qt ${qtVersion}: run tools\make_notices.py before passing this build on."
    }
    # Device descriptions, flash algorithms and external memory loaders for STM32
    if (Test-Path (Join-Path $CubeProgrammer "Data_Base")) {
        $pack = Join-Path $dist "stm32pack"
        foreach ($d in "Data_Base", "FlashLoader", "ExternalLoader") { New-Item -ItemType Directory -Force (Join-Path $pack $d) | Out-Null }
        Copy-Item (Join-Path $CubeProgrammer "Data_Base\STM32_Prog_DB_0x*.xml") (Join-Path $pack "Data_Base") -Force -ErrorAction Stop
        Copy-Item (Join-Path $CubeProgrammer "bin\FlashLoader\*.stldr") (Join-Path $pack "FlashLoader") -Force -ErrorAction Stop
        Copy-Item (Join-Path $CubeProgrammer "bin\ExternalLoader\*.stldr") (Join-Path $pack "ExternalLoader") -Force -ErrorAction Stop
        # The licence allows redistribution only together with its text.
        Copy-Item (Join-Path $CubeProgrammer "doc\license.txt") (Join-Path $pack "LICENSE-STMicroelectronics-SLA0048.txt") -Force -ErrorAction Stop
    } else {
        Write-Warning "STM32CubeProgrammer not found at $CubeProgrammer (pass -CubeProgrammer <path>). This build only supports STM32 on computers where STM32CubeProgrammer is installed."
    }
    Write-Host "Portable build ready in $dist"
}

if ($Installer) {
    if ($DistDir) { Write-Error "-Installer packages dist\ASTProgrammer: leave -DistDir out"; exit 1 }
    if (-not $Deploy) { Write-Error "-Installer needs -Deploy (the installer packages dist\ASTProgrammer)"; exit 1 }
    if (-not (Test-Path $Iscc)) { Write-Error "Inno Setup compiler not found at $Iscc (pass -Iscc <path>)"; exit 1 }
    $version = [regex]::Match((Get-Content (Join-Path $root "CMakeLists.txt") -Raw), 'project\(\S+\s+VERSION\s+([\d.]+)').Groups[1].Value
    & $Iscc "/DMyAppVersion=$version" (Join-Path $root "installer\ASTProgrammer.iss")
    if ($LASTEXITCODE) { exit $LASTEXITCODE }
}
