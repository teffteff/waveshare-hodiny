// Podklady grafů v dlaždicích 7" displeje (HistoryChart).
#include <cassert>
#include <cmath>

#include "HistoryChart.h"

namespace {
bool near(float a, float b) { return std::fabs(a - b) < 0.001f; }
}

int main() {
  assert(historyChartKind("sensor.obyvak_dest_srazky_dnes", "mm") == HistoryChartKind::Rain);
  assert(historyChartKind("sensor.dest_intenzita", "mm/h") == HistoryChartKind::Line);
  assert(historyChartKind("sensor.dnesni_minimalni_teplota", "°C") == HistoryChartKind::None);
  assert(historyChartKind("sensor.dnesni_maximalni_teplota_pergola", "°C") == HistoryChartKind::None);
  assert(historyChartKind("sensor.obyvak_teplota", "°C") == HistoryChartKind::Line);
  assert(historyChartKind(nullptr, nullptr) == HistoryChartKind::Line);
  assert(near(historyChartMinimumSpan("°C"), 2.0f));
  assert(near(historyChartMinimumSpan("ppm"), 0.0f));

  // Půlhodinové vzorky 10:00 až 13:00. Do 11:00 naprší 0,3, ve 12:00 vypadne
  // čidlo, mezi 12:00 a 12:30 se součet vynuluje a naprší 0,2.
  const int64_t ten = 1791626400;
  const float samples[] = {1.0f, 1.1f, 1.3f, 1.3f, NAN, 0.2f, 0.2f};
  HistoryRainHour hours[HISTORY_RAIN_MAX_HOURS];
  assert(historyRainHours(samples, 7, ten + 3 * 3600, 1800, hours) == 3);
  assert(hours[0].start == ten && near(hours[0].amount, 0.3f));
  assert(hours[1].start == ten + 3600 && near(hours[1].amount, 0.0f));
  assert(hours[2].start == ten + 7200 && near(hours[2].amount, 0.2f));

  // 96 čtvrthodin končících v libovolnou minutu se vejde do 25 hodin.
  float day[96];
  for (int index = 0; index < 96; ++index) day[index] = index * 0.1f;
  for (int minute = 0; minute < 60; ++minute) {
    const size_t count = historyRainHours(day, 96, ten + minute * 60, 900, hours);
    assert(count >= 24 && count <= HISTORY_RAIN_MAX_HOURS);
    float sum = 0;
    for (size_t index = 0; index < count; ++index) sum += hours[index].amount;
    assert(near(sum, 9.5f));
  }
  const float gap[] = {NAN, 1.0f, NAN};
  assert(historyRainHours(gap, 3, ten, 900, hours) == 0);
  assert(historyRainHours(day, 1, ten, 900, hours) == 0);
  return 0;
}
