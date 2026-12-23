#pragma once

#include <Arduino.h>

#include "Board.h"
#include "ClockConfig.h"
#include "FirmwareBuild.h"
#include "PlaneRadarService.h"
#include "WeatherHistory.h"
#include "WeatherForecast.h"

struct ClockValues {
  int weatherCode = -1;
  bool weatherIsDay = true;
  bool sunStateAvailable = false;
  uint64_t nextSunriseTimestamp = 0;
  uint64_t nextSunsetTimestamp = 0;
  bool dayNightLightStateAvailable = false;
  bool dayNightLightOn = false;
  float leftTemperatureC = NAN;
  float rightTemperatureC = NAN;
  // Venkovní teplota pro stavový řádek radaru. Je vedená zvlášť, protože
  // pozice na ciferníku si majitel může přenastavit na cokoliv - třeba na
  // vlhkost - a radar potřebuje mít jistotu, že ukazuje teplotu venku.
  float outsideTemperatureC = NAN;
  float metricAValue = NAN;
  float metricBValue = NAN;
  // Hodnoty pro obrazovku CLOCK_STYLE_VALUES. Sloty 0-3 zrcadlí čtyři pole
  // výše, aby obě obrazovky ukazovaly totéž; sloty 4-8 mají vlastní entity.
  float slotValues[CLOCK_VALUE_SLOT_COUNT] = {NAN, NAN, NAN, NAN, NAN,
                                              NAN, NAN, NAN, NAN,
                                              NAN, NAN, NAN, NAN, NAN,
                                              NAN, NAN, NAN, NAN};
  // Baterie čidel slotů v procentech z entity baterie slotu; NAN = slot
  // baterii nehlídá nebo se hodnota ještě nenačetla. Pod
  // CLOCK_LOW_BATTERY_PERCENT se u názvu kreslí prázdná baterie.
  float slotBatteryPercent[CLOCK_VALUE_SLOT_COUNT] = {
      NAN, NAN, NAN, NAN, NAN, NAN, NAN, NAN, NAN,
      NAN, NAN, NAN, NAN, NAN, NAN, NAN, NAN, NAN};
  // Bit = čidlo slotu je podle Home Assistantu odpojené; HA přitom drží jeho
  // poslední hodnotu dál. Zvlášť podle zařízení entity slotu a podle zařízení
  // entity baterie: denní min/max jsou šablony bez zařízení, jejich čidlo
  // prozradí jen baterie (a ta se čte méně často).
  uint32_t slotOfflineMask = 0;
  uint32_t slotBatteryOfflineMask = 0;
  bool homeAssistantOnline = false;
  // HA odpovídá, ale aspoň čtvrtina entit hodin je "unavailable" nebo
  // "unknown" (typicky vypadlá integrace). Ikona HA pak svítí oranžově.
  bool homeAssistantDegraded = false;
};

using BrightnessPreviewCallback = void (*)(uint8_t brightness);
using SettingsOpenCallback = void (*)();
using SettingsSaveCallback = void (*)(uint8_t clockStyle,
                                      uint8_t dayBrightness,
                                      uint8_t nightBrightness,
                                      bool automaticDayNight,
                                      bool secondRingEnabled,
                                      uint8_t secondEffect,
                                      bool animatedWeatherIcons,
                                      uint8_t weatherIconStyle,
                                      bool automaticFirmwareUpdate,
                                      uint8_t webMode);
using SettingsActionCallback = void (*)();
using RadarVisibilityCallback = void (*)(bool visible);
using RssVisibilityCallback = void (*)(bool visible);
using ForecastVisibilityCallback = void (*)(bool visible);
using RadarRangeCallback = void (*)(int8_t direction);

