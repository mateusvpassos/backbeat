# Fase 4 — Looper (design)

Data: 2026-12-01. Fase 4 do `2026-11-26-backbeat-studio-design.md`, em cima das faixas genéricas/instrumento e da fase 3. O usuário pediu para seguir as fases sem parar; escolhas marcadas "(Claude)" são do builder.

## Intenção

Trazer o looper do Riff para o Backbeat Studio, no mesmo motor: até 12 loops gravados de qualquer coisa que soa numa faixa (guitarra na entrada, teclado/bateria de instrumento, programa), com esperar som, overdub com desfazer, aparar e mandar para a timeline. Riff deixa de ser necessário quando esta fase ficar pronta.

## Metas

- Tela **Looper** com até 12 loops (projeto novo: 0 loops; "+ Loop" cria. Claude: começa vazio, coerente com "nada configurado sozinho").
- **Origem do loop = uma faixa** (Claude): cada loop escolhe uma faixa do projeto com origem ao vivo (Entrada, Programa ou Instrumento) e grava o sinal dela antes do fader (o mesmo que a gravação da faixa grava, com a mesma compensação de latência). Sem faixa escolhida, o botão gravar fica desabilitado.
- Estados por loop: vazio, armado (esperando contagem, som ou a próxima volta), gravando, overdub, tocando. Play/Parar geral do looper. Mudo por loop.
- Primeiro loop define o tamanho: segundo toque fecha; com "Sincronizar com o BPM" ligado, o tamanho arredonda para compassos inteiros do BPM/compasso do projeto (mín. 1 compasso); desligado, tamanho livre (mín. 0,25 s). "Compassos" (Livre, 1–16, 24, 32) fecha sozinho depois de N compassos.
- Outros loops: tamanho = mestre × (1, 2, 4, 8), escolhido só com o loop vazio; gravar arma até a próxima volta do mestre e grava exatamente uma volta do loop, fechando sozinho.
- Overdub: tocar o botão de um loop que toca começa overdub na hora; segundo toque fecha. Cada gravação é uma camada; o som é a soma das camadas. Desfazer/refazer camada por loop (Ctrl+Z/Ctrl+Y na tela Looper, no último loop mexido). Desfazer tudo volta o loop a vazio; todos vazios zera o tamanho mestre.
- **Esperar som**: limiar em dB (padrão −36, faixa −60..−12) sobre o pico instantâneo da origem; a gravação começa 30 ms antes do primeiro pico acima do limiar (pré-rolagem).
- Contagem: usa a contagem do transporte (1 compasso de clique) antes do primeiro loop.
- **Aparar** (tesoura): só com todos os loops em 1× e nada gravando; alças de início/fim no loop, região circular, tamanho encaixa em tempos com sincronização ligada (mín. 1 tempo; senão mín. 0,1 s); aplicar corta todas as camadas de todos os loops sem pular a reprodução; desfazer aparar (Ctrl+Z, antes das camadas se foi a última ação).
- Volume por loop (0..1,2, padrão 0,9), renomear (duplo clique), limpar, remover, volume geral do looper.
- **Para a timeline**: "→ Timeline" no loop e "Tudo para a timeline": a soma das camadas vira WAV no projeto e um clipe repetido 4× numa faixa de áudio nova (origem Nenhuma, nome do loop) a partir do cursor; um passo de desfazer.
- Atalhos na tela Looper: Espaço = tocar/parar o looper; 1–9 = gravar/overdub/fechar o loop N; Shift+1–9 = mudo; Ctrl+Z/Ctrl+Y; Enter/Esc = aplicar/cancelar aparar.
- Metrônomo: com a timeline parada e o looper tocando, o clique segue o relógio do looper (âncora no início do loop). Com a timeline tocando, os dois andam independentes e o clique segue a timeline (Claude).
- Persistência no projeto: chave `looper` no `projeto.json` (tamanho mestre, sincronizar, compassos, volume geral, loops com id, nome, cor, faixa de origem por id, múltiplo, volume, mudo, camadas) e cada camada como WAV em `audio/looper/`. Desfazer/refazer de camadas e de aparar não são salvos.

## Não-metas

- Pan, solo, reverso, meia velocidade por loop; pedal/MIDI para o looper; mixdown só do looper (usar "Tudo para a timeline" + Exportar); caderno de cifras/tabs do Riff (fica de fora, adiado no spec geral).

## Anti-metas

- Alocar, travar ou tocar disco na thread de áudio (camadas montadas na thread de mensagens e publicadas por troca atômica com handshake).
- Estalo ao fechar loop, trocar camadas, aparar ou mutar (mudo com rampa de 10 ms; camadas de overdub com fade de 256 amostras; troca de buffer na volta sem descontinuidade).
- Loops perderem o alinhamento entre si.

## Fica com o builder

- Estrutura do motor do looper (relógio próprio, filas de gravação, publicação de buffers).
- Onde a detecção de "esperar som" roda (pode ser no consumidor, como no Riff).
- Formato dos WAVs de camada (float 32 recomendado).
- Layout fino da tela seguindo a família visual e o layout do Riff (barra no topo + grade de cartões).
