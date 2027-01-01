#include "wasmoment.h"
#include <cstring>
#include "texts.h"
#include "esphome/core/log.h"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>

namespace esphome::wasmoment {

using tessera::Font;
namespace ui = tessera::ui;
using ::wasmoment_plan::Q;

static uint32_t day_start(uint32_t t) {
  const tessera::LocalTime n = tessera::local_time(t);
  return t - (n.hour * 3600 + n.minute * 60 + n.second);
}
// shortcut: on the two days the clocks change, hours after the change are one off; use local time per hour if it matters.
static uint32_t at_hour(uint32_t day, int hour) { return day + hour * 3600; }

static std::string date_of(uint32_t t) {
  const tessera::LocalTime n = tessera::local_time(t);
  char b[16];
  snprintf(b, sizeof(b), "%04d-%02d-%02d", n.year, n.month, n.day);
  return b;
}

static State parse_state(std::string s) {
  for (char &ch : s) ch = tolower(static_cast<unsigned char>(ch));
  for (const char *w : {"draait", "running", "run", "on", "wash", "washing", "drying"})
    if (s == w) return State::RUNNING;
  for (const char *w : {"klaar", "done", "finished", "finish", "complete", "completed", "end"})
    if (s == w) return State::DONE;
  if (s == "uit" || s == "off") return State::OFF;
  if (s.empty() || s == "unavailable" || s == "unknown") return State::UNKNOWN;
  return State::STANDBY;
}

static std::string hours_left(const Wasmoment &p, uint32_t seconds) {
  const int m = (seconds + 59) / 60;
  char b[16];
  if (m < 60) {
    snprintf(b, sizeof(b), "%d min", m);
    return b;
  }
  snprintf(b, sizeof(b), "%02d", m % 60);
  const std::string s = tessera::fill(p.tr("hours_min"), "h", std::to_string(m / 60));
  return tessera::fill(s.c_str(), "m", b);
}

static void place(lv_obj_t *o, int x, int y, int w, int h) {
  lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
  lv_obj_set_pos(o, x, y);
  lv_obj_set_size(o, w, h);
}
static void hide(lv_obj_t *o) { lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN); }
static void fill(lv_obj_t *block, theme::Role role) { lv_obj_set_style_bg_color(block, ui::color(role), 0); }
static void say(lv_obj_t *label, const std::string &text, Font font, theme::Role role) {
  ui::set_font(label, font);
  ui::set_color(label, role);
  ui::set_text(label, text);
}
static void center(lv_obj_t *label) { lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0); }
static void right(lv_obj_t *label) { lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_RIGHT, 0); }

// A key: a block with words in the middle, which lights by itself under a finger.
struct Key {
  lv_obj_t *box{}, *words{};
  int x = 0, y = 0, w = 0, h = 0;
  bool shown = false;
  void make(lv_obj_t *parent) {
    box = ui::block(parent, theme::ACCENT);
    words = ui::label(box, Font::BODY, theme::ON_ACCENT);
    center(words);
    ui::takes_taps(box);
    hide(box);
  }
  void show(int x_, int y_, int w_, int h_, const std::string &text, bool main = true) {
    x = x_, y = y_, w = w_, h = h_, shown = true;
    place(box, x, y, w, h);
    fill(box, main ? theme::ACCENT : theme::RAISED);
    say(words, text, Font::BODY, main ? theme::ON_ACCENT : theme::INK);
    place(words, 0, (h - ui::line_height(Font::BODY)) / 2, w, ui::line_height(Font::BODY));
  }
  void bell(int x_, int y_, int w_, int h_, bool set) {
    show(x_, y_, w_, h_, "", set);
    say(words, ui::icon(0xF009A), Font::ICON_SMALL, set ? theme::ON_ACCENT : theme::INK);
    place(words, 0, (h - ui::line_height(Font::ICON_SMALL)) / 2, w, ui::line_height(Font::ICON_SMALL));
  }
  void gone() {
    shown = false;
    hide(box);
  }
  bool hit(const tessera::Point &p) const { return shown && p.x >= x && p.x < x + w && p.y >= y && p.y < y + h; }
};

// ---- the plugin --------------------------------------------------------------------------------------------------------

const char *Wasmoment::tr(const char *key) const {
  const size_t lang = index_(language_);
  if (lang)
    for (const auto &row : TEXTS)
      if (!strcmp(row[0], key)) return row[lang];
  return this->text(key);
}

std::string Wasmoment::money(float euro) const {
  char b[24];
  snprintf(b, sizeof(b), "€%.2f", euro);
  std::string s = b;
  const std::string dot = this->tr("decimal");
  if (dot == ",") std::replace(s.begin(), s.end(), '.', ',');
  return s;
}

void Wasmoment::plan(Unit &u, uint32_t now) {
  u.days.clear();
  u.nights[0] = u.nights[1] = u.best = u.now = Moment{};
  if (!now || u.prices.p.empty()) return;
  uint32_t day = day_start(now);
  for (int d = 0; d < 2; d++, day += 86400) {
    for (const Moment &m : ::wasmoment_plan::day_moments(u.prices, u.cfg, at_hour(day, u.day_from), at_hour(day, u.day_to), now))
      u.days.push_back(m);
    if (u.night) u.nights[d] = ::wasmoment_plan::night_moment(u.prices, u.cfg, at_hour(day, 7), at_hour(day, 8), now);
  }
  for (const Moment &m : u.days)
    if (!u.best.ok() || m.cost < u.best.cost) u.best = m;
  for (const Moment &m : u.nights)
    if (m.ok() && (!u.best.ok() || m.cost <= u.best.cost)) u.best = m;
  u.now = ::wasmoment_plan::cost_at(u.prices, u.cfg, now / Q * Q);
}

static void timer_start(const std::string &timer, uint32_t seconds) {
  if (timer.empty() || seconds < 60) return;
  char b[16];
  snprintf(b, sizeof(b), "%02u:%02u:%02u", (unsigned) (seconds / 3600), (unsigned) (seconds % 3600 / 60),
           (unsigned) (seconds % 60));
  JsonDocument fields;
  fields["duration"] = b;
  tessera::action("timer.start", timer, fields.as<JsonVariantConst>());
}

// As the dashboard card: a day wash is announced 10 minutes ahead, a night wash is set on the machine now.
void Wasmoment::remind(Unit &u, const Moment &m, uint32_t now) {
  this->cancel(u);
  if (!m.night && m.s > now + 600) {
    u.remind_start = m.s - 600;
    timer_start(u.timer_start, u.remind_start - now);
  }
  if (u.cfg.dry_q() && m.ds > now + 60) {
    u.remind_dry = m.ds;
    timer_start(u.timer_dry, m.ds - now);
  }
}

void Wasmoment::cancel(Unit &u) {
  if (u.remind_start && !u.timer_start.empty()) tessera::action("timer.cancel", u.timer_start);
  if (u.remind_dry && !u.timer_dry.empty()) tessera::action("timer.cancel", u.timer_dry);
  u.remind_start = u.remind_dry = 0;
}

void Wasmoment::started(Unit &u) {
  if (u.remind_start && !u.timer_start.empty()) tessera::action("timer.cancel", u.timer_start);
  u.remind_start = 0;
}

void Wasmoment::price(Unit &u) {
  u.prices = Prices{};
  if (!u.source) return;
  u.prices = this->feed(u.source).raw;
  // Markup is in cents per kWh, VAT comes over both.
  for (float &p : u.prices.p) p = (p + u.markup / 100.0f) * (1.0f + u.vat / 100.0f);
}

