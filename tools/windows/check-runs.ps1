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
Add-Type 'using System; using System.Runtime.InteropServices; public class Mouse {
  [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr w);
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr w, int how);
  [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
  [DllImport("user32.dll")] public static extern void mouse_event(uint what, uint x, uint y, uint data, UIntPtr extra);
  public static void Click(int x, int y) { SetCursorPos(x, y); mouse_event(2, 0, 0, 0, UIntPtr.Zero); mouse_event(4, 0, 0, 0, UIntPtr.Zero); } }'

# The share of the picture in the middle in strong colors, percent: a map has them, a gray photograph has not.
# ⚑ Places here are for GitHub's screen, 1024 by 768.
function Picture($name) {
    $screen = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
    $picture = New-Object System.Drawing.Bitmap $screen.Width, $screen.Height
    [System.Drawing.Graphics]::FromImage($picture).CopyFromScreen($screen.Location, [System.Drawing.Point]::Empty, $screen.Size)
    $picture.Save("$Out\$name.png")
    $strong = 0; $all = 0
    for ($y = 230; $y -lt 310; $y += 4) {
        for ($x = 310; $x -lt 550; $x += 4) {
            $all++
            if ($picture.GetPixel($x, $y).GetSaturation() -gt 0.6) { $strong++ }
        }
    }
    100.0 * $strong / $all
}

$photos = Get-ChildItem "$Folder\share\surview\examples\synthetic" -Filter translation_*.tif | Sort-Object Name | Select-Object -First 2
if ($photos.Count -lt 2) { throw "no example photographs in $Folder" }
$run = Start-Process "$Folder\bin\SurView.exe" -ArgumentList ($photos | ForEach-Object { "`"$($_.FullName)`"" }) -PassThru
$null = $run.Handle
Start-Sleep 12
if ($run.HasExited) { throw "SurView ended by itself, with $($run.ExitCode)" }
$run.Refresh()
if ($run.MainWindowTitle -notmatch 'SurView') { throw "no window of SurView, but '$($run.MainWindowTitle)'" }
$null = [Mouse]::ShowWindow($run.MainWindowHandle, 3)
$null = [Mouse]::SetForegroundWindow($run.MainWindowHandle)
Start-Sleep 2
$before = Picture 'started'
[Mouse]::Click(855, 82)        # Run Correlation
Start-Sleep 15
$after = Picture 'measured'
if ($run.HasExited) { throw "SurView ended while it measured, with $($run.ExitCode)" }
$run.Kill()
"strong colors over $([math]::Round($before, 1)) percent of the middle before, $([math]::Round($after, 1)) after"
if ($after -lt $before + 10) { throw 'no map appeared' }
'opens and measures'
