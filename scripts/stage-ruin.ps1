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
    $core = @('MAGDA.exe', 'magda_frontend.dll', 'ruin_capi_0_185_1.dll', 'magda-ruin.css')
    foreach ($name in $core) {
        $source = Join-Path $app $name
        $manifest[$name] = (Get-FileHash -LiteralPath $source).Hash
        Copy-Item -LiteralPath $source -Destination $update -Force
    }
    # A new MAGDA.exe must not run beside older sidecars. Every other build output that the
    # installation also has, and that differs from it, goes into the package as well.
    $install = Join-Path $env:ProgramFiles 'MAGDA'
    $root = (Resolve-Path -LiteralPath $app).Path.TrimEnd('\')
    $sidecars = @()
    $absent = 0
    foreach ($file in Get-ChildItem -LiteralPath $root -Recurse -File) {
        $relative = $file.FullName.Substring($root.Length + 1)
        if (($core + 'hashes.json', 'install-ruin.ps1') -contains $relative) { continue }
        $existing = Join-Path $install $relative
        if (!(Test-Path -LiteralPath $existing -PathType Leaf)) { $absent++; continue }
        $hash = (Get-FileHash -LiteralPath $file.FullName).Hash
        if ($hash -eq (Get-FileHash -LiteralPath $existing).Hash) { continue }
        $copy = Join-Path $update $relative
        New-Item -ItemType Directory -Path (Split-Path -Parent $copy) -Force | Out-Null
        Copy-Item -LiteralPath $file.FullName -Destination $copy -Force
        $sidecars += @{ path = $relative; hash = $hash }
    }
    $manifest['files'] = $sidecars
    Write-Output "Packaged $($sidecars.Count) changed files besides the four core ones."
    if ($absent) { Write-Output "$absent build outputs are not part of the installation and were left out." }
    $manifest['previous'] = (Get-FileHash -LiteralPath (Join-Path $install 'MAGDA.exe')).Hash
    $manifest | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath (Join-Path $update 'hashes.json') -Encoding ASCII
    Copy-Item -LiteralPath "$PSScriptRoot\install-ruin.ps1" -Destination $update -Force
    & "$update\install-ruin.ps1" -CheckOnly
}