void Wasmoment::fetch_(int source, uint32_t now, int day) {
  Feed &f = this->feed(source);
  JsonDocument request;
  if (source == 1) {
    request["ask"] = "call_service:tibber.get_prices";
    request["data"]["start"] = date_of(day_start(now)) + " 00:00:00";
    request["data"]["end"] = date_of(day_start(now) + 2 * 86400 + 3600) + " 00:00:00";
  } else {
    request["ask"] = "call_service:nordpool.get_prices_for_date";
    request["data"]["config_entry"] = f.entry;
    request["data"]["date"] = date_of(day_start(now) + day * 86400 + 12 * 3600);
  }
  f.asked = tessera::send(this, request.as<JsonObjectConst>());
  f.asked_day = day;
  f.asked_at = now;
  ESP_LOGI("wasmoment", "asked prices (source %d), request %u", source, (unsigned) f.asked);
  if (!f.asked) f.retry_at = now + 3;  // the app is not listening yet, right after a start
}

void Wasmoment::on_message(JsonObjectConst message) {
  const uint32_t re = message["re"] | 0u, now = tessera::epoch();
  for (int source = 1; source <= 2; source++) {
    Feed &f = this->feed(source);
    if (!f.asked || f.asked != re) continue;
    f.asked = 0;
    JsonObjectConst result = message["result"];
    JsonArrayConst list = result["prices"];
    const uint32_t start = result["start"] | 0u, next = result["next"] | 0u;
    const bool good = (message["ok"] | false) && list.size() && start;
    ESP_LOGI("wasmoment", "%u prices, ok %d, error %s", (unsigned) list.size(), good, message["error"] | "none");
    if (good) {
      std::vector<float> values;
      values.reserve(list.size());
      // Nord Pool is per MWh.
      for (JsonVariantConst v : list) values.push_back(v.isNull() ? NAN : v.as<float>() / (source == 2 ? 1000.0f : 1.0f));
      if (f.asked_day == 0) f.incoming = Prices{};
      f.incoming.put(start, next > start ? next - start : Q, values);
    }
    if (source == 2 && f.asked_day == 0 && good) {
      this->fetch_(source, now, 1);
      return;
    }
    // Tomorrow's Nord Pool prices are not there before the afternoon: today's alone are a good answer.
    if (good || f.asked_day == 1) {
      f.raw = f.incoming;
      f.fetched_q = now / Q;
      f.failed = false;
    } else {
      f.failed = true;
      f.retry_at = now + 60;
    }
    for (auto &entry : units_)
      if (entry.second.source == source) this->price(entry.second), this->plan(entry.second, now);
    tessera::refresh();
    return;
  }
}

// ---- messages on the glass ---------------------------------------------------------------------------------------------

class Notice : public tessera::Popup {
 public:
  Notice(const Wasmoment *plugin, std::string title, std::string body)
      : plugin_(plugin), title_text_(std::move(title)), body_text_(std::move(body)) {}
  void open(const tessera::PopupContext &c) override {
    title_ = ui::label(c.parent, Font::HEADLINE, theme::INK);
    body_ = ui::text(c.parent, Font::BODY, theme::MUTED);
    center(title_);
    center(body_);
    const int th = ui::line_height(Font::HEADLINE), bh = 3 * ui::line_height(Font::BODY), gap = ui::px(8);
    ui::set_text(title_, title_text_);
    ui::set_text(body_, body_text_);
    place(title_, 0, c.key + gap, c.width, th);
    place(body_, 0, c.key + gap + th + gap, c.width, bh);
    ok_.make(c.parent);
    ok_.show(0, c.key + 3 * gap + th + bh, c.width, ui::mm(9), plugin_->tr("ok"));
  }
  void on_tap() override { tessera::close_popup(plugin_); }

 private:
  const Wasmoment *plugin_;
  std::string title_text_, body_text_;
  lv_obj_t *title_{}, *body_{};
  Key ok_;
};

void Wasmoment::popup_(const char *title, const char *body) {
  const std::string t = this->tr(title), b = this->tr(body);
  tessera::show_popup(this, [this, t, b]() { return new Notice(this, t, b); });
}

void Wasmoment::on_interval(uint32_t) {
  const uint32_t now = tessera::epoch();
  if (!now || now == second_) return;
  // Until a tile uses prices, keep looking: the preview bench holds its clock still.
  if (this->feed(1).used || this->feed(2).used) second_ = now;
  for (int source = 1; source <= 2; source++) {
    Feed &f = this->feed(source);
    if (f.asked && now - f.asked_at > 15) f.asked = 0, f.failed = true, f.retry_at = now + 10;
    if (f.used && !f.asked && now >= f.retry_at && now / Q != f.fetched_q) this->fetch_(source, now, 0);
  }
  for (auto &entry : units_) {
    Unit &u = entry.second;
    // A machine that switched off sends no new readings: count the quiet minutes here.
    for (Machine *m : {&u.washer, &u.dryer}) {
      if (!m->metered || !m->has_watt || m->state != State::RUNNING) continue;
      m->state = m->meter.update(m->watt, u.running_w, now);
      if (m == &u.washer && m->state == State::DONE && u.done_popup) {
        this->popup_("pop_done", "pop_done_body");
        u.done_shown = true;
      }
    }
    if (u.remind_start && now >= u.remind_start) {
      u.remind_start = 0;
      if (u.washer.state != State::RUNNING) this->popup_("pop_wash", "pop_wash_body");
    }
    if (u.remind_dry && now >= u.remind_dry && u.washer.state != State::RUNNING) {
      u.remind_dry = 0;
      this->popup_("pop_dry", "pop_dry_body");
    }
  }
}

// ---- the tile ----------------------------------------------------------------------------------------------------------

static bool forecasts(const Unit &u, uint32_t now) {
  return u.washer.state == State::RUNNING && u.forecast.live(now, u.washer.since);
}

// When the whole wash is done, not only the phase shown.
static std::string ready_text(const Wasmoment &p, const Unit &u) {
  return tessera::fill(p.tr(u.forecast.sure == 2 ? "done_at" : "done_about"), "t", tessera::clock_text(u.forecast.eta));
}

// "Spinning · ready ~14:32", shorter when `room` (pixels, 0 no limit) asks for it.
static std::string forecast_text(const Wasmoment &p, const Unit &u, int room) {
  static const char *const PHASES[] = {"", "phase_heating", "phase_washing", "phase_spinning", "phase_rinsing",
                                       "phase_final_spin", "phase_probably_done"};
  const ::wasmoment_plan::Forecast &f = u.forecast;
  if (f.phase == 6) return p.tr(PHASES[f.phase]);
  const std::string when = tessera::clock_text(f.eta);
  const std::string end = ready_text(p, u);
  const std::string full = std::string(p.tr(PHASES[f.phase])) + " · " + end;
  if (room <= 0 || ui::text_width(full, Font::BODY) <= room) return full;
  if (ui::text_width(end, Font::BODY) <= room) return end;
  return f.sure == 2 ? when : "~" + when;
}

// The margin and how sure, under the machine when there is room for it.
static std::string margin_text(const Wasmoment &p, const Unit &u) {
  static const char *const SURE[] = {"sure_rough", "sure_fair", "sure_reliable"};
  const ::wasmoment_plan::Forecast &f = u.forecast;
  std::string s = p.tr(SURE[f.sure]);
  if (f.low && f.high > f.low + 60) s = tessera::clock_text(f.low) + "–" + tessera::clock_text(f.high) + " · " + s;
  return s;
}

