# Stage the optional Ruin runtime for local Release builds, without touching the installed DAW.
param(
    [string]$Build = "$PSScriptRoot\..\build-release",
    [string]$Runtime = "$PSScriptRoot\..\..\ost\ruin_capi_0_185_1.dll",
    [switch]$Package
)
$ErrorActionPreference = 'Stop'
$sheet = Join-Path $PSScriptRoot '..\magda\daw\ui\themes\magda-ruin.css'
if (!(Test-Path -LiteralPath $Runtime -PathType Leaf)) {
    throw "Build Ruin 0.185.1 first. See docs/Ruin.md."
}
$app = Join-Path $Build 'magda\daw\magda_daw_app_artefacts\Release'
$test = Join-Path $Build 'tests\magda_juce_tests_artefacts\Release'
if (!(Test-Path -LiteralPath $app -PathType Container)) { throw "Configure MAGDA first." }
$frontend = Join-Path $PSScriptRoot '..\frontend'
$cargo = (Get-Command cargo.exe -ErrorAction SilentlyContinue).Source
if (!$cargo) { $cargo = Join-Path $HOME '.cargo\bin\cargo.exe' }
& $cargo +1.93.0 build --manifest-path "$frontend\Cargo.toml" --locked --release --target-dir "$frontend\target"
if ($LASTEXITCODE) { throw 'Rust workspace build failed.' }
foreach ($folder in @($app, $test)) {
    if (!(Test-Path -LiteralPath $folder -PathType Container)) { continue }
    Copy-Item -LiteralPath "$frontend\target\release\magda_frontend.dll" -Destination $folder -Force
    Copy-Item -LiteralPath $Runtime -Destination (Join-Path $folder 'ruin_capi_0_185_1.dll') -Force
    Copy-Item -LiteralPath $sheet -Destination $folder -Force
    Write-Output "Staged Ruin in $folder"
}

if ($Package) {
    $update = Join-Path $Build 'ruin-update'
    New-Item -ItemType Directory -Path $update -Force | Out-Null
    $manifest = @{}
    foreach ($name in @('MAGDA.exe', 'magda_frontend.dll', 'ruin_capi_0_185_1.dll', 'magda-ruin.css')) {
        $source = Join-Path $app $name
        $manifest[$name] = (Get-FileHash -LiteralPath $source).Hash
        Copy-Item -LiteralPath $source -Destination $update -Force
    }
    $installed = Join-Path $env:ProgramFiles 'MAGDA\MAGDA.exe'
    $manifest['previous'] = (Get-FileHash -LiteralPath $installed).Hash
    $manifest | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $update 'hashes.json') -Encoding ASCII
    Copy-Item -LiteralPath "$PSScriptRoot\install-ruin.ps1" -Destination $update -Force
    & "$update\install-ruin.ps1" -CheckOnly
}
