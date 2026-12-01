// Tides page: one card per port with the height (rising / falling) and the next high and low waters, in local time,
// at the selected time: now, or moved forwards / backwards for all the ports at once with the buttons at the bottom.
// Predictions are recomputed every 10 minutes (or when the clock or the selection jumps), the height every minute.

#include "ui_internal.h"

#include <stdio.h>
#include <string.h>
#include "tides.h"

namespace ui {
namespace {

constexpr int kEventRows = 4;
constexpr time_t kRecomputeS = 600;

struct TideCard {
  lv_obj_t *now = nullptr;
  lv_obj_t *type[kEventRows] = {};
  lv_obj_t *time[kEventRows] = {};
  lv_obj_t *extra[kEventRows] = {};  // high water: coefficient badge; low water: range of the ebb
  lv_obj_t *height[kEventRows] = {};
};

TideCard t_cards[tides::kPortCount];
lv_obj_t *t_footer = nullptr;   // selected date / time, or status message
lv_obj_t *t_now_btn = nullptr;
time_t t_offset = 0;            // selected time - now (s)
time_t t_events_at = 0;     // utc of the last event computation
time_t t_height_at = 0;     // utc minute of the last height update
bool t_had_time = true;

const char *const kDays[7] = {"dim", "lun", "mar", "mer", "jeu", "ven", "sam"};
const char *const kMonths[12] = {"janv", "févr", "mars", "avr", "mai", "juin", "juil", "août", "sept", "oct", "nov", "déc"};

lv_obj_t *makeRow(lv_obj_t *parent) {
  lv_obj_t *r = lv_obj_create(parent);
  lv_obj_remove_style_all(r);
  lv_obj_set_size(r, LV_PCT(100), LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(r, 8, 0);
  return r;
}

lv_obj_t *makeLabel(lv_obj_t *parent, lv_style_t *style, const char *text) {
  lv_obj_t *l = lv_label_create(parent);
  lv_obj_add_style(l, style, 0);
  lv_label_set_text(l, text);
  return l;
}

void buildCard(lv_obj_t *parent, int port, int col, int row) {
  lv_obj_t *c = makePanel(parent);
  lv_obj_set_grid_cell(c, LV_GRID_ALIGN_STRETCH, col, 1, LV_GRID_ALIGN_STRETCH, row, 1);
  lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(c, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
  lv_obj_set_style_pad_row(c, 0, 0);
  lv_obj_set_style_pad_ver(c, 6, 0);
  lv_obj_remove_flag(c, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t *head = makeRow(c);
  lv_obj_set_flex_align(head, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  makeLabel(head, &st_title, tides::portName(port));
  TideCard &tc = t_cards[port];
  tc.now = makeLabel(head, &st_title, "---");

  if (!tides::portAvailable(port)) {
    lv_obj_t *l = makeLabel(c, &st_unit, "Pas de constantes de marée pour ce port");
    lv_obj_set_style_pad_top(l, 30, 0);
    return;
  }
  for (int i = 0; i < kEventRows; i++) {
    lv_obj_t *r = makeRow(c);
    tc.type[i] = makeLabel(r, &st_title, "");
    lv_obj_set_width(tc.type[i], 52);
    tc.time[i] = makeLabel(r, &st_mid, "--:--");
    lv_obj_set_style_text_font(tc.time[i], &ui_f36, 0);
    lv_obj_set_flex_grow(tc.time[i], 1);
    tc.extra[i] = makeLabel(r, &st_unit, "");
    lv_obj_set_width(tc.extra[i], 76);
    lv_obj_set_style_text_align(tc.extra[i], LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_radius(tc.extra[i], 14, 0);
    lv_obj_set_style_pad_ver(tc.extra[i], 1, 0);
    tc.height[i] = makeLabel(r, &st_mid, "");
    lv_obj_set_style_text_font(tc.height[i], &ui_f36, 0);
    lv_obj_set_style_text_align(tc.height[i], LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_set_width(tc.height[i], 120);
  }
}

void showNoTime() {
  for (int p = 0; p < tides::kPortCount; p++) {
    TideCard &tc = t_cards[p];
    setText(tc.now, "---");
    if (tc.time[0] == nullptr) continue;
    for (int i = 0; i < kEventRows; i++) {
      setText(tc.type[i], "");
      setText(tc.time[i], i == 0 ? "--:--" : "");
      setText(tc.height[i], "");
    }
  }
  setText(t_footer, "En attente de l'heure GNSS…");
}

void updateEvents(time_t now) {
  struct tm today, ev;
  localtime_r(&now, &today);
  const Palette &pal = palette();
  for (int p = 0; p < tides::kPortCount; p++) {
    TideCard &tc = t_cards[p];
    if (tc.time[0] == nullptr) continue;
    // From 7 h before: the event preceding the selected time gives the range of the first displayed tide.
    tides::Event all[kEventRows + 3];
    const int m = tides::nextEvents(p, now - 7 * 3600, all, kEventRows + 3);
    int first = 0;
    while (first < m && all[first].utc < now) first++;
    const tides::Event *events = all + first;
    const int n = m - first;
    for (int i = 0; i < kEventRows; i++) {
      char buf[24];
      if (i >= n) {
        setText(tc.type[i], "");
        setText(tc.time[i], "");
        setText(tc.extra[i], "");
        lv_obj_set_style_bg_opa(tc.extra[i], LV_OPA_TRANSP, 0);
        setText(tc.height[i], "");
        continue;
      }
      // High water: coefficient in a badge; low water: range (marnage) since the previous high water.
      if (events[i].high) {
        snprintf(buf, sizeof(buf), "%d", events[i].coef);
        lv_obj_set_style_bg_opa(tc.extra[i], LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(tc.extra[i], lv_color_hex(events[i].coef >= 95 ? pal.twa : pal.border), 0);
        lv_obj_set_style_text_color(tc.extra[i], lv_color_hex(events[i].coef >= 95 ? pal.bg : pal.text), 0);
      } else {
        if (first + i > 0) snprintf(buf, sizeof(buf), LV_SYMBOL_DOWN " %.1f", all[first + i - 1].height - events[i].height);
        else buf[0] = 0;
        lv_obj_set_style_bg_opa(tc.extra[i], LV_OPA_TRANSP, 0);
        lv_obj_set_style_text_color(tc.extra[i], lv_color_hex(pal.muted), 0);
      }
      setText(tc.extra[i], buf);
      setText(tc.type[i], events[i].high ? "PM" : "BM");
      lv_obj_set_style_text_color(tc.type[i], lv_color_hex(events[i].high ? pal.awa : pal.muted), 0);
      localtime_r(&events[i].utc, &ev);
      if (ev.tm_yday == today.tm_yday && ev.tm_year == today.tm_year) strftime(buf, sizeof(buf), "%H:%M", &ev);
      else snprintf(buf, sizeof(buf), "%s %02d:%02d", kDays[ev.tm_wday], ev.tm_hour, ev.tm_min);
      setText(tc.time[i], buf);
      snprintf(buf, sizeof(buf), "%.1f m", events[i].height);
      setText(tc.height[i], buf);
    }
  }
}

void updateHeights(time_t now) {
  for (int p = 0; p < tides::kPortCount; p++) {
    float h;
    bool rising;
    char buf[24];
    if (tides::heightAt(p, now, &h, &rising)) {
      snprintf(buf, sizeof(buf), "%.1f m %s", h, rising ? LV_SYMBOL_UP : LV_SYMBOL_DOWN);
      setText(t_cards[p].now, buf);
    }
  }
}


void tidesInvalidate() { t_events_at = 0; t_height_at = 0; }

void onShift(lv_event_t *e) {
  const intptr_t step = (intptr_t)lv_event_get_user_data(e);
  if (lv_event_get_code(e) == LV_EVENT_CLICKED) beep();
  if (step == 0) t_offset = 0;
  else t_offset += (time_t)step;
  tidesInvalidate();
  tidesRefresh();
}

lv_obj_t *shiftButton(lv_obj_t *parent, const char *text, intptr_t step) {
  lv_obj_t *b = makeButton(parent, text, onShift, (void *)step);  // CLICKED
  lv_obj_add_event_cb(b, onShift, LV_EVENT_LONG_PRESSED_REPEAT, (void *)step);  // hold: keeps moving
  lv_obj_set_size(b, step == 0 ? 112 : 78, 52);
  return b;
}

// Selected date and time (local), highlighted when it is not now.
void showSelection(time_t at) {
  struct tm t;
  char buf[40];
  localtime_r(&at, &t);
  snprintf(buf, sizeof(buf), "%s%s %d %s %02d:%02d", "", kDays[t.tm_wday], t.tm_mday,
           kMonths[t.tm_mon], t.tm_hour, t.tm_min);
  setText(t_footer, buf);
  lv_obj_set_style_text_color(t_footer, lv_color_hex(t_offset == 0 ? palette().text : palette().twa), 0);
  lv_obj_set_state(t_now_btn, LV_STATE_DISABLED, t_offset == 0);
}

}  // namespace

void tidesBuild(lv_obj_t *tile) {
  lv_obj_t *g = lv_obj_create(tile);
  lv_obj_remove_style_all(g);
  lv_obj_set_size(g, 992, 512);
  lv_obj_center(g);
  lv_obj_remove_flag(g, LV_OBJ_FLAG_SCROLLABLE);
  static const int32_t cols[] = {LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST};
  static const int32_t rows[] = {LV_GRID_FR(1), LV_GRID_FR(1), 52, LV_GRID_TEMPLATE_LAST};
  lv_obj_set_grid_dsc_array(g, cols, rows);
  lv_obj_set_style_pad_column(g, 12, 0);
  lv_obj_set_style_pad_row(g, 10, 0);

  buildCard(g, tides::kCarteret, 0, 0);
  buildCard(g, tides::kStPeterPort, 1, 0);
  buildCard(g, tides::kAlderney, 0, 1);
  buildCard(g, tides::kStHelier, 1, 1);

  // Time selection, common to all the ports.
  lv_obj_t *bar = lv_obj_create(g);
  lv_obj_remove_style_all(bar);
  lv_obj_set_grid_cell(bar, LV_GRID_ALIGN_STRETCH, 0, 2, LV_GRID_ALIGN_STRETCH, 2, 1);
  lv_obj_remove_flag(bar, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(bar, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(bar, 8, 0);
  shiftButton(bar, "-1j", -86400);
  shiftButton(bar, "-6h", -6 * 3600);
  shiftButton(bar, "-1h", -3600);
  t_footer = lv_label_create(bar);
  lv_obj_add_style(t_footer, &st_title, 0);
  lv_obj_set_flex_grow(t_footer, 1);
  lv_obj_set_style_text_align(t_footer, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_long_mode(t_footer, LV_LABEL_LONG_MODE_DOTS);
  lv_label_set_text(t_footer, "");
  shiftButton(bar, "+1h", 3600);
  shiftButton(bar, "+6h", 6 * 3600);
  shiftButton(bar, "+1j", 86400);
  t_now_btn = shiftButton(bar, "Actuel", 0);
}

void tidesRefresh() {
  time_t now;
  if (!nowUtc(&now)) {
    if (t_had_time) showNoTime();
    t_had_time = false;
    t_events_at = 0;
    return;
  }
  t_had_time = true;
  now += t_offset;  // selected time
  const time_t since = now - t_events_at;
  if (t_events_at == 0 || since >= kRecomputeS || since < 0) {
    updateEvents(now);
    t_events_at = now;
    showSelection(now);
  }
  if (now / 60 != t_height_at) {
    updateHeights(now);
    t_height_at = now / 60;
  }
}


}  // namespace ui
