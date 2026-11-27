# Cria um projeto de timeline de teste (4 faixas com WAVs de seno curtos e um clipe ausente) para conferir a
# pagina Gravar com o modo captura, sem abrir janela:
#   .\scripts\timeline-fixture.ps1 -Out $env:TEMP\bb-fixture
#   $env:BACKBEAT_DATA = "$env:TEMP\bb-dados"
#   & "build\Backbeat_artefacts\Release\Backbeat Studio.exe" --shot=gravar.png --modo=gravar --tamanho=1440x900 --projeto=$env:TEMP\bb-fixture
param([Parameter(Mandatory = $true)][string]$Out)

$ErrorActionPreference = 'Stop'

Add-Type -TypeDefinition @'
using System;
using System.IO;
public static class FixtureWav
{
    // kind: 0 = batidas que decaem (bateria), 1 = seno com tremolo, 2 = acordes que decaem, 3 = mistura de senos
    public static void Write (string path, int seconds, int kind)
    {
        const int rate = 48000;
        int frames = rate * seconds;
        using (var w = new BinaryWriter (File.Create (path)))
        {
            int data = frames * 4;
            w.Write (new[] { (byte) 'R', (byte) 'I', (byte) 'F', (byte) 'F' }); w.Write (36 + data);
            w.Write (new[] { (byte) 'W', (byte) 'A', (byte) 'V', (byte) 'E', (byte) 'f', (byte) 'm', (byte) 't', (byte) ' ' });
            w.Write (16); w.Write ((short) 1); w.Write ((short) 2); w.Write (rate); w.Write (rate * 4); w.Write ((short) 4); w.Write ((short) 16);
            w.Write (new[] { (byte) 'd', (byte) 'a', (byte) 't', (byte) 'a' }); w.Write (data);
            for (int i = 0; i < frames; ++i)
            {
                double t = (double) i / rate, v;
                if (kind == 0)      { double b = t % 0.5; v = Math.Sin (2 * Math.PI * 70 * t) * Math.Exp (-b * 14) * ((int) (t / 0.5) % 4 == 0 ? 0.9 : 0.5); }
                else if (kind == 1) { v = 0.55 * Math.Sin (2 * Math.PI * 220 * t) * (0.6 + 0.4 * Math.Sin (2 * Math.PI * 0.7 * t)); }
                else if (kind == 2) { double b = t % 1.0; v = 0.6 * Math.Exp (-b * 3) * (Math.Sin (2 * Math.PI * 262 * t) + Math.Sin (2 * Math.PI * 330 * t)) * 0.5; }
                else                { v = 0.35 * (Math.Sin (2 * Math.PI * 110 * t) + 0.5 * Math.Sin (2 * Math.PI * 0.25 * t) * Math.Sin (2 * Math.PI * 440 * t)); }
                short s = (short) (Math.Max (-1.0, Math.Min (1.0, v)) * 32000);
                w.Write (s); w.Write (s);
            }
        }
    }
}
'@

$audio = Join-Path $Out 'audio'
$take = Join-Path $audio 'take-1'
$imported = Join-Path $audio 'importados'
New-Item -ItemType Directory -Force $take, $imported | Out-Null

[FixtureWav]::Write((Join-Path $take 'bateria.wav'), 6, 0)
[FixtureWav]::Write((Join-Path $take 'entrada-1.wav'), 5, 1)
[FixtureWav]::Write((Join-Path $take 'chrome.wav'), 7, 3)
[FixtureWav]::Write((Join-Path $imported 'Piano intro.wav'), 3, 2)
# "Piano ponte.wav" fica de fora de proposito: o clipe aparece como arquivo ausente.

$sec = 48000
function Clip($id, $file, $start, $offset, $length, $fileLength) {
    [ordered]@{ id = $id; arquivo = $file; inicio = $start; deslocamento = $offset; duracao = $length; duracaoArquivo = $fileLength }
}
function Track($id, $name, $origin, $armed, $clips) {
    [ordered]@{ id = $id; nome = $name; origem = $origin; ganhoDb = 0.0; mudo = $false; solo = $false; armada = $armed; clipes = @($clips) }
}

$project = [ordered]@{
    versao = 1; taxa = $sec; bpm = 120.0; compasso = 4
    loop = [ordered]@{ inicio = 4 * $sec; fim = 8 * $sec; ligado = $true }
    faixas = @(
        (Track 't1' 'Bateria' 'bateria' $true @(
            (Clip 'c1' 'take-1/bateria.wav' 0 0 (6 * $sec) (6 * $sec)),
            (Clip 'c2' 'take-1/bateria.wav' (7 * $sec) (2 * $sec) (3 * $sec) (6 * $sec)))),
        (Track 't2' 'Guitarra' 'entrada1' $true @(
            (Clip 'c3' 'take-1/entrada-1.wav' (1 * $sec) 0 (5 * $sec) (5 * $sec)))),
        (Track 't3' 'Teclado' 'importado' $false @(
            (Clip 'c4' 'importados/Piano intro.wav' (2 * $sec) 0 (3 * $sec) (3 * $sec)),
            (Clip 'c5' 'importados/Piano ponte.wav' (7 * $sec) 0 (2 * $sec) (2 * $sec)))),
        (Track 't4' 'Chrome' 'chrome' $false @(
            (Clip 'c6' 'take-1/chrome.wav' 0 0 (7 * $sec) (7 * $sec))))
    )
}

$json = $project | ConvertTo-Json -Depth 8
[System.IO.File]::WriteAllText((Join-Path $Out 'projeto.json'), $json, (New-Object System.Text.UTF8Encoding $false))
Write-Host "Projeto de teste em $Out"
