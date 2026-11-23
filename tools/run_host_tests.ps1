# Builds and runs the host unit tests (no hardware needed).
# Needs a host C compiler on PATH (MSYS2 gcc, MinGW gcc or clang).
param([string]$Compiler = 'gcc')
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$out = Join-Path $root 'build-host'
New-Item -ItemType Directory -Force $out | Out-Null
$flags = @('-std=c99', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
           '-Wdouble-promotion', '-Wfloat-conversion', '-Wconversion')

$tests = @(
    @{ Name = 'test_ld2450';
       Sources = @('pico/components/mmwave/tests/test_ld2450.c',
                   'pico/components/mmwave/src/ld2450.c');
       Include = 'pico/components/mmwave/include' },
    @{ Name = 'test_lockina_link';
       Sources = @('shared/lockina_link/tests/test_lockina_link.c',
                   'shared/lockina_link/src/lockina_link.c');
       Include = 'shared/lockina_link/include' },
    @{ Name = 'test_pure_modules';
       Sources = @('pico/tests/test_pure_modules.c',
                   'pico/components/core/src/event_queue.c',
                   'pico/components/core/src/debounce.c',
                   'pico/components/servo/src/servo_math.c',
                   'pico/components/core/src/ring_buffer.c');
       Include = @('pico/components/core/include',
                   'pico/components/servo/include',
                   'pico/include') }
    @{ Name = 'test_tracker';
       Sources = @('pico/tests/test_tracker.c',
                   'pico/apps/base_demo/tracker.c');
       Include = @('pico/apps/base_demo',
                   'pico/components/mmwave/include') }
    @{ Name = 'test_gesture_confirm';
       Sources = @('pico/tests/test_gesture_confirm.c',
                   'pico/components/gesture/src/gesture_confirm.c');
       Include = 'pico/components/gesture/include' }
    @{ Name = 'test_radar_presence';
       Sources = @('pico/tests/test_radar_presence.c',
                   'pico/components/mmwave/src/radar_presence.c');
       Include = 'pico/components/mmwave/include' }
    @{ Name = 'test_session';
       Sources = @('pico/tests/test_session.c',
                   'pico/components/session/src/session.c');
       Include = 'pico/components/session/include' }
    @{ Name = 'test_olivia_modules';
       Sources = @('pico/tests/test_olivia_modules.c',
                   'pico/components/xp/src/xp.c',
                   'pico/components/persist/src/persist_log.c',
                   'pico/components/reactions/src/reaction_player.c',
                   'pico/components/motion/src/motion_player.c');
       Include = @('shared/lockina_link/include', 'pico/include',
                   'pico/components/xp/include',
                   'pico/components/persist/include',
                   'pico/components/reactions/include',
                   'pico/components/motion/include') }
    @{ Name = 'test_progress';
       Sources = @('shared/lockina_link/tests/test_progress.c', 'shared/lockina_link/src/lockina_link.c');
       Include = 'shared/lockina_link/include' }
    @{ Name = 'test_expr_preproc';
       Sources = @('shared/expr_preproc/tests/test_expr_preproc.c',
                   'shared/expr_preproc/src/expr_preproc.c');
       Include = 'shared/expr_preproc/include' }
    @{ Name = 'test_expr_net';
       Sources = @('shared/expr_net/tests/test_expr_net.c',
                   'shared/expr_net/src/expr_net.c',
                   'shared/expr_net/src/expr_net_data.c');
       Include = 'shared/expr_net/include' }
)

$failed = 0
foreach ($test in $tests) {
    $missing = $test.Sources | Where-Object { -not (Test-Path (Join-Path $root $_)) }
    if ($missing) { Write-Output "SKIP $($test.Name): missing $missing"; continue }
    # Relative paths: the project folder name contains spaces.
    $exe = "build-host/$($test.Name).exe"
    $includes = @($test.Include | ForEach-Object { "-I$_" })
    Push-Location $root
    try { & $Compiler @flags @includes @($test.Sources) -o $exe }
    finally { Pop-Location }
    if ($LASTEXITCODE -ne 0) { Write-Output "FAIL $($test.Name): compile"; $failed++; continue }
    & (Join-Path $root $exe)
    if ($LASTEXITCODE -ne 0) { Write-Output "FAIL $($test.Name)"; $failed++ }
    else { Write-Output "PASS $($test.Name)" }
}
if ($failed -ne 0) { throw "$failed host test(s) failed" }
Write-Output 'All host tests passed.'
