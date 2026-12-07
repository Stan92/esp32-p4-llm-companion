# Compile, flashe, puis redemarre la carte N fois en comptant les plantages ("Guru Meditation").
#
# Usage (PowerShell ordinaire, depuis llm\firmware\companion) :
#     .\tools\stabilite.ps1 -Nom essai -N 24
#
# Une configuration n'est declaree stable qu'apres au moins 24 demarrages sans plantage :
# une serie de 12 a deja donne un faux "stable" (le defaut ne se montrait qu'une fois sur dix).
# Les logs de chaque demarrage vont dans %TEMP%\companion-stabilite.
param([string]$Nom = "stab", [int]$N = 24)

Set-Location (Split-Path $PSScriptRoot -Parent)
. "C:\Espressif\tools\Microsoft.v6.1.1.PowerShell_profile.ps1" *> $null
$S = Join-Path $env:TEMP "companion-stabilite"
New-Item -ItemType Directory -Force $S | Out-Null

$build = idf.py build 2>&1
$build | Select-String -Pattern "error|FAILED" | Where-Object { $_ -notmatch "ccache|Building" } | Select-Object -First 10 | ForEach-Object { $_.Line }
if (-not ($build | Select-String -Pattern "Project build complete")) { "COMPILATION RATEE"; exit 1 }

python -m esptool --chip esp32p4 -p COM6 -b 460800 --before default-reset --after no-reset write-flash --flash-mode dio --flash-size 16MB --flash-freq 80m 0x10000 build\companion.bin 2>&1 | Select-String -Pattern "rror" | ForEach-Object { $_.Line }

$total = 0
foreach ($i in 1..$N) {
    python tools\capture.py COM6 "$S\$Nom-$i.log" 400
    $l = Get-Content "$S\$Nom-$i.log" -Encoding utf8
    $g = @($l | Select-String -Pattern "Guru Meditation").Count
    if ($g -gt 0) { $total += 1 }
    $m = ($l | Select-String -Pattern "^MESURE" | Select-Object -Last 1).Line
    "essai $i : plantages=$g | $m"
}
"TOTAL : $total demarrage(s) avec plantage sur $N"
