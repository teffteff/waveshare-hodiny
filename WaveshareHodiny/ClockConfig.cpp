#include "ClockConfig.h"

#include <Preferences.h>
#include <esp_heap_caps.h>
#include <nvs_flash.h>

#include <cmath>
#include <cstring>
#include <new>

namespace {
constexpr uint32_t CONFIG_MAGIC = 0x57484346;
constexpr char CONFIG_PARTITION[] = "clockcfg";
constexpr char CONFIG_NAMESPACE[] = "clock-config";
constexpr char CONFIG_KEY[] = "config";
constexpr char CONFIG_BACKUP_KEY[] = "config-b";
constexpr char APPEARANCE_NAMESPACE[] = "clock-look";
constexpr char APPEARANCE_STYLE_KEY[] = "style";
constexpr char APPEARANCE_TONE_KEY[] = "tone";
constexpr char APPEARANCE_HAND_TONE_KEY[] = "hand-tone";
constexpr char APPEARANCE_ACCENT_COLOR_KEY[] = "accent-color";
constexpr char APPEARANCE_ACCENTS_KEY[] = "accents";
constexpr char APPEARANCE_OUTLINE_HANDS_KEY[] = "outline-hands";
constexpr char APPEARANCE_TINTED_DIAL_KEY[] = "tinted-dial";
constexpr char APPEARANCE_TINTED_HANDS_KEY[] = "tinted-hands";
constexpr char APPEARANCE_MONO_VALUES_KEY[] = "mono-values";
constexpr char APPEARANCE_VALUES_ABOVE_KEY[] = "values-above";
constexpr char APPEARANCE_DATE_FORMAT_KEY[] = "date-format";
constexpr char APPEARANCE_DATE_COLOR_KEY[] = "date-color";
constexpr char APPEARANCE_WEATHER_COLOR_KEY[] = "weather-color";

struct ConfigRecord {
  uint32_t magic;
  uint32_t schemaVersion;
  ClockConfig config;
  uint32_t checksum;
};

constexpr uint32_t PUBLIC_1_5_5_SCHEMA_VERSION = 20;
constexpr uint32_t LANGUAGE_SCHEMA_VERSION = 25;
constexpr uint32_t RADAR_SCHEMA_VERSION = 24;
constexpr uint32_t TMEP_PREDECESSOR_SCHEMA_VERSION = 26;
constexpr uint32_t SIDE_VALUES_PREDECESSOR_SCHEMA_VERSION = 27;
constexpr uint32_t VALUE_SLOTS_PREDECESSOR_SCHEMA_VERSION = 28;
constexpr uint32_t RSS_PREDECESSOR_SCHEMA_VERSION = 29;
constexpr uint32_t BOTTOM_SLOT_PREDECESSOR_SCHEMA_VERSION = 30;
constexpr uint32_t RADAR_SOURCE_PREDECESSOR_SCHEMA_VERSION = 31;
constexpr uint32_t RADAR_STATUS_LINE_PREDECESSOR_SCHEMA_VERSION = 32;
constexpr uint32_t FORECAST_PREDECESSOR_SCHEMA_VERSION = 33;
constexpr uint32_t PLANES_PREDECESSOR_SCHEMA_VERSION = 34;
constexpr uint32_t SCREEN_ORDER_PREDECESSOR_SCHEMA_VERSION = 35;
constexpr uint32_t AGENDA_PREDECESSOR_SCHEMA_VERSION = 36;
constexpr uint32_t PLANES_FEED_PREDECESSOR_SCHEMA_VERSION = 37;

// Firmware 1.5.5 stored the same prefix as ClockConfig up to dateFormat.
// Keeping the payload as bytes preserves its exact released NVS layout and
// checksum without retaining every unreleased development migration.
constexpr size_t PUBLIC_1_5_5_CONFIG_SIZE = offsetof(ClockConfig, radarRadiusKm);

struct ConfigRecordV155 {
  uint32_t magic;
  uint32_t schemaVersion;
  uint8_t config[PUBLIC_1_5_5_CONFIG_SIZE];
  uint32_t checksum;
};

constexpr size_t SCHEMA_26_CONFIG_SIZE = offsetof(ClockConfig, tmepExportKey);

struct ConfigRecordV26 {
  uint32_t magic;
  uint32_t schemaVersion;
  uint8_t config[SCHEMA_26_CONFIG_SIZE];
  uint32_t checksum;
};

constexpr size_t SCHEMA_27_CONFIG_SIZE = offsetof(ClockConfig, leftValue);

struct ConfigRecordV27 {
  uint32_t magic;
  uint32_t schemaVersion;
  uint8_t config[SCHEMA_27_CONFIG_SIZE];
  uint32_t checksum;
};

constexpr size_t SCHEMA_28_CONFIG_SIZE = offsetof(ClockConfig, slots);

struct ConfigRecordV28 {
  uint32_t magic;
  uint32_t schemaVersion;
  uint8_t config[SCHEMA_28_CONFIG_SIZE];
  uint32_t checksum;
};

constexpr size_t SCHEMA_29_CONFIG_SIZE = offsetof(ClockConfig, rss);

struct ConfigRecordV29 {
  uint32_t magic;
  uint32_t schemaVersion;
  uint8_t config[SCHEMA_29_CONFIG_SIZE];
  uint32_t checksum;
};

constexpr size_t SCHEMA_30_CONFIG_SIZE = offsetof(ClockConfig, bottomSlot);
constexpr size_t SCHEMA_31_CONFIG_SIZE = offsetof(ClockConfig, radarSource);
// Schéma 32 končilo boolem radarLegend, takže jeho ClockConfig měl na konci
// dva bajty zarovnávací výplně. Do záznamu i do kontrolního součtu se zapsaly,
// proto se musí načíst také - jinak by součet nikdy neseděl.
constexpr size_t SCHEMA_32_CONFIG_SIZE =
    (offsetof(ClockConfig, radarStatusLine) + alignof(ClockConfig) - 1) /
    alignof(ClockConfig) * alignof(ClockConfig);

struct ConfigRecordV30 {
  uint32_t magic;
  uint32_t schemaVersion;
  uint8_t config[SCHEMA_30_CONFIG_SIZE];
  uint32_t checksum;
};

struct ConfigRecordV31 {
  uint32_t magic;
  uint32_t schemaVersion;
  uint8_t config[SCHEMA_31_CONFIG_SIZE];
  uint32_t checksum;
};

struct ConfigRecordV32 {
  uint32_t magic;
  uint32_t schemaVersion;
  uint8_t config[SCHEMA_32_CONFIG_SIZE];
  uint32_t checksum;
};

// Schéma 33 končilo polem char[128], které leželo na zarovnané adrese, takže
// jeho ClockConfig žádnou koncovou výplň neměl - offset předpovědi se rovná
// jeho velikosti.
constexpr size_t SCHEMA_33_CONFIG_SIZE = offsetof(ClockConfig, forecast);

struct ConfigRecordV33 {
  uint32_t magic;
  uint32_t schemaVersion;
  uint8_t config[SCHEMA_33_CONFIG_SIZE];
  uint32_t checksum;
};

// Schéma 34 končilo strukturou předpovědi, jejíž poslední pole je uint16_t na
// zarovnané adrese, takže ani ono žádnou koncovou výplň nemělo - offset radaru
// letadel se rovná jeho velikosti.
constexpr size_t SCHEMA_34_CONFIG_SIZE = offsetof(ClockConfig, planes);

struct ConfigRecordV34 {
  uint32_t magic;
  uint32_t schemaVersion;
  uint8_t config[SCHEMA_34_CONFIG_SIZE];
  uint32_t checksum;
};

// Schéma 35 končilo radarem letadel, jehož poslední pole je char[16] na
// zarovnané adrese, takže ani ono žádnou koncovou výplň nemělo - offset pořadí
// obrazovek se rovná jeho velikosti.
constexpr size_t SCHEMA_35_CONFIG_SIZE = offsetof(ClockConfig, screenOrder);

struct ConfigRecordV35 {
  uint32_t magic;
  uint32_t schemaVersion;
  uint8_t config[SCHEMA_35_CONFIG_SIZE];
  uint32_t checksum;
};

// Schéma 36 končilo pořadím obrazovek, které tehdy mělo pět bajtů. Velikost
// proto nejde vzít z offsetof toho, co následuje dnes - pole samo mezitím
// povyrostlo. Konstanta žije v ClockConfig.h vedle statické kontroly.
struct ConfigRecordV36 {
  uint32_t magic;
  uint32_t schemaVersion;
  uint8_t config[CLOCK_CONFIG_SCHEMA_36_SIZE];
  uint32_t checksum;
};

// Schéma 37 končilo agendou. Velikost bere ClockConfig.h vedle statické
// kontroly, aby se konstanta a kontrola nemohly rozejít.
struct ConfigRecordV37 {
  uint32_t magic;
  uint32_t schemaVersion;
  uint8_t config[CLOCK_CONFIG_SCHEMA_37_SIZE];
  uint32_t checksum;
};

void applyLegacyValueSlotDefaults(ClockConfig &config);

// Zarovnávací výplň schématu 32 leží přesně tam, kde schéma 33 začíná, takže
// zkopírované bajty přepíšou první dvě nová pole nulami. Vrátíme jim proto
// výchozí hodnoty: stavový řádek radaru je součást obrazovky, ne obrazovka
// navíc, a tak se po povýšení firmwaru rovnou ukáže.
void applyLegacyRadarStatusLineDefaults(ClockConfig &config) {
  const ClockConfig defaults;
  config.radarStatusLine = defaults.radarStatusLine;
  config.radarStatusTemperatureEntityId[0] = '\0';
}

// Devátá hodnota se po povýšení firmwaru nesmí rozsvítit sama: mřížka by se
// bez vědomí majitele prodloužila o prázdný řádek.
void applyLegacyBottomSlotDefaults(ClockConfig &config) {
  config.bottomSlot = ClockValueSlotConfig{};
}

// Obrazovka zpráv se po povýšení firmwaru nesmí objevit sama od sebe: bez
// adresy kanálu není co ukazovat a rotace by jen blikala prázdnou stránkou.
void applyLegacyRssDefaults(ClockConfig &config) {
  config.rss = ClockRssConfig{};
  applyLegacyBottomSlotDefaults(config);
}

void applyLegacySideValueDefaults(ClockConfig &config) {
  config.leftValue = ClockSideValueConfig{};
  config.rightValue = ClockSideValueConfig{};
  // Původní levá a pravá teplota dovolovaly vlastní názvy. Zachováme je jako
  // vlastní hodnoty, aby samotné uložení nové stránky nepřejmenovalo například
  // VENKU nebo LOŽNICE na obecné TEPLOTA.
  config.leftValue.custom = true;
  config.rightValue.custom = true;
  clockConfigCopy(config.leftValue.preset,
                  sizeof(config.leftValue.preset), "custom");
  clockConfigCopy(config.rightValue.preset,
                  sizeof(config.rightValue.preset), "custom");
  config.leftValueColorScale = ClockMetricColorScale{};
  config.leftValueColorScale.points[0] = {0.0f, config.leftSide.color};
  config.rightValueColorScale = ClockMetricColorScale{};
  config.rightValueColorScale.points[0] = {0.0f, config.rightSide.color};
  applyLegacyValueSlotDefaults(config);
}

// Naplní první čtyři sloty schématu 29 z původních čtyř pozic dashboardu.
// Obrazovka CLOCK_STYLE_VALUES tak po migraci ukazuje přesně to, co doteď
// ukazovaly digitální hodiny; zbylé sloty zůstanou vypnuté.
void applyLegacyValueSlotDefaults(ClockConfig &config) {
  for (ClockValueSlotConfig &slot : config.slots) slot = ClockValueSlotConfig{};

  const ClockSideConfig *sides[] = {&config.leftSide, &config.rightSide};
  const ClockSideValueConfig *sideValues[] = {&config.leftValue,
                                              &config.rightValue};
  const ClockMetricColorScale *sideScales[] = {&config.leftValueColorScale,
                                               &config.rightValueColorScale};
  for (size_t index = 0; index < 2; ++index) {
    ClockValueSlotConfig &slot = config.slots[index];
    slot.enabled = true;
    slot.custom = sideValues[index]->custom;
    slot.decimals = sideValues[index]->decimals;
    clockConfigCopy(slot.preset, sizeof(slot.preset),
                    sideValues[index]->preset);
    clockConfigCopy(slot.name, sizeof(slot.name), sides[index]->name);
    clockConfigCopy(slot.entityId, sizeof(slot.entityId),
                    sides[index]->temperatureEntityId);
    clockConfigCopy(slot.suffix, sizeof(slot.suffix),
                    sideValues[index]->suffix);
    clockConfigCopy(slot.icon, sizeof(slot.icon), sides[index]->icon);
    slot.color = sides[index]->color;
    slot.colorScale = *sideScales[index];
  }

  const ClockMetricConfig *metrics[] = {&config.metricA, &config.metricB};
  const ClockMetricColorScale *metricScales[] = {&config.metricAColorScale,
                                                 &config.metricBColorScale};
  for (size_t index = 0; index < 2; ++index) {
    ClockValueSlotConfig &slot = config.slots[2 + index];
    slot.enabled = true;
    slot.custom = metrics[index]->custom;
    slot.decimals = metrics[index]->decimals;
    clockConfigCopy(slot.preset, sizeof(slot.preset), metrics[index]->preset);
    clockConfigCopy(slot.name, sizeof(slot.name), metrics[index]->name);
    clockConfigCopy(slot.entityId, sizeof(slot.entityId),
                    metrics[index]->entityId);
    clockConfigCopy(slot.suffix, sizeof(slot.suffix), metrics[index]->suffix);
    // Měřené hodnoty A/B dosud ikonu neměly.
    clockConfigCopy(slot.icon, sizeof(slot.icon), "none");
    slot.color = metricScales[index]->points[0].color;
    slot.colorScale = *metricScales[index];
  }

  applyLegacyRssDefaults(config);
}

void applyOpenMeteoDefaults(ClockConfig &config) {
  config.dataSource = CLOCK_DATA_SOURCE_OPEN_METEO;
  clockConfigCopy(config.openMeteoCity, sizeof(config.openMeteoCity),
                  "Ondřejov · Praha-východ · Středočeský kraj · Česko");
  config.openMeteoLatitude = 49.90461f;
  config.openMeteoLongitude = 14.7842f;
  config.openMeteoCountry = CLOCK_LOCATION_COUNTRY_CZECHIA;
  static const char *values[] = {"temperature_2m", "apparent_temperature",
                                 "relative_humidity_2m", "pressure_msl"};
  static const char *names[] = {"TEPLOTA", "POCITOVÁ", "VLHKOST", "TLAK"};
  static const uint32_t colors[] = {0x4CCBEC, 0xFFB843, 0x65C744, 0xFFB843};
  for (size_t index = 0; index < 4; ++index) {
    clockConfigCopy(config.openMeteoSlots[index].value,
                    sizeof(config.openMeteoSlots[index].value), values[index]);
    clockConfigCopy(config.openMeteoSlots[index].name,
                    sizeof(config.openMeteoSlots[index].name), names[index]);
    config.openMeteoSlots[index].color = colors[index];
  }
}

static_assert(PUBLIC_1_5_5_CONFIG_SIZE % alignof(ClockConfig) == 0,
              "Záznam veřejné verze 1.5.5 musí zahrnout koncový padding.");
static_assert(PUBLIC_1_5_5_CONFIG_SIZE == 2096 &&
                  sizeof(ConfigRecordV155) == 2108,
              "NVS formát veřejné verze 1.5.5 se nesmí změnit.");
static_assert(SCHEMA_26_CONFIG_SIZE == 2108 &&
                  sizeof(ConfigRecordV26) == 2120,
              "Migrační záznam schématu 26 musí zachovat přesnou velikost.");
static_assert(SCHEMA_27_CONFIG_SIZE == 2452 &&
                  sizeof(ConfigRecordV27) == 2464,
              "Migrační záznam schématu 27 musí zachovat přesnou velikost.");
static_assert(sizeof(ConfigRecordV155) <= sizeof(ConfigRecord),
              "Migrační záznam se musí vejít do společného pracovního bufferu.");
static_assert(sizeof(ConfigRecordV26) <= sizeof(ConfigRecord),
              "Schéma 26 se musí vejít do společného pracovního bufferu.");
static_assert(SCHEMA_28_CONFIG_SIZE == 2688 &&
                  sizeof(ConfigRecordV28) == 2700,
              "Migrační záznam schématu 28 musí zachovat přesnou velikost.");
static_assert(SCHEMA_29_CONFIG_SIZE == 5024 &&
                  sizeof(ConfigRecordV29) == 5036,
              "Migrační záznam schématu 29 musí zachovat přesnou velikost.");
static_assert(SCHEMA_30_CONFIG_SIZE == 5224 &&
                  sizeof(ConfigRecordV30) == 5236,
              "Migrační záznam schématu 30 musí zachovat přesnou velikost.");
static_assert(SCHEMA_32_CONFIG_SIZE == 5520,
              "Migrační záznam schématu 32 musí zachovat přesnou velikost.");
static_assert(SCHEMA_33_CONFIG_SIZE == 5648 &&
                  sizeof(ConfigRecordV33) == 5660,
              "Migrační záznam schématu 33 musí zachovat přesnou velikost.");
static_assert(SCHEMA_34_CONFIG_SIZE == 5656 &&
                  sizeof(ConfigRecordV34) == 5668,
              "Migrační záznam schématu 34 musí zachovat přesnou velikost.");
static_assert(sizeof(ConfigRecordV37) <= sizeof(ConfigRecord),
              "Migration records share the buffer of the current record.");

static_assert(sizeof(ConfigRecordV36) <= sizeof(ConfigRecord),
              "Schéma 36 se musí vejít do společného pracovního bufferu.");
static_assert(SCHEMA_35_CONFIG_SIZE == 5688 &&
                  sizeof(ConfigRecordV35) == 5700,
              "Migrační záznam schématu 35 musí zachovat přesnou velikost.");
static_assert(sizeof(ConfigRecordV35) <= sizeof(ConfigRecord),
              "Schéma 35 se musí vejít do společného pracovního bufferu.");
static_assert(sizeof(ConfigRecordV34) <= sizeof(ConfigRecord),
              "Schéma 34 se musí vejít do společného pracovního bufferu.");
static_assert(sizeof(ConfigRecordV33) <= sizeof(ConfigRecord),
              "Schéma 33 se musí vejít do společného pracovního bufferu.");
static_assert(sizeof(ConfigRecordV32) <= sizeof(ConfigRecord),
              "Schéma 32 se musí vejít do společného pracovního bufferu.");
static_assert(sizeof(ConfigRecordV30) <= sizeof(ConfigRecord),
              "Schéma 30 se musí vejít do společného pracovního bufferu.");
static_assert(sizeof(ConfigRecordV29) <= sizeof(ConfigRecord),
              "Schéma 29 se musí vejít do společného pracovního bufferu.");
static_assert(sizeof(ConfigRecordV27) <= sizeof(ConfigRecord),
              "Schéma 27 se musí vejít do společného pracovního bufferu.");
static_assert(sizeof(ConfigRecordV28) <= sizeof(ConfigRecord),
              "Schéma 28 se musí vejít do společného pracovního bufferu.");

uint32_t bytesChecksum(const uint8_t *bytes, size_t size) {
  uint32_t hash = 2166136261u;
  for (size_t index = 0; index < size; ++index) {
    hash ^= bytes[index];
    hash *= 16777619u;
  }
  return hash;
}

uint32_t configChecksum(const ClockConfig &config) {
  return bytesChecksum(reinterpret_cast<const uint8_t *>(&config),
                       sizeof(config));
}

void normalizeColorScale(ClockMetricColorScale &scale) {
  scale.count = constrain(scale.count, static_cast<uint8_t>(1),
                          static_cast<uint8_t>(CLOCK_METRIC_COLOR_POINT_COUNT));
  for (uint8_t index = 0; index < scale.count; ++index) {
    scale.points[index].color &= 0xFFFFFF;
  }
  for (uint8_t index = 1; index < scale.count; ++index) {
    const ClockMetricColorPoint point = scale.points[index];
    uint8_t position = index;
    while (position > 0 && scale.points[position - 1].value > point.value) {
      scale.points[position] = scale.points[position - 1];
      --position;
    }
    scale.points[position] = point;
  }
}

// Zapsat do pole bez ukončovací nuly firmware sám neumí, clockConfigCopy vždy
// ukončuje. Záznam ze zálohy ale přichází zvenčí a neukončený řetězec by se
// četl za konec pole, takže se konec každého pole vynutí.
template <size_t N> void terminateText(char (&text)[N]) { text[N - 1] = '\0'; }

void terminateValueSlotTexts(ClockValueSlotConfig &slot) {
  terminateText(slot.preset);
  terminateText(slot.name);
  terminateText(slot.entityId);
  terminateText(slot.suffix);
  terminateText(slot.icon);
}

void terminateConfigTexts(ClockConfig &config) {
  terminateText(config.homeAssistantUrl);
  terminateText(config.homeAssistantToken);
  terminateText(config.weatherEntityId);
  terminateText(config.sunEntityId);
  for (ClockSideConfig *side : {&config.leftSide, &config.rightSide}) {
    terminateText(side->name);
    terminateText(side->temperatureEntityId);
    terminateText(side->icon);
  }
  for (ClockMetricConfig *metric : {&config.metricA, &config.metricB}) {
    terminateText(metric->preset);
    terminateText(metric->name);
    terminateText(metric->entityId);
    terminateText(metric->suffix);
  }
  terminateText(config.dayNightLightEntityId);
  terminateText(config.openMeteoCity);
  for (ClockOpenMeteoSlotConfig &slot : config.openMeteoSlots) {
    terminateText(slot.value);
    terminateText(slot.name);
  }
  terminateText(config.tmepExportKey);
  terminateText(config.tmepExportId);
  for (ClockTmepSlotConfig &slot : config.tmepSlots) {
    terminateText(slot.sensorId);
    terminateText(slot.field);
    terminateText(slot.unit);
  }
  for (ClockSideValueConfig *value : {&config.leftValue, &config.rightValue}) {
    terminateText(value->preset);
    terminateText(value->suffix);
  }
  for (size_t index = 0; index < CLOCK_VALUE_SLOT_COUNT; ++index) {
    terminateValueSlotTexts(clockConfigValueSlot(config, index));
    terminateText(config.slotBatteryEntityIds[index]);
  }
  terminateText(config.rss.url);
  terminateText(config.radarStatusTemperatureEntityId);
  terminateText(config.historyUrl);
  terminateText(config.traffic.url);
  terminateText(config.controls.label);
  terminateText(config.planes.watchCallsign);
  terminateText(config.agenda.url);
  terminateText(config.planesFeedUrl);
  terminateText(config.agendaCalendars.privateKey);
  terminateText(config.lightning.url);
  terminateText(config.school.url);
  terminateText(config.satellites.url);
  terminateText(config.familyNews.url);
}

// Schéma 59: ciferníky. Mimo rozsah vrací výchozí hodnotu, přepínače zůstávají,
// jak jsou, takže normalizace sama nic nezapne.
void clockConfigNormalizeFaces(ClockFacesConfig &faces) {
  faces.retroBackgroundColor &= 0xFFFFFF;
  faces.retroForegroundColor &= 0xFFFFFF;
  if (faces.retroGhostPercent > CLOCK_RETRO_MAX_GHOST_PERCENT)
    faces.retroGhostPercent = CLOCK_RETRO_DEFAULT_GHOST_PERCENT;
  auto valueSource = [](uint8_t &source, uint8_t fallback) {
    if (source < CLOCK_VALUE_SLOT_COUNT || source == CLOCK_RETRO_SOURCE_WEATHER)
      return;
    source = fallback;
  };
  valueSource(faces.retroLeftSource, 0);
  valueSource(faces.retroRightSource, 1);
  if (faces.retroBarSource >= CLOCK_VALUE_SLOT_COUNT)
    faces.retroBarSource = CLOCK_RETRO_SOURCE_NONE;
  auto digits = [](uint8_t &value) {
    if (value < CLOCK_RETRO_MIN_DIGITS || value > CLOCK_RETRO_MAX_DIGITS)
      value = 2;
  };
  digits(faces.retroLeftDigits);
  digits(faces.retroRightDigits);
  if (faces.retroBarSegments < CLOCK_RETRO_MIN_SEGMENTS ||
      faces.retroBarSegments > CLOCK_RETRO_MAX_SEGMENTS)
    faces.retroBarSegments = CLOCK_RETRO_DEFAULT_SEGMENTS;
  if (faces.retroDateFormat >= CLOCK_RETRO_DATE_FORMAT_COUNT)
    faces.retroDateFormat = 0;
  // Prázdný nebo obrácený rozsah by ukazatel nikdy nerozsvítil.
  if (!std::isfinite(faces.retroBarMin) || !std::isfinite(faces.retroBarMax) ||
      faces.retroBarMin >= faces.retroBarMax) {
    faces.retroBarMin = 0.0f;
    faces.retroBarMax = 100.0f;
  }
  if (faces.forecastFanHours != 12 && faces.forecastFanHours != 24)
    faces.forecastFanHours = 12;
}

void normalizeConfig(ClockConfig &config) {
  config.schemaVersion = CLOCK_CONFIG_SCHEMA_VERSION;
  terminateConfigTexts(config);
  uint8_t screenOrder[CLOCK_SCREEN_ORDER_CAPACITY];
  clockConfigReadScreenOrder(config, screenOrder);
  clockConfigNormalizeScreenOrder(screenOrder);
  clockConfigWriteScreenOrder(config, screenOrder);
  config.dayBrightness = constrain(config.dayBrightness, 1, 100);
  config.nightBrightness = constrain(config.nightBrightness, 1, 100);
  config.sunriseOffsetMinutes = constrain(config.sunriseOffsetMinutes, -60, 60);
  config.sunsetOffsetMinutes = constrain(config.sunsetOffsetMinutes, -60, 60);
  config.metricA.decimals = constrain(config.metricA.decimals, 0, 2);
  config.metricB.decimals = constrain(config.metricB.decimals, 0, 2);
  config.leftValue.decimals = constrain(config.leftValue.decimals, 0, 2);
  config.rightValue.decimals = constrain(config.rightValue.decimals, 0, 2);
  config.secondRingBackgroundDotSize =
      constrain(config.secondRingBackgroundDotSize, 1, 10);
  config.secondDotSize = constrain(config.secondDotSize, 1, 10);
  config.secondEffect = constrain(
      config.secondEffect, static_cast<uint8_t>(CLOCK_SECOND_EFFECT_DOTS),
      static_cast<uint8_t>(CLOCK_SECOND_EFFECT_COMET));
  config.timeColonEffect = constrain(
      config.timeColonEffect, static_cast<uint8_t>(CLOCK_TIME_COLON_STEADY),
      static_cast<uint8_t>(CLOCK_TIME_COLON_FADE));
  config.weatherIconStyle = constrain(
      config.weatherIconStyle,
      static_cast<uint8_t>(CLOCK_WEATHER_ICON_STYLE_MONOCHROME),
      static_cast<uint8_t>(CLOCK_WEATHER_ICON_STYLE_LINE));
  config.nightVisualMode = constrain(
      config.nightVisualMode, static_cast<uint8_t>(CLOCK_NIGHT_VISUAL_RED),
      static_cast<uint8_t>(CLOCK_NIGHT_VISUAL_BRIGHTNESS_ONLY));
  config.timeFont = constrain(
      config.timeFont, static_cast<uint8_t>(CLOCK_TIME_FONT_BARLOW),
      static_cast<uint8_t>(CLOCK_TIME_FONT_DOTO));
  config.dateFormat = constrain(
      config.dateFormat,
      static_cast<uint8_t>(CLOCK_DATE_FORMAT_WEEKDAY_DAY_MONTH),
      static_cast<uint8_t>(CLOCK_DATE_FORMAT_DAY_MONTH));
  config.dataSource = constrain(
      config.dataSource, static_cast<uint8_t>(CLOCK_DATA_SOURCE_OPEN_METEO),
      static_cast<uint8_t>(CLOCK_DATA_SOURCE_HOME_ASSISTANT));
  config.language = constrain(
      config.language, static_cast<uint8_t>(CLOCK_LANGUAGE_UNSET),
      static_cast<uint8_t>(CLOCK_LANGUAGE_ENGLISH));
  if (config.openMeteoCountry < CLOCK_LOCATION_COUNTRY_CZECHIA ||
      config.openMeteoCountry > CLOCK_LOCATION_COUNTRY_OTHER) {
    // Verze 1.5.5 i všechna dosavadní vývojová schémata byla určená české
    // komunitě. Konfigurace bez uložené země proto při migraci dostane CZ.
    // Každé nové vyhledání už ukládá výslovný country_code z Open-Meteo.
    config.openMeteoCountry = CLOCK_LOCATION_COUNTRY_CZECHIA;
  }
  if (config.radarRadiusKm != 0 && config.radarRadiusKm != 25 &&
      config.radarRadiusKm != 50 &&
      config.radarRadiusKm != 100 && config.radarRadiusKm != 200) {
    config.radarRadiusKm = 50;
  }
  // Rozsah "celá ČR" kreslí pevný střed Česka. Mimo něj by tedy hodiny místo
  // svého okolí ukazovaly cizí zemi, takže se nahradí nejširším rozsahem,
  // který se počítá z uložené polohy.
  if (config.radarRadiusKm == 0 && !clockConfigWholeCountryRangeAvailable(config))
    config.radarRadiusKm = 200;
  config.radarFrameCount = constrain(config.radarFrameCount, 1, 15);
  config.clockDisplaySeconds =
      constrain(config.clockDisplaySeconds, 10, 3600);
  config.radarDisplaySeconds =
      constrain(config.radarDisplaySeconds, 10, 3600);
  config.radarMapOpacity = constrain(config.radarMapOpacity, 0, 100);
  config.radarPauseSeconds = constrain(config.radarPauseSeconds, 0, 30);
  if (config.radarSource > CLOCK_RADAR_SOURCE_CHMI_MASKED)
    config.radarSource = CLOCK_RADAR_SOURCE_CHMI;
  // Automatické střídání smí běžet jen tam, kde je radar vůbec dostupný.
  // Ptá se proto na zdroj srážek, ne jen na zemi: RainViewer kreslí i za
  // hranicemi, takže po přestěhování polohy do ciziny střídání zůstává.
  // Musí to být až za srovnáním radarSource, jinak by nesmyslný bajt ze
  // starého záznamu vypadal jako ČHMÚ a střídání by zhaslo i s RainViewerem.
  if (!clockConfigRadarAvailable(config)) config.automaticRadarRotation = false;
  config.rss.itemCount = constrain(config.rss.itemCount, CLOCK_RSS_MIN_ITEMS,
                                   CLOCK_RSS_MAX_ITEMS);
  config.rss.refreshMinutes = constrain(config.rss.refreshMinutes, 5, 120);
  config.rss.displaySeconds = constrain(config.rss.displaySeconds, 10, 3600);
  config.agenda.itemCount =
      constrain(config.agenda.itemCount, CLOCK_AGENDA_MIN_ITEMS,
                CLOCK_AGENDA_MAX_ITEMS);
  // Server agendu přepočítává po čtvrthodině, takže častěji než po pěti
  // minutách je to jen buzení Wi-Fi pro nic.
  config.agenda.refreshMinutes = constrain(config.agenda.refreshMinutes, 5, 120);
  config.agenda.displaySeconds =
      constrain(config.agenda.displaySeconds, 10, 3600);
  // Heslo míří do HTTP hlavičky. Cokoli mimo tisknutelné ASCII by hlavičku
  // rozbilo, takže poškozený záznam heslo raději zahodí.
  if (!clockConfigAgendaPrivateKeyValid(config.agendaCalendars.privateKey))
    memset(config.agendaCalendars.privateKey, 0,
           sizeof(config.agendaCalendars.privateKey));
  config.lightning.alarmRadiusKm =
      constrain(config.lightning.alarmRadiusKm, CLOCK_LIGHTNING_MIN_ALARM_KM,
                CLOCK_LIGHTNING_MAX_ALARM_KM);
  config.lightning.alarmMinutes = constrain(
      config.lightning.alarmMinutes, CLOCK_LIGHTNING_MIN_ALARM_MINUTES,
      CLOCK_LIGHTNING_MAX_ALARM_MINUTES);
  config.sky.displaySeconds = constrain(config.sky.displaySeconds, 10, 3600);
  config.school.refreshMinutes = constrain(config.school.refreshMinutes, 5, 120);
  config.school.displaySeconds =
      constrain(config.school.displaySeconds, 10, 3600);
  // Hodina přepnutí obědů na zítřek; nad 23 by neplatila nikdy, tak radši
  // vypnout.
  if (config.school.mealNextDayHour > 23) config.school.mealNextDayHour = 0;
  config.satellites.groups &= CLOCK_SATELLITE_GROUP_ALL;
  config.satellites.minElevationDeg =
      constrain(config.satellites.minElevationDeg, static_cast<uint8_t>(0),
                CLOCK_SATELLITES_MAX_MIN_ELEVATION);
  config.satellites.refreshSeconds =
      constrain(config.satellites.refreshSeconds,
                CLOCK_SATELLITES_MIN_REFRESH_SECONDS,
                CLOCK_SATELLITES_MAX_REFRESH_SECONDS);
  if (config.satellites.topBearingDeg >= 360) config.satellites.topBearingDeg = 0;
  config.satellites.displaySeconds =
      constrain(config.satellites.displaySeconds, 10, 3600);
  config.traffic.displaySeconds =
      constrain(config.traffic.displaySeconds, 10, 3600);
  config.controls.displaySeconds =
      constrain(config.controls.displaySeconds, 10, 3600);
  config.familyNews.displaySeconds =
      constrain(config.familyNews.displaySeconds, 10, 3600);
  config.familyNews.trees &= CLOCK_FAMILY_NEWS_ALL_TREES;
  if (config.familyNews.openMode > CLOCK_FAMILY_NEWS_OPEN_DAILY)
    config.familyNews.openMode = CLOCK_FAMILY_NEWS_OPEN_SOON;
  if (config.familyNews.minIntervalHours > CLOCK_FAMILY_NEWS_MAX_INTERVAL_HOURS)
    config.familyNews.minIntervalHours = CLOCK_FAMILY_NEWS_MAX_INTERVAL_HOURS;
  if (config.familyNews.dailyMinute >= 24 * 60)
    config.familyNews.dailyMinute = 18 * 60;
  config.familyNews.holdSeconds = constrain(
      config.familyNews.holdSeconds, CLOCK_FAMILY_NEWS_MIN_HOLD_SECONDS,
      CLOCK_FAMILY_NEWS_MAX_HOLD_SECONDS);
  clockConfigNormalizeScreenSchedule(config.screenSchedule);
  // Bez adresy serveru se upozornění na déšť nedá zapnout: předpověď nemá
  // odkud vzít. Stejně jako u blesků.
  if (config.rainAlert.url[0] == '\0') config.rainAlert.enabled = false;
  config.rainAlert.horizonMinutes =
      constrain(config.rainAlert.horizonMinutes, CLOCK_RAIN_HORIZON_MIN_MINUTES,
                CLOCK_RAIN_HORIZON_MAX_MINUTES);
  config.rainAlert.minimumDbz =
      constrain(config.rainAlert.minimumDbz, CLOCK_RAIN_DBZ_MIN,
                CLOCK_RAIN_DBZ_MAX);
  config.rainAlert.holdMinutes =
      constrain(config.rainAlert.holdMinutes, CLOCK_RAIN_HOLD_MIN_MINUTES,
                CLOCK_RAIN_HOLD_MAX_MINUTES);
  config.rainAlert.cooldownMinutes =
      constrain(config.rainAlert.cooldownMinutes, static_cast<uint8_t>(0),
                CLOCK_RAIN_COOLDOWN_MAX_MINUTES);
  config.rainAlert.refreshMinutes =
      constrain(config.rainAlert.refreshMinutes, CLOCK_RAIN_REFRESH_MIN_MINUTES,
                CLOCK_RAIN_REFRESH_MAX_MINUTES);
  config.rainAlert.radiusKm =
      constrain(config.rainAlert.radiusKm, CLOCK_RAIN_RADIUS_MIN_KM,
                CLOCK_RAIN_RADIUS_MAX_KM);
  // Výstrahy bez adresy serveru nemají odkud přijít, stejně jako déšť.
  if (config.warnings.url[0] == '\0') config.warnings.enabled = false;
  config.warnings.minimumLevel =
      constrain(config.warnings.minimumLevel, CLOCK_WARNINGS_LEVEL_MIN,
                CLOCK_WARNINGS_LEVEL_MAX);
  // Nula znamená "nepřepínat"; jinak stupeň od žluté po červenou.
  if (config.warnings.switchLevel != 0)
    config.warnings.switchLevel =
        constrain(config.warnings.switchLevel, CLOCK_WARNINGS_LEVEL_MIN,
                  CLOCK_WARNINGS_LEVEL_MAX);
  config.warnings.holdMinutes =
      constrain(config.warnings.holdMinutes, CLOCK_WARNINGS_HOLD_MIN_MINUTES,
                CLOCK_WARNINGS_HOLD_MAX_MINUTES);
  config.warnings.refreshMinutes =
      constrain(config.warnings.refreshMinutes,
                CLOCK_WARNINGS_REFRESH_MIN_MINUTES,
                CLOCK_WARNINGS_REFRESH_MAX_MINUTES);
  config.nightSky.auroraKp = constrain(config.nightSky.auroraKp,
                                       CLOCK_AURORA_KP_MIN, CLOCK_AURORA_KP_MAX);
  config.nightSky.holdMinutes =
      constrain(config.nightSky.holdMinutes, CLOCK_AURORA_HOLD_MIN_MINUTES,
                CLOCK_AURORA_HOLD_MAX_MINUTES);
  config.nightSky.cooldownMinutes =
      constrain(config.nightSky.cooldownMinutes, static_cast<uint8_t>(0),
                CLOCK_AURORA_COOLDOWN_MAX_MINUTES);
  // Bez adresy serveru nemá upozornění kdo hlídat, stejně jako déšť.
  if (config.pushAlerts.url[0] == '\0') config.pushAlerts.enabled = false;
  config.pushAlerts.rainLeadMinutes =
      constrain(config.pushAlerts.rainLeadMinutes,
                CLOCK_PUSH_RAIN_LEAD_MIN_MINUTES,
                CLOCK_PUSH_RAIN_LEAD_MAX_MINUTES);
  config.pushAlerts.rainMinimumDbz = constrain(
      config.pushAlerts.rainMinimumDbz, CLOCK_RAIN_DBZ_MIN, CLOCK_RAIN_DBZ_MAX);
  config.pushAlerts.rainRadiusKm =
      constrain(config.pushAlerts.rainRadiusKm, CLOCK_RAIN_RADIUS_MIN_KM,
                CLOCK_RAIN_RADIUS_MAX_KM);
  config.pushAlerts.watchRadiusKm =
      constrain(config.pushAlerts.watchRadiusKm, CLOCK_PUSH_WATCH_RADIUS_MIN_KM,
                CLOCK_PUSH_WATCH_RADIUS_MAX_KM);
  config.pushAlerts.lowRadiusM =
      constrain(config.pushAlerts.lowRadiusM, CLOCK_PUSH_LOW_RADIUS_MIN_M,
                CLOCK_PUSH_LOW_RADIUS_MAX_M);
  config.pushAlerts.lowHeightM =
      constrain(config.pushAlerts.lowHeightM, CLOCK_PUSH_LOW_HEIGHT_MIN_M,
                CLOCK_PUSH_LOW_HEIGHT_MAX_M);
  config.pushAlerts.quietFromHour =
      constrain(config.pushAlerts.quietFromHour, static_cast<uint8_t>(0),
                static_cast<uint8_t>(23));
  config.pushAlerts.quietToHour =
      constrain(config.pushAlerts.quietToHour, static_cast<uint8_t>(0),
                static_cast<uint8_t>(23));
  config.radarAlerts.lightningHoldMinutes =
      constrain(config.radarAlerts.lightningHoldMinutes,
                CLOCK_LIGHTNING_HOLD_MIN_MINUTES,
                CLOCK_LIGHTNING_HOLD_MAX_MINUTES);
  config.radarAlerts.lightningCooldownMinutes =
      constrain(config.radarAlerts.lightningCooldownMinutes,
                static_cast<uint8_t>(0), CLOCK_LIGHTNING_COOLDOWN_MAX_MINUTES);
  config.radarAlerts.keepWhileRainKm =
      constrain(config.radarAlerts.keepWhileRainKm, static_cast<uint8_t>(0),
                CLOCK_RADAR_KEEP_RAIN_MAX_KM);
  config.forecast.refreshMinutes =
      constrain(config.forecast.refreshMinutes, 10, 180);
  config.forecast.displaySeconds =
      constrain(config.forecast.displaySeconds, 10, 3600);
  if (config.planes.rangeIndex >= CLOCK_PLANE_RANGE_COUNT)
    config.planes.rangeIndex = 1;
  config.planes.refreshSeconds = constrain(config.planes.refreshSeconds, 5, 120);
  config.planes.displaySeconds =
      constrain(config.planes.displaySeconds, 10, 3600);
  if (config.planes.topBearingDeg >= 360) config.planes.topBearingDeg = 0;
  // Letadlo poblíž a výhled z okna leží v rezervě, kde starší záznamy mají
  // nuly: nula i cokoli mimo meze znamená výchozí hodnotu. Přepínače zůstávají,
  // jak jsou, takže je aktualizace sama nezapne.
  clockConfigNormalizeFaces(config.faces);
  ClockPlanesExtrasConfig &extras = config.planesExtras;
  if (extras.nearbyRadiusKm < CLOCK_PLANE_NEARBY_MIN_RADIUS_KM ||
      extras.nearbyRadiusKm > CLOCK_PLANE_NEARBY_MAX_RADIUS_KM)
    extras.nearbyRadiusKm = CLOCK_PLANE_NEARBY_DEFAULT_RADIUS_KM;
  if (extras.nearbyHoldSeconds < CLOCK_PLANE_NEARBY_MIN_HOLD_SECONDS ||
      extras.nearbyHoldSeconds > CLOCK_PLANE_NEARBY_MAX_HOLD_SECONDS)
    extras.nearbyHoldSeconds = CLOCK_PLANE_NEARBY_DEFAULT_HOLD_SECONDS;
  if (extras.windowDirection >= CLOCK_PLANE_WINDOW_DIRECTION_COUNT)
    extras.windowDirection = 0;
  if (extras.windowWidthDeg < CLOCK_PLANE_WINDOW_MIN_WIDTH_DEG ||
      extras.windowWidthDeg > CLOCK_PLANE_WINDOW_MAX_WIDTH_DEG)
    extras.windowWidthDeg = CLOCK_PLANE_WINDOW_DEFAULT_WIDTH_DEG;
  if (extras.windowRangeKm < CLOCK_PLANE_WINDOW_MIN_RANGE_KM ||
      extras.windowRangeKm > CLOCK_PLANE_WINDOW_MAX_RANGE_KM)
    extras.windowRangeKm = CLOCK_PLANE_WINDOW_DEFAULT_RANGE_KM;
  if (extras.nearbyAlertMode >= CLOCK_PLANE_NEARBY_ALERT_MODE_COUNT)
    extras.nearbyAlertMode = 0;
  // Doba rozsvícení po dotyku leží v bloku schématu 58: nula ze staršího
  // záznamu i cokoli mimo meze znamená výchozích 30 s.
  ClockDisplayExtrasConfig &display = config.displayExtras;
  if (display.nightWakeSeconds < CLOCK_NIGHT_WAKE_MIN_SECONDS ||
      display.nightWakeSeconds > CLOCK_NIGHT_WAKE_MAX_SECONDS)
    display.nightWakeSeconds = CLOCK_NIGHT_WAKE_DEFAULT_SECONDS;
  if (config.planesMapLabel > CLOCK_PLANE_MAP_LABEL_CALLSIGN)
    config.planesMapLabel = CLOCK_PLANE_MAP_LABEL_TYPE_NAME;
  config.planes.altitudeMaxFt =
      constrain(config.planes.altitudeMaxFt, static_cast<uint16_t>(0),
                CLOCK_PLANE_ALTITUDE_CEILING_FT);
  config.planes.altitudeMinFt =
      constrain(config.planes.altitudeMinFt, static_cast<uint16_t>(0),
                CLOCK_PLANE_ALTITUDE_CEILING_FT);
  // Nulová horní mez by schovala všechno, co výšku hlásí. Dvě sousední políčka
  // formuláře dávají nule opačný význam - u dolní meze znamená "bez omezení" -
  // takže je to snadný překlep; bere se proto jako strop.
  if (config.planes.altitudeMaxFt == 0)
    config.planes.altitudeMaxFt = CLOCK_PLANE_ALTITUDE_CEILING_FT;
  // Prohozené meze by schovaly všechno; filtr se v tom případě vypne, protože
  // to je zjevně překlep, ne přání vidět prázdnou oblohu.
  if (config.planes.altitudeMinFt > config.planes.altitudeMaxFt) {
    config.planes.altitudeMinFt = 0;
    config.planes.altitudeMaxFt = CLOCK_PLANE_ALTITUDE_CEILING_FT;
  }
  if (!std::isfinite(config.openMeteoLatitude) ||
      config.openMeteoLatitude < -90.0f || config.openMeteoLatitude > 90.0f ||
      !std::isfinite(config.openMeteoLongitude) ||
      config.openMeteoLongitude < -180.0f || config.openMeteoLongitude > 180.0f) {
    config.openMeteoLatitude = 49.90461f;
    config.openMeteoLongitude = 14.7842f;
  }
  config.secondRingBackgroundColor &= 0xFFFFFF;
  config.secondDotColor &= 0xFFFFFF;
  config.leftSide.color &= 0xFFFFFF;
  config.rightSide.color &= 0xFFFFFF;
  for (ClockOpenMeteoSlotConfig &slot : config.openMeteoSlots) {
    slot.color &= 0xFFFFFF;
  }
  for (ClockTmepSlotConfig &slot : config.tmepSlots) {
    slot.decimals = constrain(slot.decimals, static_cast<uint8_t>(0),
                              static_cast<uint8_t>(2));
    if (slot.sensorId[0] == '\0' || slot.field[0] == '\0' ||
        slot.unit[0] == '\0') {
      // Pozice Open-Meteo si v tomtéž slotu drží počet desetinných míst
      // (ConfigurationWeb i ClockDashboard ho čtou odtud), takže vymazání
      // neúplného TMEP slotu ho nesmí zahodit.
      const uint8_t decimals = slot.decimals;
      slot = ClockTmepSlotConfig{};
      slot.decimals = decimals;
    }
  }
  config.timeColor &= 0xFFFFFF;
  config.dateColor &= 0xFFFFFF;
  config.leftWeatherIconColor &= 0xFFFFFF;
  config.rightWeatherIconColor &= 0xFFFFFF;
  ClockMetricColorScale *scales[] = {
      &config.leftValueColorScale, &config.rightValueColorScale,
      &config.metricAColorScale, &config.metricBColorScale};
  for (ClockMetricColorScale *scale : scales) normalizeColorScale(*scale);
  // Devět slotů obrazovky CLOCK_STYLE_VALUES prochází stejnou kontrolou jako
  // starší pozice. Prázdné entityId slot nevypíná: sloty 0-3 se v režimu
  // Open-Meteo plní z původních pozic, ne z Home Assistantu.
  for (size_t index = 0; index < CLOCK_VALUE_SLOT_COUNT; ++index) {
    ClockValueSlotConfig &slot = clockConfigValueSlot(config, index);
    slot.decimals = constrain(slot.decimals, static_cast<uint8_t>(0),
                              static_cast<uint8_t>(2));
    slot.color &= 0xFFFFFF;
    normalizeColorScale(slot.colorScale);
  }
}
}  // namespace

