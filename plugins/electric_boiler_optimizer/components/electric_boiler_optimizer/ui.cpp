// What is on the glass: the tile, the card with its two pages (now, costs) and the settings row.
#include "boiler.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace esphome::electric_boiler_optimizer {

using tessera::Font;
namespace ui = tessera::ui;

static void place(lv_obj_t *o, int x, int y, int w, int h) {
  lv_obj_set_hidden(o, false);
  lv_obj_set_pos(o, x, y);
  lv_obj_set_size(o, std::max(w, 1), std::max(h, 1));
}
static void hide(lv_obj_t *o) { lv_obj_set_hidden(o, true); }
static void fill(lv_obj_t *o, theme::Role role) { lv_obj_set_style_bg_color(o, ui::color(role), 0); }
static void say(lv_obj_t *label, const std::string &text, Font font, theme::Role role,
                lv_text_align_t align = LV_TEXT_ALIGN_LEFT) {
  ui::set_font(label, font);
  ui::set_color(label, role);
  ui::set_text(label, text);
  lv_obj_set_style_text_align(label, align, 0);
}
static int line_of(Font f = Font::BODY) { return ui::line_height(f); }

// A key: a block with words in the middle, which lights by itself under a finger.
struct Key {
  lv_obj_t *box{}, *words{};
  int x = 0, y = 0, w = 0, h = 0;
  bool shown = false;
  void make(lv_obj_t *parent) {
    box = ui::block(parent, theme::ACCENT);
    words = ui::label(box, Font::BODY, theme::ON_ACCENT);
    ui::takes_taps(box);
    hide(box);
  }
  void show(int x_, int y_, int w_, int h_, const std::string &text, bool main) {
    x = x_, y = y_, w = w_, h = h_, shown = true;
    place(box, x, y, w, h);
    fill(box, main ? theme::ACCENT : theme::TRACK);
    say(words, text, Font::BODY, main ? theme::ON_ACCENT : theme::INK, LV_TEXT_ALIGN_CENTER);
    place(words, 0, (h - line_of()) / 2, w, line_of());
  }
  void gone() {
    shown = false;
    hide(box);
  }
  bool hit(const tessera::Point &p) const { return shown && p.x >= x && p.x < x + w && p.y >= y && p.y < y + h; }
};

static std::string duration(uint32_t seconds) {
  const int m = (seconds + 30) / 60;
  char b[24];
  if (m < 60)
    snprintf(b, sizeof(b), "%d min", m);
  else
    snprintf(b, sizeof(b), "%d u %02d", m / 60, m % 60);
  return b;
}
static std::string span_of(uint32_t s, uint32_t e) { return tessera::clock_text(s) + "–" + tessera::clock_text(e); }
static std::string say_with(const Optimizer &p, const char *key, const char *mark, const std::string &value) {
  return tessera::fill(p.tr(key), mark, value);
}

static const char *status_of(const Optimizer &p) {
  if (!p.known()) return "no_plug";
  if (p.state(BOOST) == "on") return "boost";
  if (p.state(VACATION) == "on" && !p.on()) return "away";
  if (p.heating()) return "heating";
  return p.on() ? "full" : "off";
}
// The line Home Assistant wrote, under its label; empty while there is none.
static std::string told(const Optimizer &p, Text t, const char *key) {
  const std::string v = p.state(t);
  return v.empty() ? v : say_with(p, key, "t", v);
}
// "Tank 60% · 20 min of shower", as far as Home Assistant has them.
static std::string level_text(const Optimizer &p) {
  const std::string level = p.state(LEVEL), shower = p.state(SHOWER);
  std::string out = level.empty() ? level : say_with(p, "level", "p", level);
  if (!shower.empty()) out += (out.empty() ? "" : " · ") + say_with(p, "shower", "m", shower);
  return out;
}

// ---- the cost table's sums ---------------------------------------------------------------------------------------------

