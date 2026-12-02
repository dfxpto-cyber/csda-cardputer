#pragma once
/* Aplicações. Cada uma volta quando o utilizador sai (acento grave na
 * primeira página da aplicação, ou Opt+acento grave em qualquer lado). */
void app_documents(void);
void app_settings(void);
void app_games(void);
void app_files(void);
/* Partilha por Wi-Fi (app_transfer.c), aberta pela aplicação Ficheiros. */
void wifi_share_menu(void);
void app_notes(void);
void app_music(void);
void app_voice_notes(void);
void app_calc(void);
