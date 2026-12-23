#pragma once

#include <stddef.h>
#include <stdint.h>

// Podklady pro grafy za 24 h v dlaždicích 7" displeje. Nezná Arduino ani
// LVGL, aby šel testovat na počítači.

enum class HistoryChartKind : uint8_t {
  Line,  // průběh hodnoty
  Rain,  // denní součet srážek: sloupce mm za hodinu
  None,  // denní minimum a maximum: graf nic neříká, zůstane jen číslo
};

// Druh grafu podle entity a jednotky slotu. Srážky pozná jednotka "mm"
// (intenzita "mm/h" je běžný průběh), denní rekord ID entity s "minim" nebo
// "maxim".
HistoryChartKind historyChartKind(const char *entityId, const char *unit);

// Nejmenší rozsah svislé osy, aby šum nevypadal jako velká změna: 2 °C u
// teplot, jinak 0 (osa přesně podle hodnot).
float historyChartMinimumSpan(const char *unit);

struct HistoryRainHour {
  int64_t start;  // začátek hodiny (Unix sekundy)
  float amount;   // mm napršené v té hodině
};

// 24 h se dotkne nejvýš 25 celých hodin.
constexpr size_t HISTORY_RAIN_MAX_HOURS = 25;

// Přírůstky rostoucího součtu po celých hodinách. samples jdou od nejstaršího
// po `step` sekundách, newest je čas posledního; NAN = mezera (déšť přes ni se
// připíše prvnímu vzorku po ní). Pokles je vynulování součtu, nová hodnota je
// pak celá přírůstek. Vrací počet hodin v output, 0 bez dvou platných vzorků.
size_t historyRainHours(const float *samples, size_t count, int64_t newest,
                        int64_t step, HistoryRainHour *output);
