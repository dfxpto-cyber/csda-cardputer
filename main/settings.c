#include "settings.h"
#include "nvs.h"
#include "audio.h"
#include "display.h"
#include "tts.h"
#include "keyboard.h"

#define NS "csda"
static bool s_boot_sound = true;
static int s_echo = 3; /* caracteres e palavras */

static bool load_ns(const char *ns)
{
	nvs_handle_t h;
	if (nvs_open(ns, NVS_READONLY, &h) != ESP_OK)
		return false;
	int32_t v;
	bool any = false;
	if (nvs_get_i32(h, "rate", &v) == ESP_OK) { tts_set_rate(v); any = true; }
	if (nvs_get_i32(h, "pitch", &v) == ESP_OK) tts_set_pitch(v);
	if (nvs_get_i32(h, "gain", &v) == ESP_OK) audio_set_gain(v);
	if (nvs_get_i32(h, "scale", &v) == ESP_OK) display_set_scale(v);
	if (nvs_get_i32(h, "bright", &v) == ESP_OK) display_set_brightness(v);
	if (nvs_get_i32(h, "bootsnd", &v) == ESP_OK) s_boot_sound = v != 0;
	if (nvs_get_i32(h, "echo", &v) == ESP_OK) s_echo = v & 3;
	if (nvs_get_i32(h, "sticky", &v) == ESP_OK) keyboard_set_sticky(v != 0);
	nvs_close(h);
	return any;
}

void settings_load(void)
{
	if (!load_ns(NS) && load_ns("leitor"))
		settings_save(); /* definições da versão anterior (só leitor) */
}

void settings_save(void)
{
	nvs_handle_t h;
	if (nvs_open(NS, NVS_READWRITE, &h) != ESP_OK)
		return;
	nvs_set_i32(h, "rate", tts_get_rate());
	nvs_set_i32(h, "pitch", tts_get_pitch());
	nvs_set_i32(h, "gain", audio_get_gain());
	nvs_set_i32(h, "scale", display_get_scale());
	nvs_set_i32(h, "bright", display_get_brightness());
	nvs_set_i32(h, "bootsnd", s_boot_sound);
	nvs_set_i32(h, "echo", s_echo);
	nvs_set_i32(h, "sticky", keyboard_get_sticky());
	nvs_commit(h);
	nvs_close(h);
}

void settings_reset(void)
{
	tts_set_rate(DEF_RATE);
	tts_set_pitch(DEF_PITCH);
	audio_set_gain(DEF_GAIN);
	display_set_scale(DEF_SCALE);
	display_set_brightness(DEF_BRIGHT);
	s_boot_sound = true;
	s_echo = 3;
	keyboard_set_sticky(true);
	settings_save();
}

bool settings_boot_sound(void)
{
	return s_boot_sound;
}

int settings_echo(void)
{
	return s_echo;
}

void settings_set_echo(int e)
{
	s_echo = e & 3;
}

void settings_set_boot_sound(bool on)
{
	s_boot_sound = on;
}
