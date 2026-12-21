# Install a locally staged UI update over the matching existing Windows installation.
param([switch]$CheckOnly)
$ErrorActionPreference = 'Stop'
$target = Join-Path $env:ProgramFiles 'MAGDA'
$manifest = Get-Content -LiteralPath "$PSScriptRoot\hashes.json" -Raw | ConvertFrom-Json
$files = @('magda_frontend.dll', 'ruin_capi_0_185_1.dll', 'magda-ruin.css', 'MAGDA.exe')
foreach ($name in $files) {
    if ((Get-FileHash -LiteralPath (Join-Path $PSScriptRoot $name)).Hash -ne $manifest.$name) {
        throw "Staged file changed. Rebuild the package before installing $name."
    }
}
if ((Get-FileHash -LiteralPath "$target\MAGDA.exe").Hash -ne $manifest.previous) {
    throw 'MAGDA has changed since staging. Check the installed version before rebuilding the package.'
}
Write-Output "Verified the update in $PSScriptRoot and the existing installation in $target."
if ($CheckOnly) { return }
if (Get-Process -Name MAGDA,magda_cli -ErrorAction SilentlyContinue) {
    throw 'Save and close MAGDA and let any renders finish before installing.'
}

# Copy into the destination volume first. Swap the executable last and keep the originals.
$backup = Join-Path $target ("backup-before-ruin-" + (Get-Date -Format 'yyyyMMdd-HHmmss-fff'))
New-Item -ItemType Directory -Path $backup | Out-Null
$changed = @()
try {
    foreach ($name in $files) {
        $pending = Join-Path $backup "$name.new"
        Copy-Item -LiteralPath (Join-Path $PSScriptRoot $name) -Destination $pending
        if ((Get-FileHash -LiteralPath $pending).Hash -ne $manifest.$name) {
            throw "Copy failed verification for $name."
        }
        $path = Join-Path $target $name
        if (Test-Path -LiteralPath $path) {
            [IO.File]::Replace($pending, $path, (Join-Path $backup $name))
        } else {
            [IO.File]::Move($pending, $path)
        }
        $changed = @($name) + $changed
    }
} catch {
    foreach ($name in $changed) {
        $original = Join-Path $backup $name
        $path = Join-Path $target $name
        if (Test-Path -LiteralPath $original) {
            [IO.File]::Replace($original, $path, "$original.failed")
        } else {
            [IO.File]::Move($path, "$original.failed")
        }
    }
    throw
}
Write-Output "Installed the Ruin update. Previous files are in $backup."
