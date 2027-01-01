// The dashboard card's arithmetic, without screen code, so it can be tested on a computer (test/test_plan.cpp).
#pragma once
#include <cctype>
#include <string>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace wasmoment_plan {

constexpr uint32_t Q = 900;  // a quarter of an hour, in seconds

struct Prices {
  uint32_t start = 0;    // moment of the first quarter
  std::vector<float> p;  // euro per kWh, one per quarter; NAN where unknown

  // Puts a list of `step`-second prices (900 or 3600) that begins at `from` into the quarters.
  void put(uint32_t from, uint32_t step, const std::vector<float> &list) {
    if (list.empty() || step < Q) return;
    if (p.empty()) start = from;
    if (from < start) {
      p.insert(p.begin(), (start - from) / Q, NAN);
      start = from;
    }
    const size_t first = (from - start) / Q, each = step / Q;
    if (p.size() < first + list.size() * each) p.resize(first + list.size() * each, NAN);
    for (size_t i = 0; i < list.size(); i++)
      for (size_t k = 0; k < each; k++) p[first + i * each + k] = list[i];
  }

  // Average of `n` quarters from `s`; NAN when one of them is unknown.
  float avg(uint32_t s, int n) const {
    if (n <= 0 || s < start) return NAN;
    const size_t i = (s - start) / Q;
    if (i + n > p.size()) return NAN;
    float sum = 0;
    for (int k = 0; k < n; k++) sum += p[i + k];
    return sum / n;
  }
};

struct Config {
  float wash_hours = 1.5f, wash_kwh = 1.0f, dry_hours = 1.5f, dry_kwh = 1.5f, max_wait = 3.0f;
  int wash_q() const { return std::max(1L, std::lround(wash_hours * 4)); }
  int dry_q() const { return std::max(0L, std::lround(dry_hours * 4)); }  // 0: no dryer
  uint32_t wait_s() const { return std::max(0L, std::lround(max_wait * 4)) * Q; }
};

struct Moment {
  uint32_t s = 0, mid = 0, ds = 0, e = 0;  // wash start, wash end, dryer start, dryer end
  float cost = 0;
  bool night = false;
  bool ok() const { return s != 0; }
};

inline uint32_t quarter_up(uint32_t t) { return (t + Q - 1) / Q * Q; }

// The wash from `s`, with the cheapest dryer block that starts between `dlo` and `dhi` (0: no bound).
inline Moment cost_at(const Prices &pr, const Config &c, uint32_t s, uint32_t dlo = 0, uint32_t dhi = 0) {
  const int nw = c.wash_q(), nd = c.dry_q();
  const float wash = pr.avg(s, nw);
  if (std::isnan(wash)) return {};
  const uint32_t mid = s + nw * Q;
  if (nd == 0) return {s, mid, mid, mid, c.wash_kwh * wash, false};
  const uint32_t lo = std::max(mid, dlo);
  uint32_t hi = mid + c.wait_s();
  if (dhi && dhi < hi) hi = dhi;
  uint32_t best = 0;
  float low = 0;
  for (uint32_t d = lo; d <= hi; d += Q) {
    const float b = pr.avg(d, nd);
    if (!std::isnan(b) && (!best || b < low - 1e-9f)) best = d, low = b;
  }
  if (!best) return {};
  return {s, mid, best, best + nd * Q, c.wash_kwh * wash + c.dry_kwh * low, false};
}

// The cheapest `count` moments of a day that do not overlap, in order of time. `lo`/`hi`: the day's washing hours.
inline std::vector<Moment> day_moments(const Prices &pr, const Config &c, uint32_t lo, uint32_t hi, uint32_t now,
                                       int count = 3) {
  const int n = c.wash_q() + c.dry_q(), nd = c.dry_q();
  std::vector<Moment> all, picked;
  for (uint32_t s = std::max(lo, quarter_up(now)); s + n * Q <= hi; s += Q) {
    const Moment m = cost_at(pr, c, s, 0, hi - nd * Q);
    if (m.ok()) all.push_back(m);
  }
  std::stable_sort(all.begin(), all.end(), [](const Moment &a, const Moment &b) { return a.cost < b.cost; });
  for (const Moment &x : all) {
    if ((int) picked.size() >= count) break;
    bool free = true;
    for (const Moment &p : picked) free = free && (x.e <= p.s || x.s >= p.e);
    if (free) picked.push_back(x);
  }
  std::sort(picked.begin(), picked.end(), [](const Moment &a, const Moment &b) { return a.s < b.s; });
  return picked;
}

