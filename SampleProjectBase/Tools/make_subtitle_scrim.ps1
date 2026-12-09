# Generates Assets/UI/subtitle_scrim.png: white + alpha, a soft "scrim" laid behind subtitle text (HUD.cpp DrawSubtitleBox).
# Left/right END of the width fade to transparent (drawn as a 3-slice, so the fade keeps its width for any text length);
# top/bottom fade too. No hard edge anywhere = two scrims that overlap just blend.
# Run from SampleProjectBase:  powershell -File Tools/make_subtitle_scrim.ps1
Add-Type -AssemblyName System.Drawing
$W = 256; $H = 64
$END = 0.25          # share of the width that fades on each side (must match SCRIM_SRC_END in HUD.cpp)
$Y_FADE = 0.85       # how far in from top/bottom (share of half the height) the vertical fade reaches full
function SS([double]$e0, [double]$e1, [double]$x) {   # smoothstep
    $t = [math]::Min([double]1.0, [math]::Max([double]0.0, [double](($x - $e0) / ($e1 - $e0))))
    return $t * $t * (3.0 - 2.0 * $t)
}
$bmp = New-Object Drawing.Bitmap $W, $H, ([Drawing.Imaging.PixelFormat]::Format32bppArgb)
for ($y = 0; $y -lt $H; $y++) {
    $v = [math]::Min([double]($y + 0.5), [double]($H - $y - 0.5)) / ($H * 0.5)
    $ay = SS 0 $Y_FADE $v
    for ($x = 0; $x -lt $W; $x++) {
        $u = ($x + 0.5) / $W
        $ax = SS 0 1 ([math]::Min([double]$u, [double](1.0 - $u)) / $END)
        $bmp.SetPixel($x, $y, [Drawing.Color]::FromArgb([int][math]::Round(255 * $ax * $ay), 255, 255, 255))
    }
}
$bmp.Save((Join-Path $PSScriptRoot "..\Assets\UI\subtitle_scrim.png"), [Drawing.Imaging.ImageFormat]::Png)
$bmp.Dispose()
