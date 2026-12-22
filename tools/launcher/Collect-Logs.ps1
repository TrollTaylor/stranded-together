<#
.SYNOPSIS
  Stranded Together: collect the co-op logs into one redacted zip (for when the launcher does not start).

.DESCRIPTION
  Shipped as stranded_together\Collect-Logs.ps1 next to Collect-Logs.bat (double-click that one). It writes
  stranded-together-logs-<host|guest|local|none>-<yyyyMMdd-HHmmss>.zip on the Desktop (Documents when there is no
  Desktop; -OutputDirectory overrides both) with the same files as the launcher's Tools > Collect logs
  (native/launcher/core/core_install.hpp CollectLogs; docs/launcher.md "Collect logs"):

    mod\                 stranded_together.log and its rotated .prev / .prev2 / .prev3 logs, session.ini,
                         session.last.ini, link-status.json, session-record.json, package.json,
                         launcher-settings.json, join-request.txt, sandbox-*.txt, launcher.log, launcher.old.log
    instances\host\, instances\guest\   the same for the Local test's two games
    instances\split-guest\              the same for split screen's player 2
    <folder>\crash\      the mod's minidump notes (crash-*.txt); the dumps only with -IncludeDumps
    game\                the game's error.txt and settings.cfg
    manifest.txt         installed mod files: size, SHA-256, package.json's value
    saves.txt            the guest sandbox's save list (names and sizes only)
    summary.txt          role, versions, Windows, GPU, Steam running, included and missing files

  Every text file is redacted before it goes into the zip: SteamIDs (7656119XXXXXX + the last 4 digits), Steam
  account numbers (userdata\<n>, DeathStrandingDC\<n>, "Steam account <n>"), X:\Users\<name>, the Windows user name, join codes (DST1-...), secrets, public IPv4
  addresses (a.b.x.x) and e-mail addresses. Minidumps are binary (they may hold identifiers): listed always,
  packed only with -IncludeDumps.

  Windows PowerShell 5.1 compatible, ASCII only, CRLF line endings (5.1 reads a BOM-less script as ANSI).

.PARAMETER GameDir
  The DEATH STRANDING DIRECTOR'S CUT folder (default: the folder above this script's stranded_together folder).
.PARAMETER OutputDirectory
  Where the zip goes (default: your Desktop, else Documents).
.PARAMETER IncludeDumps
  Also pack the newest 3 minidumps (they may contain identifiers).
.PARAMETER NoExplorer
  Do not open Explorer on the zip afterwards (tests).
#>
[CmdletBinding()]
param(
    [string]$GameDir = "",
    [string]$OutputDirectory = "",
    [switch]$IncludeDumps,
    [switch]$NoExplorer
)
$ErrorActionPreference = "Stop"
Set-StrictMode -Version 2

if (-not $GameDir) { $GameDir = Split-Path -Parent $PSScriptRoot }
$GameDir = [IO.Path]::GetFullPath($GameDir)
$Mod = Join-Path $GameDir "stranded_together"
if (-not (Test-Path -LiteralPath $Mod -PathType Container)) {
    Write-Host "There is no stranded_together folder in $GameDir. Run this from the game folder's stranded_together folder."
    exit 1
}

# ---- redaction (the launcher's Redact + RedactWords; native/launcher/core/core_text.cpp) ----------------------------
$script:UserWords = @()
foreach ($w in @($env:USERNAME, (Split-Path -Leaf $env:USERPROFILE))) {
    if ($w -and $w.Length -ge 3 -and ($script:UserWords -notcontains $w)) { $script:UserWords += $w }
}

function Test-SteamRun([string]$Digits) {
    if ($Digits.StartsWith("7656119")) { return $true }
    if ($Digits[0] -eq '0') { return $false }
    $id = [UInt64]::Parse($Digits)
    return (($id -shr 32) -eq 0x01100001) -and (($id -band 0xFFFFFFFF) -ne 0)
}