bool clockConfigRadarAvailable(const ClockConfig &config) {
  // Kompozice ČHMÚ končí na hranicích, takže mimo ČR nemá co ukázat.
  // RainViewer pokrývá celou Evropu, a proto tuhle podmínku obchází - právě
  // kvůli tomu je druhý zdroj v nastavení.
  if (config.radarSource == CLOCK_RADAR_SOURCE_RAINVIEWER) return true;
  return config.openMeteoCountry == CLOCK_LOCATION_COUNTRY_CZECHIA;
}

bool clockConfigWholeCountryRangeAvailable(const ClockConfig &config) {
  // Na zdroji srážek tentokrát nezáleží: pevný střed Česka je stejně mimo
  // obraz i tehdy, když dlaždice RainVieweru pokrývají celou Evropu.
  return config.openMeteoCountry == CLOCK_LOCATION_COUNTRY_CZECHIA;
}

bool clockConfigRssAvailable(const ClockConfig &config) {
  return config.rss.enabled && config.rss.url[0] != '\0';
}

bool clockConfigForecastAvailable(const ClockConfig &config) {
  return config.forecast.enabled;
}

bool clockConfigAgendaPrivateKeyValid(const char *key) {
  if (key == nullptr) return false;
  for (const char *cursor = key; *cursor != '\0'; ++cursor) {
    if (*cursor < 0x20 || *cursor > 0x7E) return false;
  }
  return strlen(key) < CLOCK_AGENDA_PRIVATE_KEY_LENGTH;
}

