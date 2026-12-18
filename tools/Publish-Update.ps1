<#
.SYNOPSIS
  Publishes an update of MXB Runtime Fixes to its OWN update channel: the release "updates" of this repository
  (https://github.com/dmkrtz/mxb-runtime-fixes/releases/download/updates/). MXB-UI's update window only reads it.
.DESCRIPTION
  The plugin carries the addresses and the public key in MXBUI_UPDATE_INFO (src\ui.cpp):
    stable  = fixes-update.json          preview = fixes-update-preview.json   (each with a .sig)
  -Channel preview : uploads the update ZIP and fixes-update-preview.json (+ .sig). Stable is not touched.
  -Channel stable  : uploads the ZIP and BOTH descriptions (Stable and Preview point at the same version).
  Steps: take the update ZIP (-Zip, as MXB-UI's package\Build-Package.ps1 makes it) or zip a folder (-Stage: mxb_fixes.dlo
  at the top), write the description (version, file, sha256, core_sha256, size, min_loader, date, notes),
  sign it with the plugin's own key (ECDSA P-256 / SHA-256, DPAPI-protected key file), check the signature against the public
  key compiled into the plugin, upload. Nothing is ever deleted from the release; older ZIPs stay.
  Version and notes come from the source (MXB_FIXES_VERSION) and CHANGELOG.md (the points of the version's section) unless given.
  The key: -Key, or <secrets>\fixes-update-signing.key with <secrets> from the environment variable MXBUI_SECRETS.
.EXAMPLE
  .\tools\Publish-Update.ps1 -Channel preview -Zip C:\path\fixes-update-1.0.31.zip
  .\tools\Publish-Update.ps1 -Channel preview -Stage C:\path\plugins -DryRun
  .\tools\Publish-Update.ps1 -Channel stable  -Zip C:\path\fixes-update-1.0.31.zip
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)][ValidateSet('preview', 'stable')][string]$Channel,
    [string]$Zip = '', [string]$Stage = '', [string]$Version = '', [string]$Notes = '', [int]$MinLoader = 1,
    [string]$Key = '', [string]$Repo = 'dmkrtz/mxb-runtime-fixes', [switch]$Restart,
    [switch]$DryRun    # build + sign + check, write the files to a folder, upload nothing
)
Set-StrictMode -Version Latest; $ErrorActionPreference = 'Stop'
# ---- per plugin
$Name = 'fixes-update'; $CoreEntry = 'mxb_fixes.dlo'; $KeyFile = 'runtime-fixes-update-signing.key'
$VersionFile = 'src\common.h'; $VersionRx = '#define MXB_FIXES_VERSION "([0-9.]+)"'
$InfoFile = 'src\ui.cpp'   # (where MXBUI_UPDATE_INFO with the public key is)
# ----
$root = Split-Path $PSScriptRoot -Parent
Add-Type -AssemblyName System.Security, System.IO.Compression.FileSystem
$ghCmd = Get-Command gh -ErrorAction SilentlyContinue; $gh = if ($ghCmd) { $ghCmd.Source } else { 'C:\Program Files\GitHub CLI\gh.exe' }
if (-not $DryRun -and -not (Test-Path -LiteralPath $gh)) { throw 'GitHub CLI (gh) not found' }
$src = Get-Content -LiteralPath (Join-Path $root $VersionFile) -Raw
if (-not $Version) { $Version = [regex]::Match($src, $VersionRx).Groups[1].Value }
if ($Version -notmatch '^\d+\.\d+\.\d+$') { throw "Version must be x.y.z: '$Version'" }
if (-not $Notes) {
    $lines = [IO.File]::ReadAllLines((Join-Path $root 'CHANGELOG.md'), [Text.Encoding]::UTF8)
    $at = -1; for ($i = 0; $i -lt $lines.Count; $i++) { if ($lines[$i] -match ('^## ' + [regex]::Escape($Version) + '(\s|$)')) { $at = $i; break } }
    if ($at -lt 0) { throw "CHANGELOG.md has no section for $Version - write it first (or pass -Notes)" }
    $pts = @(); for ($i = $at + 1; $i -lt $lines.Count -and $lines[$i] -notmatch '^#'; $i++) { if ($lines[$i] -match '^\s*- (.+)$') { $pts += ($Matches[1] -replace '\*\*', '' -replace '`', '').Trim() } }
    if (-not $pts) { throw "CHANGELOG.md: the section $Version has no points" }
    $Notes = $pts -join "`n"
}
$out = Join-Path ([IO.Path]::GetTempPath()) ('mxbupd-' + [guid]::NewGuid().ToString('N')); New-Item -ItemType Directory $out | Out-Null
try {
    # ---- the ZIP
    $zipName = "$Name-$Version.zip"; $zipPath = Join-Path $out $zipName
    if ($Zip) { if (-not (Test-Path -LiteralPath $Zip)) { throw "ZIP not found: $Zip" }; Copy-Item -LiteralPath $Zip $zipPath }
    elseif ($Stage) { if (-not (Test-Path -LiteralPath $Stage)) { throw "folder not found: $Stage" }; [IO.Compression.ZipFile]::CreateFromDirectory($Stage, $zipPath, 'Optimal', $false) }
    else { throw 'pass -Zip <update zip> or -Stage <folder with the plugin files>' }
    $sha = (Get-FileHash -LiteralPath $zipPath -Algorithm SHA256).Hash.ToLowerInvariant()
    $z = [IO.Compression.ZipFile]::OpenRead($zipPath)
    try {
        $e = $z.Entries | Where-Object { ($_.FullName -replace '\\', '/') -eq $CoreEntry } | Select-Object -First 1
        if (-not $e) { throw "$CoreEntry missing in the ZIP" }
        $st = $e.Open(); $hs = [Security.Cryptography.SHA256]::Create()
        try { $coreSha = (($hs.ComputeHash($st) | ForEach-Object { $_.ToString('x2') }) -join '') } finally { $st.Dispose(); $hs.Dispose() }
    } finally { $z.Dispose() }
    # ---- the description + signature
    function J([string]$s) { '"' + ($s -replace '\\', '\\' -replace '"', '\"' -replace "`r?`n", '\n') + '"' }
    $json = '{"version":' + (J $Version) + ',"file":' + (J $zipName) + ',"sha256":' + (J $sha) + ',"core_sha256":' + (J $coreSha) + ',"size":' + (Get-Item -LiteralPath $zipPath).Length +
            ',"min_loader":' + $MinLoader + ',"date":' + (J (Get-Date -Format 'yyyy-MM-dd')) + ',"notes":' + (J $Notes) + $(if ($Restart) { ',"restart":true' } else { '' }) + '}'
    $bytes = (New-Object Text.UTF8Encoding $false).GetBytes($json)
    if (-not $Key) { $sec = [Environment]::GetEnvironmentVariable('MXBUI_SECRETS'); if (-not $sec) { throw "pass -Key or set MXBUI_SECRETS (the folder with $KeyFile)" }; $Key = Join-Path $sec $KeyFile }
    $blob = [Security.Cryptography.ProtectedData]::Unprotect([IO.File]::ReadAllBytes($Key), $null, [Security.Cryptography.DataProtectionScope]::CurrentUser)
    try {
        $k = [Security.Cryptography.CngKey]::Import($blob, [Security.Cryptography.CngKeyBlobFormat]::EccPrivateBlob)
        $ec = New-Object Security.Cryptography.ECDsaCng $k; $ec.HashAlgorithm = [Security.Cryptography.CngAlgorithm]::Sha256
        $sig = $ec.SignData($bytes)
        # the signature must verify with the public key compiled into the plugin (MXBUI_UPDATE_INFO "key")
        $pubHex = [regex]::Match((Get-Content -LiteralPath (Join-Path $root $InfoFile) -Raw), '\\"key\\":\\"([0-9a-f]{128})\\"').Groups[1].Value
        if (-not $pubHex) { throw "no public key in MXBUI_UPDATE_INFO ($InfoFile)" }
        $xy = [byte[]]::new(64); for ($i = 0; $i -lt 64; $i++) { $xy[$i] = [Convert]::ToByte($pubHex.Substring($i * 2, 2), 16) }
        $pk = [Security.Cryptography.CngKey]::Import(([byte[]](0x45, 0x43, 0x53, 0x31, 0x20, 0, 0, 0) + $xy), [Security.Cryptography.CngKeyBlobFormat]::EccPublicBlob)
        $pv = New-Object Security.Cryptography.ECDsaCng $pk; $pv.HashAlgorithm = [Security.Cryptography.CngAlgorithm]::Sha256
        if (-not $pv.VerifyData($bytes, $sig)) { throw 'the key does not match the public key in MXBUI_UPDATE_INFO - nothing published' }
    } finally { [Array]::Clear($blob, 0, $blob.Length) }
    $sigText = [Convert]::ToBase64String($sig)
    $descs = @()
    foreach ($n in $(if ($Channel -eq 'stable') { @($Name, "$Name-preview") } else { @("$Name-preview") })) {
        $p = Join-Path $out "$n.json"; [IO.File]::WriteAllBytes($p, $bytes); [IO.File]::WriteAllText("$p.sig", $sigText, (New-Object Text.UTF8Encoding $false)); $descs += $p, "$p.sig"
    }
    $files = @($zipPath) + $descs
    if ($DryRun) {
        $keep = Join-Path ([IO.Path]::GetTempPath()) ("$Name-dryrun"); New-Item -ItemType Directory -Force $keep | Out-Null; Copy-Item $files $keep -Force
        "DRY RUN $Channel $Version on $Repo - signature valid, files in ${keep}:"; $files | ForEach-Object { '  ' + (Split-Path $_ -Leaf) }; "sha256 $sha"; return
    }
    $tags = @(& $gh release list --repo $Repo --limit 200 --json tagName --jq '.[].tagName')
    if ($tags -notcontains 'updates') {
        & $gh release create updates --repo $Repo --prerelease --title 'Update channel (used by the game)' --notes "The files MXB-UI checks for updates of this plugin: $Name.json (Stable), $Name-preview.json (Preview), each signed (.sig), and the update packages they name. Nothing to download here - MXB-UI's update window offers them." $zipPath
    } else { & $gh release upload updates --repo $Repo --clobber $zipPath }   # (the ZIP first: no description points at a missing file)
    if ($LASTEXITCODE -ne 0) { throw 'upload of the update package failed' }
    & $gh release upload updates --repo $Repo --clobber @descs
    if ($LASTEXITCODE -ne 0) { throw 'upload of the update descriptions failed' }
    "update channel ($Channel): $Version - https://github.com/$Repo/releases/download/updates/ ($zipName, sha256 $sha)"
} finally { Remove-Item -LiteralPath $out -Recurse -Force -ErrorAction SilentlyContinue }