void clockDashboardInit(const ClockValues &values, uint8_t dayBrightness,
                        uint8_t nightBrightness, bool automaticDayNight,
                        BrightnessPreviewCallback brightnessPreview,
                        SettingsOpenCallback settingsOpen,
                        SettingsSaveCallback settingsSave,
                        SettingsActionCallback firmwareCheck,
                        SettingsActionCallback firmwareInstall,
                        RadarVisibilityCallback radarVisibility,
                        RadarRangeCallback radarRange,
                        RssVisibilityCallback rssVisibility,
                        ForecastVisibilityCallback forecastVisibility);
void clockDashboardLoop();
void clockDashboardShowSettings();
void clockDashboardShowSettingsPage(uint8_t page);
bool clockDashboardSettingsVisible();
// Zavře nastavení bez uložení; používá to podržení prstu, kterým se
// z nastavení odchází na sousední obrazovku.
void clockDashboardCloseSettings();
bool clockDashboardManualScreenChangeAllowed();
void clockDashboardSetNightMode(bool enabled);
bool clockDashboardNightModeEnabled();
uint8_t clockDashboardWeatherIconStyle(uint8_t configuredStyle);
// Dvojklepnutí přepíná denní a noční režim. Jedním klepnutím se přepínal, jenže
// se pletlo s podržením prstu, kterým se mění obrazovka.
void clockDashboardHandleDoubleTap();
bool clockDashboardRadarVisible();
void clockDashboardSetRadarVisible(bool visible);
// Krátká poznámka do stavového řádku meteoradaru, třeba "Déšť za 20 min".
// Patří jen na radar, ne na ostatní obrazovky se stejným řádkem: vysvětluje,
// proč se hodiny samy přepnuly. Prázdný řetězec ji zase schová.
void clockDashboardSetRainAlertNote(const char *note);
// Řádek výstrahy ČHMÚ nad rozsahem meteoradaru, obarvený podle stupně
// (2 žlutá, 3 oranžová, 4 červená): název jevu a za ním čas ("do 24:00").
// Nevejde-li se, zkrátí se jen název. Prázdný název řádek schová.
void clockDashboardSetRadarWarning(const char *event, const char *tail,
                                   uint8_t level);
bool clockDashboardRssVisible();
void clockDashboardSetRssVisible(bool visible);
// Kanál bez adresy nebo vypnutý se do rotace ani pod gesto nepustí.
void clockDashboardSetRssAvailable(bool available);
// Stav obrazovky zpráv. Při count == 0 se místo seznamu ukáže hláška;
// prázdná hláška znamená "načítám".
// updatedAt: kdy kanál vznikl (unixové sekundy), 0 = neznámo.
void clockDashboardSetRssStatus(const char *message, uint8_t count,
                                int64_t updatedAt);
// summary: text pro detail, který se otevře klepnutím na titulek.
void clockDashboardSetRssItem(size_t index, const char *title,
                              const char *time, const char *summary);
// Tažení prstu na otevřeném detailu zprávy ho zavře a vrátí seznam. Vrací
// false, když detail otevřený není a tažení patří někomu jinému.
bool clockDashboardSwipeRss();
// Otevřený detail drží obrazovku zpráv mimo automatické střídání.
bool clockDashboardRssDetailOpen();
// Zavře detail, na který se už dlouho nikdo nedíval. Volá se ze smyčky.
void clockDashboardMaintainRssDetail();
// --- Agenda z kalendáře -----------------------------------------------------
bool clockDashboardAgendaVisible();
void clockDashboardSetAgendaVisible(bool visible);
// Vypnutá obrazovka nebo prázdná adresa se do rotace ani pod gesto nepustí.
// Stránka se zakládá až při prvním zapnutí, takže vypnutá agenda nestojí ani
// jeden objekt LVGL.
void clockDashboardSetAgendaAvailable(bool available);
void clockDashboardSetAgendaVisibilityCallback(RssVisibilityCallback visibility);
// Při count == 0 se místo seznamu ukáže hláška. Prázdná hláška znamená buď
// "načítám", nebo - s ready - že kalendář opravdu nic nemá; text si obrazovka
// skládá sama, aby se přepnutím jazyka přeložil i on. Volá se před sérií
// clockDashboardSetAgendaItem().
void clockDashboardSetAgendaStatus(const char *message, uint8_t count,
                                   bool ready);