bool clockConfigAgendaAvailable(const ClockConfig &config) {
  return config.agenda.enabled && config.agenda.url[0] != '\0';
}

bool clockConfigLightningAvailable(const ClockConfig &config) {
  return config.lightning.enabled && config.lightning.url[0] != '\0';
}

bool clockConfigSchoolAvailable(const ClockConfig &config) {
  return config.school.enabled && config.school.url[0] != '\0';
}

bool clockConfigSatellitesAvailable(const ClockConfig &config) {
  return config.satellites.enabled && config.satellites.url[0] != '\0' &&
         (config.satellites.groups & CLOCK_SATELLITE_GROUP_ALL) != 0;
}

bool clockConfigTrafficAvailable(const ClockConfig &config) {
  return config.traffic.enabled && config.traffic.url[0] != '\0';
}

bool clockConfigControlsAvailable(const ClockConfig &config) {
  return config.controls.enabled && config.controls.label[0] != '\0' &&
         config.homeAssistantUrl[0] != '\0' &&
         config.homeAssistantToken[0] != '\0';
}

bool clockConfigFamilyNewsAvailable(const ClockConfig &config) {
  return config.familyNews.enabled && config.familyNews.url[0] != '\0' &&
         (config.familyNews.trees & CLOCK_FAMILY_NEWS_ALL_TREES) != 0;
}

