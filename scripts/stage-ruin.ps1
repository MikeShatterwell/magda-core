# Stage the optional Ruin runtime for local Release builds, without touching the installed DAW.
param(
    [string]$Build = "$PSScriptRoot\..\build-release",
    [string]$Runtime,
    [switch]$Package
)
$ErrorActionPreference = 'Stop'
$sheet = Join-Path $PSScriptRoot '..\magda\daw\ui\themes\magda-ruin.css'
if (!$Runtime) {
    # OST Maker builds the runtime into ost\ of the workspace, which is two folders up from a
    # checkout and three from a worktree: take the first folder above this one that has it.
    for ($folder = Split-Path -Parent $PSScriptRoot; $folder -and !$Runtime; $folder = Split-Path -Parent $folder) {
        $found = Join-Path $folder 'ost\ruin_capi_0_185_1.dll'
        if (Test-Path -LiteralPath $found -PathType Leaf) { $Runtime = $found }
    }
}
if (!$Runtime -or !(Test-Path -LiteralPath $Runtime -PathType Leaf)) {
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
    # The scanner hosts isolated plug-ins over a versioned protocol and the CLI renders with the
    # same engine, so both go with MAGDA.exe even when the installation has no copy yet.
    $companions = [ordered]@{
        'magda_plugin_scanner.exe' = 'magda\daw\magda_plugin_scanner_artefacts\Release'
        'magda_cli.exe' = 'magda\daw\magda_cli_artefacts\Release'
    }
    $outputs = @()
    foreach ($name in $companions.Keys) {
        $source = Join-Path (Join-Path $Build $companions[$name]) $name
        if (!(Test-Path -LiteralPath $source -PathType Leaf)) { $source = Join-Path $root $name }
        if (!(Test-Path -LiteralPath $source -PathType Leaf)) {
            throw "Build $([IO.Path]::GetFileNameWithoutExtension($name)) first. It is installed together with MAGDA.exe."
        }
        $outputs += @{ path = $name; source = $source; required = $true }
    }
    foreach ($file in Get-ChildItem -LiteralPath $root -Recurse -File) {
        $relative = $file.FullName.Substring($root.Length + 1)
        if (($core + @($companions.Keys) + 'hashes.json', 'install-ruin.ps1') -contains $relative) { continue }
        $outputs += @{ path = $relative; source = $file.FullName; required = $false }
    }
    $sidecars = @()
    $absent = 0
    foreach ($output in $outputs) {
        $existing = Join-Path $install $output.path
        $installed = Test-Path -LiteralPath $existing -PathType Leaf
        if (!$installed -and !$output.required) { $absent++; continue }
        $hash = (Get-FileHash -LiteralPath $output.source).Hash
        if ($installed -and $hash -eq (Get-FileHash -LiteralPath $existing).Hash) { continue }
        $copy = Join-Path $update $output.path
        New-Item -ItemType Directory -Path (Split-Path -Parent $copy) -Force | Out-Null
        Copy-Item -LiteralPath $output.source -Destination $copy -Force
        $sidecars += @{ path = $output.path; hash = $hash }
    }
    $manifest['files'] = $sidecars
    # Offline renders run a per-user copy of the CLI. Recorded here, by the person who uses it,
    # because the installer may run under another account.
    $manifest['worker'] = Join-Path $env:LOCALAPPDATA 'MAGDA\Offline\bin'
    Write-Output "Packaged $($sidecars.Count) changed files besides the four core ones."
    if ($absent) { Write-Output "$absent build outputs are not part of the installation and were left out." }
    $manifest['previous'] = (Get-FileHash -LiteralPath (Join-Path $install 'MAGDA.exe')).Hash
    $manifest | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath (Join-Path $update 'hashes.json') -Encoding ASCII
    Copy-Item -LiteralPath "$PSScriptRoot\install-ruin.ps1" -Destination $update -Force
    & "$update\install-ruin.ps1" -CheckOnly
}