function Test-ShownIpv4([int[]]$o) {
    if ($o[0] -eq 127 -or $o[0] -eq 10 -or $o[0] -eq 26) { return $true }
    if ($o[0] -eq 172 -and $o[1] -ge 16 -and $o[1] -le 31) { return $true }
    if ($o[0] -eq 192 -and $o[1] -eq 168) { return $true }
    if ($o[0] -eq 100 -and $o[1] -ge 64 -and $o[1] -le 127) { return $true }
    if ($o[0] -eq 0 -and $o[1] -eq 0 -and $o[2] -eq 0 -and $o[3] -eq 0) { return $true }
    return $false
}

function Hide-Sensitive([string]$Text) {
    if (-not $Text) { return $Text }
    # SteamID64s: the first 7 and the last 4 digits stay
    $t = [regex]::Replace($Text, '(?<!\d)\d{17}(?!\d)', {
            param($m)
            if (Test-SteamRun $m.Value) { return $m.Value.Substring(0, 7) + "XXXXXX" + $m.Value.Substring(13) }
            return $m.Value
        })
    # Steam userdata\<account>
    $t = [regex]::Replace($t, '(?i)(userdata[\\/]+)\d+', '$1<account>')
    # the 32-bit Steam account number (the SteamID3) in the game's save folder and in the mod log's lines
    $t = [regex]::Replace($t, '(?i)(DeathStrandingDC[\\/]+)\d+', '$1<account>')
    $t = [regex]::Replace($t, '(?i)(Steam account |\(account )\d+', '$1<account>')
    # X:\Users\<name>
    $t = [regex]::Replace($t, '(?i)\b([A-Za-z]:[\\/]+Users[\\/]+)[^\\/\r\n"'';]+', '$1<user>')
    # e-mail addresses
    $t = [regex]::Replace($t, '[A-Za-z0-9_.%+-]+@[A-Za-z0-9-]+(\.[A-Za-z0-9-]+)*\.[A-Za-z]{2,}', '<email>')
    # join codes, invite strings, secrets
    # (the launcher's rule: DST1, 22 code characters with blanks or dashes between, an optional @host;
    #  the mod log's rule: DST1 and a token of code characters, dashes and '@' holding at least 5 code characters)
    $t = [regex]::Replace($t, '(?i)DST1[ \t-]*(?:[A-Za-z0-9][ \t-]*){21}[A-Za-z0-9](?:[ \t-]*@[^\s"]+)?', 'DST1-<redacted>')
    $t = [regex]::Replace($t, '(?i)(?<![A-Za-z0-9])DST1(?=(?:[@-]*[A-Za-z0-9]){5})[A-Za-z0-9@-]+', 'DST1-<redacted>')
    $t = [regex]::Replace($t, '\+stranded_join\s+\S+', '+stranded_join <redacted>')
    $t = [regex]::Replace($t, '(?<![A-Za-z0-9_])secret=[^\s;"]+', 'secret=<redacted>')
    # the launcher-settings.json form ("host_secret": "..."), as the launcher's own Redact does
    $t = [regex]::Replace($t, '(?i)(secret"\s*:\s*")[^"\r\n]+(")', '$1<redacted>$2')
    # public IPv4 addresses anywhere: a.b.x.x
    $t = [regex]::Replace($t, '(?<![\d.])(\d{1,3})\.(\d{1,3})\.(\d{1,3})\.(\d{1,3})(?![\d.])', {
            param($m)
            $o = @([int]$m.Groups[1].Value, [int]$m.Groups[2].Value, [int]$m.Groups[3].Value, [int]$m.Groups[4].Value)
            foreach ($x in $o) { if ($x -gt 255) { return $m.Value } }
            if (Test-ShownIpv4 $o) { return $m.Value }
            return "$($o[0]).$($o[1]).x.x"
        })
    # the Windows user name, whole words
    foreach ($w in $script:UserWords) {
        $t = [regex]::Replace($t, '(?i)(?<![A-Za-z0-9_])' + [regex]::Escape($w) + '(?![A-Za-z0-9_])', '<user>')
    }
    return $t
}

