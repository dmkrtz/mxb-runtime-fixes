param([Parameter(Mandatory)][string]$Original)
$ErrorActionPreference='Stop'
$root = Join-Path $env:TEMP ([guid]::NewGuid().ToString())
$p = New-Item -ItemType Directory -Path "$root\plugins"
$tool = Join-Path $PSScriptRoot '..\tools\Switch-MxbFix.ps1'
$a="$p\mxbfix.dlo"
$b="$a.disabled"
New-Item -ItemType File -Path "$root\mxbikes.exe","$p\mxb_fixes.dlo" | Out-Null
Copy-Item -LiteralPath $Original -Destination $a
& $tool -Game $root -WhatIf
if (!(Test-Path $a)) {throw 'preview'}
& $tool -Game $root -Confirm:$false
if ((Test-Path $a) -or !(Test-Path $b)) {throw 'disable'}
& $tool -Game $root -Confirm:$false
& $tool -Game $root -Restore -Confirm:$false
if ((Get-FileHash $a).Hash -ne (Get-FileHash $Original).Hash) {throw 'restore'}
Copy-Item $a $b
try {& $tool -Game $root -Confirm:$false; throw 'collision'} catch {if ($_ -notlike '*Will not overwrite*'){throw}}
Rename-Item $b 'saved'
Set-Content $a 'unknown'
try {& $tool -Game $root -Confirm:$false; throw 'unknown'} catch {if ($_ -notlike '*Unrecognized*'){throw}}
if ((Get-Content $a) -ne 'unknown') {throw 'changed'}
'PASS'
