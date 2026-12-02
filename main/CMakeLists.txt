set(srcs main.c board.c audio.c tts.c keyboard.c display.c sdcard.c textutil.c docnav.c
         inflate.c zipread.c textout.c markup.c convert.c conv_md.c conv_rtf.c conv_pdf.c
         audiosrc.c player.c recorder.c app_music.c app_voice.c
         calc.c app_calc.c
         settings.c ui.c home.c braille.c stickykeys.c app_games.c game21.c aventura.c game_aventura.c motor.c advsnd.c game_cartao.c png.c gamepkg.c reader.c app_settings.c ui_edit.c textbuf.c editor.c app_notes.c
         remote.c ir_tx.c ble_hid.c app_remote.c
         webdav.c mdns_mini.c wifi.c app_transfer.c fsutil.c app_files.c usbdisk.c)

# Compilação privada, fora deste repositório: idf.py -DCSDA_BEACONS=1 build
# junta o código da pasta privado/beacons (aparece no fim da lista do Comando).
if(CSDA_BEACONS)
    file(GLOB priv_srcs "${PROJECT_DIR}/privado/beacons/*.c")
    list(APPEND srcs ${priv_srcs})
endif()

idf_component_register(
    SRCS ${srcs}
    INCLUDE_DIRS .
    REQUIRES espeak-ng espeak_pack driver esp_driver_i2s esp_driver_gpio esp_driver_ledc
             esp_lcd esp_adc fatfs wear_levelling sdmmc nvs_flash esp_timer esp_app_format bt
             esp_wifi esp_netif esp_event lwip esp_tinyusb bt)

# `idf.py flash` grava também os dados de voz na partição "espeak".
set(ESPEAK_PACK "${PROJECT_DIR}/data/espeak-pt.bin")
if(EXISTS ${ESPEAK_PACK})
    esptool_py_flash_to_partition(flash "espeak" "${ESPEAK_PACK}")
else()
    message(WARNING "Falta ${ESPEAK_PACK}: corre tools/build_espeak_data.sh")
endif()

if(CSDA_BEACONS)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE CSDA_BEACONS=1)
    target_include_directories(${COMPONENT_LIB} PRIVATE "${PROJECT_DIR}/privado/beacons")
endif()

# Um sdkconfig antigo (de uma versão sem Bluetooth) não é actualizado pelo
# sdkconfig.defaults: avisar com uma mensagem clara em vez de falhar a meio.
if(NOT CONFIG_BT_ENABLED OR NOT CONFIG_BT_CTRL_RUN_IN_FLASH_ONLY OR CONFIG_ESP_WIFI_IRAM_OPT
   OR CONFIG_ESP_WIFI_RX_IRAM_OPT OR NOT CONFIG_FREERTOS_PLACE_FUNCTIONS_INTO_FLASH
   OR NOT CONFIG_TINYUSB_MSC_ENABLED)
    message(FATAL_ERROR
        "\nO sdkconfig desta pasta é de uma versão anterior do CSDA (faltam opções de memória).\n"
        "Apague-o e compile de novo:\n"
        "    rm -rf sdkconfig build\n"
        "    idf.py set-target esp32s3\n"
        "    idf.py build\n")
endif()
