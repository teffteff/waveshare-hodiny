// Ověří čtení osmi hodnotových slotů z konfiguračního formuláře na počítači.
// Místo WebServeru dodává pole obyčejná tabulka, takže test běží bez zařízení
// i bez síťového zásobníku.
//
// Překlad viz tools/run_host_tests.sh.

#include <cassert>
#include <cstring>
#include <map>
#include <string>

#include "ConfigurationForm.h"

namespace {

using Fields = std::map<std::string, std::string>;

bool fieldsHas(void *context, const String &name) {
  const Fields &fields = *static_cast<const Fields *>(context);
  return fields.count(name.c_str()) > 0;
}

String fieldsGet(void *context, const String &name) {
  const Fields &fields = *static_cast<const Fields *>(context);
  const auto found = fields.find(name.c_str());
  return found == fields.end() ? String("") : String(found->second);
}

ConfigurationFormSource sourceFor(Fields &fields) {
  return ConfigurationFormSource{fieldsHas, fieldsGet, &fields};
}

// Kompletní slot 0 s jedním barevným bodem; jednotlivé testy si pole upraví.
Fields customSlotFields() {
  return Fields{
      {"valueSlot0Enabled", "1"},
      {"valueSlot0Mode", "custom"},
      {"valueSlot0Entity", "sensor.loznice_teplota"},
      {"valueSlot0Name", "LOŽNICE"},
      {"valueSlot0Suffix", "°C"},
      {"valueSlot0Decimals", "1"},
      {"valueSlot0ColorCount", "1"},
      {"valueSlot0ColorValue0", "0"},
      {"valueSlot0ColorColor0", "#65c744"},
  };
}

// Stránka uložená ze starší verze firmwaru žádné pole valueSlot* neposílá.
// Uložený slot musí zůstat beze změny a uložení nesmí selhat.
void testMissingFieldsKeepStoredSlot() {
  Fields fields{{"dayBrightness", "35"}};
  ClockValueSlotConfig slot;
  slot.enabled = true;
  slot.decimals = 2;
  clockConfigCopy(slot.name, sizeof(slot.name), "VENKU");
  clockConfigCopy(slot.entityId, sizeof(slot.entityId), "sensor.venku");

  const ConfigurationFormSource source = sourceFor(fields);
  assert(readValueSlotFromSource(source, 0, slot) ==
         ValueSlotFormResult::Missing);
  assert(slot.enabled);
  assert(slot.decimals == 2);
  assert(strcmp(slot.name, "VENKU") == 0);
  assert(strcmp(slot.entityId, "sensor.venku") == 0);
}

void testCustomSlotIsRead() {
  Fields fields = customSlotFields();
  ClockValueSlotConfig slot;
  const ConfigurationFormSource source = sourceFor(fields);
  assert(readValueSlotFromSource(source, 0, slot) ==
         ValueSlotFormResult::Applied);
  assert(slot.enabled);
  assert(slot.custom);
  assert(strcmp(slot.preset, "custom") == 0);
  assert(strcmp(slot.name, "LOŽNICE") == 0);
  assert(strcmp(slot.entityId, "sensor.loznice_teplota") == 0);
  assert(strcmp(slot.suffix, "°C") == 0);
  assert(slot.decimals == 1);
  assert(slot.color == 0x65C744);
}

// Předvolba přepíše název i jednotku, aby slot odpovídal vybranému typu.
void testPresetSlotOverwritesNameAndSuffix() {
  Fields fields = customSlotFields();
  fields["valueSlot0Mode"] = "preset";
  fields["valueSlot0Preset"] = "co2";
  ClockValueSlotConfig slot;
  const ConfigurationFormSource source = sourceFor(fields);
  assert(readValueSlotFromSource(source, 0, slot) ==
         ValueSlotFormResult::Applied);
  assert(!slot.custom);
  assert(strcmp(slot.preset, "co2") == 0);
  assert(strcmp(slot.name, "CO₂") == 0);
  assert(strcmp(slot.suffix, "ppm") == 0);
}

// Vypnutý slot se stále načte, aby si zachoval nastavení pro příští zapnutí.
void testDisabledSlotKeepsItsSettings() {
  Fields fields = customSlotFields();
  fields["valueSlot0Enabled"] = "0";
  ClockValueSlotConfig slot;
  const ConfigurationFormSource source = sourceFor(fields);
  assert(readValueSlotFromSource(source, 0, slot) ==
         ValueSlotFormResult::Applied);
  assert(!slot.enabled);
  assert(strcmp(slot.name, "LOŽNICE") == 0);
}

void testDecimalsAreClamped() {
  Fields fields = customSlotFields();
  fields["valueSlot0Decimals"] = "9";
  ClockValueSlotConfig slot;
  const ConfigurationFormSource source = sourceFor(fields);
  assert(readValueSlotFromSource(source, 0, slot) ==
         ValueSlotFormResult::Applied);
  assert(slot.decimals == 2);
}

// Barevná škála se seřadí podle hodnoty, ne podle pořadí ve formuláři.
void testColorScaleIsSorted() {
  Fields fields = customSlotFields();
  fields["valueSlot0ColorCount"] = "3";
  fields["valueSlot0ColorValue0"] = "30";
  fields["valueSlot0ColorColor0"] = "#ff0000";
  fields["valueSlot0ColorValue1"] = "10";
  fields["valueSlot0ColorColor1"] = "#00ff00";
  fields["valueSlot0ColorValue2"] = "20";
  fields["valueSlot0ColorColor2"] = "#0000ff";
  ClockValueSlotConfig slot;
  const ConfigurationFormSource source = sourceFor(fields);
  assert(readValueSlotFromSource(source, 0, slot) ==
         ValueSlotFormResult::Applied);
  assert(slot.colorScale.count == 3);
  assert(slot.colorScale.points[0].value == 10.0f);
  assert(slot.colorScale.points[1].value == 20.0f);
  assert(slot.colorScale.points[2].value == 30.0f);
  assert(slot.colorScale.points[0].color == 0x00FF00);
  // Barva slotu vychází z nejnižšího bodu až po seřazení.
  assert(slot.color == 0x00FF00);
}

// Dvě stejné hodnoty by v interpolaci znamenaly dělení nulou.
void testDuplicateColorValuesAreRejected() {
  Fields fields = customSlotFields();
  fields["valueSlot0ColorCount"] = "2";
  fields["valueSlot0ColorValue1"] = "0";
  fields["valueSlot0ColorColor1"] = "#ff0000";
  ClockValueSlotConfig slot;
  const ConfigurationFormSource source = sourceFor(fields);
  assert(readValueSlotFromSource(source, 0, slot) ==
         ValueSlotFormResult::InvalidColorScale);
}

void testInvalidColorScaleIsRejected() {
  ClockValueSlotConfig slot;
  Fields missingCount = customSlotFields();
  missingCount.erase("valueSlot0ColorCount");
  ConfigurationFormSource source = sourceFor(missingCount);
  assert(readValueSlotFromSource(source, 0, slot) ==
         ValueSlotFormResult::InvalidColorScale);

  Fields badColor = customSlotFields();
  badColor["valueSlot0ColorColor0"] = "zelena";
  source = sourceFor(badColor);
  assert(readValueSlotFromSource(source, 0, slot) ==
         ValueSlotFormResult::InvalidColorScale);

  Fields tooMany = customSlotFields();
  tooMany["valueSlot0ColorCount"] = "11";
  source = sourceFor(tooMany);
  assert(readValueSlotFromSource(source, 0, slot) ==
         ValueSlotFormResult::InvalidColorScale);
}

// Prefix musí odpovídat indexu, jinak by se sloty přepisovaly navzájem.
void testSlotIndexSelectsItsOwnFields() {
  Fields fields{
      {"valueSlot7Enabled", "1"},
      {"valueSlot7Mode", "custom"},
      {"valueSlot7Name", "SKLEP"},
      {"valueSlot7Suffix", "%"},
      {"valueSlot7Decimals", "0"},
      {"valueSlot7ColorCount", "1"},
      {"valueSlot7ColorValue0", "0"},
      {"valueSlot7ColorColor0", "#ffffff"},
  };
  ClockValueSlotConfig slot;
  const ConfigurationFormSource source = sourceFor(fields);
  assert(readValueSlotFromSource(source, 0, slot) ==
         ValueSlotFormResult::Missing);
  assert(readValueSlotFromSource(source, 7, slot) ==
         ValueSlotFormResult::Applied);
  assert(strcmp(slot.name, "SKLEP") == 0);
}

// Pořadí obrazovek chodí z webu jako jeden řetězec. Přijmout se smí jen úplná
// permutace, jinak by z cyklu zmizela obrazovka.
void testScreenOrderIsParsed() {
  uint8_t order[CLOCK_SCREEN_ORDER_CAPACITY] = {};
  assert(parseScreenOrder(
      "planes,clock,agenda,forecast,rss,radar,sky,school,satellites,traffic,"
      "controls,family",
      order));
  assert(order[0] == CLOCK_SCREEN_PLANES);
  assert(order[1] == CLOCK_SCREEN_CLOCK);
  assert(order[2] == CLOCK_SCREEN_AGENDA);
  assert(order[3] == CLOCK_SCREEN_FORECAST);
  assert(order[4] == CLOCK_SCREEN_RSS);
  assert(order[5] == CLOCK_SCREEN_RADAR);
  assert(order[6] == CLOCK_SCREEN_SKY);
  assert(order[7] == CLOCK_SCREEN_SCHOOL);
  assert(order[8] == CLOCK_SCREEN_SATELLITES);
  assert(order[9] == CLOCK_SCREEN_TRAFFIC);
  assert(order[10] == CLOCK_SCREEN_CONTROLS);
  assert(order[11] == CLOCK_SCREEN_FAMILY_NEWS);
  // Rezerva za posledním jménem nesmí zůstat nulová: nula je ciferník.
  for (size_t index = CLOCK_SCREEN_ORDER_COUNT;
       index < CLOCK_SCREEN_ORDER_CAPACITY; ++index) {
    assert(order[index] == CLOCK_SCREEN_ORDER_UNUSED);
  }
}

void testIncompleteOrDuplicateScreenOrderIsRejected() {
  uint8_t order[CLOCK_SCREEN_ORDER_CAPACITY] = {};
  assert(!parseScreenOrder("", order));
  assert(!parseScreenOrder("clock,radar,rss,forecast", order));
  // Pět jmen bylo úplné pořadí do schématu 36, šest do schématu 41; s obrazovkou
  // Slunce a Měsíce už chybí jedno.
  assert(!parseScreenOrder("clock,radar,rss,forecast,planes", order));
  assert(!parseScreenOrder("clock,radar,rss,forecast,planes,agenda", order));
  assert(!parseScreenOrder("clock,radar,rss,forecast,forecast,agenda", order));
  assert(!parseScreenOrder("clock,radar,rss,forecast,planes,clock", order));
  assert(!parseScreenOrder("clock,radar,rss,forecast,planes,settings", order));
  // Osm jmen bylo úplné pořadí schématu 44; družice chybí.
  assert(!parseScreenOrder("clock,radar,rss,forecast,planes,agenda,sky,school",
                           order));
  // Devět jmen bylo úplné pořadí do schématu 53; doprava chybí.
  assert(!parseScreenOrder(
      "clock,radar,rss,forecast,planes,agenda,sky,school,satellites", order));
  // Deset jmen bylo úplné pořadí do schématu 55; ovládání chybí.
  assert(!parseScreenOrder(
      "clock,radar,rss,forecast,planes,agenda,sky,school,satellites,traffic",
      order));
}

}  // namespace

