function getTargetPath {
    param (
        [string]$folder,
        [string]$config,
        [string]$target
    )

    $filePath = Join-Path $folder "$config-$target.toml"

    if (-Not (Test-Path $filePath)) {
        throw "Path info not found: '$filePath'"
    }

    return (Get-Content $filePath -Raw).Trim()
}
