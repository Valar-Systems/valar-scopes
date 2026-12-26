# Flash a bench board and re-attach the serial recorder -- IN THAT ORDER, AND
# ONLY IF THE FLASH SUCCEEDED.
#
# WHY THIS EXISTS (2026-09-09). The sequence was a hand-run procedure: kill the
# capture, upload, start the capture again. The third step was unconditional, and
# that is the whole defect. On 2026-09-08 an upload failed with the port still
# held; the watcher was launched anyway, took the port, and the SECOND attempt
# failed for a reason the first had created. The board ended up wedged for the
# night, and the recovery was an accidental one -- an overnight computer restart
# power-cycling USB.
#
# So the failure is not "a flash can fail". It is that a failed flash was
# followed by an action that made the next attempt worse, because nothing was
# reading the exit status. bench-capture.ps1 has documented the kill-and-wait
# half of this since 2026-08 ("Bit me twice"); the half after the upload was
# never written down, and prose would not have run anyway.
#
# THE RULES THIS ENCODES, all of them from CLAUDE.md and all of them earned:
#
#   * READ THE EXIT CODE, NOT THE OUTPUT. pio prints plenty of cheerful text
#     above an error, and "a failed deploy and an ineffective change produce the
#     same observation".
#   * DO NOT FILTER A COMMAND YOU ARE TESTING FOR FAILURE. The upload runs bare
#     and is TEE'd, never piped into a grep.
#   * POLL FOR THE HANDLE, DO NOT SLEEP. Killing the recorder returns before
#     Windows releases the COM handle.
#   * A FAILED FLASH LEAVES THE PORT FREE. No watcher, non-zero exit, and the
#     board is left in the state most likely to accept a retry.
#
# USAGE
#   powershell -NoProfile -ExecutionPolicy Bypass -File scripts\bench-flash.ps1 `
#       -PioEnv missileer-s3-128 -Board missileer -Label missileer-bench -By <who>
#
#   -By          WHO is flashing: a person or a session name. Checked against the
#                board's RESERVATION (scripts\board-port.py --check) before anything
#                touches USB: a board another holder has reserved is refused (exit 6),
#                a free one is reserved for -By, and stays reserved until released with
#                `python scripts\board-port.py --release <board> --by <who>`.
#
#   -Board       which bench board, by NAME (scripts\board-port.py BOARDS):
#                  missileer        E9:D8  Missileer bench     flash freely
#                  missileer-photo  E7:94  Missileer photo     YKUSH port 1: any firmware
#                  weatherscope     6E:64  Weatherscope bench  YKUSH port 2: any firmware
#                  blipscope-bench  E2:08  Blipscope bench     YKUSH port 3: any firmware
#                  blipscope-bench-2 E1:30 Blipscope bench 2   not on the YKUSH hub: 1.28 envs only
#                  pro21b           BC:A0  Blipscope 2.1B      not on the YKUSH hub: blipscope-pro-s3-21* envs only
#                  p4-40            74:28  Blipscope 4-inch    own hub: P4 envs only, on the owner's go
#                (the three YKUSH boards: the owner, 2026-11-22; a reservation first, every
#                flash and switch logged). A board outside this table is never touched; the
#                closed set refuses it.
#                The port is resolved from the board's USB serial number (its MAC)
#                by scripts\board-port.py -- never from a COM number, which changes
#                whenever the firmware's USB layout does (the Missileer board was
#                COM15, COM4 and COM17 on 2026-09-24), and is printed with the
#                serial before anything is written.
#   -DanielApproved  accepted and ignored since 2026-11-22, when the owner's rule let the three
#                YKUSH boards take any firmware with a reservation alone; older command lines run.
#   -RulesOnly   apply the board rules, print the verdict and exit 0: before the reservation,
#                before any USB. The seam that shows which boards and envs the rules let through.
#   -NoCapture   flash only; do not re-attach the recorder
#   -AppOnly     write the app image to ota_0 ONLY (scripts\app-only-write.py):
#                bootloader, partition table, otadata and NVS are never written, and
#                the write is refused unless the board's table and boot slot match
#
# THE QUIET HOUR IS NOT A PARAMETER HERE, deliberately. It lives in the env's
# build_flags, where a `pio run` and this script agree by construction. A
# --project-option would have to RESTATE the whole build_flags list (it replaces
# rather than appends), and a mis-stated one silently drops the backend URL --
# the -U/-D trap in platformio.ini's [cloud] note. An untested second path in a
# script written to close a second-path defect is not a trade worth making.
param(
    [Parameter(Mandatory=$true)][string]$PioEnv,
    [Parameter(Mandatory=$true)][ValidateSet('missileer','missileer-photo','weatherscope','blipscope-bench','blipscope-bench-2','pro21b','p4-40')][string]$Board,
    [Parameter(Mandatory=$true)][string]$Label,
    [Parameter(Mandatory=$true)][string]$By,
    [switch]$DanielApproved,
    [switch]$RulesOnly,
    [switch]$NoCapture,
    [switch]$AppOnly
)

