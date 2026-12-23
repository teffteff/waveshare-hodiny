#include "HistoryChart.h"

#include <math.h>
#include <string.h>

HistoryChartKind historyChartKind(const char *entityId, const char *unit) {
  if (entityId != nullptr && (strstr(entityId, "minim") != nullptr ||
                              strstr(entityId, "maxim") != nullptr))
    return HistoryChartKind::None;
  if (unit != nullptr && strcmp(unit, "mm") == 0) return HistoryChartKind::Rain;
  return HistoryChartKind::Line;
}

float historyChartMinimumSpan(const char *unit) {
  return unit != nullptr && strcmp(unit, "°C") == 0 ? 2.0f : 0.0f;
}

size_t historyRainHours(const float *samples, size_t count, int64_t newest,
                        int64_t step, HistoryRainHour *output) {
  constexpr int64_t HOUR = 3600;
  if (count < 2 || step <= 0) return 0;
  // Vzorek nese déšť za úsek, který jím končí; vzorek přesně v celou hodinu
  // tak patří do hodiny předchozí.
  const int64_t firstHour =
      (newest - static_cast<int64_t>(count - 2) * step - 1) / HOUR;
  size_t hours = static_cast<size_t>((newest - 1) / HOUR - firstHour + 1);
  if (hours > HISTORY_RAIN_MAX_HOURS) return 0;
  for (size_t index = 0; index < hours; ++index)
    output[index] = {(firstHour + static_cast<int64_t>(index)) * HOUR, 0.0f};
  float previous = NAN;
  size_t valid = 0;
  for (size_t index = 0; index < count; ++index) {
    const float value = samples[index];
    if (isnan(value)) continue;
    ++valid;
    if (!isnan(previous)) {
      const float amount = value >= previous ? value - previous : value;
      const int64_t time = newest - static_cast<int64_t>(count - 1 - index) * step;
      output[(time - 1) / HOUR - firstHour].amount += amount;
    }
    previous = value;
  }
  return valid >= 2 ? hours : 0;
}
