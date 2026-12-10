# Builds the Shrine Blessings mod: checks the server half with chevo's "pack" in WSL, then copies the mod into an MO2 mod folder.
# Usage: .\build.ps1 -ModFolder "<MO2 folder>\mods\Shrine Blessings" [-Distro DwemerAI4Skyrim3] [-Chevo /opt/chevo]
# Compile Scripts\Source\*.psc with the Creation Kit's PapyrusCompiler first; this script copies the .pex files it finds.
param(
    [Parameter(Mandatory = $true)][string]$ModFolder,
    [string]$Distro = 'DwemerAI4Skyrim3',
    [string]$Chevo = '/opt/chevo'
)
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$server = Join-Path $root 'SKSE/Plugins/CHIM/Extensions/shrine-blessings'

# pack reads the folder the way the game will and prints its folder hash; a manifest problem stops the build.
$wslPath = (& wsl.exe -d $Distro -- wslpath -a ($server -replace '\\', '/')).Trim()
& wsl.exe -d $Distro -- php "$Chevo/bin/extensions.php" pack $wslPath
if ($LASTEXITCODE -ne 0) { throw "pack refused SKSE/Plugins/CHIM/Extensions/shrine-blessings" }

$target = Join-Path $ModFolder 'SKSE/Plugins/CHIM/Extensions/shrine-blessings'
if (Test-Path $target) { Remove-Item -LiteralPath $target -Recurse -Force }
New-Item -ItemType Directory -Force -Path $target | Out-Null
Copy-Item -Path (Join-Path $server '*') -Destination $target -Recurse -Force
foreach ($pex in Get-ChildItem -Path (Join-Path $root 'Scripts') -Filter *.pex -File -ErrorAction SilentlyContinue) {
    New-Item -ItemType Directory -Force -Path (Join-Path $ModFolder 'Scripts') | Out-Null
    Copy-Item -LiteralPath $pex.FullName -Destination (Join-Path $ModFolder 'Scripts') -Force
}
Get-ChildItem -Path $root -Filter *.esp -File | Copy-Item -Destination $ModFolder -Force
"Copied to $ModFolder"