struct Sum {
  uint32_t from = 0, to = 0;
  float kwh = 0, smart = 0, without = 0, fixed = 0;
  float priced_smart = 0, priced_kwh = 0;            // days with a cost and a use, for the average price
  float against_smart = 0, against_fixed = 0;        // days with both, for what the contract saved
  float control_smart = 0, control_without = 0;      // days with both, for what the control saved
  bool any_smart = false, any_without = false, any_fixed = false, any_against = false;
  void add(const Cost &c) {
    if (!from || c.midnight < from) from = c.midnight;
    to = std::max(to, c.midnight);
    if (c.has[ENERGY]) kwh += c.value[ENERGY];
    if (c.has[SMART]) smart += c.value[SMART], any_smart = true;
    if (c.has[UNSTEERED]) without += c.value[UNSTEERED], any_without = true;
    if (c.has[FIXED]) fixed += c.value[FIXED], any_fixed = true;
    if (c.has[SMART] && c.has[ENERGY]) priced_smart += c.value[SMART], priced_kwh += c.value[ENERGY];
    if (c.has[SMART] && c.has[FIXED]) against_smart += c.value[SMART], against_fixed += c.value[FIXED], any_against = true;
    if (c.has[SMART] && c.has[UNSTEERED]) control_smart += c.value[SMART], control_without += c.value[UNSTEERED];
  }
};

static Sum total_of(const Optimizer &p, int days) {
  Sum s;
  for (int i = 0; i < std::min(days, p.days_loaded()); i++) s.add(p.day(i));
  return s;
}

// ---- the tile ----------------------------------------------------------------------------------------------------------

class BoilerTile : public tessera::Tile {
 public:
  explicit BoilerTile(Optimizer *plugin) : p_(plugin) {}

  void create(const tessera::TileContext &c) override {
    width_ = c.width, height_ = c.height, narrow_ = c.columns < 2, tile_ = c.tile;
    for (lv_obj_t **l : {&status_, &next_, &level_, &today_, &week_})
      *l = ui::label(c.parent, Font::BODY, theme::INK), hide(*l);
  }
  void on_state(JsonObjectConst) override {}
  void on_tick(uint32_t now) override {
    p_->want_days(7);
    draw_(now);
  }
  void on_theme() override { draw_(tessera::epoch()); }
  void on_tap() override { tessera::open_card(p_->plugin_id(), "boiler", "", tile_); }

 private:
  void draw_(uint32_t now) {
    for (lv_obj_t *l : {status_, next_, level_, today_, week_}) hide(l);
    if (!now) return;
    int y = 0;
    const auto row = [&](lv_obj_t *l, const std::string &text, Font font, theme::Role role) {
      const int h = line_of(font);
      if (text.empty() || y + h > height_) return;
      say(l, text, font, role);
      place(l, 0, y, width_, h);
      y += h;
    };
    const Font big = line_of(Font::VALUE) * 4 <= height_ ? Font::VALUE : Font::HEADLINE;
    row(status_, p_->tr(status_of(*p_)), big, theme::INK);
    if (narrow_) {
      row(next_, p_->state(NEXT_RUN), Font::BODY, theme::MUTED);
      if (!p_->state(LEVEL).empty()) row(level_, p_->state(LEVEL) + "%", Font::BODY, theme::MUTED);
      return;
    }
    row(next_, told(*p_, NEXT_RUN, "next_run"), Font::BODY, theme::MUTED);
    row(level_, level_text(*p_), Font::BODY, theme::MUTED);
    if (!p_->days_loaded()) {
      row(today_, p_->tr(p_->history_failed() ? "history_failed" : "history_loading"), Font::BODY, theme::MUTED);
      return;
    }
    const Cost &c = p_->day(0);
    if (c.has[SMART]) row(today_, say_with(*p_, "today_cost", "p", p_->money(c.value[SMART])), Font::BODY, theme::INK);
    const Sum week = total_of(*p_, 7);
    if (week.any_against) {
      const float diff = week.against_smart - week.against_fixed;
      row(week_, say_with(*p_, diff <= 0 ? "week_cheaper" : "week_dearer", "p", p_->money(std::fabs(diff))), Font::BODY,
          diff <= 0 ? theme::MARK_GREEN : theme::BAUHAUS_RED);
    }
  }

  Optimizer *p_;
  int width_ = 0, height_ = 0, tile_ = -1;
  bool narrow_ = false;
  lv_obj_t *status_{}, *next_{}, *level_{}, *today_{}, *week_{};
};

// ---- the card ----------------------------------------------------------------------------------------------------------

class BoilerCard : public tessera::Card {
 public:
  explicit BoilerCard(Optimizer *plugin) : p_(plugin) {}
  static constexpr int RUNS = 24, ROWS = 14, COLS = 5, LINES = 6;

