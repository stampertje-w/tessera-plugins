#include "wasmoment.h"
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

static std::string hours_left(uint32_t seconds) {
  const int m = (seconds + 59) / 60;
  char b[16];
  if (m < 60)
    snprintf(b, sizeof(b), "%d min", m);
  else
    snprintf(b, sizeof(b), "%d u %02d", m / 60, m % 60);
  return b;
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

std::string Wasmoment::money(float euro) const {
  char b[24];
  snprintf(b, sizeof(b), "€%.2f", euro);
  std::string s = b;
  const std::string dot = this->text("decimal");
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
    ok_.show(0, c.key + 3 * gap + th + bh, c.width, ui::mm(9), plugin_->text("ok"));
  }
  void on_tap() override { tessera::close_popup(plugin_); }

 private:
  const Wasmoment *plugin_;
  std::string title_text_, body_text_;
  lv_obj_t *title_{}, *body_{};
  Key ok_;
};

void Wasmoment::popup_(const char *title, const char *body) {
  const std::string t = this->text(title), b = this->text(body);
  tessera::show_popup(this, [this, t, b]() { return new Notice(this, t, b); });
}

void Wasmoment::on_interval(uint32_t) {
  const uint32_t now = tessera::epoch();
  if (!now || now == second_) return;
  second_ = now;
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

static std::string state_text(const Wasmoment &p, const Unit &u, const Machine &m, bool washer, uint32_t now,
                              bool with_watt) {
  static const char *const KEYS[] = {"unknown", "off", "standby", "running", "done"};
  std::string s = p.text(KEYS[static_cast<int>(m.state)]);
  if (washer && m.state == State::RUNNING && m.since) {
    const uint32_t end = m.since + static_cast<uint32_t>(u.cfg.wash_hours * 3600);
    if (end > now) return s + " · " + tessera::fill(p.text("left"), "h", hours_left(end - now));
  }
  if (with_watt && m.has_watt) {
    char b[24];
    snprintf(b, sizeof(b), " · %.0f W", m.watt);
    s += b;
  }
  return s;
}

static std::string day_word(const Wasmoment &p, const Moment &m, uint32_t now) {
  if (m.night) return p.text("night");
  return p.text(tessera::days_from_today(m.s) == 0 ? "today" : "tomorrow");
}

static std::string how_line(const Wasmoment &p, const Unit &u, const Moment &m, uint32_t now) {
  const ::wasmoment_plan::Delay d = ::wasmoment_plan::delay_for(u.prices, u.cfg, m, now);
  std::string s = d.hours ? tessera::format(p.text("set_delay"), d.hours) : std::string(p.text("start_now"));
  if (u.cfg.dry_q()) s += " · " + tessera::fill(p.text("dryer_at"), "t", tessera::clock_text(d.hours ? d.dry : m.ds));
  return s;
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
    for (int i = 0; i < 2; i++) {
      box_[i] = ui::block(c.parent, theme::TRACK);
      hide(box_[i]);
      icon_[i] = ui::label(box_[i], Font::ICON_SMALL, theme::INK);
      what_[i] = ui::label(box_[i], Font::BODY, theme::INK);
    }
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
      tessera::show_popup(plugin_, [p]() { return new Notice(p, p->text("pop_done"), p->text("pop_done_body")); });
    }
    // The prices move on: plan again every minute.
    if (epoch / 60 != minute_) minute_ = epoch / 60, plugin_->plan(u, epoch);
    draw_(u, epoch);
  }

  void on_theme() override { draw_(plugin_->unit(tile_), tessera::epoch()); }

  void on_tap() override {
    Unit &u = plugin_->unit(tile_);
    if (key_.hit(tessera::tap_point())) {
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
    for (lv_obj_t *l : box_) hide(l);
    key_.gone();
    y_ = 0;
    if (!u.washer.present) {
      line_(head_, plugin_->text("choose"), Font::BODY, theme::MUTED, 0, width_);
      return;
    }
    if (!narrow_ && u.source && now) {
      timeline_(u, now);
      return;
    }
    const bool big = !narrow_ && height_ >= 9 * ui::line_height(Font::BODY);
    const Font body = big ? Font::BODY_LARGE : Font::BODY, strong = big ? Font::HEADLINE : Font::BODY_LARGE;
    const int row = ui::line_height(body);
    const bool one_line = narrow_ || height_ < 3 * row + ui::line_height(strong);
    if (one_line) {
      std::string s = state_text(*plugin_, u, u.washer, false, now, false);
      if (!narrow_) s = std::string(plugin_->text("washer")) + " " + s;
      if (u.dryer.present) s += " / " + (narrow_ ? std::string() : std::string(plugin_->text("dryer")) + " ") + state_text(*plugin_, u, u.dryer, false, now, false);
      if (line_(name1_, s, Font::BODY, theme::MUTED, 0, width_)) y_ += row;
    } else {
      const int half = width_ * 2 / 5;
      line_(name1_, plugin_->text("washer"), body, theme::INK, 0, half);
      if (line_(state1_, state_text(*plugin_, u, u.washer, true, now, true), body, theme::INK_SOFT, half,
                width_ - half))
        y_ += row;
      if (u.dryer.present) {
        line_(name2_, plugin_->text("dryer"), body, theme::INK, 0, half);
        if (line_(state2_, state_text(*plugin_, u, u.dryer, false, now, true), body, theme::INK_SOFT, half,
                  width_ - half))
          y_ += row;
      }
    }
    if (!u.source || !now) return;
    y_ += ui::px(6);
    if (!u.best.ok()) {
      line_(sub_, plugin_->text(u.prices.p.empty() && !plugin_->feed(u.source).failed ? "loading" : "no_prices"), body, theme::MUTED, 0,
            width_);
      return;
    }
    const std::string word = day_word(*plugin_, u.best, now);
    if (line_(head_, tessera::clock_text(u.best.s), Font::HEADLINE, theme::INK, 0, width_))
      y_ += ui::line_height(Font::HEADLINE);
    line_(sub_, word + " · " + plugin_->money(u.best.cost), body, theme::MUTED, 0, width_);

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
      for (int i = 0; i < count; i++) chip_(u, i, i * (cw + gap), bottom, cw, kh, now);
      bottom -= gap;
    } else {
      std::string s = std::string(plugin_->text("washer")) + " " + state_text(*plugin_, u, u.washer, false, now, false);
      if (u.dryer.present)
        s += " / " + std::string(plugin_->text("dryer")) + " " + state_text(*plugin_, u, u.dryer, false, now, false);
      if (line_(name1_, s, Font::BODY, theme::MUTED, 0, w)) y_ += line;
    }
    if (!u.best.ok()) {
      line_(sub_, plugin_->text(u.prices.p.empty() && !plugin_->feed(u.source).failed ? "loading" : "no_prices"),
            Font::BODY, theme::MUTED, 0, w);
      return;
    }
    const float saved = u.now.ok() ? u.now.cost - u.best.cost : 0;
    if (full && line_(head_, plugin_->text("best"), Font::BODY, theme::MUTED, 0, w / 2)) {
      if (saved >= 0.005f)
        line_(saved_, tessera::fill(plugin_->text("cheaper"), "p", plugin_->money(saved)), Font::BODY, theme::MARK_GREEN,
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
      line_(sub_, next ? tessera::fill(plugin_->text("reminding"), "t", tessera::clock_text(next))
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
    lv_obj_set_style_bg_color(box_[i], lv_color_mix(ui::color(theme::INK), ui::card_color(), 26), 0);
    say(icon_[i], ui::icon(i ? 0xF0917 : 0xF072A), Font::ICON_SMALL,
        m.state == State::RUNNING || m.state == State::DONE ? theme::MARK_GREEN : theme::INK_SOFT);
    place(icon_[i], pad, (h - ih) / 2, ih, ih);
    say(what_[i], state_text(*plugin_, u, m, !i, now, false), Font::BODY, theme::INK);
    place(what_[i], pad + ih + pad / 2, (h - th) / 2, w - ih - pad * 2, th);
  }

  void bars_(Unit &u, uint32_t now, int y, int h) {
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
  }

  static constexpr int BARS = 48;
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

class MomentsCard : public tessera::Card {
 public:
  explicit MomentsCard(Wasmoment *plugin) : plugin_(plugin) {}
  static constexpr int BARS = 96, ROWS = 4;

  void open(const tessera::CardContext &c) override {
    width_ = c.width, height_ = c.height, tile_ = c.tile;
    top_ = ui::label(c.parent, Font::BODY, theme::MUTED);
    for (auto &b : bars_) b = ui::block(c.parent, theme::TRACK);
    for (auto &h : hours_) h = ui::label(c.parent, Font::BODY, theme::MUTED);
    for (auto &t : tabs_) t.make(c.parent);
    for (auto &r : rows_) {
      r.box = ui::block(c.parent, theme::RAISED);
      r.what = ui::label(r.box, Font::BODY, theme::INK);
      r.how = ui::label(r.box, Font::BODY, theme::MUTED);
      r.cost = ui::label(r.box, Font::BODY, theme::INK);
      right(r.cost);
      r.key.make(r.box);
    }
    started_.make(c.parent);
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
      if (tabs_[i].hit(p)) view_ = i;
    for (auto &r : rows_)
      if (r.key.hit(p)) {
        if (reminds(u, r.moment))
          plugin_->cancel(u);
        else
          plugin_->remind(u, r.moment, tessera::epoch());
      }
    if (started_.hit(p)) plugin_->started(u);
    draw_();
  }

 private:
  struct Row {
    lv_obj_t *box{}, *what{}, *how{}, *cost{};
    Key key;
    Moment moment;
  };

  static std::string cents(const Wasmoment &p, float euro) {
    char b[16];
    snprintf(b, sizeof(b), "%.1f", euro * 100);
    std::string s = b;
    if (std::string(p.text("decimal")) == ",") std::replace(s.begin(), s.end(), '.', ',');
    return s;
  }

  void draw_() {
    Unit &u = plugin_->unit(tile_);
    const uint32_t now = tessera::epoch();
    if (!now) return;
    const uint32_t day = day_start(now) + view_ * 86400;
    const int line = ui::line_height(Font::BODY), gap = ui::px(6);
    const bool small = height_ < 14 * line;
    const int kh = small ? line * 2 : ui::mm(8), rk = small ? line * 2 : ui::mm(8);

    std::vector<Moment> list;
    if (u.nights[view_].ok()) list.push_back(u.nights[view_]);
    for (const Moment &m : u.days)
      if (day_start(m.s) == day) list.push_back(m);
    Moment pick;  // the cheapest moment of the day shown
    for (const Moment &m : list)
      if (!pick.ok() || m.cost < pick.cost) pick = m;
    const uint32_t washed = pick.s + static_cast<uint32_t>(u.cfg.wash_hours * 3600);

    float sum = 0, low = 1e9f, high = -1e9f, value[BARS];
    int known = 0;
    for (int i = 0; i < BARS; i++) {
      value[i] = u.prices.avg(day + i * Q, 1);
      if (std::isnan(value[i])) continue;
      sum += value[i], known++;
      low = std::min(low, value[i]), high = std::max(high, value[i]);
    }
    const float mean = known ? sum / known : 0, current = u.prices.avg(now / Q * Q, 1);
    std::string head = plugin_->text(plugin_->feed(u.source).failed ? "no_prices" : "loading");
    if (known && !std::isnan(current))
      head = tessera::fill(tessera::fill(plugin_->text("now_avg"), "now", cents(*plugin_, current)).c_str(), "avg",
                           cents(*plugin_, mean));
    say(top_, head, Font::BODY, theme::MUTED);
    int y = 0;
    place(top_, 0, y, width_, line);
    y += line + gap;

    const int bh = height_ / (small ? 6 : 4), step = std::max(1, width_ / BARS), bw = std::max(1, step - 1);
    const int left = (width_ - step * BARS) / 2;
    for (int i = 0; i < BARS; i++) {
      if (std::isnan(value[i])) {
        hide(bars_[i]);
        continue;
      }
      // From a fifth of the room for the cheapest quarter to all of it for the dearest.
      const int h = std::max(1, int(bh * (0.2f + 0.8f * (value[i] - low) / std::max(0.001f, high - low))));
      place(bars_[i], left + i * step, y + bh - h, bw, h);
      lv_obj_set_style_radius(bars_[i], 0, 0);
      const uint32_t t = day + i * Q;
      const lv_color_t c = pick.ok() && t + Q > pick.s && t < washed ? ui::color(theme::MARK_GREEN)
                                                                     : ui::color(theme::TRACK);
      lv_obj_set_style_bg_color(bars_[i], t + Q <= now ? lv_color_mix(c, ui::card_color(), 110) : c, 0);
    }
    y += bh;
    static const char *const HOURS[] = {"00", "06", "12", "18"};
    for (int i = 0; i < 4; i++) {
      if (small) {
        hide(hours_[i]);
        continue;
      }
      say(hours_[i], HOURS[i], Font::BODY, theme::MUTED);
      place(hours_[i], left + i * 24 * step, y, 24 * step, line);
    }
    y += small ? gap : line + gap;
    for (int i = 0; i < 2; i++)
      tabs_[i].show(i * (width_ / 2 + gap / 2), y, width_ / 2 - gap / 2, kh, plugin_->text(i ? "tomorrow" : "today"),
                    view_ == i);
    y += kh + gap;

    if (small)
      std::stable_sort(list.begin(), list.end(), [](const Moment &a, const Moment &b) { return a.cost < b.cost; });
    const int rh = std::max(2 * line, rk) + 2 * gap, bottom = small ? height_ + gap : height_ - kh;
    for (int i = 0; i < ROWS; i++) {
      Row &r = rows_[i];
      if (i >= (int) list.size() || y + rh > bottom) {
        hide(r.box), hide(r.what), hide(r.how), hide(r.cost), r.key.gone();
        continue;
      }
      const Moment &m = list[i];
      r.moment = m;
      const bool best = u.best.ok() && m.s == u.best.s && m.night == u.best.night;
      const int cw = width_ / 5, tw = width_ - rk - cw - 4 * gap, ty = (rh - gap - 2 * line) / 2;
      place(r.box, 0, y, width_, rh - gap);
      lv_obj_set_style_bg_color(
          r.box, lv_color_mix(ui::color(best ? theme::MARK_GREEN : theme::INK), ui::card_color(), best ? 60 : 16), 0);
      say(r.what,
          day_word(*plugin_, m, now) + " " + tessera::clock_text(m.s) + " - " +
              tessera::clock_text(m.e),
          Font::BODY, theme::INK);
      say(r.how, how_line(*plugin_, u, m, now), Font::BODY, theme::MUTED);
      say(r.cost, plugin_->money(m.cost), Font::BODY, theme::INK);
      place(r.what, gap, ty, tw, line);
      place(r.how, gap, ty + line, tw, line);
      place(r.cost, tw + 2 * gap, (rh - gap - line) / 2, cw, line);
      const uint32_t dry = u.cfg.dry_q() ? m.ds : 0;
      if ((!m.night && m.s > now + 600) || dry > now + 60) {
        r.key.bell(width_ - rk - gap, (rh - gap - rk) / 2, rk, rk, reminds(u, m));
        r.key.y += y;  // drawn inside the row, hit on the card
      } else
        r.key.gone();
      y += rh;
    }
    if (small)
      started_.gone();
    else
      started_.show(0, height_ - kh, width_, kh, plugin_->text("started"), false);
  }

  Wasmoment *plugin_;
  int width_ = 0, height_ = 0, tile_ = -1, view_ = 0;
  lv_obj_t *top_{}, *bars_[BARS]{}, *hours_[4]{};
  Key tabs_[2], started_;
  Row rows_[ROWS];
};

void Wasmoment::setup() {
  add_tile("wash", [this]() { return new WashTile(this); });
  add_card("moments", [this]() { return new MomentsCard(this); }, true);
}

}  // namespace esphome::wasmoment
