// Palettes, fonts and shared styles (colours set per palette by setStyleColors).

#include "ui_internal.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

extern "C" const lv_font_t ui_font_fr_16, ui_font_fr_22, ui_font_fr_26, ui_font_fr_36, ui_font_fr_48;  // ui_font_fr.c (tools/gen_fonts.py)

LV_FONT_DECLARE(ui_font_big90);  // Montserrat ExtraBold 90 (ui_font_big90.c)

namespace ui {

// ---------------------------------------------------------------------------------------------------------------
// Palettes: Dark (default), Sun (light, for daylight), Night (red, keeps night vision). The top-bar button cycles.
// ---------------------------------------------------------------------------------------------------------------
const Palette kPalettes[kPaletteCount] = {
    // Dark: cards clearly lighter than the background with a visible outline, values off-white rather than pure white.
    {"Sombre", 0x080C10, 0x1E2935, 0x3E5064, 0xE2E9F0, 0xA0AFBE, 0x2EC5FF, 0xFFB020, 0xF0525A, 0x3CC07A, 0x3CC07A},
    {"Soleil", 0xE9EEF3, 0xFFFFFF, 0xC3CDD8, 0x0A0F14, 0x52606E, 0x0070C0, 0xD06A00, 0xD0262D, 0x168048, 0x168048},
    {"Nuit", 0x000000, 0x0E0000, 0x2A0505, 0xD02020, 0x701010, 0xFF3030, 0xA01818, 0x901010, 0x601010, 0x902020},
};
int g_palette = 0;

// ---------------------------------------------------------------------------------------------------------------
// Styles
// ---------------------------------------------------------------------------------------------------------------
lv_style_t st_screen, st_card, st_title, st_value, st_unit, st_big, st_mid;
lv_style_t st_scale_main, st_scale_ticks, st_scale_major, st_sec_port, st_sec_stbd;
lv_style_t st_bar_bg, st_bar_ind_port, st_bar_ind_stbd;
// Built-in Montserrat fonts (ASCII only) completed with the accented characters of ui_font_fr.c.
lv_font_t ui_f16, ui_f22, ui_f26, ui_f36, ui_f48;

void initFonts() {
  ui_f16 = lv_font_montserrat_16;
  ui_f16.fallback = &ui_font_fr_16;
  ui_f22 = lv_font_montserrat_22;
  ui_f22.fallback = &ui_font_fr_22;
  ui_f26 = lv_font_montserrat_26;
  ui_f26.fallback = &ui_font_fr_26;
  ui_f36 = lv_font_montserrat_36;
  ui_f36.fallback = &ui_font_fr_36;
  ui_f48 = lv_font_montserrat_48;
  ui_f48.fallback = &ui_font_fr_48;
}

lv_style_t st_btn, st_btn_checked, st_btn_disabled, st_btn_port, st_btn_stbd, st_btn_nav;
lv_style_t st_topbar;

void initStyles() {
  lv_style_init(&st_screen);
  lv_style_set_bg_opa(&st_screen, LV_OPA_COVER);
  lv_style_set_pad_all(&st_screen, 0);
  lv_style_set_border_width(&st_screen, 0);

  lv_style_init(&st_topbar);
  lv_style_set_bg_opa(&st_topbar, LV_OPA_COVER);
  lv_style_set_radius(&st_topbar, 0);
  lv_style_set_border_side(&st_topbar, LV_BORDER_SIDE_BOTTOM);
  lv_style_set_border_width(&st_topbar, 2);
  lv_style_set_pad_hor(&st_topbar, 16);
  lv_style_set_pad_ver(&st_topbar, 0);

  lv_style_init(&st_card);
  lv_style_set_bg_opa(&st_card, LV_OPA_COVER);
  lv_style_set_radius(&st_card, 14);
  lv_style_set_border_width(&st_card, 2);
  lv_style_set_pad_all(&st_card, 12);
  lv_style_set_shadow_width(&st_card, 0);

  lv_style_init(&st_title);
  lv_style_set_text_font(&st_title, &ui_f26);
  lv_style_init(&st_value);
  lv_style_set_text_font(&st_value, &ui_f48);
  lv_style_init(&st_mid);
  lv_style_set_text_font(&st_mid, &ui_f48);
  lv_style_init(&st_unit);
  lv_style_set_text_font(&st_unit, &ui_f26);
  lv_style_init(&st_big);
  lv_style_set_text_font(&st_big, &ui_font_big90);

  lv_style_init(&st_scale_main);
  lv_style_set_arc_width(&st_scale_main, 2);
  lv_style_set_arc_rounded(&st_scale_main, false);
  lv_style_init(&st_scale_ticks);
  lv_style_set_length(&st_scale_ticks, 10);
  lv_style_set_line_width(&st_scale_ticks, 2);
  lv_style_init(&st_scale_major);
  lv_style_set_length(&st_scale_major, 22);
  lv_style_set_line_width(&st_scale_major, 3);
  lv_style_set_text_font(&st_scale_major, &ui_f26);
  lv_style_init(&st_sec_port);
  lv_style_set_arc_width(&st_sec_port, 12);
  lv_style_init(&st_sec_stbd);
  lv_style_set_arc_width(&st_sec_stbd, 12);

  lv_style_init(&st_bar_bg);
  lv_style_set_radius(&st_bar_bg, 6);
  lv_style_set_bg_opa(&st_bar_bg, LV_OPA_COVER);
  lv_style_init(&st_bar_ind_port);
  lv_style_set_radius(&st_bar_ind_port, 6);
  lv_style_set_bg_opa(&st_bar_ind_port, LV_OPA_COVER);
  lv_style_init(&st_bar_ind_stbd);
  lv_style_set_radius(&st_bar_ind_stbd, 6);
  lv_style_set_bg_opa(&st_bar_ind_stbd, LV_OPA_COVER);

  lv_style_init(&st_btn);
  lv_style_set_radius(&st_btn, 12);
  lv_style_set_bg_opa(&st_btn, LV_OPA_COVER);
  lv_style_set_border_width(&st_btn, 2);
  lv_style_set_shadow_width(&st_btn, 0);
  lv_style_set_text_font(&st_btn, &ui_f26);
  lv_style_set_pad_hor(&st_btn, 14);
  lv_style_set_pad_ver(&st_btn, 6);
  lv_style_init(&st_btn_checked);   // selected mode / pressed
  lv_style_init(&st_btn_disabled);
  lv_style_set_opa(&st_btn_disabled, LV_OPA_40);
  lv_style_init(&st_btn_port);
  lv_style_init(&st_btn_stbd);
  lv_style_init(&st_btn_nav);  // link to another page: accent outline and text, pill shape
  lv_style_set_radius(&st_btn_nav, LV_RADIUS_CIRCLE);
  lv_style_set_border_width(&st_btn_nav, 2);
  lv_style_set_bg_opa(&st_btn_nav, LV_OPA_TRANSP);
}

void setStyleColors(const Palette &p) {
  const lv_color_t bg = lv_color_hex(p.bg), card = lv_color_hex(p.card), border = lv_color_hex(p.border);
  const lv_color_t text = lv_color_hex(p.text), muted = lv_color_hex(p.muted);
  const lv_color_t port = lv_color_hex(p.port), stbd = lv_color_hex(p.stbd), accent = lv_color_hex(p.awa);

  lv_style_set_bg_color(&st_screen, bg);
  lv_style_set_text_color(&st_screen, text);
  lv_style_set_bg_color(&st_topbar, card);
  lv_style_set_border_color(&st_topbar, border);
  lv_style_set_text_color(&st_topbar, text);
  lv_style_set_bg_color(&st_card, card);
  lv_style_set_border_color(&st_card, border);
  lv_style_set_text_color(&st_title, muted);
  lv_style_set_text_color(&st_unit, muted);
  lv_style_set_text_color(&st_value, text);
  lv_style_set_text_color(&st_mid, text);
  lv_style_set_text_color(&st_big, text);

  lv_style_set_arc_color(&st_scale_main, border);
  lv_style_set_line_color(&st_scale_ticks, muted);
  lv_style_set_line_color(&st_scale_major, text);
  lv_style_set_text_color(&st_scale_major, text);
  lv_style_set_arc_color(&st_sec_port, port);
  lv_style_set_line_color(&st_sec_port, port);
  lv_style_set_arc_color(&st_sec_stbd, stbd);
  lv_style_set_line_color(&st_sec_stbd, stbd);

  lv_style_set_bg_color(&st_bar_bg, border);
  lv_style_set_bg_color(&st_bar_ind_port, port);
  lv_style_set_bg_color(&st_bar_ind_stbd, stbd);

  lv_style_set_bg_color(&st_btn, card);
  lv_style_set_border_color(&st_btn, border);
  lv_style_set_text_color(&st_btn, text);
  lv_style_set_bg_color(&st_btn_checked, accent);
  lv_style_set_border_color(&st_btn_checked, accent);
  lv_style_set_text_color(&st_btn_checked, bg);
  lv_style_set_bg_color(&st_btn_port, port);
  lv_style_set_border_color(&st_btn_port, port);
  lv_style_set_text_color(&st_btn_port, lv_color_hex(0xFFFFFF));
  lv_style_set_bg_color(&st_btn_stbd, stbd);
  lv_style_set_border_color(&st_btn_stbd, stbd);
  lv_style_set_text_color(&st_btn_stbd, lv_color_hex(0xFFFFFF));
  lv_style_set_border_color(&st_btn_nav, accent);
  lv_style_set_text_color(&st_btn_nav, accent);
}

}  // namespace ui