// Neprázdný day znamená, že událost otevírá nový den a dostane nad sebe
// hlavičku. Prázdný time znamená celodenní událost.
void clockDashboardSetAgendaItem(size_t index, const char *day,
                                 const char *time, const char *title,
                                 uint8_t calendar);
// Jména kalendářů do legendy, v pořadí, ve kterém je posílá server - index se
// shoduje s parametrem calendar u události, takže legenda i časy dostanou
// stejnou barvu. Bez jmen se legenda nekreslí.
// updated: kdy server naposled stáhl kalendáře, ukazuje se pod legendou.
void clockDashboardSetAgendaCalendars(const char *const *names, size_t count,
                                      const char *updated);
// --- Rozvrh a úkoly ---------------------------------------------------------
bool clockDashboardSchoolVisible();
// Tažení prstu na obrazovce Škola přepne mezi rozvrhem a stránkou se zprávami
// a známkami. Vrací false, když obrazovka Škola nesvítí nebo druhá stránka
// nemá data.
bool clockDashboardSwipeSchool();
// Na obrazovce předpovědi: tažení doleva (+1) ukáže dny, doprava (-1)
// naměřených 24 hodin, zpět vždy ke grafu. Vrací false, když předpověď není
// vidět nebo dál žádná stránka není.
bool clockDashboardSwipeForecast(int8_t direction);
void clockDashboardSetSchoolVisible(bool visible);
// Vypnutá obrazovka nebo prázdná adresa se do rotace ani pod gesto nepustí;
// stránka se zakládá až při prvním zapnutí.
void clockDashboardSetSchoolAvailable(bool available);
void clockDashboardSetSchoolVisibilityCallback(RssVisibilityCallback visibility);
// Předá obrazovce rozvrh. Bez feedu obrazovka ukáže `message`, nebo s prázdnou
// hláškou "načítám". Texty se z feedu opíšou hned, takže ukazatel smí ukazovat
// do mezipaměti služby jen po dobu volání. Vrací false, když stránka ještě
// není založená; volající pak data předá znovu.
struct SchoolFeed;
bool clockDashboardSetSchool(const SchoolFeed *feed, const char *message);

// Posledních nejvýš 16 přepnutí obrazovky a nočního režimu pro diagnostiku:
// sekundy od startu a kód (číslo obrazovky, 100 = den, 101 = noc).
size_t clockDashboardRecentEvents(uint32_t *seconds, uint8_t *codes, size_t capacity);
bool clockDashboardForecastVisible();
void clockDashboardSetForecastVisible(bool visible);
// Vypnutá obrazovka se do rotace ani pod gesto nepustí.
void clockDashboardSetForecastAvailable(bool available);
// Předá staženou předpověď obrazovce.
void clockDashboardSetForecast(const WeatherForecastData &forecast);
// Naměřených posledních 24 hodin ze serveru: stránka minulosti a uplynulé
// hodiny v grafu předpovědi. nullptr historii smaže; graf se vrátí k modelu.
void clockDashboardSetWeatherHistory(const WeatherHistoryData *history);
// Dokud předpověď nedorazila, drží obrazovku hláška. Text si obrazovka skládá
// sama, aby se přepnutím jazyka přeložil i on.
void clockDashboardSetForecastFailed(bool failed);
// --- Slunce a Měsíc ---------------------------------------------------------
// Časy jsou unixové sekundy; 0 znamená, že daný den událost nenastane.
// Úplněk nebo nov se od 48 hodin předem do 24 hodin potom ukazuje i s časem
// a druhá fáze se schová.
constexpr int64_t SKY_PHASE_BEFORE_SECONDS = 48LL * 60 * 60;
constexpr int64_t SKY_PHASE_AFTER_SECONDS = 24LL * 60 * 60;

