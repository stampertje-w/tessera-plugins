// c++ -std=c++17 -o /tmp/t test/test_plan.cpp && /tmp/t            asserts
// /tmp/t dump                                                        the results as lines
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <cstring>
#include "../components/wasmoment/plan.h"

using namespace wasmoment_plan;

int main(int argc, char **argv) {
  const uint32_t day = 1800000000 / 86400 * 86400;
  std::vector<float> list;
  for (int i = 0; i < 192; i++) list.push_back(0.22f + 0.05f * std::sin(i / 11.0f) + 0.001f * (i % 7));
  Prices pr;
  pr.put(day, Q, list);
  Config c;
  c.wash_hours = 1.5f, c.wash_kwh = 1.0f, c.dry_hours = 2.0f, c.dry_kwh = 1.5f;
  const uint32_t now = day + 16 * 3600 + 420, h = 3600, next = day + 86400;

  const auto today = day_moments(pr, c, day + 7 * h, day + 23 * h, now);
  const auto tomorrow = day_moments(pr, c, next + 7 * h, next + 23 * h, now);
  const Moment night = night_moment(pr, c, next + 7 * h, next + 8 * h, now);

  if (argc > 1 && !std::strcmp(argv[1], "dump")) {
    auto say = [&](const char *k, const Moment &m) {
      const Delay d = delay_for(pr, c, m, now);
      printf("%s %u %u %u %.5f %d %u\n", k, m.s - day, m.ds - day, m.e - day, m.cost, d.hours, d.hours ? d.dry - day : 0);
    };
    for (auto &m : today) say("day", m);
    for (auto &m : tomorrow) say("day", m);
    say("night", night);
    return 0;
  }

  assert(tomorrow.size() == 3);
  for (size_t i = 1; i < tomorrow.size(); i++) assert(tomorrow[i].s >= tomorrow[i - 1].e);
  assert(night.ok() && night.night && night.ds >= next + 7 * h && night.ds <= next + 8 * h);
  assert(night.s >= now && night.ds - night.mid <= c.wait_s());

  // Unknown prices give no moment; hourly prices fill four quarters.
  assert(!cost_at(pr, c, day + 2 * 86400).ok());
  Prices hourly;
  hourly.put(day, h, {0.1f, 0.2f});
  assert(hourly.p.size() == 8 && hourly.avg(day, 4) == 0.1f && std::isnan(hourly.avg(day, 9)));
  // A second day fetched later lands behind the first.
  hourly.put(day + 2 * h, h, {0.3f});
  assert(hourly.p.size() == 12 && hourly.avg(day + 2 * h, 4) == 0.3f);

  // Without a dryer only the wash counts.
  Config solo = c;
  solo.dry_hours = 0;
  const Moment w = cost_at(pr, solo, day);
  assert(w.ok() && w.ds == w.mid && w.e == w.mid);

  Meter m;
  assert(m.update(0, 15, 100) == State::OFF);
  assert(m.update(500, 15, 200) == State::RUNNING);
  assert(m.update(3, 15, 300) == State::RUNNING);
  assert(m.update(3, 15, 599) == State::RUNNING);
  assert(m.update(3, 15, 600) == State::DONE);
  assert(m.update(3, 15, 700) == State::DONE);
  assert(m.update(0, 15, 800) == State::OFF);
  {  // the forecast: both spellings, and only of this wash
    using namespace wasmoment_plan;
    assert(parse_phase("final_spin") == 5 && parse_phase("Eindcentrifuge") == 5 && parse_phase("Niet actief") == 0);
    assert(parse_phase("unknown") == 0 && parse_phase("") == 0);
    assert(parse_sure("Betrouwbaar") == 2 && parse_sure("fair") == 1 && parse_sure("") == 0);
    Forecast f;
    f.phase = 2, f.eta = 5000, f.high = 5600;
    assert(f.live(4000, 1000));
    assert(!f.live(4000, 6000));  // ends before this wash began: the previous one's
    assert(!f.live(5900, 1000));  // long past: the sensor stopped
    assert(!f.live(4000, 0));
    f.phase = 0;
    assert(!f.live(4000, 1000));
  }
  puts("ok");
}
