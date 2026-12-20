// Building blocks of the bus debug pages (B&G Network, NMEA2000): left settings panel, counter tiles and lists.

#include "ui_internal.h"

#include <stdio.h>
#include <string.h>

namespace ui {

namespace {

lv_obj_t *plainBox(lv_obj_t *parent) {
  lv_obj_t *o = lv_obj_create(parent);
  lv_obj_remove_style_all(o);
  return o;
}

lv_obj_t *titledRow(lv_obj_t *parent, const char *title) {
  lv_obj_t *r = plainBox(parent);
  lv_obj_set_size(r, LV_PCT(100), LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(r, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_t *l = lv_label_create(r);
  lv_obj_add_style(l, &st_title, 0);
  lv_label_set_text(l, title);
  return r;
}

lv_obj_t *makeCell(lv_obj_t *row, int32_t width, bool right) {
  lv_obj_t *l = lv_label_create(row);
  lv_obj_set_width(l, width);
  lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_CLIP);
  lv_obj_set_style_text_align(l, right ? LV_TEXT_ALIGN_RIGHT : LV_TEXT_ALIGN_LEFT, 0);
  lv_label_set_text(l, "");
  return l;
}

lv_obj_t *makeRow(lv_obj_t *parent, const DebugList &L) {
  lv_obj_t *r = plainBox(parent);
  lv_obj_set_size(r, LV_PCT(100), LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
  lv_obj_set_style_pad_column(r, 6, 0);
  lv_obj_set_clickable(r, false);  // a tap goes to the list (the GNSS page switches its view on it)
  for (int i = 0; i < L.cols; i++) makeCell(r, L.widths[i], L.right[i]);
  return r;
}

}  // namespace

lv_obj_t *debugLeftPanel(lv_obj_t *tile, const char *title) {
  lv_obj_t *left = makePanel(tile);
  lv_obj_set_size(left, kDebugLeftW, 516);
  lv_obj_align(left, LV_ALIGN_LEFT_MID, 16, 0);
  lv_obj_set_flex_flow(left, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(left, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
  lv_obj_set_style_pad_all(left, 14, 0);
  lv_obj_t *t = lv_label_create(left);
  lv_obj_set_style_text_font(t, &ui_f36, 0);
  lv_label_set_text(t, title);
  return left;
}

lv_obj_t *debugDropdown(lv_obj_t *parent, const char *title, const char *options) {
  lv_obj_t *dd = lv_dropdown_create(titledRow(parent, title));
  lv_dropdown_set_options(dd, options);
  lv_obj_set_width(dd, 180);
  lv_obj_add_style(dd, &st_btn, 0);
  lv_obj_t *list = lv_dropdown_get_list(dd);
  lv_obj_add_style(list, &st_btn, 0);
  lv_obj_set_style_text_font(list, &ui_f26, 0);
  return dd;
}

lv_obj_t *debugInfo(lv_obj_t *parent, const char *title) {
  lv_obj_t *v = lv_label_create(titledRow(parent, title));
  lv_obj_set_style_text_font(v, &ui_f26, 0);
  lv_label_set_text(v, "---");
  return v;
}

lv_obj_t *debugSwitch(lv_obj_t *parent, const char *title, lv_event_cb_t on_change) {
  lv_obj_t *sw = lv_switch_create(titledRow(parent, title));
  lv_obj_set_size(sw, 76, 38);
  lv_obj_add_event_cb(sw, on_change, LV_EVENT_VALUE_CHANGED, nullptr);
  return sw;
}

lv_obj_t *debugButtons(lv_obj_t *left) {
  lv_obj_t *b = plainBox(left);
  lv_obj_set_size(b, LV_PCT(100), LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW_WRAP);
  lv_obj_set_flex_align(b, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(b, 10, 0);
  return b;
}

lv_obj_t *debugRight(lv_obj_t *tile) {
  lv_obj_t *right = plainBox(tile);
  lv_obj_set_size(right, 1024 - 16 - kDebugLeftW - 12 - 16, 516);
  lv_obj_align(right, LV_ALIGN_RIGHT_MID, -16, 0);
  lv_obj_set_flex_flow(right, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(right, 12, 0);
  lv_obj_t *counters = plainBox(right);
  lv_obj_set_size(counters, LV_PCT(100), 130);
  lv_obj_set_flex_flow(counters, LV_FLEX_FLOW_ROW);
  lv_obj_set_style_pad_column(counters, 12, 0);
  lv_obj_t *lists = plainBox(right);
  lv_obj_set_width(lists, LV_PCT(100));
  lv_obj_set_flex_grow(lists, 1);
  lv_obj_set_flex_flow(lists, LV_FLEX_FLOW_ROW);
  lv_obj_set_style_pad_column(lists, 12, 0);
  return right;
}

DebugCounter debugCounter(lv_obj_t *right, const char *title) {
  lv_obj_t *c = makePanel(lv_obj_get_child(right, 0));
  lv_obj_set_flex_grow(c, 1);
  lv_obj_set_height(c, LV_PCT(100));
  lv_obj_set_style_pad_all(c, 8, 0);
  lv_obj_set_flex_flow(c, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(c, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
  lv_obj_t *t = lv_label_create(c);
  lv_obj_add_style(t, &st_title, 0);
  lv_obj_set_style_text_font(t, &ui_f22, 0);
  lv_label_set_text(t, title);
  DebugCounter k;
  k.value = lv_label_create(c);
  lv_obj_set_style_text_font(k.value, &ui_f36, 0);
  lv_label_set_text(k.value, "0");
  k.detail = lv_label_create(c);
  lv_obj_add_style(k.detail, &st_unit, 0);
  lv_obj_set_style_text_font(k.detail, &ui_f16, 0);
  lv_label_set_text(k.detail, "");
  return k;
}

DebugList debugList(lv_obj_t *right, const char *title, int cols, const char *const *headers, const int32_t *widths,
                    const bool *right_aligned) {
  DebugList L = {};
  L.cols = cols;
  for (int i = 0; i < cols; i++) {
    L.widths[i] = widths[i];
    L.right[i] = right_aligned[i];
  }
  lv_obj_t *p = makePanel(lv_obj_get_child(right, 1));
  lv_obj_set_flex_grow(p, 1);
  lv_obj_set_height(p, LV_PCT(100));
  lv_obj_set_style_pad_all(p, 10, 0);
  lv_obj_set_flex_flow(p, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(p, 4, 0);

  lv_obj_t *head = titledRow(p, title);
  L.count = lv_label_create(head);
  lv_obj_add_style(L.count, &st_title, 0);
  lv_label_set_text(L.count, "0");

  lv_obj_t *hdr = makeRow(p, L);
  lv_obj_add_style(hdr, &st_title, 0);
  lv_obj_set_style_text_font(hdr, &ui_f16, 0);
  for (int i = 0; i < cols; i++) lv_label_set_text(lv_obj_get_child(hdr, i), headers[i]);

  L.box = plainBox(p);
  lv_obj_set_width(L.box, LV_PCT(100));
  lv_obj_set_flex_grow(L.box, 1);
  lv_obj_set_flex_flow(L.box, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(L.box, 2, 0);
  lv_obj_set_style_text_font(L.box, &ui_f16, 0);
  lv_obj_set_scroll_dir(L.box, LV_DIR_VER);
  lv_obj_set_scrollbar_mode(L.box, LV_SCROLLBAR_MODE_AUTO);
  lv_obj_set_scroll_chain_hor(L.box, false);
  lv_obj_set_scroll_chain_ver(L.box, false);  // a drag on the list scrolls it, never slides the page out
  return L;
}

void debugListRow(DebugList &L, int index, const char *const *cells, const lv_color_t *color) {
  while (L.rows <= index) {
    makeRow(L.box, L);
    L.rows++;
  }
  lv_obj_t *row = lv_obj_get_child(L.box, index);
  lv_obj_set_hidden(row, false);
  for (int i = 0; i < L.cols; i++) setText(lv_obj_get_child(row, i), cells[i]);
  if (color != nullptr) lv_obj_set_style_text_color(row, *color, 0);
  else lv_obj_remove_local_style_prop(row, LV_STYLE_TEXT_COLOR, 0);
}

void debugListEnd(DebugList &L, int count) {
  for (int i = count; i < L.rows; i++) lv_obj_set_hidden(lv_obj_get_child(L.box, i), true);
  char buf[12];
  snprintf(buf, sizeof(buf), "%d", count);
  setText(L.count, buf);
}

void debugAge(char *out, size_t cap, uint32_t age_ms) {
  if (age_ms < 10000) snprintf(out, cap, "%.1f s", age_ms / 1000.0f);
  else if (age_ms < 120000) snprintf(out, cap, "%lu s", (unsigned long)(age_ms / 1000));
  else if (age_ms < 7200000) snprintf(out, cap, "%lu min", (unsigned long)(age_ms / 60000));
  else snprintf(out, cap, "%lu h", (unsigned long)(age_ms / 3600000));
}

void DebugRate::update(uint32_t now, uint32_t count) {
  if (count < last_count || last_ms == 0) {  // first call or counters cleared
    last_count = count;
    last_ms = now;
    rate = 0;
  } else if (now - last_ms >= 2000) {
    rate = (count - last_count) * 1000.0f / (now - last_ms);
    last_count = count;
    last_ms = now;
  }
}

}  // namespace ui
