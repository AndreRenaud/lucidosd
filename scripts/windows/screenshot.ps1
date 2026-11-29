# Captures the README screenshot on a real Windows desktop. Run by the
# Windows GitHub Actions workflow (.github/workflows/windows.yml) after the
# build; use scripts/screenshots.sh windows to trigger it and fetch the
# result.
#
# Minimises all windows (the runner's console would otherwise cover the
# desktop), shows an OSD at the bottom centre, just above the Start button
# on the centred taskbar, and saves:
#   docs/screenshots/windows.png        cropped screenshot for the README
#   build/windows-screenshot/full.png   the whole screen

param(
    [string]$Exe = "tests\osd_show.exe",
    [string]$OutDir = "build\windows-screenshot",
    [string]$Dest = "docs\screenshots\windows.png"
)

$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.Drawing, System.Windows.Forms

# Keep these in sync with scripts/screenshots.sh
$Text = [char]::ConvertFromUtf32(0x1F50A) # Speaker symbol
$Color = "00FF00FF"
$Font = "Monaco"
$Size = 36
$Bar = "bar=0.75"
$CropWidth = 520
$CropHeight = 220

New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
(New-Object -ComObject Shell.Application).MinimizeAll()
Start-Sleep -Seconds 2
New-Item -ItemType Directory -Force -Path (Split-Path $Dest) | Out-Null

# osd_show prints "SHOWN ..." once the OSD is up, then waits for a line on
# stdin before exiting
$psi = New-Object System.Diagnostics.ProcessStartInfo
$psi.FileName = (Resolve-Path $Exe).Path
$psi.Arguments = "`"$Text`" $Color $Font $Size BOTTOM_CENTER $Bar"
$psi.UseShellExecute = $false
$psi.RedirectStandardInput = $true
$psi.RedirectStandardOutput = $true
$proc = [System.Diagnostics.Process]::Start($psi)

# Other lines (e.g. "MONITORS 1") come first
do {
    $line = $proc.StandardOutput.ReadLine()
    Write-Host "osd_show: $line"
} while ($null -ne $line -and $line -notlike "SHOWN*" -and $line -notlike "ERROR*")
if ($line -notlike "SHOWN*") {
    throw "osd_show failed: $line"
}
Start-Sleep -Seconds 2

$bounds = [System.Windows.Forms.Screen]::PrimaryScreen.Bounds
Write-Host "Screen: $($bounds.Width)x$($bounds.Height)"
$bitmap = New-Object System.Drawing.Bitmap $bounds.Width, $bounds.Height
$graphics = [System.Drawing.Graphics]::FromImage($bitmap)
$graphics.CopyFromScreen($bounds.Location, [System.Drawing.Point]::Empty,
    $bounds.Size)
$bitmap.Save((Join-Path $OutDir "full.png"),
    [System.Drawing.Imaging.ImageFormat]::Png)

# Bottom centre: the OSD and the Start button
$cropX = [int](($bounds.Width - $CropWidth) / 2)
$cropY = $bounds.Height - $CropHeight
$crop = New-Object System.Drawing.Rectangle $cropX, $cropY, $CropWidth,
    $CropHeight
$bitmap.Clone($crop, $bitmap.PixelFormat).Save($Dest,
    [System.Drawing.Imaging.ImageFormat]::Png)
Write-Host "Saved $Dest"

$proc.StandardInput.WriteLine()
if (-not $proc.WaitForExit(10000)) {
    $proc.Kill()
}
