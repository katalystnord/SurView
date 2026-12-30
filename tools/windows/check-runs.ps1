# Does the packaged SurView work on a computer that has none of its libraries? Opens two photographs of an
# example with nothing but Windows on the path, measures them, and looks at the picture.
#
#   check-runs.ps1 <unpacked folder> <folder for the pictures>
#
# A computer without a graphics card, as GitHub's, needs Mesa's opengl32.dll beside SurView.exe for this. It is told
# to draw on the processor: left to choose, it picks a driver that ends the program (2026-12-27).
param([string]$Folder, [string]$Out)
$ErrorActionPreference = 'Stop'
$Folder = (Resolve-Path $Folder).Path
$Out = (New-Item -ItemType Directory -Force $Out).FullName
$env:PATH = "$env:SystemRoot\System32;$env:SystemRoot"
$env:GALLIUM_DRIVER = 'llvmpipe'
Add-Type -AssemblyName System.Windows.Forms, System.Drawing
Add-Type 'using System; using System.Runtime.InteropServices; public class Window {
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr w);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr w, int how);
  }'

# The share of the picture in the middle in any color, percent: a map has it, a gray photograph has not.
# ⚑ Places here are for GitHub's screen, 1024 by 768.
function Picture($name) {
    $screen = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
    $picture = New-Object System.Drawing.Bitmap $screen.Width, $screen.Height
    [System.Drawing.Graphics]::FromImage($picture).CopyFromScreen($screen.Location, [System.Drawing.Point]::Empty, $screen.Size)
    $picture.Save("$Out\$name.png")
    $colored = 0; $all = 0
    for ($y = 230; $y -lt 310; $y += 4) {
        for ($x = 310; $x -lt 550; $x += 4) {
            $all++
            $at = $picture.GetPixel($x, $y); $three = $at.R, $at.G, $at.B | Measure-Object -Minimum -Maximum
            if ($three.Maximum - $three.Minimum -gt 30) { $colored++ }
        }
    }
    100.0 * $colored / $all
}

$photos = Get-ChildItem "$Folder\share\surview\examples\synthetic" -Filter translation_*.tif | Sort-Object Name | Select-Object -First 2
if ($photos.Count -lt 2) { throw "no example photographs in $Folder" }
$run = Start-Process "$Folder\bin\SurView.exe" -ArgumentList ($photos | ForEach-Object { "`"$($_.FullName)`"" }) -PassThru
$null = $run.Handle
Start-Sleep 12
if ($run.HasExited) { throw "SurView ended by itself, with $($run.ExitCode)" }
$run.Refresh()
if ($run.MainWindowTitle -notmatch 'SurView') { throw "no window of SurView, but '$($run.MainWindowTitle)'" }
$null = [Window]::ShowWindow($run.MainWindowHandle, 3)
$null = [Window]::SetForegroundWindow($run.MainWindowHandle)
Start-Sleep 2
$before = Picture 'started'
# Run Correlation, by its key: its place on the screen changes whenever the toolbars do.
[System.Windows.Forms.SendKeys]::SendWait('{F5}')
Start-Sleep 15
$after = Picture 'measured'
if ($run.HasExited) { throw "SurView ended while it measured, with $($run.ExitCode)" }
$run.Kill()
"colors over $([math]::Round($before, 1)) percent of the middle before, $([math]::Round($after, 1)) after"
if ($after -lt $before + 10) { throw 'no map appeared' }
'opens and measures'