bool clockConfigNightSkyAvailable(const ClockConfig &config) {
  return config.nightSky.enabled && clockConfigSatellitesAvailable(config);
}

bool clockConfigWarningsAvailable(const ClockConfig &config) {
  return config.warnings.enabled && config.warnings.url[0] != '\0' &&
         clockConfigRadarAvailable(config);
}

bool clockConfigUrlHasCredentials(const char *url) {
  if (url == nullptr) return false;
  const char *scheme = strstr(url, "://");
  if (scheme == nullptr) return false;
  // Zavináč se počítá jen v autoritě; v cestě nebo dotazu heslo neznamená.
  for (const char *cursor = scheme + 3; *cursor != '\0'; ++cursor) {
    if (*cursor == '/' || *cursor == '?' || *cursor == '#') return false;
    if (*cursor == '@') return true;
  }
  return false;
}

bool clockConfigSkyAvailable(const ClockConfig &config) {
  return config.sky.enabled;
}

bool clockConfigPlanesAvailable(const ClockConfig &config) {
  // adsb.fi pokrývá celý svět, takže na rozdíl od kompozice ČHMÚ nemá obrazovka
  // žádnou zeměpisnou podmínku - stačí, že ji majitel zapnul.
  return config.planes.enabled;
}

uint8_t clockConfigScreenAt(const ClockConfig &config, uint8_t position) {
  if (position >= CLOCK_SCREEN_ORDER_COUNT) return CLOCK_SCREEN_CLOCK;
  const uint8_t screen = clockConfigScreenOrderSlot(config, position);
  return screen < CLOCK_SCREEN_ORDER_COUNT ? screen : CLOCK_SCREEN_CLOCK;
}

uint8_t clockConfigScreenPosition(const ClockConfig &config, uint8_t screen) {
  for (uint8_t position = 0; position < CLOCK_SCREEN_ORDER_COUNT; ++position) {
    if (clockConfigScreenOrderSlot(config, position) == screen) return position;
  }
  return 0;
}

void clockConfigNormalizeScreenOrder(uint8_t *order) {
  bool seen[CLOCK_SCREEN_ORDER_COUNT] = {};
  uint8_t normalized[CLOCK_SCREEN_ORDER_CAPACITY];
  uint8_t count = 0;
  // Čte se přes celou kapacitu, ne jen přes počet obrazovek: záznam ze staršího
  // schématu má v rezervě nuly a ty by se jinak tvářily jako platný ciferník.
  for (size_t index = 0; index < CLOCK_SCREEN_ORDER_CAPACITY; ++index) {
    const uint8_t screen = order[index];
    if (screen >= CLOCK_SCREEN_ORDER_COUNT || seen[screen]) continue;
    seen[screen] = true;
    normalized[count++] = screen;
  }
  // Co v poli chybělo, se doplní na konec ve výchozím pořadí. Obrazovka bez
  // místa v cyklu by byla nedostupná i gestem.
  for (uint8_t screen = 0; screen < CLOCK_SCREEN_ORDER_COUNT; ++screen) {
    if (!seen[screen]) normalized[count++] = screen;
  }
  while (count < CLOCK_SCREEN_ORDER_CAPACITY) {
    normalized[count++] = CLOCK_SCREEN_ORDER_UNUSED;
  }
  memcpy(order, normalized, sizeof(normalized));
}

void clockConfigNormalizeScreenSchedule(ClockScreenScheduleConfig &schedule) {
  if (schedule.startupScreen >= CLOCK_SCREEN_ORDER_COUNT)
    schedule.startupScreen = CLOCK_SCREEN_CLOCK;
  memset(schedule.reserved, 0, sizeof(schedule.reserved));
  const auto normalizeValue = [](uint8_t &event, int16_t &value) {
    if (event >= CLOCK_SCHEDULE_EVENT_COUNT) {
      event = CLOCK_SCHEDULE_TIME;
      value = 0;
    }
    if (event == CLOCK_SCHEDULE_TIME) {
      value = constrain(value, static_cast<int16_t>(0),
                        static_cast<int16_t>(CLOCK_SCHEDULE_MINUTES_PER_DAY - 1));
    } else {
      value = constrain(value,
                        static_cast<int16_t>(-CLOCK_SCHEDULE_MAX_OFFSET_MINUTES),
                        CLOCK_SCHEDULE_MAX_OFFSET_MINUTES);
    }
  };
  for (ClockScreenScheduleRule &rule : schedule.rules) {
    if (rule.screen >= CLOCK_SCREEN_ORDER_COUNT)
      rule.screen = CLOCK_SCREEN_ORDER_UNUSED;
    rule.reserved = 0;
    normalizeValue(rule.startEvent, rule.startValue);
    normalizeValue(rule.endEvent, rule.endValue);
  }
}

void clockConfigReadScreenOrder(const ClockConfig &config, uint8_t *order) {
  for (size_t index = 0; index < CLOCK_SCREEN_ORDER_CAPACITY; ++index)
    order[index] = clockConfigScreenOrderSlot(config, index);
}

void clockConfigWriteScreenOrder(ClockConfig &config, const uint8_t *order) {
  for (size_t index = 0; index < CLOCK_SCREEN_ORDER_CAPACITY; ++index)
    clockConfigScreenOrderSlot(config, index) = order[index];
}

bool clockAppearanceLoad(ClockAppearanceConfig &appearance,
                         uint32_t defaultMonochromeWeatherIconColor,
                         uint8_t defaultAnalogDateFormat,
                         uint32_t defaultAnalogDateColor) {
  appearance = ClockAppearanceConfig{};
  appearance.monochromeWeatherIconColor =
      defaultMonochromeWeatherIconColor & 0xFFFFFF;
  Preferences preferences;
  if (!preferences.begin(APPEARANCE_NAMESPACE, true, CONFIG_PARTITION))
    return false;
  appearance.style = constrain(
      preferences.getUChar(APPEARANCE_STYLE_KEY, CLOCK_STYLE_DIGITAL),
      static_cast<uint8_t>(CLOCK_STYLE_DIGITAL),
      static_cast<uint8_t>(CLOCK_STYLE_LAST));
  appearance.analogToneColor =
      preferences.getUInt(APPEARANCE_TONE_KEY, 0x00D6FF) & 0xFFFFFF;
  appearance.analogHandToneColor =
      preferences.getUInt(APPEARANCE_HAND_TONE_KEY,
                          appearance.analogToneColor) &
      0xFFFFFF;
  appearance.analogCardinalAccentColor =
      preferences.getUInt(APPEARANCE_ACCENT_COLOR_KEY, 0xFFAB00) &
      0xFFFFFF;
  appearance.analogCardinalAccentsEnabled =
      preferences.getBool(APPEARANCE_ACCENTS_KEY, true);
  appearance.analogOutlineHandsEnabled =
      preferences.getBool(APPEARANCE_OUTLINE_HANDS_KEY, false);
  appearance.analogTintedDialEnabled =
      preferences.getBool(APPEARANCE_TINTED_DIAL_KEY, false);
  appearance.analogTintedHandsEnabled =
      preferences.getBool(APPEARANCE_TINTED_HANDS_KEY, false);
  appearance.analogMonochromeValuesEnabled =
      preferences.getBool(APPEARANCE_MONO_VALUES_KEY, false);
  appearance.analogValuesAboveHandsEnabled =
      preferences.getBool(APPEARANCE_VALUES_ABOVE_KEY, false);
  appearance.analogDateFormat = constrain(
      preferences.getUChar(APPEARANCE_DATE_FORMAT_KEY,
                           defaultAnalogDateFormat),
      static_cast<uint8_t>(CLOCK_DATE_FORMAT_WEEKDAY_DAY_MONTH),
      static_cast<uint8_t>(CLOCK_DATE_FORMAT_DAY_MONTH));
  appearance.analogDateColor =
      preferences.getUInt(APPEARANCE_DATE_COLOR_KEY,
                          defaultAnalogDateColor) &
      0xFFFFFF;
  appearance.monochromeWeatherIconColor =
      preferences.getUInt(APPEARANCE_WEATHER_COLOR_KEY,
                          defaultMonochromeWeatherIconColor) &
      0xFFFFFF;
  preferences.end();
  return true;
}

bool clockAppearanceSave(const ClockAppearanceConfig &appearance) {
  Preferences preferences;
  if (!preferences.begin(APPEARANCE_NAMESPACE, false, CONFIG_PARTITION))
    return false;
  const uint8_t style = constrain(
      appearance.style, static_cast<uint8_t>(CLOCK_STYLE_DIGITAL),
      static_cast<uint8_t>(CLOCK_STYLE_LAST));
  const bool styleSaved =
      preferences.putUChar(APPEARANCE_STYLE_KEY, style) == sizeof(style);
  const bool toneSaved =
      preferences.putUInt(APPEARANCE_TONE_KEY,
                          appearance.analogToneColor & 0xFFFFFF) ==
      sizeof(uint32_t);
  const bool handToneSaved =
      preferences.putUInt(APPEARANCE_HAND_TONE_KEY,
                          appearance.analogHandToneColor & 0xFFFFFF) ==
      sizeof(uint32_t);
  const bool accentColorSaved =
      preferences.putUInt(APPEARANCE_ACCENT_COLOR_KEY,
                          appearance.analogCardinalAccentColor & 0xFFFFFF) ==
      sizeof(uint32_t);
  const bool accentsSaved =
      preferences.putBool(APPEARANCE_ACCENTS_KEY,
                          appearance.analogCardinalAccentsEnabled) ==
      sizeof(bool);
  const bool outlineHandsSaved =
      preferences.putBool(APPEARANCE_OUTLINE_HANDS_KEY,
                          appearance.analogOutlineHandsEnabled) ==
      sizeof(bool);
  const bool tintedDialSaved =
      preferences.putBool(APPEARANCE_TINTED_DIAL_KEY,
                          appearance.analogTintedDialEnabled) == sizeof(bool);
  const bool tintedHandsSaved =
      preferences.putBool(APPEARANCE_TINTED_HANDS_KEY,
                          appearance.analogTintedHandsEnabled) == sizeof(bool);
  const bool monoValuesSaved =
      preferences.putBool(APPEARANCE_MONO_VALUES_KEY,
                          appearance.analogMonochromeValuesEnabled) ==
      sizeof(bool);
  const bool valuesAboveSaved =
      preferences.putBool(APPEARANCE_VALUES_ABOVE_KEY,
                          appearance.analogValuesAboveHandsEnabled) ==
      sizeof(bool);
  const uint8_t dateFormat = constrain(
      appearance.analogDateFormat,
      static_cast<uint8_t>(CLOCK_DATE_FORMAT_WEEKDAY_DAY_MONTH),
      static_cast<uint8_t>(CLOCK_DATE_FORMAT_DAY_MONTH));
  const bool dateFormatSaved =
      preferences.putUChar(APPEARANCE_DATE_FORMAT_KEY, dateFormat) ==
      sizeof(dateFormat);
  const bool dateColorSaved =
      preferences.putUInt(APPEARANCE_DATE_COLOR_KEY,
                          appearance.analogDateColor & 0xFFFFFF) ==
      sizeof(uint32_t);
  const bool weatherColorSaved =
      preferences.putUInt(APPEARANCE_WEATHER_COLOR_KEY,
                          appearance.monochromeWeatherIconColor & 0xFFFFFF) ==
      sizeof(uint32_t);
  preferences.end();
  return styleSaved && toneSaved && handToneSaved && accentColorSaved &&
         accentsSaved && outlineHandsSaved && tintedDialSaved &&
         tintedHandsSaved && monoValuesSaved &&
         valuesAboveSaved && dateFormatSaved && dateColorSaved &&
         weatherColorSaved;
}