void testSecondPageFormBoundaries() {
  for (size_t index : {size_t(9), size_t(17)}) {
    Fields fields;
    for (const auto &field : customSlotFields())
      fields["valueSlot" + std::to_string(index) + field.first.substr(10)] = field.second;
    ClockConfig config;
    clockConfigApplyDefaults(config);
    auto source = sourceFor(fields);
    assert(readValueSlotFromSource(source, index, clockConfigValueSlot(config, index)) == ValueSlotFormResult::Applied);
    assert(strcmp(clockConfigValueSlot(config, index).entityId, "sensor.loznice_teplota") == 0);
    assert(!config.bottomSlot.enabled);
  }
}

// Stránka ze starší verze plán neposílá: uložený zůstane.
void testScreenScheduleMissingKeepsStored() {
  Fields fields{{"dayBrightness", "35"}};
  ClockScreenScheduleConfig schedule;
  schedule.startupScreen = CLOCK_SCREEN_RADAR;
  String error;
  const ConfigurationFormSource source = sourceFor(fields);
  assert(readScreenScheduleFromSource(source, schedule, error) ==
         ScreenScheduleFormResult::Missing);
  assert(schedule.startupScreen == CLOCK_SCREEN_RADAR);
}

void testScreenScheduleIsRead() {
  Fields fields{
      {"startupScreen", "planes"},
      // Družice od soumraku do svítání, posun prázdný = nula.
      {"schedule0Screen", "satellites"},
      {"schedule0StartEvent", "civil-dusk"},
      {"schedule0StartOffset", "15"},
      {"schedule0EndEvent", "civil-dawn"},
      {"schedule0EndOffset", ""},
      // Pevný čas; posun u něj nic neznamená.
      {"schedule1Screen", "school"},
      {"schedule1StartEvent", "time"},
      {"schedule1StartTime", "06:30"},
      {"schedule1EndEvent", "time"},
      {"schedule1EndTime", "07:45"},
      // Vypnutý řádek se zbytky se uloží prázdný.
      {"schedule2Screen", "off"},
      {"schedule2StartEvent", "sunset"},
      {"schedule2StartOffset", "9999"},
  };
  ClockScreenScheduleConfig schedule;
  String error;
  const ConfigurationFormSource source = sourceFor(fields);
  assert(readScreenScheduleFromSource(source, schedule, error) ==
         ScreenScheduleFormResult::Applied);
  assert(schedule.startupScreen == CLOCK_SCREEN_PLANES);
  assert(schedule.rules[0].screen == CLOCK_SCREEN_SATELLITES);
  assert(schedule.rules[0].startEvent == CLOCK_SCHEDULE_CIVIL_DUSK);
  assert(schedule.rules[0].startValue == 15);
  assert(schedule.rules[0].endEvent == CLOCK_SCHEDULE_CIVIL_DAWN);
  assert(schedule.rules[0].endValue == 0);
  assert(schedule.rules[1].screen == CLOCK_SCREEN_SCHOOL);
  assert(schedule.rules[1].startValue == 6 * 60 + 30);
  assert(schedule.rules[1].endValue == 7 * 60 + 45);
  assert(schedule.rules[2].screen == CLOCK_SCREEN_ORDER_UNUSED);
  assert(schedule.rules[2].startValue == 0);
  assert(schedule.rules[3].screen == CLOCK_SCREEN_ORDER_UNUSED);
  assert(strcmp(clockScheduleEventName(CLOCK_SCHEDULE_CIVIL_DUSK),
                "civil-dusk") == 0);
}

