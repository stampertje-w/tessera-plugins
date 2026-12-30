// Reads what Home Assistant keeps about the boiler and fetches its history. It switches nothing.
#include "boiler.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include "esphome/core/log.h"
#include "texts.h"

namespace esphome::electric_boiler_optimizer {

static const char *const TAG = "boiler_optimizer";
static constexpr uint32_t CHUNK = 45 * 86400;  // an answer fits one message
static constexpr uint32_t RUN_CHUNK = 4 * 3600;

// shortcut: on the two days the clocks change, hours after the change are one off.
uint32_t day_start(uint32_t t) {
  const tessera::LocalTime n = tessera::local_time(t);
  return t - (n.hour * 3600 + n.minute * 60 + n.second);
}
// The midnight `ago` days before the one of `now`, right across a change of the clocks.
static uint32_t day_before(uint32_t now, int ago) { return day_start(day_start(now) - ago * 86400 + 12 * 3600); }

static std::string utc(uint32_t t) {
  const time_t when = t;
  struct tm parts;
  gmtime_r(&when, &parts);
  char b[24];
  strftime(b, sizeof(b), "%Y-%m-%dT%H:%M:%SZ", &parts);
  return b;
}

const char *Optimizer::tr(const char *key) const {
  const auto index = language_->active_index();
  if (index.has_value() && *index)
    for (const auto &row : TEXTS)
      if (!strcmp(row[0], key)) return row[*index];
  return this->text(key);
}

std::string Optimizer::decimals(float value, int places) const {
  char b[24];
  snprintf(b, sizeof(b), "%.*f", places, value);
  std::string s = b;
  if (std::string(this->tr("decimal")) == ",") std::replace(s.begin(), s.end(), '.', ',');
  return s;
}

std::string Optimizer::money(float euro, bool sign) const {
  const std::string prefix = sign ? (euro < -0.004f ? "-" : "+") : (euro < -0.004f ? "-" : "");
  return prefix + "€" + this->decimals(std::fabs(euro), 2);
}

std::string Optimizer::state(Text t) const {
  const text_sensor::TextSensor *s = texts_[t];
  if (!s->has_state() || s->state == "unknown" || s->state == "unavailable") return "";
  return s->state;
}

// ---- history -----------------------------------------------------------------------------------------------------------

void Optimizer::want_days(int n) { want_n_ = std::max(want_n_, std::min(n, MAX_DAYS)); }

void Optimizer::want_runs() {
  const uint32_t now = tessera::epoch();
  if (!now || runs_next_ || now - runs_at_ < 300) return;
  runs_next_ = now - now % 300 - SLOTS * 300;
  memset(slots_in_, 0, sizeof(slots_in_));
  for (uint32_t from = runs_next_; from < runs_next_ + SLOTS * 300; from += RUN_CHUNK)
    jobs_.push_back({RUNS, from, from + RUN_CHUNK});
  runs_at_ = now;
}

void Optimizer::queue_history_(int days, uint32_t now) {
  // The first load and a new day take every day asked for; after that only today and yesterday move.
  const bool all = history_day_ != day_start(now) || days > this->days_loaded();
  const int n = all ? days : std::min(2, days);
  loading_.assign(n, Cost{});
  for (int i = 0; i < n; i++) loading_[i].midnight = day_before(now, i);
  for (uint32_t from = loading_[n - 1].midnight; from < now;) {
    const uint32_t to = day_start(from + CHUNK + 12 * 3600);
    for (uint8_t series = 0; series < SERIES; series++) jobs_.push_back({series, from, to});
    from = to;
  }
  history_day_ = day_start(now);
  history_at_ = now;
  history_failed_ = false;
}

// ---- questions to the app ----------------------------------------------------------------------------------------------

void Optimizer::send_(const Job &job) {
  JsonDocument request;
  request["ask"] = "recorder/statistics_during_period";
  request["data"]["start_time"] = utc(job.from);
  request["data"]["end_time"] = utc(job.to);
  request["data"]["period"] = job.series == RUNS ? "5minute" : "day";
  request["data"]["statistic_ids"].add(ids_[job.series == RUNS ? ENERGY : job.series]);
  request["data"]["types"].add("change");
  if (job.series == RUNS || job.series == ENERGY) request["data"]["units"]["energy"] = "kWh";
  asked_job_ = job;
  asked_ = tessera::send(this, request.as<JsonObjectConst>());
  asked_at_ = ticks_;
  if (!asked_) this->failed_(job, 2);  // the app is not listening yet, right after a start: soon again
}

void Optimizer::failed_(const Job &job, uint32_t wait) {
  asked_ = 0;
  const bool runs = job.series == RUNS;
  if (runs) {
    runs_next_ = 0, runs_at_ = tessera::epoch() - 240;
  } else {
    history_failed_ = wait > 2;  // not sent yet is not a failure to show
    history_retry_ = ticks_ + wait;
    history_day_ = 0;
    loading_.clear();
  }
  jobs_.erase(std::remove_if(jobs_.begin(), jobs_.end(), [&](const Job &j) { return (j.series == RUNS) == runs; }),
              jobs_.end());
}

void Optimizer::done_(const Job &job, JsonObjectConst result) {
  JsonArrayConst start = result["start"], change = result["change"];
  for (size_t i = 0; i < start.size() && i < change.size(); i++) {
    if (change[i].isNull()) continue;
    // Home Assistant says milliseconds; preview.yaml's moving moments are in seconds.
    const double raw = start[i].as<double>();
    const uint32_t t = static_cast<uint32_t>(raw > 1e11 ? raw / 1000.0 : raw);
    const float v = change[i].as<float>();
    if (job.series == RUNS) {
      const uint32_t slot = t >= runs_next_ ? (t - runs_next_) / 300 : SLOTS;
      // Heating: at least half of what the element would use in these 5 minutes.
      if (slot < SLOTS && v > HEATING_W * 300 / 3.6e6f / 2) slots_in_[slot] = true;
      continue;
    }
    for (Cost &day : loading_)
      if (day.midnight == day_start(t + 12 * 3600)) day.value[job.series] = v, day.has[job.series] = true;
  }

  const bool runs = job.series == RUNS;
  if (std::any_of(jobs_.begin(), jobs_.end(), [&](const Job &j) { return (j.series == RUNS) == runs; })) return;
  if (runs) {
    memcpy(slots_, slots_in_, sizeof(slots_));
    runs_from_ = runs_next_;
    runs_next_ = 0;
    return;
  }
  // A whole load: the newest days replace the same ones, older ones loaded before stay.
  if (loading_.size() >= days_.size() || days_.empty() || days_[0].midnight != loading_[0].midnight)
    days_ = loading_;
  else
    std::copy(loading_.begin(), loading_.end(), days_.begin());
  loading_.clear();
}

void Optimizer::on_message(JsonObjectConst message) {
  const uint32_t re = message["re"] | 0u;
  if (!asked_ || re != asked_) return;
  asked_ = 0;
  if (message["ok"] | false) {
    this->done_(asked_job_, message["result"]);
  } else {
    ESP_LOGW(TAG, "question %d refused: %s", asked_job_.series, message["error"] | "?");
    this->failed_(asked_job_);
  }
  tessera::refresh();
}

// One question at a time; the next as soon as the last is answered. The rest once a second of the chip.
void Optimizer::on_interval(uint32_t now_ms) {
  const uint32_t now = tessera::epoch();
  if (!now) return;
  if (now_ms - ticked_at_ >= 1000) {
    ticked_at_ = now_ms;
    ticks_++;
    if (asked_ && ticks_ - asked_at_ > 15) this->failed_(asked_job_);
    const bool loading = std::any_of(jobs_.begin(), jobs_.end(), [](const Job &j) { return j.series != RUNS; });
    if (want_n_ && !loading && !(asked_ && asked_job_.series != RUNS) && ticks_ >= history_retry_ &&
        (history_day_ != day_start(now) || want_n_ > this->days_loaded() || now - history_at_ > 600))
      this->queue_history_(want_n_, now);
  }
  if (asked_ || jobs_.empty()) return;
  const Job job = jobs_.front();
  jobs_.erase(jobs_.begin());
  this->send_(job);
}

}  // namespace esphome::electric_boiler_optimizer
