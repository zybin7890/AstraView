# Only for regenerating the synthetic test corpus. The app does not use bpgenc.
param([Parameter(Mandatory)][string]$Encoder)
$ErrorActionPreference = 'Stop'
$encoderPath = (Resolve-Path -LiteralPath $Encoder).Path
$destination = Join-Path $PSScriptRoot fixtures
$scratch = Join-Path $PWD 'fixture-source'
New-Item -ItemType Directory -Force $destination, $scratch | Out-Null
Add-Type -AssemblyName System.Drawing
foreach ($index in -1..2) {
    $format = if ($index -lt 0) { 'Format24bppRgb' } else { 'Format32bppArgb' }
    $bitmap = [Drawing.Bitmap]::new(93, 67, [Drawing.Imaging.PixelFormat]::$format)
    $color = @('#D42137','#1BBA65','#475AFF')[[Math]::Max($index,0)]
    $rgb = [Drawing.ColorTranslator]::FromHtml($color)
    $canvas = [Drawing.Graphics]::FromImage($bitmap)
    $canvas.Clear($rgb)
    $canvas.Dispose()
    for ($y=0; $y -lt 67; $y++) {
        for ($x=0; $x -lt 93; $x++) {
            if ($index -ge 0 -and $y -lt 10) {
                $bitmap.SetPixel($x,$y,[Drawing.Color]::FromArgb((($x * 3) % 256), $rgb))
            }
            if ($x -gt 80 -and $y -gt 50) {
                $bitmap.SetPixel($x,$y,[Drawing.Color]::FromArgb(255,47,172,231))
            }
        }
    }
    $bitmap.Save((Join-Path $scratch "frame$index.png"), [Drawing.Imaging.ImageFormat]::Png)
    $bitmap.Dispose()
}
Set-Content (Join-Path $scratch 'duration.txt') -Value @('8','12','20') -Encoding ascii
function New-BpgFixture([string]$Name, [string]$InputFile, [string[]]$Options) {
    & $encoderPath -m 1 @Options -o (Join-Path $destination "$Name.bpg") (Join-Path $scratch $InputFile)
    if ($LASTEXITCODE -ne 0) { throw "Encoding $Name failed" }
}
New-BpgFixture rgb frame-1.png @('-lossless','-c','rgb')
New-BpgFixture yuv frame-1.png @('-q','12','-f','420')
New-BpgFixture alpha frame0.png @('-lossless','-c','rgb')
New-BpgFixture tenbit frame-1.png @('-b','10','-q','6','-f','422','-c','ycbcr_bt709','-limitedrange')
New-BpgFixture twelve frame-1.png @('-q','4','-f','444','-b','12','-c','ycgco')
New-BpgFixture premul frame0.png @('-q','0','-c','rgb','-premul','-f','444')
New-BpgFixture regular 'frame%d.png' @('-q','10','-a','-fps','20','-f','420')
New-BpgFixture sequence 'frame%d.png' @('-lossless','-c','rgb','-a','-loop','3','-delayfile',(Join-Path $scratch 'duration.txt'))
