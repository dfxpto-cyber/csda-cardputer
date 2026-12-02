/*
 * Pacotes de jogos em .zip: um zip na pasta "jogos" do cartão é preparado
 * (descomprimido) da primeira vez para jogos/.pacotes/<nome do zip>/, como
 * os documentos EPUB e DOCX. Se o zip mudar, prepara-se outra vez.
 *
 * O jogo.txt pode estar na raiz do zip ou dentro de uma pasta (como fica
 * quando se comprime uma pasta no Mac ou no Windows); o que está ao lado
 * dele (imagens, sons) vem também. Os ficheiros escondidos do Mac
 * (__MACOSX, ._*) ficam de fora.
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>

#define GAMEPKG_DIR ".pacotes"

/* Descomprime o pacote para a pasta dest (apaga o que lá estava). */
bool gamepkg_unzip(const char *zip_path, const char *dest, char *err, size_t errcap);

/* Prepara jogos/<zipname> se ainda não estiver (ou se mudou). Escreve em rel
 * o caminho do jogo.txt dentro da pasta dos jogos (".pacotes/x/jogo.txt").
 * busy é chamado antes de descomprimir (para dizer "A preparar..."). */
bool gamepkg_prepare(const char *games_dir, const char *zipname, char *rel, size_t relcap, char *err, size_t errcap,
                     void (*busy)(void *ctx), void *ctx);
