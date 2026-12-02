#include "sdcard.h"
#include "convert.h"
#include <dirent.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "board.h"
#include "driver/sdspi_host.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"
#include "diskio_impl.h"
#include "diskio_sdmmc.h"

static const char *TAG = "sd";
static sdmmc_card_t *s_card;

#ifdef CSDA_QEMU
/* O emulador não tem microSD: um FAT numa partição da flash faz de cartão
 * (só na tabela de partições do emulador, tests/qemu_app/partitions.csv),
 * com um documento de exemplo. */
#include "esp_vfs_fat.h"
static bool s_qemu_mounted;

esp_err_t sdcard_mount(void)
{
	if (s_qemu_mounted)
		return ESP_OK;
	wl_handle_t wl;
	esp_vfs_fat_mount_config_t mc = { .format_if_mount_failed = true, .max_files = 6,
	                                  .allocation_unit_size = 4096 };
	esp_err_t err = esp_vfs_fat_spiflash_mount_rw_wl(SD_MOUNT, "cartao", &mc, &wl);
	if (err != ESP_OK)
		return err;
	s_qemu_mounted = true;
	FILE *f = fopen(SD_MOUNT "/Exemplo.txt", "r");
	if (f) {
		fclose(f);
	} else if ((f = fopen(SD_MOUNT "/Exemplo.txt", "w"))) {
		fputs("Primeira frase do exemplo. Segunda frase, um pouco mais comprida.\n\n"
		      "Segundo parágrafo. Mais uma frase. E a última frase do documento.\n", f);
		fclose(f);
	}
	return ESP_OK;
}

bool sdcard_mounted(void)
{
	return s_qemu_mounted;
}
#else
esp_err_t sdcard_mount(void)
{
	spi_bus_config_t bus = {
		.mosi_io_num = PIN_SD_MOSI, .miso_io_num = PIN_SD_MISO, .sclk_io_num = PIN_SD_SCLK,
		.quadwp_io_num = -1, .quadhd_io_num = -1, .max_transfer_sz = 4096,
	};
	esp_err_t err = spi_bus_initialize(SD_HOST, &bus, SPI_DMA_CH_AUTO);
	if (err != ESP_OK && err != ESP_ERR_INVALID_STATE)
		return err;

	sdmmc_host_t host = SDSPI_HOST_DEFAULT();
	host.slot = SD_HOST;
	sdspi_device_config_t dev = SDSPI_DEVICE_CONFIG_DEFAULT();
	dev.gpio_cs = PIN_SD_CS;
	dev.host_id = SD_HOST;
	esp_vfs_fat_sdmmc_mount_config_t mc = {
		.format_if_mount_failed = false,
		.max_files = 6,
		.allocation_unit_size = 16 * 1024,
	};
	err = esp_vfs_fat_sdspi_mount(SD_MOUNT, &host, &dev, &mc, &s_card);
	if (err != ESP_OK) {
		ESP_LOGW(TAG, "microSD não montado: %s", esp_err_to_name(err));
		s_card = NULL;
		return err;
	}
	sdmmc_card_print_info(stdout, s_card);
	return ESP_OK;
}

bool sdcard_mounted(void)
{
	return s_card != NULL;
}

sdmmc_card_t *sdcard_release(void)
{
	if (!s_card)
		return NULL;
	BYTE pdrv = ff_diskio_get_pdrv_card(s_card);
	if (pdrv == 0xff)
		return NULL;
	char drv[3] = { (char)('0' + pdrv), ':', 0 };
	f_mount(NULL, drv, 0);
	ff_diskio_unregister(pdrv);
	esp_vfs_fat_unregister_path(SD_MOUNT);
	sdmmc_card_t *c = s_card;
	s_card = NULL; /* para o resto do firmware, deixa de haver cartão */
	return c;
}
#endif

static bool is_doc(const char *n)
{
	return n[0] != '.' && conv_format(n) != FMT_UNKNOWN;
}

static void add(doc_list_t *l, const char *dir, const char *name)
{
	char **nn = realloc(l->names, sizeof(char *) * (l->count + 1));
	if (!nn)
		return;
	l->names = nn;
	char *s = NULL;
	if (asprintf(&s, "%s%s%s", dir, *dir ? "/" : "", name) > 0)
		l->names[l->count++] = s;
}

static void scan_dir(doc_list_t *l, const char *rel)
{
	char path[300];
	snprintf(path, sizeof(path), "%s/%s", SD_MOUNT, rel);
	DIR *d = opendir(path);
	if (!d)
		return;
	struct dirent *e;
	while ((e = readdir(d)) != NULL && l->count < 500) {
		/* "._nome.txt" e afins são do macOS (Finder), não do utilizador */
		if (e->d_type == DT_REG && e->d_name[0] != '.' && is_doc(e->d_name))
			add(l, rel, e->d_name);
	}
	closedir(d);
}

static int cmp(const void *a, const void *b)
{
	return strcasecmp(*(char *const *)a, *(char *const *)b);
}

void sdcard_list_docs(doc_list_t *out)
{
	out->names = NULL;
	out->count = 0;
	if (!sdcard_mounted())
		return;
	scan_dir(out, "");
	scan_dir(out, "documentos");
	/* e as pastas dentro de /documentos (um nível: manuais, testes...) */
	DIR *d = opendir(SD_MOUNT "/documentos");
	if (d) {
		struct dirent *e;
		char rel[300];
		while ((e = readdir(d)) != NULL) {
			if (e->d_type != DT_DIR || e->d_name[0] == '.')
				continue;
			snprintf(rel, sizeof(rel), "documentos/%s", e->d_name);
			scan_dir(out, rel);
		}
		closedir(d);
	}
	if (out->count > 1)
		qsort(out->names, out->count, sizeof(char *), cmp);
}

void sdcard_free_docs(doc_list_t *l)
{
	for (int i = 0; i < l->count; i++)
		free(l->names[i]);
	free(l->names);
	l->names = NULL;
	l->count = 0;
}