struct ClockSkyData {
  bool valid = false;
  int64_t sunrise = 0;
  int64_t sunset = 0;
  // Občanské svítání a soumrak: střed Slunce 6° pod obzorem.
  int64_t civilDawn = 0;
  int64_t civilDusk = 0;
  // Bez východu i západu rozhoduje, jestli je polární den, nebo noc.
  bool sunUpAllDay = false;
  int dayLengthMinutes = 0;
  int64_t moonrise = 0;
  int64_t moonset = 0;
  // Měsíc je nahoře a zapadne až zítra; popisek to řekne.
  bool moonsetNextDay = false;
  float moonPhase = 0.0f;
  float moonIllumination = 0.0f;
  // Nejbližší úplněk a nov, včetně těch z posledních SKY_PHASE_AFTER_SECONDS.
  int64_t nextFullMoon = 0;
  int64_t nextNewMoon = 0;
  // Na jižní polokouli svítí dorůstající Měsíc zleva.
  bool southernHemisphere = false;
};

bool clockDashboardSkyVisible();
void clockDashboardSetSkyVisible(bool visible);
// Vypnutá obrazovka se do rotace ani pod gesto nepustí a její stránka vzniká
// až při prvním zapnutí.
void clockDashboardSetSkyAvailable(bool available);
void clockDashboardSetSky(const ClockSkyData &data);

// --- Radar letadel ----------------------------------------------------------
bool clockDashboardPlanesVisible();
void clockDashboardSetPlanesVisible(bool visible);
// Vypnutá obrazovka se do rotace ani pod gesto nepustí. Stránka se zakládá až
// při prvním zapnutí, takže vypnutý radar nestojí ani jeden objekt LVGL.
void clockDashboardSetPlanesAvailable(bool available);
void clockDashboardSetPlanesVisibilityCallback(RssVisibilityCallback visibility);
// Jedno klepnutí. Na mapě letadel vybere letadlo pod prstem nebo zavře jeho
// detail, na zprávách otevře detail zprávy pod prstem; na ostatních
// obrazovkách nedělá nic, protože denní režim přepíná dvojklepnutí.
void clockDashboardHandleSingleTap(int16_t x, int16_t y);
// Předá obrazovce hotový snímek radaru letadel i s detailem vybraného letu.
void clockDashboardSetPlanesSnapshot(const uint16_t *pixels, uint8_t shownCount,
                                     bool watchedVisible,
                                     const char *emergency, uint16_t rangeKm,
                                     const char *message, bool loading,
                                     bool haveAircraftData,
                                     const PlaneRadarDetail &detail);

// --- Družice -----------------------------------------------------------------
bool clockDashboardSatellitesVisible();
void clockDashboardSetSatellitesVisible(bool visible);
// Vypnutá obrazovka se do rotace ani pod gesto nepustí a její stránka vzniká
// až při prvním zapnutí. Klepnutí na obloze vybírá družici přes
// clockDashboardHandleSingleTap().
void clockDashboardSetSatellitesAvailable(bool available);
void clockDashboardSetSatellitesVisibilityCallback(
    RssVisibilityCallback visibility);
struct SatelliteSnapshot;
void clockDashboardSetSatellitesSnapshot(const SatelliteSnapshot &snapshot);
// Noční obloha, druhá stránka obrazovky družic. Tažení prstu přepíná mezi
// družicemi a oblohou, když je obloha zapnutá; upozornění na polární záři ji
// otevře samo. Po odchodu z obrazovky jsou první zase družice.
struct SkySnapshot;
void clockDashboardSetSkySnapshot(const SkySnapshot &sky);
bool clockDashboardSwipeSatellites();
bool clockDashboardSatellitesSkyPage();
void clockDashboardSetSatellitesSkyPage(bool sky);
void clockDashboardSetNightSkyAvailable(bool available);