// The cheapest night wash whose dryer starts between `r0` and `r1` (the morning).
inline Moment night_moment(const Prices &pr, const Config &c, uint32_t r0, uint32_t r1, uint32_t now) {
  const uint32_t len = c.wash_q() * Q;
  Moment best;
  for (uint32_t t = r0 - c.wait_s(); t <= r1; t += Q) {
    if (t - len < quarter_up(now)) continue;
    const Moment m = cost_at(pr, c, t - len, r0, r1);
    if (m.ok() && (!best.ok() || m.cost < best.cost)) best = m;
  }
  if (best.ok()) best.night = true;
  return best;
}

struct Delay {
  int hours = 0;  // "ready in n hours" on the machine; 0: start it now
  uint32_t start = 0, end = 0, dry = 0, dry_end = 0;
};

// The machine's "ready in n hours" that comes closest to a moment.
inline Delay delay_for(const Prices &pr, const Config &c, const Moment &o, uint32_t now) {
  const uint32_t len = c.wash_q() * Q;
  const double base = (double(o.mid) - now) / 3600.0;
  Delay best;
  float low = 0;
  for (int k : {(int) std::floor(base), (int) std::ceil(base)}) {
    if (k < 1) continue;
    const uint32_t end = now + k * 3600, start = end - len;
    const Moment m = cost_at(pr, c, (start + Q / 2) / Q * Q);
    const float cost = m.ok() ? m.cost : INFINITY;
    const uint32_t dry = std::max(o.ds, end);
    if (c.dry_q() && dry - end > c.wait_s() + 60) continue;
    if (!best.hours || cost < low) best = {k, start, end, dry, dry + c.dry_q() * Q}, low = cost;
  }
  return best;
}

// What a forecasting sensor says of the running wash (ha/washer_forecast.yaml), in any of the spellings.
struct Forecast {
  int phase = 0;  // 0 none, then heating, washing, spinning, rinsing, final spin, probably done
  int sure = 0;   // 0 rough, 1 fairly sure, 2 reliable
  uint32_t eta = 0, low = 0, high = 0;
  // Only of this wash (ends after it began) and not long past: anything else is left over from before.
  bool live(uint32_t now, uint32_t since) const {
    return phase && since && eta >= since && now < (high > eta ? high : eta) + 300;
  }
};
inline int word_in(std::string s, const char *const *en, const char *const *nl, int n, int none) {
  for (char &c : s) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
  for (int i = 0; i < n; i++)
    if (s == en[i] || s == nl[i]) return i;
  return none;
}
inline int parse_phase(const std::string &s) {
  static const char *const EN[] = {"idle", "heating", "washing", "spinning", "rinsing", "final_spin", "probably_done"};
  static const char *const NL[] = {"niet actief", "opwarmen", "wassen", "centrifugeren", "spoelen", "eindcentrifuge",
                                   "waarschijnlijk klaar"};
  return word_in(s, EN, NL, 7, 0);
}
inline int parse_sure(const std::string &s) {
  static const char *const EN[] = {"rough", "fair", "reliable"};
  static const char *const NL[] = {"ruwe schatting", "redelijk zeker", "betrouwbaar"};
  return word_in(s, EN, NL, 3, 0);
}

enum class State : uint8_t { UNKNOWN, OFF, STANDBY, RUNNING, DONE };

// A machine that only has a power meter: off, running, done after five quiet minutes.
struct Meter {
  State state = State::UNKNOWN;
  uint32_t quiet_since = 0;
  State update(float watt, float running_w, uint32_t now) {
    if (watt > running_w) {
      quiet_since = 0;
      return state = State::RUNNING;
    }
    if (state == State::RUNNING) {
      if (!quiet_since) quiet_since = now;
      if (now - quiet_since < 300) return state;
      return state = State::DONE;
    }
    if (watt < 1) return state = State::OFF;
    return state == State::DONE ? state : (state = State::STANDBY);
  }
};

}  // namespace wasmoment_plan
