# CSDA: Canivete Suíço Digital Acessível para o M5Stack Cardputer v1.1

Firmware **ESP-IDF** acessível, todo falado em português europeu pelo **eSpeak NG**, no próprio aparelho, sem internet e sem PSRAM. O ecrã fica aceso e mostra o mesmo que a voz diz: serve a quem vê e a quem não vê.

**Versão 1.0.0.** O que tem esta versão está no [HISTORICO.md](HISTORICO.md).

| Tecla | Aplicação | O que faz |
|---|---|---|
| 1 | Documentos | lê `.txt`, `.md`, `.html`, `.epub`, `.docx`, `.odt`, `.rtf` e `.pdf` (texto) |
| 2 | Música | MP3 e WAV da pasta `musica`, também em fundo |
| 3 | Calculadora | científica, falada |
| 4 | Notas de texto | editor falado, com escrita qwerty ou braille |
| 5 | Notas áudio | gravações do microfone |
| 6 | Comando | televisões por infravermelhos (LG, Samsung, Sony, Philips, Toshiba e Hisense, procura da marca, comandos novos no cartão); box Android, Apple TV e teclado para smartphone por Bluetooth, com escrita braille |
| 7 | Ficheiros | gestor do cartão, partilha por Wi-Fi e pen USB |
| 8 | Jogos | Vinte e um; a aventura A Festa de Vale de Cegonhas; aventuras do cartão |
| 9 | Definições | voz, ecrã, teclado e teste do teclado |

O aparelho usa-se numa mão: as teclas de modificação ficam presas, e nunca é preciso carregar em duas teclas ao mesmo tempo.

## O cartão microSD

O cartão vai à parte, no ficheiro `cartao-1.0.0.zip` das versões publicadas (Releases). Copie o conteúdo da pasta `cartao` para a raiz do microSD:

- `documentos/manuais`: os manuais de cada aplicação (0, 01 a 09 e 08a), que se lêem no próprio aparelho, na aplicação Documentos;
- `comandos`: comandos de infravermelhos em texto (por exemplo, a televisão Hisense);
- `jogos`: as aventuras O Galo de São Mamede e Fado às Escuras, e o modelo A Chave da Avó, para quem quer escrever a sua.