$ErrorActionPreference = 'Continue'
$repo = (Resolve-Path "$PSScriptRoot\..").Path   # the checkout this script lives in
$stamp = Get-Date -Format 'yyyy-MM-dd-HHmm'
$uploadLog = "$repo\bench-logs\flash-$Label-$stamp.txt"
$resolver = "$repo\scripts\board-port.py"

function Say($t) { Write-Host "[bench-flash] $t" }

# ---- 0. WHICH BOARD, by serial number, and the board rules -------------------
# Until 2026-11-22 this block refused every board but `missileer` without -DanielApproved, a
# Missileer env on a non-Missileer board, and a non-Missileer env on the photo unit. The owner
# replaced all of that for the three boards on the YKUSH hub (2026-11-22):
#
#   "All three can be used however the sessions need: any firmware, flashing, and power cycles
#    on any of the three ports, in parallel. This replaces every earlier limit of mine on them
#    [...] A session still reserves a board before using it, and every flash and switch is
#    still logged."
#
# So the rules left are the closed -Board set and the reservation (0b, exit 6). A board outside
# the table is never touched; the closed set refuses it at parameter binding, before this script
# runs a line. -DanielApproved is accepted and ignored for those three, so an older command line still runs;
# the 4-inch (p4-40) requires it, below.
# The 4-inch (p4-40, label 74:28; the owner, 2026-12-02): flashed on the owner's go, P4 envs only, and P4 envs
# only on it. It is on its own hub, never on E2:08's YKUSH.
if ($Board -eq 'p4-40' -and -not $DanielApproved) {
    Say "REFUSING: the 4-inch is flashed on the owner's go."
    Say "  Ask him, then re-run with -DanielApproved. (CLAUDE.md, Bench boards.)"
    exit 4
}
if (($Board -eq 'p4-40') -ne ($PioEnv -like 'blipscope-p4-40*')) {
    Say "REFUSING: P4 firmware goes only on the P4 board, and the P4 board takes only P4 envs."
    exit 4
}
# Two boards that take only their own size's envs (CLAUDE.md, Bench boards): the 2.1B (pro21b, BC:A0; the owner,
# 2026-12-07) and the second bench 1.28 (blipscope-bench-2, E1:30; the owner, 2026-12-23). One-way: the three YKUSH
# boards keep "any firmware" (the owner, 2026-11-22).
$ownEnv = @{ 'pro21b' = 'blipscope-pro-s3-21*'; 'blipscope-bench-2' = '*-s3-128*' }
if ($ownEnv.ContainsKey($Board) -and -not ($PioEnv -like $ownEnv[$Board])) {
    Say "REFUSING: the $Board board takes only $($ownEnv[$Board]) envs (CLAUDE.md, Bench boards)."
    exit 4
}
if ($RulesOnly) {
    Say "RULES OK: $Board may take $PioEnv (the owner's rule of 2026-11-22); a reservation is still required."
    exit 0
}
# ---- 0b. THE RESERVATION, before anything touches USB (Daniel, 2026-10-12) ----
# Several sessions share these boards. A held port shows only while something has it
# open; a reservation says who has taken the board, since when and for what, and every
# session on this machine reads the same file. Someone else's claim is a refusal, never
# a negotiation: the holder releases it, or a person deletes the file.
$resOut = (& python $resolver --check $Board --by $By 2>$null) | Out-String
$resRc = $LASTEXITCODE
if ($resRc -eq 3) {
    Say "REFUSING: $($resOut.Trim())"
    Say "  Ask the holder to release it (board-port.py --release $Board --by <them>)."
    exit 6
}
if ($resRc -ne 0) {
    Say "REFUSING: could not read the reservation for $Board (exit $resRc): $($resOut.Trim())"
    exit 6
}
# Was it ALREADY ours before this run? Only then can a recorder on its port be ours.
$heldBefore = $resOut -match ': yours'
if (-not $heldBefore) {
    & python $resolver --reserve $Board --by $By --for "flash $PioEnv ($Label)"
    if ($LASTEXITCODE -ne 0) {
        Say "REFUSING: could not reserve $Board for $By (someone took it first?)."
        exit 6
    }
}

