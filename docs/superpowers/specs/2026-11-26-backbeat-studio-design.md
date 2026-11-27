# Backbeat Studio — design

Data: 2026-11-26. Mockups: https://claude.ai/artifact/JoABFjqpLKkTuoWjJ7Gytp (Gravar, Tocar; a tela Soundboard do canvas foi descartada).

## Intenção

Hoje o usuário tem vários programas de música separados e precisa abrir vários ao mesmo tempo (Backbeat para a bateria, Overtone para o teclado, Riff para as entradas...). Eles brigam pelos dispositivos de áudio e não conversam entre si. O objetivo é **um programa só**, nativo e rápido, que faz tudo isso numa janela, com um motor de áudio único.

Referências: Audacity e FL Studio no que fazem, mas **o FL Studio é complicado demais** para o usuário. A interface simples é requisito central, não acabamento.

## Metas

- Uma janela, um motor de áudio (ASIO), um lugar para configurar dispositivos (ASIO, MIDI) uma vez.
- Modos claros num trilho à esquerda, uma tarefa por tela: **Tocar, Bateria, Gravar, Looper, Praticar**.
- Barra de transporte fixa embaixo, igual em todos os modos: voltar, tocar, gravar, loop, tempo/compasso, BPM, compasso (4/4), metrônomo, contagem, medidor de saída.
- Tudo que soa em qualquer modo pode ser gravado numa faixa do modo Gravar.
- Substituir, com o tempo, Overtone, Riff e Rubato. O Backbeat atual vira o Backbeat Studio.

## Não-metas

- Soundboard: o Stinger fica de fora (decisão do usuário). Sem saída secundária/VB-CABLE.
- Partitura e tablatura: Sightline (VexFlow) e Orfeu (alphaTab) ficam como apps separados, melhorados depois.
- Arion, Fifth Circle (Flutter/celular), catálogo NUX MG-300 e Transcritor ficam fora.
- Não é um DAW completo: sem piano roll avançado, automação de parâmetros, roteamento por sends/buses, edição de plugin de efeito por faixa na primeira versão.
- Sem versão Mac/Linux por ora (Windows, ASIO, WASAPI loopback).

## Anti-metas (falha mesmo funcionando)

- Virar um FL Studio: telas lotadas, funções essenciais escondidas em menu de botão direito, janelas flutuando para todo lado.
- Áudio falhando (estalos, dropouts) por causa da interface ou de troca de modo.
- Perder as regras de tempo real do Backbeat.
- Exigir abrir um segundo programa para algo que os apps antigos faziam.

## Restrições

- Base: repo `backbeat` (C++20, JUCE 8.0.15, CMake, AGPLv3, público). Regras do `CLAUDE.md` do Backbeat valem integralmente (thread de áudio sem alocação/lock/I/O, `SpscQueue`, `DiskWriter`, `SeqLock`, textos `L"..."`, `theme::upper`, F-keys com bit 0x10000).
- Interface 100% JUCE nativa (decisão do usuário: opção B). Nada de WebView.
- Visual da família (skill `ui-style`): tokens de `ui/Theme.h`, accent azul `#5b9dff`, Geist, densidade de ferramenta desktop. Interface em português do Brasil.
- Hardware real do usuário: Behringer UMC22 (ASIO), EDRUM (MIDI), AMW Master25 (MIDI, 8 knobs, 8 pads), SSD5 (VST3).

## Abordagens consideradas

| | Abordagem | Troca | Decisão |
|---|---|---|---|
| A | Motor JUCE + telas antigas em WebView2 | Reaproveita HTML/CSS e VexFlow/alphaTab; precisa ponte tela↔motor | Recomendada pelo Claude, **não escolhida** |
| B | Tudo JUCE nativo | Mais leve, um jeito de programar; reescreve todas as telas em C++ | **Escolhida pelo usuário.** Partitura/tablatura saem do escopo, o que remove o maior custo de B |
| C | Rust (Tauri) | Joga fora o motor do Backbeat; hospedagem VST3/ASIO imatura em Rust | Descartada |

## O que o usuário decidiu

- Construir em cima do Backbeat.
- JUCE nativo (B).
- Sightline e Orfeu fora, como apps à parte.
- Direção da janela dos mockups aprovada: trilho de modos à esquerda, transporte fixo embaixo, telas Gravar/Tocar como desenhadas.
- Sem Soundboard.

## Desenho

### Janela

```
┌ barra de título 40px: logo · Backbeat Studio · sessão · status do dispositivo ┐
├────┬──────────────────────────────────────────────────────────────────────────┤
│trilho│  conteúdo do modo ativo                                                │
│76px │                                                                         │
│modos│                                                                         │
│ ⚙   │                                                                         │
├────┴──────────────────────────────────────────────────────────────────────────┤
│ transporte 64px: ⏮ ▶ ● ⟲ · 00:42.3 · compasso · BPM 92 4/4 · Metrônomo · Contagem · medidor │
└───────────────────────────────────────────────────────────────────────────────┘
```