Qualquer pessoa pode escrever uma aventura, só com um editor de texto: o manual 08a explica como. A página [jogos.angulocego.org/criador](https://jogos.angulocego.org/criador/) verifica o jogo e deixa experimentá-lo no browser; as aventuras também se jogam em [jogos.angulocego.org](https://jogos.angulocego.org/). As imagens dos jogos são PNG de 240 por 64 pontos, com 16 cores; o programa `tools/png_jogo.py` converte-as.

## Compilar e gravar

Requisitos: **ESP-IDF v5.4** (testado com v5.4.4). Os dados da voz, `data/espeak-pt.bin`, já vêm incluídos.

```bash
. $IDF_PATH/export.sh
cd csda-cardputer
idf.py set-target esp32s3
idf.py build
idf.py -p /dev/cu.usbmodem* flash      # Linux: /dev/ttyACM0
```

O `idf.py flash` grava a aplicação **e** a partição `espeak`, com os dados da voz.

Se compilar numa pasta onde já compilou outra versão, apague primeiro o `sdkconfig` e a pasta `build` (`rm -rf sdkconfig build`): o ESP-IDF não lê o `sdkconfig.defaults` enquanto houver um `sdkconfig`.

Se o Cardputer não entrar em modo de gravação:

1. Ponha o interruptor lateral em OFF.
2. Mantenha o botão `G0` premido.
3. Ligue o cabo USB.

## Organização do código

| Parte | Ficheiro | Notas |
|---|---|---|
| Arranque | `main/main.c` | Som de arranque, ecrã inicial de espera, voz, teclado, microSD, boas-vindas. |
| Peças comuns | `main/ui.c` | Barra de estado, comandos globais (Opt), lista falada, pergunta sim/não, aviso de bateria fraca (10 % e 5 %). |
| Ecrã inicial | `main/home.c`, `main/icons.h` | Carrossel. |
| Definições | `main/app_settings.c`, `main/settings.c` | Guardadas na NVS (espaço `csda`). |
| Documentos | `main/reader.c`, `main/docnav.c`, `main/textutil.c` | Frases e parágrafos sem carregar o ficheiro todo; UTF-8 ou Latin-1/CP1252; abreviaturas portuguesas. |
| Música e Notas áudio | `main/app_music.c`, `main/app_voice.c`, `main/player.c` (tarefa em fundo), `main/recorder.c` (microfone PDM), `main/audiosrc.c` (MP3, WAV, ID3, conversão de frequência, IMA ADPCM), `main/minimp3.h` | O descodificador minimp3 (domínio público) foi alterado para usar 16 KB de trabalho na heap em vez da pilha. A música é misturada com a voz e os efeitos em `main/audio.c`, convertida para mono a 22 050 Hz. |
| Formatos | `main/convert.c` (HTML, DOCX, ODT, EPUB), `main/conv_md.c`, `main/conv_rtf.c`, `main/conv_pdf.c`, `main/markup.c` (HTML/XML em fluxo), `main/textout.c` (texto e índice), `main/zipread.c`, `main/inflate.c` | Código portátil. Tudo em fluxo: o maior documento só passa pela RAM aos bocados. A descompressão usa até 32 KB de janela, em blocos de 2 KB (sem PSRAM não há blocos grandes livres). |
| Editor de texto | `main/editor.c`, `main/textbuf.c`, `main/ui_edit.c` | Uma e várias linhas, falado; o buffer (UTF-8, acentos, palavras, linhas) é portátil. |
| Notas | `main/app_notes.c` | Pasta `/notas` do cartão. |
| Ficheiros | `main/app_files.c`, `main/fsutil.c`, `main/usbdisk.c`, `main/app_transfer.c`, `main/webdav.c`, `main/wifi.c`, `main/mdns_mini.c` | Gestor de ficheiros, pen USB (TinyUSB), servidor web/WebDAV e mDNS; fsutil e webdav em código portátil. |
| Voz PT-PT offline | `main/tts.c`, `components/espeak-ng` | eSpeak NG 1.53 (voz `roa/pt`), 22 050 Hz, tarefa própria no núcleo 1, interrompível; pode ser desligada. |
| Dados de voz na flash | `components/espeak_pack` | Cerca de 790 KB lidos directamente da flash mapeada. |
| Áudio | `main/audio.c`, `main/sfx.h` | Uma tarefa dona do I2S (NS4168, G41/G42/G43) mistura a voz com os bips, o som de arranque e os sons dos jogos. Nada espera pelo altifalante. |
| Teclas presas | `main/stickykeys.c` | Código portátil. |
| Calculadora | `main/calc.c` (portátil), `main/app_calc.c` | Análise descendente recursiva; resultados em palavras. |
| Jogos | `main/app_games.c`, `main/game21.c`, `main/aventura.c` (motor e história, portátil), `main/game_aventura.c` (menus, voz, sons e desenhos), `main/scenes.h`, `main/motor.c` + `main/game_cartao.c` (aventuras do cartão), `main/png.c`, `main/gamepkg.c` | Fichas e jogo guardado na NVS (espaço `jogos`). |
| Comando | `main/app_remote.c`, `main/remote.c` (comandos e tramas, portátil), `main/ir_tx.c` (infravermelhos no G44), `main/ble_hid.c` (teclado Bluetooth sobre o NimBLE) | |
| Teclado | `main/keyboard.c` | Matriz do 74HC138, Fn, Shift, Ctrl, Alt, Opt (presas ou em conjunto), auto-repetição e G0. |
| Ecrã | `main/display.c` | ST7789V2 240×135, texto em qualquer posição (normal ou 2×), ícones, brilho. |
| microSD | `main/sdcard.c` | FAT com nomes longos e acentos. |

## Mapa da flash (8 MB)

| Partição | Endereço | Tamanho |
|---|---|---|
| nvs | 0x9000 | 24 KB |
| factory (app) | 0x10000 | 3 MB (usa cerca de 1,4 MB) |
| espeak | 0x310000 | 2 MB (usa 790 KB; há espaço para outra língua) |

## Notas técnicas: o que foi preciso mudar no eSpeak NG

O código do eSpeak NG está em `components/espeak-ng/src`. A versão original corresponde ao commit em `UPSTREAM_COMMIT`. As alterações são aplicadas por `tools/patch_espeak.py`, que é idempotente.

1. **Dados mapeados, sem cópia para a RAM.** O eSpeak faz `malloc` + `fread` de `phondata`, `phontab`, `phonindex`, `intonations` e `pt_dict`. São cerca de 800 KB, impossível sem PSRAM. O patch acrescenta um gancho (`espeak_ng_map_file`) que devolve um ponteiro para a flash mapeada com `esp_partition_mmap`. Os ficheiros pequenos (como a definição da voz) são servidos por um sistema de ficheiros só de leitura em `/espeak`.
2. **Pilha.** A função `MakePhonemeList` tinha um array local de 36 KB, que rebentava a pilha da tarefa e corrompia memória. O erro foi encontrado no emulador. O array passou a `static`; o eSpeak não é reentrante.
3. **Letras acentuadas.** A newlib do ESP-IDF só classifica ASCII em `iswalpha`/`towlower`, por isso o eSpeak soletrava "terça" como "ter cê-cedilha a". O ficheiro `espeak_esp_compat.h`, incluído à força, redirecciona essas funções para as tabelas Unicode do próprio eSpeak (ucd-tools).

## Personalizar a pronúncia

Edite `dictsource/pt_list` do eSpeak NG (por exemplo, para siglas) e corra `tools/build_espeak_data.sh`, que regenera `data/espeak-pt.bin`; depois basta gravar de novo.

## Licença

O eSpeak NG é **GPLv3**, por isso o firmware compilado também é distribuído sob a GPLv3. A fonte do ecrã deriva de DejaVu Sans Mono (licença livre Bitstream Vera).
