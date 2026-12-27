# Does the packaged SurView start on a computer that has none of its libraries? Opens two photographs of an
# example with nothing but Windows on the path, and takes a picture of the screen for somebody to look at.
#
#   check-runs.ps1 <unpacked folder> <folder for the picture>
#
# A computer without a graphics card, as GitHub's, needs Mesa's opengl32.dll beside SurView.exe for this.
param([string]$Folder, [string]$Out)
$ErrorActionPreference = 'Stop'
New-Item -ItemType Directory -Force $Out | Out-Null
$env:PATH = "$env:SystemRoot\System32;$env:SystemRoot"
$photos = Get-ChildItem "$Folder\share\surview\examples\synthetic" -Filter translation_*.tif | Sort-Object Name | Select-Object -First 2
if ($photos.Count -lt 2) { throw "no example photographs in $Folder" }
$run = Start-Process "$Folder\bin\SurView.exe" -ArgumentList ($photos | ForEach-Object { "`"$($_.FullName)`"" }) -PassThru
Start-Sleep 20
Add-Type -AssemblyName System.Windows.Forms, System.Drawing
$screen = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
$picture = New-Object System.Drawing.Bitmap $screen.Width, $screen.Height
[System.Drawing.Graphics]::FromImage($picture).CopyFromScreen($screen.Location, [System.Drawing.Point]::Empty, $screen.Size)
$picture.Save("$Out\started.png")
if ($run.HasExited) { throw "SurView ended by itself, with $($run.ExitCode)" }
$run.Refresh()
"Window: '$($run.MainWindowTitle)'"
if ($run.MainWindowTitle -notmatch 'SurView') { throw 'no window of SurView' }
$run.Kill()