$Label = "$((& python $resolver $Board --label) 2>$null)".Trim()
$Port = (& python $resolver $Board) 2>$null
if ($LASTEXITCODE -ne 0 -or -not $Port) {
    Say "REFUSING: the $Board board ($Label) is not connected (no port carries its serial)."
    exit 5
}
$Port = "$Port".Trim()
# THE ID, IMMEDIATELY BEFORE THE FLASH (standing rule, 2026-10-12). The port below
# was found by this serial, and the line says so, so a flash log names the board by
# what it is rather than by where Windows put it today.
Say "$Board board ($Label) is on $Port (resolved from its USB serial)"

# ---- 1. stop OUR recorders that name THIS port ------------------------------
# TWO CONDITIONS, both required, and the second is the safety one.
#
#   * it must be one of OUR bench recorders by name. bench-capture.ps1 is not
#     the only one -- an ota_watch.py from an earlier run is what actually held
#     COM119 on 2026-09-09, and a matcher that knew only about bench-capture
#     would have refused the flash without being able to clear it.
#   * its command line must name THE TARGET PORT. COM5 belongs to a different
#     project and must never be touched; scoping the kill to $Port means this
#     cannot reach it however the process list is spelled, rather than relying
#     on an exclusion someone has to remember to maintain.
#
# Anything else holding the port is left alone and reported by the poll below,
# because killing a process we did not start is not this script's business.
# NEVER ANOTHER SESSION'S PROCESS (Daniel, 2026-10-12). A recorder on this port can
# only be ours if we held the board's reservation BEFORE this run; on a fresh claim,
# nothing is stopped and step 2 refuses a port that something still holds.
$killed = 0
if (-not $heldBefore) {
    Say "fresh reservation for ${By}: stopping nothing (a recorder on $Port is not ours)"
} else {
Say "stopping our recorders that name $Port"
# EXCLUDE SELF AND PARENT, and match the SCRIPT FILENAME rather than a bare word.
# A dry run of this matcher killed itself: the test command's own command line
# quoted the strings "ota_watch" and "COM119", so the process doing the matching
# matched. That is not a curiosity -- any shell command that MENTIONS this
# script's targets becomes a target, which includes the automation running it.
#
# So: require the filename WITH ITS EXTENSION (an invocation, not a mention),
# require $Port as a standalone argument rather than a substring, and never
# consider this process or the one that launched it. The residual hazard is a
# command line that genuinely spells out `bench-capture.ps1 ... COM119` without
# being one -- rare, and it now has to try.
$self   = $PID
$parent = (Get-CimInstance Win32_Process -Filter "ProcessId=$PID").ParentProcessId
Get-CimInstance Win32_Process -Filter "Name='powershell.exe' OR Name='pwsh.exe' OR Name='python.exe'" |
    Where-Object {
        $_.CommandLine -and
        $_.ProcessId -ne $self -and
        $_.ProcessId -ne $parent -and
        $_.CommandLine -match '(bench-capture\.ps1|ota_watch\.py)' -and
        $_.CommandLine -match ("(^|[\s'`"])" + [regex]::Escape($Port) + "([\s'`"]|$)")
    } |
    ForEach-Object {
        Say "  killing pid $($_.ProcessId)  ($($_.Name))"
        Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue
        $killed++
    }
if ($killed -eq 0) { Say "  none found" }
}

# ---- 2. WAIT FOR THE HANDLE, by opening it ---------------------------------
# A poll, not a sleep: the only proof the handle is free is that we can take it.
$free = $false
# 45 x 800ms = 36s. Was 20 (16s) and that was NOT enough: on 2026-09-10 the
# recorder process was already gone -- the CIM listing that showed it was stale
# -- and Windows still held the COM handle past the 16s window. The script
# refused, correctly, and the port opened on the first try 20s later.
#
# The refusal was the right behaviour and the window was the wrong length, which
# are different bugs. Widening it costs nothing on the happy path (it exits on
# the first success) and removes a refusal that is pure false alarm.
for ($i = 0; $i -lt 45; $i++) {
    try {
        $sp = New-Object System.IO.Ports.SerialPort $Port, 115200
        $sp.Open(); $sp.Close(); $sp.Dispose()
        $free = $true
        Say "port $Port is free (attempt $($i+1))"
        break
    } catch {
        Start-Sleep -Milliseconds 800
    }
}
if (-not $free) {
    Say "REFUSING TO FLASH: $Port never became openable."
    Say "  A flash into a held port fails in ~10 s with a message that reads"
    Say "  like a build error. Something we do not recognise is holding it:"
    Say "    Get-CimInstance Win32_Process | Where-Object { \$_.CommandLine -match '$Port' }"
    Say "  NOTE a CIM listing can be STALE -- a pid shown there may already be gone."
    Say "  Re-check with Get-Process before hunting for a holder that does not exist."
    exit 3
}

# ---- 2b. the port esptool can flash ----------------------------------------
# A TinyUSB build (the Missileer firmware) is 1200-baud-touched into ROM download
# mode, which comes up as a DIFFERENT port carrying the same serial; a
# USB-Serial-JTAG build is flashed where it is.
$appPort = $Port
$Port = (& python $resolver $Board --upload) 2>$null
if ($LASTEXITCODE -ne 0 -or -not $Port) {
    Say "REFUSING: could not reach the $Board board's download port."
    exit 5
}
$Port = "$Port".Trim()
if ($Port -ne $appPort) { Say "download port: $Port (the app was on $appPort)" }

# ---- 3. the upload, BARE, tee'd ---------------------------------------------
# NOTE: this log is UTF-16. Tee-Object -FilePath has no -Encoding parameter under
# Windows PowerShell 5.1 (it arrived in PS 6), and adding one throws a parameter
# binding error that leaves $LASTEXITCODE unset -- which the gate below then reads
# as a failure and refuses to flash on. Tried 2026-09-09; reverted. Decode when
# reading: `io.open(path, encoding="utf-16")`, or `iconv -f UTF-16`.
# -AppOnly ("app image only; never erase", Daniel 2026-10-12): build, then write the
# app to ota_0 ALONE -- after reading back the board's partition table and otadata and
# refusing if the write would land wrong or not be booted (scripts\app-only-write.py).
# Without it, `-t upload` also rewrites the bootloader, partition table and otadata
# (same layout, NVS untouched, nothing erased -- but not the app only).
Push-Location $repo
if ($AppOnly) {
    Say "APP ONLY: building env=$PioEnv, then writing ota_0 alone -> $Port, board $Board ($Label)  (log: $uploadLog)"
    & pio run -e $PioEnv 2>&1 | Tee-Object -FilePath $uploadLog
    $rc = $LASTEXITCODE
    if ($rc -eq 0) {
        # A TinyUSB board was 1200-baud-touched into the ROM above: do not reset it again.
        $before = if ($Port -ne $appPort) { 'no-reset' } else { 'default-reset' }
        & python "$repo\scripts\app-only-write.py" --port $Port --build-dir "$repo\.pio\build\$PioEnv" --before $before 2>&1 |
            Tee-Object -FilePath $uploadLog -Append
        $rc = $LASTEXITCODE
    }
} else {
    Say "uploading env=$PioEnv -> $Port, board $Board ($Label)  (log: $uploadLog)"
    & pio run -e $PioEnv -t upload --upload-port $Port 2>&1 | Tee-Object -FilePath $uploadLog
    $rc = $LASTEXITCODE
}
Pop-Location

# ---- 4. THE GATE -------------------------------------------------------------
if ($rc -ne 0) {
    Say ""
    Say "UPLOAD FAILED, exit=$rc.  NOT starting the recorder."
    Say "  This is the gate. An unconditional watcher after a failed flash is"
    Say "  what took the port on 2026-09-08 and made the retry worse than the"
    Say "  first attempt. The port is left FREE for a retry."
    Say "  Full output: $uploadLog"
    exit $rc
}

Say "upload OK (exit=0)"

if ($NoCapture) {
    Say "-NoCapture given; not attaching the recorder."
    exit 0
}

# ---- 5. only now, the recorder ----------------------------------------------
# The app may come back on yet another port: resolve it again, by serial.
$Port = $null
for ($i = 0; $i -lt 40 -and -not $Port; $i++) {
    Start-Sleep -Milliseconds 500
    $Port = (& python $resolver $Board) 2>$null
    if ($LASTEXITCODE -ne 0) { $Port = $null }
}
if (-not $Port) { Say "WARNING: the $Board board did not come back within 20 s; no recorder."; exit 0 }
$Port = "$Port".Trim()
Say "attaching recorder label=$Label port=$Port"
Start-Process powershell -WindowStyle Hidden -ArgumentList @(
    '-NoProfile','-ExecutionPolicy','Bypass',
    '-File', "$repo\scripts\bench-capture.ps1",
    '-Port', $Port, '-Label', $Label
)
Start-Sleep -Milliseconds 1200
$pidFile = "$repo\bench-logs\capture-$Label.pid"
if (Test-Path $pidFile) {
    Say "recorder pid $(Get-Content $pidFile)"
} else {
    Say "WARNING: no pid file at $pidFile -- the recorder may not have started."
}
exit 0
