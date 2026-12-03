# Third-party notices

O Backbeat inclui ou usa o material de terceiros abaixo. O código do próprio Backbeat é licenciado sob a [GNU AGPLv3](LICENSE).

## JUCE 8

Framework de áudio e interface, © Raw Material Software Limited (https://juce.com). Baixado no build (não fica no repositório) e ligado ao executável. Usado sob a **GNU AGPLv3** (o JUCE também tem licença comercial; o Backbeat usa a AGPLv3). Licença completa: `LICENSE.md` na raiz do JUCE.

## ASIO SDK

Steinberg Media Technologies GmbH. Vem dentro do JUCE (`modules/juce_audio_devices/native/asio`) e é usado sob a **GNU GPLv3**, uma das duas licenças oferecidas pela Steinberg. ASIO é marca registrada da Steinberg Media Technologies GmbH.

## VST 3 SDK

Vem dentro do JUCE. VST é marca registrada da Steinberg Media Technologies GmbH. Licença:

```
MIT License

Copyright (c) 2025, Steinberg Media Technologies GmbH

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## Geist e Geist Mono

`assets/fonts/*.ttf`, © 2024 The Geist Project Authors (https://github.com/vercel/geist-font). Embutidas no executável. Licenciadas sob a SIL Open Font License 1.1, ver [`assets/fonts/OFL.txt`](assets/fonts/OFL.txt). Os TTFs foram convertidos (fonttools) a partir dos `.woff2` originais, sem alterar os desenhos.

## Ícones Lucide

Os traços SVG em `src/ui/Icons.cpp` vêm do Lucide (https://lucide.dev), alguns derivados do Feather. Licença:

```
ISC License

Copyright (c) 2026 Lucide Icons and Contributors

Permission to use, copy, modify, and/or distribute this software for any
purpose with or without fee is hereby granted, provided that the above
copyright notice and this permission notice appear in all copies.

THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.

---

The following Lucide icons are derived from the Feather project:

airplay, alert-circle, alert-octagon, alert-triangle, aperture, arrow-down-circle, arrow-down-left, arrow-down-right, arrow-down, arrow-left-circle, arrow-left, arrow-right-circle, arrow-right, arrow-up-circle, arrow-up-left, arrow-up-right, arrow-up, at-sign, calendar, cast, check, chevron-down, chevron-left, chevron-right, chevron-up, chevrons-down, chevrons-left, chevrons-right, chevrons-up, circle, clipboard, clock, code, columns, command, compass, corner-down-left, corner-down-right, corner-left-down, corner-left-up, corner-right-down, corner-right-up, corner-up-left, corner-up-right, crosshair, database, divide-circle, divide-square, dollar-sign, download, external-link, feather, frown, hash, headphones, help-circle, info, italic, key, layout, life-buoy, link-2, link, loader, lock, log-in, log-out, maximize, meh, minimize, minimize-2, minus-circle, minus-square, minus, monitor, moon, more-horizontal, more-vertical, move, music, navigation-2, navigation, octagon, pause-circle, percent, plus-circle, plus-square, plus, power, radio, rss, search, server, share, shopping-bag, sidebar, smartphone, smile, square, table-2, tablet, target, terminal, trash-2, trash, triangle, tv, type, upload, x-circle, x-octagon, x-square, x, zoom-in, zoom-out

The MIT License (MIT) (for the icons listed above)

Copyright (c) 2013-present Cole Bemis

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## Amostras dos Sons Backbeat

`assets/samples/` (instalado em `samples/` ao lado do executável). Todas em domínio público (CC0 1.0), convertidas para OGG e aparadas (vêm do Overtone).

- **VCSL — Versilian Community Sample Library** (https://github.com/sgossner/VCSL), CC0 1.0: piano de cauda, piano de armário, cravo, órgão de tubos, vibrafone, harpa de concerto, sax tenor, bateria e percussão.
- **FreePats** (https://freepats.zenvoid.org/), CC0 1.0:
  - violão nylon (Nylon-String Acoustic Guitar), criado por roberto@zenvoid.org para o projeto FreePats;
  - baixo elétrico limpo (Clean Electric Bass), amostras de Andrea Biasior.

A CC0 não exige atribuição; os créditos acima são uma cortesia.

## Músicas do Praticar

`assets/songs/` (instalado em `songs/` ao lado do executável). As 11 melodias de teclado são tradicionais ou de domínio público (Brilha, Brilha, Estrelinha; Frère Jacques; Parabéns pra Você; Ode à Alegria, de Beethoven; Jingle Bells; Minueto em Sol, de Petzold; Greensleeves; Korobeiniki, folclore russo; Für Elise, de Beethoven; Cânone em Ré, de Pachelbel; Na Gruta do Rei da Montanha, de Grieg). O Aquecimento (escala, arpejos e acordes em Dó) e os 7 grooves de pads são originais do Rubato (projeto do mesmo autor, licença MIT), exportados dele. As músicas que você importa ficam nos seus dados e não fazem parte do Backbeat.

## Marcas citadas

Steven Slate Drums, SSD5, Songsterr, Behringer, Chrome, Windows e FL Studio são marcas dos seus donos. O Backbeat não tem vínculo com eles. O SSD5 e suas amostras não acompanham o Backbeat.
