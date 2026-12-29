# Switch only the tested xAmped MXBFix release. Never unload a running plugin.
[CmdletBinding(SupportsShouldProcess, ConfirmImpact='High')]
param([Parameter(Mandatory)][string]$Game, [switch]$Restore)
$ErrorActionPreference = 'Stop'
$plugins = Join-Path $Game 'plugins'
foreach ($file in 'mxbikes.exe','plugins\mxb_fixes.dlo') {
    if (!(Test-Path -LiteralPath (Join-Path $Game $file) -PathType Leaf)) { throw "Missing $file in $Game" }
}
$active = Join-Path $plugins 'mxbfix.dlo'
$backup = "$active.disabled"
$source = $active
$target = $backup
$action = 'Disable xAmped MXBFix 0.1.8 to use Runtime Fixes. Keep the original as mxbfix.dlo.disabled'
if ($Restore) {
    $source = $backup
    $target = $active
    $action = 'Restore xAmped MXBFix 0.1.8. Overlapping Runtime Fixes will be skipped again'
}
if (!(Test-Path -LiteralPath $source)) { Write-Output "No change. Missing $source"; return }
function Test-MxbSwitchReady {
    if (Get-Process -Name mxbikes -ErrorAction SilentlyContinue) { throw 'Close MX Bikes before switching plugins.' }
    if (Test-Path -LiteralPath $target) { throw "Will not overwrite $target" }
    $item = Get-Item -LiteralPath $source -Force
    if ($item.PSIsContainer -or ($item.Attributes -band [IO.FileAttributes]::ReparsePoint)) { throw 'Expected a regular plugin file.' }
    if ((Get-FileHash -LiteralPath $source -Algorithm SHA256).Hash -ne '16F74620F911260776D8BEAEEDF649FD5DA99FFD9A8078A43868EF07F31816CB') {
        throw 'Unrecognized MXBFix build. File unchanged.'
    }
}
Test-MxbSwitchReady
if ($PSCmdlet.ShouldProcess($source, $action)) {
    Test-MxbSwitchReady
    $itemPath = (Get-Item -LiteralPath $source).FullName
    [IO.File]::Move($itemPath, (Join-Path (Split-Path -Parent $itemPath) (Split-Path -Leaf $target)))
    Write-Output "$source -> $target"
}
