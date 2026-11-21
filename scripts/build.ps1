param(
    [string]$SdkRoot = 'C:\Program Files\Raspberry Pi\Pico SDK v1.5.1',
    [ValidateSet('maker', 'main')][string]$Wiring = 'main',
    [ValidateSet('pico', 'pico_w')][string]$Board = 'pico_w',
        [ValidateSet('gesture', 'mmwave', 'bringup', 'selftest', 'base', 'ui', 'reactions', 'main', 'main-fast', 'head-scan')][string]$Test = 'gesture'
)
$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path $PSScriptRoot -Parent
$sourceDir = Join-Path $projectRoot 'pico'
$cmake = Join-Path $SdkRoot 'cmake\bin\cmake.exe'
$ninja = Join-Path $SdkRoot 'ninja\ninja.exe'
$compilerBin = Join-Path $SdkRoot 'gcc-arm-none-eabi\bin'
$sdkPath = Join-Path $SdkRoot 'pico-sdk'
foreach ($required in @($cmake, $ninja, $compilerBin, $sdkPath)) {
    if (-not (Test-Path -LiteralPath $required)) {
        throw "Missing Pico SDK tool: $required. Pass -SdkRoot for your install."
    }
}
$previousPath = $env:PATH
try {
    $env:PATH = "$compilerBin;$(Split-Path $ninja);$(Split-Path $cmake);$previousPath"
    $buildDir = Join-Path $projectRoot "build-$Wiring"
    if ($Test -eq 'mmwave') { $buildDir = Join-Path $projectRoot 'build-mmwave' }
    $target = "lockina_${Test}_test"
    # Integration firmware shares one build folder; wiring is fixed in
    # pico/include/lockina_config.h, so -Wiring does not apply.
    if ($Test -eq 'selftest') { $target = 'lockina_selftest' }
    if ($Test -eq 'base') { $target = 'lockina_base_demo' }
    if ($Test -eq 'bringup') { $target = 'lockina_bringup' }
    if ($Test -eq 'ui') { $target = 'lockina_ui_preview' }
    if ($Test -eq 'reactions') { $target = 'lockina_reactions_demo' }
    if ($Test -eq 'main') { $target = 'lockina_main' }
    if ($Test -eq 'main-fast') { $target = 'lockina_main_fast' }
    if ($Test -eq 'head-scan') { $target = 'lockina_head_scan' }
    if (@('bringup', 'selftest', 'base', 'ui', 'reactions', 'main', 'main-fast', 'head-scan') -contains $Test) {
        $buildDir = Join-Path $projectRoot 'build-integration'
    }
    # CMake caches contain absolute paths. Refresh after moving/renaming
    # the project so existing build folders remain usable (CMake >= 3.24).
    $configureOptions = @()
    $cacheFile = Join-Path $buildDir 'CMakeCache.txt'
    if (Test-Path -LiteralPath $cacheFile) {
        $sourceEntry = Select-String -LiteralPath $cacheFile -Pattern '^CMAKE_HOME_DIRECTORY:INTERNAL='
        $buildEntry = Select-String -LiteralPath $cacheFile -Pattern '^CMAKE_CACHEFILE_DIR:INTERNAL='
        $expectedSource = $sourceDir.Replace('\', '/')
        $expectedBuild = $buildDir.Replace('\', '/')
        if (($null -ne $sourceEntry -and $sourceEntry.Line.Split('=', 2)[1] -ne $expectedSource) -or
            ($null -ne $buildEntry -and $buildEntry.Line.Split('=', 2)[1] -ne $expectedBuild)) {
            Write-Output 'Project location changed; refreshing the CMake cache.'
            $configureOptions += '--fresh'
        }
    }
    if ($Wiring -eq 'maker') { $bus = 0; $sda = 0; $scl = 1; $irq = -1 }
    else { $bus = 1; $sda = 2; $scl = 3; $irq = 0 }
    & $cmake @configureOptions -S $sourceDir -B $buildDir -G Ninja `
        "-DPICO_SDK_PATH=$sdkPath" "-DCMAKE_MAKE_PROGRAM=$ninja" `
        "-DPICO_BOARD=$Board" '-DCMAKE_BUILD_TYPE=Debug' `
        "-DGESTURE_I2C_BUS=$bus" "-DGESTURE_SDA_PIN=$sda" `
        "-DGESTURE_SCL_PIN=$scl" "-DGESTURE_INT_PIN=$irq"
    if ($LASTEXITCODE -ne 0) { throw 'CMake configure failed.' }
    & $cmake --build $buildDir --target $target --parallel 4
    if ($LASTEXITCODE -ne 0) { throw 'Firmware build failed.' }
    if (-not (Test-Path -LiteralPath (Join-Path $buildDir "$target.uf2"))) {
        throw "Firmware output missing: $buildDir\$target.uf2"
    }
    Write-Output "Firmware: $buildDir\$target.uf2"
}
finally { $env:PATH = $previousPath }
