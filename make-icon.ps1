# Builds Lane's icons from Lane-icon-source.png (the red microphone artwork):
#   Lane.ico (16-256 px, for the tray and the exe) and, with -AndroidRes, the phone launcher icons.
param([string]$AndroidRes)
Add-Type -AssemblyName System.Drawing
$src = [System.Drawing.Image]::FromFile((Join-Path $PSScriptRoot 'Lane-icon-source.png'))

function New-Frame([int]$s, [double]$corner = 0.22) {
  $bmp = New-Object System.Drawing.Bitmap $s, $s, ([System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $g.SmoothingMode = 'AntiAlias'; $g.InterpolationMode = 'HighQualityBicubic'; $g.PixelOffsetMode = 'HighQuality'
  if ($corner -gt 0) {   # rounded tile so it sits well in the tray and Explorer
    $r = $s * $corner; $p = New-Object System.Drawing.Drawing2D.GraphicsPath
    $p.AddArc(0, 0, 2*$r, 2*$r, 180, 90); $p.AddArc($s-2*$r, 0, 2*$r, 2*$r, 270, 90)
    $p.AddArc($s-2*$r, $s-2*$r, 2*$r, 2*$r, 0, 90); $p.AddArc(0, $s-2*$r, 2*$r, 2*$r, 90, 90); $p.CloseFigure()
    $g.SetClip($p)
  }
  $g.DrawImage($src, 0, 0, $s, $s)
  $g.Dispose()
  $ms = New-Object System.IO.MemoryStream
  $bmp.Save($ms, [System.Drawing.Imaging.ImageFormat]::Png); $bmp.Dispose()
  , $ms.ToArray()
}

if ($AndroidRes) {
  # Android launchers apply their own mask, so these are full square images.
  foreach ($d in @{ mdpi = 48; hdpi = 72; xhdpi = 96; xxhdpi = 144; xxxhdpi = 192 }.GetEnumerator()) {
    $dir = Join-Path $AndroidRes "mipmap-$($d.Key)"; New-Item -ItemType Directory -Force $dir | Out-Null
    [System.IO.File]::WriteAllBytes((Join-Path $dir 'ic_launcher.png'), (New-Frame $d.Value 0))
  }
  $src.Dispose(); "wrote Android icons"; return
}

$sizes = 16, 20, 24, 32, 40, 48, 64, 256
$frames = foreach ($s in $sizes) { , (New-Frame $s) }
$out = Join-Path $PSScriptRoot 'Lane.ico'
$fs = [System.IO.File]::Create($out); $bw = New-Object System.IO.BinaryWriter $fs
$bw.Write([UInt16]0); $bw.Write([UInt16]1); $bw.Write([UInt16]$sizes.Count)
$offset = 6 + 16 * $sizes.Count
for ($i = 0; $i -lt $sizes.Count; $i++) {
  $s = $sizes[$i]; $d = $frames[$i]; $b = [byte]($(if ($s -ge 256) { 0 } else { $s }))
  $bw.Write($b); $bw.Write($b); $bw.Write([byte]0); $bw.Write([byte]0); $bw.Write([UInt16]1); $bw.Write([UInt16]32)
  $bw.Write([UInt32]$d.Length); $bw.Write([UInt32]$offset); $offset += $d.Length
}
foreach ($d in $frames) { $bw.Write($d) }
$bw.Close(); $src.Dispose()
"wrote $out"