// --- Doprava -----------------------------------------------------------------
bool clockDashboardTrafficVisible();
void clockDashboardSetTrafficVisible(bool visible);
// Vypnutá obrazovka nebo prázdná adresa se do rotace ani pod gesto nepustí;
// stránka vzniká až při prvním zapnutí.
void clockDashboardSetTrafficAvailable(bool available);
void clockDashboardSetTrafficVisibilityCallback(RssVisibilityCallback visibility);
struct TrafficSnapshot;
void clockDashboardSetTrafficSnapshot(const TrafficSnapshot &snapshot);
// Tažení prstu přepíná mapu, cesty s D1 a výstrahy s odjezdy (ta třetí jen
// tehdy, když je co ukázat). Vrací false, když doprava není vidět.
bool clockDashboardSwipeTraffic(int8_t direction);
bool clockDashboardTrafficMapPage();

// --- Rodokmen ----------------------------------------------------------------
bool clockDashboardFamilyNewsVisible();
void clockDashboardSetFamilyNewsVisible(bool visible);
void clockDashboardSetFamilyNewsAvailable(bool available);
void clockDashboardSetFamilyNewsVisibilityCallback(RssVisibilityCallback visibility);
struct FamilyNewsData;
// Převezme novinky vybraných stromů; když žádná není čerstvá, dá před ně
// dnešní výročí.
void clockDashboardSetFamilyNews(const FamilyNewsData &data, uint8_t treeMask);
// Bez dat: hláška místo seznamu (prázdná = načítá se).
void clockDashboardSetFamilyNewsMessage(const char *message);
bool clockDashboardFamilyNewsHasRows();
// Obrazovka se otevřela sama: ukáže tlačítko OK.
void clockDashboardSetFamilyNewsHeld(bool held);
// Trefilo klepnutí tlačítko OK?
bool clockDashboardFamilyNewsOkTap(int16_t x, int16_t y);
bool clockDashboardSwipeFamilyNews(int8_t direction);
// Rozečtená novinka na kulatém drží obrazovku proti střídání.
bool clockDashboardFamilyNewsDetailOpen();
void clockDashboardMaintainFamilyNews();

// --- Ovládání ----------------------------------------------------------------
bool clockDashboardControlsVisible();
void clockDashboardSetControlsVisible(bool visible);
// Vypnutá obrazovka, prázdný štítek nebo chybějící připojení k HA se do rotace
// ani pod gesto nepustí; stránka vzniká až při prvním zapnutí.
void clockDashboardSetControlsAvailable(bool available);
void clockDashboardSetControlsVisibilityCallback(RssVisibilityCallback visibility);
// Volá smyčka: převezme nový stav z HomeControlService a překreslí dlaždice.
void clockDashboardMaintainControls();

bool clockDashboardAutomaticRotationAllowed();
// Switch the bank inside the values clock without changing the screen/dot.
bool clockDashboardSwipeValues();
void clockDashboardSetWifiAddress(const char *ipAddress);
void clockDashboardSetFirmwareVersion(const char *version,
                                      bool updateAvailable);
// Notifikace z ovládacího API přes celou obrazovku (DisplayNotification.h).
// Show vrací false během aktualizace firmwaru; nová nahradí předchozí.
struct DisplayNotification;
bool clockDashboardShowNotification(const DisplayNotification &notification);
// Vrací true, když nějakou zavřela.
bool clockDashboardHideNotification();
bool clockDashboardNotificationVisible();