static std::string state_text(const Wasmoment &p, const Unit &u, const Machine &m, bool washer, uint32_t now,
                              bool with_watt, int room = 0) {
  static const char *const KEYS[] = {"unknown", "off", "standby", "running", "done"};
  std::string s = p.tr(KEYS[static_cast<int>(m.state)]);
  if (washer && forecasts(u, now)) return forecast_text(p, u, room);
  if (washer && m.state == State::RUNNING && m.since) {
    const uint32_t end = m.since + static_cast<uint32_t>(u.cfg.wash_hours * 3600);
    if (end > now) return s + " · " + tessera::fill(p.tr("left"), "h", hours_left(p, end - now));
  }
  if (with_watt && m.has_watt) {
    char b[24];
    snprintf(b, sizeof(b), " · %.0f W", m.watt);
    s += b;
  }
  return s;
}

static std::string day_word(const Wasmoment &p, const Moment &m, uint32_t now) {
  if (m.night) return p.tr("night");
  return p.tr(tessera::days_from_today(m.s) == 0 ? "today" : "tomorrow");
}

static std::string how_line(const Wasmoment &p, const Unit &u, const Moment &m, uint32_t now) {
  const ::wasmoment_plan::Delay d = ::wasmoment_plan::delay_for(u.prices, u.cfg, m, now);
  std::string s = d.hours ? tessera::format(p.tr("set_delay"), d.hours) : std::string(p.tr("start_now"));
  if (u.cfg.dry_q()) s += " · " + tessera::fill(p.tr("dryer_at"), "t", tessera::clock_text(d.hours ? d.dry : m.ds));
  return s;
}

static void hour_row(lv_obj_t *const *labels, int x, int y, int w, int first, int line) {
  const int every = w / 8 >= 2 * line ? 3 : 6;
  for (int i = 0; i < 24; i++) {
    if ((first + i) % every) {
      hide(labels[i]);
      continue;
    }
    char b[4];
    snprintf(b, sizeof(b), "%02d", (first + i) % 24);
    say(labels[i], b, Font::BODY, theme::MUTED);
    // left edge on the hour it names; the last one may not run past the graph
    place(labels[i], x + i * w / 24, y, std::min(every * w / 24, w - i * w / 24), line);
  }
}

class WashTile : public tessera::Tile {
 public:
  explicit WashTile(Wasmoment *plugin) : plugin_(plugin) {}

  void create(const tessera::TileContext &c) override {
    width_ = c.width, height_ = c.height, narrow_ = c.columns < 2, tile_ = c.tile;
    Unit &u = plugin_->unit(tile_);
    u.wash_kwh_set = c.options["wash_kwh"] | 1.0f;
    u.dry_kwh_set = c.options["dry_kwh"] | 1.5f;
    u.cfg.wash_kwh = u.wash_kwh_set;
    u.cfg.dry_kwh = u.dry_kwh_set;
    u.cfg.max_wait = c.options["max_wait"] | 3.0f;
    u.wash_hours_set = c.options["wash_hours"] | 1.5f;
    u.dry_hours_set = c.options["dry_hours"] | 1.5f;
    u.cfg.wash_hours = u.wash_hours_set;
    u.cfg.dry_hours = u.dry_hours_set;
    u.day_from = c.options["day_from"] | 7;
    u.day_to = c.options["day_to"] | 23;
    u.night = c.options["night"] | true;
    u.done_popup = c.options["done_popup"] | true;
    const std::string source = c.options["prices"] | "none";
    const int kind = source == "tibber" ? 1 : source == "nordpool" ? 2 : 0;
    u.source = kind;
    u.entry = c.options["nordpool_entry"] | "";
    u.markup = c.options["markup"] | 0.0f;
    u.vat = c.options["vat"] | 0.0f;
    u.running_w = c.options["running_w"] | 15.0f;
    u.timer_start = c.options["timer_start"] | "";
    u.timer_dry = c.options["timer_dry"] | "";
    if (u.source) {
      Feed &f = plugin_->feed(u.source);
      f.used = true;
      if (u.source == 2 && f.entry != u.entry) f.entry = u.entry, f.fetched_q = 0, f.retry_at = 0;
    }
    plugin_->price(u);

    for (lv_obj_t **l : {&name1_, &state1_, &name2_, &state2_, &head_, &head2_, &price_, &sub_, &saved_}) {
      *l = ui::label(c.parent, Font::BODY, theme::INK);
      hide(*l);
    }
    right(state1_), right(state2_), right(price_), right(saved_);
    for (lv_obj_t *&b : bar_) b = ui::block(c.parent, theme::TRACK), hide(b);
    for (lv_obj_t *&h : hour_) h = ui::label(c.parent, Font::BODY, theme::MUTED), hide(h);
    for (int i = 0; i < 2; i++) {
      box_[i] = ui::block(c.parent, theme::TRACK);
      hide(box_[i]);
      icon_[i] = ui::label(box_[i], Font::ICON_SMALL, theme::INK);
      what_[i] = ui::label(box_[i], Font::BODY, theme::INK);
    }
    for (lv_obj_t *&m : mark_) m = ui::label(c.parent, Font::ICON_SMALL, theme::INK_SOFT), hide(m);
    for (int i = 0; i < STEPS; i++) {
      step_[i] = ui::block(c.parent, theme::TRACK);
      hide(step_[i]);
      step_text_[i] = ui::label(step_[i], Font::BODY, theme::INK);
      center(step_text_[i]);
    }
    hero_ = ui::block(c.parent, theme::RAISED);
    hide(hero_);
    for (lv_obj_t **l : {&h_title_, &h_when_, &h_how_, &h_span_, &h_cost_, &h_saved_}) *l = ui::label(hero_, Font::BODY, theme::INK);
    right(h_cost_);
    hero_key_.make(hero_);
    key_.make(c.parent);
  }

  void on_state(JsonObjectConst data) override {
    Unit &u = plugin_->unit(tile_);
    JsonObjectConst e = data["entities"];
    const uint32_t now = tessera::epoch();
    const State before = u.washer.state;
    read_(u, u.washer, e["washer_status"], e["washer_power"], now);
    read_(u, u.dryer, e["dryer_status"], e["dryer_power"], now);
    u.cfg.wash_hours = measured_(e["wash_hours_from"], u.wash_hours_set);
    u.cfg.dry_hours = u.dryer.present ? measured_(e["dry_hours_from"], u.dry_hours_set) : 0;
    u.cfg.wash_kwh = measured_(e["wash_kwh_from"], u.wash_kwh_set);
    u.cfg.dry_kwh = measured_(e["dry_kwh_from"], u.dry_kwh_set);
    JsonObjectConst f = e["wash_hours_from"]["attributes"];
    u.forecaster = f["phase"].is<const char *>();
    u.forecast.phase = ::wasmoment_plan::parse_phase(f["phase"] | "");
    u.forecast.sure = ::wasmoment_plan::parse_sure(f["confidence"] | "");
    u.forecast.eta = f["eta_at"] | 0u;
    u.forecast.low = f["earliest_at"] | 0u;
    u.forecast.high = f["latest_at"] | 0u;

    if (before == State::RUNNING && u.washer.state == State::DONE && u.done_popup) done_ = true;
    if (u.washer.state == State::RUNNING && before != State::RUNNING) {
      plugin_->started(u);
      if (u.done_shown) tessera::close_popup(plugin_), u.done_shown = false;
    }
    plugin_->plan(u, now);
  }

  void on_tick(uint32_t epoch) override {
    Unit &u = plugin_->unit(tile_);
    if (done_) {
      done_ = false, u.done_shown = true;
      const Wasmoment *p = plugin_;
      tessera::show_popup(plugin_, [p]() { return new Notice(p, p->tr("pop_done"), p->tr("pop_done_body")); });
    }
    // The prices move on: plan again every minute.
    if (epoch / 60 != minute_) minute_ = epoch / 60, plugin_->plan(u, epoch);
    draw_(u, epoch);
  }

