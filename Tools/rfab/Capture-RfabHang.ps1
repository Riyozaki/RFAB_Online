# RFAB Online - hang diagnostics.
# Attaches the Windows debugger (cdb.exe from the Windows SDK Debuggers, if installed) to the running Skyrim
# process WITHOUT killing it, records every thread's call stack (with symbols) and writes a small minidump,
# then detaches. Run this WHILE the game is frozen; afterwards close the game and run COLLECT_RFAB_REPORT.bat.
param(
    [string]$SymbolDir = "",
    [int]$MaxFrames = 80
)
$ErrorActionPreference = 'Continue'
try { [Console]::OutputEncoding = [System.Text.Encoding]::UTF8 } catch {}

function Find-Cdb {
    foreach ($p in @('C:\Program Files (x86)\Windows Kits\10\Debuggers\x64\cdb.exe',
                     'C:\Program Files\Windows Kits\10\Debuggers\x64\cdb.exe',
                     'C:\Program Files (x86)\Windows Kits\11\Debuggers\x64\cdb.exe',
                     'C:\Program Files\Windows Kits\11\Debuggers\x64\cdb.exe')) {
        if (Test-Path -LiteralPath $p) { return $p }
    }
    $cmd = Get-Command cdb.exe -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    return $null
}

$game = Get-Process -Name 'SkyrimSE', 'SkyrimTogether' -ErrorAction SilentlyContinue |
    Where-Object { $_.ProcessName -ne 'TPProcess' } |
    Sort-Object StartTime -Descending | Select-Object -First 1
if (-not $game) {
    Write-Host 'Skyrim (SkyrimSE.exe / SkyrimTogether.exe) is not running. Start the game first.' -ForegroundColor Yellow
    exit 1
}

$stamp = (Get-Date).ToString('yyyyMMdd_HHmmss')
$outDir = Join-Path ([Environment]::GetFolderPath('Desktop')) "RFAB_Hang_$stamp"
New-Item -ItemType Directory -Force -Path $outDir | Out-Null
Write-Host ("Skyrim pid {0} (responding={1}) -> {2}" -f $game.Id, $game.Responding, $outDir) -ForegroundColor Cyan

# Process snapshot (threads, CPU, memory, modules) - always works, no debugger needed.
$threads = Get-Process -Id $game.Id | Select-Object -ExpandProperty Threads -ErrorAction SilentlyContinue
$report = New-Object System.Collections.Generic.List[string]
$report.Add(("time={0} pid={1} responding={2} cpu={3:N1}s ws={4:N0}MB threads={5}" -f (Get-Date -Format s), $game.Id, $game.Responding, $game.CPU, ($game.WorkingSet64 / 1MB), $threads.Count))
foreach ($t in $threads) { $report.Add(("thread id={0} state={1} waitReason={2} cpu={3:N2}s" -f $t.Id, $t.ThreadState, $t.WaitReason, $t.TotalProcessorTime.TotalSeconds)) }
$report.Add('--- modules ---')
try { foreach ($m in $game.Modules) { $report.Add(("{0} | {1:N0} | {2}" -f $m.FileName, $m.ModuleMemorySize, $m.FileVersionInfo.FileVersion)) } } catch { $report.Add("modules: $($_.Exception.Message)") }
[IO.File]::WriteAllLines((Join-Path $outDir 'process.txt'), $report, (New-Object System.Text.UTF8Encoding($false)))

# Latest client log tail (the frozen state is usually the last lines).
$clientLog = $null
$roots = @()
$regKey = 'HKCU:\Software\TiltedPhoques\TiltedEvolution\Skyrim Special Edition'
try {
    $props = Get-ItemProperty -LiteralPath $regKey -ErrorAction SilentlyContinue
    if ($props.RfabRoot) { $roots += $props.RfabRoot }
    if ($props.Mo2Path) { $roots += (Split-Path -Parent $props.Mo2Path) }
} catch {}
foreach ($r in $roots) {
    foreach ($rel in @('MO2\overwrite\SkyrimTogetherReborn\logs\tp_client.log', 'MO2\mods\RFAB_Online\SkyrimTogetherReborn\logs\tp_client.log')) {
        $p = Join-Path $r $rel
        if (Test-Path -LiteralPath $p) { $clientLog = $p; break }
    }
    if ($clientLog) { break }
}
if ($clientLog) {
    try { Get-Content -LiteralPath $clientLog -Tail 400 -Encoding UTF8 | Set-Content -LiteralPath (Join-Path $outDir 'tp_client_tail.txt') -Encoding UTF8 } catch {}
}

$cdb = Find-Cdb
if (-not $cdb) {
    Write-Host 'cdb.exe (Windows SDK Debuggers) not found - only process.txt and the log tail were captured.' -ForegroundColor Yellow
    Write-Host "Done -> $outDir" -ForegroundColor Green
    exit 0
}

$symPath = 'srv*' + (Join-Path $outDir 'symcache') + '*https://msdl.microsoft.com/download/symbols'
$symDirs = @()
if ($SymbolDir) { $symDirs += $SymbolDir }
foreach ($cand in @((Join-Path $PSScriptRoot 'symbols'), (Join-Path $PSScriptRoot 'Tools\rfab\symbols'))) {
    if (Test-Path -LiteralPath $cand) { $symDirs += $cand }
}
if ($symDirs.Count -gt 0) { $symPath = ($symDirs -join ';') + ';' + $symPath }

$dumpPath = Join-Path $outDir 'skyrim_hang_minidump.dmp'
$stacksPath = Join-Path $outDir 'stacks.txt'
$cmds = "~*kn $MaxFrames; .dump /m `"$dumpPath`"; .detach; q"
Write-Host "Attaching cdb (the game stays frozen for a few seconds, symbols may download)..." -ForegroundColor Cyan
& $cdb -p $game.Id -y $symPath -c $cmds -logo $stacksPath | Out-Null
$cdbExit = $LASTEXITCODE
Write-Host ("cdb exit={0}; stacks: {1}; minidump: {2}" -f $cdbExit, (Test-Path -LiteralPath $stacksPath), (Test-Path -LiteralPath $dumpPath)) -ForegroundColor Green
Write-Host "Done -> $outDir" -ForegroundColor Green
exit 0
