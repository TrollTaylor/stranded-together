<#
.SYNOPSIS
  Stranded Together: remove the co-op mod from the DEATH STRANDING DIRECTOR'S CUT game folder.

.DESCRIPTION
  Shipped as stranded_together\Uninstall.ps1 next to Uninstall.bat (double-click that one). It removes what the release
  zip put into the game folder and what the launcher and the mod wrote there since:

    StrandedTogether.exe (and StrandedTogether.exe.old of an update), winhttp.dll and winhttp.dll.disabled (only when
    they are Stranded Together's: another program's winhttp.dll is left alone), an update's *.st-new / *.st-old leftovers
    of those files, and the stranded_together folder (logs, session files, the guest's co-op folder, settings).

  The host's save backups (stranded_together\backups, made before each co-op session) are kept unless -RemoveBackups is
  given: the script says where they are. Uninstall.bat deletes this script, itself and the then empty stranded_together
  folder once this script has finished. Nothing outside the game folder is touched: your saves
  (%LOCALAPPDATA%\KojimaProductions) and Fragile's textures (Documents\Stranded Together\Textures) stay.

  Refused while DEATH STRANDING or StrandedTogether.exe runs from the folder.

  Windows PowerShell 5.1 compatible, ASCII only, CRLF line endings (5.1 reads a BOM-less script as ANSI).

.PARAMETER GameDir
  The DEATH STRANDING DIRECTOR'S CUT folder (default: the folder above this script's stranded_together folder).
.PARAMETER Yes
  Do not ask before removing (tests).
.PARAMETER RemoveBackups
  Also delete the host's save backups in stranded_together\backups.
#>
[CmdletBinding()]
param(
    [string]$GameDir = "",
    [switch]$Yes,
    [switch]$RemoveBackups
)
$ErrorActionPreference = "Stop"
Set-StrictMode -Version 2

if (-not $GameDir) { $GameDir = Split-Path -Parent $PSScriptRoot }
$GameDir = [IO.Path]::GetFullPath($GameDir).TrimEnd('\')
$Mod = Join-Path $GameDir "stranded_together"
$Dll = Join-Path $GameDir "winhttp.dll"
$Exe = Join-Path $GameDir "StrandedTogether.exe"

# The launcher's check (core_install LooksLikeOurDll): a PE image with the Stranded Together
# proxy marker (or legacy System32/Proton forwarders) that names the stranded_together folder.
function Test-OurDll([string]$Path) {
    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) { return $false }
    $bytes = [IO.File]::ReadAllBytes($Path)
    if ($bytes.Length -lt 64 -or $bytes[0] -ne 0x4D -or $bytes[1] -ne 0x5A) { return $false }
    $latin = [Text.Encoding]::GetEncoding(28591).GetString($bytes)
    $hasProxy = $latin.Contains('StrandedTogether.WinHttpProxy.v1') -or
                $latin.Contains('\\.\GLOBALROOT\SystemRoot\System32\winhttp.dll.') -or
                $latin.Contains('C:\windows\system32\winhttp.dll.')
    if (-not $hasProxy) { return $false }
    $wide = [Text.Encoding]::GetEncoding(28591).GetString([Text.Encoding]::Unicode.GetBytes('stranded_together'))
    return $latin.Contains('stranded_together') -or $latin.Contains($wide)
}

# A process of that name whose exe is in the game folder (a path that cannot be read counts as running there).
function Test-RunningFrom([string]$Name, [string]$Dir) {
    $p = @(Get-Process -Name $Name -ErrorAction SilentlyContinue | Where-Object {
            $path = $null
            try { $path = $_.Path } catch { $path = $null }
            (-not $path) -or ((Split-Path -Parent $path) -ieq $Dir)
        })
    return $p.Count -gt 0
}

