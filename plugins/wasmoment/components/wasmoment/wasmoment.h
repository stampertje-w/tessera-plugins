#pragma once
#include <map>
#include <string>
#include <vector>

#include "esphome/core/component.h"
#include "esphome/components/select/select.h"
#include "esphome/components/smart_display/plugin_api.h"
#include "plan.h"

namespace esphome::wasmoment {

using ::wasmoment_plan::Config;
using ::wasmoment_plan::Forecast;
using ::wasmoment_plan::Meter;
using ::wasmoment_plan::Moment;
using ::wasmoment_plan::Prices;
using ::wasmoment_plan::State;

struct Machine {
  bool present = false;
  State state = State::UNKNOWN;
  float watt = 0;
  bool has_watt = false;
  bool metered = false;  // no status entity: the screen reads the state from the power
  uint32_t since = 0;  // when it began to run
  Meter meter;
};

// What one tile knows. The plugin keeps it, so reminders run while the tile is off the glass.
struct Unit {
  Config cfg;
  float wash_hours_set = 1.5f, dry_hours_set = 1.5f, wash_kwh_set = 1.0f, dry_kwh_set = 1.5f;
  int day_from = 7, day_to = 23;
  bool night = true, done_popup = true;
  int source = 0;  // 0 none, 1 Tibber, 2 Nord Pool
  std::string entry, timer_start, timer_dry;
  float markup = 0, vat = 0, running_w = 15;
  Machine washer, dryer;
  Forecast forecast;
  bool forecaster = false;  // the chosen sensor tells phases

  Prices prices;  // the feed's, with this tile's markup and VAT

  std::vector<Moment> days;  // today's and tomorrow's, in order of time
  Moment nights[2], best, now;

  uint32_t remind_start = 0, remind_dry = 0;
  bool done_shown = false;
};

// The price list of one source, shared by every tile that uses it.
struct Feed {
  Prices raw, incoming;  // euro per kWh, bare
  std::string entry;     // Nord Pool's config entry
  uint32_t asked = 0, asked_at = 0, retry_at = 0, fetched_q = 0;
  int asked_day = 0;
  bool used = false, failed = false;
};

class Wasmoment : public Component, public tessera::Plugin {
 public:
  void setup() override;
  float get_setup_priority() const override { return setup_priority::DATA; }
  void on_interval(uint32_t now_ms) override;
  void on_message(JsonObjectConst message) override;

  void set_language(select::Select *s) { language_ = s; }
  void set_look(select::Select *s) { look_ = s; }
  // A text in the language of the Language setting; "Screen" follows the screen's own.
  const char *tr(const char *key) const;
  bool timeline() const { return index_(look_) == 1; }

  Unit &unit(int tile) { return units_[tile]; }
  Feed &feed(int source) { return feeds_[source == 2 ? 1 : 0]; }
  void price(Unit &u);
  void plan(Unit &u, uint32_t now);
  void remind(Unit &u, const Moment &m, uint32_t now);
  void cancel(Unit &u);
  void started(Unit &u);
  std::string money(float euro) const;

 private:
  static size_t index_(const select::Select *s) {
    if (s == nullptr) return 0;
    const auto i = s->active_index();
    return i.has_value() ? *i : 0;
  }
  select::Select *language_{}, *look_{};
  void fetch_(int source, uint32_t now, int day);
  void popup_(const char *title, const char *body);
  std::map<int, Unit> units_;
  Feed feeds_[2];
  uint32_t second_ = 0;
};

}  // namespace esphome::wasmoment
