/* LVGL-Konfiguration für OWUI Ink (E-Ink 684×1216, 16 Graustufen).
 * Nicht genannte Optionen behalten die LVGL-Standardwerte (lv_conf_internal.h). */
#ifndef LV_CONF_H
#define LV_CONF_H

/* 8 Bit Graustufen (L8): passt zum E-Ink-Panel, halber Speicher gegenüber RGB565 */
#define LV_COLOR_DEPTH 8

#define LV_USE_STDLIB_MALLOC  LV_STDLIB_CLIB   /* auf dem Gerät: malloc → PSRAM */
#define LV_USE_STDLIB_STRING  LV_STDLIB_CLIB
#define LV_USE_STDLIB_SPRINTF LV_STDLIB_CLIB
#define LV_USE_OS LV_OS_NONE
#define LV_DEF_REFR_PERIOD 33
#define LV_DPI_DEF 200

#define LV_DRAW_SW_SUPPORT_RGB565 0
#define LV_DRAW_SW_SUPPORT_RGB565_SWAPPED 0
#define LV_DRAW_SW_SUPPORT_RGB565A8 0
#define LV_DRAW_SW_SUPPORT_RGB888 0
#define LV_DRAW_SW_SUPPORT_XRGB8888 0
#define LV_DRAW_SW_SUPPORT_ARGB8888 1  /* Bilder */
#define LV_DRAW_SW_SUPPORT_ARGB8888_PREMULTIPLIED 0
#define LV_DRAW_SW_SUPPORT_L8 1
#define LV_DRAW_SW_SUPPORT_AL88 1
#define LV_DRAW_SW_SUPPORT_A8 1
#define LV_DRAW_SW_SUPPORT_I1 1

/* Schriften: Inter als TrueType (Umlaute, ß, „“, …) über Tiny TTF */
#define LV_USE_TINY_TTF 1
#define LV_TINY_TTF_FILE_SUPPORT 0
#define LV_TINY_TTF_CACHE_GLYPH_CNT 512
#define LV_TINY_TTF_CACHE_KERNING_CNT 512
#define LV_FONT_MONTSERRAT_14 1  /* nur Rückfall */
#define LV_FONT_DEFAULT &lv_font_montserrat_14

#define LV_USE_QRCODE 1
#define LV_USE_SPAN 1
#define LV_TXT_BREAK_CHARS " ,.;:-_)]}/"
#define LV_TXT_LINE_BREAK_LONG_LEN 28   /* nur sehr lange Wörter/URLs umbrechen (deutsche Komposita bleiben ganz) */

/* Eigenes Theme (theme.cc) statt der farbigen Standard-Themes */
#define LV_USE_THEME_DEFAULT 0
#define LV_USE_THEME_SIMPLE 0
#define LV_USE_THEME_MONO 0

#define LV_USE_LOG 0
#define LV_USE_SYSMON 0
#define LV_USE_OBSERVER 0
#define LV_BUILD_EXAMPLES 0
#define LV_BUILD_DEMOS 0

#endif
