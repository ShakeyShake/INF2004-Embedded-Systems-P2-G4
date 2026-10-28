# Float audit for the Pico firmware (Tribunal decision AAI04: team code is
# integer or fixed-point only).
#
# For every lockina_* firmware in the build folder it checks two things:
#  1. Our object files (apps/, components/, shared/lockina_link/) have no
#     undefined references to soft-float helpers (__aeabi_f*, __aeabi_d*,
#     conversions) or libm functions.
#  2. In the disassembled .elf, none of the functions defined in our
#     objects branches to such a helper.
# SDK objects (printf, pico_float, ...) are not team code and are ignored.
# It first proves it can detect float by compiling a one-line float file.
#
# pico_set_float_implementation(... none) is NOT used as proof: it links
# fine and only panics at run time.
param(
    [string]$BuildDir = 'build-integration',
    [string]$SdkRoot = 'C:\Program Files\Raspberry Pi\Pico SDK v1.5.1'
)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$bin = Join-Path $SdkRoot 'gcc-arm-none-eabi\bin'
$nm = Join-Path $bin 'arm-none-eabi-nm.exe'
$objdump = Join-Path $bin 'arm-none-eabi-objdump.exe'
$gcc = Join-Path $bin 'arm-none-eabi-gcc.exe'
if (-not [System.IO.Path]::IsPathRooted($BuildDir)) {
    $BuildDir = Join-Path $root $BuildDir
}
# The SDK links helpers as __wrap_<name>; integer ones such as
# __wrap___aeabi_uidivmod are fine and must not match.
$floatSymbol = '^(__wrap_)?(__aeabi_([fd](add|sub|rsub|mul|div|neg|cmp\w*)|[fd]2\w+|\w+2[fd])' +
               '|(sqrt|sin|cos|tan|asin|acos|atan2?|exp|log|log10|pow|floor|ceil|round|fabs|fmod)f?)$'
$ourObject = '[\\/](apps|components|shared[\\/]lockina_link)[\\/].*\.c\.obj$'

function Get-FloatRefs([string]$object) {
    & $nm -u $object | ForEach-Object { ($_ -split '\s+')[-1] } |
        Where-Object { $_ -match $floatSymbol }
}

# ---- 0. The audit must catch a known float use ---------------------------
$probeDir = Join-Path $BuildDir 'float_audit_probe'
New-Item -ItemType Directory -Force $probeDir | Out-Null
$probeC = Join-Path $probeDir 'probe.c'
$probeO = Join-Path $probeDir 'probe.c.obj'
Set-Content -Encoding ascii $probeC 'int probe(int x) { float f = (float)x * 1.5f; return (int)f; }'
& $gcc -mcpu=cortex-m0plus -mthumb -O1 -c $probeC -o $probeO
if ($LASTEXITCODE -ne 0) { throw 'Could not compile the float probe.' }
if (-not (Get-FloatRefs $probeO)) { throw 'Audit self-check failed: probe float use not detected.' }
Write-Output 'Self-check: a float probe is detected (audit works).'

# ---- 1 and 2 for every integration firmware ------------------------------
$elves = Get-ChildItem -Path $BuildDir -Filter 'lockina_*.elf' -File |
    Where-Object { Test-Path (Join-Path $BuildDir "CMakeFiles\$($_.BaseName).dir") }
if (-not $elves) { throw "No integration firmware found in $BuildDir. Build first." }

$failures = 0
foreach ($elf in $elves) {
    $objDir = Join-Path $BuildDir "CMakeFiles\$($elf.BaseName).dir"
    $objects = Get-ChildItem -Path $objDir -Recurse -Filter '*.c.obj' |
        Where-Object { $_.FullName -match $ourObject -and $_.FullName -notmatch 'pico[-_]sdk|pico_fix' }
    $ourFunctions = @{}
    $objectHits = @()
    foreach ($object in $objects) {
        foreach ($ref in Get-FloatRefs $object.FullName) {
            $objectHits += "$($object.Name): $ref"
        }
        & $nm --defined-only $object.FullName | ForEach-Object {
            $parts = $_ -split '\s+'
            if ($parts.Count -ge 3 -and $parts[1] -match '^[tT]$') { $ourFunctions[$parts[2]] = $true }
        }
    }
    $callHits = @()
    $current = $null
    foreach ($line in (& $objdump -d --no-show-raw-insn $elf.FullName)) {
        if ($line -match '^[0-9a-f]+ <([^>]+)>:$') { $current = $Matches[1]; continue }
        if ($current -and $ourFunctions.ContainsKey($current) -and
            $line -match '\b(bl|blx|b)\s+[0-9a-f]+ <([^>+]+)') {
            $target = $Matches[2]
            if ($target -match $floatSymbol) { $callHits += "$current -> $target" }
        }
    }
    $name = $elf.BaseName
    Write-Output ("{0}: {1} team objects, {2} team functions checked" -f $name, $objects.Count, $ourFunctions.Count)
    if ($objects.Count -eq 0) {
        # Nothing to check is not a pass: the build folder is stale.
        $failures++
        Write-Output "FLOAT AUDIT FAIL: $name (no team objects found; rebuild it)"
    } elseif ($objectHits -or $callHits) {
        $failures++
        $objectHits + $callHits | ForEach-Object { Write-Output "  FLOAT: $_" }
        Write-Output "FLOAT AUDIT FAIL: $name"
    } else {
        Write-Output "FLOAT AUDIT PASS: $name"
    }
}
if ($failures -ne 0) { throw "Float audit failed for $failures firmware image(s)." }