  void on_theme() override { draw_(plugin_->unit(tile_), tessera::epoch()); }

  void on_tap() override {
    Unit &u = plugin_->unit(tile_);
    if (key_.hit(tessera::tap_point()) || hero_key_.hit(tessera::tap_point())) {
      if (u.remind_start || u.remind_dry)
        plugin_->cancel(u);
      else if (u.best.ok())
        plugin_->remind(u, u.best, tessera::epoch());
      draw_(u, tessera::epoch());
      return;
    }
    if (u.source) tessera::open_card(plugin_->plugin_id(), "moments", "", tile_);
  }

 private:
  static float measured_(JsonObjectConst entity, float fallback) {
    const float v = atof(entity["state"] | "0");
    return v > 0.1f && v < 12.0f ? v : fallback;
  }

  static void read_(const Unit &u, Machine &m, JsonObjectConst status, JsonObjectConst power, uint32_t now) {
    m.present = !status.isNull() || !power.isNull();
    const State before = m.state;
    m.metered = status.isNull() && !power.isNull();
    if (!power.isNull()) {
      const std::string w = power["state"] | "";
      m.has_watt = !w.empty() && (isdigit(static_cast<unsigned char>(w[0])) || w[0] == '-');
      m.watt = m.has_watt ? atof(w.c_str()) : 0;
    }
    if (!status.isNull())
      m.state = parse_state(status["state"] | "");
    else if (m.has_watt && now)
      m.state = m.meter.update(m.watt, u.running_w, now);
    else
      m.state = State::UNKNOWN;
    if (m.state != State::RUNNING)
      m.since = 0;
    else if (before != State::RUNNING)
      m.since = status.isNull() ? now : (status["updated"] | now);
  }

  // Lines from the top; what does not fit the card is left out.
  bool line_(lv_obj_t *label, const std::string &text, Font font, theme::Role role, int x, int w) {
    const int h = ui::line_height(font);
    if (y_ + h > height_) return false;
    say(label, text, font, role);
    place(label, x, y_, w, h);
    return true;
  }

  void draw_(Unit &u, uint32_t now) {
    for (lv_obj_t *l : {name1_, state1_, name2_, state2_, head_, head2_, price_, sub_, saved_}) hide(l);
    for (lv_obj_t *l : bar_) hide(l);
    for (lv_obj_t *l : hour_) hide(l);
    for (lv_obj_t *l : box_) hide(l);
    for (lv_obj_t *l : mark_) hide(l);
    for (lv_obj_t *l : step_) hide(l);
    strip_shown_ = false;
    hide(hero_);
    key_.gone(), hero_key_.gone();
    y_ = 0;
    if (!u.washer.present) {
      line_(head_, plugin_->tr("choose"), Font::BODY, theme::MUTED, 0, width_);
      return;
    }
    if (plugin_->timeline() && !narrow_ && u.source && now)
      timeline_(u, now);
    else
      design_(u, now);
  }

  // A machine as a short word after its icon: two of them side by side, for the narrow tile.
  void short_status_(Unit &u, int i, int x, int w, uint32_t now) {
    const Machine &m = i ? u.dryer : u.washer;
    const int ih = ui::line_height(Font::ICON_SMALL), lh = std::max(ih, ui::line_height(Font::BODY));
    say(mark_[i], ui::icon(i ? 0xF0917 : 0xF072A), Font::ICON_SMALL, theme::INK_SOFT);
    place(mark_[i], x, y_ + (lh - ih) / 2, ih, ih);
    line_(i ? name2_ : name1_, state_text(*plugin_, u, m, false, now, false), Font::BODY,
          m.state == State::RUNNING ? theme::ACCENT : theme::INK, x + ih + ui::px(4), w - ih - ui::px(4));
  }

  static const char *step_key_(int i) {
    static const char *const KEYS[STEPS] = {"phase_heating", "phase_washing", "phase_rinsing", "phase_spinning"};
    return KEYS[i];
  }
  // The phases side by side, the running one in blue; once the wash is done one green bar in their place.
  // False when there is nothing to show or the names do not fit.
  bool wants_strip_(const Unit &u, uint32_t now) const {
    if (u.forecaster && u.washer.state == State::DONE) return true;
    if (!forecasts(u, now)) return false;
    if (u.forecast.phase == 6) return true;
    for (int i = 0; i < STEPS; i++)
      if (ui::text_width(plugin_->tr(step_key_(i)), Font::BODY) + ui::px(6) > (width_ - (STEPS - 1) * ui::px(3)) / STEPS)
        return false;
    return true;
  }
  static int strip_height_() { return ui::line_height(Font::BODY) + ui::px(4); }

  void strip_(const Unit &u, int y) {
    const int h = strip_height_(), th = ui::line_height(Font::BODY), gap = ui::px(3);
    const bool done = u.washer.state == State::DONE || u.forecast.phase == 6;
    // idle, heating, washing, spinning between rinses, rinsing, final spin
    static const int STEP[] = {-1, 0, 1, 2, 2, 3};
    const int count = done ? 1 : STEPS, w = (width_ - (count - 1) * gap) / count;
    for (int i = 0; i < count; i++) {
      const bool on = done || STEP[u.forecast.phase] == i;
      const int x = i * (w + gap), sw = i == count - 1 ? width_ - x : w;
      place(step_[i], x, y, sw, h);
      lv_obj_set_style_bg_color(
          step_[i], lv_color_mix(ui::color(done ? theme::MARK_GREEN : on ? theme::ACCENT : theme::INK), ui::card_color(),
                                 on ? 150 : 22), 0);
      say(step_text_[i], plugin_->tr(!done ? step_key_(i) : u.washer.state == State::DONE ? "done" : "phase_probably_done"),
          Font::BODY, on ? theme::INK : theme::MUTED);
      place(step_text_[i], 0, (h - th) / 2, sw, th);
    }
    strip_shown_ = true;
  }

  // A row of the design: icon and name left, the state in a pill right.
  void machine_row_(Unit &u, int i, int rh, uint32_t now, bool strip = false) {
    const Machine &m = i ? u.dryer : u.washer;
    const int ih = ui::line_height(Font::ICON_SMALL), th = ui::line_height(Font::BODY), pad = ui::px(8);
    const bool ahead = !i && forecasts(u, now);
    const int most = width_ * (ahead ? 7 : 6) / 10;
    const std::string state = strip && ahead && u.forecast.phase != 6 ? ready_text(*plugin_, u)
                                                              : state_text(*plugin_, u, m, !i, now, true, most - 2 * pad);
    const int pw = std::min(most, ui::text_width(state, Font::BODY) + 2 * pad), ph = rh - ui::px(3);
    say(mark_[i], ui::icon(i ? 0xF0917 : 0xF072A), Font::ICON_SMALL, theme::INK_SOFT);
    place(mark_[i], 0, y_ + (rh - ih) / 2, ih, ih);
    lv_obj_t *name = i ? name2_ : name1_;
    say(name, plugin_->tr(i ? "dryer" : "washer"), Font::BODY, theme::INK);
    place(name, ih + pad / 2, y_ + (rh - th) / 2, width_ - ih - pad - pw, th);
    place(box_[i], width_ - pw, y_ + (rh - ph) / 2, pw, ph);
    lv_obj_set_style_bg_color(
        box_[i], lv_color_mix(ui::color(m.state == State::RUNNING ? theme::ACCENT : theme::INK), ui::card_color(),
                              m.state == State::RUNNING ? 110 : 22), 0);
    hide(icon_[i]);
    say(what_[i], state, Font::BODY, theme::INK);
    center(what_[i]);
    place(what_[i], 0, (ph - th) / 2, pw, th);
    if (strip && m.state == State::DONE) hide(box_[i]);  // the green bar under the row says it
    y_ += rh;
  }