  void open(const tessera::CardContext &c) override {
    width_ = c.width, height_ = c.height, parent_ = c.parent;
    for (auto &k : tabs_) k.make(parent_);
    help_.make(parent_);
    for (auto &l : lines_) l = label_();
    track_ = block_();  // first, so it lies under the bars
    fill_ = block_(), strip_ = block_();
    for (auto &b : runs_) b = block_();
    for (auto &k : ranges_) k.make(parent_);
    older_.make(parent_), newer_.make(parent_);
    for (auto &row : cells_)
      for (auto &l : row) l = label_();
    for (auto &l : sums_) l = label_();
    for (auto &b : boxes_) b = block_();
    body_ = ui::text(parent_, Font::BODY, theme::INK);
    hide(body_);
    p_->want_days(7);
    p_->want_runs();
    draw_();
  }

  void on_tick(uint32_t) override {
    if (page_ == 0) p_->want_runs();
    draw_();
  }
  void on_theme() override { draw_(); }
  void on_tap() override {
    const tessera::Point at = tessera::tap_point();
    for (int i = 0; i < 2; i++)
      if (tabs_[i].hit(at)) page_ = i, explain_ = false, picked_ = -1;
    if (help_.hit(at)) explain_ = !explain_;
    for (int i = 0; i < 3; i++)
      if (ranges_[i].hit(at)) {
        range_ = i == 0 ? 7 : i == 1 ? 30 : 90;
        first_ = 0, picked_ = -1;
        p_->want_days(range_);
      }
    if (older_.hit(at)) first_ += rows_fit_, picked_ = -1;
    if (newer_.hit(at)) first_ = std::max(0, first_ - rows_fit_), picked_ = -1;
    if (page_ == 1 && !explain_ && rows_h_ && at.y >= rows_y_ && at.y < rows_y_ + rows_shown_ * rows_h_) {
      const int row = first_ + (at.y - rows_y_) / rows_h_;
      picked_ = picked_ == row ? -1 : row;
    }
    draw_();
  }

 private:
  lv_obj_t *label_() {
    lv_obj_t *l = ui::label(parent_, Font::BODY, theme::INK);
    hide(l);
    return l;
  }
  lv_obj_t *block_() {
    lv_obj_t *b = ui::block(parent_, theme::TRACK);
    hide(b);
    return b;
  }
  void line_(int i, const std::string &text, int x, int y, int w, Font font = Font::BODY, theme::Role role = theme::INK,
             lv_text_align_t align = LV_TEXT_ALIGN_LEFT) {
    say(lines_[i], text, font, role, align);
    place(lines_[i], x, y, w, line_of(font));
  }

  void clear_() {
    for (lv_obj_t *l : lines_) hide(l);
    for (lv_obj_t *l : runs_) hide(l);
    for (auto &row : cells_)
      for (lv_obj_t *l : row) hide(l);
    for (lv_obj_t *l : sums_) hide(l);
    for (lv_obj_t *l : boxes_) hide(l);
    hide(track_), hide(fill_), hide(strip_), hide(body_);
    older_.gone(), newer_.gone();
    for (auto &k : ranges_) k.gone();
  }

  void draw_() {
    const uint32_t now = tessera::epoch();
    clear_();
    rows_h_ = 0;
    if (!now) return;
    const int gap = ui::px(6), kh = height_ >= 14 * line_of() ? ui::mm(8) : line_of() * 3 / 2;
    static const char *const TABS[] = {"tab_now", "tab_costs"};
    const int hw = kh + gap, tw = (width_ - hw - 2 * gap) / 2;
    for (int i = 0; i < 2; i++) tabs_[i].show(i * (tw + gap), 0, tw, kh, p_->tr(TABS[i]), page_ == i);
    help_.show(width_ - hw, 0, hw, kh, "?", explain_);
    const int y = kh + gap;
    if (explain_) {
      static const char *const HELP[] = {"help_now", "help_costs"};
      ui::set_text(body_, p_->tr(HELP[page_]));
      place(body_, 0, y, width_, height_ - y);
    } else if (page_ == 0)
      now_(now, y, gap);
    else
      costs_(y, kh, gap);
  }