# ---- reading (shared: the game may still run) --------------------------------------------------------------------
function Read-Tail([string]$Path, [long]$Max) {
    $fs = New-Object IO.FileStream($Path, [IO.FileMode]::Open, [IO.FileAccess]::Read, ([IO.FileShare]::ReadWrite -bor [IO.FileShare]::Delete))
    try {
        $len = $fs.Length
        $start = [Math]::Max([long]0, $len - $Max)
        [void]$fs.Seek($start, [IO.SeekOrigin]::Begin)
        $buf = New-Object byte[] ($len - $start)
        $read = 0
        while ($read -lt $buf.Length) {
            $n = $fs.Read($buf, $read, $buf.Length - $read)
            if ($n -le 0) { break }
            $read += $n
        }
        $text = [Text.Encoding]::UTF8.GetString($buf, 0, $read)
        if ($start -gt 0) {
            $nl = $text.IndexOf("`n")
            if ($nl -ge 0) { $text = $text.Substring($nl + 1) }
            $text = "[... $start earlier bytes omitted ...]`r`n" + $text
        }
        return $text
    } finally { $fs.Dispose() }
}

# ---- the zip -----------------------------------------------------------------------------------------------------
Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem

function Get-Role {
    $best = [DateTime]::MinValue; $role = ""
    foreach ($n in @("session.ini", "session.last.ini")) {
        $p = Join-Path $Mod $n
        if (Test-Path -LiteralPath $p -PathType Leaf) {
            $t = (Get-Item -LiteralPath $p).LastWriteTimeUtc
            if ($t -gt $best) {
                $best = $t
                $role = ""
                $split = $false
                foreach ($line in [IO.File]::ReadAllLines($p)) {
                    if ($line.Trim() -match '^role=(.*)$') { $role = $Matches[1].Trim() }
                    if ($line.Trim() -match '^split_player=') { $split = $true }
                }
                if ($split) { $role = "split" }
            }
        }
    }
    $local = [DateTime]::MinValue
    foreach ($who in @("host", "guest")) {
        foreach ($n in @("session.ini", "session.last.ini")) {
            $p = Join-Path $Mod "instances\$who\$n"
            if (Test-Path -LiteralPath $p -PathType Leaf) { $t = (Get-Item -LiteralPath $p).LastWriteTimeUtc; if ($t -gt $local) { $local = $t } }
        }
    }
    if ($local -gt $best) { return "local" }
    if ($role -eq "host" -or $role -eq "split") { return $role }
    if ($role -eq "guest" -or $role -eq "join") { return "guest" }
    if ($role -eq "echo" -or $role -eq "solo") { return "solo" }
    return "none"
}

$role = Get-Role
$stamp = (Get-Date).ToString("yyyyMMdd-HHmmss")
$folder = "stranded-together-logs-$role-$stamp"
if (-not $OutputDirectory) {
    $OutputDirectory = [Environment]::GetFolderPath("Desktop")
    if (-not $OutputDirectory -or -not (Test-Path -LiteralPath $OutputDirectory -PathType Container)) { $OutputDirectory = [Environment]::GetFolderPath("MyDocuments") }
}
if (-not $OutputDirectory -or -not (Test-Path -LiteralPath $OutputDirectory -PathType Container)) {
    Write-Host "Neither your Desktop nor your Documents folder was found. Pass -OutputDirectory <folder>."
    exit 1
}
$zipPath = Join-Path $OutputDirectory "$folder.zip"
$k = 1
while (Test-Path -LiteralPath $zipPath) { $zipPath = Join-Path $OutputDirectory "$folder-$k.zip"; $k++ }

$included = New-Object Collections.Generic.List[string]
$missing = New-Object Collections.Generic.List[string]
$dumpRows = New-Object Collections.Generic.List[object]
$utf8 = New-Object Text.UTF8Encoding($false)
$zip = [IO.Compression.ZipFile]::Open($zipPath, [IO.Compression.ZipArchiveMode]::Create)

