// Wind page: full 360° relative wind dial, wind / speed / depth / GPS position cards and rudder angle.

#include "ui_internal.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

namespace ui {
namespace {

constexpr int32_t kDialSize = 500;
constexpr int32_t kDialW = (int32_t)(kDialSize * kPixelAspectX + 0.5f);  // pixels are not square (see ui_internal.h)
constexpr int32_t kDialC = kDialSize / 2;
constexpr int32_t kHubSize = 260;

struct Dial {
  lv_obj_t *box = nullptr;  // container: image + markers + hub
  lv_obj_t *img = nullptr;
  lv_draw_buf_t *bufs[kPaletteCount] = {};
  lv_obj_t *hub = nullptr;
  lv_obj_t *hub_top = nullptr;   // small line above the big value
  lv_obj_t *hub_value = nullptr; // big value
  lv_obj_t *hub_unit = nullptr;  // small line below
  lv_obj_t *hub_bottom = nullptr; // true wind angle, next to hub_top
};

void buildDial(Dial &d, lv_obj_t *parent) {
  d.box = lv_obj_create(parent);
  lv_obj_remove_style_all(d.box);
  lv_obj_set_size(d.box, kDialW, kDialSize);
  lv_obj_align(d.box, LV_ALIGN_LEFT_MID, 20, 0);
  lv_obj_set_scrollable(d.box, false);

  d.img = lv_image_create(d.box);
  lv_obj_set_pos(d.img, 0, 0);
  lv_obj_set_size(d.img, kDialW, kDialSize);
}

void buildHub(Dial &d) {
  d.hub = makePanel(d.box);
  lv_obj_set_style_radius(d.hub, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_size(d.hub, aspectW(kHubSize), kHubSize);
  lv_obj_center(d.hub);
  lv_obj_set_flex_flow(d.hub, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(d.hub, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(d.hub, 0, 0);

  // Wind angles on one line (apparent and true, in their marker colours), the side is shown by the dial.
  lv_obj_t *angles = lv_obj_create(d.hub);
  lv_obj_remove_style_all(angles);
  lv_obj_set_size(angles, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(angles, LV_FLEX_FLOW_ROW);
  lv_obj_set_style_pad_column(angles, 8, 0);
  lv_obj_set_style_pad_bottom(angles, 4, 0);
  // Angles without a letter (the dial markers already say which is which), each one in a pill tinted with its
  // marker colour, in a fixed width with the text centred: the row keeps its place when the digits change.
  int32_t angle_w = 0;
  lv_obj_t **const slots[] = {&d.hub_top, &d.hub_bottom};
  for (lv_obj_t **slot : slots) {
    lv_obj_t *l = lv_label_create(angles);
    lv_obj_add_style(l, &st_title, 0);
    lv_obj_set_style_radius(l, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(l, LV_OPA_20, 0);
    lv_obj_set_style_border_width(l, 2, 0);
    lv_obj_set_style_border_opa(l, LV_OPA_60, 0);
    lv_obj_set_style_pad_hor(l, 7, 0);
    lv_obj_set_style_pad_ver(l, 3, 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    if (angle_w == 0) {
      lv_label_set_text(l, "888\xC2\xB0");
      lv_obj_update_layout(l);
      angle_w = lv_obj_get_width(l);
    }
    lv_obj_set_width(l, angle_w);
    lv_label_set_text(l, "---");
    *slot = l;
  }
  d.hub_value = lv_label_create(d.hub);
  lv_obj_add_style(d.hub_value, &st_big, 0);
  lv_label_set_text(d.hub_value, "--");
  d.hub_unit = lv_label_create(d.hub);
  lv_obj_add_style(d.hub_unit, &st_unit, 0);
  lv_label_set_text(d.hub_unit, "");
}

// "40°" in a pill of the marker colour of that wind (0..180, either side).
void angleLine(lv_obj_t *label, bool ok, float angle, uint32_t color) {
  char line[24];
  if (ok) {
    float a = fmodf(angle, 360.0f);
    if (a < 0) a += 360.0f;
    if (a > 180.0f) a = 360.0f - a;
    snprintf(line, sizeof(line), "%.0f\xC2\xB0", a);
  } else {
    strcpy(line, "---");
  }
  setText(label, line);
  const lv_color_t c = lv_color_hex(color);
  lv_obj_set_style_text_color(label, c, 0);
  lv_obj_set_style_bg_color(label, c, 0);
  lv_obj_set_style_border_color(label, c, 0);
}

void showPalette(Dial &d) {
  if (d.img != nullptr && d.bufs[g_palette] != nullptr) lv_image_set_src(d.img, d.bufs[g_palette]);
}

// Hub: apparent and true wind angles, apparent wind speed.
void refreshHub(Dial &d) {
  char buf[24], line[40];
  const Data &g = g_data;
  if (g.aws_ok) formatSpeed(buf, sizeof(buf), g.aws, g_settings.wind);
  else strcpy(buf, "--");
  setText(d.hub_value, buf);
  angleLine(d.hub_top, g.awa_ok, g.awa, palette().awa);
  angleLine(d.hub_bottom, g.twa_ok, g.twa, palette().twa);
  snprintf(line, sizeof(line), "AWS %s", speedUnit(g_settings.wind));
  setText(d.hub_unit, line);
}

// ---------------------------------------------------------------------------------------------------------------
// Wind page
// ---------------------------------------------------------------------------------------------------------------
const char *kWindLabels[] = {"0", "30", "60", "90", "120", "150", "180", "150", "120", "90", "60", "30", "", nullptr};
const DialSpec kWindDial = {kDialSize, 0, 360, 360, 270, 73, 6, kWindLabels, 20, 60, 300, 340};

Dial w_dial;
Marker w_mark_awa = {nullptr, nullptr, kDialW / 2, kDialC, kDialC - 38, true, INT32_MIN};          // tip at the outer edge
Marker w_mark_twa = {nullptr, nullptr, kDialW / 2, kDialC, kHubSize / 2 + 33, false, INT32_MIN};   // just outside the hub
ValueCard w_tws, w_temp, w_stw, w_sog, w_depth, w_pos;
lv_obj_t *w_rudder_bar = nullptr;
lv_obj_t *w_rudder_value = nullptr;

}  // namespace

lv_obj_t *makeRudderCard(lv_obj_t *parent, lv_obj_t **bar, lv_obj_t **value) {
  lv_obj_t *rc = makePanel(parent);
  lv_obj_t *t = lv_label_create(rc);
  lv_obj_add_style(t, &st_title, 0);
  lv_label_set_text(t, "Barre");
  lv_obj_align(t, LV_ALIGN_TOP_LEFT, 0, 0);
  *value = lv_label_create(rc);
  lv_obj_add_style(*value, &st_title, 0);
  lv_label_set_text(*value, "---");
  lv_obj_align(*value, LV_ALIGN_TOP_RIGHT, 0, 0);
  *bar = makeSideBar(rc, 35);
  lv_obj_set_size(*bar, LV_PCT(100), 22);
  lv_obj_align(*bar, LV_ALIGN_BOTTOM_MID, 0, 0);
  return rc;
}

void refreshRudder(lv_obj_t *bar, lv_obj_t *value) {
  char buf[24];
  if (g_data.rudder_ok) {
    const int32_t r = (int32_t)lroundf(g_data.rudder);
    setSideBar(bar, r);
    snprintf(buf, sizeof(buf), "%ld\xC2\xB0 %s", (long)labs(r), r < 0 ? "Bd" : (r > 0 ? "Td" : ""));
    setText(value, buf);
  } else {
    setSideBar(bar, 0);
    setText(value, "---");
  }
}


void windBuild(lv_obj_t *tile) {
  buildDial(w_dial, tile);
  createMarker(w_dial.box, w_mark_twa, "T");
  createMarker(w_dial.box, w_mark_awa, "A");  // created last: drawn on top when both overlap
  buildHub(w_dial);

  lv_obj_t *grid = lv_obj_create(tile);
  lv_obj_remove_style_all(grid);
  lv_obj_set_size(grid, 456, 512);
  lv_obj_align(grid, LV_ALIGN_RIGHT_MID, -16, 0);
  lv_obj_set_scrollable(grid, false);
  static const int32_t cols[] = {LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST};
  static const int32_t rows[] = {LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1), 100, LV_GRID_TEMPLATE_LAST};
  lv_obj_set_grid_dsc_array(grid, cols, rows);
  lv_obj_set_style_pad_column(grid, 12, 0);
  lv_obj_set_style_pad_row(grid, 12, 0);

  w_tws = makeCard(grid, "TWS", "");
  w_temp = makeCard(grid, "Temp. eau", "\xC2\xB0" "C");
  w_stw = makeCard(grid, "STW", "");
  w_sog = makeCard(grid, "SOG", "");
  w_depth = makeCard(grid, "Profondeur", "");
  w_pos = makeCard(grid, "Position", "");
  lv_obj_set_style_text_font(w_pos.value, &ui_f26, 0);  // latitude + longitude on two lines
  lv_obj_set_style_text_line_space(w_pos.value, 4, 0);
  lv_obj_set_hidden(w_pos.unit, true);
  ValueCard *cards[] = {&w_tws, &w_temp, &w_stw, &w_sog, &w_depth, &w_pos};
  for (int i = 0; i < 6; i++) {
    lv_obj_set_grid_cell(cards[i]->card, LV_GRID_ALIGN_STRETCH, i % 2, 1, LV_GRID_ALIGN_STRETCH, i / 2, 1);
  }
  lv_obj_t *rc = makeRudderCard(grid, &w_rudder_bar, &w_rudder_value);
  lv_obj_set_grid_cell(rc, LV_GRID_ALIGN_STRETCH, 0, 2, LV_GRID_ALIGN_STRETCH, 3, 1);
}

void windRenderDial(int pal) { w_dial.bufs[pal] = renderDial(w_dial.box, kWindDial, kPalettes[pal]); }
void windShowPalette() { showPalette(w_dial); }

void windRefresh() {
  char buf[24];
  const Data &d = g_data;

  setMarker(w_mark_awa, d.awa_ok, d.awa);
  setMarker(w_mark_twa, d.twa_ok, d.twa);
  refreshHub(w_dial);

  if (d.tws_ok) formatSpeed(buf, sizeof(buf), d.tws, g_settings.wind);
  else strcpy(buf, "---");
  setText(w_tws.value, buf);
  setText(w_tws.unit, speedUnit(g_settings.wind));

  if (d.sea_temp_ok) snprintf(buf, sizeof(buf), "%.1f", d.sea_temp);
  else strcpy(buf, "---");
  setText(w_temp.value, buf);

  if (d.stw_ok) formatSpeed(buf, sizeof(buf), d.stw, g_settings.speed);
  else strcpy(buf, "---");
  setText(w_stw.value, buf);
  setText(w_stw.unit, speedUnit(g_settings.speed));

  if (d.sog_ok) formatSpeed(buf, sizeof(buf), d.sog, g_settings.speed);
  else strcpy(buf, "---");
  setText(w_sog.value, buf);
  setText(w_sog.unit, speedUnit(g_settings.speed));

  if (d.depth_ok) formatDepth(buf, sizeof(buf), d.depth, g_settings.depth);
  else strcpy(buf, "---");
  setText(w_depth.value, buf);
  setText(w_depth.unit, depthUnit(g_settings.depth));

  {
    char lat[24], lon[24], pos[52];
    if (d.lat_ok) formatPosition(lat, sizeof(lat), d.lat, true, g_settings.position);
    else strcpy(lat, "---");
    if (d.lon_ok) formatPosition(lon, sizeof(lon), d.lon, false, g_settings.position);
    else strcpy(lon, "---");
    snprintf(pos, sizeof(pos), "%s\n%s", lat, lon);
    setText(w_pos.value, pos);
  }

  refreshRudder(w_rudder_bar, w_rudder_value);
}

}  // namespace ui