void testInvalidScreenScheduleIsRejected() {
  const Fields base{
      {"startupScreen", "clock"},
      {"schedule0Screen", "radar"},
      {"schedule0StartEvent", "time"},
      {"schedule0StartTime", "08:00"},
      {"schedule0EndEvent", "time"},
      {"schedule0EndTime", "09:00"},
  };
  const std::pair<const char *, const char *> broken[] = {
      {"startupScreen", "nastaveni"},
      {"schedule0Screen", "kino"},
      {"schedule0StartEvent", "noon"},
      {"schedule0StartTime", "8:00"},
      {"schedule0StartTime", "24:00"},
      {"schedule0EndTime", "08:00"},
  };
  for (const auto &change : broken) {
    Fields fields = base;
    fields[change.first] = change.second;
    ClockScreenScheduleConfig schedule;
    schedule.startupScreen = CLOCK_SCREEN_SKY;
    String error;
    const ConfigurationFormSource source = sourceFor(fields);
    assert(readScreenScheduleFromSource(source, schedule, error) ==
           ScreenScheduleFormResult::Invalid);
    assert(!error.isEmpty());
    // Chyba nechá uložený plán, jak byl.
    assert(schedule.startupScreen == CLOCK_SCREEN_SKY);
  }
  Fields offset = base;
  offset["schedule0StartEvent"] = "sunrise";
  offset["schedule0StartOffset"] = "181";
  ClockScreenScheduleConfig schedule;
  String error;
  const ConfigurationFormSource source = sourceFor(offset);
  assert(readScreenScheduleFromSource(source, schedule, error) ==
         ScreenScheduleFormResult::Invalid);
}

