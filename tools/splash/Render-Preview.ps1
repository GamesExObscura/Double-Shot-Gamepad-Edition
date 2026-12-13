$ErrorActionPreference='Stop'
Add-Type -AssemblyName System.Drawing
$root=$PSScriptRoot
$canvas=[Drawing.Bitmap]::new(854,480,[Drawing.Imaging.PixelFormat]::Format32bppArgb)
$graphics=[Drawing.Graphics]::FromImage($canvas)
$graphics.SmoothingMode=[Drawing.Drawing2D.SmoothingMode]::HighQuality
$graphics.InterpolationMode=[Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
$graphics.PixelOffsetMode=[Drawing.Drawing2D.PixelOffsetMode]::HighQuality
$graphics.TextRenderingHint=[Drawing.Text.TextRenderingHint]::AntiAliasGridFit
$bounds=[Drawing.Rectangle]::new(0,0,854,480)
# Exact endpoint colours from the physical GamePad blue menu.
$background=[Drawing.Drawing2D.LinearGradientBrush]::new($bounds,[Drawing.Color]::FromArgb(8,77,151),[Drawing.Color]::FromArgb(4,32,86),90.0)
$graphics.FillRectangle($background,$bounds)
$icon=[Drawing.Image]::FromFile((Join-Path $root 'DoubleShot-existing-icon.png'))
$graphics.DrawImage($icon,[Drawing.Rectangle]::new(343,68,168,168))
$format=[Drawing.StringFormat]::new()
$format.Alignment=[Drawing.StringAlignment]::Center
$format.LineAlignment=[Drawing.StringAlignment]::Center
$format.FormatFlags=[Drawing.StringFormatFlags]::NoWrap
$white=[Drawing.SolidBrush]::new([Drawing.Color]::FromArgb(233,247,255))
$title=[Drawing.Font]::new('Segoe UI',50,[Drawing.FontStyle]::Bold,[Drawing.GraphicsUnit]::Pixel)
$edition=[Drawing.Font]::new('Segoe UI',30,[Drawing.FontStyle]::Regular,[Drawing.GraphicsUnit]::Pixel)
$graphics.DrawString('DoubleShot',$title,$white,[Drawing.RectangleF]::new(0,258,854,72),$format)
$graphics.DrawString('Gamepad Edition',$edition,$white,[Drawing.RectangleF]::new(0,326,854,48),$format)
$canvas.Save((Join-Path $root 'DoubleShot-Gamepad-Edition-preview.png'),[Drawing.Imaging.ImageFormat]::Png)
foreach($resource in @($edition,$title,$white,$format,$icon,$background,$graphics,$canvas)){$resource.Dispose()}
Write-Output 'Rendered854x480 preview from existing DoubleShot icon and native menu colours. No firmware asset, source or installed binary changed.'
