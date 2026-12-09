# Build AST Programmer with the Qt MinGW kit.
#   .\build.ps1              -> Release build of app + tests
#   .\build.ps1 -CoreOnly    -> core library + tests only
#   .\build.ps1 -Deploy      -> also copy Qt runtime into dist\ (portable folder)
param(
    [string]$QtDir = "C:\Qt\6.10.1\mingw_64",
    [string]$MinGW = "C:\Qt\Tools\mingw1310_64",
    [string]$Ninja = "C:\Qt\Tools\Ninja",
    [string]$Config = "Release",
    [switch]$CoreOnly,
    [switch]$Deploy,
    [switch]$Installer,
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

& (Join-Path $build "astcore_tests.exe")
if ($LASTEXITCODE) { Write-Warning "Core tests failed"; exit $LASTEXITCODE }

if ($Deploy -and -not $CoreOnly) {
    $ErrorActionPreference = "Continue"   # windeployqt prints harmless warnings on stderr
    $dist = Join-Path $root "dist\ASTProgrammer"
    New-Item -ItemType Directory -Force $dist | Out-Null
    Copy-Item (Join-Path $build "ASTProgrammer.exe") $dist -Force
    Copy-Item (Join-Path $build "astprog.exe") $dist -Force
    & "$QtDir\bin\windeployqt.exe" --release --no-translations --no-system-d3d-compiler --no-opengl-sw (Join-Path $dist "ASTProgrammer.exe")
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
    Write-Host "Portable build ready in $dist"
}

if ($Installer) {
    if (-not $Deploy) { Write-Error "-Installer needs -Deploy (the installer packages dist\ASTProgrammer)"; exit 1 }
    if (-not (Test-Path $Iscc)) { Write-Error "Inno Setup compiler not found at $Iscc (pass -Iscc <path>)"; exit 1 }
    $version = [regex]::Match((Get-Content (Join-Path $root "CMakeLists.txt") -Raw), 'project\(\S+\s+VERSION\s+([\d.]+)').Groups[1].Value
    & $Iscc "/DMyAppVersion=$version" (Join-Path $root "installer\ASTProgrammer.iss")
    if ($LASTEXITCODE) { exit $LASTEXITCODE }
}