  // ---- now: what Home Assistant says about the boiler, and when it heated in the last 24 hours
  void now_(uint32_t now, int y, int gap) {
    const int line = line_of(), big = line_of(Font::HEADLINE);
    line_(0, p_->tr(status_of(*p_)), 0, y, width_ * 2 / 3, Font::HEADLINE, theme::INK);
    if (!std::isnan(p_->watt())) {
      char w[16];
      snprintf(w, sizeof(w), "%.0f W", p_->watt());
      line_(1, w, width_ * 2 / 3, y + (big - line) / 2, width_ - width_ * 2 / 3, Font::BODY, theme::MUTED,
            LV_TEXT_ALIGN_RIGHT);
    }
    y += big;
    if (!p_->known()) {
      line_(2, p_->tr("no_data"), 0, y, width_, Font::BODY, theme::MUTED);
      return;
    }

    // The 24 hours sit at the bottom; the rest stacks from the top and stops above them.
    int bottom = height_;
    const int sh = ui::px(14);
    if (p_->runs_known() && bottom - y >= 3 * line + sh) {
      const uint32_t from = p_->runs_from();
      bottom -= sh;
      place(strip_, 0, bottom, width_, sh);
      int count = 0, heated = 0;
      for (int i = 0; i < SLOTS;) {
        if (!p_->heated(i)) {
          i++;
          continue;
        }
        int j = i;
        while (j < SLOTS && p_->heated(j)) j++;
        heated += j - i;
        if (count < RUNS) {
          const int x = i * width_ / SLOTS;
          place(runs_[count], x, bottom, j * width_ / SLOTS - x, sh);
          fill(runs_[count++], theme::MARK_GREEN);
        }
        i = j;
      }
      bottom -= line;
      line_(5, say_with(*p_, "heated_24h", "t", duration(heated * 300)) + " (" + span_of(from, from + SLOTS * 300) + ")", 0,
            bottom, width_, Font::BODY, theme::MUTED);
      bottom -= gap;
    }

    const auto row = [&](int i, const std::string &text, theme::Role role) {
      if (text.empty() || y + line > bottom) return;
      line_(i, text, 0, y, width_, Font::BODY, role);
      y += line;
    };
    row(2, told(*p_, NEXT_RUN, "next_run"), theme::INK);
    row(3, told(*p_, LAST_RUN, "last_run"), theme::MUTED);

    const std::string level = level_text(*p_);
    if (!level.empty() && y + gap + line + ui::px(10) <= bottom) {
      y += gap;
      row(4, level, theme::INK);
      const std::string v = p_->state(LEVEL);
      if (!v.empty()) {
        const float share = std::min(1.0f, std::max(0.0f, strtof(v.c_str(), nullptr) / 100.0f));
        place(track_, 0, y, width_, ui::px(10));
        fill(track_, theme::TRACK);
        if (share > 0) place(fill_, 0, y, int(width_ * share), ui::px(10)), fill(fill_, theme::ACCENT);
        y += ui::px(10);
      }
    }

    // Home Assistant's legionella sentence can be long: it wraps over what is left.
    const std::string legionella = told(*p_, LEGIONELLA, "legionella");
    if (!legionella.empty() && y + gap + line <= bottom) {
      y += gap;
      ui::set_text(body_, legionella);
      place(body_, 0, y, width_, std::min(bottom - y, 3 * line));
    }
  }

  // ---- costs: days or weeks, newest first, with what the same use would have cost unsteered and on a fixed contract
  std::vector<Sum> rows_of_(int days) {
    std::vector<Sum> out;
    for (int i = 0; i < std::min(days, p_->days_loaded()); i++) {
      const uint32_t midnight = p_->day(i).midnight;
      // Weeks start on Monday; up to two weeks show as days.
      const bool same = days > 14 && !out.empty() && tessera::local_time(midnight + 43200).weekday != 1;
      if (!same) out.emplace_back();
      out.back().add(p_->day(i));
    }
    return out;
  }

  void cell_(int row, int col, const std::string &text, int y, theme::Role role) {
    if (col >= cols_) return;
    say(cells_[row][col], text, Font::BODY, role, col ? LV_TEXT_ALIGN_RIGHT : LV_TEXT_ALIGN_LEFT);
    place(cells_[row][col], col_x_[col], y, col_w_[col], line_of());
  }

