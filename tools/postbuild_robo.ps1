# Post-build: packs the mod into <OutDir>\RoboRecall_bhaptics.robo (a zip) for the game's own RoboRecallModInstaller.exe:
#   RoboRecall_bhaptics.uplugin
#   Binaries\Win64\RoboRecall-RoboRecall_bhaptics-Win64-Shipping.dll, RoboRecall-Win64-Shipping.modules,
#                  RoboRecall_bhaptics.ini, bhaptics_library.dll, LICENSE-minhook.txt
# With -GameDir (the folder epic-games-odin) it also installs the same files there for testing.
param(
    [Parameter(Mandatory)] [string]$Dll,
    [Parameter(Mandatory)] [string]$ProjectDir,
    [Parameter(Mandatory)] [string]$OutDir,
    [string]$GameDir = ""
)
$ErrorActionPreference = "Stop"

$descriptor = Join-Path $ProjectDir "plugin\RoboRecall_bhaptics.uplugin"
$version = (Get-Content $descriptor -Raw | ConvertFrom-Json).VersionName
if (-not (Select-String -Path (Join-Path $ProjectDir "src\version.h") -SimpleMatch "`"$version`"" -Quiet)) {
    Write-Host "postbuild_robo: warning: src\version.h and plugin\RoboRecall_bhaptics.uplugin have different versions"
}

$stage = Join-Path $OutDir "package"
if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
$bin = Join-Path $stage "Binaries\Win64"
New-Item -ItemType Directory -Path $bin -Force | Out-Null
Copy-Item $descriptor $stage
Copy-Item $Dll $bin
Copy-Item (Join-Path $ProjectDir "plugin\RoboRecall-Win64-Shipping.modules") $bin
Copy-Item (Join-Path $ProjectDir "config\RoboRecall_bhaptics.ini") $bin
Copy-Item (Join-Path $ProjectDir "libs\bhaptics\bhaptics_library.dll") $bin
Copy-Item (Join-Path $ProjectDir "libs\minhook\LICENSE.txt") (Join-Path $bin "LICENSE-minhook.txt")

$zip = Join-Path $OutDir "RoboRecall_bhaptics.zip"
$robo = Join-Path $OutDir "RoboRecall_bhaptics.robo"
foreach ($old in $zip, $robo) { if (Test-Path $old) { Remove-Item $old -Force } }
Compress-Archive -Path (Join-Path $stage "*") -DestinationPath $zip
Move-Item $zip $robo
Write-Host "postbuild_robo: $robo"

if ($GameDir -and (Test-Path (Join-Path $GameDir "RoboRecall\Binaries\Win64\RoboRecall-Win64-Shipping.exe"))) {
    try {
        $target = Join-Path $GameDir "RoboRecall\Plugins\RoboRecall_bhaptics"
        New-Item -ItemType Directory -Path $target -Force | Out-Null
        $ini = Join-Path $target "Binaries\Win64\RoboRecall_bhaptics.ini"
        if (Test-Path $ini) { Copy-Item $ini "$ini.bak" -Force }
        Copy-Item (Join-Path $stage "*") $target -Recurse -Force
        Write-Host "postbuild_robo: installed to $target"
    } catch {
        Write-Host "postbuild_robo: warning: copy failed (is the game running?): $($_.Exception.Message)"
    }
}
exit 0
