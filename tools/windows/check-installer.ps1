# The installer as a user has it: installs without a question, for this user alone, runs, and leaves nothing behind.
#
#   check-installer.ps1 <SurView-...-windows-x86_64.exe> <folder with Mesa's libraries> <folder for the pictures>
param([string]$Installer, [string]$Mesa, [string]$Out)
$ErrorActionPreference = 'Stop'
$at = Join-Path $env:RUNNER_TEMP 'SurView installed'
$did = Start-Process (Resolve-Path $Installer).Path -ArgumentList '/S', '/CurrentUser', "/D=$at" -Wait -PassThru
if ($did.ExitCode -ne 0 -or -not (Test-Path "$at\bin\SurView.exe")) { throw "the installer ended with $($did.ExitCode)" }
$menu = Join-Path $env:APPDATA 'Microsoft\Windows\Start Menu\Programs'
if (-not (Get-ChildItem -Recurse -Filter 'SurView*.lnk' $menu)) { throw 'it is not in the Start menu' }
$carried = (Get-ChildItem "$at\bin").Name
Get-ChildItem $Mesa -Filter *.dll | Where-Object { $_.Name -notin $carried } | Copy-Item -Destination "$at\bin"
& "$PSScriptRoot\check-runs.ps1" $at $Out
Start-Sleep 2
Get-ChildItem "$at\bin" | Where-Object { $_.Name -notin $carried } | Remove-Item
$did = Start-Process "$at\Uninstall.exe" -ArgumentList '/S', "_?=$at" -Wait -PassThru
$left = @(Get-ChildItem -Recurse -File $at | Where-Object { $_.Name -ne 'Uninstall.exe' })
if ($did.ExitCode -ne 0 -or $left.Count) { throw "taking it away ended with $($did.ExitCode) and left $($left.Count) files" }
if (Get-ChildItem -Recurse -Filter 'SurView*.lnk' $menu) { throw 'it is still in the Start menu' }
'installs, measures and goes'