function Remove-One([string]$Path) {
    if (-not (Test-Path -LiteralPath $Path)) { return }
    try {
        Remove-Item -LiteralPath $Path -Recurse -Force
        Write-Host "  removed $Path"
    } catch {
        $script:Failed += $Path
        Write-Host "  could NOT remove $Path ($($_.Exception.Message))"
    }
}

Write-Host "Stranded Together uninstall"
Write-Host "Game folder: $GameDir"
if (-not (Test-Path -LiteralPath (Join-Path $GameDir "ds.exe") -PathType Leaf)) {
    Write-Host "There is no ds.exe in that folder: nothing removed. Run Uninstall.bat from the game folder's stranded_together folder."
    exit 1
}
if (-not (Test-Path -LiteralPath $Exe) -and -not (Test-Path -LiteralPath $Mod) -and -not (Test-OurDll $Dll) -and -not (Test-OurDll "$Dll.disabled")) {
    Write-Host "Stranded Together is not installed in this folder: nothing to do."
    exit 0
}
if (Test-RunningFrom "ds" $GameDir) {
    Write-Host "DEATH STRANDING is running from this folder. Quit the game, then run Uninstall.bat again. Nothing removed."
    exit 2
}
if (Test-RunningFrom "StrandedTogether" $GameDir) {
    Write-Host "StrandedTogether.exe is open. Close the launcher, then run Uninstall.bat again. Nothing removed."
    exit 2
}

$backups = Join-Path $Mod "backups"
$haveBackups = (Test-Path -LiteralPath $backups -PathType Container) -and
    (@(Get-ChildItem -LiteralPath $backups -Force -ErrorAction SilentlyContinue).Count -gt 0)
$keepBackups = $haveBackups -and -not $RemoveBackups

if (-not $Yes) {
    Write-Host ""
    Write-Host "This removes StrandedTogether.exe, winhttp.dll and the stranded_together folder from the game folder."
    if ($keepBackups) { Write-Host "Your save backups in stranded_together\backups are kept." }
    $answer = Read-Host "Type Y and press Enter to uninstall (anything else cancels)"
    if ($answer -notmatch '^\s*[Yy]') {
        Write-Host "Cancelled. Nothing removed."
        exit 3
    }
}

$script:Failed = @()
Write-Host ""
# The files of the release zip in the game folder, the launcher's update leftovers and the switched-off mod.
foreach ($f in @($Exe, "$Exe.old", "$Exe.st-new", "$Exe.st-old")) { Remove-One $f }
foreach ($f in @($Dll, "$Dll.disabled", "$Dll.st-new", "$Dll.st-old")) {
    if (-not (Test-Path -LiteralPath $f)) { continue }
    if (Test-OurDll $f) { Remove-One $f }
    else { Write-Host "  kept $f (it is not Stranded Together's: another program uses it)" }
}
# stranded_together\: everything except the backups (unless -RemoveBackups) and the two uninstall scripts, which
# Uninstall.bat deletes after this script has ended.
$self = @("uninstall.ps1", "uninstall.bat")
if (Test-Path -LiteralPath $Mod -PathType Container) {
    foreach ($item in @(Get-ChildItem -LiteralPath $Mod -Force)) {
        $leaf = $item.Name.ToLowerInvariant()
        if ($self -contains $leaf) { continue }
        if ($leaf -eq "backups" -and $keepBackups) { continue }
        Remove-One $item.FullName
    }
}

Write-Host ""
if ($script:Failed.Count -gt 0) {
    Write-Host "Some files could not be removed (see above). Close the game and the launcher, then run Uninstall.bat again."
    exit 4
}
Write-Host "Stranded Together is removed. Starting the game from Steam runs it unmodded."
if ($keepBackups) {
    Write-Host "Your save backups are kept in $backups"
    Write-Host "(copies of your saves from before each co-op session you hosted). Delete that folder when you no longer need it."
}
Write-Host "Your saves were not touched. Fragile's textures, if you extracted them, stay in Documents\Stranded Together\Textures."
exit 0
