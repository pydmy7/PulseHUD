# Windows build and launch entry point.
param(
    [string]$preset = "ninja-multi-config-clang",
    [string]$config = "Release",
    [string]$target = "all",
    [switch]$test,
    [switch]$clean,
    [switch]$package,
    [switch]$noRun
)

$ErrorActionPreference = "Stop"
Push-Location $PSScriptRoot
try {
    $arch = if ($preset -eq "clang-x86") { "x86" } else { "x64" }
    if ($env:VSCMD_ARG_TGT_ARCH -ne $arch) { & ./scripts/launch-vsdev.ps1 -Arch $arch }
    cmake --preset $preset
    if ($LASTEXITCODE) { throw "Configuration failed" }
    $buildArgs = @("--build", "--preset", $preset, "--parallel", "--config", $config)
    if ($clean) { $buildArgs += "--clean-first" }
    if ($target -notin "all","ALL_BUILD") { $buildArgs += @("--target", $target) }
    cmake @buildArgs
    if ($LASTEXITCODE) { throw "Build failed" }
    if ($test) {
        ctest --preset $preset -C $config --output-on-failure
        if ($LASTEXITCODE) { throw "Tests failed" }
    }
    if ($package) {
        $staging = "$PSScriptRoot/.tmp/package-$preset"
        cpack --config "build/$preset/CPackConfig.cmake" -C $config -B $staging
        if ($LASTEXITCODE) { throw "Packaging failed" }
        New-Item -ItemType Directory -Force -Path "dist" | Out-Null
        Get-ChildItem -LiteralPath $staging -File -Filter "PulseHUD-*" | Copy-Item -Destination "dist"
    }
    if (!$noRun -and $target -notin "all","ALL_BUILD","install") {
        . ./scripts/path-info.ps1
        $path = getTargetPath "build/$preset/PathInfo" $config $target
        cmake -E time $path
        exit $LASTEXITCODE
    }
} finally {
    Pop-Location
}