// Stránka ze starší verze pole valueSlot*BatteryEntity neposílá; uložená
// entita baterie musí zůstat.
void testMissingBatteryFieldKeepsStoredEntity() {
  Fields fields = customSlotFields();
  char entityId[CLOCK_ENTITY_ID_LENGTH] = "sensor.loznice_baterie";
  const ConfigurationFormSource source = sourceFor(fields);
  assert(readValueSlotBatteryFromSource(source, 0, entityId,
                                        sizeof(entityId)) ==
         ValueSlotFormResult::Missing);
  assert(strcmp(entityId, "sensor.loznice_baterie") == 0);
}

// Entita baterie se čte z pole se stejným indexem jako slot, oříznutá o
// mezery; prázdné pole hlídání vypne.
void testBatteryEntityIsRead() {
  Fields fields = customSlotFields();
  fields["valueSlot0BatteryEntity"] = "  sensor.loznice_adam_baterie ";
  fields["valueSlot1BatteryEntity"] = "sensor.jina_baterie";
  char entityId[CLOCK_ENTITY_ID_LENGTH] = "sensor.stara";
  const ConfigurationFormSource source = sourceFor(fields);
  assert(readValueSlotBatteryFromSource(source, 0, entityId,
                                        sizeof(entityId)) ==
         ValueSlotFormResult::Applied);
  assert(strcmp(entityId, "sensor.loznice_adam_baterie") == 0);

  fields["valueSlot0BatteryEntity"] = "";
  assert(readValueSlotBatteryFromSource(source, 0, entityId,
                                        sizeof(entityId)) ==
         ValueSlotFormResult::Applied);
  assert(entityId[0] == '\0');

  // Příliš dlouhá entita se zkrátí na kapacitu i s ukončením.
  std::string longId = "sensor." + std::string(200, 'a');
  fields["valueSlot0BatteryEntity"] = longId;
  assert(readValueSlotBatteryFromSource(source, 0, entityId,
                                        sizeof(entityId)) ==
         ValueSlotFormResult::Applied);
  assert(strlen(entityId) == CLOCK_ENTITY_ID_LENGTH - 1);
}

int main() {
  testScreenScheduleMissingKeepsStored();
  testScreenScheduleIsRead();
  testInvalidScreenScheduleIsRejected();
  testSecondPageFormBoundaries();
  testMissingFieldsKeepStoredSlot();
  testCustomSlotIsRead();
  testPresetSlotOverwritesNameAndSuffix();
  testDisabledSlotKeepsItsSettings();
  testDecimalsAreClamped();
  testColorScaleIsSorted();
  testDuplicateColorValuesAreRejected();
  testInvalidColorScaleIsRejected();
  testSlotIndexSelectsItsOwnFields();
  testMissingBatteryFieldKeepsStoredEntity();
  testBatteryEntityIsRead();
  testScreenOrderIsParsed();
  testIncompleteOrDuplicateScreenOrderIsRejected();
  return 0;
}
