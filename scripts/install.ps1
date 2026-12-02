# Instala o Backbeat Studio para o usuário atual (sem precisar de administrador):
#   - copia o Backbeat Studio.exe (Release) para %LOCALAPPDATA%\Programs\Backbeat Studio
#   - cria atalhos em Área de Trabalho\Programs e no menu Iniciar
#   - remove a instalação e os atalhos antigos "Backbeat"
# Uso:  .\scripts\install.ps1            (compila antes)
#       .\scripts\install.ps1 -NoBuild   (usa o build que já existe)
#       .\scripts\install.ps1 -Uninstall (remove programa e atalhos; seus dados em %APPDATA%\Backbeat ficam)
param(
    [switch]$NoBuild,
    [switch]$Uninstall
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$target = Join-Path $env:LOCALAPPDATA 'Programs\Backbeat Studio'
$oldTarget = Join-Path $env:LOCALAPPDATA 'Programs\Backbeat'
$desktop = [Environment]::GetFolderPath('Desktop')
$startDir = [Environment]::GetFolderPath('Programs')
$desktopDir = Join-Path $desktop 'Programs'
$desktopLink = Join-Path $desktopDir 'Backbeat Studio.lnk'
$startLink = Join-Path $startDir 'Backbeat Studio.lnk'
# atalhos antigos (nome Backbeat, e os soltos na área de trabalho de versões antigas)
$oldLinks = @(
    (Join-Path $desktop 'Backbeat.lnk'), (Join-Path $desktop 'Backbeat Studio.lnk'),
    (Join-Path $desktopDir 'Backbeat.lnk'), (Join-Path $startDir 'Backbeat.lnk'))

function Test-Running {
    return [bool](Get-Process 'Backbeat Studio', 'Backbeat' -ErrorAction SilentlyContinue)
}

if ($Uninstall) {
    if (Test-Running) { throw 'Feche o Backbeat Studio antes de desinstalar.' }
    Remove-Item (@($desktopLink, $startLink) + $oldLinks) -ErrorAction SilentlyContinue
    Remove-Item $target, $oldTarget -Recurse -Force -ErrorAction SilentlyContinue
    Write-Host 'Backbeat Studio removido (dados em %APPDATA%\Backbeat foram mantidos).'
    return
}

if (-not $NoBuild) {
    & (Join-Path $PSScriptRoot 'build.ps1')
    if ($LASTEXITCODE -ne 0) { throw 'Falha na compilação.' }
}

$exe = Join-Path $root 'build\Backbeat_artefacts\Release\Backbeat Studio.exe'
if (-not (Test-Path $exe)) { throw "Não encontrei $exe. Rode sem -NoBuild." }

if (Test-Running) { throw 'Feche o Backbeat Studio antes de instalar a nova versão.' }

New-Item -ItemType Directory -Force $target, $desktopDir | Out-Null
Copy-Item $exe (Join-Path $target 'Backbeat Studio.exe') -Force
Copy-Item (Join-Path $root 'README.md') (Join-Path $target 'LEIA-ME.md') -Force
foreach ($doc in 'LICENSE', 'THIRD-PARTY-NOTICES.md') { Copy-Item (Join-Path $root $doc) $target -Force }
# amostras dos sons gravados (o app procura <pasta do exe>\samples)
$samplesTarget = Join-Path $target 'samples'
Remove-Item $samplesTarget -Recurse -Force -ErrorAction SilentlyContinue
Copy-Item (Join-Path $root 'assets\samples') $samplesTarget -Recurse -Force
# músicas embutidas do Praticar (o app procura <pasta do exe>\songs)
$songsTarget = Join-Path $target 'songs'
Remove-Item $songsTarget -Recurse -Force -ErrorAction SilentlyContinue
Copy-Item (Join-Path $root 'assets\songs') $songsTarget -Recurse -Force
Remove-Item $oldLinks -ErrorAction SilentlyContinue
Remove-Item $oldTarget -Recurse -Force -ErrorAction SilentlyContinue

$shell = New-Object -ComObject WScript.Shell
foreach ($link in @($desktopLink, $startLink)) {
    $s = $shell.CreateShortcut($link)
    $s.TargetPath = Join-Path $target 'Backbeat Studio.exe'
    $s.WorkingDirectory = $target
    $s.Description = 'Backbeat Studio: bateria, gravação, teclado, looper e prática'
    $s.IconLocation = (Join-Path $target 'Backbeat Studio.exe') + ',0'
    $s.Save()
}

Write-Host "Instalado em $target"
Write-Host "Atalhos: $desktopLink"
Write-Host "         $startLink"
