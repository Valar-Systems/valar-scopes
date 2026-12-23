# The trace-close test (docs/weatherscope-stage3.md, Addendum 7; frozen before it runs).
# Does a bench-trace.ps1 run that ENDS NORMALLY put the s3-128 into ROM download mode (a), or does the app leave the
# network on its own (b)? A TCP watcher runs throughout; USB is touched only by the trace, the discriminator and the
# recovery. The verdict table is IN this script (A7.2), so the result is classified before anyone reads it.
#
# RETIRED (2026-12-17, REG-REPO-TOOLS-GUARD): the test closed with verdict (i) (7763d2ca), and its board run reached
# a shared bench board with no reservation or serial check: it ran the platform esptool on a port by number. That run
# is removed. Without -AnalyseOnly this script refuses (exit 6) before anything is created or opened. Only the reading
# below is kept: it classifies an existing run's watch.csv + events.csv (and is the selftest's input).
#
# Run from PowerShell:  .\tools\weatherscope\trace-close\run.ps1 -OutDir <dir> -AnalyseOnly
param(
    [Parameter(Mandatory=$true)][string]$OutDir,
    [string]$Name = '',   # unused: the board run that took it is retired; kept so old command lines still parse
    # Classify an existing run's watch.csv + events.csv in OutDir without touching the board (and the selftest's input).
    [switch]$AnalyseOnly
)
$ErrorActionPreference = 'Stop'
if (-not $AnalyseOnly) { Write-Output "REFUSED: the trace-close board run is retired (it ran the platform esptool unguarded); only -AnalyseOnly runs. Nothing opened"; exit 6 }
New-Item -ItemType Directory -Force $OutDir | Out-Null
$watchCsv = Join-Path $OutDir 'watch.csv'
$events   = Join-Path $OutDir 'events.csv'
$stopFile = Join-Path $OutDir 'watch.stop'
$verdictNote = ''

# ---- the reading: drops (>= 3 consecutive failed polls) placed against the phase events ---------------------------
$polls = @(Import-Csv $watchCsv | ForEach-Object { [pscustomobject]@{ t = [datetime]::Parse($_.utc).ToUniversalTime(); ok = $_.ok -eq '1' } })
$drops = @(); $run = @()
foreach ($p in $polls + @([pscustomobject]@{ t = [datetime]::MaxValue; ok = $true })) {
    if (-not $p.ok) { $run += $p } else { if ($run.Count -ge 3) { $drops += [pscustomobject]@{ start = $run[0].t; end = $run[-1].t; polls = $run.Count } }; $run = @() }
}
$ev = @(Import-Csv $events | ForEach-Object { [pscustomobject]@{ t = [datetime]::Parse($_.utc).ToUniversalTime(); e = $_.event; d = $_.detail } })
function PhaseOf($time) {
    $last = $ev | Where-Object { $_.t -le $time -and $_.e -match '^(C-start|T-trace-open|T-trace-closed|D|recovery)$' } | Select-Object -Last 1
    if ($last) { "$($last.e) $($last.d)" } else { 'before the phases' }
}
"`npolls: $($polls.Count); drops (>= 3 consecutive failed polls): $($drops.Count)"
foreach ($x in $drops) { "  drop $($x.start.ToString('HH:mm:ss'))Z-$($x.end.ToString('HH:mm:ss'))Z ($($x.polls) polls) after: $(PhaseOf $x.start)" }

# Drops caused by our own recovery reset are expected (a hard reset takes the board off the network while it boots);
# only drops that START before a recovery in their phase are graded.
$graded = @($drops | Where-Object { (PhaseOf $_.start) -notmatch '^recovery' })
$inC  = @($graded | Where-Object { (PhaseOf $_.start) -match '^C-start' })
$inTopen = @($graded | Where-Object { (PhaseOf $_.start) -match '^T-trace-open' })
$inT  = @($graded | Where-Object { (PhaseOf $_.start) -match '^T-trace-closed' })
$disc = @($ev | Where-Object { $_.e -eq 'discriminator' -and $_.d -match '^T' })
$dEv  = $ev | Where-Object { $_.e -eq 'D' } | Select-Object -Last 1

$verdict =
    if ($inC.Count -gt 0) { '(iii) a drop with no trace: (b) is real. STOP.' }
    elseif ($verdictNote) { "(v) the instrument or an unforeseen case -- $verdictNote. Stop and decide." }
    elseif ($inTopen.Count -gt 0) { '(v) a drop while a trace was open. Stop and decide.' }
    elseif (-not $dEv -or $dEv.d -notmatch 'connects=False') { '(v) D connected (or did not run): the discriminator is not what it claims. Stop and decide.' }
    elseif ($inT.Count -gt 0 -and @($disc | Where-Object { $_.d -match 'connects=False' }).Count -gt 0) { '(iv) a drop after a close, not in the ROM loader. Stop and decide.' }
    elseif ($inT.Count -gt 0 -and $disc.Count -ge 1 -and @($disc | Where-Object { $_.d -match 'connects=True' }).Count -eq $disc.Count) { '(i) (a) confirmed: a normal trace close can put this board into download mode.' }
    elseif ($inT.Count -gt 0) { '(v) a drop after a close with no discriminator reading. Stop and decide.' }
    else { '(ii) not reproduced in 3 closes, none in the control; the 10-21 event stays open.' }
"`nC drops: $($inC.Count); drops while a trace was open: $($inTopen.Count); T drops after a close: $($inT.Count)"
"T discriminators: $(@($disc | ForEach-Object { $_.d }) -join ' | ')"
"D: $($dEv.d)"
"VERDICT (A7.2): $verdict"
