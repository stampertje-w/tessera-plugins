#pragma once
#include <string>
#include <vector>
#include "esphome/core/component.h"
#include "esphome/components/select/select.h"
#include "esphome/components/sensor/sensor.h"
#include "esphome/components/smart_display/plugin_api.h"
#include "esphome/components/text_sensor/text_sensor.h"

// The screen only shows: Home Assistant plans, switches and counts. Nothing here calls an action.
namespace esphome::electric_boiler_optimizer {

// The entities read as text, in the order of TEXT_IDS in __init__.py.
enum Text { SWITCH, BOOST, VACATION, NEXT_RUN, LAST_RUN, LEGIONELLA, LEVEL, SHOWER, DAY_PRICE, NIGHT_PRICE, DAY_FROM,
            NIGHT_FROM, TEXT_COUNT };
// The counters whose history is read, in the order of set_statistics().
enum Series { SMART, UNSTEERED, FIXED, ENERGY, SERIES };

static constexpr int MAX_DAYS = 90;
static constexpr int SLOTS = 288;       // the last 24 hours in 5 minutes
static constexpr float HEATING_W = 100;  // the same threshold as binary_sensor.boiler_verwarmt in ha/

struct Cost {  // one day
  uint32_t midnight = 0;
  float value[SERIES]{};
  bool has[SERIES]{};
};

class Optimizer : public Component, public tessera::Plugin {
 public:
  float get_setup_priority() const override { return setup_priority::DATA; }
  void setup() override { this->register_parts_(); }
  void on_interval(uint32_t now_ms) override;
  void on_message(JsonObjectConst message) override;
  bool settings(tessera::SettingsPage &page) override;

  void set_text_entity(int which, text_sensor::TextSensor *s) { texts_[which] = s; }
  void set_power(sensor::Sensor *s) { power_ = s; }
  void set_statistics(const std::string &smart, const std::string &unsteered, const std::string &fixed,
                      const std::string &energy) {
    ids_[SMART] = smart, ids_[UNSTEERED] = unsteered, ids_[FIXED] = fixed, ids_[ENERGY] = energy;
  }
  void set_language(select::Select *s) { language_ = s; }

  // ---- what the screen shows
  const char *tr(const char *key) const;
  std::string money(float euro, bool sign = false) const;
  std::string decimals(float value, int places) const;
  // An entity's state; empty while Home Assistant has none for it.
  std::string state(Text t) const;

  bool known() const { return !state(SWITCH).empty(); }
  bool on() const { return state(SWITCH) == "on"; }
  float watt() const { return power_->has_state() ? power_->state : NAN; }
  bool heating() const { return watt() > HEATING_W; }

  // ---- the cost table: days[0] is today
  void want_days(int n);
  int days_loaded() const { return static_cast<int>(days_.size()); }
  bool history_failed() const { return history_failed_; }
  const Cost &day(int ago) const { return days_[ago]; }

  // ---- the last 24 hours
  void want_runs();
  bool runs_known() const { return runs_from_ != 0; }
  uint32_t runs_from() const { return runs_from_; }
  bool heated(int slot) const { return slots_[slot]; }

 protected:
  struct Job {
    uint8_t series;  // of the cost table, or RUNS
    uint32_t from, to;
  };
  static constexpr uint8_t RUNS = SERIES;

  void register_parts_();
  void queue_history_(int days, uint32_t now);
  void send_(const Job &job);
  void done_(const Job &job, JsonObjectConst result);
  void failed_(const Job &job, uint32_t wait = 60);

  text_sensor::TextSensor *texts_[TEXT_COUNT]{};
  sensor::Sensor *power_{};
  select::Select *language_{};
  std::string ids_[SERIES];

  std::vector<Job> jobs_;
  Job asked_job_{};
  uint32_t asked_ = 0, asked_at_ = 0, ticked_at_ = 0, ticks_ = 0;

  std::vector<Cost> days_, loading_;
  int want_n_ = 0;
  uint32_t history_at_ = 0, history_retry_ = 0, history_day_ = 0;
  bool history_failed_ = false;

  bool slots_[SLOTS]{}, slots_in_[SLOTS]{};
  uint32_t runs_from_ = 0, runs_next_ = 0, runs_at_ = 0;
};

uint32_t day_start(uint32_t t);

}  // namespace esphome::electric_boiler_optimizer
