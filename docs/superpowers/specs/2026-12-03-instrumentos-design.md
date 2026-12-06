# Instrumentos do projeto — design

Data: 2026-12-03. Pedido do usuário: "dá pra adicionar instrumentos, e cada um dá pra vincular um plugin, efeito, o que seja; vou ter o MIDI do teclado, outro MIDI da bateria, a Behringer no 1 com guitarra e no 2 com baixo; então eu adiciono entradas, renomeio" — e "ainda precisa melhorar muito a coesão" (mudou para piano e a tela continua "Bateria"). Escolha do usuário: **instrumentos ficam no projeto**.

## Intenção

Separar **o que você toca** (instrumentos) de **onde se grava** (faixas). Um instrumento é uma entrada + uma cadeia de plugins, com nome; as faixas, o Looper, o Tocar e o Praticar usam os instrumentos. Some tudo que pressupõe bateria.

## Metas

- Tela **Instrumentos** (substitui a tela Bateria no trilho; `Ctrl+2`): lista de instrumentos do projeto; adicionar, renomear (duplo clique), remover (com confirmação se alguma faixa/loop usa), reordenar.
- Instrumento:
  - **Entrada**: MIDI (dispositivo pelo nome, "Teclado do PC e pads" ou nenhuma), canal(is) da interface (mono ou par estéreo) ou programa (captura por processo).
  - **Cadeia de plugins**: para entrada MIDI, primeiro um **instrumento** (Sons Backbeat com escolha do som, Bateria Backbeat com kit, ou qualquer VST3 de instrumento); depois **efeitos** em ordem (qualquer VST3 de efeito; até 8), cada um com ligar/desligar, abrir, mover para cima/baixo, remover. Para entrada de áudio/programa, só efeitos.
  - **Perfil de mapeamento** (só MIDI): o da EDRUM etc. (o que hoje é da página Bateria: perfil, mapeamento, "bata num pad", teclado do PC como pads).
  - **Saída ao vivo**: volume, ouvir (liga o som ao vivo), medidor. "Ouvir" começa desligado.
- **Faixas** do Gravar: origem = **um instrumento** (ou nenhuma, para clipes importados). Armar grava a saída do instrumento **depois dos efeitos** (o que você ouve; Claude) — WAV e, se for MIDI, `.mid`. O cabeçalho da faixa mostra o nome do instrumento; volume/mudo/solo da faixa valem para a **reprodução dos clipes**. O som ao vivo sai pelo canal do instrumento (não duplica se duas faixas usam o mesmo instrumento).
- **Looper**: origem do loop = instrumento. **Tocar**: escolhe um instrumento MIDI (sons e knobs se for Sons Backbeat; pads; teclado). **Praticar**: instrumento do jogador.
- **Coesão** (parte do mesmo trabalho):
  - Sem nada "de bateria" fora dos lugares de bateria: textos, nomes padrão, ícones.
  - Tocar: pads começam em Bateria se o instrumento é de bateria (Bateria Backbeat ou catálogo de bateria/perfil), senão em Acordes; o kit só aparece com instrumento de bateria; knobs só ativos com Sons Backbeat (já), e o Volume do knob = volume do instrumento.
  - Painel Áudio (latência/CPU/dispositivo) vai para a engrenagem; metrônomo (compasso, Tap, volume) vai para um menu no botão Metrônomo do transporte.
  - Revisão final de todas as telas por print: mesmos termos (Instrumento, Entrada, Faixa, Ouvir, Armar), mesmas posições, nada cortado.
- **Migração** (`projeto.json` v4; v1–v3 abrem): cada faixa com origem vira instrumento + faixa que o usa (faixa de instrumento → instrumento MIDI com o plugin/estado/perfil; faixa Entrada → instrumento de áudio "Entrada N"/nome da faixa; Programa → instrumento de programa), com o "ouvir" e o volume da faixa indo para o instrumento; faixas de mesma origem compartilham o instrumento quando a origem é idêntica (Claude).

## Não-metas

- Efeitos por faixa de reprodução (clipes), sends/buses, automação, sidechain.
- Instrumentos globais (escolha do usuário: por projeto). Copiar instrumentos de outro projeto fica para depois.

## Anti-metas

- Alocar/travar na thread de áudio (cadeias trocadas pelo mesmo padrão de troca segura de plugin; efeitos preparados fora do áudio).
- Perder a sincronia de gravação (latência total da cadeia entra no `recordSkipFor`).
- Som ao vivo dobrado ou sumindo ao trocar de tela.

## Fica com o builder

- Estrutura no motor (canais de instrumento separados dos slots de reprodução das faixas; limites: 16 instrumentos, 8 efeitos).
- Como detectar plugin de instrumento x efeito (`PluginDescription::isInstrument`; mostrar todos com marcação).
- Layout da tela Instrumentos (cartões em lista, família visual).
