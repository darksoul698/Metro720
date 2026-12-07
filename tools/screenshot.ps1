# One picture of the console from the capture card (Windows). OBS must be closed: it holds the card.
#   powershell -ExecutionPolicy Bypass -File tools\screenshot.ps1 [out.png]
param([string]$Out = "screenshot.png", [string]$Device = "UGREEN 25854")
$ffmpeg = Get-ChildItem "$env:LOCALAPPDATA\Metrodash-tools\ffmpeg" -Recurse -Filter ffmpeg.exe -ErrorAction SilentlyContinue |
	Select-Object -First 1
if (-not $ffmpeg) { throw "FFmpeg for Windows is not in $env:LOCALAPPDATA\Metrodash-tools\ffmpeg" }
# The card's first frames can be blank: two seconds are skipped.
& $ffmpeg.FullName -hide_banner -loglevel error -y -f dshow -rtbufsize 200M -i "video=$Device" -ss 2 -frames:v 1 $Out
if (-not (Test-Path $Out)) { throw "no picture" }
Get-Item $Out | Select-Object FullName, Length
