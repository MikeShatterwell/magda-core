# Install a locally staged UI update over the matching existing Windows installation.
param([switch]$CheckOnly)
$ErrorActionPreference = 'Stop'
$target = Join-Path $env:ProgramFiles 'MAGDA'
$manifest = Get-Content -LiteralPath "$PSScriptRoot\hashes.json" -Raw | ConvertFrom-Json
# Changed sidecars come first, so the executable is still swapped last.
$hashes = [ordered]@{}
foreach ($entry in @($manifest.files)) {
    if (!$entry) { continue }
    $name = [string]$entry.path
    if (!$name -or [IO.Path]::IsPathRooted($name) -or $name -match '(^|[\\/])\.\.([\\/]|$)' -or
        $name -match '^backup-before-') {
        throw "The package lists a file outside the installation: $name"
    }
    $hashes[$name] = [string]$entry.hash
}
foreach ($name in @('magda_frontend.dll', 'ruin_capi_0_185_1.dll', 'magda-ruin.css', 'MAGDA.exe')) {
    $hashes[$name] = [string]$manifest.$name
}
$files = @($hashes.Keys)
foreach ($name in $files) {
    if ((Get-FileHash -LiteralPath (Join-Path $PSScriptRoot $name)).Hash -ne $hashes[$name]) {
        throw "Staged file changed. Rebuild the package before installing $name."
    }
}
if ((Get-FileHash -LiteralPath "$target\MAGDA.exe").Hash -ne $manifest.previous) {
    throw 'MAGDA has changed since staging. Check the installed version before rebuilding the package.'
}
Write-Output "Verified the update in $PSScriptRoot and the existing installation in $target."

# Offline renders run a per-user copy of the CLI, with the scanner it starts beside it. Both
# are kept the same as the installation. $wanted holds the hash each one has after this update.
$worker = Join-Path $env:LOCALAPPDATA 'MAGDA\Offline\bin'
$staged = [string]$manifest.worker
# An elevated session under another account sees that account's folder, not the player's.
$foreign = $staged -and ($staged.TrimEnd('\') -ne $worker.TrimEnd('\'))
if ($foreign) { $worker = $staged }
$wanted = [ordered]@{}
if (Test-Path -LiteralPath $worker -PathType Container) {
    foreach ($name in @('magda_cli.exe', 'magda_plugin_scanner.exe')) {
        $installed = Join-Path $target $name
        $hash = $null
        if ($hashes.Contains($name)) {
            $hash = $hashes[$name]
        } elseif (Test-Path -LiteralPath $installed -PathType Leaf) {
            $hash = (Get-FileHash -LiteralPath $installed).Hash
        }
        if (!$hash) { continue }
        $copy = Join-Path $worker $name
        $current = $null
        if (Test-Path -LiteralPath $copy -PathType Leaf) {
            $current = (Get-FileHash -LiteralPath $copy -ErrorAction SilentlyContinue).Hash
        }
        if ($current -ne $hash) { $wanted[$name] = $hash }
    }
}
$byHand = @($wanted.Keys | ForEach-Object {
    "Copy-Item -LiteralPath '$(Join-Path $target $_)' -Destination '$(Join-Path $worker $_)' -Force"
}) -join "`n"
if ($wanted.Count -and $foreign) {
    Write-Output "The offline worker in $worker belongs to another account and is not written from here. After installing, run there:`n$byHand"
} elseif ($wanted.Count) {
    Write-Output "The offline worker in $worker differs from this update ($(@($wanted.Keys) -join ', ')) and is refreshed at install."
}
if ($CheckOnly) { return }
if (Get-Process -Name MAGDA,magda_cli,magda_plugin_scanner -ErrorAction SilentlyContinue) {
    throw 'Save and close MAGDA and let any renders finish before installing.'
}

# Copy into the destination volume first. Swap the executable last and keep the originals.
$backup = Join-Path $target ("backup-before-ruin-" + (Get-Date -Format 'yyyyMMdd-HHmmss-fff'))
New-Item -ItemType Directory -Path $backup | Out-Null
$changed = @()
try {
    foreach ($name in $files) {
        $pending = Join-Path $backup "$name.new"
        New-Item -ItemType Directory -Path (Split-Path -Parent $pending) -Force | Out-Null
        Copy-Item -LiteralPath (Join-Path $PSScriptRoot $name) -Destination $pending
        if ((Get-FileHash -LiteralPath $pending).Hash -ne $hashes[$name]) {
            throw "Copy failed verification for $name."
        }
        $path = Join-Path $target $name
        if (Test-Path -LiteralPath $path) {
            [IO.File]::Replace($pending, $path, (Join-Path $backup $name))
        } else {
            New-Item -ItemType Directory -Path (Split-Path -Parent $path) -Force | Out-Null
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

# The worker is refreshed after the installation it copies from, and as a pair: a failure puts
# back the copies it replaced. The installation stays, so the copy can be made by hand.
if ($wanted.Count -and !$foreign) {
    $refreshed = @()
    try {
        foreach ($name in $wanted.Keys) {
            $path = Join-Path $worker $name
            $pending = "$path.new"
            Copy-Item -LiteralPath (Join-Path $target $name) -Destination $pending -Force
            if ((Get-FileHash -LiteralPath $pending).Hash -ne $wanted[$name]) {
                throw "Copy failed verification for $name."
            }
            $had = Test-Path -LiteralPath $path -PathType Leaf
            if ($had) {
                [IO.File]::Replace($pending, $path, "$path.before-ruin")
            } else {
                [IO.File]::Move($pending, $path)
            }
            $refreshed = @(@{ path = $path; had = $had }) + $refreshed
        }
        Write-Output "Refreshed $(@($wanted.Keys) -join ' and ') in $worker. A replaced copy is kept beside it as .before-ruin."
    } catch {
        $problem = $_
        foreach ($entry in $refreshed) {
            if ($entry.had) {
                [IO.File]::Replace("$($entry.path).before-ruin", $entry.path, "$($entry.path).failed")
            } else {
                [IO.File]::Move($entry.path, "$($entry.path).failed")
            }
        }
        Write-Warning "MAGDA is installed, but the offline worker in $worker was not refreshed: $problem`nTo refresh it by hand:`n$byHand"
    }
}

# Keep the newest three backups this script marked as its own. A folder without the
# mark was made before backups were pruned, and is never removed here.
$keep = 3
try {
    Set-Content -LiteralPath (Join-Path $backup '.ruin-backup') -Value 'install-ruin.ps1' -Encoding ASCII
    $stale = Get-ChildItem -LiteralPath $target -Directory |
        Where-Object {
            $_.Name -match '^backup-before-ruin-\d{8}-\d{6}-\d{3}$' -and
            !($_.Attributes -band [IO.FileAttributes]::ReparsePoint) -and
            (Test-Path -LiteralPath (Join-Path $_.FullName '.ruin-backup') -PathType Leaf)
        } | Sort-Object Name -Descending | Select-Object -Skip $keep
    foreach ($folder in $stale) {
        Remove-Item -LiteralPath $folder.FullName -Recurse -Force
        Write-Output "Removed the older backup $($folder.FullName)."
    }
} catch {
    Write-Warning "The update is installed, but older backups could not be pruned: $_"
}
