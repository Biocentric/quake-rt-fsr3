# Copies the Quake mission packs / add-ons of the Steam (2021 re-release) version next to vkQuake.exe,
# so the Play-*.bat launchers can start them with "-game <folder>".
# It also copies the remastered base game data (rerelease\id1) into a separate "remaster" folder:
# Play-Remaster.bat runs it, and its game code sends the Steam achievements.
# The original base game (id1 PAK0/PAK1 + music) is copied by vkQuake.exe itself on first start.
# Only reads from the Steam folder; never changes or deletes anything there.

$ErrorActionPreference = 'Stop'
$dest = $PSScriptRoot

function Find-SteamQuake {
    $steam = $null
    foreach ($key in 'HKLM:\SOFTWARE\WOW6432Node\Valve\Steam', 'HKLM:\SOFTWARE\Valve\Steam') {
        $p = Get-ItemProperty -Path $key -Name InstallPath -ErrorAction SilentlyContinue
        if ($p) { $steam = $p.InstallPath; break }
    }
    if (-not $steam) {
        $p = Get-ItemProperty -Path 'HKCU:\Software\Valve\Steam' -Name SteamPath -ErrorAction SilentlyContinue
        if ($p) { $steam = $p.SteamPath -replace '/', '\' }
    }
    if (-not $steam) { return $null }

    $libraries = @($steam)
    $vdf = Join-Path $steam 'steamapps\libraryfolders.vdf'
    if (Test-Path $vdf) {
        foreach ($m in (Select-String -Path $vdf -Pattern '"path"\s+"([^"]+)"')) {
            $libraries += ($m.Matches[0].Groups[1].Value -replace '\\\\', '\')
        }
    }
    foreach ($lib in $libraries) {
        $q = Join-Path $lib 'steamapps\common\Quake'
        if (Test-Path (Join-Path $q 'rerelease')) { return $q }
    }
    return $null
}

$quake = Find-SteamQuake
if (-not $quake) {
    $quake = Read-Host "Steam Quake folder not found. Paste the path of the Quake folder (the one that contains 'rerelease')"
}
$rerelease = Join-Path $quake 'rerelease'
if (-not (Test-Path $rerelease)) {
    Write-Host "No 'rerelease' folder in '$quake'. Nothing copied." -ForegroundColor Red
    exit 1
}
Write-Host "Steam Quake: $quake"

# destination folder here = (folder in Steam's rerelease, name)
$packs = [ordered]@{
    'remaster' = @('id1',      'Remastered base game')
    'hipnotic' = @('hipnotic', 'Scourge of Armagon')
    'rogue'    = @('rogue',    'Dissolution of Eternity')
    'dopa'     = @('dopa',     'Dimension of the Past')
    'mg1'      = @('mg1',      'Dimension of the Machine')
}

foreach ($folder in $packs.Keys) {
    $src  = Join-Path $rerelease $packs[$folder][0]
    $name = $packs[$folder][1]
    $dst  = Join-Path $dest $folder
    if (-not (Test-Path $src)) {
        Write-Host ("  {0,-26} not in your Steam install, skipped" -f $name)
        continue
    }
    if (Test-Path $dst) {
        Write-Host ("  {0,-26} already here, skipped" -f $name)
        continue
    }
    # copy into a temporary folder first, so an interrupted copy is never mistaken for a complete one
    $tmp = "$dst.copying"
    if (Test-Path $tmp) { Remove-Item $tmp -Recurse -Force }
    Copy-Item -Path $src -Destination $tmp -Recurse
    Rename-Item -Path $tmp -NewName $folder
    Write-Host ("  {0,-26} copied to .\{1}" -f $name, $folder) -ForegroundColor Green
}

Write-Host ""
Write-Host "Done. Start the remastered base game with Play-Remaster.bat, an add-on with its Play-*.bat file."
Write-Host "Steam achievements: keep Steam running while you play."