// Společný řádek o nedostupném zdroji dat (SourceHealth.h), třeba
// "Stará data · zdroj nedostupný · další pokus za 4 min". Leží nad stránkou na
// stejném místě na všech obrazovkách: na kulatém dole uprostřed, na 7" vlevo
// dole. Prázdný text řádek schová. Volající ho schovává sám pod nastavením,
// notifikací a aktualizací firmwaru.
void clockDashboardSetSourceStatus(const char *text);
void clockDashboardSetFirmwareUpdateActive(bool active);
void clockDashboardSetFirmwareUpdateBlack(bool black);
void clockDashboardSetFirmwareUpdateCountdown(uint8_t seconds);
void clockDashboardSetWebActive(bool active);
void clockDashboardSetWifiConnected(bool connected);
// Blesky v kruhu výstrahy. Ciferník ukáže blesk se vzdáleností nejbližšího
// úderu v řadě stavových ikon; neaktivní výstraha ho schová.
void clockDashboardSetLightningAlert(bool active, float nearestKm);
void clockDashboardSetWebMode(uint8_t mode);
// Poslední strana nastavení smaže zapomenuté heslo webu (po druhém klepnutí).
// Callback vrací false, když se heslo smazat nepodařilo.
using WebPasswordResetCallback = bool (*)();
void clockDashboardSetWebPasswordResetCallback(WebPasswordResetCallback callback);
void clockDashboardSetWebPasswordConfigured(bool configured);
void clockDashboardApplyConfiguration(const ClockConfig &config);
void clockDashboardApplyAppearance(const ClockAppearanceConfig &appearance);
void clockDashboardUpdate(const ClockValues &values);
void clockDashboardSetDate(const char *dateText);
// Jmeniny pro dnešek VELKÝMI písmeny, nebo nullptr/"" když se nemají zobrazit.
void clockDashboardSetNameday(const char *nameday);
void clockDashboardSetSecond(uint8_t second);
void clockDashboardSetTime(const char *timeText);
void clockDashboardSetWeatherAnimation(const uint8_t *gifData, size_t size,
                                       const char *iconKey);
void clockDashboardSetRadarSnapshot(const uint16_t *pixels,
                                    const char *frameTime, uint16_t radiusKm,
                                    const char *message, bool loading,
                                    bool fullPreparationInProgress,
                                    bool latestFrame,
                                    uint8_t currentFrameNumber,
                                    uint8_t animationFrameCount,
                                    uint16_t displayedRadiusKm, bool mapOnly);

#if HODINY_BOARD_LCD7
// Průběh slotu za 24 h z Home Assistantu: 96 hodnot po 15 minutách od
// nejstarší, NAN = mezera. Volá úloha HA, je bezpečné.
void clockDashboardLcd7StageHistory(size_t slot, const float *buckets, float dayLow, float dayHigh);
// Stav oblohy pro sloupec družic (úkazy, tma, Kp), i když je vidět jen
// stránka družic.
void clockDashboardLcd7SetSky(const SkySnapshot &sky);
// Tah po obrazovce 7", který si obrazovka vyřídí sama (sloupec družic,
// seznam zpráv); false, když ho má dostat kulatá logika.
bool clockDashboardLcd7Swipe(int8_t direction);
// Klepnutí na tečky obrazovek vpravo nahoře. True, když padlo na ně; screen
// je pak obrazovka pod tečkou, nebo UINT8_MAX, když se klepnutí zahazuje.
bool clockDashboardLcd7PageDotTap(int16_t x, int16_t y, uint8_t &screen);
#endif

#if !HODINY_BOARD_LCD7
// Klepnutí na tečky obrazovek nahoře na kruhu. True, když padlo na ně; screen
// je pak obrazovka pod tečkou, nebo UINT8_MAX, když se klepnutí zahazuje.
bool clockDashboardPageDotTap(int16_t x, int16_t y, uint8_t &screen);
#endif

#if HODINY_BOARD_LCD7 && !FIRMWARE_RELEASE
// Vyplní průběh hodnot ukázkou, aby šel screenshot dlaždic bez čekání 24 h.
void clockDashboardLcd7HistoryDemo();
// Ukázková agenda pro screenshot: 0 týden z návrhu, 1 přeplněný dnešek.
void clockDashboardLcd7AgendaDemo(uint8_t variant);
// Ukázkové zprávy pro screenshot: 0 pět z návrhu, 1 šest s dlouhým textem.
void clockDashboardLcd7RssDemo(uint8_t variant);
// Ukázkový rozvrh se školními zprávami pro screenshot.
void clockDashboardLcd7SchoolDemo();
#endif