void clockConfigCopy(char *destination, size_t destinationSize,
                     const String &value) {
  clockConfigCopy(destination, destinationSize, value.c_str());
}

void clockConfigCopy(char *destination, size_t destinationSize,
                     const char *value) {
  if (destinationSize == 0) return;
  strlcpy(destination, value == nullptr ? "" : value, destinationSize);
}

void clockConfigApplyDefaults(ClockConfig &config) {
  config = ClockConfig{};
  applyOpenMeteoDefaults(config);
  clockConfigCopy(config.leftSide.name, sizeof(config.leftSide.name), "VENKU");
  clockConfigCopy(config.leftSide.icon, sizeof(config.leftSide.icon), "weather");
  config.leftSide.color = 0x4CCBEC;
  clockConfigCopy(config.rightSide.name, sizeof(config.rightSide.name),
                  "MÍSTNOST");
  clockConfigCopy(config.rightSide.icon, sizeof(config.rightSide.icon), "home");
  config.rightSide.color = 0xFFB843;
  config.metricA.custom = false;
  clockConfigCopy(config.metricA.preset, sizeof(config.metricA.preset), "co2");
  clockConfigCopy(config.metricA.name, sizeof(config.metricA.name), "CO₂");
  clockConfigCopy(config.metricA.suffix, sizeof(config.metricA.suffix), "ppm");
  config.metricA.decimals = 0;

  config.metricB.custom = false;
  clockConfigCopy(config.metricB.preset, sizeof(config.metricB.preset),
                  "humidity");
  clockConfigCopy(config.metricB.name, sizeof(config.metricB.name), "VLHKOST");
  clockConfigCopy(config.metricB.suffix, sizeof(config.metricB.suffix), "%");
  config.metricB.decimals = 0;
  config.metricAColorScale = ClockMetricColorScale{};
  config.metricAColorScale.points[0] = {0.0f, 0x65C744};
  config.metricBColorScale = ClockMetricColorScale{};
  config.metricBColorScale.points[0] = {0.0f, 0xFFB843};
  applyLegacySideValueDefaults(config);
  // Výchozí pořadí končí prázdným druhým blokem; teprve normalizace do něj
  // doplní obrazovky, které se do prvního nevešly.
  uint8_t screenOrder[CLOCK_SCREEN_ORDER_CAPACITY];
  clockConfigReadScreenOrder(config, screenOrder);
  clockConfigNormalizeScreenOrder(screenOrder);
  clockConfigWriteScreenOrder(config, screenOrder);
}