  void sum_row_(int row, const std::string &name, const Sum &s, int y, theme::Role base) {
    const float diff = s.against_smart - s.against_fixed;
    const bool four = cols_ == COLS;
    cell_(row, 0, name, y, base);
    cell_(row, 1, s.any_smart ? p_->money(s.smart) : "–", y, base);
    cell_(row, 2, s.any_without ? p_->money(s.without) : "–", y, theme::MUTED);
    if (four) cell_(row, 3, s.any_fixed ? p_->money(s.fixed) : "–", y, theme::MUTED);
    cell_(row, four ? 4 : 3, s.any_against ? p_->money(diff, true) : "–", y,
          !s.any_against || std::fabs(diff) < 0.005f ? base : diff < 0 ? theme::MARK_GREEN : theme::BAUHAUS_RED);
  }

  void costs_(int y, int kh, int gap) {
    const int line = line_of();
    static const int RANGES[] = {7, 30, 90};
    const int rw = (width_ - 4 * gap) / 5;
    for (int i = 0; i < 3; i++)
      ranges_[i].show(i * (rw + gap), y, rw, kh, tessera::fill(p_->tr("range_days"), "n", std::to_string(RANGES[i])),
                      range_ == RANGES[i]);
    const int arrows_y = y;
    y += kh + gap;
    if (p_->days_loaded() < range_) {
      line_(0, p_->tr(p_->history_failed() ? "history_failed" : "history_loading"), 0, y, width_, Font::BODY,
            theme::MUTED);
      if (!p_->days_loaded()) return;
      y += line;
    }

    cols_ = width_ >= 5 * ui::mm(13) ? COLS : COLS - 1;
    const int first_w = width_ * (cols_ == COLS ? 28 : 31) / 100, other = (width_ - first_w) / (cols_ - 1);
    for (int i = 0; i < cols_; i++) col_x_[i] = i ? first_w + (i - 1) * other : 0, col_w_[i] = i ? other : first_w;

    const Sum total = total_of(*p_, range_);
    const std::vector<Sum> rows = rows_of_(range_);
    if (first_ >= static_cast<int>(rows.size())) first_ = 0;

    // The summary under the table: the average price, against the fixed contract, what the control saved.
    const int box_h = 2 * line + gap;
    const bool boxes = height_ - y >= 9 * line + box_h && total.any_smart;
    const int bottom = boxes ? height_ - box_h - gap : height_;

    static const char *const HEAD[] = {"col_day", "col_smart", "col_without", "col_fixed", "col_diff"};
    for (int i = 0; i < cols_; i++) {
      const int k = i == 0 ? 0 : cols_ == COLS || i < 3 ? i : 4;
      cell_(ROWS, i, p_->tr(i == 0 && range_ > 14 ? "col_week" : HEAD[k]), y, theme::MUTED);
    }
    y += line + gap;

    const int row_h = line + gap;
    const int fit = std::max(1, std::min<int>(ROWS - 1, (bottom - y - 2 * row_h) / row_h));  // two for total and detail
    rows_fit_ = fit, rows_y_ = y - gap / 2, rows_h_ = row_h;
    rows_shown_ = std::min<int>(fit, rows.size() - first_);
    for (int i = 0; i < rows_shown_; i++) {
      const Sum &s = rows[first_ + i];
      std::string name = range_ > 14 ? short_date_(s.from) + "–" + short_date_(s.to)
                         : tessera::days_from_today(s.from) == 0 ? std::string(p_->tr("today"))
                                                                 : tessera::date_text(s.from);
      if (picked_ == first_ + i) {
        place(track_, 0, y - gap / 2, width_, row_h);
        fill(track_, theme::TRACK);
        lv_obj_move_background(track_);
      }
      sum_row_(i, name, s, y, theme::INK);
      y += row_h;
    }
    sum_row_(rows_shown_, p_->tr("total"), total, y, theme::INK);
    y += row_h;

    // Older and newer rows, beside the range keys.
    if (static_cast<int>(rows.size()) > fit) {
      if (first_ > 0) newer_.show(3 * (rw + gap), arrows_y, rw, kh, "<", false);
      if (first_ + fit < static_cast<int>(rows.size())) older_.show(4 * (rw + gap), arrows_y, rw, kh, ">", false);
    }

    if (picked_ >= 0 && picked_ < static_cast<int>(rows.size()) && y + line <= bottom) {
      const Sum &s = rows[picked_];
      std::string text = p_->decimals(s.kwh, 1) + " kWh";
      if (s.priced_kwh > 0) text += " · " + p_->decimals(s.priced_smart / s.priced_kwh * 100, 1) + " ct/kWh";
      if (s.any_against && s.any_without) {
        text += " · " + tessera::fill(p_->tr("by_contract"), "p", p_->money(s.control_without - s.against_fixed, true));
        text += " · " + tessera::fill(p_->tr("by_control"), "p", p_->money(s.control_smart - s.control_without, true));
      }
      line_(1, text, 0, y, width_, Font::BODY, theme::MUTED);
    } else if (y + line <= bottom) {
      line_(1, contract_text_(), 0, y, width_, Font::BODY, theme::MUTED);
    }

    if (!boxes) return;
    const int bw = (width_ - 2 * gap) / 3, by = height_ - box_h;
    const float fixed = total.against_smart - total.against_fixed, control = total.control_smart - total.control_without;
    const std::string value[] = {
        total.priced_kwh > 0 ? p_->decimals(total.priced_smart / total.priced_kwh * 100, 1) + " ct" : "–",
        total.any_against ? p_->money(fixed, true) : "–", total.any_without ? p_->money(control, true) : "–"};
    const theme::Role role[] = {theme::INK, fixed <= 0 ? theme::MARK_GREEN : theme::BAUHAUS_RED,
                                control <= 0 ? theme::MARK_GREEN : theme::BAUHAUS_RED};
    static const char *const NAMES[] = {"sum_avg", "sum_fixed", "sum_control"};
    for (int i = 0; i < 3; i++) {
      const int x = i * (bw + gap);
      place(boxes_[i], x, by, bw, box_h);
      lv_obj_set_style_bg_color(boxes_[i], lv_color_mix(ui::color(theme::INK), ui::card_color(), 16), 0);
      lv_obj_move_background(boxes_[i]);
      say(sums_[2 * i], p_->tr(NAMES[i]), Font::BODY, theme::MUTED);
      place(sums_[2 * i], x + gap, by + gap / 2, bw - 2 * gap, line);
      say(sums_[2 * i + 1], value[i], Font::BODY, role[i]);
      place(sums_[2 * i + 1], x + gap, by + gap / 2 + line, bw - 2 * gap, line);
    }
  }