  // The first design: the machines with their state, under them the best moment in a box with its reminder.
  void design_(Unit &u, uint32_t now) {
    const int line = ui::line_height(Font::BODY), big = ui::line_height(Font::HEADLINE), gap = ui::px(6);
    const bool waiting = !u.best.ok();
    const char *wait = plugin_->tr(u.prices.p.empty() && u.source && !plugin_->feed(u.source).failed ? "loading" : "no_prices");

    if (narrow_) {
      short_status_(u, 0, 0, u.dryer.present ? width_ / 2 : width_, now);
      if (u.dryer.present) short_status_(u, 1, width_ / 2, width_ - width_ / 2, now);
      y_ += std::max(line, ui::line_height(Font::ICON_SMALL));
      if (!u.source || !now) return;
      if (waiting) {
        line_(sub_, wait, Font::BODY, theme::MUTED, 0, width_);
        return;
      }
      if (line_(head_, tessera::clock_text(u.best.s), Font::HEADLINE, theme::INK, 0, width_)) y_ += big;
      line_(sub_, day_word(*plugin_, u.best, now) + " · " + plugin_->money(u.best.cost), Font::BODY, theme::MUTED, 0, width_);
      return;
    }

    const int rows = u.dryer.present ? 2 : 1, rh = std::max(line, ui::line_height(Font::ICON_SMALL)) + ui::px(3);
    if (height_ < rows * rh) {  // too low for rows: one line
      std::string s = std::string(plugin_->tr("washer")) + " " + state_text(*plugin_, u, u.washer, false, now, false);
      if (u.dryer.present)
        s += " / " + std::string(plugin_->tr("dryer")) + " " + state_text(*plugin_, u, u.dryer, false, now, false);
      line_(name1_, s, Font::BODY, theme::MUTED, 0, width_);
      return;
    }
    const int needed = u.source && now ? gap + 2 * ui::px(8) + big + line + ui::mm(7) : 0;  // the best moment
    const bool strip = wants_strip_(u, now) && height_ >= rows * rh + strip_height_() + needed;
    for (int i = 0; i < rows; i++) {
      machine_row_(u, i, rh, now, strip);
      if (i) continue;
      if (strip) strip_(u, y_), y_ += strip_height_() + ui::px(3);
      if (forecasts(u, now) && u.forecast.phase != 6 && height_ - y_ >= line + (rows - 1) * rh + needed) {
        line_(state1_, margin_text(*plugin_, u), Font::BODY, theme::MUTED, 0, width_);
        y_ += line;
      }
    }
    if (!u.source || !now) return;
    y_ += gap;
    if (waiting) {
      line_(sub_, wait, Font::BODY, theme::MUTED, 0, width_);
      return;
    }
    const Moment &m = u.best;
    const std::string when =
        day_word(*plugin_, m, now) + " " + tessera::clock_text(m.s) + "–" + tessera::clock_text(m.e);
    const int pad = ui::px(8), kh = ui::mm(7), room = height_ - y_;

    if (room < 2 * pad + big + line + kh) {  // no room for the box: the moment and how to set it
      const int cw = ui::text_width(plugin_->money(m.cost), Font::BODY) + pad;
      if (line_(head_, when, Font::BODY, theme::INK, 0, width_ - cw)) {
        line_(price_, plugin_->money(m.cost), Font::BODY, theme::INK, width_ - cw, cw);
        y_ += line;
      }
      line_(sub_, how_line(*plugin_, u, m, now), Font::BODY, theme::MUTED, 0, width_);
      return;
    }

    // What fits, in this order: the title, the wash and dryer times, the saving.
    int left = room - (2 * pad + big + line + kh + gap);
    const bool title = left >= line;
    if (title) left -= line;
    const bool span = left >= big;
    if (span) left -= big;
    const float save = u.now.ok() ? u.now.cost - m.cost : 0;
    const bool saving = left >= line && save >= 0.005f;

    const int iw = width_ - 2 * pad - 2 * ui::px(2);
    for (lv_obj_t *l : {h_title_, h_when_, h_how_, h_span_, h_cost_, h_saved_}) hide(l);
    int y = pad;
    auto row = [&](lv_obj_t *l, const std::string &text, Font font, theme::Role role, int x, int w) {
      say(l, text, font, role);
      place(l, x, y, w, ui::line_height(font));
    };
    if (title) row(h_title_, plugin_->tr("best"), Font::BODY, theme::ACCENT, pad, iw), y += line;
    const int cw = span ? 0 : ui::text_width(plugin_->money(m.cost), Font::BODY) + pad;
    const Font wf = ui::text_width(when, Font::HEADLINE) <= iw - cw ? Font::HEADLINE : Font::BODY_LARGE;
    row(h_when_, when, wf, theme::INK, pad, iw - cw);
    if (!span) row(h_cost_, plugin_->money(m.cost), Font::BODY, theme::INK, pad + iw - cw, cw);
    y += big;
    row(h_how_, how_line(*plugin_, u, m, now), Font::BODY, theme::INK, pad, iw), y += line;
    if (span) {
      std::string text = tessera::fill(plugin_->tr("wash_span"), "t",
                                       tessera::clock_text(m.s) + "–" +
                                           tessera::clock_text(m.s + static_cast<uint32_t>(u.cfg.wash_hours * 3600)));
      if (u.cfg.dry_q()) text += " · " + tessera::fill(plugin_->tr("dryer_at"), "t", tessera::clock_text(m.ds));
      const int pw = ui::text_width(plugin_->money(m.cost), Font::HEADLINE) + ui::px(2);
      say(h_span_, text, Font::BODY, theme::MUTED);
      place(h_span_, pad, y + (big - line) / 2, iw - pw - gap, line);
      row(h_cost_, plugin_->money(m.cost), Font::HEADLINE, theme::INK, pad + iw - pw, pw);
      y += big;
    }
    if (saving) {
      row(h_saved_, tessera::fill(plugin_->tr("cheaper"), "p", plugin_->money(save)), Font::BODY, theme::MARK_GREEN, pad, iw);
      y += line;
    }
    y += gap;
    const bool set = u.remind_start || u.remind_dry;
    hero_key_.show(pad, y, iw, kh, plugin_->tr(set ? "cancel" : "remind"), !set);
    hero_key_.y += y_;  // drawn inside the box, hit on the tile
    hero_key_.x += ui::px(2);
    y += kh + pad;
    place(hero_, 0, y_, width_, y);
    lv_obj_set_style_bg_opa(hero_, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(hero_, ui::px(2), 0);
    lv_obj_set_style_border_color(hero_, ui::color(theme::ACCENT), 0);
  }

  Wasmoment *plugin_;
  // Big start time, the next 24 hours of prices with the wash in green, and the two machines.
  void timeline_(Unit &u, uint32_t now) {
    const int w = width_, line = ui::line_height(Font::BODY), gap = ui::px(6), kh = ui::mm(9);
    const bool full = height_ >= 9 * line;
    int bottom = height_;
    if (full) {
      bottom -= kh;
      const bool set = u.remind_start || u.remind_dry;
      int chips_w = w;
      if (u.best.ok() || set) {
        key_.bell(w - kh, bottom, kh, kh, set);
        chips_w -= kh + gap;
      }
      const int count = u.dryer.present ? 2 : 1, cw = (chips_w - (count - 1) * gap) / count;
      const bool strip = wants_strip_(u, now);
      strip_shown_ = strip;
      for (int i = 0; i < count; i++) chip_(u, i, i * (cw + gap), bottom, cw, kh, now);
      bottom -= gap;
      if (strip) bottom -= strip_height_(), strip_(u, bottom), bottom -= gap;
    } else {
      std::string s = std::string(plugin_->tr("washer")) + " " + state_text(*plugin_, u, u.washer, false, now, false);
      if (u.dryer.present)
        s += " / " + std::string(plugin_->tr("dryer")) + " " + state_text(*plugin_, u, u.dryer, false, now, false);
      if (line_(name1_, s, Font::BODY, theme::MUTED, 0, w)) y_ += line;
    }
    if (!u.best.ok()) {
      line_(sub_, plugin_->tr(u.prices.p.empty() && !plugin_->feed(u.source).failed ? "loading" : "no_prices"),
            Font::BODY, theme::MUTED, 0, w);
      return;
    }
    const float saved = u.now.ok() ? u.now.cost - u.best.cost : 0;
    if (full && line_(head_, plugin_->tr("best"), Font::BODY, theme::MUTED, 0, w / 2)) {
      if (saved >= 0.005f)
        line_(saved_, tessera::fill(plugin_->tr("cheaper"), "p", plugin_->money(saved)), Font::BODY, theme::MARK_GREEN,
              w / 2, w - w / 2);
      y_ += line;
    }
    const Font big = ui::line_height(Font::VALUE) <= height_ / 3 ? Font::VALUE : Font::HEADLINE;
    const int bh = ui::line_height(big), cost_w = w * 2 / 5;
    if (y_ + bh > bottom) return;
    say(head2_, tessera::clock_text(u.best.s), big, theme::INK);
    place(head2_, 0, y_, w - cost_w, bh);
    say(price_, plugin_->money(u.best.cost), Font::HEADLINE, theme::INK);
    place(price_, w - cost_w, y_ + (bh - ui::line_height(Font::HEADLINE)) / 2, cost_w, ui::line_height(Font::HEADLINE));
    y_ += bh;
    if (y_ + line <= bottom) {
      const uint32_t next = u.remind_start ? u.remind_start : u.remind_dry;
      line_(sub_, next ? tessera::fill(plugin_->tr("reminding"), "t", tessera::clock_text(next))
                       : day_word(*plugin_, u.best, now) + " · " + how_line(*plugin_, u, u.best, now),
            Font::BODY, theme::MUTED, 0, w);
      y_ += line;
    }
    bars_(u, now, y_ + gap, bottom - y_ - gap);
  }

  void chip_(Unit &u, int i, int x, int y, int w, int h, uint32_t now) {
    const Machine &m = i ? u.dryer : u.washer;
    const int ih = ui::line_height(Font::ICON_SMALL), th = ui::line_height(Font::BODY), pad = ui::px(8);
    place(box_[i], x, y, w, h);
    lv_obj_remove_flag(icon_[i], LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_text_align(what_[i], LV_TEXT_ALIGN_LEFT, 0);
    lv_obj_set_style_bg_color(box_[i], lv_color_mix(ui::color(theme::INK), ui::card_color(), 26), 0);
    say(icon_[i], ui::icon(i ? 0xF0917 : 0xF072A), Font::ICON_SMALL,
        m.state == State::RUNNING || m.state == State::DONE ? theme::MARK_GREEN : theme::INK_SOFT);
    place(icon_[i], pad, (h - ih) / 2, ih, ih);
    say(what_[i], !i && strip_shown_ && forecasts(u, now) && u.forecast.phase != 6
                      ? ready_text(*plugin_, u)
                      : state_text(*plugin_, u, m, !i, now, false, w - ih - pad * 2),
        Font::BODY, theme::INK);
    place(what_[i], pad + ih + pad / 2, (h - th) / 2, w - ih - pad * 2, th);
  }

  void bars_(Unit &u, uint32_t now, int y, int h) {
    const int line = ui::line_height(Font::BODY);
    const bool labels = h >= 3 * line;
    if (labels) h -= line;
    if (h < ui::px(14)) return;
    const uint32_t washed = u.best.s + static_cast<uint32_t>(u.cfg.wash_hours * 3600);
    uint32_t from = now - now % 3600;
    if (washed > from + 86400) from = washed - washed % 3600 + 3600 - 86400;  // keep the green window on the tile
    float value[BARS], low = 0, high = 0;
    bool any = false;
    for (int i = 0; i < BARS; i++) {
      value[i] = u.prices.avg(from + i * 1800, 2);
      if (std::isnan(value[i])) continue;
      if (!any || value[i] < low) low = value[i];
      if (!any || value[i] > high) high = value[i];
      any = true;
    }
    for (int i = 0; i < BARS; i++) {
      if (std::isnan(value[i])) continue;
      const int x = i * width_ / BARS, bw = (i + 1) * width_ / BARS - x - ui::px(2);
      const int bh = h * (0.2f + 0.8f * (high > low ? (value[i] - low) / (high - low) : 1));
      const uint32_t t = from + i * 1800;
      place(bar_[i], x, y + h - bh, bw > 0 ? bw : 1, bh);
      fill(bar_[i], t + 1800 > u.best.s && t < washed ? theme::MARK_GREEN : theme::TRACK);
    }
    if (labels) hour_row(hour_, 0, y + h, width_, tessera::local_time(from).hour, line);
  }

  static constexpr int BARS = 48, STEPS = 4;
  lv_obj_t *step_[STEPS]{}, *step_text_[STEPS]{};
  bool strip_shown_ = false;
  lv_obj_t *hour_[24]{};
  lv_obj_t *mark_[2]{}, *hero_{}, *h_title_{}, *h_when_{}, *h_how_{}, *h_span_{}, *h_cost_{}, *h_saved_{};
  Key hero_key_;
  int width_ = 0, height_ = 0, tile_ = -1, y_ = 0;
  bool narrow_ = false, done_ = false;
  uint32_t minute_ = 0;
  lv_obj_t *name1_{}, *state1_{}, *name2_{}, *state2_{}, *head_{}, *head2_{}, *price_{}, *sub_{}, *saved_{};
  lv_obj_t *bar_[BARS]{}, *box_[2]{}, *icon_[2]{}, *what_[2]{};
  Key key_;
};

// ---- the card ----------------------------------------------------------------------------------------------------------

static bool reminds(const Unit &u, const Moment &m) {
  return (u.remind_dry && u.remind_dry == m.ds) || (u.remind_start && u.remind_start + 600 == m.s);
}
static bool can_remind(const Unit &u, const Moment &m, uint32_t now) {
  return (!m.night && m.s > now + 600) || (u.cfg.dry_q() && m.ds > now + 60);
}

// Wide screens: the best moment and the other moments on the left, the day's prices on the right. Else one column.
class MomentsCard : public tessera::Card {
 public:
  explicit MomentsCard(Wasmoment *plugin) : plugin_(plugin) {}
  static constexpr int BARS = 96, ROWS = 3, HOURS = 24;

  void open(const tessera::CardContext &c) override {
    width_ = c.width, height_ = c.height, tile_ = c.tile;
    hero_ = ui::block(c.parent, theme::RAISED);
    for (lv_obj_t **l : {&title_, &when_, &how_, &span_, &cost_, &saved_}) *l = ui::label(hero_, Font::BODY, theme::INK);
    right(cost_);
    remind_.make(hero_), started_.make(hero_);
    for (auto &r : rows_) {
      r.box = ui::block(c.parent, theme::RAISED);
      r.what = ui::label(r.box, Font::BODY, theme::INK);
      r.how = ui::label(r.box, Font::BODY, theme::MUTED);
      r.cost = ui::label(r.box, Font::BODY, theme::INK);
      right(r.cost);
      r.key.make(r.box);
    }
    for (lv_obj_t **l : {&head_, &stats_, &now_}) *l = ui::label(c.parent, Font::BODY, theme::INK);
    right(stats_);
    // An LVGL slider keeps its drags: unseen, under the bars, it tells which quarter the finger is on.
    chart_ = lv_slider_create(c.parent);
    lv_obj_remove_style_all(chart_);
    lv_slider_set_range(chart_, 0, BARS);
    lv_obj_add_event_cb(chart_, &MomentsCard::scrubbed_, LV_EVENT_VALUE_CHANGED, this);
    for (auto &b : bars_) b = ui::block(chart_, theme::TRACK);
    for (auto &h : hours_) h = ui::label(c.parent, Font::BODY, theme::MUTED);
    for (int i = 0; i < 3; i++) {
      dot_[i] = ui::block(c.parent, theme::TRACK);
      legend_[i] = ui::label(c.parent, Font::BODY, theme::MUTED);
    }
    for (auto &t : tabs_) t.make(c.parent);
    help_.make(c.parent);
    body_ = ui::text(c.parent, Font::BODY, theme::INK);
    // Open on the day the best moment is on.
    const Unit &u = plugin_->unit(tile_);
    if (u.best.ok()) view_ = tessera::days_from_today(u.best.night ? u.best.ds : u.best.s) > 0 ? 1 : 0;
    draw_();
  }

  void on_tick(uint32_t) override { draw_(); }
  void on_theme() override { draw_(); }

  void on_tap() override {
    Unit &u = plugin_->unit(tile_);
    const tessera::Point p = tessera::tap_point();
    for (int i = 0; i < 2; i++)
      if (tabs_[i].hit(p)) view_ = i, picked_ = -1;
    if (help_.hit(p)) explain_ = !explain_;
    if (remind_.hit(p)) toggle_(u, u.best);
    for (auto &r : rows_)
      if (r.key.hit(p)) toggle_(u, r.moment);
    if (started_.hit(p)) plugin_->started(u);
    draw_();
  }

 private:
  struct Row {
    lv_obj_t *box{}, *what{}, *how{}, *cost{};
    Key key;
    Moment moment;
  };

  static void scrubbed_(lv_event_t *e) {
    auto *self = static_cast<MomentsCard *>(lv_event_get_user_data(e));
    self->picked_ = std::min<int>(BARS - 1, lv_slider_get_value(self->chart_));
    self->draw_();
  }

  void toggle_(Unit &u, const Moment &m) {
    if (reminds(u, m))
      plugin_->cancel(u);
    else
      plugin_->remind(u, m, tessera::epoch());
  }

  std::string cents_(float euro) const {
    char b[16];
    snprintf(b, sizeof(b), "%.1f", euro * 100);
    std::string s = b;
    if (std::string(plugin_->tr("decimal")) == ",") std::replace(s.begin(), s.end(), '.', ',');
    return s;
  }

  static std::string span_text(uint32_t from, float hours) {
    return tessera::clock_text(from) + "–" + tessera::clock_text(from + static_cast<uint32_t>(hours * 3600));
  }

  void draw_() {
    Unit &u = plugin_->unit(tile_);
    const uint32_t now = tessera::epoch();
    if (!now) return;
    const int line = ui::line_height(Font::BODY), big = ui::line_height(Font::HEADLINE), gap = ui::px(6), pad = ui::px(10);
    const bool wide = width_ * 4 >= height_ * 5 && height_ >= 14 * line;
    const bool roomy = height_ >= 12 * line;
    const int kh = roomy ? ui::mm(8) : line * 2;
    const int lw = wide ? width_ * 2 / 5 : width_;
    int y = hero_draw_(u, now, lw, kh, roomy, line, big, gap, pad) + gap;
    rows_draw_(u, now, lw, y, wide, line, gap);
    const int x = wide ? lw + 2 * gap : 0;
    prices_draw_(u, now, x, wide ? 0 : y, width_ - x, wide, kh, line, gap);
  }

  int hero_draw_(Unit &u, uint32_t now, int w, int kh, bool roomy, int line, int big, int gap, int pad) {
    const Moment &m = u.best;
    const int iw = w - 2 * pad;
    int y = pad;
    auto row = [&](lv_obj_t *l, const std::string &text, Font font, theme::Role role, int lh) {
      say(l, text, font, role);
      place(l, pad, y, iw, lh);
      y += lh;
    };
    row(title_, plugin_->tr(m.ok() ? "best" : plugin_->feed(u.source).failed ? "no_prices" : "loading"), Font::BODY,
        theme::MUTED, line);
    if (!m.ok()) {
      hide(when_), hide(how_), hide(span_), hide(cost_), hide(saved_), remind_.gone(), started_.gone();
      place(hero_, 0, 0, w, y + pad);
      return y + pad;
    }
    row(when_, day_word(*plugin_, m, now) + " " + tessera::clock_text(m.s) + " – " + tessera::clock_text(m.e),
        Font::HEADLINE, theme::INK, big);
    row(how_, how_line(*plugin_, u, m, now), Font::BODY, theme::INK, line);
    std::string span = tessera::fill(plugin_->tr("wash_span"), "t", span_text(m.s, u.cfg.wash_hours));
    if (u.cfg.dry_q()) span += " · " + tessera::fill(plugin_->tr("dryer_at"), "t", span_text(m.ds, u.cfg.dry_hours));
    say(span_, span, Font::BODY, theme::MUTED);
    say(cost_, plugin_->money(m.cost), Font::HEADLINE, theme::INK);
    place(span_, pad, y + (big - line) / 2, iw * 3 / 4, line);
    place(cost_, pad + iw * 3 / 4, y, iw - iw * 3 / 4, big);
    y += big;
    const float saved = u.now.ok() ? u.now.cost - m.cost : 0;
    if (roomy && saved >= 0.005f)
      row(saved_, tessera::fill(plugin_->tr("cheaper"), "p", plugin_->money(saved)), Font::BODY, theme::MARK_GREEN, line);
    else
      hide(saved_);
    y += gap;
    const int half = (iw - gap) / 2;
    if (can_remind(u, m, now)) {
      remind_.show(pad, y, half, kh, plugin_->tr(reminds(u, m) ? "cancel" : "remind"), !reminds(u, m));
    } else
      remind_.gone();
    started_.show(pad + half + gap, y, half, kh, plugin_->tr("started"), false);
    y += kh + pad;
    place(hero_, 0, 0, w, y);
    return y;
  }

  void rows_draw_(Unit &u, uint32_t now, int w, int y, bool wide, int line, int gap) {
    const uint32_t day = day_start(now) + view_ * 86400;
    std::vector<Moment> list;
    if (u.nights[view_].ok()) list.push_back(u.nights[view_]);
    for (const Moment &m : u.days)
      if (day_start(m.s) == day) list.push_back(m);
    const int rk = ui::mm(8), rh = std::max(2 * line, rk) + 2 * gap;
    int shown = 0;
    size_t next = 0;
    for (Row &r : rows_) {
      while (next < list.size() && u.best.ok() && list[next].s == u.best.s && list[next].night == u.best.night) next++;
      if (!wide || next >= list.size() || y + rh - gap > height_) {
        hide(r.box), r.key.gone();
        continue;
      }
      const Moment &m = list[next++];
      r.moment = m;
      const int cw = w / 5, tw = w - rk - cw - 4 * gap, ty = (rh - gap - 2 * line) / 2;
      place(r.box, 0, y, w, rh - gap);
      lv_obj_set_style_bg_color(r.box, lv_color_mix(ui::color(theme::INK), ui::card_color(), 16), 0);
      say(r.what, day_word(*plugin_, m, now) + " " + tessera::clock_text(m.s) + " – " + tessera::clock_text(m.e),
          Font::BODY, theme::INK);
      say(r.how, how_line(*plugin_, u, m, now), Font::BODY, theme::MUTED);
      say(r.cost, plugin_->money(m.cost), Font::BODY, theme::INK);
      place(r.what, gap, ty, tw, line);
      place(r.how, gap, ty + line, tw, line);
      place(r.cost, tw + 2 * gap, (rh - gap - line) / 2, cw, line);
      if (can_remind(u, m, now)) {
        r.key.bell(w - rk - gap, (rh - gap - rk) / 2, rk, rk, reminds(u, m));
        r.key.y += y;  // drawn inside the row, hit on the card
      } else
        r.key.gone();
      y += rh;
      shown++;
    }
  }

  void prices_draw_(Unit &u, uint32_t now, int x, int y, int w, bool wide, int kh, int line, int gap) {
    const uint32_t day = day_start(now) + view_ * 86400;
    float sum = 0, low = 1e9f, high = -1e9f, value[BARS];
    int known = 0;
    for (int i = 0; i < BARS; i++) {
      value[i] = u.prices.avg(day + i * Q, 1);
      if (std::isnan(value[i])) continue;
      sum += value[i], known++;
      low = std::min(low, value[i]), high = std::max(high, value[i]);
    }
    const float mean = known ? sum / known : 0;
    const int legend_h = wide ? line + gap : 0, keys_h = wide ? kh + gap : 0;
    const int ch = height_ - y - 2 * (line + gap) - (line + gap) - legend_h - keys_h;
    const bool chart = known && ch >= 2 * line;
    if (!chart) {
      for (lv_obj_t *o : {head_, stats_, now_, chart_, body_}) hide(o);
      for (auto *o : hours_) hide(o);
      for (int i = 0; i < 3; i++) hide(dot_[i]), hide(legend_[i]);
      tabs_[0].gone(), tabs_[1].gone(), help_.gone();
      return;
    }

    say(head_, plugin_->tr(view_ ? "price_tomorrow" : "price_today"), Font::BODY, theme::INK);
    place(head_, x, y, w * 2 / 5, line);
    say(stats_,
        tessera::fill(tessera::fill(tessera::fill(plugin_->tr("stats"), "avg", cents_(mean)).c_str(), "min",
                                    cents_(low)).c_str(),
                      "max", cents_(high)),
        Font::BODY, theme::MUTED);
    place(stats_, x + w * 2 / 5, y, w - w * 2 / 5, line);
    y += line + gap;

    // Under a finger: that quarter's price. Else what a quarter costs now, against the day's mean.
    std::string text;
    theme::Role role = theme::MUTED;
    const float current = u.prices.avg(now / Q * Q, 1);
    if (picked_ >= 0 && !std::isnan(value[picked_])) {
      text = tessera::clock_text(day + picked_ * Q) + " · " + cents_(value[picked_]) + " ct";
      role = theme::INK;
    } else if (!std::isnan(current)) {
      float total = 0;  // now is set against today's mean, whichever day is shown
      int count = 0;
      for (int i = 0; i < BARS; i++) {
        const float v = u.prices.avg(day_start(now) + i * Q, 1);
        if (!std::isnan(v)) total += v, count++;
      }
      const int pct = count && total > 0 ? std::lround((current * count / total - 1) * 100) : 0;
      text = tessera::fill(plugin_->tr("now_is"), "now", cents_(current)) + " · " +
             tessera::format(plugin_->tr(pct >= 0 ? "above" : "below"), std::abs(pct));
      role = pct > 8 ? theme::BAUHAUS_RED : pct < -8 ? theme::MARK_GREEN : theme::MUTED;
    }
    say(now_, text, Font::BODY, role);
    place(now_, x, y, w, line);
    y += line + gap;

    const int step = std::max(1, w / BARS), bw = std::max(1, step - 1), cw = step * BARS;
    const int left = x + (w - cw) / 2;
    if (explain_) {
      hide(chart_);
      for (auto *o : hours_) hide(o);
      ui::set_text(body_, plugin_->tr("help_body"));
      lv_obj_remove_flag(body_, LV_OBJ_FLAG_HIDDEN);
      lv_obj_set_pos(body_, x, y), lv_obj_set_size(body_, w, ch + line);
    } else {
      hide(body_);
      place(chart_, left, y, cw, ch);
      const uint32_t washed = u.best.s + static_cast<uint32_t>(u.cfg.wash_hours * 3600);
      for (int i = 0; i < BARS; i++) {
        const uint32_t t = day + i * Q;
        const bool current_q = now >= t && now < t + Q, marked = current_q || i == picked_;
        if (std::isnan(value[i])) {
          hide(bars_[i]);
          continue;
        }
        const int h = marked ? ch : std::max(1, int(ch * (0.2f + 0.8f * (value[i] - low) / std::max(0.001f, high - low))));
        place(bars_[i], i * step, ch - h, marked ? std::max(1, bw / 2) : bw, h);
        lv_obj_set_style_radius(bars_[i], ui::px(2), 0);
        const theme::Role c = marked                                            ? theme::INK
                              : u.best.ok() && t + Q > u.best.s && t < washed   ? theme::ACCENT
                              : value[i] < mean * 0.92f                         ? theme::MARK_GREEN
                              : value[i] > mean * 1.08f                         ? theme::BAUHAUS_RED
                                                                                : theme::MARK_AMBER;
        lv_obj_set_style_bg_color(bars_[i], ui::color(c), 0);
      }
      hour_row(hours_, left, y + ch, cw, 0, line);
    }
    y += ch + line + gap;

    static const char *const KEYS[] = {"cheap", "expensive", "wash_moment"};
    static const theme::Role ROLES[] = {theme::MARK_GREEN, theme::BAUHAUS_RED, theme::ACCENT};
    for (int i = 0; i < 3; i++) {
      if (!wide) {
        hide(dot_[i]), hide(legend_[i]);
        continue;
      }
      const int lx = x + i * w / 3, d = line / 2;
      place(dot_[i], lx, y + (line - d) / 2, d, d);
      fill(dot_[i], ROLES[i]);
      say(legend_[i], plugin_->tr(KEYS[i]), Font::BODY, theme::MUTED);
      place(legend_[i], lx + d + gap, y, w / 3 - d - gap, line);
    }
    y += legend_h;
    if (!wide) {
      tabs_[0].gone(), tabs_[1].gone(), help_.gone();
      return;
    }
    const int tw = (w - 2 * gap) / 4;
    for (int i = 0; i < 2; i++)
      tabs_[i].show(x + i * (tw + gap), y, tw, kh, plugin_->tr(i ? "tomorrow" : "today"), view_ == i);
    help_.show(x + 2 * (tw + gap), y, w - 2 * (tw + gap), kh, plugin_->tr("help"), explain_);
  }

  Wasmoment *plugin_;
  int width_ = 0, height_ = 0, tile_ = -1, view_ = 0, picked_ = -1;
  bool explain_ = false;
  lv_obj_t *hero_{}, *title_{}, *when_{}, *how_{}, *span_{}, *cost_{}, *saved_{};
  lv_obj_t *head_{}, *stats_{}, *now_{}, *chart_{}, *body_{}, *bars_[BARS]{}, *hours_[HOURS]{}, *dot_[3]{}, *legend_[3]{};
  Key remind_, started_, tabs_[2], help_;
  Row rows_[ROWS];
};

void Wasmoment::setup() {
  add_tile("wash", [this]() { return new WashTile(this); });
  add_card("moments", [this]() { return new MomentsCard(this); }, true);
}

}  // namespace esphome::wasmoment
