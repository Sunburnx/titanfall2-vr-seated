# Starts Titanfall 2 VR with the mouse and keyboard layer. The normal "Titanfall 2 VR" shortcut is not affected:
# the layer is only switched on for this one start, and the helper scripts are taken out again when the game closes.
param([switch]$Check,   # shows what would be started, without starting it
    [switch]$Sim,        # developer test run with the stand-in headset from the sim folder (not part of the download)
    [string]$GamePath,   # the Titanfall 2 folder, if it is not found by itself (or put it in game-path.txt next to this file)
    [switch]$Shortcut)   # puts a "Titanfall 2 VR - Seated" shortcut on the desktop that starts this file
$ErrorActionPreference = 'Stop'
$layer = 'XR_APILAYER_LOCAL_titanfall2_kbm'

function Show-Problem($text) {
    if ($Check) { Write-Output "PROBLEM: $text"; return }
    Add-Type -AssemblyName System.Windows.Forms
    [void][System.Windows.Forms.MessageBox]::Show($text, 'Titanfall 2 VR - mouse and keyboard')
}

# the Titanfall 2 folder that CircuitLord's installer put Titanfall2VRLauncher.exe into
function Find-Game {
    if ($GamePath) { return $GamePath.Trim('"') }
    $saved = "$PSScriptRoot\game-path.txt"
    if (Test-Path -LiteralPath $saved) { return (Get-Content -LiteralPath $saved -TotalCount 1).Trim().Trim('"') }
    $places = @()
    $steam = (Get-ItemProperty 'HKCU:\Software\Valve\Steam' -ErrorAction SilentlyContinue).SteamPath
    if ($steam) {
        $places += Join-Path $steam 'steamapps\common\Titanfall2'
        $vdf = Join-Path $steam 'steamapps\libraryfolders.vdf'
        if (Test-Path -LiteralPath $vdf) {
            $places += [regex]::Matches((Get-Content -LiteralPath $vdf -Raw), '"path"\s+"([^"]+)"') |
                ForEach-Object { Join-Path $_.Groups[1].Value.Replace('\\', '\') 'steamapps\common\Titanfall2' }
        }
    }
    foreach ($key in 'HKLM:\SOFTWARE\Respawn\Titanfall2', 'HKLM:\SOFTWARE\WOW6432Node\Respawn\Titanfall2') {
        $dir = (Get-ItemProperty $key -ErrorAction SilentlyContinue).'Install Dir'
        if ($dir) { $places += $dir }
    }
    $places += 'C:\Program Files\EA Games\Titanfall2', 'C:\Program Files (x86)\Origin Games\Titanfall2'
    foreach ($p in $places) { if (Test-Path -LiteralPath (Join-Path $p 'Titanfall2VRLauncher.exe')) { return $p.TrimEnd('\') } }
    return $null
}
$game = Find-Game
if (-not $game) {
    Show-Problem "Titanfall 2 VR was not found.`nInstall it with CircuitLord's VR Mod Installer first, or write the Titanfall 2 folder into`n$PSScriptRoot\game-path.txt"
    exit 1
}
$mod = "$game\TF2VR\mods\KBM.VR"
if ($Shortcut) {
    $file = Join-Path ([Environment]::GetFolderPath('Desktop')) 'Titanfall 2 VR - Seated.lnk'
    $link = (New-Object -ComObject WScript.Shell).CreateShortcut($file)
    $link.TargetPath = "$env:SystemRoot\System32\WindowsPowerShell\v1.0\powershell.exe"
    $link.Arguments = "-NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File `"$PSCommandPath`""
    $link.WorkingDirectory = $PSScriptRoot
    if (Test-Path -LiteralPath "$game\Titanfall2.exe") { $link.IconLocation = "$game\Titanfall2.exe,0" }
    $link.Description = 'Titanfall 2 VR, seated, with mouse and keyboard'
    $link.Save()
    Write-Output "Shortcut made: $file"
    return
}
function Get-Game { Get-Process -Name Titanfall2VRLauncher, Titanfall2 -ErrorAction SilentlyContinue }
function Remove-Companion { if (Test-Path -LiteralPath $mod) { Remove-Item -LiteralPath $mod -Recurse -Force } }

# The mod's prompts name controller buttons. These copies of its current texts name the keys instead and go along with the helper.
function Add-KeyPrompts {
    $cockpit = "$game\TF2VR\mods\Titanfall2VR.Cockpit\mod"
    $english = [IO.File]::ReadAllText("$cockpit\resource\tf2vr_english.txt", [Text.Encoding]::Unicode)
    $words = [ordered]@{
        '%use%' = 'E'; '%weaponPickup%' = 'X'; '%melee%' = 'F'; '%$vgui/fonts/buttons/stick_left_move%' = 'W'
        'left A' = 'E'; 'left X' = 'E'; 'right A' = 'E'; 'Hold trigger to skip' = 'Hold the left mouse button to skip'
        'release the left trigger' = 'release the middle mouse button'; 'Hold the trigger' = 'Hold the left mouse button'
        'swipe forward' = 'middle mouse button'; 'swipe up' = 'Q'; 'swipe down' = 'G'
    }
    $tokens = foreach ($m in [regex]::Matches($english, '(?m)^\s*"([A-Z0-9_]+)"\s+"([^"]*)"')) {
        $text = $m.Groups[2].Value.Replace('Swipe', 'swipe')
        foreach ($w in $words.Keys) { $text = $text.Replace($w, $words[$w]) }
        if ($text -cne $m.Groups[2].Value) { "        `"$($m.Groups[1].Value)`" `"$text`"" }
    }
    New-Item -ItemType Directory -Force "$mod\mod\resource" | Out-Null
    [IO.File]::WriteAllText("$mod\mod\resource\kbm_vr_english.txt", "`"lang`"`r`n{`r`n    `"Language`" `"English`"`r`n    `"Tokens`"`r`n    {`r`n$($tokens -join "`r`n")`r`n    }`r`n}`r`n", [Text.Encoding]::Unicode)

    $scripts = @(
        @('tf2vr_prompts.nut', '(string function TF2VR_PromptText\([^)]*\)\s*\{)', "`$1`n`tstring keys = KbmVR_PromptText( hint )`n`tif ( keys != `"-`" )`n`t`treturn keys`n"),
        @('tf2vr_prompts.nut', '(int function TF2VR_PromptGesture\([^)]*\)\s*\{)', "`$1`n`tif ( KbmVR_PromptText( hint ) != `"-`" )   // no pictures of hand movements`n`t`treturn -1`n"),
        @('tf2vr_prompts.nut', 'return slot == -1 \? key : [^\n]*', 'return slot == -1 ? key : [ "Q", "MMB", "G", "V" ][slot]'),
        @('tf2vr_dialogue.nut', 'tops = \[[^\]]*\]', 'tops = [ "Up arrow", "Up arrow", "Up arrow" ]'),
        @('tf2vr_dialogue.nut', 'bottoms = \[[^\]]*\]', 'bottoms = [ "Down arrow", "Down arrow", "Down arrow" ]'))
    $new = @{}
    foreach ($s in $scripts) {
        if (-not $new[$s[0]]) { $new[$s[0]] = [IO.File]::ReadAllText("$cockpit\scripts\vscripts\$($s[0])") }
        $changed = [regex]::Replace($new[$s[0]], $s[1], $s[2])
        if ($changed -ceq $new[$s[0]]) { throw "the mod's $($s[0]) has changed" }
        $new[$s[0]] = $changed
    }
    foreach ($file in $new.Keys) { [IO.File]::WriteAllText("$mod\mod\scripts\vscripts\$file", $new[$file]) }
}

# The Archer's sight screen flipped out in every animation, so it can be aimed without a hand to open it.
# Made at each start from the mod's own model on this PC (the model is the mod's, so it is not part of this download).
function New-ArcherModel {
    $part = 'mod\models\weapons\shoulder_rocket_sram\ptpov_law.mdl'
    $d = [IO.File]::ReadAllBytes("$game\TF2VR\mods\Titanfall2VR.Cockpit\$part")
    $Int = { param($o) [BitConverter]::ToInt32($d, $o) }
    $Str = { param($o) $e = [Array]::IndexOf($d, [byte]0, $o); [Text.Encoding]::GetEncoding(28591).GetString($d, $o, $e - $o) }
    $h = 0..11 | ForEach-Object { & $Int (156 + 4 * $_) }
    $bone = @{}
    for ($i = 0; $i -lt $h[1]; $i++) {   # the two bones of the sight
        $b = $h[2] + 244 * $i
        if ((& $Str ($b + (& $Int $b))) -in 'def_c_sightRear_sight', 'def_c_sightRear_screen') {
            $bone[$i] = 0..3 | ForEach-Object { [double][BitConverter]::ToSingle($d, $b + 44 + 4 * $_) }
        }
    }
    if ($bone.Count -ne 2) { throw "the mod's Archer model has changed" }
    $pack = {   # a quaternion as 3 x 21 bits and a sign
        param($q)
        if ([Math]::Abs($q[3]) -gt 1) { throw "the mod's Archer model has changed" }
        [uint64]$r = 0
        for ($k = 0; $k -lt 3; $k++) {
            $v = [Math]::Round($q[$k] * 1048576.5 + 1048576, [MidpointRounding]::ToEven)
            $r = $r -bor ([uint64][Math]::Max(0, [Math]::Min(0x1fffff, $v)) -shl (21 * $k))
        }
        if ($q[3] -lt 0) { $r = $r -bor ([uint64]1 -shl 63) }
        [BitConverter]::GetBytes($r)
    }
    $count = 0
    for ($i = 0; $i -lt $h[7]; $i++) {   # every animation: the sight bones held at their rest pose
        $o = $h[8] + 92 * $i
        $frames = & $Int ($o + 16); $sec = & $Int ($o + 52); $sf = & $Int ($o + 56)
        $heads = if (-not $sec) { , ($o + (& $Int ($o + 32))) } else { 0..([Math]::Floor($frames / $sf) + 1) | ForEach-Object { $o + (& $Int ($o + $sec + 4 * $_)) } }
        foreach ($a in $heads) {
            for ($n = 0; $n -lt 90; $n++) {
                $b = $d[$a + 4]; $f = $d[$a + 5]; $nx = & $Int ($a + 28)
                if ($b -eq 255) { break }
                if ($bone.ContainsKey([int]$b)) {
                    $d[$a + 5] = $f -bor 4
                    $q = if ($f -band 1) { 0, 0, 0, 1 } else { $bone[[int]$b] }
                    [Array]::Copy((& $pack $q), 0, $d, $a + 8, 8); $count++
                }
                if ($nx -le 0) { break }
                $a += $nx
            }
        }
    }
    if ($count -eq 0) { throw "the mod's Archer model has changed" }
    New-Item -ItemType Directory -Force (Split-Path "$mod\$part") | Out-Null
    [IO.File]::WriteAllBytes("$mod\$part", $d)
}

# With the mod's "Toggle" grip a lost click leaves the virtual hands the wrong way round, so it is "Hold" while this runs.
$profileFile = "$env:LOCALAPPDATA\Respawn\Titanfall2_VR\profile\profile.cfg"; $wasToggle = "$PSScriptRoot\bin\grip-was-toggle.txt"
function Set-Grip([string]$from, [string]$to) {
    if (-not (Test-Path -LiteralPath $profileFile)) { return $false }
    $text = [IO.File]::ReadAllText($profileFile); $new = $text.Replace("tf2vr_toggle_grip `"$from`"", "tf2vr_toggle_grip `"$to`"")
    if ($new -ceq $text) { return $false }
    [IO.File]::WriteAllText($profileFile, $new); return $true
}
function Restore-Grip { if (Test-Path -LiteralPath $wasToggle) { [void](Set-Grip '0' '1'); Remove-Item -LiteralPath $wasToggle } }

try {
    if (Get-Game) { Show-Problem 'Titanfall 2 is already running. Close it first.'; exit 1 }
    foreach ($file in "$game\TF2VR\tools\crash_monitor.exe", "$game\TF2VR\tools\launch.json", "$game\Titanfall2VRLauncher.exe", "$PSScriptRoot\bin\kbm-vr-layer.dll") {
        if (-not (Test-Path -LiteralPath $file)) { Show-Problem "Missing file:`n$file"; exit 1 }
    }
    Remove-Companion
    Copy-Item -LiteralPath "$PSScriptRoot\companion\KBM.VR" -Destination "$game\TF2VR\mods" -Recurse
    if (Select-String -LiteralPath "$PSScriptRoot\bin\kbm-vr.ini" -Pattern '^\s*recoil\s*=\s*1' -Quiet) {   # the guns' own recoil then, but the endless ammo stays
        foreach ($f in Get-ChildItem -Path "$mod\keyvalues\scripts\weapons\mp_weapon_*") {
            $keep = Get-Content -LiteralPath $f.FullName | Where-Object { $_ -notmatch '^\s*"(viewkick|viewmodel_shake|sway|recoil|viewpunch|bob|fire_anim)' }
            Set-Content -LiteralPath $f.FullName -Value $keep
        }
    }
    try { New-ArcherModel }
    catch {   # the Archer then needs its screen opened by hand (F8), everything else works
        if ($Check -or $Sim) { Write-Output "PROBLEM with the Archer: $($_.Exception.Message)" }
    }
    try { Add-KeyPrompts }
    catch {   # play with the controller names then
        if ($Check -or $Sim) { Write-Output "PROBLEM with the prompts: $($_.Exception.Message)" }
        Get-ChildItem -Path "$mod\mod\resource\*", "$mod\mod\scripts\vscripts\tf2vr_*" -ErrorAction SilentlyContinue | Remove-Item -Force
        [IO.File]::WriteAllText("$mod\mod.json", ([IO.File]::ReadAllText("$mod\mod.json") -replace '\s*"Localisation"[^\n]*', ''))
    }

    if ($Sim) {
        Copy-Item -Path "$PSScriptRoot\sim\companion-extra\*" -Destination "$mod\mod\scripts\vscripts"
        $json = Get-Content -LiteralPath "$mod\mod.json" -Raw | ConvertFrom-Json
        $json.Scripts += [pscustomobject]@{ Path = 'kbm_vr_sim.nut'; RunOn = 'UI'; UICallback = @{ After = 'KbmVR_SimInit' } }
        $json.Scripts += [pscustomobject]@{ Path = 'kbm_vr_sim_cl.gnut'; RunOn = 'CLIENT && SP'; ClientCallback = @{ After = 'KbmVR_SimClInit' } }
        [IO.File]::WriteAllText("$mod\mod.json", ($json | ConvertTo-Json -Depth 6))
    }

    # same start as the mod's own installer uses
    $launch = Get-Content -LiteralPath "$game\TF2VR\tools\launch.json" -Raw | ConvertFrom-Json
    $list = @($launch.arguments) + @($launch.vrArguments) | ForEach-Object {
        $_.Replace('{profile}', 'TF2VR').Replace('{width}', '1280').Replace('{height}', '720').Replace('{sound}', '1')
    }
    $line = "`"$game\TF2VR`" `"$game\Titanfall2VRLauncher.exe`" " + ($list -join ' ')

    Get-ChildItem Env: | Where-Object { $_.Name -like 'TF2VR_*' -or $_.Name -in 'VR_PATHREG_OVERRIDE', 'VR_CONFIG_PATH', 'VR_LOG_PATH', 'XR_RUNTIME_JSON' } |
        ForEach-Object { Remove-Item -LiteralPath "Env:$($_.Name)" }
    $env:TF2VR_OPENXR = '1'
    $env:XR_API_LAYER_PATH = "$PSScriptRoot\bin"
    $env:XR_ENABLE_API_LAYERS = $layer
    if ($Sim) { $env:XR_RUNTIME_JSON = "$PSScriptRoot\sim\fake-runtime.json"; $env:KBM_VR_SIM = '1' }

    if ($Check) { Write-Output "crash_monitor.exe $line"; Get-ChildItem -LiteralPath $mod -Recurse -File | ForEach-Object FullName; return }

    if (Set-Grip '1' '0') { Set-Content -LiteralPath $wasToggle -Value 'The grip setting of the mod was Toggle. play.ps1 puts it back when the game closes.' }
    $monitor = Start-Process -FilePath "$game\TF2VR\tools\crash_monitor.exe" -ArgumentList $line -WorkingDirectory $game -PassThru
    # the monitor can outlive a game that was closed by force, so watch the game too
    $seen = $false; $gone = 0
    while ($gone -lt 3) {
        Start-Sleep -Seconds 2
        if (Get-Game) { $seen = $true; $gone = 0 } elseif ($seen -or $monitor.HasExited) { $gone++ }
    }
    if ($Sim -and -not $monitor.HasExited) { $monitor.Kill() }
}
catch { Show-Problem "Could not start the game:`n$($_.Exception.Message)" }
finally { if ($Check -or -not (Get-Game)) { Remove-Companion; if (-not $Check) { Restore-Grip } } }