  static std::string short_date_(uint32_t midnight) {
    const tessera::LocalTime n = tessera::local_time(midnight + 43200);
    char b[12];
    snprintf(b, sizeof(b), "%d/%d", n.day, n.month);
    return b;
  }

  // The fixed contract as set in Home Assistant, for under the table.
  std::string contract_text_() {
    const auto price = [&](Text t) {
      const std::string v = p_->state(t);
      return v.empty() ? std::string("–") : p_->decimals(strtof(v.c_str(), nullptr) * 100, 1) + " ct";
    };
    const auto time = [&](Text t) { return p_->state(t).substr(0, 5); };
    std::string out = p_->tr("contract");
    out = tessera::fill(out.c_str(), "d", price(DAY_PRICE));
    out = tessera::fill(out.c_str(), "df", time(DAY_FROM));
    out = tessera::fill(out.c_str(), "n", price(NIGHT_PRICE));
    return tessera::fill(out.c_str(), "nf", time(NIGHT_FROM));
  }

  Optimizer *p_;
  lv_obj_t *parent_{};
  int width_ = 0, height_ = 0, page_ = 0, range_ = 7, first_ = 0, picked_ = -1;
  int cols_ = COLS, col_x_[COLS]{}, col_w_[COLS]{};
  int rows_y_ = 0, rows_h_ = 0, rows_shown_ = 0, rows_fit_ = 1;
  bool explain_ = false;
  lv_obj_t *lines_[LINES]{}, *runs_[RUNS]{}, *track_{}, *fill_{}, *strip_{}, *body_{};
  lv_obj_t *cells_[ROWS + 1][COLS]{}, *sums_[6]{}, *boxes_[3]{};
  Key tabs_[2], help_, ranges_[3], older_, newer_;
};

// ---- what the plugin adds ----------------------------------------------------------------------------------------------

void Optimizer::register_parts_() {
  add_tile("boiler", [this]() { return new BoilerTile(this); });
  add_card("boiler", [this]() { return new BoilerCard(this); }, true);
}

bool Optimizer::settings(tessera::SettingsPage &page) {
  page.title = "Boiler";
  page.choice(tr("set_language"), {tr("screen_language"), "English", "Nederlands", "Deutsch"},
              [this]() { return static_cast<int>(language_->active_index().value_or(0)); },
              [this](int i) { language_->make_call().set_index(i).perform(); });
  return true;
}

}  // namespace esphome::electric_boiler_optimizer