- Trocar de modo só troca o componente central; o motor nunca para nem reinicia.
- Configurações (engrenagem no fim do trilho): dispositivo ASIO, entradas/saídas, latência, portas MIDI, pastas de plugin, pasta de gravação.
- Atalhos: os F-keys atuais do Backbeat continuam; números 1–5 (ou Ctrl+1–5) trocam de modo. **Escolha do builder**, sem conflitar com as teclas do PC usadas como pads.

### Modos e de onde vêm

| Modo | Vem de | Conteúdo (primeira versão) |
|---|---|---|
| Bateria | Backbeat (atual) | Tela atual: plugin VST3 (SSD5), mapeamento EDRUM, pads, teclado do PC |
| Gravar | Backbeat (gravação/mixer) + Riff (timeline) | Faixas estilo Audacity com origem escrita (Bateria, Entrada N, Teclado, Chrome), armar/mudo/solo, medidor, clipes com forma de onda, importar áudio, mover/aparar/apagar clipe, exportar mix |
| Tocar | Overtone | Lista de sons (sintetizados + gravados + plugins VST3 instrumento), 8 knobs, pads (bateria/acordes/funções), loops rápidos, teclado na tela; escolha da faixa de destino |
| Looper | Riff | Até 12 loops: esperar som, overdub, aparar; entradas com ganho/pan/medidor |
| Praticar | Rubato | Jogo de ritmo para teclado MIDI e pads (estilo Synthesia), dificuldades, importar MIDI, calibração, velocidade, esperar nota, loop |

### Motor

- Um `AudioEngine` (o do Backbeat), crescendo por **fontes** que somam no `mixBus`: plugin de bateria, plugin/sintetizador do Tocar, entradas da interface, Chrome, reprodução da timeline, looper, música do Praticar, metrônomo.
- Cada fonte tem faixa (`TrackId`) no mixer com ganho/mudo/solo atômicos, como hoje.
- MIDI (**escolha do Claude**): a EDRUM toca sempre a Bateria, em qualquer modo. O Master25 (teclas e pads) toca o modo aberto na tela: Tocar, Praticar ou, no Bateria/Gravar/Looper, o último som do Tocar. Uma tabela por dispositivo publicada por `SeqLock`, como a `MappingTable`.
- Fontes sempre vivas (**escolha do Claude**): os modos são só telas. O looper, a reprodução da timeline e os sons continuam tocando ao trocar de modo. Orçamento de CPU e vozes é global.
- Gravação: o `Recorder`/`DiskWriter` atual grava as faixas armadas; Gravar passa a ter timeline com posição e clipes (hoje o take é linear desde a amostra 0).
- Faixas (**escolha do Claude**): o usuário cria faixas e escolhe a origem de cada uma (Bateria, Entrada N, Tocar, Chrome). Uma pista de clipes por faixa, estilo Audacity, sem takes empilhados. Loops do Looper e do Tocar seguem o BPM do transporte e podem ser arrastados para a timeline como clipes.
- Sons do Overtone (hoje em Web Audio/AudioWorklet + amostras CC0 VCSL/FreePats) são portados para C++: vozes de sintetizador e tocador de amostras pré-carregadas na memória (nada de disco na thread de áudio).

### Fases (cada fase entrega um app usável e testado)

1. **Casca**: janela com trilho, transporte fixo e configurações; tela atual do Backbeat vira o modo Bateria e Gravar mostra o mixer/gravação atuais. Renomear para Backbeat Studio.
2. **Gravar com timeline**: clipes, posição, importar, editar, reprodução sincronizada com gravação.
3. **Tocar**: motor de sons do Overtone em C++ + VST3 instrumento, knobs/pads, loops rápidos.
4. **Looper** (Riff).
5. **Praticar** (Rubato), com a biblioteca de músicas incluídas e a importação de MIDI.

Os apps antigos continuam instalados até a fase que os substitui ficar pronta.

## Adiado (escolha do Claude, fora da primeira versão)

- Caderno de acordes/tabs do Riff.
- Exportar MP3 e MIDI do Overtone (WAV fica). MP3 traria um encoder LGPL.
- Importar dados dos apps antigos (sons/ajustes do Overtone, músicas importadas e calibração do Rubato, loops do Riff). Na primeira versão recomeça do zero.

## Fica com o builder

- Arquitetura interna dos componentes de tela e de cada fonte, respeitando as regras de tempo real.
- Formato do arquivo de sessão/projeto e migração das configurações atuais do Backbeat (`%APPDATA%\Backbeat`).
- Atalhos de troca de modo, desde que sem conflito.
- Testes: seguir o padrão do Backbeat (motor com dispositivo e plugin falsos, comparação amostra a amostra).
- Detalhe visual das telas não desenhadas (Bateria reaproveita a atual; Looper e Praticar seguem os mockups e a família).