function Add-Bytes([string]$Name, [byte[]]$Bytes) {
    $e = $zip.CreateEntry("$folder/$Name", [IO.Compression.CompressionLevel]::Optimal)
    $s = $e.Open()
    try { $s.Write($Bytes, 0, $Bytes.Length) } finally { $s.Dispose() }
    $included.Add($Name)
}
function Add-Text([string]$Name, [string]$Text) { Add-Bytes $Name ($utf8.GetBytes((Hide-Sensitive $Text))) }
function Add-File([string]$Name, [string]$Path, [long]$Max, [bool]$Expected) {
    if ($Path -like '*mule_ride_lib*') { return $false }
    if (-not (Test-Path -LiteralPath $Path -PathType Leaf)) {
        if ($Expected) { $missing.Add($Name) }
        return $false
    }
    Add-Text $Name (Read-Tail $Path $Max)
    return $true
}

try {
    $folders = @(@{ Name = "mod"; Dir = $Mod })
    foreach ($who in @("host", "guest", "split-guest")) {
        $d = Join-Path $Mod "instances\$who"
        if (Test-Path -LiteralPath $d -PathType Container) { $folders += @{ Name = "instances/$who"; Dir = $d } }
    }
    $peers = ""
    foreach ($f in $folders) {
        $main = $f.Name -eq "mod"
        $logs = @("stranded_together.log", "stranded_together.prev.log", "stranded_together.prev2.log", "stranded_together.prev3.log")
        for ($i = 0; $i -lt $logs.Count; $i++) {
            $p = Join-Path $f.Dir $logs[$i]
            $max = 4MB; if ($i -eq 0) { $max = 8MB }
            if ((Add-File "$($f.Name)/$($logs[$i])" $p $max ($i -eq 0)) -and $i -eq 0) {
                $lines = @((Read-Tail $p 8MB) -split "`r?`n" | Where-Object { $_ -like '*`[session`] peer:*' } | Select-Object -Last 6)
                if ($lines.Count -gt 0) { $peers += "  $($f.Name):`r`n" + (($lines | ForEach-Object { "    $_" }) -join "`r`n") + "`r`n" }
            }
        }
        [void](Add-File "$($f.Name)/session.ini" (Join-Path $f.Dir "session.ini") 256KB $false)
        [void](Add-File "$($f.Name)/session.last.ini" (Join-Path $f.Dir "session.last.ini") 256KB $main)
        [void](Add-File "$($f.Name)/link-status.json" (Join-Path $f.Dir "link-status.json") 1MB $main)
        foreach ($n in @("sandbox-refused.txt", "sandbox-active.txt")) { [void](Add-File "$($f.Name)/$n" (Join-Path $f.Dir $n) 64KB $false) }
        if ($main) {
            [void](Add-File "mod/session-record.json" (Join-Path $Mod "session-record.json") 1MB $false)
            [void](Add-File "mod/package.json" (Join-Path $Mod "package.json") 64KB $true)
            [void](Add-File "mod/launcher-settings.json" (Join-Path $Mod "launcher-settings.json") 256KB $false)
            [void](Add-File "mod/join-request.txt" (Join-Path $Mod "join-request.txt") 16KB $false)
            [void](Add-File "mod/launcher.log" (Join-Path $Mod "launcher.log") 2MB $true)
            [void](Add-File "mod/launcher.old.log" (Join-Path $Mod "launcher.old.log") 2MB $false)
        }
        $crash = Join-Path $f.Dir "crash"
        if (Test-Path -LiteralPath $crash -PathType Container) {
            foreach ($c in @(Get-ChildItem -LiteralPath $crash -File)) {
                if ($c.Name -like "crash-*.txt") { [void](Add-File "$($f.Name)/crash/$($c.Name)" $c.FullName 64KB $false) }
                elseif ($c.Name -match '^crash-\d{8}-\d{6}-\d+(-test)?\.dmp$') { $dumpRows.Add([pscustomobject]@{ Name = "$($f.Name)/crash/$($c.Name)"; Item = $c }) }
            }
        }
    }
    [void](Add-File "game/error.txt" (Join-Path $GameDir "error.txt") 1MB $false)
    [void](Add-File "game/settings.cfg" (Join-Path $GameDir "settings.cfg") 256KB $false)
    foreach ($c in @(Get-ChildItem -LiteralPath $GameDir -File -Filter "*.dmp" -ErrorAction SilentlyContinue)) {
        $dumpRows.Add([pscustomobject]@{ Name = "game/$($c.Name)"; Item = $c })
    }
    $dumpsPacked = $false
    if ($IncludeDumps) {
        $total = 0
        foreach ($d in @($dumpRows | Sort-Object { $_.Item.LastWriteTimeUtc } -Descending | Select-Object -First 3)) {
            if ($total + $d.Item.Length -gt 256MB) { continue }
            $total += $d.Item.Length
            Add-Bytes $d.Name ([IO.File]::ReadAllBytes($d.Item.FullName))
            $dumpsPacked = $true
        }
    }

    # manifest.txt
    $pkg = $null
    $pkgPath = Join-Path $Mod "package.json"
    if (Test-Path -LiteralPath $pkgPath -PathType Leaf) { try { $pkg = Get-Content -Raw -LiteralPath $pkgPath | ConvertFrom-Json } catch { $pkg = $null } }
    $expected = @{}
    if ($pkg -and ($pkg.PSObject.Properties.Name -contains "files")) { foreach ($f in @($pkg.files)) { $expected[$f.path.ToLowerInvariant()] = $f.sha256.ToUpperInvariant() } }
    $installHashes = @{ "ds.exe" = "9D5306D7EB2F5D3135C63ACCC3E74B8F9B029F9D76112A6AAE4A38FDBB4EDD2B"; "steam_api64.dll" = "F1EB582E607A1E43CDB1654BFB7CB29AD46F6728B3FB89A14F7727E0E8DAAB69" }
    $m = "Installed files (size, SHA-256, package.json's SHA-256, match)`r`n"
    if ($pkg) { $m += "package.json: version $($pkg.version) build $($pkg.build_id)`r`n" } else { $m += "package.json: absent or unreadable`r`n" }
    $rows = @(@("winhttp.dll", (Join-Path $GameDir "winhttp.dll"), "winhttp.dll"), @("winhttp.dll.disabled", (Join-Path $GameDir "winhttp.dll.disabled"), "winhttp.dll"),
        @("StrandedTogether.exe", (Join-Path $GameDir "StrandedTogether.exe"), "strandedtogether.exe"))
    foreach ($c in @(Get-ChildItem -LiteralPath $Mod -File)) {
        $rel = "stranded_together/$($c.Name)"
        if ($expected.ContainsKey($rel.ToLowerInvariant()) -or $c.Name -eq "package.json") { $rows += , @($rel, $c.FullName, $rel.ToLowerInvariant()) }
    }
    $rows += , @("ds.exe", (Join-Path $GameDir "ds.exe"), "*ds.exe")
    $rows += , @("steam_api64.dll", (Join-Path $GameDir "steam_api64.dll"), "*steam_api64.dll")
    foreach ($r in $rows) {
        if (-not (Test-Path -LiteralPath $r[1] -PathType Leaf)) { $m += "$($r[0]): absent`r`n"; continue }
        $hash = (Get-FileHash -LiteralPath $r[1] -Algorithm SHA256).Hash.ToUpperInvariant()
        $size = (Get-Item -LiteralPath $r[1]).Length
        $want = ""
        if ($r[2].StartsWith("*")) { $want = $installHashes[$r[2].Substring(1)] } elseif ($expected.ContainsKey($r[2])) { $want = $expected[$r[2]] }
        $state = if (-not $want) { "not listed" } elseif ($want -eq $hash) { "matches" } else { "DIFFERS" }
        $wantText = if ($want) { $want } else { "-" }
        $m += "$($r[0]): $size bytes, $hash, expected $wantText, $state`r`n"
    }
    Add-Text "manifest.txt" $m

    # saves.txt
    $s = "The launcher's test and guest save copies (stranded_together\sandbox): names and sizes only, no save is collected.`r`n"
    $sandbox = Join-Path $Mod "sandbox"
    $listed = 0
    if (Test-Path -LiteralPath $sandbox -PathType Container) {
        foreach ($f in @(Get-ChildItem -LiteralPath $sandbox -File -Recurse -ErrorAction SilentlyContinue | Select-Object -First 2000)) {
            $s += "  sandbox/" + $f.FullName.Substring($sandbox.Length + 1).Replace('\', '/') + "  $($f.Length)`r`n"
            $listed++
        }
    }
    if ($listed -eq 0) { $s += "  (none)`r`n" }
    Add-Text "saves.txt" $s

    # summary.txt
    $os = Get-ItemProperty "HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion" -ErrorAction SilentlyContinue
    $gpu = "unknown"
    try { $gpu = (@(Get-CimInstance Win32_VideoController -ErrorAction Stop | ForEach-Object { $_.Name }) -join "; ") } catch { $gpu = "unknown" }
    $steam = @(Get-Process -Name steam -ErrorAction SilentlyContinue).Count -gt 0
    $sum = "Stranded Together logs ($role, $stamp)`r`n"
    $sum += "Collected by Collect-Logs.ps1 (PowerShell $($PSVersionTable.PSVersion)), not by the launcher`r`n"
    if ($os) {
        # DisplayVersion exists only from Windows 10 20H2 on (UBR may be missing too): StrictMode throws on a missing property
        $dv = if ($os.PSObject.Properties['DisplayVersion']) { $os.DisplayVersion } elseif ($os.PSObject.Properties['ReleaseId']) { $os.ReleaseId } else { '' }
        $ubr = if ($os.PSObject.Properties['UBR']) { ".$($os.UBR)" } else { '' }
        $pn = if ($os.PSObject.Properties['ProductName']) { $os.ProductName } else { '' }
        $cb = if ($os.PSObject.Properties['CurrentBuild']) { $os.CurrentBuild } else { '' }
        $sum += "Windows $pn $dv build $cb$ubr`r`n"
    } else { $sum += "Windows $([Environment]::OSVersion.VersionString)`r`n" }
    $sum += "GPU $gpu`r`n"
    $sum += "Steam running $(if ($steam) { 'yes' } else { 'no' })`r`n"
    if ($pkg) { $sum += "package $($pkg.version) ($($pkg.build_id))`r`n" } else { $sum += "package none`r`n" }
    if ($peers) { $sum += "partner (the mod logs' '[session] peer' lines):`r`n$peers" } else { $sum += "partner: no '[session] peer' line in the mod logs`r`n" }
    $sum += "minidumps found: $($dumpRows.Count)"
    if ($dumpRows.Count -gt 0) { if ($IncludeDumps) { $sum += " (the newest packed: they may contain identifiers)" } else { $sum += " (listed only: run with -IncludeDumps to send them)" } }
    $sum += "`r`n"
    foreach ($d in $dumpRows) { $sum += "  $($d.Name) ($([math]::Ceiling($d.Item.Length / 1KB)) KB)`r`n" }
    $sum += "included ($($included.Count + 1)):`r`n"
    foreach ($i in $included) { $sum += "  $i`r`n" }
    $sum += "  summary.txt`r`nmissing ($($missing.Count)):`r`n"
    foreach ($i in $missing) { $sum += "  $i`r`n" }
    Add-Text "summary.txt" $sum
} finally {
    $zip.Dispose()
}

Write-Host ""
Write-Host "Saved: $zipPath"
Write-Host "Send this file to the person you test with. Join codes, Steam IDs, addresses and your user name were removed."
if ($dumpRows.Count -gt 0 -and -not $IncludeDumps) { Write-Host "$($dumpRows.Count) crash dump(s) were listed but not packed (Collect-Logs.bat -IncludeDumps packs them)." }
if (-not $NoExplorer) { Start-Process explorer.exe -ArgumentList "/select,`"$zipPath`"" }
exit 0
