// Trip page ("Sortie"): statistics of the current trip, or of the last one, detected automatically (see trip.h).

#include "ui_internal.h"

#include <stdio.h>
#include <string.h>
#include "trip.h"

namespace ui {
namespace {

lv_obj_t *s_status = nullptr;
ValueCard s_start, s_duration, s_distance, s_sog_avg, s_sog_max, s_stw_avg, s_stw_max, s_tws_avg, s_tws_max;
lv_obj_t *s_reset = nullptr;

void onReset(lv_event_t *) {
  NavLock nav_lock;  // nav state (nav_data.h)
  beep();
  tripReset();
}

void showTime(lv_obj_t *label, time_t utc) {
  char buf[16];
  if (utc == 0) {
    setText(label, "--:--");
    return;
  }
  struct tm t;
  localtime_r(&utc, &t);
  snprintf(buf, sizeof(buf), "%02d:%02d", t.tm_hour, t.tm_min);
  setText(label, buf);
}

void showSpeed(const ValueCard &c, bool ok, float kn, int unit) {
  char buf[16];
  if (ok) formatSpeed(buf, sizeof(buf), kn, unit);
  else strcpy(buf, "---");
  setText(c.value, buf);
  setText(c.unit, speedUnit(unit));
}

}  // namespace

void tripBuild(lv_obj_t *tile) {
  lv_obj_t *g = lv_obj_create(tile);
  lv_obj_remove_style_all(g);
  lv_obj_set_size(g, 992, 512);
  lv_obj_center(g);
  lv_obj_set_scrollable(g, false);
  static const int32_t cols[] = {LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST};
  static const int32_t rows[] = {52, LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST};
  lv_obj_set_grid_dsc_array(g, cols, rows);
  lv_obj_set_style_pad_column(g, 12, 0);
  lv_obj_set_style_pad_row(g, 12, 0);

  // Status line + reset button.
  lv_obj_t *head = lv_obj_create(g);
  lv_obj_remove_style_all(head);
  lv_obj_set_grid_cell(head, LV_GRID_ALIGN_STRETCH, 0, 3, LV_GRID_ALIGN_STRETCH, 0, 1);
  lv_obj_set_scrollable(head, false);
  lv_obj_set_flex_flow(head, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(head, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  s_status = lv_label_create(head);
  lv_obj_add_style(s_status, &st_title, 0);
  lv_obj_set_flex_grow(s_status, 1);
  lv_label_set_long_mode(s_status, LV_LABEL_LONG_MODE_DOTS);
  lv_label_set_text(s_status, "");
  s_reset = makeButton(head, "Effacer", onReset, nullptr);
  lv_obj_set_size(s_reset, 140, 48);

  s_start = makeCard(g, "Départ", "");
  s_duration = makeCard(g, "Durée", "h:mm");
  s_distance = makeCard(g, "Distance", "");
  s_sog_avg = makeCard(g, "SOG moyenne", "");
  s_sog_max = makeCard(g, "SOG max", "");
  s_stw_max = makeCard(g, "STW max", "");
  s_stw_avg = makeCard(g, "STW moyenne", "");
  s_tws_avg = makeCard(g, "TWS moyen", "");
  s_tws_max = makeCard(g, "TWS max", "");
  ValueCard *cards[] = {&s_start, &s_duration, &s_distance, &s_sog_avg, &s_sog_max, &s_stw_max,
                        &s_stw_avg, &s_tws_avg, &s_tws_max};
  for (int i = 0; i < 9; i++) {
    lv_obj_set_grid_cell(cards[i]->card, LV_GRID_ALIGN_STRETCH, i % 3, 1, LV_GRID_ALIGN_STRETCH, 1 + i / 3, 1);
  }
}

void tripRefresh() {
  const TripStats &t = tripStats();
  char buf[64], a[16], b[16];
  const bool have = t.state != TripState::Waiting;

  switch (t.state) {
    case TripState::Waiting:
      snprintf(buf, sizeof(buf), "En attente du départ (%.0f m de déplacement)", kTripStartM);
      break;
    case TripState::Running:
      snprintf(buf, sizeof(buf), "Sortie en cours");
      break;
    case TripState::Finished: {
      struct tm tm;
      if (t.end_utc != 0) {
        localtime_r(&t.end_utc, &tm);
        snprintf(buf, sizeof(buf), "Dernière sortie, arrivée %02d/%02d à %02d:%02d", tm.tm_mday, tm.tm_mon + 1,
                 tm.tm_hour, tm.tm_min);
      } else {
        snprintf(buf, sizeof(buf), "Dernière sortie");
      }
      break;
    }
  }
  setText(s_status, buf);
  lv_obj_set_style_text_color(s_status, lv_color_hex(t.state == TripState::Running ? palette().led : palette().muted),
                              0);
  lv_obj_set_state(s_reset, LV_STATE_DISABLED, !have);

  if (have) showTime(s_start.value, t.start_utc);
  else setText(s_start.value, "--:--");

  if (have) {
    snprintf(buf, sizeof(buf), "%lu:%02lu", (unsigned long)(t.duration_s / 3600),
             (unsigned long)((t.duration_s / 60) % 60));
  } else {
    strcpy(buf, "-:--");
  }
  setText(s_duration.value, buf);

  if (have) formatDistance(a, sizeof(a), t.distance_nm, g_settings.distance);
  else strcpy(a, "---");
  setText(s_distance.value, a);
  setText(s_distance.unit, distanceUnit(g_settings.distance));

  const float hours = t.duration_s / 3600.0f;
  showSpeed(s_sog_avg, have && hours > 0.01f, hours > 0 ? t.distance_nm / hours : 0, g_settings.speed);
  showSpeed(s_sog_max, have && t.sog_max > 0, t.sog_max, g_settings.speed);
  showSpeed(s_stw_max, have && t.stw_max > 0, t.stw_max, g_settings.speed);
  showSpeed(s_stw_avg, have && t.stw_avg > 0, t.stw_avg, g_settings.speed);
  showSpeed(s_tws_avg, have && t.tws_avg > 0, t.tws_avg, g_settings.wind);
  showSpeed(s_tws_max, have && t.tws_max > 0, t.tws_max, g_settings.wind);
  (void)b;
}

}  // namespace ui
