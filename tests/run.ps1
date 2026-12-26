param([switch]$Media)
$ErrorActionPreference = "Stop"
$run = New-Item -ItemType Directory -Path (Join-Path $env:TEMP ("ScreenSnap-" + [Guid]::NewGuid()))
try {
    if ($Media) {
        Push-Location -LiteralPath $run.FullName
        try {
            & "$PSScriptRoot\..\build\media.exe"
            exit $LASTEXITCODE
        } finally { Pop-Location }
    }
    $exe = Join-Path $run.FullName "tests.exe"
    Copy-Item -LiteralPath "$PSScriptRoot\..\build\tests.exe" -Destination $exe
    & $exe
    $code = $LASTEXITCODE
    if ($code -eq 0) {
        & $exe --private-clipboard
        $code = $LASTEXITCODE
    }
    if ($env:SCREENSNAP_TEST_RENDER) {
        Get-ChildItem -LiteralPath $run.FullName -Filter "??.png" | Copy-Item -Destination "$PSScriptRoot\..\build"
    }
    exit $code
} finally {
    # Only remove files created in this unique test directory.
    foreach ($file in Get-ChildItem -LiteralPath $run.FullName -File) {
        Remove-Item -LiteralPath $file.FullName -Force
    }
    Remove-Item -LiteralPath $run.FullName
}
