# Instala o Ultimate ASI Loader (como dinput8.dll) e o shvr.asi na pasta do jogo.
# Uso: powershell -ExecutionPolicy Bypass -File scripts\install.ps1 [-GameDir <pasta>] [-Uninstall]
param(
    [string]$GameDir = 'C:\GOG Games\Sherlock Holmes - The Awakened',
    [switch]$Uninstall
)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$loaderVersion = 'v10.1.3'
$cache = Join-Path $root "build\loader\$loaderVersion"
$loader = Join-Path $cache 'dinput8.dll'
$asi = Join-Path $root 'build\src\shvr\shvr.asi'

if (-not (Test-Path (Join-Path $GameDir 'game.exe'))) { throw "game.exe nao encontrado em $GameDir" }
if (Get-Process game -ErrorAction SilentlyContinue) { throw 'Feche o jogo antes.' }

if (-not (Test-Path $loader)) {
    New-Item -ItemType Directory -Force $cache | Out-Null
    $zip = Join-Path $cache 'loader.zip'
    Invoke-WebRequest -UseBasicParsing -OutFile $zip `
        "https://github.com/ThirteenAG/Ultimate-ASI-Loader/releases/download/$loaderVersion/Ultimate-ASI-Loader-NoPDB.zip"
    $expected = '388E95F7E9790E39945C25C103FB63E7F970B62DF1B84C69ECE1E374C0FE42F7'
    $got = (Get-FileHash $zip -Algorithm SHA256).Hash
    if ($got -ne $expected) { Remove-Item $zip; throw "SHA-256 do loader nao confere: $got" }
    Expand-Archive -Force $zip $cache
}

$dll = Join-Path $GameDir 'dinput8.dll'
$plugin = Join-Path $GameDir 'shvr.asi'
$ini = Join-Path $GameDir 'shvr.ini'
# Nao toca num dinput8.dll que nao seja o nosso loader (ex.: patch instalado depois).
if ((Test-Path $dll) -and (Get-FileHash $dll).Hash -ne (Get-FileHash $loader).Hash) {
    throw "Ja existe outro dinput8.dll em $GameDir; nada foi alterado."
}

if ($Uninstall) {
    Remove-Item $dll, $plugin, $ini -ErrorAction SilentlyContinue
    Write-Host 'Removido.'
    return
}
if (-not (Test-Path $asi)) { throw 'Compile antes: scripts\build.bat' }
Copy-Item $loader $dll
Copy-Item $asi $plugin
# Um shvr.ini ja existente e mantido (guarda a escolha do usuario).
if (-not (Test-Path $ini)) { Copy-Item (Join-Path $root 'src\shvr\shvr.ini') $ini }
Write-Host "Instalado em $GameDir. Log: $GameDir\shvr.log"