// Záznam i s konfigurací má přes 8 kB. Jako statická proměnná by ležel v .bss
// interní RAM, a to dvakrát - pro načtení i pro uložení - a ubíral by TLS
// stejně jako dřívější statické kopie ClockConfig. Patří proto do PSRAM.
ConfigRecord &allocateConfigRecord() {
  void *memory = heap_caps_malloc(sizeof(ConfigRecord),
                                  MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (memory == nullptr) memory = malloc(sizeof(ConfigRecord));
  return *new (memory) ConfigRecord();
}

ClockConfig &clockConfigAllocate() {
  void *memory = heap_caps_malloc(sizeof(ClockConfig),
                                  MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  // Bez osazené PSRAM je interní RAM jediná možnost. Kopie v interní RAM je
  // pořád lepší než pád při startu, jen se tím vrací původní tlak na paměť.
  if (memory == nullptr) memory = malloc(sizeof(ClockConfig));
  return *new (memory) ClockConfig();
}

bool clockConfigBegin() {
  return nvs_flash_init_partition(CONFIG_PARTITION) == ESP_OK;
}

struct ConfigRecordV38 {
  uint32_t magic;
  uint32_t schemaVersion;
  uint8_t config[offsetof(ClockConfig, secondPageSlots)];
  uint32_t checksum;
};
static_assert(offsetof(ClockConfig, secondPageSlots) == 6088,
              "Preserve the complete schema 38 record, including padding.");

struct ConfigRecordV39 {
  uint32_t magic;
  uint32_t schemaVersion;
  uint8_t config[offsetof(ClockConfig, planesMapLabel)];
  uint32_t checksum;
};
static_assert(offsetof(ClockConfig, planesMapLabel) == 8716,
              "Preserve the complete schema 39 record, including padding.");

struct ConfigRecordV40 {
  uint32_t magic;
  uint32_t schemaVersion;
  uint8_t config[CLOCK_CONFIG_SCHEMA_40_SIZE];
  uint32_t checksum;
};

struct ConfigRecordV59 {
  uint32_t magic;
  uint32_t schemaVersion;
  uint8_t config[CLOCK_CONFIG_SCHEMA_59_SIZE];
  uint32_t checksum;
};

struct ConfigRecordV58 {
  uint32_t magic;
  uint32_t schemaVersion;
  uint8_t config[CLOCK_CONFIG_SCHEMA_58_SIZE];
  uint32_t checksum;
};

struct ConfigRecordV57 {
  uint32_t magic;
  uint32_t schemaVersion;
  uint8_t config[CLOCK_CONFIG_SCHEMA_57_SIZE];
  uint32_t checksum;
};

struct ConfigRecordV56 {
  uint32_t magic;
  uint32_t schemaVersion;
  uint8_t config[CLOCK_CONFIG_SCHEMA_56_SIZE];
  uint32_t checksum;
};

struct ConfigRecordV55 {
  uint32_t magic;
  uint32_t schemaVersion;
  uint8_t config[CLOCK_CONFIG_SCHEMA_55_SIZE];
  uint32_t checksum;
};

struct ConfigRecordV54 {
  uint32_t magic;
  uint32_t schemaVersion;
  uint8_t config[CLOCK_CONFIG_SCHEMA_54_SIZE];
  uint32_t checksum;
};

struct ConfigRecordV53 {
  uint32_t magic;
  uint32_t schemaVersion;
  uint8_t config[CLOCK_CONFIG_SCHEMA_53_SIZE];
  uint32_t checksum;
};

struct ConfigRecordV52 {
  uint32_t magic;
  uint32_t schemaVersion;
  uint8_t config[CLOCK_CONFIG_SCHEMA_52_SIZE];
  uint32_t checksum;
};

struct ConfigRecordV51 {
  uint32_t magic;
  uint32_t schemaVersion;
  uint8_t config[CLOCK_CONFIG_SCHEMA_51_SIZE];
  uint32_t checksum;
};

struct ConfigRecordV50 {
  uint32_t magic;
  uint32_t schemaVersion;
  uint8_t config[CLOCK_CONFIG_SCHEMA_50_SIZE];
  uint32_t checksum;
};

struct ConfigRecordV49 {
  uint32_t magic;
  uint32_t schemaVersion;
  uint8_t config[CLOCK_CONFIG_SCHEMA_49_SIZE];
  uint32_t checksum;
};

struct ConfigRecordV46 {
  uint32_t magic;
  uint32_t schemaVersion;
  uint8_t config[CLOCK_CONFIG_SCHEMA_46_SIZE];
  uint32_t checksum;
};

struct ConfigRecordV45 {
  uint32_t magic;
  uint32_t schemaVersion;
  uint8_t config[CLOCK_CONFIG_SCHEMA_45_SIZE];
  uint32_t checksum;
};

struct ConfigRecordV44 {
  uint32_t magic;
  uint32_t schemaVersion;
  uint8_t config[CLOCK_CONFIG_SCHEMA_44_SIZE];
  uint32_t checksum;
};

// Schémata 42 a 43 mají stejnou velikost a liší se jen číslem schématu.
struct ConfigRecordV43 {
  uint32_t magic;
  uint32_t schemaVersion;
  uint8_t config[CLOCK_CONFIG_SCHEMA_43_SIZE];
  uint32_t checksum;
};

struct ConfigRecordV41 {
  uint32_t magic;
  uint32_t schemaVersion;
  uint8_t config[CLOCK_CONFIG_SCHEMA_41_SIZE];
  uint32_t checksum;
};

namespace {

enum class ConfigRecordDecode { Invalid, Current, Migrated };

bool supportedRecordSize(size_t storedSize) {
  return storedSize == sizeof(ConfigRecord) ||
         storedSize == sizeof(ConfigRecordV59) ||
         storedSize == sizeof(ConfigRecordV58) ||
         storedSize == sizeof(ConfigRecordV57) ||
         storedSize == sizeof(ConfigRecordV56) ||
         storedSize == sizeof(ConfigRecordV55) ||
         storedSize == sizeof(ConfigRecordV54) ||
         storedSize == sizeof(ConfigRecordV53) ||
         storedSize == sizeof(ConfigRecordV52) ||
         storedSize == sizeof(ConfigRecordV51) ||
         storedSize == sizeof(ConfigRecordV50) ||
         storedSize == sizeof(ConfigRecordV49) ||
         storedSize == sizeof(ConfigRecordV46) ||
         storedSize == sizeof(ConfigRecordV45) ||
         storedSize == sizeof(ConfigRecordV44) ||
         storedSize == sizeof(ConfigRecordV43) ||
         storedSize == sizeof(ConfigRecordV41) ||
         storedSize == sizeof(ConfigRecordV40) ||
         storedSize == sizeof(ConfigRecordV39) ||
         storedSize == sizeof(ConfigRecordV38) ||
         storedSize == sizeof(ConfigRecordV37) ||
         storedSize == sizeof(ConfigRecordV36) ||
         storedSize == sizeof(ConfigRecordV35) ||
         storedSize == sizeof(ConfigRecordV34) ||
         storedSize == sizeof(ConfigRecordV33) ||
         storedSize == sizeof(ConfigRecordV32) ||
         storedSize == sizeof(ConfigRecordV31) ||
         storedSize == sizeof(ConfigRecordV30) ||
         storedSize == sizeof(ConfigRecordV29) ||
         storedSize == sizeof(ConfigRecordV28) ||
         storedSize == sizeof(ConfigRecordV27) ||
         storedSize == sizeof(ConfigRecordV26) ||
         storedSize == sizeof(ConfigRecordV155);
}

// Rozebere záznam ve tvaru, v jakém leží v NVS, včetně všech starších schémat.
// Totéž potřebuje načtení z paměti i obnova ze zálohy, takže migrace žije na
// jediném místě. `config` musí na vstupu nést výchozí hodnoty: migrace starších
// schémat na ně spoléhají u všeho, co tehdy ještě neexistovalo.
ConfigRecordDecode decodeConfigRecord(const ConfigRecord &record,
                                      size_t storedSize, bool readComplete,
                                      ClockConfig &config) {
  const bool currentRecord =
      readComplete && storedSize == sizeof(record) &&
      record.magic == CONFIG_MAGIC &&
      record.schemaVersion == CLOCK_CONFIG_SCHEMA_VERSION &&
      record.config.schemaVersion == CLOCK_CONFIG_SCHEMA_VERSION &&
      record.checksum == configChecksum(record.config);
  if (currentRecord) {
    config = record.config;
    normalizeConfig(config);
    return ConfigRecordDecode::Current;
  }

  // Schéma 59 je přesnou předponou schématu 60; novinky z rodokmenu si po
  // zkopírování podrží výchozí hodnoty, tedy vypnuté a bez adresy.
  const ConfigRecordV59 &legacyV59 =
      *reinterpret_cast<const ConfigRecordV59 *>(&record);
  uint32_t embeddedSchemaV59 = 0;
  if (readComplete && storedSize == sizeof(legacyV59))
    memcpy(&embeddedSchemaV59, legacyV59.config, sizeof(embeddedSchemaV59));
  if (readComplete && storedSize == sizeof(legacyV59) &&
      legacyV59.magic == CONFIG_MAGIC && legacyV59.schemaVersion == 59 &&
      embeddedSchemaV59 == 59 &&
      legacyV59.checksum ==
          bytesChecksum(legacyV59.config, sizeof(legacyV59.config))) {
    memcpy(&config, legacyV59.config, sizeof(legacyV59.config));
    config.schemaVersion = CLOCK_CONFIG_SCHEMA_VERSION;
    normalizeConfig(config);
    return ConfigRecordDecode::Migrated;
  }

  // Schéma 58 je přesnou předponou schématu 59; ciferníky si po zkopírování
  // podrží výchozí hodnoty (retro LCD se vybírá jen stylem, prstenec je
  // vypnutý), takže hodiny po aktualizaci vypadají stejně.
  const ConfigRecordV58 &legacyV58 =
      *reinterpret_cast<const ConfigRecordV58 *>(&record);
  uint32_t embeddedSchemaV58 = 0;
  if (readComplete && storedSize == sizeof(legacyV58))
    memcpy(&embeddedSchemaV58, legacyV58.config, sizeof(embeddedSchemaV58));
  if (readComplete && storedSize == sizeof(legacyV58) &&
      legacyV58.magic == CONFIG_MAGIC && legacyV58.schemaVersion == 58 &&
      embeddedSchemaV58 == 58 &&
      legacyV58.checksum ==
          bytesChecksum(legacyV58.config, sizeof(legacyV58.config))) {
    memcpy(&config, legacyV58.config, sizeof(legacyV58.config));
    config.schemaVersion = CLOCK_CONFIG_SCHEMA_VERSION;
    normalizeConfig(config);
    return ConfigRecordDecode::Migrated;
  }

  // Schéma 57 je přesnou předponou schématu 58 (a tím i 59); další volby
  // displeje i ciferníky si po zkopírování podrží výchozí hodnoty (zhasnutí
  // v noci vypnuté, 30 s; prstenec vypnutý).
  const ConfigRecordV57 &legacyV57 =
      *reinterpret_cast<const ConfigRecordV57 *>(&record);
  uint32_t embeddedSchemaV57 = 0;
  if (readComplete && storedSize == sizeof(legacyV57))
    memcpy(&embeddedSchemaV57, legacyV57.config, sizeof(embeddedSchemaV57));
  if (readComplete && storedSize == sizeof(legacyV57) &&
      legacyV57.magic == CONFIG_MAGIC && legacyV57.schemaVersion == 57 &&
      embeddedSchemaV57 == 57 &&
      legacyV57.checksum ==
          bytesChecksum(legacyV57.config, sizeof(legacyV57.config))) {
    memcpy(&config, legacyV57.config, sizeof(legacyV57.config));
    config.schemaVersion = CLOCK_CONFIG_SCHEMA_VERSION;
    normalizeConfig(config);
    return ConfigRecordDecode::Migrated;
  }

  // Schéma 56 je přesnou předponou schématu 57; další volby letadel si po
  // zkopírování podrží výchozí hodnoty (meteosondy zapnuté).
  const ConfigRecordV56 &legacyV56 =
      *reinterpret_cast<const ConfigRecordV56 *>(&record);
  uint32_t embeddedSchemaV56 = 0;
  if (readComplete && storedSize == sizeof(legacyV56))
    memcpy(&embeddedSchemaV56, legacyV56.config, sizeof(embeddedSchemaV56));
  if (readComplete && storedSize == sizeof(legacyV56) &&
      legacyV56.magic == CONFIG_MAGIC && legacyV56.schemaVersion == 56 &&
      embeddedSchemaV56 == 56 &&
      legacyV56.checksum ==
          bytesChecksum(legacyV56.config, sizeof(legacyV56.config))) {
    memcpy(&config, legacyV56.config, sizeof(legacyV56.config));
    config.schemaVersion = CLOCK_CONFIG_SCHEMA_VERSION;
    normalizeConfig(config);
    return ConfigRecordDecode::Migrated;
  }

  // Schéma 55 je přesnou předponou schématu 56; Ovládání si po zkopírování
  // bajtů podrží výchozí hodnoty (vypnuté, štítek "hodiny") a normalizace ho
  // pošle na konec pořadí obrazovek.
  const ConfigRecordV55 &legacyV55 =
      *reinterpret_cast<const ConfigRecordV55 *>(&record);
  uint32_t embeddedSchemaV55 = 0;
  if (readComplete && storedSize == sizeof(legacyV55))
    memcpy(&embeddedSchemaV55, legacyV55.config, sizeof(embeddedSchemaV55));
  if (readComplete && storedSize == sizeof(legacyV55) &&
      legacyV55.magic == CONFIG_MAGIC && legacyV55.schemaVersion == 55 &&
      embeddedSchemaV55 == 55 &&
      legacyV55.checksum ==
          bytesChecksum(legacyV55.config, sizeof(legacyV55.config))) {
    memcpy(&config, legacyV55.config, sizeof(legacyV55.config));
    config.schemaVersion = CLOCK_CONFIG_SCHEMA_VERSION;
    normalizeConfig(config);
    return ConfigRecordDecode::Migrated;
  }

  // Schéma 54 je přesnou předponou schématu 55; entity baterií zůstanou po
  // zkopírování bajtů prázdné, takže se nic nestahuje ani nekreslí.
  const ConfigRecordV54 &legacyV54 =
      *reinterpret_cast<const ConfigRecordV54 *>(&record);
  uint32_t embeddedSchemaV54 = 0;
  if (readComplete && storedSize == sizeof(legacyV54))
    memcpy(&embeddedSchemaV54, legacyV54.config, sizeof(embeddedSchemaV54));
  if (readComplete && storedSize == sizeof(legacyV54) &&
      legacyV54.magic == CONFIG_MAGIC && legacyV54.schemaVersion == 54 &&
      embeddedSchemaV54 == 54 &&
      legacyV54.checksum ==
          bytesChecksum(legacyV54.config, sizeof(legacyV54.config))) {
    memcpy(&config, legacyV54.config, sizeof(legacyV54.config));
    config.schemaVersion = CLOCK_CONFIG_SCHEMA_VERSION;
    normalizeConfig(config);
    return ConfigRecordDecode::Migrated;
  }

  // Schéma 53 je přesnou předponou schématu 54; doprava si po zkopírování
  // bajtů podrží výchozí hodnoty, tedy vypnutou bez adresy, a normalizace ji
  // pošle na konec pořadí obrazovek.
  const ConfigRecordV53 &legacyV53 =
      *reinterpret_cast<const ConfigRecordV53 *>(&record);
  uint32_t embeddedSchemaV53 = 0;
  if (readComplete && storedSize == sizeof(legacyV53))
    memcpy(&embeddedSchemaV53, legacyV53.config, sizeof(embeddedSchemaV53));
  if (readComplete && storedSize == sizeof(legacyV53) &&
      legacyV53.magic == CONFIG_MAGIC && legacyV53.schemaVersion == 53 &&
      embeddedSchemaV53 == 53 &&
      legacyV53.checksum ==
          bytesChecksum(legacyV53.config, sizeof(legacyV53.config))) {
    memcpy(&config, legacyV53.config, sizeof(legacyV53.config));
    config.schemaVersion = CLOCK_CONFIG_SCHEMA_VERSION;
    normalizeConfig(config);
    return ConfigRecordDecode::Migrated;
  }

  // Schéma 52 je přesnou předponou schématu 53; adresa naměřené historie
  // zůstane po zkopírování bajtů prázdná, graf tedy kreslí model.
  const ConfigRecordV52 &legacyV52 =
      *reinterpret_cast<const ConfigRecordV52 *>(&record);
  uint32_t embeddedSchemaV52 = 0;
  if (readComplete && storedSize == sizeof(legacyV52))
    memcpy(&embeddedSchemaV52, legacyV52.config, sizeof(embeddedSchemaV52));
  if (readComplete && storedSize == sizeof(legacyV52) &&
      legacyV52.magic == CONFIG_MAGIC && legacyV52.schemaVersion == 52 &&
      embeddedSchemaV52 == 52 &&
      legacyV52.checksum ==
          bytesChecksum(legacyV52.config, sizeof(legacyV52.config))) {
    memcpy(&config, legacyV52.config, sizeof(legacyV52.config));
    config.schemaVersion = CLOCK_CONFIG_SCHEMA_VERSION;
    normalizeConfig(config);
    return ConfigRecordDecode::Migrated;
  }

  // Schéma 51 je přesnou předponou schématu 52; přepnutí na radar si po
  // zkopírování bajtů podrží výchozí hodnoty, tedy blesky nepřepínají.
  const ConfigRecordV51 &legacyV51 =
      *reinterpret_cast<const ConfigRecordV51 *>(&record);
  uint32_t embeddedSchemaV51 = 0;
  if (readComplete && storedSize == sizeof(legacyV51))
    memcpy(&embeddedSchemaV51, legacyV51.config, sizeof(embeddedSchemaV51));
  if (readComplete && storedSize == sizeof(legacyV51) &&
      legacyV51.magic == CONFIG_MAGIC && legacyV51.schemaVersion == 51 &&
      embeddedSchemaV51 == 51 &&
      legacyV51.checksum ==
          bytesChecksum(legacyV51.config, sizeof(legacyV51.config))) {
    memcpy(&config, legacyV51.config, sizeof(legacyV51.config));
    config.schemaVersion = CLOCK_CONFIG_SCHEMA_VERSION;
    normalizeConfig(config);
    return ConfigRecordDecode::Migrated;
  }

  // Schéma 50 je přesnou předponou schématu 51; upozornění na telefon si po
  // zkopírování bajtů podrží výchozí hodnoty, tedy vypnutá a bez adresy.
  const ConfigRecordV50 &legacyV50 =
      *reinterpret_cast<const ConfigRecordV50 *>(&record);
  uint32_t embeddedSchemaV50 = 0;
  if (readComplete && storedSize == sizeof(legacyV50))
    memcpy(&embeddedSchemaV50, legacyV50.config, sizeof(embeddedSchemaV50));
  if (readComplete && storedSize == sizeof(legacyV50) &&
      legacyV50.magic == CONFIG_MAGIC && legacyV50.schemaVersion == 50 &&
      embeddedSchemaV50 == 50 &&
      legacyV50.checksum ==
          bytesChecksum(legacyV50.config, sizeof(legacyV50.config))) {
    memcpy(&config, legacyV50.config, sizeof(legacyV50.config));
    config.schemaVersion = CLOCK_CONFIG_SCHEMA_VERSION;
    normalizeConfig(config);
    return ConfigRecordDecode::Migrated;
  }

  // Schéma 49 je přesnou předponou schématu 50; výstrahy i noční obloha si po
  // zkopírování bajtů podrží výchozí hodnoty, tedy vypnuté a bez adresy.
  // Schémata 47 a 48 mají stejnou velikost jako 49 a liší se jen tím, co bylo
  // ve dvou bajtech: u 47 leží hodina přepnutí obědů v koncové výplni školy,
  // jejíž obsah je nejistý, takže se nastaví natvrdo na výchozí hodnotu
  // (stejně jako kdysi vypínač srážek u schématu 42). Bit SATGUS byl do
  // schématu 48 vždycky nula, takže se domácí družice při migraci zapne.
  const ConfigRecordV49 &legacyV49 =
      *reinterpret_cast<const ConfigRecordV49 *>(&record);
  uint32_t embeddedSchemaV49 = 0;
  if (readComplete && storedSize == sizeof(legacyV49))
    memcpy(&embeddedSchemaV49, legacyV49.config, sizeof(embeddedSchemaV49));
  if (readComplete && storedSize == sizeof(legacyV49) &&
      legacyV49.magic == CONFIG_MAGIC &&
      (legacyV49.schemaVersion == 47 || legacyV49.schemaVersion == 48 ||
       legacyV49.schemaVersion == 49) &&
      embeddedSchemaV49 == legacyV49.schemaVersion &&
      legacyV49.checksum ==
          bytesChecksum(legacyV49.config, sizeof(legacyV49.config))) {
    memcpy(&config, legacyV49.config, sizeof(legacyV49.config));
    if (legacyV49.schemaVersion == 47)
      config.school.mealNextDayHour = ClockSchoolConfig{}.mealNextDayHour;
    if (legacyV49.schemaVersion < 49)
      config.satellites.groups |= CLOCK_SATELLITE_GROUP_SATGUS;
    config.schemaVersion = CLOCK_CONFIG_SCHEMA_VERSION;
    normalizeConfig(config);
    return ConfigRecordDecode::Migrated;
  }

  // Schéma 46 je přesnou předponou schématu 47; upozornění na déšť si po
  // zkopírování bajtů podrží výchozí hodnoty, tedy vypnuté a bez adresy.
  const ConfigRecordV46 &legacyV46 =
      *reinterpret_cast<const ConfigRecordV46 *>(&record);
  uint32_t embeddedSchemaV46 = 0;
  if (readComplete && storedSize == sizeof(legacyV46))
    memcpy(&embeddedSchemaV46, legacyV46.config, sizeof(embeddedSchemaV46));
  if (readComplete && storedSize == sizeof(legacyV46) &&
      legacyV46.magic == CONFIG_MAGIC && legacyV46.schemaVersion == 46 &&
      embeddedSchemaV46 == 46 &&
      legacyV46.checksum ==
          bytesChecksum(legacyV46.config, sizeof(legacyV46.config))) {
    memcpy(&config, legacyV46.config, sizeof(legacyV46.config));
    // Družice ve zkopírovaných bajtech bit SATGUS nemají, viz schéma 49.
    config.satellites.groups |= CLOCK_SATELLITE_GROUP_SATGUS;
    config.schemaVersion = CLOCK_CONFIG_SCHEMA_VERSION;
    normalizeConfig(config);
    return ConfigRecordDecode::Migrated;
  }

  // Schéma 45 je přesnou předponou schématu 46; výchozí obrazovka a plán si po
  // zkopírování bajtů podrží výchozí hodnoty: ciferník a vypnutá pravidla.
  const ConfigRecordV45 &legacyV45 =
      *reinterpret_cast<const ConfigRecordV45 *>(&record);
  uint32_t embeddedSchemaV45 = 0;
  if (readComplete && storedSize == sizeof(legacyV45))
    memcpy(&embeddedSchemaV45, legacyV45.config, sizeof(embeddedSchemaV45));
  if (readComplete && storedSize == sizeof(legacyV45) &&
      legacyV45.magic == CONFIG_MAGIC && legacyV45.schemaVersion == 45 &&
      embeddedSchemaV45 == 45 &&
      legacyV45.checksum ==
          bytesChecksum(legacyV45.config, sizeof(legacyV45.config))) {
    memcpy(&config, legacyV45.config, sizeof(legacyV45.config));
    // Družice ve zkopírovaných bajtech bit SATGUS nemají, viz schéma 49.
    config.satellites.groups |= CLOCK_SATELLITE_GROUP_SATGUS;
    config.schemaVersion = CLOCK_CONFIG_SCHEMA_VERSION;
    normalizeConfig(config);
    return ConfigRecordDecode::Migrated;
  }

  // Starší záznam druhý blok pořadí obrazovek nemá. Výchozí hodnoty v něm už
  // nesou družice, a ty by při normalizaci předběhly obrazovky, které
  // v záznamu chybějí také - u schématu 36 agendu, Slunce i školu. Prázdný
  // blok nechá normalizaci doplnit všechny chybějící ve výchozím pořadí.
  memset(config.screenOrderTail, CLOCK_SCREEN_ORDER_UNUSED,
         sizeof(config.screenOrderTail));

  // Schéma 44 je přesnou předponou schématu 45; družice si po zkopírování bajtů
  // podrží výchozí hodnoty, tedy vypnuté bez adresy, a normalizace je pošle na
  // konec pořadí obrazovek.
  const ConfigRecordV44 &legacyV44 =
      *reinterpret_cast<const ConfigRecordV44 *>(&record);
  uint32_t embeddedSchemaV44 = 0;
  if (readComplete && storedSize == sizeof(legacyV44))
    memcpy(&embeddedSchemaV44, legacyV44.config, sizeof(embeddedSchemaV44));
  if (readComplete && storedSize == sizeof(legacyV44) &&
      legacyV44.magic == CONFIG_MAGIC && legacyV44.schemaVersion == 44 &&
      embeddedSchemaV44 == 44 &&
      legacyV44.checksum ==
          bytesChecksum(legacyV44.config, sizeof(legacyV44.config))) {
    memcpy(&config, legacyV44.config, sizeof(legacyV44.config));
    config.schemaVersion = CLOCK_CONFIG_SCHEMA_VERSION;
    normalizeConfig(config);
    return ConfigRecordDecode::Migrated;
  }

  // Schéma 43 je přesnou předponou schématu 44; obrazovka Škola si po
  // zkopírování bajtů podrží výchozí hodnoty, tedy vypnutou bez adresy.
  // Schéma 42 má stejnou velikost jako 43: vypínač srážek leží v jeho koncové
  // výplni. Obsah výplně je nejistý, proto se u 42 vypínač nastaví natvrdo.
  const ConfigRecordV43 &legacyV43 =
      *reinterpret_cast<const ConfigRecordV43 *>(&record);
  uint32_t embeddedSchemaV43 = 0;
  if (readComplete && storedSize == sizeof(legacyV43))
    memcpy(&embeddedSchemaV43, legacyV43.config, sizeof(embeddedSchemaV43));
  if (readComplete && storedSize == sizeof(legacyV43) &&
      legacyV43.magic == CONFIG_MAGIC &&
      (legacyV43.schemaVersion == 42 || legacyV43.schemaVersion == 43) &&
      embeddedSchemaV43 == legacyV43.schemaVersion &&
      legacyV43.checksum ==
          bytesChecksum(legacyV43.config, sizeof(legacyV43.config))) {
    memcpy(&config, legacyV43.config, sizeof(legacyV43.config));
    if (legacyV43.schemaVersion == 42) config.radarPrecipitation = true;
    config.schemaVersion = CLOCK_CONFIG_SCHEMA_VERSION;
    normalizeConfig(config);
    return ConfigRecordDecode::Migrated;
  }

  // Schéma 41 je přesnou předponou schématu 42; blesky i obrazovka Slunce
  // a Měsíce si po zkopírování bajtů podrží výchozí hodnoty, tedy vypnuté
  // a bez adresy serveru.
  const ConfigRecordV41 &legacyV41 =
      *reinterpret_cast<const ConfigRecordV41 *>(&record);
  uint32_t embeddedSchemaV41 = 0;
  if (readComplete && storedSize == sizeof(legacyV41))
    memcpy(&embeddedSchemaV41, legacyV41.config, sizeof(embeddedSchemaV41));
  if (readComplete && storedSize == sizeof(legacyV41) &&
      legacyV41.magic == CONFIG_MAGIC && legacyV41.schemaVersion == 41 &&
      embeddedSchemaV41 == 41 &&
      legacyV41.checksum == bytesChecksum(legacyV41.config, sizeof(legacyV41.config))) {
    memcpy(&config, legacyV41.config, sizeof(legacyV41.config));
    config.schemaVersion = CLOCK_CONFIG_SCHEMA_VERSION;
    normalizeConfig(config);
    return ConfigRecordDecode::Migrated;
  }

  // Schéma 40 je přesnou předponou schématu 41; výběr kalendářů agendy si po
  // zkopírování bajtů podrží výchozí hodnoty, tedy nic schovaného a žádné
  // heslo k soukromým kalendářům.
  const ConfigRecordV40 &legacyV40 =
      *reinterpret_cast<const ConfigRecordV40 *>(&record);
  uint32_t embeddedSchemaV40 = 0;
  if (readComplete && storedSize == sizeof(legacyV40))
    memcpy(&embeddedSchemaV40, legacyV40.config, sizeof(embeddedSchemaV40));
  if (readComplete && storedSize == sizeof(legacyV40) &&
      legacyV40.magic == CONFIG_MAGIC && legacyV40.schemaVersion == 40 &&
      embeddedSchemaV40 == 40 &&
      legacyV40.checksum == bytesChecksum(legacyV40.config, sizeof(legacyV40.config))) {
    memcpy(&config, legacyV40.config, sizeof(legacyV40.config));
    config.schemaVersion = CLOCK_CONFIG_SCHEMA_VERSION;
    normalizeConfig(config);
    return ConfigRecordDecode::Migrated;
  }

  // Schéma 39 je přesnou předponou schématu 40; popisek letadel si po
  // zkopírování bajtů podrží výchozí název typu.
  const ConfigRecordV39 &legacyV39 =
      *reinterpret_cast<const ConfigRecordV39 *>(&record);
  uint32_t embeddedSchemaV39 = 0;
  if (readComplete && storedSize == sizeof(legacyV39))
    memcpy(&embeddedSchemaV39, legacyV39.config, sizeof(embeddedSchemaV39));
  if (readComplete && storedSize == sizeof(legacyV39) &&
      legacyV39.magic == CONFIG_MAGIC && legacyV39.schemaVersion == 39 &&
      embeddedSchemaV39 == 39 &&
      legacyV39.checksum == bytesChecksum(legacyV39.config, sizeof(legacyV39.config))) {
    memcpy(&config, legacyV39.config, sizeof(legacyV39.config));
    config.schemaVersion = CLOCK_CONFIG_SCHEMA_VERSION;
    normalizeConfig(config);
    return ConfigRecordDecode::Migrated;
  }

  const ConfigRecordV38 &legacyV38 =
      *reinterpret_cast<const ConfigRecordV38 *>(&record);
  uint32_t embeddedSchemaV38 = 0;
  if (readComplete && storedSize == sizeof(legacyV38))
    memcpy(&embeddedSchemaV38, legacyV38.config, sizeof(embeddedSchemaV38));
  if (readComplete && storedSize == sizeof(legacyV38) &&
      legacyV38.magic == CONFIG_MAGIC && legacyV38.schemaVersion == 38 &&
      embeddedSchemaV38 == 38 &&
      legacyV38.checksum == bytesChecksum(legacyV38.config, sizeof(legacyV38.config))) {
    memcpy(&config, legacyV38.config, sizeof(legacyV38.config));
    config.schemaVersion = CLOCK_CONFIG_SCHEMA_VERSION;
    normalizeConfig(config);
    return ConfigRecordDecode::Migrated;
  }

  // Schéma 37 je přesnou předponou schématu 38; adresa zdroje letadel zůstane
  // po zkopírování bajtů prázdná, tedy taková, jaká přijde z
  // clockConfigApplyDefaults(). Radar se proto po povýšení firmwaru dál ptá
  // adsb.fi přímo a nezačne sám od sebe chodit na cizí server.
  const ConfigRecordV37 &legacyV37 =
      *reinterpret_cast<const ConfigRecordV37 *>(&record);
  uint32_t embeddedSchemaV37 = 0;
  if (readComplete && storedSize == sizeof(legacyV37)) {
    memcpy(&embeddedSchemaV37, legacyV37.config, sizeof(embeddedSchemaV37));
  }
  const bool validSchema37Record =
      readComplete && storedSize == sizeof(legacyV37) &&
      legacyV37.magic == CONFIG_MAGIC &&
      legacyV37.schemaVersion == PLANES_FEED_PREDECESSOR_SCHEMA_VERSION &&
      embeddedSchemaV37 == PLANES_FEED_PREDECESSOR_SCHEMA_VERSION &&
      legacyV37.checksum ==
          bytesChecksum(legacyV37.config, sizeof(legacyV37.config));
  if (validSchema37Record) {
    memcpy(&config, legacyV37.config, sizeof(legacyV37.config));
    // Dva bajty koncové výplně schématu 37 dopadnou na začátek adresy zdroje
    // letadel. Co v nich leželo, zaručené není, takže by se z nich mohla stát
    // adresa o dvou znacích - a radar by se ptal někam, kam nemá.
    config.planesFeedUrl[0] = '\0';
    config.schemaVersion = CLOCK_CONFIG_SCHEMA_VERSION;
    normalizeConfig(config);
    return ConfigRecordDecode::Migrated;
  }

  // Schéma 36 je přesnou předponou schématu 37; agenda si po zkopírování bajtů
  // podrží výchozí hodnoty z clockConfigApplyDefaults(), tedy vypnutou
  // obrazovku bez adresy - povýšení firmwaru samo od sebe nezačne chodit na
  // server pro kalendář.
  const ConfigRecordV36 &legacyV36 =
      *reinterpret_cast<const ConfigRecordV36 *>(&record);
  uint32_t embeddedSchemaV36 = 0;
  if (readComplete && storedSize == sizeof(legacyV36)) {
    memcpy(&embeddedSchemaV36, legacyV36.config, sizeof(embeddedSchemaV36));
  }
  const bool validSchema36Record =
      readComplete && storedSize == sizeof(legacyV36) &&
      legacyV36.magic == CONFIG_MAGIC &&
      legacyV36.schemaVersion == AGENDA_PREDECESSOR_SCHEMA_VERSION &&
      embeddedSchemaV36 == AGENDA_PREDECESSOR_SCHEMA_VERSION &&
      legacyV36.checksum ==
          bytesChecksum(legacyV36.config, sizeof(legacyV36.config));
  if (validSchema36Record) {
    memcpy(&config, legacyV36.config, sizeof(legacyV36.config));
    config.schemaVersion = CLOCK_CONFIG_SCHEMA_VERSION;
    normalizeConfig(config);
    return ConfigRecordDecode::Migrated;
  }

  // Schéma 35 je přesnou předponou schématu 36; pořadí obrazovek si po
  // zkopírování bajtů podrží výchozí hodnoty z clockConfigApplyDefaults(), tedy
  // to zabudované - povýšení firmwaru obrazovky nepřeskládá.
  const ConfigRecordV35 &legacyV35 =
      *reinterpret_cast<const ConfigRecordV35 *>(&record);
  uint32_t embeddedSchemaV35 = 0;
  if (readComplete && storedSize == sizeof(legacyV35)) {
    memcpy(&embeddedSchemaV35, legacyV35.config, sizeof(embeddedSchemaV35));
  }
  const bool validSchema35Record =
      readComplete && storedSize == sizeof(legacyV35) &&
      legacyV35.magic == CONFIG_MAGIC &&
      legacyV35.schemaVersion == SCREEN_ORDER_PREDECESSOR_SCHEMA_VERSION &&
      embeddedSchemaV35 == SCREEN_ORDER_PREDECESSOR_SCHEMA_VERSION &&
      legacyV35.checksum ==
          bytesChecksum(legacyV35.config, sizeof(legacyV35.config));
  if (validSchema35Record) {
    memcpy(&config, legacyV35.config, sizeof(legacyV35.config));
    config.schemaVersion = CLOCK_CONFIG_SCHEMA_VERSION;
    normalizeConfig(config);
    return ConfigRecordDecode::Migrated;
  }

  // Schéma 34 je přesnou předponou schématu 35; radar letadel si po zkopírování
  // bajtů podrží výchozí hodnoty z clockConfigApplyDefaults(), tedy vypnutou
  // obrazovku - povýšení firmwaru samo od sebe nezačne stahovat z adsb.fi.
  const ConfigRecordV34 &legacyV34 =
      *reinterpret_cast<const ConfigRecordV34 *>(&record);
  uint32_t embeddedSchemaV34 = 0;
  if (readComplete && storedSize == sizeof(legacyV34)) {
    memcpy(&embeddedSchemaV34, legacyV34.config, sizeof(embeddedSchemaV34));
  }
  const bool validSchema34Record =
      readComplete && storedSize == sizeof(legacyV34) &&
      legacyV34.magic == CONFIG_MAGIC &&
      legacyV34.schemaVersion == PLANES_PREDECESSOR_SCHEMA_VERSION &&
      embeddedSchemaV34 == PLANES_PREDECESSOR_SCHEMA_VERSION &&
      legacyV34.checksum ==
          bytesChecksum(legacyV34.config, sizeof(legacyV34.config));
  if (validSchema34Record) {
    memcpy(&config, legacyV34.config, sizeof(legacyV34.config));
    config.schemaVersion = CLOCK_CONFIG_SCHEMA_VERSION;
    normalizeConfig(config);
    return ConfigRecordDecode::Migrated;
  }

  // Schéma 33 je přesnou předponou schématu 34; obrazovka předpovědi si po
  // zkopírování bajtů podrží výchozí hodnoty z clockConfigApplyDefaults(),
  // tedy vypnutou obrazovku.
  const ConfigRecordV33 &legacyV33 =
      *reinterpret_cast<const ConfigRecordV33 *>(&record);
  uint32_t embeddedSchemaV33 = 0;
  if (readComplete && storedSize == sizeof(legacyV33)) {
    memcpy(&embeddedSchemaV33, legacyV33.config, sizeof(embeddedSchemaV33));
  }
  const bool validSchema33Record =
      readComplete && storedSize == sizeof(legacyV33) &&
      legacyV33.magic == CONFIG_MAGIC &&
      legacyV33.schemaVersion == FORECAST_PREDECESSOR_SCHEMA_VERSION &&
      embeddedSchemaV33 == FORECAST_PREDECESSOR_SCHEMA_VERSION &&
      legacyV33.checksum ==
          bytesChecksum(legacyV33.config, sizeof(legacyV33.config));
  if (validSchema33Record) {
    memcpy(&config, legacyV33.config, sizeof(legacyV33.config));
    config.schemaVersion = CLOCK_CONFIG_SCHEMA_VERSION;
    normalizeConfig(config);
    return ConfigRecordDecode::Migrated;
  }

  // Schéma 32 je přesnou předponou schématu 33; stavový řádek radaru si po
  // zkopírování bajtů podrží výchozí hodnoty z clockConfigApplyDefaults().
  const ConfigRecordV32 &legacyV32 =
      *reinterpret_cast<const ConfigRecordV32 *>(&record);
  uint32_t embeddedSchemaV32 = 0;
  if (readComplete && storedSize == sizeof(legacyV32)) {
    memcpy(&embeddedSchemaV32, legacyV32.config, sizeof(embeddedSchemaV32));
  }
  const bool validSchema32Record =
      readComplete && storedSize == sizeof(legacyV32) &&
      legacyV32.magic == CONFIG_MAGIC &&
      legacyV32.schemaVersion == RADAR_STATUS_LINE_PREDECESSOR_SCHEMA_VERSION &&
      embeddedSchemaV32 == RADAR_STATUS_LINE_PREDECESSOR_SCHEMA_VERSION &&
      legacyV32.checksum ==
          bytesChecksum(legacyV32.config, sizeof(legacyV32.config));
  if (validSchema32Record) {
    memcpy(&config, legacyV32.config, sizeof(legacyV32.config));
    config.schemaVersion = CLOCK_CONFIG_SCHEMA_VERSION;
    applyLegacyRadarStatusLineDefaults(config);
    normalizeConfig(config);
    return ConfigRecordDecode::Migrated;
  }

  // Schéma 31 je přesnou předponou schématu 32; zdroj radaru a legenda si po
  // zkopírování bajtů podrží výchozí hodnoty z clockConfigApplyDefaults().
  const ConfigRecordV31 &legacyV31 =
      *reinterpret_cast<const ConfigRecordV31 *>(&record);
  uint32_t embeddedSchemaV31 = 0;
  if (readComplete && storedSize == sizeof(legacyV31)) {
    memcpy(&embeddedSchemaV31, legacyV31.config, sizeof(embeddedSchemaV31));
  }
  const bool validSchema31Record =
      readComplete && storedSize == sizeof(legacyV31) &&
      legacyV31.magic == CONFIG_MAGIC &&
      legacyV31.schemaVersion == RADAR_SOURCE_PREDECESSOR_SCHEMA_VERSION &&
      embeddedSchemaV31 == RADAR_SOURCE_PREDECESSOR_SCHEMA_VERSION &&
      legacyV31.checksum ==
          bytesChecksum(legacyV31.config, sizeof(legacyV31.config));
  if (validSchema31Record) {
    memcpy(&config, legacyV31.config, sizeof(legacyV31.config));
    config.schemaVersion = CLOCK_CONFIG_SCHEMA_VERSION;
    normalizeConfig(config);
    return ConfigRecordDecode::Migrated;
  }

  const ConfigRecordV30 &legacyV30 =
      *reinterpret_cast<const ConfigRecordV30 *>(&record);
  uint32_t embeddedSchemaV30 = 0;
  if (readComplete && storedSize == sizeof(legacyV30)) {
    memcpy(&embeddedSchemaV30, legacyV30.config, sizeof(embeddedSchemaV30));
  }
  const bool validSchema30Record =
      readComplete && storedSize == sizeof(legacyV30) &&
      legacyV30.magic == CONFIG_MAGIC &&
      legacyV30.schemaVersion == BOTTOM_SLOT_PREDECESSOR_SCHEMA_VERSION &&
      embeddedSchemaV30 == BOTTOM_SLOT_PREDECESSOR_SCHEMA_VERSION &&
      legacyV30.checksum ==
          bytesChecksum(legacyV30.config, sizeof(legacyV30.config));
  if (validSchema30Record) {
    memcpy(&config, legacyV30.config, sizeof(legacyV30.config));
    config.schemaVersion = CLOCK_CONFIG_SCHEMA_VERSION;
    applyLegacyBottomSlotDefaults(config);
    normalizeConfig(config);
    return ConfigRecordDecode::Migrated;
  }

  const ConfigRecordV29 &legacyV29 =
      *reinterpret_cast<const ConfigRecordV29 *>(&record);
  uint32_t embeddedSchemaV29 = 0;
  if (readComplete && storedSize == sizeof(legacyV29)) {
    memcpy(&embeddedSchemaV29, legacyV29.config, sizeof(embeddedSchemaV29));
  }
  const bool validSchema29Record =
      readComplete && storedSize == sizeof(legacyV29) &&
      legacyV29.magic == CONFIG_MAGIC &&
      legacyV29.schemaVersion == RSS_PREDECESSOR_SCHEMA_VERSION &&
      embeddedSchemaV29 == RSS_PREDECESSOR_SCHEMA_VERSION &&
      legacyV29.checksum ==
          bytesChecksum(legacyV29.config, sizeof(legacyV29.config));
  if (validSchema29Record) {
    memcpy(&config, legacyV29.config, sizeof(legacyV29.config));
    config.schemaVersion = CLOCK_CONFIG_SCHEMA_VERSION;
    applyLegacyRssDefaults(config);
    normalizeConfig(config);
    return ConfigRecordDecode::Migrated;
  }

  const ConfigRecordV28 &legacyV28 =
      *reinterpret_cast<const ConfigRecordV28 *>(&record);
  uint32_t embeddedSchemaV28 = 0;
  if (readComplete && storedSize == sizeof(legacyV28)) {
    memcpy(&embeddedSchemaV28, legacyV28.config, sizeof(embeddedSchemaV28));
  }
  const bool validSchema28Record =
      readComplete && storedSize == sizeof(legacyV28) &&
      legacyV28.magic == CONFIG_MAGIC &&
      legacyV28.schemaVersion == VALUE_SLOTS_PREDECESSOR_SCHEMA_VERSION &&
      embeddedSchemaV28 == VALUE_SLOTS_PREDECESSOR_SCHEMA_VERSION &&
      legacyV28.checksum ==
          bytesChecksum(legacyV28.config, sizeof(legacyV28.config));
  if (validSchema28Record) {
    memcpy(&config, legacyV28.config, sizeof(legacyV28.config));
    config.schemaVersion = CLOCK_CONFIG_SCHEMA_VERSION;
    applyLegacyValueSlotDefaults(config);
    normalizeConfig(config);
    return ConfigRecordDecode::Migrated;
  }

  const ConfigRecordV27 &legacyV27 =
      *reinterpret_cast<const ConfigRecordV27 *>(&record);
  uint32_t embeddedSchemaV27 = 0;
  if (readComplete && storedSize == sizeof(legacyV27)) {
    memcpy(&embeddedSchemaV27, legacyV27.config,
           sizeof(embeddedSchemaV27));
  }
  const bool validSchema27Record =
      readComplete && storedSize == sizeof(legacyV27) &&
      legacyV27.magic == CONFIG_MAGIC &&
      legacyV27.schemaVersion == SIDE_VALUES_PREDECESSOR_SCHEMA_VERSION &&
      embeddedSchemaV27 == SIDE_VALUES_PREDECESSOR_SCHEMA_VERSION &&
      legacyV27.checksum ==
          bytesChecksum(legacyV27.config, sizeof(legacyV27.config));
  if (validSchema27Record) {
    memcpy(&config, legacyV27.config, sizeof(legacyV27.config));
    config.schemaVersion = CLOCK_CONFIG_SCHEMA_VERSION;
    applyLegacySideValueDefaults(config);
    normalizeConfig(config);
    return ConfigRecordDecode::Migrated;
  }

  const ConfigRecordV26 &legacyV26 =
      *reinterpret_cast<const ConfigRecordV26 *>(&record);
  uint32_t embeddedSchemaV26 = 0;
  if (readComplete && storedSize == sizeof(legacyV26)) {
    memcpy(&embeddedSchemaV26, legacyV26.config,
           sizeof(embeddedSchemaV26));
  }
  const bool validSchema26Prefix =
      readComplete && storedSize == sizeof(legacyV26) &&
      legacyV26.magic == CONFIG_MAGIC &&
      legacyV26.schemaVersion >= RADAR_SCHEMA_VERSION &&
      legacyV26.schemaVersion <= TMEP_PREDECESSOR_SCHEMA_VERSION &&
      embeddedSchemaV26 == legacyV26.schemaVersion &&
      legacyV26.checksum ==
          bytesChecksum(legacyV26.config, sizeof(legacyV26.config));

  if (validSchema26Prefix &&
      legacyV26.schemaVersion == TMEP_PREDECESSOR_SCHEMA_VERSION) {
    memcpy(&config, legacyV26.config, sizeof(legacyV26.config));
    config.schemaVersion = CLOCK_CONFIG_SCHEMA_VERSION;
    config.tmepExportKey[0] = '\0';
    config.tmepExportId[0] = '\0';
    for (ClockTmepSlotConfig &slot : config.tmepSlots)
      slot = ClockTmepSlotConfig{};
    normalizeConfig(config);
    return ConfigRecordDecode::Migrated;
  }

  // Schema 25 used 0 for Czech and 1 for English. Preserve that explicit
  // choice while migrating to the tri-state representation.
  const bool validLanguageRecord =
      validSchema26Prefix &&
      legacyV26.schemaVersion == LANGUAGE_SCHEMA_VERSION;
  if (validLanguageRecord) {
    memcpy(&config, legacyV26.config, sizeof(legacyV26.config));
    const uint8_t legacyLanguage = config.language;
    config.schemaVersion = CLOCK_CONFIG_SCHEMA_VERSION;
    config.language = legacyLanguage == 1 ? CLOCK_LANGUAGE_ENGLISH
                                          : CLOCK_LANGUAGE_CZECH;
    config.openMeteoCountry = CLOCK_LOCATION_COUNTRY_CZECHIA;
    config.tmepExportKey[0] = '\0';
    config.tmepExportId[0] = '\0';
    for (ClockTmepSlotConfig &slot : config.tmepSlots)
      slot = ClockTmepSlotConfig{};
    normalizeConfig(config);
    return ConfigRecordDecode::Migrated;
  }

  // Schema 24 has the same binary size. The language byte occupied trailing
  // padding, so the old checksum can be verified before migration.
  const bool validRadarRecord =
      validSchema26Prefix && legacyV26.schemaVersion == RADAR_SCHEMA_VERSION;
  if (validRadarRecord) {
    memcpy(&config, legacyV26.config, sizeof(legacyV26.config));
    config.schemaVersion = CLOCK_CONFIG_SCHEMA_VERSION;
    config.language = CLOCK_LANGUAGE_UNSET;
    config.openMeteoCountry = CLOCK_LOCATION_COUNTRY_CZECHIA;
    config.tmepExportKey[0] = '\0';
    config.tmepExportId[0] = '\0';
    for (ClockTmepSlotConfig &slot : config.tmepSlots)
      slot = ClockTmepSlotConfig{};
    normalizeConfig(config);
    return ConfigRecordDecode::Migrated;
  }

  const ConfigRecordV155 &legacy =
      *reinterpret_cast<const ConfigRecordV155 *>(&record);
  uint32_t embeddedSchemaVersion = 0;
  if (readComplete && storedSize == sizeof(legacy)) {
    memcpy(&embeddedSchemaVersion, legacy.config,
           sizeof(embeddedSchemaVersion));
  }
  const bool validPublic155Record =
      readComplete && storedSize == sizeof(legacy) &&
      legacy.magic == CONFIG_MAGIC &&
      legacy.schemaVersion == PUBLIC_1_5_5_SCHEMA_VERSION &&
      embeddedSchemaVersion == PUBLIC_1_5_5_SCHEMA_VERSION &&
      legacy.checksum == bytesChecksum(legacy.config, sizeof(legacy.config));
  if (!validPublic155Record) return ConfigRecordDecode::Invalid;

  memcpy(&config, legacy.config, sizeof(legacy.config));
  config.schemaVersion = CLOCK_CONFIG_SCHEMA_VERSION;
  config.radarRadiusKm = 0;
  config.radarFrameCount = 6;
  config.automaticRadarRotation = false;
  config.clockDisplaySeconds = 120;
  config.radarDisplaySeconds = 20;
  config.radarMapOpacity = 100;
  config.radarPauseSeconds = 5;
  config.radarSource = CLOCK_RADAR_SOURCE_CHMI;
  config.radarLegend = true;
  config.language = CLOCK_LANGUAGE_UNSET;
  config.openMeteoCountry = CLOCK_LOCATION_COUNTRY_CZECHIA;
  config.tmepExportKey[0] = '\0';
  config.tmepExportId[0] = '\0';
  for (ClockTmepSlotConfig &slot : config.tmepSlots)
    slot = ClockTmepSlotConfig{};
  config.rss = ClockRssConfig{};
  normalizeConfig(config);
  return ConfigRecordDecode::Migrated;
}

}  // namespace

bool clockConfigLoad(ClockConfig &config) {
  clockConfigApplyDefaults(config);
  Preferences preferences;
  if (!preferences.begin(CONFIG_NAMESPACE, false, CONFIG_PARTITION)) return false;

  // Aktuální i jediný podporovaný migrační záznam sdílejí jeden statický
  // buffer. Konfigurace je velká a nemá ležet na zásobníku loopTask.
  static ConfigRecord &record = allocateConfigRecord();
  record = ConfigRecord{};
  // Záložní klíč existuje jen uprostřed nouzového uložení (clockConfigSave);
  // přerušené uložení tak nenechá hodiny bez nastavení.
  const char *key = preferences.isKey(CONFIG_KEY) ? CONFIG_KEY : CONFIG_BACKUP_KEY;
  const size_t storedSize = preferences.getBytesLength(key);
  const bool supportedSize = supportedRecordSize(storedSize);
  const bool readComplete =
      supportedSize && preferences.getBytes(key, &record, storedSize) ==
                           storedSize;
  preferences.end();

  switch (decodeConfigRecord(record, storedSize, readComplete, config)) {
    case ConfigRecordDecode::Current:
      return true;
    case ConfigRecordDecode::Migrated:
      return clockConfigSave(config);
    case ConfigRecordDecode::Invalid:
      break;
  }
  // Nečitelný záznam: platí výchozí hodnoty, které se rovnou uloží.
  clockConfigApplyDefaults(config);
  return clockConfigSave(config);
}

size_t clockConfigRecordSize() { return sizeof(ConfigRecord); }

size_t clockConfigEncodeRecord(const ClockConfig &config, uint8_t *output,
                               size_t capacity) {
  if (output == nullptr || capacity < sizeof(ConfigRecord)) return 0;
  // Výstup je obecný buffer bajtů bez zaručeného zarovnání, takže se záznam
  // skládá ve vlastním a teprve pak kopíruje. Nuly předem, aby zarovnávací
  // výplň nenesla nic z předchozího obsahu a součet seděl i po přenosu.
  static ConfigRecord &record = allocateConfigRecord();
  memset(static_cast<void *>(&record), 0, sizeof(record));
  record.magic = CONFIG_MAGIC;
  record.schemaVersion = CLOCK_CONFIG_SCHEMA_VERSION;
  record.config = config;
  normalizeConfig(record.config);
  record.checksum = configChecksum(record.config);
  memcpy(output, &record, sizeof(record));
  return sizeof(ConfigRecord);
}

ClockConfigRecordStatus clockConfigDecodeRecord(const uint8_t *bytes,
                                                size_t size,
                                                ClockConfig &config) {
  clockConfigApplyDefaults(config);
  if (bytes == nullptr || size < 2 * sizeof(uint32_t))
    return ClockConfigRecordStatus::Invalid;
  uint32_t magic = 0;
  uint32_t schemaVersion = 0;
  memcpy(&magic, bytes, sizeof(magic));
  memcpy(&schemaVersion, bytes + sizeof(magic), sizeof(schemaVersion));
  if (magic != CONFIG_MAGIC) return ClockConfigRecordStatus::Invalid;
  // Novější firmware může mít větší záznam i jiná pole. Starší firmware je
  // neumí převést zpátky, takže záloha počká na aktualizaci.
  if (schemaVersion > CLOCK_CONFIG_SCHEMA_VERSION)
    return ClockConfigRecordStatus::NewerFirmware;
  if (!supportedRecordSize(size)) return ClockConfigRecordStatus::Invalid;

  static ConfigRecord &record = allocateConfigRecord();
  record = ConfigRecord{};
  memcpy(&record, bytes, size);
  if (decodeConfigRecord(record, size, true, config) ==
      ConfigRecordDecode::Invalid) {
    clockConfigApplyDefaults(config);
    return ClockConfigRecordStatus::Invalid;
  }
  return ClockConfigRecordStatus::Ok;
}

// Záznam pro uložení žije jen po dobu zápisu. Jako statický by po prvním
// uložení (třeba po převodu schématu při startu) držel 13 kB PSRAM napořád.
struct TemporaryConfigRecord {
  ConfigRecord &record = allocateConfigRecord();
  ~TemporaryConfigRecord() {
    record.~ConfigRecord();
    heap_caps_free(&record);
  }
};

bool clockConfigSave(const ClockConfig &config) {
  TemporaryConfigRecord temporary;
  ConfigRecord &record = temporary.record;
  record = ConfigRecord{};
  record.magic = CONFIG_MAGIC;
  record.schemaVersion = CLOCK_CONFIG_SCHEMA_VERSION;
  record.config = config;
  normalizeConfig(record.config);
  record.checksum = configChecksum(record.config);

  Preferences preferences;
  if (!preferences.begin(CONFIG_NAMESPACE, false, CONFIG_PARTITION)) return false;
  const auto put = [&](const char *key) {
    return preferences.putBytes(key, &record, sizeof(record)) == sizeof(record);
  };
  bool ok = put(CONFIG_KEY);
  bool primaryWritten = ok;
  if (!ok) {
    // Velký konfigurační blob při mnoha změnách schématu může zaplnit NVS
    // historickými verzemi. Odstranění pouze tohoto klíče umožní NVS staré
    // blobové stránky zkompaktovat; ostatní namespace v clockcfg zůstávají.
    // Napřed se ale nové nastavení uloží pod záložní klíč, aby výpadek
    // napájení mezi odstraněním a zápisem nevrátil hodiny do výchozího stavu.
    // Když se nevejde ani záloha, zbývá dřívější postup bez ní.
    const bool backedUp = put(CONFIG_BACKUP_KEY);
    if (preferences.remove(CONFIG_KEY)) {
      preferences.end();
      if (!preferences.begin(CONFIG_NAMESPACE, false, CONFIG_PARTITION))
        return backedUp;
      primaryWritten = put(CONFIG_KEY);
    }
    ok = primaryWritten || backedUp;
  }
  // Záloha z dřívějšího nouzového uložení by jinak zbytečně držela místo.
  if (primaryWritten && preferences.isKey(CONFIG_BACKUP_KEY))
    preferences.remove(CONFIG_BACKUP_KEY);
  preferences.end();
  return ok;
}
