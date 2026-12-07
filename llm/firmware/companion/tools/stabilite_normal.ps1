# =============================================================================
# stabilite_normal.ps1 — Stabilité du firmware en usage normal
# =============================================================================
# stabilite.ps1 s'arrête à la ligne FIN. Depuis le démarrage rapide, cette ligne arrive
# au bout de 3 secondes, AVANT la connexion Wi-Fi (faite en arrière-plan). Ce script-ci
# observe donc chaque démarrage pendant une durée fixe, pour couvrir aussi la connexion
# et la première météo.
#
# Usage (depuis n'importe où) :  .\tools\stabilite_normal.ps1 -Nom essai -N 24 -Secondes 25
# Il ne compile pas et ne flashe pas : il juge le firmware déjà sur la carte.
# =============================================================================
param([string]$Nom = "normal", [int]$N = 24, [int]$Secondes = 25)

Set-Location (Split-Path $PSScriptRoot -Parent)
$S = Join-Path $env:TEMP "companion-stabilite"
New-Item -ItemType Directory -Force $S | Out-Null

$plantages = 0
$connexions = 0
foreach ($i in 1..$N) {
    python tools\capture_duree.py COM6 "$S\$Nom-$i.log" $Secondes | Out-Null
    $l = Get-Content "$S\$Nom-$i.log" -Encoding utf8
    $g = @($l | Select-String -Pattern "Guru Meditation").Count
    $w = @($l | Select-String -Pattern "^WIFI\|reseau enregistre\|.*connect").Count
    $m = @($l | Select-String -Pattern "Meteo obtenue").Count
    if ($g -gt 0) { $plantages += 1 }
    if ($w -gt 0) { $connexions += 1 }
    "essai $i : plantages=$g | wifi=$w | meteo=$m"
}
"TOTAL : $plantages demarrage(s) avec plantage sur $N ; $connexions connexion(s) Wi-Fi sur $N"
