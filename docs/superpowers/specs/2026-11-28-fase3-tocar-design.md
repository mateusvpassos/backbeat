# Fase 3 — Tocar (design)

Data: 2026-11-28. Parte do `2026-11-26-backbeat-studio-design.md` (fase 3), já em cima das faixas genéricas e de instrumento (`2026-11-28-faixas-instrumento-design.md`). O usuário pediu para seguir as fases sem parar; as escolhas abaixo marcadas "(Claude)" são do builder.

## Intenção

Trazer o Overtone para dentro do Backbeat Studio: os sons próprios dele viram **instrumentos embutidos**, escolhidos numa faixa de instrumento como se fossem um VST3, e a tela **Tocar** vira a superfície para tocar a faixa escolhida (lista de sons, 8 knobs, pads, teclado na tela e teclado do PC). Regra das faixas continua: nada soa sem faixa configurada.

## Metas

- Dois instrumentos embutidos, que aparecem no menu Instrumento ▸ antes dos VST3:
  - **Sons Backbeat**: os 27 sons do Overtone (18 sintetizados + 9 gravados), um som por vez por faixa; trocar de som não troca de instrumento (é estado do instrumento).
  - **Bateria Backbeat**: os 23 sons de bateria/percussão do Overtone em 4 kits (Acústico = amostras, Eletrônico e 808 = sintetizados, Lo-fi = amostras com bitcrush + passa-baixa), mapa GM (kick 36, snare 38, hat 42, openhat 46, clap 39, tom 45, cowbell 56, crash 49, tom2 41, rim 37, ghost 38*, pedalhat 44, ride 51, ridebell 53, shaker 70, tamb 54, conga 63, bongo 60, cajon 35, cajonslap 40, claves 75, woodblock 76, triangle 81). (*ghost = snare em velocidade baixa; não tem nota própria.)
- Os embutidos são `juce::AudioPluginInstance` (Claude): o motor, o `InstrumentRack`, a gravação e o estado no projeto tratam igual a um VST3. Caminho no projeto: `builtin:sons` e `builtin:bateria`.
- Receitas exatas do Overtone (osciladores, FM, filtro com envelope, ADSR, vibrato, curva de força `(v/127)^1.4`, 32 vozes, camadas soft/hard em força 84, loop só no órgão de tubos, round robin e ±0,75% de afinação aleatória na bateria). Valores no inventário em `docs/superpowers/plans/2026-11-28-fase3-tocar.md` (seção Referência).
- Efeitos dentro do instrumento Sons: reverb e delay (colcheia pontuada sincronizada ao BPM do transporte, realimentação com passa-baixa 3200 Hz), como o Overtone.
- Tela **Tocar**:
  - Seletor **Faixa** (faixas de instrumento; guarda em `tocar.faixa`). Sem faixa: aviso e botão "Criar faixa de instrumento" (com Sons Backbeat).
  - **Sons**: lista por categoria (Teclas, Gravados, Synth, Baixo, Orquestra, Percussivo) quando a faixa usa Sons Backbeat; kits quando usa Bateria Backbeat; botão "Abrir plugin" quando é VST3.
  - **8 knobs** da faixa: Volume (ganho da faixa), Filtro, Ressonância, Ataque, Release, Reverb, Delay, Vibrato (Claude: Vibrato no lugar do knob "Bateria" do Overtone, que era barramento global e não existe mais). Knobs 2–8 só para Sons Backbeat (desabilitados em VST3/Bateria). Master25 CC70–77 movem esses knobs na faixa da tela; CC1 (mod wheel) e CC64 (sustain) chegam ao instrumento pelo MIDI normal da faixa.
  - **Pads** (4×2) com modos Bateria / Acordes / Funções:
    - Bateria: 8 sons escolhíveis (padrão kick, snare, hat, openhat, clap, tom, cowbell, crash) tocados numa **faixa dos pads** (seletor próprio; padrão = primeira faixa com Bateria Backbeat).
    - Acordes: tom 0–11 + maior/menor, pad i = tríade diatônica do grau i (baixo uma oitava abaixo + tríade), pad 8 = I uma oitava acima; força máx. 105; segura enquanto o pad está pressionado.
    - Funções: Oitava −, Oitava +, Som anterior, Próximo som, Sustain, Gravar, Tocar/parar, Metrônomo (Claude: "Gravar loop / Próximo loop" do Overtone viram Gravar e Metrônomo, porque o looper é a fase 4).
  - **Teclado na tela** (25/37/49/61/88 teclas) e **teclado do PC** com o mapa do Overtone (A W S E D F T G Y H U J K O L P ; = semitons 0–16 a partir do Dó 48; Z/X oitava; 1–8 pads) quando a tela Tocar está aberta.
  - Oitava (−3..+3), Transpor (−11..+11), Sustain (botão), Curva de força (suave/normal/firme/fixa) valem para as notas geradas pela tela (teclado na tela, teclado do PC, pads).
- Notas geradas pela tela Tocar vão **direto para a faixa escolhida** (não dependem da entrada MIDI da faixa), mas a faixa só soa com "ouvir" ligado (aviso na tela quando desligado). Gravam no `.mid`/WAV da faixa quando armada, como qualquer MIDI.
- Amostras (22 MB OGG, CC0: VCSL e FreePats) copiadas do Overtone para `assets/samples/` e instaladas ao lado do exe; `THIRD-PARTY-NOTICES.md` atualizado. Carregadas na memória (thread de mensagens/thread de carga) quando um instrumento que as usa é criado; nada de disco na thread de áudio. Enquanto não carregou, som gravado cai para o sintetizado equivalente (piano elétrico ou baixo), como no Overtone.

## Não-metas (adiado, escolha do Claude)

- Looper de MIDI do Overtone, cenas, sequenciador de passos, piano roll, editor de sons ("Meus sons"), arpejador, escala travada, MIDI clock, modo show, efeitos por faixa (EQ/drive/chorus/compressor), compressor do master, osciloscópio, faixa de microfone do Overtone. O looper é a fase 4 (Riff).
- Importar ajustes/mixes do Overtone.

## Anti-metas

- Estalo ao trocar de som com notas tocando (troca de som acontece no próximo note-on; vozes em andamento terminam no som antigo ou são soltas com release curto).
- Alocar ou ler disco na thread de áudio.
- A tela Tocar tocar uma faixa que o usuário não escolheu.

## Fica com o builder

- Estrutura interna das vozes (oscilador PolyBLEP ou tabela), filtro (SVF/TPT), reverb (`juce::Reverb` ou convolução com o impulso gerado do Overtone), formato do estado (XML/JSON) do instrumento.
- Como o instrumento recebe o BPM (AudioPlayHead do motor).
- Layout fino da tela seguindo o mockup "Tocar" do canvas e a família visual.
