# Monta dist\shvr-vX.Y.Z.zip com o que vai na pasta do jogo. Uso: scripts\package.ps1 X.Y.Z
# Rode scripts\build.bat e scripts\install.ps1 antes (o install baixa e confere o Ultimate ASI Loader).
param([Parameter(Mandatory)][string]$Version)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$asi = Join-Path $root 'build\src\shvr\shvr.asi'
$loader = Join-Path $root 'build\loader\v10.1.3\dinput8.dll'
foreach ($f in $asi, $loader) { if (-not (Test-Path $f)) { throw "Falta $f" } }
$dist = Join-Path $root 'dist'
$out = Join-Path $dist 'shvr'
if (Test-Path $dist) { Remove-Item -Recurse -Force $dist }
New-Item -ItemType Directory -Force $out | Out-Null
Copy-Item $asi, $loader $out
# o ini do repositorio, nao o da pasta do jogo
if (git -C $root status --porcelain src/shvr/shvr.ini) { throw 'src\shvr\shvr.ini tem mudancas sem commit' }
Copy-Item (Join-Path $root 'src\shvr\shvr.ini') $out
Copy-Item (Join-Path $PSScriptRoot 'LEIA-ME.txt') (Join-Path $out 'shvr-LEIA-ME.txt')
Copy-Item -Recurse (Join-Path $PSScriptRoot 'licencas') (Join-Path $out 'shvr-licencas')
$zip = Join-Path $dist "shvr-v$Version.zip"
Compress-Archive -Path (Join-Path $out '*') -DestinationPath $zip -Force
Write-Host "Gerado $zip"
