#include "AgendaLayout.h"
#include "MemoryCensus.h"
#include "AgendaParser.h"
#include "SchoolLayout.h"
#include "SchoolService.h"
#include "SatelliteService.h"
#include "FamilyNewsFeed.h"
#include "TrafficRender.h"
#include "TrafficService.h"
#include "HomeControlService.h"
#include "Astronomy.h"
#include "ClockDashboard.h"
#include "DashboardViewModels.h"
#include "OpenWeatherIcons.h"
#include "ForecastIcons.h"
#include "WeatherIconMapping.h"

#include <lvgl.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <new>
#include <esp_heap_caps.h>

#include "ClockFonts.h"
#include "ClockLvglMemory.h"
#include "RssParser.h"
#include "WeatherForecastChart.h"
#include "WeatherForecastLayout.h"
#include "Board.h"
#include "ChmiRadarService.h"
#include "DisplayDriver.h"
#include "FirmwareUpdateService.h"
#include "DisplayNotification.h"
#include "Lcd7Fonts.h"
#include "ForecastFan.h"
#include "HistoryChart.h"
#include "ForecastFanRing.h"
#include "RetroLcd.h"
#include "MapCanvas.h"
#include "PlaneIcon.h"


#if HODINY_BOARD_LCD7
// Domovská obrazovka 7" displeje, viz ClockDashboardLcd7.h na konci souboru.
namespace lcd7 {
void create();
void sync(bool force);
void fillHistoryDemo();
void radarFrameChanged(const uint16_t *pixels);
void stageHistory(size_t slot, const float *buckets, float dayLow, float dayHigh);
bool handleSwipe(int8_t direction);
void rssTap(int16_t x, int16_t y);
void controlsTap(int16_t x, int16_t y);
void planesFrameChanged(const uint16_t *pixels);
void trafficFrameChanged(const uint16_t *pixels);
void familyTap(int16_t x, int16_t y);
bool familyOkHit(int16_t x, int16_t y);
bool stageAtLeft();
void adaptSettings();
}  // namespace lcd7
#endif

// Ovládání (definice u konce souboru, před 7").
#if !HODINY_BOARD_LCD7
void familyRoundTap(int16_t x, int16_t y);
#endif
int controlsTileAt(int16_t x, int16_t y);
void clockDashboardMaintainControls();

namespace {
const lv_color_t COLOR_BACKGROUND = LV_COLOR_MAKE(0, 0, 0);
const lv_color_t COLOR_TEXT = LV_COLOR_MAKE(246, 246, 246);
const lv_color_t COLOR_MUTED = LV_COLOR_MAKE(181, 181, 181);
const lv_color_t COLOR_DIVIDER = LV_COLOR_MAKE(47, 47, 47);
const lv_color_t COLOR_OUTSIDE = LV_COLOR_MAKE(76, 203, 236);
const lv_color_t COLOR_ROOM = LV_COLOR_MAKE(255, 184, 67);
const lv_color_t COLOR_AIR = LV_COLOR_MAKE(101, 199, 68);
const lv_color_t COLOR_HUMIDITY = LV_COLOR_MAKE(63, 151, 219);
const lv_color_t COLOR_ERROR = LV_COLOR_MAKE(255, 72, 72);
constexpr int SECOND_DOT_COUNT = 60;
constexpr float SECOND_RING_RADIUS = 226.0f;
constexpr float PI_VALUE = 3.14159265358979323846f;
constexpr unsigned long SECOND_DOT_FADE_TOTAL_MS = 2000;
constexpr unsigned long SECOND_LINE_FADE_TOTAL_MS = 4000;
constexpr unsigned long SECOND_FADE_DOT_MS = 200;
constexpr unsigned long SECOND_FADE_START_SPAN_MS =
    SECOND_DOT_FADE_TOTAL_MS - SECOND_FADE_DOT_MS;
// Plynulé efekty držíme pod fyzickou obnovovací frekvencí panelu, aby se do
// jednoho snímku zbytečně neposílalo více různých stavů.
constexpr unsigned long SMOOTH_EFFECT_FRAME_MS = 40;
constexpr float SECOND_COMET_TRAIL_SECONDS = 12.0f;
constexpr unsigned long WEATHER_ANIMATION_REVEAL_DELAY_MS = 100;
constexpr float ANALOG_PI = 3.14159265358979323846f;
constexpr int ANALOG_CENTER_X = 240;
constexpr int ANALOG_CENTER_Y = 240;
constexpr int ANALOG_RING_RADIUS = 239;
// Jediný osový obdélník kolem šikmé ručičky může pokrýt desítky tisíc
// pixelů. Pevné pásy omezí překreslení na okolí skutečného tahu a současně
// udrží i starou a novou polohu všech ručiček pod 32 dirty oblastmi LVGL.
constexpr lv_coord_t ANALOG_HAND_INVALIDATION_STRIP = 96;
uint8_t activeClockStyle = CLOCK_STYLE_DIGITAL;
uint32_t analogToneColor = 0x00D6FF;
uint32_t analogHandToneColor = 0x00D6FF;
uint32_t analogCardinalAccentColor = 0xFFAB00;
bool analogCardinalAccentsEnabled = true;
bool analogOutlineHandsEnabled = false;
bool analogTintedDialEnabled = false;
bool analogTintedHandsEnabled = false;
bool analogMonochromeValuesEnabled = false;
bool analogValuesAboveHandsEnabled = false;
uint32_t analogDateColor = 0xB5B5B5;
uint32_t monochromeWeatherIconColor = 0xFFFFFF;
ClockConfig &dashboardRuntimeConfig = clockConfigAllocate();
bool dashboardRuntimeConfigAvailable = false;

bool analogLayoutEnabled() { return activeClockStyle == CLOCK_STYLE_ANALOG; }

uint8_t activeValuesPage = 0;

bool valuesLayoutEnabled() { return activeClockStyle == CLOCK_STYLE_VALUES; }

bool retroLayoutEnabled() { return activeClockStyle == CLOCK_STYLE_RETRO_LCD; }

// Analogový ciferník i retro LCD si překreslují jen to, co se změnilo
// (direct mode); digitální ciferník se kreslí celý.
bool partialRefreshLayout() {
  return analogLayoutEnabled() || retroLayoutEnabled();
}

lv_obj_t *timeLabel = nullptr;
lv_obj_t *dateLabel = nullptr;
lv_obj_t *namedayLabel = nullptr;
lv_obj_t *outsideTitleLabel = nullptr;
lv_obj_t *outsideIntegerLabel = nullptr;
lv_obj_t *outsideDecimalLabel = nullptr;
lv_obj_t *outsideUnitLabel = nullptr;
lv_obj_t *roomTitleLabel = nullptr;
lv_obj_t *roomIntegerLabel = nullptr;
lv_obj_t *roomDecimalLabel = nullptr;
lv_obj_t *roomUnitLabel = nullptr;
lv_obj_t *outsideIconLabel = nullptr;
lv_obj_t *roomIconLabel = nullptr;
lv_obj_t *co2TitleLabel = nullptr;
lv_obj_t *co2ValueLabel = nullptr;
lv_obj_t *co2UnitLabel = nullptr;
lv_obj_t *humidityTitleLabel = nullptr;
lv_obj_t *humidityValueLabel = nullptr;
lv_obj_t *humidityUnitLabel = nullptr;
lv_obj_t *weatherImage = nullptr;
lv_obj_t *roomWeatherImage = nullptr;
lv_obj_t *weatherAnimation = nullptr;
lv_obj_t *roomWeatherAnimation = nullptr;
lv_obj_t *wifiStatusLabel = nullptr;
lv_obj_t *statusLabel = nullptr;
lv_obj_t *webStatusLabel = nullptr;
// Upozornění na blesky v kruhu výstrahy: blesk a vzdálenost nejbližšího úderu.
lv_obj_t *lightningStatusLabel = nullptr;
lv_obj_t *dashboardContent = nullptr;
lv_obj_t *valuesPage = nullptr;
lv_obj_t *valuesTimeLabel = nullptr;
lv_obj_t *valuesDateLabel = nullptr;
lv_obj_t *valuesNamedayLabel = nullptr;
// Výstraha před blesky na ciferníku HODNOTY, který nemá řadu stavových ikon.
lv_obj_t *valuesLightningLabel = nullptr;
lv_obj_t *valueSlotTitleLabels[CLOCK_VALUE_PAGE_SLOT_COUNT] = {};
lv_obj_t *valueSlotValueLabels[CLOCK_VALUE_PAGE_SLOT_COUNT] = {};
// Prázdná baterie vedle názvu slotu, viditelná jen při slabé baterii čidla.
lv_obj_t *valueSlotBatteryIcons[CLOCK_VALUE_PAGE_SLOT_COUNT] = {};
// Kořen obrazovky se drží kvůli stránce předpovědi, která se zakládá až při
// prvním zapnutí - do té doby nestojí ani jeden objekt LVGL.
lv_obj_t *dashboardScreen = nullptr;
lv_obj_t *forecastPage = nullptr;
lv_obj_t *planesPage = nullptr;
// Obrazovka radaru letadel je založená. Na 2,1" totéž co planesPage !=
// nullptr; 7" kulatou stránku nezakládá (mapa, sloupec i detail jsou jeho).
bool planesScreenCreated = false;
lv_obj_t *planesCanvas = nullptr;
lv_obj_t *planesClockLabel = nullptr;
lv_obj_t *planesStatusLabel = nullptr;
lv_obj_t *planesRangeLabel = nullptr;
// Detail vybraného letadla. Panel je LVGL, ne kresba do bufferu: potřebuje
// pořádné písmo, malá písmena i diakritiku, což drobné mapové písmo neumí.
lv_obj_t *planesDetailPanel = nullptr;
lv_obj_t *planesDetailTitle = nullptr;
lv_obj_t *planesDetailClose = nullptr;
constexpr uint8_t PLANES_DETAIL_ROW_COUNT = 6;
// Řádek s typem letadla. Hned pod ním leží registrace, takže se řádky za ním
// posunou o její výšku níž.
constexpr uint8_t PLANES_DETAIL_TYPE_ROW = 4;
lv_obj_t *planesDetailRows[PLANES_DETAIL_ROW_COUNT] = {};
lv_obj_t *planesDetailRegistration = nullptr;
lv_obj_t *planesDetailRouteFrom = nullptr;
lv_obj_t *planesDetailRouteTo = nullptr;
lv_obj_t *planesDetailSignalLost = nullptr;
#if HODINY_BOARD_LCD7
// Poslední snímek radaru letadel pro sloupec 7"; kulatý má totéž v popiscích
// s pevnými barvami, které by v noci nebyly červené.
struct PlanesLcd7State {
  uint8_t shownCount = 0;
  bool watchedVisible = false;
  char emergency[6] = "";
  uint16_t rangeKm = 0;
  char message[64] = "";
  bool loading = false;
  bool haveAircraftData = false;
  bool havePixels = false;
  uint32_t revision = 0;
} planesLcd7;
#endif
bool planesFeatureAvailable = false;
// Obrazovka družic: obloha přijde hotová ze SatelliteService, text kolem je
// LVGL stejně jako u radaru letadel.
lv_obj_t *satellitesPage = nullptr;
lv_obj_t *satellitesCanvas = nullptr;
lv_obj_t *satellitesClockLabel = nullptr;
lv_obj_t *satellitesStatusLabel = nullptr;
lv_obj_t *satellitesPassLabel = nullptr;
#if HODINY_BOARD_LCD7
// Nadcházející přelety a poslední stav oblohy pro sloupec družic 7".
SatellitePass satellitesLcd7Passes[SatelliteSnapshot::MAX_LISTED_PASSES];
uint8_t satellitesLcd7PassCount = 0;
SkySnapshot *skyLcd7 = nullptr;
uint32_t skyLcd7Revision = 0;
#endif
lv_obj_t *satellitesDetailPanel = nullptr;
lv_obj_t *satellitesDetailTitle = nullptr;
lv_obj_t *satellitesDetailClose = nullptr;
constexpr uint8_t SATELLITES_DETAIL_ROW_COUNT = 6;
lv_obj_t *satellitesDetailRows[SATELLITES_DETAIL_ROW_COUNT] = {};
lv_obj_t *satellitesDetailLost = nullptr;
bool satellitesFeatureAvailable = false;
// Obrazovka Doprava: mapa přijde hotová z TrafficService, text kolem i obě
// textové stránky jsou LVGL. Stránky se přepínají tažením prstu; tečka
// obrazovky se nemění.
enum TrafficPage : uint8_t {
  TRAFFIC_PAGE_MAP = 0,
  TRAFFIC_PAGE_DRIVES = 1,
  TRAFFIC_PAGE_NOTICES = 2,
  TRAFFIC_PAGE_COUNT = 3,
};
lv_obj_t *trafficPage = nullptr;
lv_obj_t *trafficCanvas = nullptr;
// Roste s každým snímkem dopravy, pro dopravu 7".
uint32_t trafficRevision = 0;
lv_obj_t *trafficClockLabel = nullptr;
lv_obj_t *trafficTitleLabel = nullptr;
lv_obj_t *trafficStatusLabel = nullptr;
// Textové stránky: řádky se zakládají jednou a jen se plní a posouvají.
lv_obj_t *trafficTextPanel = nullptr;
constexpr uint8_t TRAFFIC_TEXT_ROW_COUNT = 16;
lv_obj_t *trafficTextRows[TRAFFIC_TEXT_ROW_COUNT] = {};
bool trafficFeatureAvailable = false;
// Obrazovka Rodokmen (definice u konce souboru, před 7").
lv_obj_t *familyPage = nullptr;
bool familyFeatureAvailable = false;
uint8_t trafficPageShown = TRAFFIC_PAGE_MAP;
// Poslední snímek kvůli překreslení po přepnutí stránky. Leží v PSRAM.
TrafficSnapshot *trafficLastSnapshot = nullptr;
// Obrazovka Ovládání: dlaždice vypínačů a světel se štítkem HA. Stav nese
// HomeControlService; snímek (v PSRAM) se kopíruje jen při změně.
lv_obj_t *controlsPage = nullptr;
bool controlsFeatureAvailable = false;
HomeControlSnapshot *controlsSnapshot = nullptr;
// Roste s každým novým snímkem ovládání, pro 7".
uint32_t controlsRevision = 0;
constexpr uint8_t ROUND_CONTROLS_TILES = 4;
lv_obj_t *controlsTitleLabel = nullptr;
lv_obj_t *controlsStatusLabel = nullptr;
lv_obj_t *controlsTiles[ROUND_CONTROLS_TILES] = {};
lv_obj_t *controlsTileNames[ROUND_CONTROLS_TILES] = {};
lv_obj_t *controlsTileStates[ROUND_CONTROLS_TILES] = {};
// Druhá stránka obrazovky družic: noční obloha. Přepíná se tažením prstu,
// stejně jako stránky hodnot nebo školy; tečka obrazovky se nemění.
bool nightSkyAvailable = false;
bool satellitesSkyPage = false;
// Jména těles píše LVGL, protože pixelové písmo mapy diakritiku neumí;
// služba jen řekne, kam.
lv_obj_t *skyBodyLabels[SKY_MAX_BODIES] = {};
lv_obj_t *skyEventLabels[SKY_MAX_EVENTS] = {};
lv_obj_t *rssPage = nullptr;
lv_obj_t *agendaPage = nullptr;
// Obrazovka agendy je založená. Na 2,1" totéž co agendaPage != nullptr; 7"
// kulatou stránku nezakládá a kreslí agendu sám z modelu.
bool agendaScreenCreated = false;
lv_obj_t *agendaHeaderLabel = nullptr;
lv_obj_t *agendaStatusLabel = nullptr;
lv_obj_t *agendaLegendLabel = nullptr;
// Pod legendou: kdy server naposled stáhl kalendáře.
lv_obj_t *agendaUpdatedLabel = nullptr;
char agendaUpdated[AGENDA_UPDATED_LENGTH] = "";
lv_obj_t *agendaDayLabels[CLOCK_AGENDA_MAX_ITEMS] = {};
// Čas a název stojí ve dvou sloupcích, ne v jednom štítku s recolor značkou:
// jeden štítek se nedá zarovnat do mřížky, protože písmo není neproporcionální.
lv_obj_t *agendaTimeLabels[CLOCK_AGENDA_MAX_ITEMS] = {};
lv_obj_t *agendaTitleLabels[CLOCK_AGENDA_MAX_ITEMS] = {};
// Texty, počet řádků, začátky dnů a kalendáře řádků drží model agendy
// (viewModels().agenda); kalendář řádku i proto, že noční paleta časy
// přebarvuje a bez indexu by se po návratu do dne slily do jedné barvy.
// Řádek, který místo události nese tři tečky, protože poslední zobrazený den
// pokračuje za okrajem. -1 = žádný. Drží se kvůli přebarvení v noční paletě.
int agendaEllipsisRow = -1;
size_t agendaCalendarCount = 0;
char agendaCalendarNames[AGENDA_MAX_CALENDARS][AGENDA_CALENDAR_NAME_LENGTH] = {};
lv_obj_t *rssHeaderLabel = nullptr;
lv_obj_t *rssStatusLabel = nullptr;
// Kolik zpráv dashboard drží: kulatý jich ukáže nejvýš CLOCK_RSS_MAX_ITEMS,
// 7" až RSS_MAX_ITEMS v posouvaném seznamu.
constexpr size_t DASHBOARD_RSS_ITEMS = HODINY_BOARD_LCD7 ? RSS_MAX_ITEMS : CLOCK_RSS_MAX_ITEMS;
lv_obj_t *rssTitleLabels[DASHBOARD_RSS_ITEMS] = {};
// Jen položky s časem nesou recolor značku, kterou přebarvuje applyRssColors().
bool rssItemHasTime[DASHBOARD_RSS_ITEMS] = {};
uint8_t rssVisibleItemCount = 0;
// Pod zprávami: kdy kanál vznikl. Popisek dne se skládá až při kreslení, aby
// se o půlnoci sám přepsal na VČERA.
lv_obj_t *rssUpdatedLabel = nullptr;
int64_t rssUpdatedAt = 0;
bool rssFooterShown = false;
// Detail zprávy po klepnutí na titulek: celá obrazovka nad seznamem, zpátky
// se jde tažením prstu. Texty všech řádků leží v PSRAM, protože kanál je
// posílá jen jednou za obnovení, a vnitřní RAM na půl kilobajtu na řádek
// nestačí (viz TLS).
struct RssDetailText {
  char title[RSS_TITLE_LENGTH];
  char time[8];
  char summary[RSS_SUMMARY_LENGTH];
};
RssDetailText *rssDetailTexts = nullptr;
lv_obj_t *rssDetailPanel = nullptr;
lv_obj_t *rssDetailTimeLabel = nullptr;
lv_obj_t *rssDetailTitleLabel = nullptr;
lv_obj_t *rssDetailSummaryLabel = nullptr;
bool rssDetailOpen = false;
unsigned long rssDetailOpenedAt = 0;
// Roste s každou změnou zpráv, pro zprávy 7" (stejně jako revize agendy).
uint32_t rssRevision = 0;
lv_obj_t *radarPage = nullptr;
lv_obj_t *radarCanvas = nullptr;
// Pás pod ukazatelem obrazovek: čas a venkovní teplota. Stejná informace na
// stejném místě jako na ostatních obrazovkách, aby se radar nemusel opouštět
// jen kvůli pohledu na hodiny.
lv_obj_t *radarClockLabel = nullptr;
lv_obj_t *radarRainLabel = nullptr;
// Výstraha ČHMÚ nad rozsahem radaru, obarvená podle stupně.
lv_obj_t *radarWarningLabel = nullptr;
// Řádek o snímku animace - "NYNÍ 14:35" nebo "-25 min 14:10".
lv_obj_t *radarTitleLabel = nullptr;
// Rozsah patří dolů pod mapu, hned nad svoje tečky.
lv_obj_t *radarRangeLabel = nullptr;
// Tečky místo pruhu: jedna na snímek animace nahoře, jedna na rozsah dole.
// Horní řada tak rovnou ukazuje, kolik snímků je připravených, a spodní, kde
// v řadě rozsahů se člověk právě nachází.
constexpr uint8_t RADAR_FRAME_DOT_CAPACITY = 15;
constexpr uint8_t RADAR_RANGE_DOT_COUNT = 5;
lv_obj_t *radarFrameDots[RADAR_FRAME_DOT_CAPACITY] = {};
lv_obj_t *radarRangeDots[RADAR_RANGE_DOT_COUNT] = {};
// Tečky leží přímo na mapě. Nad hustými srážkami by šedá i červená zanikly,
// proto má každá řada pod sebou stejný tmavý podklad jako popisek nahoře.
lv_obj_t *radarFrameDotsBacking = nullptr;
lv_obj_t *radarRangeDotsBacking = nullptr;
// Musí souhlasit s pořadím rozsahů v handleRadarRangeChange().
constexpr uint16_t RADAR_RANGE_DOT_RADII[RADAR_RANGE_DOT_COUNT] = {25, 50, 100,
                                                                   200, 0};
bool radarFullPreparationInProgress = false;
lv_obj_t *radarStatusLabel = nullptr;

// Ukazatel obrazovek. Leží nad všemi stránkami, ne v jedné z nich - jinak by
// z něj byl ukazatel jediné obrazovky. Pořadí teček odpovídá pořadí, ve kterém
// se obrazovky střídají, tedy tomu z konfigurace.
constexpr uint8_t SCREEN_DOT_COUNT = CLOCK_SCREEN_ORDER_COUNT;
lv_obj_t *screenDots[SCREEN_DOT_COUNT] = {};
lv_obj_t *screenDotsBacking = nullptr;
// Vteřinový prstenec má poloměr 226 a jeho největší tečka (kometa při velikosti
// 10) sahá k y=20. Pás teček tedy začíná až na y=22 a má užší podklad než řady
// na radaru, aby se pod něj vešla i hlavička obrazovky zpráv.
constexpr int SCREEN_DOT_OFFSET_Y = -212;
constexpr int SCREEN_DOT_BACKING_PADDING = 4;

// Pásy radarové obrazovky odshora dolů, v pořadí ukazatel obrazovek - čas
// a teplota - tečky snímků - čas snímku. Rozestupy vycházejí z MeteoPlaneRadar,
// jen přepočtené na střed prvku místo horního okraje textu a roztažené o to,
// oč je zdejší písmo vyšší než vestavěné GFX. Čísla musí sedět s výškami
// clock_czech_20 (24 px) a clock_czech_16 (20 px) plus 2 px odsazení nahoře
// i dole - jinak si dva pásy vlezou do sebe.
// Mezera mezi datem, časem a venkovní teplotou ve stavovém řádku. Sdílí ji
// radar i hlavička předpovědi, aby na obou obrazovkách seděl stejný odstup;
// mezery jsou v proporcionálním písmu úzké, takže jich pár musí být.
constexpr char STATUS_LINE_GAP[] = "      ";
// Svislá poloha řádku s datem, časem a teplotou na všech obrazovkách, které ho
// mají. Musí být jedna: při přepínání obrazovek by jinak řádek poskakoval.
// Horní okraj (s podkladem radaru -202) se nesmí dotknout podkladu ukazatele
// obrazovek a spodní (-176) obsahu pod ním - pás agendy začíná na -172.
constexpr int STATUS_LINE_Y = -188;
constexpr int RADAR_FRAME_DOTS_OFFSET_Y = -162;
constexpr int RADAR_FRAME_LABEL_OFFSET_Y = -140;
// Poznámka o dešti má vlastní řádek pod popiskem snímku: ve stavovém řádku
// vedle data, času a teploty se nevešla.
constexpr int RADAR_RAIN_LABEL_OFFSET_Y = -112;
// Výstraha ČHMÚ stojí nad rozsahem ve stejném stylu jako popisek snímku,
// jen s rámečkem v barvě stupně. Rozsah (písmo 20) začíná na +150.
constexpr int RADAR_WARNING_LABEL_OFFSET_Y = 134;
// Na 134 px pod středem je kruh displeje široký 395 px; bez okrajů, rámečku
// a rezervy zbude na text 350.
constexpr lv_coord_t RADAR_WARNING_MAX_TEXT_WIDTH = 350;
constexpr int RADAR_RANGE_LABEL_OFFSET_Y = 164;
constexpr int RADAR_RANGE_DOTS_OFFSET_Y = 190;
// Stavový řádek se dá vypnout; ostatní pásy jsou pevná výbava obrazovky.
bool radarStatusLineEnabled = true;
// Poznámka o blížícím se dešti. Ukazuje se jen na meteoradaru, protože jen
// tam dává smysl: říká, proč se hodiny samy přepnuly.
char rainAlertNote[24] = "";
// Řádek výstrahy ČHMÚ: název jevu, zbytek s časem a stupeň (2 žlutá,
// 3 oranžová, 4 červená).
char radarWarningEvent[64] = "";
char radarWarningTail[48] = "";
uint8_t radarWarningLevel = 0;
lv_obj_t *settingsPage = nullptr;
lv_obj_t *dayBrightnessSlider = nullptr;
lv_obj_t *nightBrightnessSlider = nullptr;
lv_obj_t *dayBrightnessValueLabel = nullptr;
lv_obj_t *nightBrightnessValueLabel = nullptr;
lv_obj_t *automaticDayNightSwitch = nullptr;
lv_obj_t *secondModeDropdown = nullptr;
lv_obj_t *weatherIconModeDropdown = nullptr;
lv_obj_t *automaticUpdateSwitch = nullptr;
lv_obj_t *webModeDropdown = nullptr;
constexpr uint8_t SETTINGS_PAGE_COUNT = 5;
// Strana s IP, pamětí a firmwarem; údaje se obnovují, jen když je vidět.
constexpr uint8_t SETTINGS_PAGE_SYSTEM = 3;
lv_obj_t *settingsContent[SETTINGS_PAGE_COUNT] = {};
// Poslední strana: stav hesla webu a jeho smazání.
lv_obj_t *webPasswordTitleLabel = nullptr;
lv_obj_t *webPasswordStateLabel = nullptr;
lv_obj_t *webPasswordResetButton = nullptr;
lv_obj_t *webPasswordResetLabel = nullptr;
lv_obj_t *webPasswordHintLabel = nullptr;
lv_obj_t *settingsPreviousButton = nullptr;
lv_obj_t *settingsNextButton = nullptr;
lv_obj_t *settingsPageNumberLabel = nullptr;
lv_obj_t *clockStyleTitleLabel = nullptr;
lv_obj_t *digitalClockStyleCard = nullptr;
lv_obj_t *analogClockStyleCard = nullptr;
lv_obj_t *valuesClockStyleCard = nullptr;
lv_obj_t *digitalClockStyleLabel = nullptr;
lv_obj_t *analogClockStyleLabel = nullptr;
lv_obj_t *valuesClockStyleLabel = nullptr;
lv_obj_t *deviceInfoLabel = nullptr;
lv_obj_t *firmwareStatusLabel = nullptr;
lv_obj_t *firmwareCheckButton = nullptr;
lv_obj_t *firmwareInstallButton = nullptr;
lv_obj_t *dayBrightnessTitleLabel = nullptr;
lv_obj_t *nightBrightnessTitleLabel = nullptr;
lv_obj_t *automaticDayNightTitleLabel = nullptr;
lv_obj_t *weatherIconModeTitleLabel = nullptr;
lv_obj_t *secondModeTitleLabel = nullptr;
lv_obj_t *webModeTitleLabel = nullptr;
lv_obj_t *automaticUpdateTitleLabel = nullptr;
lv_obj_t *firmwareCheckLabel = nullptr;
lv_obj_t *firmwareInstallLabel = nullptr;
lv_obj_t *wifiAddressLabel = nullptr;
lv_obj_t *firmwareVersionLabel = nullptr;
lv_obj_t *firmwareUpdateOverlay = nullptr;
lv_obj_t *firmwareUpdateTitleLabel = nullptr;
lv_obj_t *firmwareUpdateCountdownLabel = nullptr;
lv_obj_t *analogDialLayer = nullptr;
lv_obj_t *analogHandsLayer = nullptr;
lv_obj_t *analogOutsideTitleLabel = nullptr;
lv_obj_t *analogOutsideValueLabel = nullptr;
lv_obj_t *analogOutsideDecimalLabel = nullptr;
lv_obj_t *analogOutsideUnitLabel = nullptr;
lv_obj_t *analogRoomTitleLabel = nullptr;
lv_obj_t *analogRoomValueLabel = nullptr;
lv_obj_t *analogRoomDecimalLabel = nullptr;
lv_obj_t *analogRoomUnitLabel = nullptr;
lv_obj_t *analogMetricATitleLabel = nullptr;
lv_obj_t *analogMetricAValueLabel = nullptr;
lv_obj_t *analogMetricAUnitLabel = nullptr;
lv_obj_t *analogMetricBTitleLabel = nullptr;
lv_obj_t *analogMetricBValueLabel = nullptr;
lv_obj_t *analogMetricBUnitLabel = nullptr;
lv_obj_t *analogMetricDivider = nullptr;

struct AnalogDialRun {
  uint16_t length;
  lv_color_t color;
};

struct AnalogDialCache {
  uint32_t *rowOffsets = nullptr;
  AnalogDialRun *runs = nullptr;
  uint32_t runCount = 0;
};

AnalogDialCache analogDialCache;
lv_obj_t *digitalAirArc = nullptr;
lv_obj_t *digitalAirStem = nullptr;
lv_obj_t *digitalAirLeftLeg = nullptr;
lv_obj_t *digitalAirRightLeg = nullptr;
lv_obj_t *digitalMetricDivider = nullptr;
lv_obj_t *digitalBottomDivider = nullptr;
lv_obj_t *secondDots[SECOND_DOT_COUNT] = {};
lv_obj_t *secondLineBackgroundArc = nullptr;
lv_obj_t *secondLineFadeArc = nullptr;
lv_obj_t *secondLineActiveArc = nullptr;
lv_obj_t *secondLineActiveBridge = nullptr;
lv_obj_t *secondCometHead = nullptr;
int16_t secondDotCenterX[SECOND_DOT_COUNT] = {};
int16_t secondDotCenterY[SECOND_DOT_COUNT] = {};
lv_point_t secondLineActiveBridgePoints[2] = {};
uint8_t displayedSecond = 255;
unsigned long secondTickStartedAt = 0;
bool secondFadeActive = false;
unsigned long secondFadeStartedAt = 0;
unsigned long lastSecondFadeFrameAt = 0;
bool settingsVisible = false;
bool suppressNextDashboardClick = false;
unsigned long suppressDashboardClickUntil = 0;
// Ciferník, radar a zprávy se střídají na jednom místě. Držet to jako jeden
// stav je bezpečnější než dvě nezávislé viditelnosti, které by se mohly
// odkrýt naráz.
// Čísla odpovídají ClockOrderedScreen, takže se jimi dá indexovat pořadí
// obrazovek uložené v konfiguraci.
enum DashboardScreen : uint8_t {
  DASHBOARD_SCREEN_CLOCK = CLOCK_SCREEN_CLOCK,
  DASHBOARD_SCREEN_RADAR = CLOCK_SCREEN_RADAR,
  DASHBOARD_SCREEN_RSS = CLOCK_SCREEN_RSS,
  DASHBOARD_SCREEN_FORECAST = CLOCK_SCREEN_FORECAST,
  DASHBOARD_SCREEN_PLANES = CLOCK_SCREEN_PLANES,
  DASHBOARD_SCREEN_AGENDA = CLOCK_SCREEN_AGENDA,
  DASHBOARD_SCREEN_SKY = CLOCK_SCREEN_SKY,
  DASHBOARD_SCREEN_SCHOOL = CLOCK_SCREEN_SCHOOL,
  DASHBOARD_SCREEN_SATELLITES = CLOCK_SCREEN_SATELLITES,
  DASHBOARD_SCREEN_TRAFFIC = CLOCK_SCREEN_TRAFFIC,
  DASHBOARD_SCREEN_CONTROLS = CLOCK_SCREEN_CONTROLS,
  DASHBOARD_SCREEN_FAMILY_NEWS = CLOCK_SCREEN_FAMILY_NEWS,
};
uint8_t activeScreen = DASHBOARD_SCREEN_CLOCK;
bool radarFeatureAvailable = true;
bool rssFeatureAvailable = false;
bool agendaFeatureAvailable = false;
bool forecastFeatureAvailable = false;
bool nightModeEnabled = false;
uint8_t nightVisualMode = CLOCK_NIGHT_VISUAL_RED;
bool automaticDayNightEnabled = true;
uint8_t savedDayBrightness = 35;
uint8_t savedNightBrightness = 10;
bool secondRingEnabled = true;
uint8_t secondEffect = CLOCK_SECOND_EFFECT_DOTS;
uint32_t secondRingBackgroundColor = 0xFFFFFF;
uint8_t secondRingBackgroundBrightness = 0;
uint8_t secondRingBackgroundDotSize = 3;
uint8_t secondDotSize = 3;
uint32_t secondDotColor = 0xFFFFFF;
uint32_t leftWeatherIconColor = 0xFFFFFF;
uint32_t rightWeatherIconColor = 0xFFFFFF;
uint8_t secondDotBrightness = 175;
uint32_t timeColor = 0xF6F6F6;
uint32_t dateColor = 0xB5B5B5;
uint8_t timeFont = CLOCK_TIME_FONT_BARLOW;
uint8_t language = CLOCK_LANGUAGE_CZECH;
bool outsideUsesWeatherIcon = true;
bool roomUsesWeatherIcon = false;
bool homeAssistantStatusRelevant = true;
char outsideUnit[16] = "°C";
char roomUnit[16] = "°C";
uint8_t outsideDecimals = 1;
uint8_t roomDecimals = 1;
bool weatherConfigured = false;
bool outsideConfigured = false;
bool roomConfigured = false;
bool metricAConfigured = false;
bool metricBConfigured = false;
bool weatherAnimationAvailable = false;
bool animatedWeatherIconsEnabled = true;
uint8_t configuredWeatherIconStyle = CLOCK_WEATHER_ICON_STYLE_MONOCHROME;

uint8_t selectedSecondMode() {
  return secondRingEnabled ? secondEffect + 1 : 0;
}

void applySelectedSecondMode(uint8_t selected) {
  secondRingEnabled = selected != 0;
  if (secondRingEnabled) {
    secondEffect = constrain(
        static_cast<uint8_t>(selected - 1),
        static_cast<uint8_t>(CLOCK_SECOND_EFFECT_DOTS),
        static_cast<uint8_t>(CLOCK_SECOND_EFFECT_COMET));
  }
}

uint8_t selectedWeatherIconMode() {
  if (!animatedWeatherIconsEnabled) return 0;
  if (configuredWeatherIconStyle == CLOCK_WEATHER_ICON_STYLE_FLAT) return 1;
  if (configuredWeatherIconStyle == CLOCK_WEATHER_ICON_STYLE_LINE) return 2;
  return 3;
}

void applySelectedWeatherIconMode(uint8_t selected) {
  animatedWeatherIconsEnabled = selected != 0;
  if (selected == 1) {
    configuredWeatherIconStyle = CLOCK_WEATHER_ICON_STYLE_FLAT;
  } else if (selected == 2) {
    configuredWeatherIconStyle = CLOCK_WEATHER_ICON_STYLE_LINE;
  } else {
    configuredWeatherIconStyle = CLOCK_WEATHER_ICON_STYLE_MONOCHROME;
  }
}
bool weatherAnimationRevealPending = false;
unsigned long weatherAnimationRevealAt = 0;
bool firmwareUpdateActive = false;
uint8_t settingsPageIndex = 0;
// Tlačítka Zrušit a Uložit; na 7" je adaptSettings() přestaví na textová.
lv_obj_t *settingsCancelButton = nullptr;
lv_obj_t *settingsSaveButton = nullptr;
uint8_t settingsSelectedClockStyle = CLOCK_STYLE_DIGITAL;
uint8_t selectedWebMode = 0;
bool automaticFirmwareUpdateEnabled = false;
bool displayedCanInstall = false;
unsigned long lastSettingsInfoRefreshAt = 0;
char displayedDeviceInfo[64] = "";
char displayedFirmwareStatus[160] = "";
char weatherAnimationKey[48] = "";
char leftWeatherDecoderKey[48] = "";
char rightWeatherDecoderKey[48] = "";
lv_img_dsc_t weatherAnimationSource = {};
bool webActive = false;
bool wifiConnected = false;
bool lightningAlertActive = false;
uint8_t timeColonEffect = CLOCK_TIME_COLON_STEADY;
char displayedTimeText[6] = "--:--";
uint32_t lastRenderedTimeColonColor = UINT32_MAX;
ClockValues currentValues;
ClockSideValueConfig leftValueConfig;
ClockSideValueConfig rightValueConfig;
ClockMetricConfig metricAConfig;
ClockMetricConfig metricBConfig;
ClockMetricColorScale leftValueColorScale;
ClockMetricColorScale rightValueColorScale;
ClockMetricColorScale metricAColorScale;
ClockMetricColorScale metricBColorScale;
BrightnessPreviewCallback brightnessPreviewCallback = nullptr;
SettingsOpenCallback settingsOpenCallback = nullptr;
SettingsSaveCallback settingsSaveCallback = nullptr;
SettingsActionCallback firmwareCheckCallback = nullptr;
SettingsActionCallback firmwareInstallCallback = nullptr;
RadarVisibilityCallback radarVisibilityCallback = nullptr;
RssVisibilityCallback rssVisibilityCallback = nullptr;
// Agenda se registruje zvlášť, stejně jako radar letadel: obrazovka vzniká až
// při prvním zapnutí, takže ji clockDashboardInit() ještě nemusí znát.
RssVisibilityCallback agendaVisibilityCallback = nullptr;
ForecastVisibilityCallback forecastVisibilityCallback = nullptr;
RadarRangeCallback radarRangeCallback = nullptr;
RssVisibilityCallback planesVisibilityCallback = nullptr;
RssVisibilityCallback satellitesVisibilityCallback = nullptr;
RssVisibilityCallback trafficVisibilityCallback = nullptr;
RssVisibilityCallback controlsVisibilityCallback = nullptr;
RssVisibilityCallback familyVisibilityCallback = nullptr;
WebPasswordResetCallback webPasswordResetCallback = nullptr;
bool webPasswordConfigured = false;
// Smazání chce druhé klepnutí do pěti sekund; 0 = nepotvrzuje se.
constexpr unsigned long WEB_PASSWORD_RESET_CONFIRM_MS = 5000;
unsigned long webPasswordResetArmedUntil = 0;
enum class WebPasswordResetResult : uint8_t { None, Cleared, Failed };
WebPasswordResetResult webPasswordResetResult = WebPasswordResetResult::None;

bool redNightVisualEnabled() {
  return nightModeEnabled && nightVisualMode == CLOCK_NIGHT_VISUAL_RED;
}

// Ikona HA: červená bez odpovědi, oranžová, když HA odpovídá, ale velká část
// entit hodin je nedostupná (vypadlá integrace), jinak barva spojení.
lv_color_t homeAssistantStatusColor(lv_color_t connected) {
  if (!currentValues.homeAssistantOnline) return COLOR_ERROR;
  return currentValues.homeAssistantDegraded ? COLOR_ROOM : connected;
}

// Rozvržení 7": datum, hodnoty, ikonu počasí, stavové ikony a tečky obrazovek
// ukazuje pravý sloupec (ClockDashboardLcd7.h), takže v kulatém ciferníku
// zůstanou jen ručičky a značky. Řádek s časem a počet družic s přelety nad
// mapou družic nahrazuje lišta a sloupec vpravo. Kulatý kód tyhle popisky na
// 7" vůbec neodkrývá, místo aby je 7" po každé změně znovu schovával.
constexpr bool ROUND_DIAL_INFO_SHOWN = !HODINY_BOARD_LCD7;
constexpr bool ROUND_SATELLITES_TEXT_SHOWN = !HODINY_BOARD_LCD7;

static_assert(AGENDA_MAX_ITEMS == CLOCK_AGENDA_MAX_ITEMS,
              "model agendy musí pojmout všechny řádky");

// Texty obrazovek bez LVGL (DashboardViewModels.h). Zakládá se jednou na
// začátku clockDashboardInit(), v PSRAM: agenda sama má přes dva kilobajty.
DashboardViewModels *viewModelStorage = nullptr;

DashboardViewModels &viewModels() {
  if (viewModelStorage == nullptr) {
    void *memory = heap_caps_calloc(1, sizeof(DashboardViewModels),
                                    MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (memory == nullptr)
      memory = heap_caps_calloc(1, sizeof(DashboardViewModels), MALLOC_CAP_8BIT);
    // Při startu je paměti dost; bez modelu by obrazovky neměly co ukázat.
    if (memory == nullptr) abort();
    viewModelStorage = new (memory) DashboardViewModels();
  }
  return *viewModelStorage;
}

void updateRadarWarningLabel();

// Zkrátí text po celých znacích UTF-8 a připojí tři tečky, aby se vešel do
// maxWidth. Popisky mají šířku podle obsahu a LVGL 8 u nich tečky na konec
// samo nedá - text by jen přetekl přes okraj kulatého displeje.
void fitLabelText(char *text, size_t capacity, const lv_font_t *font,
                  lv_coord_t maxWidth, bool recolor) {
  const lv_text_flag_t flags = recolor ? LV_TEXT_FLAG_RECOLOR : LV_TEXT_FLAG_NONE;
  lv_point_t size;
  lv_txt_get_size(&size, text, font, 0, 0, LV_COORD_MAX, flags);
  if (size.x <= maxWidth || capacity < 4) return;
  size_t length = strlen(text);
  while (length > 0) {
    do {
      --length;
    } while (length > 0 && (static_cast<uint8_t>(text[length]) & 0xC0) == 0x80);
    while (length > 0 && text[length - 1] == ' ') --length;
    if (length + 4 > capacity) continue;
    memcpy(text + length, "...", 4);
    lv_txt_get_size(&size, text, font, 0, 0, LV_COORD_MAX, flags);
    if (size.x <= maxWidth) return;
  }
}

const lv_font_t *configuredTimeFont() {
  if (timeFont == CLOCK_TIME_FONT_LIBERATION_SANS)
    return &clock_time_liberation_110;
  if (timeFont == CLOCK_TIME_FONT_LCD) return &clock_time_lcd_80;
  if (timeFont == CLOCK_TIME_FONT_DOTO) return &clock_time_doto_98;
  return &clock_time_110;
}

void showSettingsSubpage(uint8_t page);
void updateRadarFrameDots(uint8_t frameCount, uint8_t currentFrameNumber);
void updateScreenDots();
void updateTrafficClockLabel();
void updateRadarClockLabel();
void updatePlanesClockLabel();
void updateSatellitesClockLabel();
void updateOverlayStatusLabels();
const char *radarEmptyStateText(bool busy);
void updateClockStyleCardSelection();
void updateWebPasswordPage();
void applyValuesPageColors();
void alignCenter(lv_obj_t *object, int x, int y);
void setTextColor(lv_obj_t *object, lv_color_t color);
lv_obj_t *makeLabel(lv_obj_t *parent, const lv_font_t *font,
                    lv_color_t color);
void applyRssColors();
void closeRssDetail();
void applyAgendaColors();
void applySkyColors();
void updateSkyHeaderLabel();
void updateSkyPage();
extern lv_obj_t *skyPage;
extern bool skyFeatureAvailable;
void layoutAgendaItems();
void updateAgendaHeaderLabel();
void updateAgendaLegendLabel();
extern lv_obj_t *schoolPage;
extern uint8_t schoolPageIndex;
extern bool schoolFeatureAvailable;
extern RssVisibilityCallback schoolVisibilityCallback;
void applySchoolColors();
void updateSchoolHeaderLabel();
void layoutSchoolPage();
lv_color_t forecastTemperatureColor(float degrees);
void forecastAppendColorTag(char *destination, size_t capacity,
                            lv_color_t color);
void updateForecastPage();
void updateForecastHeaderLabel();
void updateRssHeaderLabel();

bool englishLanguage() { return language == CLOCK_LANGUAGE_ENGLISH; }

const char *forecastWeekdayName(int weekday);

// "aktualizováno VČERA 2:00" pod agendou, zprávami a na obou stránkách
// školy. Agenda a škola dostávají popisek dne hotový ze serveru.
void formatUpdatedText(const char *when, char *text, size_t capacity) {
  snprintf(text, capacity, "%s %s",
           englishLanguage() ? "updated" : "aktualizováno", when);
}

// Popisek dne pro čas, který server hotový neposílá: dnes jen čas, včera
// "VČERA 22:10", jinak "PÁ 25.9. 9:05" - stejně jako servery agendy a školy.
bool formatUpdatedMoment(int64_t epoch, char *text, size_t capacity) {
  const time_t value = static_cast<time_t>(epoch);
  const time_t now = time(nullptr);
  struct tm moment;
  struct tm today;
  if (epoch <= 0 || localtime_r(&value, &moment) == nullptr ||
      localtime_r(&now, &today) == nullptr)
    return false;
  const bool english = englishLanguage();
  char when[24];
  // Včerejšek se pozná podle data o den dřív, ne podle 24 hodin.
  time_t dayBefore = now - 24 * 60 * 60;
  struct tm yesterday;
  localtime_r(&dayBefore, &yesterday);
  const auto sameDay = [](const struct tm &a, const struct tm &b) {
    return a.tm_year == b.tm_year && a.tm_yday == b.tm_yday;
  };
  if (sameDay(moment, today)) {
    snprintf(when, sizeof(when), "%d:%02d", moment.tm_hour, moment.tm_min);
  } else if (sameDay(moment, yesterday)) {
    snprintf(when, sizeof(when), "%s %d:%02d", english ? "yesterday" : "VČERA",
             moment.tm_hour, moment.tm_min);
  } else if (english) {
    snprintf(when, sizeof(when), "%s %d/%d %d:%02d",
             forecastWeekdayName(moment.tm_wday), moment.tm_mon + 1,
             moment.tm_mday, moment.tm_hour, moment.tm_min);
  } else {
    snprintf(when, sizeof(when), "%s %d.%d. %d:%02d",
             forecastWeekdayName(moment.tm_wday), moment.tm_mday,
             moment.tm_mon + 1, moment.tm_hour, moment.tm_min);
  }
  formatUpdatedText(when, text, capacity);
  return true;
}

// Řádek s datem, časem a venkovní teplotou nahoře na celoobrazovkových
// stránkách. Ukáže jen to, co zařízení už zná - část řádku je pořád lepší než
// prázdné místo. Skládá ho jedno místo, aby radary, předpověď, agenda i zprávy
// měly tentýž řádek; barvu mu dává statusLineColor().
bool composeStatusLineText(char *text, size_t capacity) {
  // "--:--" drží místo, dokud se čas nesynchronizuje; jako údaj nemá cenu.
  // Datum se ukazuje jen se synchronizovaným časem, jinak by bylo z roku 1970.
  const bool haveTime = displayedTimeText[0] != '\0' &&
                        strcmp(displayedTimeText, "--:--") != 0;
  char date[12] = "";
  const time_t now = time(nullptr);
  struct tm local;
  if (haveTime && localtime_r(&now, &local) != nullptr) {
    if (englishLanguage())
      snprintf(date, sizeof(date), "%d/%d", local.tm_mon + 1, local.tm_mday);
    else
      snprintf(date, sizeof(date), "%d.%d.", local.tm_mday, local.tm_mon + 1);
  }
  char temperature[12] = "";
  const float degrees = currentValues.outsideTemperatureC;
  // Zaokrouhluje se na celé stupně: desetina je u venkovní teploty šum a dva
  // znaky navíc rozhodují o tom, jestli se řádek do kruhu vejde.
  if (!std::isnan(degrees) && degrees > -60.0f && degrees < 60.0f) {
    snprintf(temperature, sizeof(temperature), "%d°C",
             static_cast<int>(std::lround(degrees)));
  }
  const char *const parts[] = {date, haveTime ? displayedTimeText : "",
                               temperature};
  text[0] = '\0';
  for (const char *part : parts) {
    if (part[0] == '\0') continue;
    if (text[0] != '\0') strlcat(text, STATUS_LINE_GAP, capacity);
    strlcat(text, part, capacity);
  }
  return text[0] != '\0';
}

// Celý řádek - datum, čas i teplota - má barvu venkovní teploty, stejnou
// škálu jako předpověď. Bez teploty zůstane bílý; v noci je červený.
lv_color_t statusLineColor() {
  const float degrees = currentValues.outsideTemperatureC;
  if (!std::isnan(degrees) && degrees > -60.0f && degrees < 60.0f)
    return forecastTemperatureColor(degrees);
  return redNightVisualEnabled() ? COLOR_ERROR : COLOR_TEXT;
}

void applyDashboardLanguage() {
  const bool english = englishLanguage();
  if (clockStyleTitleLabel != nullptr)
    lv_label_set_text(clockStyleTitleLabel,
                      english ? "CLOCK TYPE" : "TYP HODIN");
  if (digitalClockStyleLabel != nullptr)
    lv_label_set_text(digitalClockStyleLabel,
                      english ? "DIGITAL" : "DIGITÁLNÍ");
  if (analogClockStyleLabel != nullptr)
    lv_label_set_text(analogClockStyleLabel,
                      english ? "ANALOG" : "ANALOGOVÉ");
  if (valuesClockStyleLabel != nullptr)
    lv_label_set_text(valuesClockStyleLabel,
                      english ? "VALUES" : "HODNOTY");
  if (dayBrightnessTitleLabel != nullptr)
    lv_label_set_text(dayBrightnessTitleLabel,
                      english ? "DAY BRIGHTNESS" : "DENNÍ JAS");
  if (nightBrightnessTitleLabel != nullptr)
    lv_label_set_text(nightBrightnessTitleLabel,
                      english ? "NIGHT BRIGHTNESS" : "NOČNÍ JAS");
  if (automaticDayNightTitleLabel != nullptr)
    lv_label_set_text(automaticDayNightTitleLabel,
                      english ? "AUTOMATIC DAY/NIGHT"
                              : "AUTOMATICKY DEN/NOC");
  if (weatherIconModeTitleLabel != nullptr)
    lv_label_set_text(weatherIconModeTitleLabel,
                      english ? "WEATHER ICONS" : "IKONY POČASÍ");
  if (weatherIconModeDropdown != nullptr) {
    const uint16_t selected = lv_dropdown_get_selected(weatherIconModeDropdown);
    lv_dropdown_set_options(
        weatherIconModeDropdown,
        english ? "STATIC MONOCHROME\nANIMATED FLAT\nANIMATED LINE\nANIMATED MONOCHROME"
                : "STATICKÉ MONOCHROMATICKÉ\nANIMOVANÉ FLAT\nANIMOVANÉ LINE\nANIMOVANÉ MONOCHROMATICKÉ");
    lv_dropdown_set_selected(weatherIconModeDropdown, selected);
  }
  if (secondModeTitleLabel != nullptr)
    lv_label_set_text(secondModeTitleLabel,
                      english ? "SECONDS" : "VTEŘINY");
  if (secondModeDropdown != nullptr) {
    const uint16_t selected = lv_dropdown_get_selected(secondModeDropdown);
    lv_dropdown_set_options(secondModeDropdown,
                            english ? "OFF\nDOTS\nLINE\nCOMET"
                                    : "VYPNUTO\nTEČKY\nLINKA\nKOMETA");
    lv_dropdown_set_selected(secondModeDropdown, selected);
  }
  if (webModeDropdown != nullptr) {
    const uint16_t selected = lv_dropdown_get_selected(webModeDropdown);
    lv_dropdown_set_options(webModeDropdown,
                            english ? "10 MINUTES\nALWAYS\nOFF"
                                    : "10 MINUT\nVŽDY\nVYPNUTÝ");
    lv_dropdown_set_selected(webModeDropdown, selected);
  }
  if (automaticUpdateTitleLabel != nullptr)
    lv_label_set_text(automaticUpdateTitleLabel,
                      english ? "AUTOMATIC OTA" : "AUTOMATICKÉ OTA");
  if (firmwareCheckLabel != nullptr)
    lv_label_set_text(firmwareCheckLabel,
                      english ? "CHECK" : "ZKONTROLOVAT");
  if (firmwareInstallLabel != nullptr)
    lv_label_set_text(firmwareInstallLabel,
                      english ? "UPDATE" : "AKTUALIZOVAT");
  if (firmwareUpdateTitleLabel != nullptr)
    lv_label_set_text(firmwareUpdateTitleLabel,
                      english ? "FIRMWARE UPDATE"
                              : "AKTUALIZACE FIRMWARE");
  updateWebPasswordPage();
  // Hláška prázdné obrazovky se překládá jen tehdy, když je opravdu vidět;
  // pod snímkem je skrytá a další snapshot si ji stejně přepíše.
  RadarViewModel &radarModel = viewModels().radar;
  if (!radarModel.haveFrame) {
    strlcpy(radarModel.status, radarEmptyStateText(false),
            sizeof(radarModel.status));
    ++radarModel.revision;
  }
  if (radarStatusLabel != nullptr &&
      !lv_obj_has_flag(radarStatusLabel, LV_OBJ_FLAG_HIDDEN)) {
    lv_label_set_text(radarStatusLabel, radarModel.status);
    alignCenter(radarStatusLabel, 0, 0);
  }
  // Předpověď má v každém řádku vlastní text, takže se překládá tím, že se
  // řádky složí znovu.
  updateForecastPage();
  layoutSchoolPage();
  displayedDeviceInfo[0] = '\0';
  displayedFirmwareStatus[0] = '\0';
}

// Digitální i analogový ciferník sdílí dashboardContent; hodnotová obrazovka
// má vlastní stránku. Viditelnost se všude řídí přes tento ukazatel, aby
// přepnutí stylu nenechalo obě stránky odkryté naráz.
lv_obj_t *primaryClockPage() {
  if (valuesLayoutEnabled() && valuesPage != nullptr) return valuesPage;
#if !HODINY_BOARD_LCD7
  // Na 7" kreslí retro LCD domovská obrazovka přes celý displej.
  if (retroLayoutEnabled() && retroLcdObject() != nullptr)
    return retroLcdObject();
#endif
  return dashboardContent;
}

// Stránka překrývající ciferník. Pro samotný ciferník vrací nullptr, protože
// ten se odkrývá přes primaryClockPage().
lv_obj_t *overlayPage(uint8_t screen) {
  switch (screen) {
    case DASHBOARD_SCREEN_RADAR: return radarPage;
    case DASHBOARD_SCREEN_RSS: return rssPage;
    case DASHBOARD_SCREEN_AGENDA: return agendaPage;
    case DASHBOARD_SCREEN_SKY: return skyPage;
    case DASHBOARD_SCREEN_SCHOOL: return schoolPage;
    case DASHBOARD_SCREEN_SATELLITES: return satellitesPage;
    case DASHBOARD_SCREEN_TRAFFIC: return trafficPage;
    case DASHBOARD_SCREEN_CONTROLS: return controlsPage;
    case DASHBOARD_SCREEN_FAMILY_NEWS: return familyPage;
    case DASHBOARD_SCREEN_FORECAST: return forecastPage;
    case DASHBOARD_SCREEN_PLANES: return planesPage;
    default: return nullptr;
  }
}

bool screenAvailable(uint8_t screen) {
  switch (screen) {
    case DASHBOARD_SCREEN_RADAR: return radarFeatureAvailable;
    case DASHBOARD_SCREEN_RSS: return rssFeatureAvailable;
    // Stránka se zakládá až s prvním zapnutím obrazovky, takže dokud ji
    // majitel nechce, nestojí ani jeden objekt LVGL.
    case DASHBOARD_SCREEN_FORECAST:
      return forecastFeatureAvailable && forecastPage != nullptr;
    case DASHBOARD_SCREEN_PLANES:
      return planesFeatureAvailable && planesScreenCreated;
    case DASHBOARD_SCREEN_AGENDA:
      return agendaFeatureAvailable && agendaScreenCreated;
    case DASHBOARD_SCREEN_SKY:
      return skyFeatureAvailable && skyPage != nullptr;
    case DASHBOARD_SCREEN_SCHOOL:
      return schoolFeatureAvailable && schoolPage != nullptr;
    case DASHBOARD_SCREEN_SATELLITES:
      return satellitesFeatureAvailable && satellitesPage != nullptr;
    case DASHBOARD_SCREEN_TRAFFIC:
      return trafficFeatureAvailable && trafficPage != nullptr;
    case DASHBOARD_SCREEN_CONTROLS:
      return controlsFeatureAvailable && controlsPage != nullptr;
    case DASHBOARD_SCREEN_FAMILY_NEWS:
      return familyFeatureAvailable && familyPage != nullptr;
    default: return true;
  }
}

// Historie přepnutí pro diagnostiku (clockDashboardRecentEvents). Píše jen
// úloha loop, čte webová úloha; při souběhu může vyjít jedna položka stará.
constexpr size_t EVENT_HISTORY = 16;
uint32_t eventSeconds[EVENT_HISTORY] = {};
uint8_t eventCodes[EVENT_HISTORY] = {};
uint32_t eventCount = 0;

void recordDashboardEvent(uint8_t code) {
  eventSeconds[eventCount % EVENT_HISTORY] = millis() / 1000;
  eventCodes[eventCount % EVENT_HISTORY] = code;
  ++eventCount;
}

void setActiveScreen(uint8_t screen) {
  if (!screenAvailable(screen)) screen = DASHBOARD_SCREEN_CLOCK;
  if (activeScreen == screen || settingsVisible) return;
  const uint8_t previous = activeScreen;
  activeScreen = screen;
  recordDashboardEvent(screen);
  if (screen == DASHBOARD_SCREEN_RADAR) {
    // Při návratu na radar neodkrývej snímek, který zůstal v canvasu z
    // předchozího cyklu. Canvas znovu zobrazí až první snapshot nové animace.
    viewModels().radar.frameShown = false;
    if (radarCanvas != nullptr) lv_obj_add_flag(radarCanvas, LV_OBJ_FLAG_HIDDEN);
    updateRadarFrameDots(0, 0);
    // Popisky patří ke snímku, který zrovna zmizel; nechat je viset nad
    // prázdnou stránkou by tvrdilo, že se něco ukazuje.
    if (radarTitleLabel != nullptr)
      lv_obj_add_flag(radarTitleLabel, LV_OBJ_FLAG_HIDDEN);
    if (radarRangeLabel != nullptr)
      lv_obj_add_flag(radarRangeLabel, LV_OBJ_FLAG_HIDDEN);
    updateOverlayStatusLabels();
  }
  lv_obj_t *previousPage = overlayPage(previous);
  if (previousPage == nullptr) previousPage = primaryClockPage();
  lv_obj_t *nextPage = overlayPage(screen);
  if (nextPage == nullptr) nextPage = primaryClockPage();
  lv_obj_add_flag(previousPage, LV_OBJ_FLAG_HIDDEN);
  lv_obj_clear_flag(nextPage, LV_OBJ_FLAG_HIDDEN);
  lv_obj_move_foreground(nextPage);
  // Radar si stahování zapíná a vypíná podle toho, jestli je vidět.
  const bool wasRadar = previous == DASHBOARD_SCREEN_RADAR;
  const bool isRadar = screen == DASHBOARD_SCREEN_RADAR;
  if (wasRadar != isRadar && radarVisibilityCallback != nullptr)
    radarVisibilityCallback(isRadar);
  // Kanál zpráv běží na vlastním intervalu i skrytý; otevření obrazovky mu
  // jen dá vědět, aby stará data stáhl znovu.
  const bool wasRss = previous == DASHBOARD_SCREEN_RSS;
  const bool isRss = screen == DASHBOARD_SCREEN_RSS;
  // Po návratu na zprávy má být vidět seznam, ne detail z minula.
  if (wasRss && !isRss) closeRssDetail();
  if (wasRss != isRss && rssVisibilityCallback != nullptr)
    rssVisibilityCallback(isRss);
  // Agenda běží na vlastním intervalu i skrytá; otevření obrazovky jí jen dá
  // vědět, aby stará data stáhla znovu.
  const bool wasAgenda = previous == DASHBOARD_SCREEN_AGENDA;
  const bool isAgenda = screen == DASHBOARD_SCREEN_AGENDA;
  if (wasAgenda != isAgenda && agendaVisibilityCallback != nullptr)
    agendaVisibilityCallback(isAgenda);
  // Škola stejně: stahuje na vlastním intervalu, otevření jen popožene.
  const bool wasSchool = previous == DASHBOARD_SCREEN_SCHOOL;
  const bool isSchool = screen == DASHBOARD_SCREEN_SCHOOL;
  if (wasSchool != isSchool) {
    // Stránka (rozvrh, nástěnka) zůstává, jak ji majitel nechal, i přes
    // automatické střídání; bez nástěnky ji vrátí na rozvrh layoutSchoolPage.
    if (schoolVisibilityCallback != nullptr) schoolVisibilityCallback(isSchool);
  }
  // Předpověď běží na vlastním intervalu i skrytá; otevření obrazovky jí jen
  // dá vědět, aby stará data stáhla znovu.
  const bool wasForecast = previous == DASHBOARD_SCREEN_FORECAST;
  const bool isForecast = screen == DASHBOARD_SCREEN_FORECAST;
  if (wasForecast != isForecast && forecastVisibilityCallback != nullptr)
    forecastVisibilityCallback(isForecast);
  // Radar letadel stahuje jen když je vidět, nebo když si ho majitel pustil do
  // rotace; jinak by se z hodin stal stálý zákazník cizího API.
  const bool wasPlanes = previous == DASHBOARD_SCREEN_PLANES;
  const bool isPlanes = screen == DASHBOARD_SCREEN_PLANES;
  if (wasPlanes != isPlanes) {
    if (!isPlanes) {
      // Odchod z obrazovky zavírá detail: po návratu by visel nad letadlem,
      // které už dávno odletělo.
      planeRadarServiceCloseDetail();
      viewModels().planeDetail.open = false;
      if (planesCanvas != nullptr)
        lv_obj_add_flag(planesCanvas, LV_OBJ_FLAG_HIDDEN);
      if (planesDetailPanel != nullptr)
        lv_obj_add_flag(planesDetailPanel, LV_OBJ_FLAG_HIDDEN);
    }
    if (planesVisibilityCallback != nullptr) planesVisibilityCallback(isPlanes);
  }
  // Družice se kreslí jen viditelné, nebo řídce na pozadí kvůli střídání.
  const bool wasSatellites = previous == DASHBOARD_SCREEN_SATELLITES;
  const bool isSatellites = screen == DASHBOARD_SCREEN_SATELLITES;
  if (wasSatellites != isSatellites) {
    if (!isSatellites) {
      // Detail by po návratu visel nad družicí, která mezitím zapadla.
      satelliteServiceCloseDetail();
      // Stránka (družice, obloha) zůstává, jak ji majitel nechal: po návratu
      // se ukáže táž. Bez oblohy ji vrátí clockDashboardSetNightSkyAvailable.
      if (satellitesCanvas != nullptr)
        lv_obj_add_flag(satellitesCanvas, LV_OBJ_FLAG_HIDDEN);
      if (satellitesDetailPanel != nullptr)
        lv_obj_add_flag(satellitesDetailPanel, LV_OBJ_FLAG_HIDDEN);
    }
    if (satellitesVisibilityCallback != nullptr)
      satellitesVisibilityCallback(isSatellites);
  }
  // Doprava stahuje viditelná každou minutu, schovaná jen ve střídání.
  const bool wasTraffic = previous == DASHBOARD_SCREEN_TRAFFIC;
  const bool isTraffic = screen == DASHBOARD_SCREEN_TRAFFIC;
  if (wasTraffic != isTraffic) {
    // Mapa se odkryje až s dalším snímkem: snímky mezitím mohly patřit
    // letadlům nebo družicím. Stránka zůstává, jak ji majitel nechal.
    if (!isTraffic && trafficCanvas != nullptr)
      lv_obj_add_flag(trafficCanvas, LV_OBJ_FLAG_HIDDEN);
    if (trafficVisibilityCallback != nullptr)
      trafficVisibilityCallback(isTraffic);
  }
  // Ovládání čte stav z HA jen viditelné.
  const bool wasControls = previous == DASHBOARD_SCREEN_CONTROLS;
  const bool isControls = screen == DASHBOARD_SCREEN_CONTROLS;
  if (wasControls != isControls && controlsVisibilityCallback != nullptr)
    controlsVisibilityCallback(isControls);
  // Novinky z rodokmenu se stahují i schované; otevření jen popožene stará data.
  const bool wasFamily = previous == DASHBOARD_SCREEN_FAMILY_NEWS;
  const bool isFamily = screen == DASHBOARD_SCREEN_FAMILY_NEWS;
  if (wasFamily != isFamily && familyVisibilityCallback != nullptr)
    familyVisibilityCallback(isFamily);
  // Stránka se právě vytáhla dopředu, takže ukazatel musí zpátky nad ni.
  updateScreenDots();
}

void setRadarVisible(bool visible) {
  setActiveScreen(visible ? DASHBOARD_SCREEN_RADAR : DASHBOARD_SCREEN_CLOCK);
}

void setObjectVisible(lv_obj_t *object, bool visible) {
  if (visible) {
    lv_obj_clear_flag(object, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_add_flag(object, LV_OBJ_FLAG_HIDDEN);
  }
}

// Údaj uvnitř kulatého ciferníku; na 7" zůstane schovaný (ROUND_DIAL_INFO_SHOWN).
void setDialInfoVisible(lv_obj_t *object, bool visible) {
  setObjectVisible(object, visible && ROUND_DIAL_INFO_SHOWN);
}

bool webPasswordResetArmed() {
  return webPasswordResetArmedUntil != 0 &&
         static_cast<long>(webPasswordResetArmedUntil - millis()) > 0;
}

void updateWebPasswordPage() {
  if (webPasswordStateLabel == nullptr) return;
  const bool english = englishLanguage();
  const bool armed = webPasswordResetArmed();
  lv_label_set_text(webPasswordTitleLabel,
                    english ? "WEB PASSWORD" : "HESLO WEBU");
  alignCenter(webPasswordTitleLabel, 0, -112);
  lv_label_set_text(webPasswordStateLabel,
                    webPasswordConfigured ? (english ? "SET" : "NASTAVENO")
                                          : (english ? "NOT SET" : "NENASTAVENO"));
  setTextColor(webPasswordStateLabel,
               webPasswordConfigured ? COLOR_AIR : COLOR_ERROR);
  alignCenter(webPasswordStateLabel, 0, -80);

  setObjectVisible(webPasswordResetButton, webPasswordConfigured);
  lv_obj_set_style_bg_color(webPasswordResetButton,
                            armed ? COLOR_ERROR : COLOR_DIVIDER, 0);
  lv_label_set_text(webPasswordResetLabel,
                    armed ? (english ? "REALLY CLEAR?" : "OPRAVDU SMAZAT?")
                          : (english ? "CLEAR PASSWORD" : "SMAZAT HESLO"));
  lv_obj_center(webPasswordResetLabel);

  const char *hint;
  if (webPasswordResetResult == WebPasswordResetResult::Failed) {
    hint = english ? "THE PASSWORD COULD NOT BE CLEARED."
                   : "HESLO SE NEPODAŘILO SMAZAT.";
  } else if (armed) {
    hint = english ? "TAP AGAIN TO CONFIRM.\nTHE WEB PAGE WILL BE OPEN\nTO ANYONE ON THE NETWORK."
                   : "KLEPNI ZNOVU PRO POTVRZENÍ.\nWEB PAK OTEVŘE KAŽDÝ\nV SÍTI.";
  } else if (webPasswordConfigured) {
    hint = english ? "PROTECTS THE WEB SETTINGS.\nCLEAR A FORGOTTEN\nPASSWORD HERE."
                   : "CHRÁNÍ WEBOVÉ NASTAVENÍ.\nZAPOMENUTÉ HESLO\nTADY SMAŽEŠ.";
  } else if (webPasswordResetResult == WebPasswordResetResult::Cleared) {
    hint = english ? "PASSWORD CLEARED.\nSET A NEW ONE ON THE\nSYSTEM TAB OF THE WEB PAGE."
                   : "HESLO SMAZÁNO.\nNOVÉ NASTAV NA WEBU\nV ZÁLOŽCE SYSTÉM.";
  } else {
    hint = english ? "THE WEB PAGE HAS NO PASSWORD.\nSET ONE ON THE SYSTEM TAB;\nBACKUPS NEED IT."
                   : "WEB NEMÁ HESLO. NASTAV HO\nV ZÁLOŽCE SYSTÉM, BEZ NĚJ\nNEJDOU ZÁLOHY.";
  }
  lv_label_set_text(webPasswordHintLabel, hint);
  alignCenter(webPasswordHintLabel, 0, webPasswordConfigured ? 60 : -10);
}

void disarmWebPasswordReset() {
  if (webPasswordResetArmedUntil == 0) return;
  webPasswordResetArmedUntil = 0;
  updateWebPasswordPage();
}

void webPasswordResetEvent(lv_event_t *event) {
  if (lv_event_get_code(event) != LV_EVENT_SHORT_CLICKED ||
      !webPasswordConfigured)
    return;
  webPasswordResetResult = WebPasswordResetResult::None;
  if (!webPasswordResetArmed()) {
    webPasswordResetArmedUntil =
        (millis() + WEB_PASSWORD_RESET_CONFIRM_MS) | 1;
    updateWebPasswordPage();
    return;
  }
  webPasswordResetArmedUntil = 0;
  const bool cleared =
      webPasswordResetCallback != nullptr && webPasswordResetCallback();
  if (cleared) webPasswordConfigured = false;
  webPasswordResetResult =
      cleared ? WebPasswordResetResult::Cleared : WebPasswordResetResult::Failed;
  updateWebPasswordPage();
}

const char *roomIconGlyph(const char *icon) {
  if (strcmp(icon, "home") == 0) return "\xEF\x80\x95";         // U+F015
  if (strcmp(icon, "living-room") == 0) return "\xEF\x92\xB8";  // U+F4B8
  if (strcmp(icon, "kitchen") == 0) return "\xEF\x8B\xA7";      // U+F2E7
  if (strcmp(icon, "none") == 0 || strcmp(icon, "weather") == 0) return "";
  return "\xEF\x88\xB6";  // U+F236
}

void normalizeMicroSign(char *text) {
  if (text == nullptr) return;
  for (size_t index = 0; text[index] != '\0'; ++index) {
    if (static_cast<uint8_t>(text[index]) == 0xCE &&
        static_cast<uint8_t>(text[index + 1]) == 0xBC) {
      // Řecké malé mí U+03BC nahraď znakem mikro U+00B5, který obsahují
      // dashboardové fonty. Oba znaky mají v UTF-8 stejnou délku.
      text[index] = static_cast<char>(0xC2);
      text[index + 1] = static_cast<char>(0xB5);
      ++index;
    }
  }
}

void ensureWeatherAnimationDecoders() {
  if (!weatherAnimationAvailable || !animatedWeatherIconsEnabled ||
      weatherAnimationKey[0] == '\0') {
    return;
  }
  auto updateDecoder = [](lv_obj_t *&decoder, char *decoderKey,
                          size_t decoderKeySize, bool used, lv_coord_t x) {
    if (used) {
      if (strcmp(decoderKey, weatherAnimationKey) != 0) {
        lv_gif_set_src(decoder, &weatherAnimationSource);
        strlcpy(decoderKey, weatherAnimationKey, decoderKeySize);
      }
      return;
    }
    if (decoderKey[0] == '\0') return;

    // Skrytí LVGL GIF objektu nezastaví jeho timer. Objekt proto před
    // uvolněním starého assetu zrušíme a vytvoříme znovu bez zdroje.
    lv_obj_t *parent = lv_obj_get_parent(decoder);
    lv_obj_del(decoder);
    decoder = lv_gif_create(parent);
    alignCenter(decoder, analogLayoutEnabled() ? 0 : x,
                analogLayoutEnabled() ? -70 : 107);
    lv_obj_add_flag(decoder, LV_OBJ_FLAG_HIDDEN);
    decoderKey[0] = '\0';
  };

  updateDecoder(weatherAnimation, leftWeatherDecoderKey,
                sizeof(leftWeatherDecoderKey), outsideUsesWeatherIcon, -142);
  updateDecoder(roomWeatherAnimation, rightWeatherDecoderKey,
                sizeof(rightWeatherDecoderKey), roomUsesWeatherIcon, 142);
}

lv_color_t configuredColor(uint32_t color) {
  // LVGL 8.3 rozbaluje LV_COLOR_MAKE do makra, jehož argumenty nejsou
  // uzávorkované. Bitové výrazy by se proto kvůli prioritě operátorů
  // vyhodnotily chybně. Kanály nejdřív materializujeme do samostatných hodnot.
  const uint8_t red = static_cast<uint8_t>((color >> 16) & 0xFF);
  const uint8_t green = static_cast<uint8_t>((color >> 8) & 0xFF);
  const uint8_t blue = static_cast<uint8_t>(color & 0xFF);
  return LV_COLOR_MAKE(red, green, blue);
}

lv_color_t analogTone(float intensity = 1.0f) {
  intensity = constrain(intensity, 0.0f, 1.0f);
  const uint8_t red = static_cast<uint8_t>(
      ((analogToneColor >> 16) & 0xFF) * intensity);
  const uint8_t green = static_cast<uint8_t>(
      ((analogToneColor >> 8) & 0xFF) * intensity);
  const uint8_t blue =
      static_cast<uint8_t>((analogToneColor & 0xFF) * intensity);
  return lv_color_make(red, green, blue);
}

lv_color_t analogHandTone(float intensity = 1.0f) {
  intensity = constrain(intensity, 0.0f, 1.0f);
  const uint8_t red = static_cast<uint8_t>(
      ((analogHandToneColor >> 16) & 0xFF) * intensity);
  const uint8_t green = static_cast<uint8_t>(
      ((analogHandToneColor >> 8) & 0xFF) * intensity);
  const uint8_t blue = static_cast<uint8_t>(
      (analogHandToneColor & 0xFF) * intensity);
  return lv_color_make(red, green, blue);
}

// Barevná výplň (upstream 0a1109d): světlé jádro drží odstín, zhruba 65 %
// barvy a 35 % bílé.
lv_color_t analogHighlight(uint32_t tone) {
  return lv_color_mix(configuredColor(tone), lv_color_white(), 166);
}

lv_point_t analogPoint(const lv_point_t &center, float angleDegrees,
                       float radius) {
  const float radians = angleDegrees * ANALOG_PI / 180.0f;
  return {
      static_cast<lv_coord_t>(center.x +
                              std::round(std::sin(radians) * radius)),
      static_cast<lv_coord_t>(center.y -
                              std::round(std::cos(radians) * radius)),
  };
}

struct AnalogDrawTarget {
  lv_draw_ctx_t *context;
  lv_obj_t *canvas;
};

void drawAnalogLine(const AnalogDrawTarget &target, const lv_point_t &from,
                    const lv_point_t &to, lv_color_t color, lv_coord_t width,
                    lv_opa_t opacity = LV_OPA_COVER) {
  lv_draw_line_dsc_t descriptor;
  lv_draw_line_dsc_init(&descriptor);
  descriptor.color = color;
  descriptor.width = width;
  descriptor.opa = opacity;
  descriptor.round_start = true;
  descriptor.round_end = true;
  if (target.canvas != nullptr) {
    const lv_point_t points[] = {from, to};
    lv_canvas_draw_line(target.canvas, points, 2, &descriptor);
  } else {
    lv_draw_line(target.context, &descriptor, &from, &to);
  }
}

void drawAnalogCircle(const AnalogDrawTarget &target,
                      const lv_point_t &center,
                      lv_coord_t radius, lv_color_t color,
                      lv_opa_t opacity = LV_OPA_COVER) {
  lv_draw_rect_dsc_t descriptor;
  lv_draw_rect_dsc_init(&descriptor);
  descriptor.radius = LV_RADIUS_CIRCLE;
  descriptor.bg_color = color;
  descriptor.bg_opa = opacity;
  descriptor.border_width = 0;
  lv_area_t area = {
      static_cast<lv_coord_t>(center.x - radius),
      static_cast<lv_coord_t>(center.y - radius),
      static_cast<lv_coord_t>(center.x + radius),
      static_cast<lv_coord_t>(center.y + radius),
  };
  if (target.canvas != nullptr) {
    lv_canvas_draw_rect(target.canvas, area.x1, area.y1,
                        lv_area_get_width(&area), lv_area_get_height(&area),
                        &descriptor);
  } else {
    lv_draw_rect(target.context, &descriptor, &area);
  }
}

void drawAnalogArc(const AnalogDrawTarget &target, const lv_point_t &center,
                   uint16_t radius, lv_color_t color, lv_coord_t width,
                   lv_opa_t opacity = LV_OPA_COVER) {
  lv_draw_arc_dsc_t descriptor;
  lv_draw_arc_dsc_init(&descriptor);
  descriptor.color = color;
  descriptor.width = width;
  descriptor.opa = opacity;
  descriptor.rounded = true;
  if (target.canvas != nullptr) {
    lv_canvas_draw_arc(target.canvas, center.x, center.y, radius, 0, 360,
                       &descriptor);
  } else {
    lv_draw_arc(target.context, &descriptor, &center, radius, 0, 360);
  }
}

void drawAnalogArcSegment(const AnalogDrawTarget &target,
                          const lv_point_t &center, uint16_t radius,
                          float startAngleDegrees, float endAngleDegrees,
                          lv_color_t color, lv_coord_t width) {
  const auto lvglAngle = [](float analogAngle) -> uint16_t {
    int angle = static_cast<int>(std::round(analogAngle - 90.0f)) % 360;
    if (angle < 0) angle += 360;
    return static_cast<uint16_t>(angle);
  };
  lv_draw_arc_dsc_t descriptor;
  lv_draw_arc_dsc_init(&descriptor);
  descriptor.color = color;
  descriptor.width = width;
  descriptor.opa = LV_OPA_COVER;
  descriptor.rounded = true;
  const uint16_t startAngle = lvglAngle(startAngleDegrees);
  const uint16_t endAngle = lvglAngle(endAngleDegrees);
  if (target.canvas != nullptr) {
    lv_canvas_draw_arc(target.canvas, center.x, center.y, radius, startAngle,
                       endAngle, &descriptor);
  } else {
    lv_draw_arc(target.context, &descriptor, &center, radius, startAngle,
                endAngle);
  }
}

void drawAnalogRadialLine(const AnalogDrawTarget &target,
                          const lv_point_t &center, float angleDegrees,
                          float innerRadius, float outerRadius,
                          lv_color_t color, lv_coord_t width,
                          lv_opa_t opacity = LV_OPA_COVER) {
  const lv_point_t from = analogPoint(center, angleDegrees, innerRadius);
  const lv_point_t to = analogPoint(center, angleDegrees, outerRadius);
  drawAnalogLine(target, from, to, color, width, opacity);
}

void drawAnalogHand(const AnalogDrawTarget &target, const lv_point_t &center,
                    float angleDegrees, float rearLength, float frontLength,
                    lv_coord_t outlineWidth, lv_coord_t edgeWidth,
                    lv_coord_t coreWidth) {
  const lv_coord_t outlineSideOffset =
      max(static_cast<lv_coord_t>(3),
          static_cast<lv_coord_t>(edgeWidth / 2 - 1));
  const float effectiveRearLength =
      rearLength + (analogOutlineHandsEnabled ? outlineSideOffset : 0);
  const lv_point_t from =
      analogPoint(center, angleDegrees + 180.0f, effectiveRearLength);
  const lv_point_t to = analogPoint(center, angleDegrees, frontLength);
  const lv_color_t outline = redNightVisualEnabled()
                                 ? lv_color_make(48, 0, 0)
                                 : lv_color_make(4, 14, 24);
  const lv_color_t edge = redNightVisualEnabled()
                              ? COLOR_ERROR
                              : analogHandTone(0.88f);
  const lv_color_t core = redNightVisualEnabled()
                              ? lv_color_make(255, 112, 112)
                              : (analogTintedHandsEnabled
                                     ? analogHighlight(analogHandToneColor)
                                     : lv_color_make(246, 250, 252));
  if (analogOutlineHandsEnabled) {
    const lv_color_t outlineColor =
        redNightVisualEnabled() ? COLOR_ERROR : analogHandTone();
    const lv_coord_t sideOffset = outlineSideOffset;
    const lv_point_t leftFrom =
        analogPoint(from, angleDegrees - 90.0f, sideOffset);
    const lv_point_t leftTo =
        analogPoint(to, angleDegrees - 90.0f, sideOffset);
    const lv_point_t rightFrom =
        analogPoint(from, angleDegrees + 90.0f, sideOffset);
    const lv_point_t rightTo =
        analogPoint(to, angleDegrees + 90.0f, sideOffset);

    drawAnalogLine(target, leftFrom, leftTo, outlineColor, 4);
    drawAnalogLine(target, rightFrom, rightTo, outlineColor, 4);
    drawAnalogArcSegment(target, to, sideOffset, angleDegrees - 90.0f,
                         angleDegrees + 90.0f, outlineColor, 4);
    drawAnalogLine(target, leftFrom, rightFrom, outlineColor, 4);
    return;
  }
  drawAnalogLine(target, from, to, outline, outlineWidth);
  drawAnalogLine(target, from, to, edge, edgeWidth);
  drawAnalogLine(target, from, to, core, coreWidth);
}

void renderAnalogDial(const AnalogDrawTarget &target,
                      const lv_point_t &center) {
  const bool redNight = redNightVisualEnabled();
  const lv_color_t cyan = redNight ? COLOR_ERROR : analogTone();
  const lv_color_t amber =
      redNight ? COLOR_ERROR : configuredColor(analogCardinalAccentColor);
  const lv_color_t markerCore =
      redNight ? lv_color_make(255, 112, 112)
               : (analogTintedDialEnabled ? analogHighlight(analogToneColor)
                                          : COLOR_TEXT);
  const lv_color_t markerEdge = redNight ? COLOR_ERROR : analogTone(0.75f);

  drawAnalogCircle(target, center, 239,
                   redNight ? lv_color_make(10, 0, 0)
                            : lv_color_make(0, 7, 16));
  drawAnalogCircle(target, center, 216,
                   redNight ? lv_color_make(15, 0, 0)
                            : lv_color_make(0, 10, 20));
  drawAnalogArc(target, center, 239,
                redNight ? lv_color_make(58, 14, 14)
                         : lv_color_make(17, 35, 52),
                6);
  drawAnalogArc(target, center, ANALOG_RING_RADIUS, cyan, 3,
                redNight ? LV_OPA_70 : LV_OPA_COVER);

  for (int minute = 0; minute < 60; ++minute) {
    if (minute % 5 == 0) continue;
    drawAnalogRadialLine(target, center, minute * 6.0f, 225.0f, 232.0f,
                         markerCore, 2, redNight ? LV_OPA_60 : LV_OPA_80);
  }

  for (int hour = 0; hour < 12; ++hour) {
    const float angle = hour * 30.0f;
    drawAnalogRadialLine(target, center, angle, 206.0f, 232.0f,
                         lv_color_make(2, 15, 27), 15);
    drawAnalogRadialLine(target, center, angle, 206.0f, 232.0f,
                         markerEdge, 11);
    drawAnalogRadialLine(target, center, angle, 207.0f, 231.0f,
                         markerCore, 7);
  }

  if (analogCardinalAccentsEnabled) {
    // Čtyři shodné akcenty vznikají ze stejného úhlového rozsahu. Nejde o
    // samostatně odhadnuté souřadnice, takže jsou na 12/3/6/9 stejně dlouhé.
    for (int cardinal = 0; cardinal < 4; ++cardinal) {
      const float centerAngle = cardinal * 90.0f;
      const lv_point_t from =
          analogPoint(center, centerAngle - 5.0f, ANALOG_RING_RADIUS);
      const lv_point_t to =
          analogPoint(center, centerAngle + 5.0f, ANALOG_RING_RADIUS);
      drawAnalogLine(target, from, to, amber, 7);
    }
  }
}

void drawCachedAnalogDial(lv_draw_ctx_t *drawContext,
                          const lv_area_t &coordinates) {
  if (analogDialCache.rowOffsets == nullptr ||
      analogDialCache.runs == nullptr) {
    const lv_point_t center = {
        static_cast<lv_coord_t>(coordinates.x1 + ANALOG_CENTER_X),
        static_cast<lv_coord_t>(coordinates.y1 + ANALOG_CENTER_Y),
    };
    renderAnalogDial({drawContext, nullptr}, center);
    return;
  }

  lv_area_t clipped;
  if (!_lv_area_intersect(&clipped, drawContext->clip_area, &coordinates))
    return;
  const lv_coord_t stride = lv_area_get_width(drawContext->buf_area);
  auto *destination = static_cast<lv_color_t *>(drawContext->buf);

  for (lv_coord_t y = clipped.y1; y <= clipped.y2; ++y) {
    const uint16_t sourceY = static_cast<uint16_t>(y - coordinates.y1);
    const uint16_t wantedStart =
        static_cast<uint16_t>(clipped.x1 - coordinates.x1);
    const uint16_t wantedEnd =
        static_cast<uint16_t>(clipped.x2 - coordinates.x1);
    uint16_t runStart = 0;
    for (uint32_t runIndex = analogDialCache.rowOffsets[sourceY];
         runIndex < analogDialCache.rowOffsets[sourceY + 1]; ++runIndex) {
      const AnalogDialRun &run = analogDialCache.runs[runIndex];
      const uint16_t runEnd = runStart + run.length - 1;
      if (runEnd >= wantedStart && runStart <= wantedEnd) {
        const uint16_t copyStart = max(runStart, wantedStart);
        const uint16_t copyEnd = min(runEnd, wantedEnd);
        lv_color_t *row = destination +
            (y - drawContext->buf_area->y1) * stride -
            drawContext->buf_area->x1;
        for (uint16_t x = copyStart; x <= copyEnd; ++x)
          row[coordinates.x1 + x] = run.color;
      }
      runStart = runEnd + 1;
      if (runStart > wantedEnd) break;
    }
  }
}

void drawAnalogDialEvent(lv_event_t *event) {
  if (lv_event_get_code(event) != LV_EVENT_DRAW_MAIN) return;
  lv_area_t coordinates;
  lv_obj_get_coords(lv_event_get_target(event), &coordinates);
  drawCachedAnalogDial(lv_event_get_draw_ctx(event), coordinates);
}

void drawAnalogHandsEvent(lv_event_t *event) {
  if (lv_event_get_code(event) != LV_EVENT_DRAW_MAIN) return;
  int hour = 0;
  int minute = 0;
  if (sscanf(displayedTimeText, "%d:%d", &hour, &minute) != 2) return;

  lv_draw_ctx_t *drawContext = lv_event_get_draw_ctx(event);
  lv_area_t coordinates;
  lv_obj_get_coords(lv_event_get_target(event), &coordinates);
  const lv_point_t center = {
      static_cast<lv_coord_t>(coordinates.x1 + ANALOG_CENTER_X),
      static_cast<lv_coord_t>(coordinates.y1 + ANALOG_CENTER_Y),
  };
  const uint8_t second = displayedSecond > 59 ? 0 : displayedSecond;
  const float hourAngle =
      (hour % 12) * 30.0f + minute * 0.5f + second / 120.0f;
  const float minuteAngle = minute * 6.0f + second * 0.1f;
  const float secondAngle = second * 6.0f;
  const AnalogDrawTarget target = {drawContext, nullptr};

  // Ručičky se kreslí až nad texty. Delší provedení záměrně překrývá údaje,
  // stejně jako skutečné ručičky nad potištěným ciferníkem.
  drawAnalogHand(target, center, hourAngle, 16.0f, 145.0f, 21, 15, 9);
  drawAnalogHand(target, center, minuteAngle, 20.0f, 178.0f, 17, 12, 7);

  const lv_point_t secondFrom = analogPoint(center, secondAngle + 180.0f, 34.0f);
  const lv_point_t secondTo = analogPoint(center, secondAngle, 192.0f);
  drawAnalogLine(target, secondFrom, secondTo,
                 redNightVisualEnabled() ? COLOR_ERROR : analogHandTone(),
                 3);

  drawAnalogCircle(target, center, 18,
                   redNightVisualEnabled() ? lv_color_make(48, 0, 0)
                                           : lv_color_make(3, 16, 27));
  drawAnalogCircle(target, center, 13,
                   redNightVisualEnabled() ? COLOR_ERROR
                                           : analogHandTone(0.9f));
  drawAnalogCircle(target, center, 8,
                   redNightVisualEnabled() ? lv_color_make(255, 112, 112)
                   : analogTintedHandsEnabled && !analogOutlineHandsEnabled
                       ? analogHighlight(analogHandToneColor)
                       : COLOR_TEXT);
  drawAnalogCircle(target, center, 4,
                   redNightVisualEnabled() ? lv_color_make(62, 0, 0)
                                           : lv_color_make(0, 35, 50));
}

lv_obj_t *makeAnalogLayer(lv_obj_t *parent, lv_event_cb_t drawCallback) {
  lv_obj_t *layer = lv_obj_create(parent);
  lv_obj_set_size(layer, 480, 480);
  lv_obj_set_pos(layer, 0, 0);
  lv_obj_set_style_bg_opa(layer, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(layer, 0, 0);
  lv_obj_set_style_pad_all(layer, 0, 0);
  lv_obj_set_style_radius(layer, 0, 0);
  lv_obj_clear_flag(layer, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_clear_flag(layer, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(layer, drawCallback, LV_EVENT_DRAW_MAIN, nullptr);
  return layer;
}

void clearAnalogDialCache() {
  if (analogDialCache.rowOffsets != nullptr)
    heap_caps_free(analogDialCache.rowOffsets);
  if (analogDialCache.runs != nullptr)
    heap_caps_free(analogDialCache.runs);
  analogDialCache = {};
}

bool rebuildAnalogDialCache() {
  constexpr size_t PIXEL_COUNT = 480U * 480U;
  auto *pixels = static_cast<lv_color_t *>(heap_caps_malloc(
      PIXEL_COUNT * sizeof(lv_color_t),
      MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (pixels == nullptr) {
    clearAnalogDialCache();
    return false;
  }

  lv_obj_t *canvas = lv_canvas_create(lv_layer_sys());
  lv_obj_add_flag(canvas, LV_OBJ_FLAG_HIDDEN);
  lv_canvas_set_buffer(canvas, pixels, 480, 480, LV_IMG_CF_TRUE_COLOR);
  lv_canvas_fill_bg(canvas, COLOR_BACKGROUND, LV_OPA_COVER);
  renderAnalogDial({nullptr, canvas}, {ANALOG_CENTER_X, ANALOG_CENTER_Y});

  uint32_t runCount = 0;
  for (uint16_t y = 0; y < 480; ++y) {
    const lv_color_t *row = pixels + static_cast<size_t>(y) * 480U;
    ++runCount;
    for (uint16_t x = 1; x < 480; ++x) {
      if (row[x].full != row[x - 1].full) ++runCount;
    }
  }

  auto *newOffsets = static_cast<uint32_t *>(heap_caps_malloc(
      481U * sizeof(uint32_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  auto *newRuns = static_cast<AnalogDialRun *>(heap_caps_malloc(
      static_cast<size_t>(runCount) * sizeof(AnalogDialRun),
      MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (newOffsets == nullptr || newRuns == nullptr) {
    if (newOffsets != nullptr) heap_caps_free(newOffsets);
    if (newRuns != nullptr) heap_caps_free(newRuns);
    lv_obj_del(canvas);
    heap_caps_free(pixels);
    clearAnalogDialCache();
    return false;
  }

  uint32_t runIndex = 0;
  for (uint16_t y = 0; y < 480; ++y) {
    newOffsets[y] = runIndex;
    const lv_color_t *row = pixels + static_cast<size_t>(y) * 480U;
    uint16_t runStart = 0;
    for (uint16_t x = 1; x <= 480; ++x) {
      if (x == 480 || row[x].full != row[runStart].full) {
        newRuns[runIndex++] = {
            static_cast<uint16_t>(x - runStart), row[runStart]};
        runStart = x;
      }
    }
  }
  newOffsets[480] = runIndex;

  lv_obj_del(canvas);
  heap_caps_free(pixels);
  clearAnalogDialCache();
  analogDialCache.rowOffsets = newOffsets;
  analogDialCache.runs = newRuns;
  analogDialCache.runCount = runIndex;
  Serial.printf("[analog] Cache ciferniku: %lu behu, %lu B PSRAM\n",
                static_cast<unsigned long>(runIndex),
                static_cast<unsigned long>(
                    481U * sizeof(uint32_t) +
                    static_cast<size_t>(runIndex) * sizeof(AnalogDialRun)));
  return true;
}

bool analogHandAngles(float &hourAngle, float &minuteAngle,
                      float &secondAngle) {
  int hour = 0;
  int minute = 0;
  if (sscanf(displayedTimeText, "%d:%d", &hour, &minute) != 2) return false;
  const uint8_t second = displayedSecond > 59 ? 0 : displayedSecond;
  hourAngle = (hour % 12) * 30.0f + minute * 0.5f + second / 120.0f;
  minuteAngle = minute * 6.0f + second * 0.1f;
  secondAngle = second * 6.0f;
  return true;
}

void invalidateAnalogHandArea(float angle, float rearLength,
                              float frontLength, lv_coord_t width) {
  if (!analogLayoutEnabled() || analogHandsLayer == nullptr) return;
  lv_area_t coordinates;
  lv_obj_get_coords(analogHandsLayer, &coordinates);
  const lv_point_t center = {
      static_cast<lv_coord_t>(coordinates.x1 + ANALOG_CENTER_X),
      static_cast<lv_coord_t>(coordinates.y1 + ANALOG_CENTER_Y),
  };
  const lv_point_t from = analogPoint(center, angle + 180.0f, rearLength);
  const lv_point_t to = analogPoint(center, angle, frontLength);
  const lv_coord_t margin = width / 2 + 3;
  const float deltaX = static_cast<float>(to.x - from.x);
  const float deltaY = static_cast<float>(to.y - from.y);
  const bool splitAlongX = std::fabs(deltaX) >= std::fabs(deltaY);
  const float axisFrom = splitAlongX ? from.x : from.y;
  const float axisTo = splitAlongX ? to.x : to.y;
  const float otherFrom = splitAlongX ? from.y : from.x;
  const float otherTo = splitAlongX ? to.y : to.x;
  const float axisDelta = axisTo - axisFrom;
  const float otherDelta = otherTo - otherFrom;
  const lv_coord_t lineAxisMin = min(axisFrom, axisTo);
  const lv_coord_t lineAxisMax = max(axisFrom, axisTo);
  const lv_coord_t dirtyAxisMin = lineAxisMin - margin;
  const lv_coord_t dirtyAxisMax = lineAxisMax + margin;
  const lv_coord_t firstStrip =
      (dirtyAxisMin / ANALOG_HAND_INVALIDATION_STRIP) *
      ANALOG_HAND_INVALIDATION_STRIP;

  auto otherCoordinate = [&](float axis) {
    if (std::fabs(axisDelta) < 0.001f) return otherFrom;
    return otherFrom + (axis - axisFrom) * otherDelta / axisDelta;
  };

  for (lv_coord_t stripStart = firstStrip; stripStart <= dirtyAxisMax;
       stripStart += ANALOG_HAND_INVALIDATION_STRIP) {
    const lv_coord_t stripEnd =
        stripStart + ANALOG_HAND_INVALIDATION_STRIP - 1;
    const lv_coord_t areaAxisMin = max(dirtyAxisMin, stripStart);
    const lv_coord_t areaAxisMax = min(dirtyAxisMax, stripEnd);
    const float sampleAxisMin =
        constrain(static_cast<float>(areaAxisMin),
                  static_cast<float>(lineAxisMin),
                  static_cast<float>(lineAxisMax));
    const float sampleAxisMax =
        constrain(static_cast<float>(areaAxisMax),
                  static_cast<float>(lineAxisMin),
                  static_cast<float>(lineAxisMax));
    const float otherAtMin = otherCoordinate(sampleAxisMin);
    const float otherAtMax = otherCoordinate(sampleAxisMax);
    const lv_coord_t areaOtherMin = static_cast<lv_coord_t>(
        std::floor(min(otherAtMin, otherAtMax) - margin));
    const lv_coord_t areaOtherMax = static_cast<lv_coord_t>(
        std::ceil(max(otherAtMin, otherAtMax) + margin));

    lv_area_t area;
    if (splitAlongX) {
      area = {areaAxisMin, areaOtherMin, areaAxisMax, areaOtherMax};
    } else {
      area = {areaOtherMin, areaAxisMin, areaOtherMax, areaAxisMax};
    }
    lv_obj_invalidate_area(analogHandsLayer, &area);
  }
}

void invalidateAnalogHands(bool hourAndMinute = true,
                           bool second = true) {
  float hourAngle = 0.0f;
  float minuteAngle = 0.0f;
  float secondAngle = 0.0f;
  if (!analogHandAngles(hourAngle, minuteAngle, secondAngle)) return;
  if (hourAndMinute) {
    invalidateAnalogHandArea(hourAngle, 22.0f, 145.0f, 21);
    invalidateAnalogHandArea(minuteAngle, 25.0f, 178.0f, 17);
  }
  if (second) invalidateAnalogHandArea(secondAngle, 34.0f, 192.0f, 3);
}

void drawAnalogOutlinedLabelEvent(lv_event_t *event) {
  if (lv_event_get_code(event) != LV_EVENT_DRAW_MAIN_BEGIN ||
      !analogLayoutEnabled() || !analogValuesAboveHandsEnabled) {
    return;
  }

  lv_obj_t *label = lv_event_get_target(event);
  lv_draw_ctx_t *drawContext = lv_event_get_draw_ctx(event);
  lv_draw_label_dsc_t descriptor;
  lv_draw_label_dsc_init(&descriptor);
  lv_obj_init_draw_label_dsc(label, LV_PART_MAIN, &descriptor);
  descriptor.color = COLOR_BACKGROUND;
  descriptor.opa = LV_OPA_COVER;
  descriptor.flag = LV_TEXT_FLAG_FIT;

  lv_area_t coordinates;
  lv_obj_get_content_coords(label, &coordinates);
  static constexpr int8_t OFFSETS[][2] = {
      {-1, -1}, {0, -1}, {1, -1}, {-1, 0},
      {1, 0},   {-1, 1}, {0, 1},  {1, 1},
  };
  const char *text = lv_label_get_text(label);
  for (const auto &offset : OFFSETS) {
    lv_area_t outlineCoordinates = coordinates;
    lv_area_move(&outlineCoordinates, offset[0], offset[1]);
    lv_draw_label(drawContext, &descriptor, &outlineCoordinates, text, nullptr);
  }
}

void updateAnalogValueLayerOrder() {
  if (analogHandsLayer == nullptr) return;
  lv_obj_move_foreground(analogHandsLayer);
  if (!analogValuesAboveHandsEnabled) return;

  lv_obj_t *labels[] = {
      dateLabel,
      namedayLabel,
      analogOutsideTitleLabel,
      analogOutsideValueLabel,
      analogOutsideDecimalLabel,
      analogOutsideUnitLabel,
      analogRoomTitleLabel,
      analogRoomValueLabel,
      analogRoomDecimalLabel,
      analogRoomUnitLabel,
      analogMetricATitleLabel,
      analogMetricAValueLabel,
      analogMetricAUnitLabel,
      analogMetricBTitleLabel,
      analogMetricBValueLabel,
      analogMetricBUnitLabel,
  };
  for (lv_obj_t *label : labels) lv_obj_move_foreground(label);
}

void createAnalogLayout(lv_obj_t *content) {
  analogDialLayer = makeAnalogLayer(content, drawAnalogDialEvent);
  lv_obj_move_background(analogDialLayer);
  rebuildAnalogDialCache();

  lv_obj_t *digitalOnly[] = {
      timeLabel,          outsideTitleLabel,   outsideIntegerLabel,
      outsideDecimalLabel, outsideUnitLabel,   roomTitleLabel,
      roomIntegerLabel,   roomDecimalLabel,    roomUnitLabel,
      outsideIconLabel,   co2TitleLabel,       co2ValueLabel,
      co2UnitLabel,       humidityTitleLabel,  humidityValueLabel,
      humidityUnitLabel,  roomWeatherImage,    weatherAnimation,
      roomWeatherAnimation, roomIconLabel,
  };
  if (analogLayoutEnabled()) {
    for (lv_obj_t *object : digitalOnly)
      lv_obj_add_flag(object, LV_OBJ_FLAG_HIDDEN);
  }

  lv_obj_set_style_text_font(dateLabel, &clock_czech_20, 0);
  lv_obj_set_style_text_letter_space(dateLabel, 3, 0);
  alignCenter(dateLabel, 0, -142);

  analogOutsideTitleLabel = makeLabel(content, &clock_czech_20, COLOR_OUTSIDE);
  lv_obj_set_style_text_letter_space(analogOutsideTitleLabel, 1, 0);
  alignCenter(analogOutsideTitleLabel, -112, -8);
  analogOutsideValueLabel =
      makeLabel(content, &lv_font_montserrat_36, COLOR_OUTSIDE);
  analogOutsideDecimalLabel =
      makeLabel(content, &lv_font_montserrat_28, COLOR_OUTSIDE);
  analogOutsideUnitLabel =
      makeLabel(content, &clock_unit_28, COLOR_OUTSIDE);

  analogRoomTitleLabel = makeLabel(content, &clock_czech_20, COLOR_ROOM);
  lv_obj_set_style_text_letter_space(analogRoomTitleLabel, 1, 0);
  alignCenter(analogRoomTitleLabel, 112, -8);
  analogRoomValueLabel =
      makeLabel(content, &lv_font_montserrat_36, COLOR_ROOM);
  analogRoomDecimalLabel =
      makeLabel(content, &lv_font_montserrat_28, COLOR_ROOM);
  analogRoomUnitLabel = makeLabel(content, &clock_unit_28, COLOR_ROOM);

  analogMetricATitleLabel = makeLabel(content, &clock_czech_16, COLOR_AIR);
  analogMetricAValueLabel =
      makeLabel(content, &lv_font_montserrat_32, COLOR_AIR);
  analogMetricAUnitLabel = makeLabel(content, &clock_czech_16, COLOR_AIR);

  analogMetricBTitleLabel =
      makeLabel(content, &clock_czech_16, COLOR_HUMIDITY);
  analogMetricBValueLabel =
      makeLabel(content, &lv_font_montserrat_32, COLOR_HUMIDITY);
  analogMetricBUnitLabel =
      makeLabel(content, &clock_czech_16, COLOR_HUMIDITY);

  analogMetricDivider = lv_obj_create(content);
  lv_obj_set_size(analogMetricDivider, 138, 2);
  lv_obj_set_style_radius(analogMetricDivider, 1, 0);
  lv_obj_set_style_border_width(analogMetricDivider, 0, 0);
  lv_obj_set_style_bg_color(analogMetricDivider, analogTone(), 0);
  lv_obj_set_style_bg_opa(analogMetricDivider, LV_OPA_80, 0);
  lv_obj_clear_flag(analogMetricDivider, LV_OBJ_FLAG_SCROLLABLE);
  alignCenter(analogMetricDivider, 0, 120);

  lv_img_set_zoom(weatherImage, 256);
  alignCenter(weatherImage, 0, -70);
  alignCenter(weatherAnimation, 0, -70);

  analogHandsLayer = makeAnalogLayer(content, drawAnalogHandsEvent);
  lv_obj_move_foreground(analogHandsLayer);
  lv_obj_t *outlinedLabels[] = {
      dateLabel,
      namedayLabel,
      analogOutsideTitleLabel,
      analogOutsideValueLabel,
      analogOutsideDecimalLabel,
      analogOutsideUnitLabel,
      analogRoomTitleLabel,
      analogRoomValueLabel,
      analogRoomDecimalLabel,
      analogRoomUnitLabel,
      analogMetricATitleLabel,
      analogMetricAValueLabel,
      analogMetricAUnitLabel,
      analogMetricBTitleLabel,
      analogMetricBValueLabel,
      analogMetricBUnitLabel,
  };
  for (lv_obj_t *label : outlinedLabels) {
    lv_obj_add_event_cb(label, drawAnalogOutlinedLabelEvent,
                        LV_EVENT_DRAW_MAIN_BEGIN, nullptr);
  }
  updateAnalogValueLayerOrder();
  if (!analogLayoutEnabled()) {
    lv_obj_t *analogOnly[] = {
        analogDialLayer,          analogHandsLayer,
        analogOutsideTitleLabel, analogOutsideValueLabel,
        analogOutsideDecimalLabel, analogOutsideUnitLabel,
        analogRoomTitleLabel,    analogRoomValueLabel,
        analogRoomDecimalLabel,  analogRoomUnitLabel,
        analogMetricATitleLabel, analogMetricAValueLabel,
        analogMetricAUnitLabel,  analogMetricBTitleLabel,
        analogMetricBValueLabel, analogMetricBUnitLabel,
        analogMetricDivider,
    };
    for (lv_obj_t *object : analogOnly)
      lv_obj_add_flag(object, LV_OBJ_FLAG_HIDDEN);
  }
}

lv_color_t interpolateColor(uint32_t from, uint32_t to, float progress) {
  progress = constrain(progress, 0.0f, 1.0f);
  const uint8_t fromRed = static_cast<uint8_t>((from >> 16) & 0xFF);
  const uint8_t fromGreen = static_cast<uint8_t>((from >> 8) & 0xFF);
  const uint8_t fromBlue = static_cast<uint8_t>(from & 0xFF);
  const uint8_t toRed = static_cast<uint8_t>((to >> 16) & 0xFF);
  const uint8_t toGreen = static_cast<uint8_t>((to >> 8) & 0xFF);
  const uint8_t toBlue = static_cast<uint8_t>(to & 0xFF);
  const uint8_t red = static_cast<uint8_t>(
      fromRed + (static_cast<int>(toRed) - fromRed) * progress);
  const uint8_t green = static_cast<uint8_t>(
      fromGreen + (static_cast<int>(toGreen) - fromGreen) * progress);
  const uint8_t blue = static_cast<uint8_t>(
      fromBlue + (static_cast<int>(toBlue) - fromBlue) * progress);
  return LV_COLOR_MAKE(red, green, blue);
}

lv_color_t metricColorForValue(float value,
                               const ClockMetricColorScale &scale) {
  if (std::isnan(value)) return COLOR_MUTED;
  const uint8_t count = constrain(
      scale.count, static_cast<uint8_t>(1),
      static_cast<uint8_t>(CLOCK_METRIC_COLOR_POINT_COUNT));
  if (value <= scale.points[0].value) {
    return configuredColor(scale.points[0].color);
  }
  for (uint8_t index = 1; index < count; ++index) {
    if (value < scale.points[index].value) {
      const ClockMetricColorPoint &from = scale.points[index - 1];
      const ClockMetricColorPoint &to = scale.points[index];
      return interpolateColor(from.color, to.color,
                              (value - from.value) / (to.value - from.value));
    }
  }
  return configuredColor(scale.points[count - 1].color);
}

lv_obj_t *makeLabel(lv_obj_t *parent, const lv_font_t *font, lv_color_t color) {
  lv_obj_t *label = lv_label_create(parent);
  lv_obj_set_style_text_font(label, font, 0);
  lv_obj_set_style_text_color(label, color, 0);
  return label;
}

void alignCenter(lv_obj_t *object, int x, int y) {
  lv_obj_align(object, LV_ALIGN_CENTER, x, y);
}

void alignAnalogValue(lv_obj_t *valueLabel, lv_obj_t *unitLabel, int centerX,
                      int centerY) {
  lv_obj_update_layout(valueLabel);
  lv_obj_update_layout(unitLabel);
  constexpr int UNIT_GAP = 6;
  const int totalWidth = lv_obj_get_width(valueLabel) + UNIT_GAP +
                         lv_obj_get_width(unitLabel);
  const int left = centerX - totalWidth / 2;
  lv_obj_align(valueLabel, LV_ALIGN_CENTER,
               left + lv_obj_get_width(valueLabel) / 2, centerY);
  lv_obj_align(unitLabel, LV_ALIGN_CENTER,
               left + lv_obj_get_width(valueLabel) + UNIT_GAP +
                   lv_obj_get_width(unitLabel) / 2,
               centerY + 5);
}

bool setLabelTextIfChanged(lv_obj_t *label, const char *text) {
  if (strcmp(lv_label_get_text(label), text) == 0) return false;
  lv_label_set_text(label, text);
  return true;
}

bool setAnalogValue(lv_obj_t *valueLabel, lv_obj_t *unitLabel, float value,
                    uint8_t decimals, const char *unit, int centerX,
                    int centerY) {
  char valueText[20];
  if (std::isnan(value)) {
    strlcpy(valueText, "--", sizeof(valueText));
  } else {
    snprintf(valueText, sizeof(valueText), "%.*f", constrain(decimals, 0, 2),
             value);
    char *decimalPoint = strchr(valueText, '.');
    if (decimalPoint != nullptr) *decimalPoint = ',';
  }
  const bool changed = setLabelTextIfChanged(valueLabel, valueText) |
                       setLabelTextIfChanged(unitLabel, unit);
  if (changed) alignAnalogValue(valueLabel, unitLabel, centerX, centerY);
  return changed;
}

void setAnalogTemperature(lv_obj_t *integerLabel, lv_obj_t *decimalLabel,
                          lv_obj_t *unitLabel, float value, uint8_t decimals,
                          const char *unit, int centerX, int centerY) {
  char integerText[20];
  char decimalText[8] = "";
  if (std::isnan(value)) {
    strlcpy(integerText, "--", sizeof(integerText));
  } else {
    char valueText[20];
    snprintf(valueText, sizeof(valueText), "%.*f", constrain(decimals, 0, 2),
             value);
    char *decimalPoint = strchr(valueText, '.');
    if (decimalPoint != nullptr) {
      snprintf(decimalText, sizeof(decimalText), ",%s", decimalPoint + 1);
      *decimalPoint = '\0';
    }
    strlcpy(integerText, valueText, sizeof(integerText));
  }

  const bool changed = setLabelTextIfChanged(integerLabel, integerText) |
                       setLabelTextIfChanged(decimalLabel, decimalText) |
                       setLabelTextIfChanged(unitLabel, unit);
  if (!changed) return;
  lv_obj_update_layout(integerLabel);
  lv_obj_update_layout(decimalLabel);
  lv_obj_update_layout(unitLabel);

  constexpr int DECIMAL_GAP = 1;
  constexpr int UNIT_GAP = 5;
  const int decimalWidth =
      decimalText[0] == '\0' ? 0 : lv_obj_get_width(decimalLabel);
  const int totalWidth = lv_obj_get_width(integerLabel) + decimalWidth +
                         (decimalWidth > 0 ? DECIMAL_GAP : 0) + UNIT_GAP +
                         lv_obj_get_width(unitLabel);
  int left = centerX - totalWidth / 2;
  alignCenter(integerLabel, left + lv_obj_get_width(integerLabel) / 2,
              centerY);
  left += lv_obj_get_width(integerLabel);
  if (decimalWidth > 0) {
    left += DECIMAL_GAP;
    alignCenter(decimalLabel, left + decimalWidth / 2, centerY + 4);
    left += decimalWidth;
  }
  left += UNIT_GAP;
  alignCenter(unitLabel, left + lv_obj_get_width(unitLabel) / 2, centerY + 4);
}

int analogMetricLineWidth(lv_obj_t *titleLabel, lv_obj_t *valueLabel,
                          lv_obj_t *unitLabel) {
  lv_obj_update_layout(titleLabel);
  lv_obj_update_layout(valueLabel);
  lv_obj_update_layout(unitLabel);
  constexpr int TITLE_GAP = 12;
  constexpr int UNIT_GAP = 7;
  return lv_obj_get_width(titleLabel) + TITLE_GAP +
         lv_obj_get_width(valueLabel) + UNIT_GAP + lv_obj_get_width(unitLabel);
}

void alignAnalogMetricLine(lv_obj_t *titleLabel, lv_obj_t *valueLabel,
                           lv_obj_t *unitLabel, int centerY,
                           int unitOffsetY = 6) {
  constexpr int TITLE_GAP = 12;
  constexpr int UNIT_GAP = 7;
  const int totalWidth =
      analogMetricLineWidth(titleLabel, valueLabel, unitLabel);
  int left = -totalWidth / 2;
  alignCenter(titleLabel, left + lv_obj_get_width(titleLabel) / 2, centerY + 5);
  left += lv_obj_get_width(titleLabel) + TITLE_GAP;
  alignCenter(valueLabel, left + lv_obj_get_width(valueLabel) / 2, centerY);
  left += lv_obj_get_width(valueLabel) + UNIT_GAP;
  alignCenter(unitLabel, left + lv_obj_get_width(unitLabel) / 2,
              centerY + unitOffsetY);
}

void updateAnalogMetricDivider() {
  if (analogMetricDivider == nullptr) return;
  constexpr int MINIMUM_WIDTH = 138;
  constexpr int HORIZONTAL_PADDING = 12;
  constexpr int MAXIMUM_WIDTH = 250;
  const int widestLine =
      max(analogMetricLineWidth(analogMetricATitleLabel,
                                analogMetricAValueLabel,
                                analogMetricAUnitLabel),
          analogMetricLineWidth(analogMetricBTitleLabel,
                                analogMetricBValueLabel,
                                analogMetricBUnitLabel));
  const int dividerWidth =
      constrain(widestLine + HORIZONTAL_PADDING, MINIMUM_WIDTH, MAXIMUM_WIDTH);
  if (lv_obj_get_width(analogMetricDivider) != dividerWidth)
    lv_obj_set_width(analogMetricDivider, dividerWidth);
  alignCenter(analogMetricDivider, 0, 120);
}

void applyAnalogColors() {
  if (!analogLayoutEnabled() || analogDialLayer == nullptr) return;
  const bool redNight = redNightVisualEnabled();
  const lv_color_t unifiedColor = analogTone();
  const lv_color_t outside =
      redNight ? COLOR_ERROR
               : analogMonochromeValuesEnabled
                     ? unifiedColor
                     : metricColorForValue(currentValues.leftTemperatureC,
                                           leftValueColorScale);
  const lv_color_t room =
      redNight ? COLOR_ERROR
               : analogMonochromeValuesEnabled
                     ? unifiedColor
                     : metricColorForValue(currentValues.rightTemperatureC,
                                           rightValueColorScale);
  const lv_color_t metricA =
      redNight ? COLOR_ERROR
               : analogMonochromeValuesEnabled
                     ? unifiedColor
                     : metricColorForValue(currentValues.metricAValue,
                                           metricAColorScale);
  const lv_color_t metricB =
      redNight ? COLOR_ERROR
               : analogMonochromeValuesEnabled
                     ? unifiedColor
                     : metricColorForValue(currentValues.metricBValue,
                                           metricBColorScale);
  lv_obj_t *outsideLabels[] = {
      analogOutsideTitleLabel, analogOutsideValueLabel,
      analogOutsideDecimalLabel, analogOutsideUnitLabel};
  lv_obj_t *roomLabels[] = {analogRoomTitleLabel, analogRoomValueLabel,
                            analogRoomDecimalLabel, analogRoomUnitLabel};
  lv_obj_t *metricALabels[] = {analogMetricATitleLabel,
                               analogMetricAValueLabel,
                               analogMetricAUnitLabel};
  lv_obj_t *metricBLabels[] = {analogMetricBTitleLabel,
                               analogMetricBValueLabel,
                               analogMetricBUnitLabel};
  for (lv_obj_t *label : outsideLabels) setTextColor(label, outside);
  for (lv_obj_t *label : roomLabels) setTextColor(label, room);
  for (lv_obj_t *label : metricALabels) setTextColor(label, metricA);
  for (lv_obj_t *label : metricBLabels) setTextColor(label, metricB);
  lv_obj_set_style_bg_color(
      analogMetricDivider, redNight ? COLOR_ERROR : unifiedColor, 0);
  setTextColor(dateLabel, redNight ? COLOR_ERROR
                                  : analogMonochromeValuesEnabled
                                        ? unifiedColor
                                        : configuredColor(analogDateColor));
  if (namedayLabel != nullptr)
    setTextColor(namedayLabel, redNight ? COLOR_ERROR
                                        : analogMonochromeValuesEnabled
                                              ? unifiedColor
                                              : configuredColor(analogDateColor));
  const lv_color_t weather =
      redNight ? COLOR_ERROR
               : analogMonochromeValuesEnabled
                     ? unifiedColor
                     : configuredColor(monochromeWeatherIconColor);
  const bool animationIsMonochrome =
      strncmp(weatherAnimationKey, "monochrome-", 11) == 0;
  lv_obj_set_style_img_recolor(weatherImage, weather, 0);
  lv_obj_set_style_img_recolor_opa(weatherImage, LV_OPA_COVER, 0);
  lv_obj_set_style_img_recolor(weatherAnimation, weather, 0);
  lv_obj_set_style_img_recolor_opa(
      weatherAnimation,
      redNight || analogMonochromeValuesEnabled || animationIsMonochrome
          ? LV_OPA_COVER
          : LV_OPA_TRANSP,
      0);
  setTextColor(roomIconLabel, room);
}

void alignConnectionStatusIcons() {
  const int STATUS_Y = analogLayoutEnabled() ? -177 : 202;
  constexpr int STATUS_SPACING = 28;
  const bool redNightVisual = redNightVisualEnabled();
  const bool showWifi = !redNightVisual || wifiConnected;
  const bool showHomeAssistant =
      homeAssistantStatusRelevant &&
      (!redNightVisual || currentValues.homeAssistantOnline);
  const bool showWeb = webActive;

  lv_obj_t *icons[] = {lightningStatusLabel, wifiStatusLabel, statusLabel,
                       webStatusLabel};
  const bool visible[] = {lightningAlertActive && ROUND_DIAL_INFO_SHOWN,
                          showWifi && ROUND_DIAL_INFO_SHOWN,
                          showHomeAssistant && ROUND_DIAL_INFO_SHOWN,
                          showWeb && ROUND_DIAL_INFO_SHOWN};
  constexpr int ICON_COUNT = 4;
  // Ikony stojí po STATUS_SPACING od středu ke středu. Blesk nese i vzdálenost,
  // takže je širší; řada se proto skládá podle skutečných šířek s mezerou,
  // která mezi jednoznakovými ikonami vychází stejně jako dřív.
  constexpr int ICON_WIDTH = 16;
  const int gap = STATUS_SPACING - ICON_WIDTH;
  int widths[ICON_COUNT] = {};
  int totalWidth = 0;
  int visibleCount = 0;
  for (int index = 0; index < ICON_COUNT; ++index) {
    if (!visible[index]) continue;
    lv_obj_update_layout(icons[index]);
    widths[index] = index == 0 ? lv_obj_get_width(icons[index]) : ICON_WIDTH;
    totalWidth += widths[index];
    ++visibleCount;
  }
  if (visibleCount > 1) totalWidth += (visibleCount - 1) * gap;

  int left = -totalWidth / 2;
  for (int index = 0; index < ICON_COUNT; ++index) {
    if (!visible[index]) {
      lv_obj_add_flag(icons[index], LV_OBJ_FLAG_HIDDEN);
      continue;
    }
    lv_obj_clear_flag(icons[index], LV_OBJ_FLAG_HIDDEN);
    alignCenter(icons[index], left + widths[index] / 2, STATUS_Y);
    left += widths[index] + gap;
  }
}

void applyConnectionStatusColors() {
  // Blesk je výstraha, takže svítí červeně v denním i nočním vzhledu.
  setTextColor(lightningStatusLabel, COLOR_ERROR);
  if (redNightVisualEnabled()) {
    setTextColor(wifiStatusLabel, COLOR_ERROR);
    setTextColor(statusLabel, COLOR_ERROR);
    setTextColor(webStatusLabel, COLOR_ERROR);
  } else {
    const lv_color_t connectedColor =
        analogLayoutEnabled() ? analogTone() : COLOR_AIR;
    const lv_color_t settingsColor =
        analogLayoutEnabled() ? analogTone() : COLOR_OUTSIDE;
    setTextColor(wifiStatusLabel,
                 wifiConnected ? connectedColor : COLOR_ERROR);
    setTextColor(statusLabel, homeAssistantStatusColor(connectedColor));
    setTextColor(webStatusLabel, settingsColor);
  }
  alignConnectionStatusIcons();
}

void makeChildrenTapThrough(lv_obj_t *parent) {
  const uint32_t childCount = lv_obj_get_child_cnt(parent);
  for (uint32_t index = 0; index < childCount; ++index) {
    lv_obj_t *child = lv_obj_get_child(parent, index);
    lv_obj_clear_flag(child, LV_OBJ_FLAG_CLICKABLE);
    makeChildrenTapThrough(child);
  }
}

lv_obj_t *makeDivider(lv_obj_t *parent, int width, int height, int x, int y) {
  lv_obj_t *divider = lv_obj_create(parent);
  lv_obj_set_size(divider, width, height);
  lv_obj_set_style_radius(divider, 3, 0);
  lv_obj_set_style_border_width(divider, 0, 0);
  lv_obj_set_style_bg_color(divider, COLOR_DIVIDER, 0);
  alignCenter(divider, x, y);
  lv_obj_clear_flag(divider, LV_OBJ_FLAG_SCROLLABLE);
  return divider;
}

void setTopValue(float value, uint8_t decimals, int centerX,
                 lv_obj_t *integerLabel, lv_obj_t *decimalLabel,
                 lv_obj_t *unitLabel) {
  char valueText[20];
  if (std::isnan(value)) {
    snprintf(valueText, sizeof(valueText), "--");
  } else {
    snprintf(valueText, sizeof(valueText), "%.*f", constrain(decimals, 0, 2),
             value);
  }

  char *decimalPoint = strchr(valueText, '.');
  char decimalText[8] = "";
  if (decimalPoint != nullptr) {
    snprintf(decimalText, sizeof(decimalText), ",%s", decimalPoint + 1);
    *decimalPoint = '\0';
  }

  lv_label_set_text(integerLabel, valueText);
  lv_label_set_text(decimalLabel, decimalText);
  lv_obj_update_layout(integerLabel);
  lv_obj_update_layout(decimalLabel);
  lv_obj_update_layout(unitLabel);

  constexpr int DECIMAL_GAP = 1;
  constexpr int UNIT_GAP = 6;
  const int decimalWidth = decimalText[0] == '\0' ? 0 : lv_obj_get_width(decimalLabel);
  const int totalWidth = lv_obj_get_width(integerLabel) + decimalWidth +
                         (decimalWidth > 0 ? DECIMAL_GAP : 0) + UNIT_GAP +
                         lv_obj_get_width(unitLabel);
  int x = centerX - totalWidth / 2;
  lv_obj_set_pos(integerLabel, x, 262);
  x += lv_obj_get_width(integerLabel) + (decimalWidth > 0 ? DECIMAL_GAP : 0);
  lv_obj_set_pos(decimalLabel, x, 275);
  x += decimalWidth + UNIT_GAP;
  lv_obj_set_pos(unitLabel, x, 264);
}

void alignCo2Value() {
  lv_obj_update_layout(co2ValueLabel);
  lv_obj_update_layout(co2UnitLabel);
  constexpr int GAP = 7;
  const int totalWidth = lv_obj_get_width(co2ValueLabel) + GAP +
                         lv_obj_get_width(co2UnitLabel);
  const int x = 240 - totalWidth / 2;
  lv_obj_set_pos(co2ValueLabel, x, 320);
  lv_obj_set_pos(co2UnitLabel, x + lv_obj_get_width(co2ValueLabel) + GAP, 334);
}

void alignMetricBValue() {
  lv_obj_update_layout(humidityTitleLabel);
  lv_obj_update_layout(humidityValueLabel);
  lv_obj_update_layout(humidityUnitLabel);
  constexpr int TITLE_VALUE_GAP = 12;
  constexpr int VALUE_UNIT_GAP = 4;
  const int titleWidth = lv_obj_get_width(humidityTitleLabel);
  const int valueWidth = lv_obj_get_width(humidityValueLabel);
  const int unitWidth = lv_obj_get_width(humidityUnitLabel);
  const int totalWidth = titleWidth + TITLE_VALUE_GAP + valueWidth +
                         (unitWidth > 0 ? VALUE_UNIT_GAP + unitWidth : 0);
  int x = -totalWidth / 2;
  alignCenter(humidityTitleLabel, x + titleWidth / 2, 151);
  x += titleWidth + TITLE_VALUE_GAP;
  alignCenter(humidityValueLabel, x + valueWidth / 2, 151);
  x += valueWidth + VALUE_UNIT_GAP;
  alignCenter(humidityUnitLabel, x + unitWidth / 2, 154);
}

void formatMetricValue(char *buffer, size_t bufferSize, float value,
                       uint8_t decimals) {
  if (std::isnan(value)) {
    strlcpy(buffer, "--", bufferSize);
    return;
  }
  snprintf(buffer, bufferSize, "%.*f", constrain(decimals, 0, 2), value);
}

void makeSecondRing(lv_obj_t *parent) {
  for (int index = 0; index < SECOND_DOT_COUNT; ++index) {
    const float angle = (static_cast<float>(index) / SECOND_DOT_COUNT) *
                            2.0f * PI_VALUE -
                        PI_VALUE / 2.0f;
    const int x = 240 + static_cast<int>(std::round(std::cos(angle) *
                                                    SECOND_RING_RADIUS));
    const int y = 240 + static_cast<int>(std::round(std::sin(angle) *
                                                    SECOND_RING_RADIUS));
    secondDotCenterX[index] = x;
    secondDotCenterY[index] = y;
    secondDots[index] = lv_obj_create(parent);
    lv_obj_set_size(secondDots[index], secondRingBackgroundDotSize,
                    secondRingBackgroundDotSize);
    lv_obj_set_style_radius(secondDots[index], LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(secondDots[index], 0, 0);
    lv_obj_set_style_bg_color(secondDots[index],
                              lv_color_make(secondRingBackgroundBrightness,
                                            secondRingBackgroundBrightness,
                                            secondRingBackgroundBrightness),
                              0);
    lv_obj_set_style_pad_all(secondDots[index], 0, 0);
    lv_obj_set_pos(secondDots[index], x - secondRingBackgroundDotSize / 2,
                   y - secondRingBackgroundDotSize / 2);
    lv_obj_clear_flag(secondDots[index], LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(secondDots[index], LV_OBJ_FLAG_CLICKABLE);
  }

  auto makeArc = [parent]() {
    lv_obj_t *arc = lv_arc_create(parent);
    lv_arc_set_rotation(arc, 270);
    lv_obj_remove_style(arc, nullptr, LV_PART_KNOB);
    lv_obj_remove_style(arc, nullptr, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(arc, false, LV_PART_MAIN);
    lv_obj_clear_flag(arc, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(arc, LV_OBJ_FLAG_CLICKABLE);
    return arc;
  };
  auto makeBridge = [parent]() {
    lv_obj_t *line = lv_line_create(parent);
    lv_obj_set_size(line, 480, 480);
    lv_obj_set_pos(line, 0, 0);
    lv_obj_set_style_line_rounded(line, false, 0);
    lv_obj_clear_flag(line, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(line, LV_OBJ_FLAG_CLICKABLE);
    return line;
  };
  secondLineBackgroundArc = makeArc();
  secondLineFadeArc = makeArc();
  secondLineActiveArc = makeArc();
  secondLineActiveBridge = makeBridge();

  secondCometHead = lv_obj_create(parent);
  lv_obj_set_style_radius(secondCometHead, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_border_width(secondCometHead, 0, 0);
  lv_obj_set_style_pad_all(secondCometHead, 0, 0);
  lv_obj_clear_flag(secondCometHead, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_clear_flag(secondCometHead, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_flag(secondCometHead, LV_OBJ_FLAG_HIDDEN);
}

lv_color_t brightnessScaledColor(uint32_t color, uint8_t brightness) {
  const uint8_t red = static_cast<uint8_t>(
      (((color >> 16) & 0xFF) * brightness + 127) / 255);
  const uint8_t green = static_cast<uint8_t>(
      (((color >> 8) & 0xFF) * brightness + 127) / 255);
  const uint8_t blue = static_cast<uint8_t>(
      ((color & 0xFF) * brightness + 127) / 255);
  return lv_color_make(red, green, blue);
}

uint8_t brightnessScaledChannel(uint32_t color, uint8_t brightness,
                                uint8_t shift) {
  return static_cast<uint8_t>(
      (((color >> shift) & 0xFF) * brightness + 127) / 255);
}

lv_point_t secondLinePoint(float fraction) {
  const float angle = fraction * 2.0f * PI_VALUE - PI_VALUE / 2.0f;
  return {
      static_cast<lv_coord_t>(240 + std::round(std::cos(angle) * SECOND_RING_RADIUS)),
      static_cast<lv_coord_t>(240 + std::round(std::sin(angle) * SECOND_RING_RADIUS)),
  };
}

void configureSecondArc(lv_obj_t *arc, uint8_t width, lv_color_t color) {
  const int diameter = static_cast<int>(SECOND_RING_RADIUS * 2.0f) + width;
  lv_obj_set_size(arc, diameter, diameter);
  alignCenter(arc, 0, 0);
  lv_obj_set_style_arc_width(arc, width, LV_PART_MAIN);
  lv_obj_set_style_arc_color(arc, color, LV_PART_MAIN);
}

void renderSecondDots(unsigned long now) {
  const unsigned long elapsed = now - secondFadeStartedAt;
  for (int index = 0; index < SECOND_DOT_COUNT; ++index) {
    const bool dotsEffect = secondEffect == CLOCK_SECOND_EFFECT_DOTS;
    if (!secondRingEnabled || !dotsEffect) {
      lv_obj_add_flag(secondDots[index], LV_OBJ_FLAG_HIDDEN);
      continue;
    }
    lv_obj_clear_flag(secondDots[index], LV_OBJ_FLAG_HIDDEN);
    float intensity = 0.0f;
    if (secondFadeActive) {
      const unsigned long fadeStart =
          static_cast<unsigned long>(index) * SECOND_FADE_START_SPAN_MS /
          (SECOND_DOT_COUNT - 1);
      if (elapsed <= fadeStart) {
        intensity = 1.0f;
      } else if (elapsed < fadeStart + SECOND_FADE_DOT_MS) {
        const unsigned long dotElapsed = elapsed - fadeStart;
        const float fadeProgress = static_cast<float>(dotElapsed) /
                                   SECOND_FADE_DOT_MS;
        intensity = 1.0f - fadeProgress;
      }
    }

    // Nová minuta má před doznívajícím starým prstencem prioritu.
    if (index < displayedSecond) intensity = 1.0f;
    // Noční režim mění pouze aktivní část prstence. Neaktivní pozadí zůstává
    // v uživatelem nastavené barvě a jasu.
    const uint32_t activeColor =
        redNightVisualEnabled() ? 0xFF0000 : secondDotColor;
    const uint8_t backgroundRed = brightnessScaledChannel(
        secondRingBackgroundColor, secondRingBackgroundBrightness, 16);
    const uint8_t backgroundGreen = brightnessScaledChannel(
        secondRingBackgroundColor, secondRingBackgroundBrightness, 8);
    const uint8_t backgroundBlue = brightnessScaledChannel(
        secondRingBackgroundColor, secondRingBackgroundBrightness, 0);
    const uint8_t activeRed =
        brightnessScaledChannel(activeColor, secondDotBrightness, 16);
    const uint8_t activeGreen =
        brightnessScaledChannel(activeColor, secondDotBrightness, 8);
    const uint8_t activeBlue =
        brightnessScaledChannel(activeColor, secondDotBrightness, 0);
    const uint8_t red = static_cast<uint8_t>(
        backgroundRed + (static_cast<int>(activeRed) - backgroundRed) *
                            intensity);
    const uint8_t green = static_cast<uint8_t>(
        backgroundGreen + (static_cast<int>(activeGreen) - backgroundGreen) *
                              intensity);
    const uint8_t blue = static_cast<uint8_t>(
        backgroundBlue + (static_cast<int>(activeBlue) - backgroundBlue) *
                             intensity);
    const uint8_t renderedSize = constrain(
        static_cast<int>(std::round(
            secondRingBackgroundDotSize +
            (static_cast<int>(secondDotSize) - secondRingBackgroundDotSize) *
                intensity)),
        1, 10);
    lv_obj_set_size(secondDots[index], renderedSize, renderedSize);
    lv_obj_set_pos(secondDots[index],
                   secondDotCenterX[index] - renderedSize / 2,
                   secondDotCenterY[index] - renderedSize / 2);
    lv_obj_set_style_bg_color(
        secondDots[index], lv_color_make(red, green, blue), 0);
  }
}

void renderSecondComet(unsigned long now) {
  const bool visible = secondRingEnabled &&
                       secondEffect == CLOCK_SECOND_EFFECT_COMET;
  if (visible)
    lv_obj_clear_flag(secondCometHead, LV_OBJ_FLAG_HIDDEN);
  else
    lv_obj_add_flag(secondCometHead, LV_OBJ_FLAG_HIDDEN);
  if (!visible) return;

  const uint32_t configuredActiveColor =
      redNightVisualEnabled() ? 0xFF0000 : secondDotColor;
  const float elapsedWithinSecond = constrain(
      static_cast<float>(now - secondTickStartedAt) / 1000.0f, 0.0f, 1.0f);
  const float headSecond =
      static_cast<float>(displayedSecond) + elapsedWithinSecond;
  const float pulse = std::sin(elapsedWithinSecond * PI_VALUE);
  const uint8_t pulsingBrightness = constrain(
      static_cast<int>(std::round(secondDotBrightness *
                                  (1.0f + 0.35f * pulse))),
      0, 255);

  // Tečky zůstávají na pevných bodech kružnice. Plynulý pohyb vzniká pouze
  // přeléváním jasu mezi sousedními body, takže ocas nemůže kličkovat do stran.
  for (int index = 0; index < SECOND_DOT_COUNT; ++index) {
    float distanceBehind = headSecond - static_cast<float>(index);
    while (distanceBehind < -30.0f) distanceBehind += 60.0f;
    while (distanceBehind >= 30.0f) distanceBehind -= 60.0f;

    float trailIntensity = 0.0f;
    if (distanceBehind >= 0.45f &&
        distanceBehind <= SECOND_COMET_TRAIL_SECONDS) {
      const float trailPosition =
          distanceBehind / SECOND_COMET_TRAIL_SECONDS;
      trailIntensity = 0.65f *
                       (1.0f - trailPosition) * (1.0f - trailPosition);
    }

    if (trailIntensity < 0.015f) {
      lv_obj_add_flag(secondDots[index], LV_OBJ_FLAG_HIDDEN);
      continue;
    }
    lv_obj_clear_flag(secondDots[index], LV_OBJ_FLAG_HIDDEN);
    const uint8_t activeRed =
        brightnessScaledChannel(configuredActiveColor, secondDotBrightness, 16);
    const uint8_t activeGreen =
        brightnessScaledChannel(configuredActiveColor, secondDotBrightness, 8);
    const uint8_t activeBlue =
        brightnessScaledChannel(configuredActiveColor, secondDotBrightness, 0);
    const uint8_t renderedSize = secondDotSize;
    lv_obj_set_size(secondDots[index], renderedSize, renderedSize);
    lv_obj_set_pos(secondDots[index],
                   secondDotCenterX[index] - renderedSize / 2,
                   secondDotCenterY[index] - renderedSize / 2);
    lv_obj_set_style_bg_color(
        secondDots[index],
        lv_color_make(static_cast<uint8_t>(activeRed * trailIntensity),
                      static_cast<uint8_t>(activeGreen * trailIntensity),
                      static_cast<uint8_t>(activeBlue * trailIntensity)),
        0);
  }

  const uint8_t headRed =
      brightnessScaledChannel(configuredActiveColor, pulsingBrightness, 16);
  const uint8_t headGreen =
      brightnessScaledChannel(configuredActiveColor, pulsingBrightness, 8);
  const uint8_t headBlue =
      brightnessScaledChannel(configuredActiveColor, pulsingBrightness, 0);
  const uint8_t headSize =
      constrain(static_cast<int>(secondDotSize) + 3, 4, 13);
  const lv_point_t headCenter = secondLinePoint(headSecond / 60.0f);
  lv_obj_set_size(secondCometHead, headSize, headSize);
  lv_obj_set_pos(secondCometHead, headCenter.x - headSize / 2,
                 headCenter.y - headSize / 2);
  lv_obj_set_style_bg_color(secondCometHead,
                            lv_color_make(headRed, headGreen, headBlue), 0);
}

void renderSecondLine(unsigned long now) {
  const bool visible = secondRingEnabled &&
                       secondEffect == CLOCK_SECOND_EFFECT_LINE;
  lv_obj_t *objects[] = {secondLineBackgroundArc, secondLineFadeArc,
                         secondLineActiveArc, secondLineActiveBridge};
  for (lv_obj_t *object : objects) {
    if (visible) {
      lv_obj_clear_flag(object, LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_obj_add_flag(object, LV_OBJ_FLAG_HIDDEN);
    }
  }
  if (!visible) return;

  const uint32_t configuredActiveColor =
      redNightVisualEnabled() ? 0xFF0000 : secondDotColor;
  const lv_color_t backgroundColor = brightnessScaledColor(
      secondRingBackgroundColor, secondRingBackgroundBrightness);
  const lv_color_t activeColor =
      brightnessScaledColor(configuredActiveColor, secondDotBrightness);
  configureSecondArc(secondLineBackgroundArc, secondRingBackgroundDotSize,
                     backgroundColor);
  configureSecondArc(secondLineActiveArc, secondDotSize, activeColor);
  lv_arc_set_bg_angles(secondLineBackgroundArc, 0, 360);
  lv_obj_set_style_line_color(secondLineActiveBridge, activeColor, 0);
  lv_obj_set_style_line_width(secondLineActiveBridge, secondDotSize, 0);

  const float elapsedWithinSecond = constrain(
      static_cast<float>(now - secondTickStartedAt) / 1000.0f, 0.0f, 1.0f);
  const float activeDegrees = constrain(
      (static_cast<float>(displayedSecond) + elapsedWithinSecond) * 6.0f,
      0.0f, 360.0f);
  const int activeWholeDegrees = static_cast<int>(std::floor(activeDegrees));
  if (activeWholeDegrees <= 0) {
    lv_obj_add_flag(secondLineActiveArc, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_arc_set_bg_angles(secondLineActiveArc, 0,
                         min(activeWholeDegrees, 360));
  }
  if (activeDegrees > activeWholeDegrees && activeDegrees < 360.0f) {
    secondLineActiveBridgePoints[0] =
        secondLinePoint(activeWholeDegrees / 360.0f);
    secondLineActiveBridgePoints[1] = secondLinePoint(activeDegrees / 360.0f);
    lv_line_set_points(secondLineActiveBridge, secondLineActiveBridgePoints, 2);
  } else {
    lv_obj_add_flag(secondLineActiveBridge, LV_OBJ_FLAG_HIDDEN);
  }

  if (secondFadeActive) {
    const float progress = constrain(
        static_cast<float>(now - secondFadeStartedAt) /
            SECOND_LINE_FADE_TOTAL_MS,
        0.0f, 1.0f);
    // Smoothstep má nulovou rychlost na začátku i na konci. Starý kruh tak
    // neproblikne ani náhle nezmizí, ale plynule se rozpustí do pozadí.
    const float intensity = 1.0f - progress * progress * (3.0f - 2.0f * progress);
    const uint8_t backgroundRed = brightnessScaledChannel(
        secondRingBackgroundColor, secondRingBackgroundBrightness, 16);
    const uint8_t backgroundGreen = brightnessScaledChannel(
        secondRingBackgroundColor, secondRingBackgroundBrightness, 8);
    const uint8_t backgroundBlue = brightnessScaledChannel(
        secondRingBackgroundColor, secondRingBackgroundBrightness, 0);
    const uint8_t activeRed = brightnessScaledChannel(
        configuredActiveColor, secondDotBrightness, 16);
    const uint8_t activeGreen = brightnessScaledChannel(
        configuredActiveColor, secondDotBrightness, 8);
    const uint8_t activeBlue = brightnessScaledChannel(
        configuredActiveColor, secondDotBrightness, 0);
    const lv_color_t fadingColor = lv_color_make(
        static_cast<uint8_t>(backgroundRed +
                             (activeRed - backgroundRed) * intensity),
        static_cast<uint8_t>(backgroundGreen +
                             (activeGreen - backgroundGreen) * intensity),
        static_cast<uint8_t>(backgroundBlue +
                             (activeBlue - backgroundBlue) * intensity));
    const uint8_t fadingWidth = constrain(
        static_cast<int>(std::round(
            secondRingBackgroundDotSize +
            (static_cast<int>(secondDotSize) - secondRingBackgroundDotSize) *
                intensity)),
        1, 10);
    configureSecondArc(secondLineFadeArc, fadingWidth, fadingColor);
    lv_arc_set_bg_angles(secondLineFadeArc, 0, 360);
  } else {
    lv_obj_add_flag(secondLineFadeArc, LV_OBJ_FLAG_HIDDEN);
  }
}

void renderSecondRing(unsigned long now) {
  if (analogLayoutEnabled() || retroLayoutEnabled()) {
    for (lv_obj_t *dot : secondDots) {
      if (dot != nullptr) lv_obj_add_flag(dot, LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_t *lineObjects[] = {secondLineBackgroundArc, secondLineFadeArc,
                               secondLineActiveArc, secondLineActiveBridge,
                               secondCometHead};
    for (lv_obj_t *object : lineObjects) {
      if (object != nullptr) lv_obj_add_flag(object, LV_OBJ_FLAG_HIDDEN);
    }
    secondFadeActive = false;
    return;
  }
  const unsigned long fadeDuration =
      secondEffect == CLOCK_SECOND_EFFECT_LINE ? SECOND_LINE_FADE_TOTAL_MS
                                               : SECOND_DOT_FADE_TOTAL_MS;
  if (secondFadeActive && now - secondFadeStartedAt >= fadeDuration) {
    secondFadeActive = false;
  }
  renderSecondDots(now);
  renderSecondLine(now);
  renderSecondComet(now);
}

void setTextColor(lv_obj_t *object, lv_color_t color) {
  if (object == nullptr) return;
  if (lv_obj_get_style_text_color(object, 0).full == color.full) return;
  lv_obj_set_style_text_color(object, color, 0);
}

void renderTimeColon(unsigned long now, bool force = false) {
  if (timeLabel == nullptr) return;
  if (timeColonEffect == CLOCK_TIME_COLON_STEADY) {
    if (force || lastRenderedTimeColonColor != UINT32_MAX) {
      lv_label_set_text(timeLabel, displayedTimeText);
      alignCenter(timeLabel, 0, -105);
      lastRenderedTimeColonColor = UINT32_MAX;
    }
    return;
  }

  const char *colon = strchr(displayedTimeText, ':');
  if (colon == nullptr) return;
  float intensity = (displayedSecond & 1U) == 0 ? 1.0f : 0.0f;
  if (timeColonEffect == CLOCK_TIME_COLON_FADE) {
    const float elapsedWithinSecond = constrain(
        static_cast<float>(now - secondTickStartedAt) / 1000.0f, 0.0f, 1.0f);
    const float phase = static_cast<float>(displayedSecond & 1U) +
                        elapsedWithinSecond;
    intensity = 0.5f - 0.5f * std::cos(phase * PI_VALUE);
  }
  // Inline barva dvojtečky musí na maximu přesně odpovídat barvě celého
  // časového labelu v červeném nočním režimu (COLOR_ERROR).
  const uint32_t baseColor = redNightVisualEnabled() ? 0xFF4848 : timeColor;
  const uint8_t red = static_cast<uint8_t>(
      std::round(((baseColor >> 16) & 0xFF) * intensity));
  const uint8_t green = static_cast<uint8_t>(
      std::round(((baseColor >> 8) & 0xFF) * intensity));
  const uint8_t blue = static_cast<uint8_t>(
      std::round((baseColor & 0xFF) * intensity));
  const uint32_t renderedColor =
      (static_cast<uint32_t>(red) << 16) |
      (static_cast<uint32_t>(green) << 8) | blue;
  if (!force && renderedColor == lastRenderedTimeColonColor) return;

  char renderedText[24];
  snprintf(renderedText, sizeof(renderedText), "%.*s#%02x%02x%02x :#%s",
           static_cast<int>(colon - displayedTimeText), displayedTimeText, red,
           green, blue, colon + 1);
  lv_label_set_text(timeLabel, renderedText);
  alignCenter(timeLabel, 0, -105);
  lastRenderedTimeColonColor = renderedColor;
}

void applyDashboardColors() {
  const bool animationIsMonochrome =
      strncmp(weatherAnimationKey, "monochrome-", 11) == 0;
  if (redNightVisualEnabled()) {
    lv_obj_t *coloredLabels[] = {
        timeLabel,          dateLabel,          namedayLabel,
        outsideTitleLabel,
        outsideIntegerLabel, outsideDecimalLabel, outsideUnitLabel,
        roomTitleLabel, roomIntegerLabel, roomDecimalLabel,
        roomUnitLabel,  outsideIconLabel,     roomIconLabel,
        co2TitleLabel,
        co2ValueLabel,     co2UnitLabel,        humidityTitleLabel,
        humidityValueLabel, humidityUnitLabel,
    };
    for (lv_obj_t *label : coloredLabels) setTextColor(label, COLOR_ERROR);
    setTextColor(radarClockLabel, statusLineColor());
    setTextColor(radarTitleLabel, COLOR_ERROR);
    setTextColor(radarRainLabel, COLOR_ERROR);
    updateRadarWarningLabel();
    setTextColor(radarRangeLabel, COLOR_ERROR);
    setTextColor(radarStatusLabel, COLOR_ERROR);
    lv_obj_set_style_img_recolor(weatherImage, COLOR_ERROR, 0);
    lv_obj_set_style_img_recolor_opa(weatherImage, LV_OPA_COVER, 0);
    lv_obj_set_style_img_recolor(roomWeatherImage, COLOR_ERROR, 0);
    lv_obj_set_style_img_recolor_opa(roomWeatherImage, LV_OPA_COVER, 0);
    lv_obj_set_style_img_recolor(weatherAnimation, COLOR_ERROR, 0);
    lv_obj_set_style_img_recolor_opa(weatherAnimation, LV_OPA_COVER, 0);
    lv_obj_set_style_img_recolor(roomWeatherAnimation, COLOR_ERROR, 0);
    lv_obj_set_style_img_recolor_opa(roomWeatherAnimation, LV_OPA_COVER, 0);
  } else {
    const lv_color_t configuredOutsideColor =
        metricColorForValue(currentValues.leftTemperatureC,
                            leftValueColorScale);
    const lv_color_t configuredRoomColor =
        metricColorForValue(currentValues.rightTemperatureC,
                            rightValueColorScale);
    setTextColor(timeLabel, configuredColor(timeColor));
    setTextColor(radarClockLabel, statusLineColor());
    setTextColor(radarTitleLabel, COLOR_OUTSIDE);
    setTextColor(radarRangeLabel, COLOR_OUTSIDE);
    setTextColor(radarRainLabel, COLOR_ROOM);
    updateRadarWarningLabel();
    setTextColor(radarStatusLabel, COLOR_OUTSIDE);
    setTextColor(dateLabel,
                 configuredColor(analogLayoutEnabled() ? analogDateColor
                                                       : dateColor));
    if (namedayLabel != nullptr)
      setTextColor(namedayLabel,
                   configuredColor(analogLayoutEnabled() ? analogDateColor
                                                         : dateColor));
    setTextColor(outsideTitleLabel, configuredOutsideColor);
    setTextColor(outsideIntegerLabel, configuredOutsideColor);
    setTextColor(outsideDecimalLabel, configuredOutsideColor);
    setTextColor(outsideUnitLabel, configuredOutsideColor);
    setTextColor(outsideIconLabel, configuredColor(leftWeatherIconColor));
    setTextColor(roomTitleLabel, configuredRoomColor);
    setTextColor(roomIntegerLabel, configuredRoomColor);
    setTextColor(roomDecimalLabel, configuredRoomColor);
    setTextColor(roomUnitLabel, configuredRoomColor);
    setTextColor(roomIconLabel, configuredColor(rightWeatherIconColor));
    const lv_color_t co2Color =
        metricColorForValue(currentValues.metricAValue, metricAColorScale);
    setTextColor(co2TitleLabel, co2Color);
    setTextColor(co2ValueLabel, co2Color);
    setTextColor(co2UnitLabel, co2Color);
    const lv_color_t configuredMetricBColor =
        metricColorForValue(currentValues.metricBValue, metricBColorScale);
    setTextColor(humidityTitleLabel, configuredMetricBColor);
    setTextColor(humidityValueLabel, configuredMetricBColor);
    setTextColor(humidityUnitLabel, configuredMetricBColor);
    const lv_color_t weatherColor =
        configuredColor(monochromeWeatherIconColor);
    lv_obj_set_style_img_recolor(weatherImage, weatherColor, 0);
    lv_obj_set_style_img_recolor_opa(weatherImage, LV_OPA_COVER, 0);
    lv_obj_set_style_img_recolor(roomWeatherImage, weatherColor, 0);
    lv_obj_set_style_img_recolor_opa(roomWeatherImage, LV_OPA_COVER, 0);
    lv_obj_set_style_img_recolor(weatherAnimation, weatherColor, 0);
    lv_obj_set_style_img_recolor_opa(
        weatherAnimation,
        animationIsMonochrome ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    lv_obj_set_style_img_recolor(roomWeatherAnimation, weatherColor, 0);
    lv_obj_set_style_img_recolor_opa(
        roomWeatherAnimation,
        animationIsMonochrome ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
  }
  applyConnectionStatusColors();
  applyValuesPageColors();
  applyRssColors();
  applyAgendaColors();
  applySchoolColors();
  applySkyColors();
  // Předpověď má barvu v každé hodnotě zvlášť, takže se přebarvuje tím, že se
  // řádky složí znovu.
  updateForecastPage();
  // Ukazatel obrazovek přebarvuje noční režim stejně jako všechno ostatní.
  updateScreenDots();
  renderSecondRing(millis());
  renderTimeColon(millis(), true);
  applyAnalogColors();
}

void updateBrightnessLabel(lv_obj_t *label, int brightness, int x, int y) {
  char text[8];
  snprintf(text, sizeof(text), "%d %%", brightness);
  lv_label_set_text(label, text);
  alignCenter(label, x, y);
}

void showSettings() {
  if (settingsVisible) return;
  if (settingsOpenCallback != nullptr) settingsOpenCallback();
  lv_slider_set_value(dayBrightnessSlider, savedDayBrightness, LV_ANIM_OFF);
  lv_slider_set_value(nightBrightnessSlider, savedNightBrightness, LV_ANIM_OFF);
  updateBrightnessLabel(dayBrightnessValueLabel, savedDayBrightness, 105, -72);
  updateBrightnessLabel(nightBrightnessValueLabel, savedNightBrightness, 105, 8);
  if (automaticDayNightEnabled) {
    lv_obj_add_state(automaticDayNightSwitch, LV_STATE_CHECKED);
  } else {
    lv_obj_clear_state(automaticDayNightSwitch, LV_STATE_CHECKED);
  }
  lv_dropdown_set_selected(secondModeDropdown, selectedSecondMode());
  lv_dropdown_set_selected(weatherIconModeDropdown,
                           selectedWeatherIconMode());
  if (automaticFirmwareUpdateEnabled)
    lv_obj_add_state(automaticUpdateSwitch, LV_STATE_CHECKED);
  else
    lv_obj_clear_state(automaticUpdateSwitch, LV_STATE_CHECKED);
  lv_dropdown_set_selected(webModeDropdown, selectedWebMode);
  settingsSelectedClockStyle = activeClockStyle;
  updateClockStyleCardSelection();
  showSettingsSubpage(0);
  settingsVisible = true;
  lv_obj_clear_flag(settingsPage, LV_OBJ_FLAG_HIDDEN);
  lv_obj_move_foreground(settingsPage);
  updateScreenDots();
}

// Obrazovka zpráv: hlavička s názvem kanálu a pod ní seznam titulků, každý
// se svým časem vydání.
//
// Kruhový displej ubírá šířku u okrajů, takže se šířka řádku počítá z tětivy
// kružnice v jeho nejužším místě. Blok je svisle na střed; hlavička se skryje,
// jakmile by do ní seznam zasahoval.
//
// Čas se kreslí do stejného štítku jako titulek, jen obarvený recolor značkou.
// Pevný sloupec by ubíral svých 52 px i na krajních řádcích, které jsou u
// okraje kružnice nejužší, a druhý ani třetí řádek by ho stejně nevyužily.
constexpr int RSS_RADIUS = 240;
constexpr int RSS_INSET = 14;
constexpr int RSS_ROW_GAP = 14;
constexpr int RSS_BLOCK_CENTER_Y = 0;
// Kam nejvýš smí sahat první zpráva, aby se nedotkla hlavičky.
constexpr int RSS_BLOCK_TOP_LIMIT_Y = STATUS_LINE_Y + 14;
constexpr int RSS_MIN_ROW_WIDTH = 140;
// Řádek "aktualizováno" dole, na místě legendy agendy (AGENDA_LEGEND_Y).
// Zprávy nad ním končí nejníž na RSS_FOOTER_TOP_Y; kvůli tomu se smí zúžit
// mezera mezi nimi až na RSS_MIN_ROW_GAP.
constexpr int RSS_FOOTER_Y = 186;
constexpr int RSS_FOOTER_TOP_Y = RSS_FOOTER_Y - 13;
constexpr int RSS_FOOTER_WIDTH = 210;
constexpr int RSS_MIN_ROW_GAP = 10;
// Detail zprávy. Titulek stojí výš, kde je kruh užší: 300 px se vejde do
// y = ±180. Shrnutí v šířce 350 px drží okraj ještě v y = ±150, kam dosáhne
// i nejdelší naměřené shrnutí (350 znaků, devět řádků).
constexpr int RSS_DETAIL_TITLE_WIDTH = 300;
constexpr int RSS_DETAIL_SUMMARY_WIDTH = 350;
constexpr int RSS_DETAIL_GAP = 10;
constexpr int RSS_DETAIL_TOP_LIMIT_Y = -200;
constexpr int RSS_DETAIL_BOTTOM_Y = 185;
// Detail drží obrazovku proti střídání. Kdo od hodin odejde, nemá je najít
// zaseknuté na jedné zprávě.
constexpr unsigned long RSS_DETAIL_TIMEOUT_MS = 3UL * 60UL * 1000UL;
// Mezera mezi časem a titulkem na prvním řádku.
constexpr char RSS_TIME_SEPARATOR[] = "  ";
// "#RRGGBB " před časem. Při přepnutí palety se přepisuje jen hex, proto se
// délka značky musí shodovat s tím, co skládá rssAppendTimeTag().
constexpr size_t RSS_COLOR_TAG_LENGTH = 8;

int rssLineHeight() {
  return lv_font_get_line_height(&clock_czech_16);
}

// Kolik řádků dostane titulek. Tři řádky se vejdou nejvýš k pěti zprávám; při
// šesti by krajní řádky spadly do úzkého konce kružnice a pojaly by méně textu
// než dnešní dva řádky.
int rssTitleLines(uint8_t count) { return count >= 6 ? 2 : 3; }

// Šířka použitelná v pásu mezi yTop a yBottom. Rozhoduje ten okraj, který je
// dál od středu, protože LVGL láme text na jednu pevnou šířku.
int rssRowWidth(int yTop, int yBottom) {
  const int top = yTop < 0 ? -yTop : yTop;
  const int bottom = yBottom < 0 ? -yBottom : yBottom;
  int extent = top > bottom ? top : bottom;
  if (extent >= RSS_RADIUS) extent = RSS_RADIUS - 1;
  const float half = sqrtf(static_cast<float>(RSS_RADIUS) * RSS_RADIUS -
                           static_cast<float>(extent) * extent);
  const int width = static_cast<int>(2.0f * half) - 2 * RSS_INSET;
  return width < RSS_MIN_ROW_WIDTH ? RSS_MIN_ROW_WIDTH : width;
}

lv_color_t rssTimeColor() {
  return redNightVisualEnabled() ? COLOR_ERROR : COLOR_OUTSIDE;
}

// Sestaví recolor značku "#RRGGBB ". LVGL si hex převede zpět do palety panelu,
// takže se barva shoduje s tím, co by nastavil setTextColor().
void rssBuildColorTag(char tag[RSS_COLOR_TAG_LENGTH + 1], lv_color_t color) {
  const uint32_t rgb = lv_color_to32(color);
  snprintf(tag, RSS_COLOR_TAG_LENGTH + 1, "#%02X%02X%02X ",
           static_cast<unsigned>((rgb >> 16) & 0xFF),
           static_cast<unsigned>((rgb >> 8) & 0xFF),
           static_cast<unsigned>(rgb & 0xFF));
}

// V recolor režimu je '#' řídicí znak; zdvojení je jeho doslovný zápis. Bez
// toho by mřížka v titulku spolkla kus věty.
void rssAppendEscaped(String &target, const char *text) {
  if (text == nullptr) return;
  for (const char *cursor = text; *cursor != '\0'; ++cursor) {
    target += *cursor;
    if (*cursor == '#') target += '#';
  }
}

// Hlavička zpráv: čas a venkovní teplota, tentýž řádek jako na předpovědi a
// agendě. Titulek kanálu tu stával, ale u jediného zdroje opakoval pořád totéž
// a obrazovka zprávy pod sebou nemá čím doplnit čas.
void updateRssUpdatedLabel() {
  if (rssUpdatedLabel == nullptr) return;
  char text[64];
  const bool shown =
      rssFooterShown && formatUpdatedMoment(rssUpdatedAt, text, sizeof(text));
  setObjectVisible(rssUpdatedLabel, shown);
  if (shown) lv_label_set_text(rssUpdatedLabel, text);
}

void updateRssHeaderLabel() {
  // Volá se každou minutu, takže i popisek dne dole se o půlnoci přepíše.
  updateRssUpdatedLabel();
  if (rssHeaderLabel == nullptr) return;
  char text[48];
  if (!composeStatusLineText(text, sizeof(text))) {
    setObjectVisible(rssHeaderLabel, false);
    return;
  }
  setTextColor(rssHeaderLabel, statusLineColor());
  lv_label_set_text(rssHeaderLabel, text);
  setObjectVisible(rssHeaderLabel, true);
}

void applyRssColors() {
  if (rssPage == nullptr) return;
  const bool redNight = redNightVisualEnabled();
  updateRssHeaderLabel();
  setTextColor(rssStatusLabel, redNight ? COLOR_ERROR : COLOR_OUTSIDE);
  setTextColor(rssUpdatedLabel, redNight ? COLOR_ERROR : COLOR_MUTED);
  if (rssDetailPanel != nullptr) {
    setTextColor(rssDetailTimeLabel, rssTimeColor());
    setTextColor(rssDetailTitleLabel, redNight ? COLOR_ERROR : COLOR_TEXT);
    setTextColor(rssDetailSummaryLabel, redNight ? COLOR_ERROR : COLOR_TEXT);
  }
  char tag[RSS_COLOR_TAG_LENGTH + 1];
  rssBuildColorTag(tag, rssTimeColor());
  for (size_t index = 0; index < DASHBOARD_RSS_ITEMS; ++index) {
    lv_obj_t *title = rssTitleLabels[index];
    if (title == nullptr) continue;
    setTextColor(title, redNight ? COLOR_ERROR : COLOR_TEXT);
    // Značka stojí na začátku a má pevnou délku, takže stačí přepsat hex.
    // Titulek bez času žádnou nemá a sahat se do něj nesmí.
    if (!rssItemHasTime[index]) continue;
    char *text = lv_label_get_text(title);
    if (text == nullptr || text[0] != '#') continue;
    memcpy(text + 1, tag + 1, RSS_COLOR_TAG_LENGTH - 2);
    lv_obj_invalidate(title);
  }
}

// Rozmístí řádky pro daný počet zpráv. Volá se jen při změně počtu, ne při
// každém obnovení kanálu.
void layoutRssItems(uint8_t count) {
  if (rssPage == nullptr) return;
  if (count > DASHBOARD_RSS_ITEMS) count = DASHBOARD_RSS_ITEMS;
  rssVisibleItemCount = count;
  const int lineHeight = rssLineHeight();
  int titleLines = rssTitleLines(count);
  int gap = RSS_ROW_GAP;
  // S řádkem "aktualizováno" dole musí blok skončit nad ním. Nejdřív se
  // zúží mezery; teprve když ani to nestačí, dostanou titulky dva řádky.
  if (rssFooterShown && count > 0) {
    const int room = RSS_FOOTER_TOP_Y - RSS_BLOCK_TOP_LIMIT_Y;
    const auto height = [&](int lines, int rowGap) {
      return count * lines * lineHeight + (count - 1) * rowGap;
    };
    while (gap > RSS_MIN_ROW_GAP && height(titleLines, gap) > room) --gap;
    if (height(titleLines, gap) > room && titleLines > 2) {
      titleLines = 2;
      gap = RSS_ROW_GAP;
    }
  }
  const int rowHeight = titleLines * lineHeight + gap;
  const int total = rowHeight * count;
  int top = RSS_BLOCK_CENTER_Y - total / 2;
  // Pět třířádkových zpráv na střed by dosáhlo až pod hlavičku. Blok se proto
  // o těch pár pixelů posune dolů; hlavička nese čas, takže ji schovat nejde.
  if (top < RSS_BLOCK_TOP_LIMIT_Y) top = RSS_BLOCK_TOP_LIMIT_Y;
  if (rssFooterShown && count > 0) {
    const int overflow = top + total - gap - RSS_FOOTER_TOP_Y;
    if (overflow > 0) top -= overflow;
  }

  for (size_t index = 0; index < DASHBOARD_RSS_ITEMS; ++index) {
    lv_obj_t *title = rssTitleLabels[index];
    if (title == nullptr) continue;
    if (index >= count) {
      setObjectVisible(title, false);
      continue;
    }
    const int rowTop = top + static_cast<int>(index) * rowHeight;
    const int width = rssRowWidth(rowTop, rowTop + titleLines * lineHeight);
    const int left = -width / 2;
    lv_obj_set_width(title, width);
    lv_obj_set_height(title, titleLines * lineHeight);
    lv_obj_align(title, LV_ALIGN_TOP_LEFT, RSS_RADIUS + left,
                 RSS_RADIUS + rowTop);
  }
}

void createRssPage(lv_obj_t *screen) {
  rssPage = lv_obj_create(screen);
  lv_obj_set_size(rssPage, 480, 480);
  lv_obj_center(rssPage);
  lv_obj_set_style_bg_color(rssPage, COLOR_BACKGROUND, 0);
  lv_obj_set_style_bg_opa(rssPage, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(rssPage, 0, 0);
  lv_obj_set_style_pad_all(rssPage, 0, 0);
  lv_obj_set_style_radius(rssPage, 0, 0);
  lv_obj_clear_flag(rssPage, LV_OBJ_FLAG_SCROLLABLE);

  rssHeaderLabel = makeLabel(rssPage, &clock_czech_20, COLOR_TEXT);
  lv_label_set_text(rssHeaderLabel, "");
  alignCenter(rssHeaderLabel, 0, STATUS_LINE_Y);

  rssStatusLabel = makeLabel(rssPage, &clock_czech_16, COLOR_OUTSIDE);
  lv_label_set_long_mode(rssStatusLabel, LV_LABEL_LONG_WRAP);
  lv_obj_set_width(rssStatusLabel, 340);
  lv_obj_set_style_text_align(rssStatusLabel, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_text(rssStatusLabel, "");
  alignCenter(rssStatusLabel, 0, 0);
  lv_obj_add_flag(rssStatusLabel, LV_OBJ_FLAG_HIDDEN);

  rssUpdatedLabel = makeLabel(rssPage, &clock_czech_14, COLOR_MUTED);
  lv_label_set_long_mode(rssUpdatedLabel, LV_LABEL_LONG_DOT);
  lv_obj_set_width(rssUpdatedLabel, RSS_FOOTER_WIDTH);
  lv_obj_set_style_text_align(rssUpdatedLabel, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_text(rssUpdatedLabel, "");
  alignCenter(rssUpdatedLabel, 0, RSS_FOOTER_Y);
  lv_obj_add_flag(rssUpdatedLabel, LV_OBJ_FLAG_HIDDEN);

  for (size_t index = 0; index < DASHBOARD_RSS_ITEMS; ++index) {
    lv_obj_t *title = makeLabel(rssPage, &clock_czech_16, COLOR_TEXT);
    lv_label_set_long_mode(title, LV_LABEL_LONG_DOT);
    lv_label_set_recolor(title, true);
    lv_obj_set_style_text_align(title, LV_TEXT_ALIGN_LEFT, 0);
    lv_label_set_text(title, "");
    rssTitleLabels[index] = title;
    rssItemHasTime[index] = false;

    lv_obj_add_flag(title, LV_OBJ_FLAG_HIDDEN);
  }
  layoutRssItems(0);

  // Detail přes celou stránku. Leží v rssPage, takže se schová i ukáže s ní
  // a vlastní pozadí zakryje seznam pod sebou.
  rssDetailPanel = lv_obj_create(rssPage);
  lv_obj_set_size(rssDetailPanel, 480, 480);
  lv_obj_center(rssDetailPanel);
  lv_obj_set_style_bg_color(rssDetailPanel, COLOR_BACKGROUND, 0);
  lv_obj_set_style_bg_opa(rssDetailPanel, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(rssDetailPanel, 0, 0);
  lv_obj_set_style_pad_all(rssDetailPanel, 0, 0);
  lv_obj_set_style_radius(rssDetailPanel, 0, 0);
  lv_obj_clear_flag(rssDetailPanel, LV_OBJ_FLAG_SCROLLABLE);

  rssDetailTimeLabel = makeLabel(rssDetailPanel, &clock_czech_16, COLOR_TEXT);
  lv_label_set_text(rssDetailTimeLabel, "");

  rssDetailTitleLabel = makeLabel(rssDetailPanel, &clock_czech_20, COLOR_TEXT);
  lv_label_set_long_mode(rssDetailTitleLabel, LV_LABEL_LONG_WRAP);
  lv_obj_set_width(rssDetailTitleLabel, RSS_DETAIL_TITLE_WIDTH);
  lv_obj_set_style_text_align(rssDetailTitleLabel, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_text(rssDetailTitleLabel, "");

  rssDetailSummaryLabel =
      makeLabel(rssDetailPanel, &clock_czech_16, COLOR_TEXT);
  lv_label_set_long_mode(rssDetailSummaryLabel, LV_LABEL_LONG_WRAP);
  lv_obj_set_width(rssDetailSummaryLabel, RSS_DETAIL_SUMMARY_WIDTH);
  lv_obj_set_style_text_align(rssDetailSummaryLabel, LV_TEXT_ALIGN_LEFT, 0);
  lv_obj_set_style_text_line_space(rssDetailSummaryLabel, 2, 0);
  lv_label_set_text(rssDetailSummaryLabel, "");
  lv_obj_add_flag(rssDetailPanel, LV_OBJ_FLAG_HIDDEN);

  makeChildrenTapThrough(rssPage);
  lv_obj_add_flag(rssPage, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_flag(rssPage, LV_OBJ_FLAG_HIDDEN);
}

RssDetailText *ensureRssDetailTexts() {
  if (rssDetailTexts == nullptr) {
    rssDetailTexts = static_cast<RssDetailText *>(heap_caps_calloc(
        DASHBOARD_RSS_ITEMS, sizeof(RssDetailText),
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  }
  return rssDetailTexts;
}

// Čas, titulek a shrnutí pod sebou, jako blok svisle na střed. Výšky jsou
// známé až po zalomení, proto se nejdřív nastaví texty a pak se měří.
void layoutRssDetail() {
  lv_obj_update_layout(rssDetailPanel);
  const bool hasTime = lv_label_get_text(rssDetailTimeLabel)[0] != '\0';
  const int timeHeight =
      hasTime ? lv_obj_get_height(rssDetailTimeLabel) + RSS_DETAIL_GAP : 0;
  const int titleHeight = lv_obj_get_height(rssDetailTitleLabel);
  const int summaryHeight = lv_obj_get_height(rssDetailSummaryLabel);
  const int total =
      timeHeight + titleHeight + RSS_DETAIL_GAP + summaryHeight;
  int top = -total / 2;
  if (top < RSS_DETAIL_TOP_LIMIT_Y) top = RSS_DETAIL_TOP_LIMIT_Y;
  setObjectVisible(rssDetailTimeLabel, hasTime);
  if (hasTime)
    lv_obj_align(rssDetailTimeLabel, LV_ALIGN_TOP_MID, 0, RSS_RADIUS + top);
  top += timeHeight;
  lv_obj_align(rssDetailTitleLabel, LV_ALIGN_TOP_MID, 0, RSS_RADIUS + top);
  top += titleHeight + RSS_DETAIL_GAP;
  lv_obj_align(rssDetailSummaryLabel, LV_ALIGN_TOP_MID, 0, RSS_RADIUS + top);
}

void openRssDetail(size_t index) {
  if (rssDetailPanel == nullptr || rssDetailTexts == nullptr ||
      index >= rssVisibleItemCount)
    return;
  const RssDetailText &text = rssDetailTexts[index];
  if (text.title[0] == '\0') return;
  lv_label_set_text(rssDetailTimeLabel, text.time);
  lv_label_set_text(rssDetailTitleLabel, text.title);
  lv_label_set_text(rssDetailSummaryLabel,
                    text.summary[0] != '\0'
                        ? text.summary
                        : (englishLanguage()
                               ? "The feed sends no text for this story."
                               : "Kanál k téhle zprávě text neposílá."));
  // Text může být pro kruh pořád moc dlouhý. Spodek se pak zkrátí na celé
  // řádky, které se vejdou nad RSS_DETAIL_BOTTOM_Y, a skončí třemi tečkami.
  lv_label_set_long_mode(rssDetailSummaryLabel, LV_LABEL_LONG_WRAP);
  lv_obj_set_height(rssDetailSummaryLabel, LV_SIZE_CONTENT);
  layoutRssDetail();
  lv_area_t area;
  lv_obj_get_coords(rssDetailSummaryLabel, &area);
  const int bottomLimit = RSS_RADIUS + RSS_DETAIL_BOTTOM_Y;
  if (area.y2 > bottomLimit) {
    const int lineHeight = lv_font_get_line_height(&clock_czech_16) + 2;
    const int lines = (bottomLimit - area.y1) / lineHeight;
    lv_label_set_long_mode(rssDetailSummaryLabel, LV_LABEL_LONG_DOT);
    lv_obj_set_height(rssDetailSummaryLabel,
                      (lines > 1 ? lines : 1) * lineHeight);
    layoutRssDetail();
  }
  applyRssColors();
  lv_obj_clear_flag(rssDetailPanel, LV_OBJ_FLAG_HIDDEN);
  lv_obj_move_foreground(rssDetailPanel);
  rssDetailOpen = true;
  rssDetailOpenedAt = millis();
}

void closeRssDetail() {
  rssDetailOpen = false;
  if (rssDetailPanel != nullptr)
    lv_obj_add_flag(rssDetailPanel, LV_OBJ_FLAG_HIDDEN);
}

// Řádek seznamu pod prstem. Mezera mezi řádky se dělí napůl, aby klepnutí
// vedle textu nepropadlo; vodorovně platí celá šířka displeje.
int rssItemAt(int16_t y) {
  for (size_t index = 0; index < rssVisibleItemCount; ++index) {
    lv_obj_t *title = rssTitleLabels[index];
    if (title == nullptr || lv_obj_has_flag(title, LV_OBJ_FLAG_HIDDEN))
      continue;
    lv_area_t area;
    lv_obj_get_coords(title, &area);
    const int slack = RSS_ROW_GAP / 2 + 1;
    if (y >= area.y1 - slack && y <= area.y2 + slack)
      return static_cast<int>(index);
  }
  return -1;
}

// Obrazovka s agendou z kalendáře. Sloupce jako u předpovědi: čas vlevo pod
// sebou, název události v druhém sloupci. Zarovnávat každý řádek do kruhu zvlášť
// vypadalo jako schodiště - text má stát v mřížce, kruh jen omezuje, jak široká
// ta mřížka smí být.
//
// Nahoře stojí hodiny a venkovní teplota jako na předpovědi a radaru, dole
// legenda: jméno každého kalendáře ve své barvě. Barva času tak nepotřebuje
// vysvětlení jinde než na téže obrazovce.
constexpr int AGENDA_RADIUS = 240;
// Mřížka není na kruhu vystředěná, ale posunutá doprava: čas je krátký a levý
// sloupec by jinak nechával širokou mezeru, zatímco názvy vpravo naráží na
// okraj. Meze drží nejnižší a nejvyšší řádek - v y = ±166 má kruh poloviční
// tětivu 167 px, takže se −150 i 166 vejdou i do nejkrajnějšího řádku. Počítá
// se s tím, že úplně nahoře nemusí stát hlavička dne, ale rovnou celý název.
constexpr int AGENDA_LEFT = -150;
constexpr int AGENDA_RIGHT = 166;
constexpr int AGENDA_TIME_WIDTH = 66;
constexpr int AGENDA_COLUMN_GAP = 8;
// Mezery jsou úsporné schválně: každé ušetřené dva pixely na řádek jsou při
// deseti událostech dvacet pixelů, a to je celý další řádek.
constexpr int AGENDA_ROW_GAP = 2;
// Mezera nad hlavičkou dne. Odděluje dny výrazněji než mezera mezi řádky, aby
// se seznam četl po dnech, ne jako jeden sloupec.
constexpr int AGENDA_DAY_GAP = 7;
// Hlavička a legenda jsou u samého okraje: obě jsou krátké a vejdou se i tam,
// kde by se celý řádek agendy už nevešel. Uvolněné místo uprostřed je přesně
// to, co pojme další události.
constexpr int AGENDA_LEGEND_Y = 186;
// Svislý pás mezi hlavičkou a legendou. Plní se, dokud je místo; co se do něj
// nevejde, se neukáže - řádek přes legendu je horší než o událost méně. Pravidla
// pro useknutý poslední den jsou v AgendaLayout.h.
constexpr int AGENDA_BLOCK_TOP = -172;
constexpr int AGENDA_BLOCK_HEIGHT = 345;
// Celodenní událost nemá čas; pomlčka drží sloupec, aby názvy začínaly pod
// sebou i pod ní.
constexpr char AGENDA_ALL_DAY_MARK[] = "-";
// Poslední řádek dne, který pokračuje za okrajem. Písmo nemá znak …, takže tři
// obyčejné tečky.
constexpr char AGENDA_MORE_MARK[] = "...";
// Šířka, do které se legenda musí vejít. Label je široký 300 px, ale kruh má
// na spodním okraji písma (y = 195) tětivu jen 280 px a text nemá sahat až na
// hranu displeje.
constexpr int AGENDA_LEGEND_MAX_WIDTH = 260;
// Řádek pod legendou leží níž, kde je kruh užší: na spodním okraji písma
// (y = 212) má tětivu 224 px.
constexpr int AGENDA_UPDATED_WIDTH = 210;
// Kolik znaků jména zůstane v legendě, když se celá jména nevejdou.
constexpr size_t AGENDA_LEGEND_SHORT_NAME_CHARACTERS = 4;
constexpr size_t AGENDA_COLOR_TAG_LENGTH = 8;

int agendaLineHeight() { return lv_font_get_line_height(&clock_czech_16); }
int agendaDayHeight() { return lv_font_get_line_height(&clock_czech_14); }

// Barva kalendáře. Index posílá server podle pořadí v AGENDA_CALENDARS, takže
// se jednotlivé kalendáře od sebe poznají bez popisku u každé události. V noční
// červené paletě se barvy slévají do jedné, protože jiná než červená by rozbila
// noční vidění - legenda tam proto nese jen jména.
//
// Barvy jsou vybrané na odstín, ne podle ciferníku: oranžová a zelená ciferníku
// mají na panelu podobný jas i nádech do žluta a vedle sebe v agendě splývaly.
// Azurová, oranžová a purpurová leží na barevném kruhu daleko od sebe; zelená
// zbývá až pro čtvrtý kalendář. Čistá červená chybí schválně - patří chybám
// a noční paletě.
const lv_color_t AGENDA_COLOR_MAGENTA = LV_COLOR_MAKE(240, 98, 230);

lv_color_t agendaCalendarColor(uint8_t calendar) {
  if (redNightVisualEnabled()) return COLOR_ERROR;
  switch (calendar) {
    case 0: return COLOR_OUTSIDE;
    case 1: return COLOR_ROOM;
    case 2: return AGENDA_COLOR_MAGENTA;
    default: return COLOR_AIR;
  }
}

void agendaBuildColorTag(char tag[AGENDA_COLOR_TAG_LENGTH + 1],
                         lv_color_t color) {
  const uint32_t rgb = lv_color_to32(color);
  snprintf(tag, AGENDA_COLOR_TAG_LENGTH + 1, "#%02X%02X%02X ",
           static_cast<unsigned>((rgb >> 16) & 0xFF),
           static_cast<unsigned>((rgb >> 8) & 0xFF),
           static_cast<unsigned>(rgb & 0xFF));
}

void agendaAppendEscaped(String &target, const char *text) {
  if (text == nullptr) return;
  for (const char *cursor = text; *cursor != '\0'; ++cursor) {
    target += *cursor;
    if (*cursor == '#') target += '#';
  }
}

// Rozmístí řádky do mřížky. Volá se až po naplnění všech řádků, protože dřív
// není známo, kde jsou hranice dnů, a řádek s hlavičkou je o její výšku vyšší.
void layoutAgendaItems() {
  if (agendaPage == nullptr) return;
  const AgendaViewModel &model = viewModels().agenda;
  bool startsDay[CLOCK_AGENDA_MAX_ITEMS];
  for (size_t index = 0; index < CLOCK_AGENDA_MAX_ITEMS; ++index)
    startsDay[index] = model.rows[index].startsDay;
  const int lineHeight = agendaLineHeight();
  const int dayHeight = agendaDayHeight();
  const AgendaLayoutResult fitted = agendaLayout(
      startsDay, model.count,
      AgendaLayoutMetrics{lineHeight, dayHeight, AGENDA_ROW_GAP, AGENDA_DAY_GAP,
                          AGENDA_BLOCK_HEIGHT});
  const uint8_t visible = fitted.visible;
  agendaEllipsisRow = fitted.ellipsis ? visible - 1 : -1;
  // Seznam začíná pod hlavičkou, ne uprostřed kruhu. Vystředěný blok nechával
  // nahoře i dole mezeru a při krátké agendě vypadal, že se na obrazovku víc
  // nevejde - přitom místo bylo. Takhle roste dolů do prázdna, jako hodiny na
  // předpovědi.
  int cursorY = AGENDA_BLOCK_TOP;
  const int titleLeft = AGENDA_LEFT + AGENDA_TIME_WIDTH + AGENDA_COLUMN_GAP;

  for (size_t index = 0; index < CLOCK_AGENDA_MAX_ITEMS; ++index) {
    lv_obj_t *day = agendaDayLabels[index];
    lv_obj_t *time = agendaTimeLabels[index];
    lv_obj_t *title = agendaTitleLabels[index];
    if (day == nullptr || time == nullptr || title == nullptr) continue;
    if (index >= visible) {
      setObjectVisible(day, false);
      setObjectVisible(time, false);
      setObjectVisible(title, false);
      continue;
    }
    if (startsDay[index]) {
      cursorY += AGENDA_DAY_GAP;
      lv_obj_align(day, LV_ALIGN_TOP_LEFT, AGENDA_RADIUS + AGENDA_LEFT,
                   AGENDA_RADIUS + cursorY);
      setObjectVisible(day, true);
      cursorY += dayHeight;
    } else {
      setObjectVisible(day, false);
    }
    lv_obj_align(time, LV_ALIGN_TOP_LEFT, AGENDA_RADIUS + AGENDA_LEFT,
                 AGENDA_RADIUS + cursorY);
    lv_obj_align(title, LV_ALIGN_TOP_LEFT, AGENDA_RADIUS + titleLeft,
                 AGENDA_RADIUS + cursorY);
    const bool moreMark = static_cast<int>(index) == agendaEllipsisRow;
    if (moreMark) {
      // Popisek se přepíše natrvalo; další stažení ho nastaví znovu z modelu,
      // protože rozvržení běží až po naplnění všech řádků.
      lv_label_set_text(title, AGENDA_MORE_MARK);
      setTextColor(title, redNightVisualEnabled() ? COLOR_ERROR : COLOR_MUTED);
    }
    setObjectVisible(time, !moreMark);
    setObjectVisible(title, true);
    cursorY += lineHeight + AGENDA_ROW_GAP;
  }
}

// Legenda: jméno každého kalendáře ve své barvě, na jednom řádku. Bez ní barva
// času nic neříká - a odznak s tečkou nejde, písmo žádnou nemá.
//
// Kalendář, který v odpovědi není (schovaný nebo zamčený), má prázdné jméno a
// v legendě se vynechá; ostatní si podrží barvu podle svého indexu. Když se
// celá jména na kruh nevejdou, zkrátí se všechna na čtyři znaky a "..".
String composeAgendaLegend(bool abbreviate) {
  String text;
  text.reserve(AGENDA_MAX_CALENDARS *
               (AGENDA_CALENDAR_NAME_LENGTH + AGENDA_COLOR_TAG_LENGTH + 4));
  bool first = true;
  for (size_t index = 0; index < agendaCalendarCount; ++index) {
    const char *name = agendaCalendarNames[index];
    if (name[0] == '\0') continue;
    if (!first) text += "   ";
    first = false;
    char tag[AGENDA_COLOR_TAG_LENGTH + 1];
    agendaBuildColorTag(tag, agendaCalendarColor(static_cast<uint8_t>(index)));
    text += tag;
    char shortName[AGENDA_CALENDAR_NAME_LENGTH];
    if (abbreviate) {
      agendaAbbreviateName(name, AGENDA_LEGEND_SHORT_NAME_CHARACTERS, shortName,
                           sizeof(shortName));
      name = shortName;
    }
    agendaAppendEscaped(text, name);
    text += '#';
  }
  return text;
}

void updateAgendaUpdatedLabel(bool belowLegend) {
  if (agendaUpdatedLabel == nullptr) return;
  const bool shown = agendaUpdated[0] != '\0';
  setObjectVisible(agendaUpdatedLabel, shown);
  if (!shown) return;
  char text[AGENDA_UPDATED_LENGTH + 24];
  formatUpdatedText(agendaUpdated, text, sizeof(text));
  lv_label_set_text(agendaUpdatedLabel, text);
  // Pod legendou o řádek níž; bez legendy na jejím místě.
  alignCenter(agendaUpdatedLabel, 0,
              AGENDA_LEGEND_Y +
                  (belowLegend ? lv_font_get_line_height(&clock_czech_14) : 0));
}

void updateAgendaLegendLabel() {
  if (agendaLegendLabel == nullptr) return;
  String text = composeAgendaLegend(false);
  if (text.isEmpty()) {
    setObjectVisible(agendaLegendLabel, false);
    updateAgendaUpdatedLabel(false);
    return;
  }
  // Recolor značky se do šířky nepočítají, stejně jako při kreslení.
  const lv_coord_t width = lv_txt_get_width(
      text.c_str(), text.length(), &clock_czech_14, 0, LV_TEXT_FLAG_RECOLOR);
  if (width > AGENDA_LEGEND_MAX_WIDTH) text = composeAgendaLegend(true);
  lv_label_set_text(agendaLegendLabel, text.c_str());
  setObjectVisible(agendaLegendLabel, true);
  updateAgendaUpdatedLabel(true);
}

// Hodiny a venkovní teplota, stejná řádka jako na předpovědi a radaru. Skládá
// se tady, aby ji přepnutí jazyka i noční palety chytly spolu se zbytkem
// obrazovky.
void updateAgendaHeaderLabel() {
  if (agendaHeaderLabel == nullptr) return;
  char text[48];
  const bool haveText = composeStatusLineText(text, sizeof(text));
  setObjectVisible(agendaHeaderLabel, haveText);
  if (!haveText) return;
  setTextColor(agendaHeaderLabel, statusLineColor());
  lv_label_set_text(agendaHeaderLabel, text);
}

// Stránka agendy leží v PSRAM. Bez toho by třicet štítků ukouslo přes deset
// kilobajtů interní RAM, kterou potřebuje TLS - a rozbilo by to i kanál se
// zprávami, který o agendě nic neví.
class AgendaPsramAllocations {
 public:
  AgendaPsramAllocations() { clockLvglPreferPsram(true); }
  ~AgendaPsramAllocations() { clockLvglPreferPsram(false); }

  AgendaPsramAllocations(const AgendaPsramAllocations &) = delete;
  AgendaPsramAllocations &operator=(const AgendaPsramAllocations &) = delete;
};

void createAgendaPage(lv_obj_t *screen) {
  AgendaPsramAllocations psram;
  agendaPage = lv_obj_create(screen);
  lv_obj_set_size(agendaPage, 480, 480);
  lv_obj_center(agendaPage);
  lv_obj_set_style_bg_color(agendaPage, COLOR_BACKGROUND, 0);
  lv_obj_set_style_bg_opa(agendaPage, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(agendaPage, 0, 0);
  lv_obj_set_style_pad_all(agendaPage, 0, 0);
  lv_obj_set_style_radius(agendaPage, 0, 0);
  lv_obj_clear_flag(agendaPage, LV_OBJ_FLAG_SCROLLABLE);

  agendaHeaderLabel = makeLabel(agendaPage, &clock_czech_20, COLOR_TEXT);
  lv_label_set_text(agendaHeaderLabel, "");
  alignCenter(agendaHeaderLabel, 0, STATUS_LINE_Y);

  agendaStatusLabel = makeLabel(agendaPage, &clock_czech_16, COLOR_MUTED);
  lv_label_set_long_mode(agendaStatusLabel, LV_LABEL_LONG_WRAP);
  lv_obj_set_width(agendaStatusLabel, 340);
  lv_obj_set_style_text_align(agendaStatusLabel, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_text(agendaStatusLabel, "");
  alignCenter(agendaStatusLabel, 0, 0);
  lv_obj_add_flag(agendaStatusLabel, LV_OBJ_FLAG_HIDDEN);

  const int titleWidth = AGENDA_RIGHT - AGENDA_LEFT - AGENDA_TIME_WIDTH -
                         AGENDA_COLUMN_GAP;
  for (size_t index = 0; index < CLOCK_AGENDA_MAX_ITEMS; ++index) {
    lv_obj_t *day = makeLabel(agendaPage, &clock_czech_14, COLOR_MUTED);
    lv_label_set_long_mode(day, LV_LABEL_LONG_DOT);
    lv_obj_set_width(day, AGENDA_RIGHT - AGENDA_LEFT);
    lv_obj_set_style_text_align(day, LV_TEXT_ALIGN_LEFT, 0);
    lv_label_set_text(day, "");
    lv_obj_add_flag(day, LV_OBJ_FLAG_HIDDEN);
    agendaDayLabels[index] = day;

    lv_obj_t *time = makeLabel(agendaPage, &clock_czech_16, COLOR_OUTSIDE);
    lv_obj_set_width(time, AGENDA_TIME_WIDTH);
    lv_obj_set_style_text_align(time, LV_TEXT_ALIGN_LEFT, 0);
    lv_label_set_text(time, "");
    lv_obj_add_flag(time, LV_OBJ_FLAG_HIDDEN);
    agendaTimeLabels[index] = time;

    lv_obj_t *title = makeLabel(agendaPage, &clock_czech_16, COLOR_TEXT);
    lv_label_set_long_mode(title, LV_LABEL_LONG_DOT);
    lv_obj_set_width(title, titleWidth);
    lv_obj_set_style_text_align(title, LV_TEXT_ALIGN_LEFT, 0);
    lv_label_set_text(title, "");
    lv_obj_add_flag(title, LV_OBJ_FLAG_HIDDEN);
    agendaTitleLabels[index] = title;
  }

  agendaLegendLabel = makeLabel(agendaPage, &clock_czech_14, COLOR_MUTED);
  lv_label_set_recolor(agendaLegendLabel, true);
  lv_label_set_long_mode(agendaLegendLabel, LV_LABEL_LONG_DOT);
  lv_obj_set_width(agendaLegendLabel, 300);
  lv_obj_set_style_text_align(agendaLegendLabel, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_text(agendaLegendLabel, "");
  alignCenter(agendaLegendLabel, 0, AGENDA_LEGEND_Y);
  lv_obj_add_flag(agendaLegendLabel, LV_OBJ_FLAG_HIDDEN);

  agendaUpdatedLabel = makeLabel(agendaPage, &clock_czech_14, COLOR_MUTED);
  lv_label_set_long_mode(agendaUpdatedLabel, LV_LABEL_LONG_DOT);
  lv_obj_set_width(agendaUpdatedLabel, AGENDA_UPDATED_WIDTH);
  lv_obj_set_style_text_align(agendaUpdatedLabel, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_text(agendaUpdatedLabel, "");
  alignCenter(agendaUpdatedLabel, 0, AGENDA_LEGEND_Y);
  lv_obj_add_flag(agendaUpdatedLabel, LV_OBJ_FLAG_HIDDEN);

  makeChildrenTapThrough(agendaPage);
  lv_obj_add_flag(agendaPage, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_flag(agendaPage, LV_OBJ_FLAG_HIDDEN);
}

void applyAgendaColors() {
  if (agendaPage == nullptr) return;
  const bool redNight = redNightVisualEnabled();
  setTextColor(agendaStatusLabel, redNight ? COLOR_ERROR : COLOR_MUTED);
  setTextColor(agendaUpdatedLabel, redNight ? COLOR_ERROR : COLOR_MUTED);
  for (size_t index = 0; index < CLOCK_AGENDA_MAX_ITEMS; ++index) {
    if (agendaDayLabels[index] != nullptr) {
      setTextColor(agendaDayLabels[index], redNight ? COLOR_ERROR : COLOR_MUTED);
    }
    if (agendaTitleLabels[index] != nullptr) {
      const bool moreMark = static_cast<int>(index) == agendaEllipsisRow;
      setTextColor(agendaTitleLabels[index],
                   redNight ? COLOR_ERROR
                            : (moreMark ? COLOR_MUTED : COLOR_TEXT));
    }
    // Čas nese barvu kalendáře, takže se přebarvuje podle uloženého indexu, ne
    // paušálně - jinak by se po návratu z noci všechny slily do jedné.
    if (agendaTimeLabels[index] != nullptr) {
      setTextColor(agendaTimeLabels[index],
                   agendaCalendarColor(viewModels().agenda.rows[index].calendar));
    }
  }
  updateAgendaHeaderLabel();
  updateAgendaLegendLabel();
}

// Obrazovka Škola: rozvrh nahoře, domácí úkoly pod ním. Rozvrh má jen pořadí
// hodiny a předmět - časy a učebny si dítě pamatuje a na kruhu by vzaly místo
// názvům předmětů. Díky tomu se vejdou dva dny vedle sebe: den z pravidla
// serveru (dnešek, po vyučování příští školní den) a školní den po něm. Jediný
// čas, na kterém záleží, je konec vyučování: stojí hned za popiskem dne,
// "DNES do 12:20", aby se četl jako jedna věta.
// Jediný den (třeba před prázdninami) dostane celou šířku a delší hlavičku.
//
// Jeden den stojí ve stejných mezích jako agenda (-150 až 166). Dva sloupce
// sahají až na ±172: první řádek hodin leží na y = -153, kde má kruh
// poloviční tětivu 185 px, a dál dolů se jen rozšiřuje. Užší je jen řádek
// hlaviček (y = -172, tětiva 167 px), proto popisek dne začíná až nad
// předměty a nesmí sahat za SCHOOL_TWO_DAY_HEADING_RIGHT. Každý předmět
// tak má 144 px: nejdelší běžné předměty první stupně jsou "Výtvarná výchova"
// (143 px), "Hudební výchova" (142) a "Pracovní činnosti" (140) a vejdou se
// celé, delší nahradí zkratka.
//
// Barvy nesou stav, ne dekoraci: změněná hodina (suplování, akce) má předmět
// oranžově, odpadlá je celá tlumená s "odpadá" za předmětem a právě
// probíhající nebo nejbližší hodina dnešního rozvrhu je zelená.
// V noční červené paletě se barvy slijí do jedné; stav pak nese jen poznámka.
constexpr int SCHOOL_RADIUS = 240;
constexpr int SCHOOL_LEFT = -150;
constexpr int SCHOOL_RIGHT = 166;
constexpr int SCHOOL_TWO_DAY_LEFT = -172;
constexpr int SCHOOL_TWO_DAY_WIDTH = 169;
constexpr int SCHOOL_TWO_DAY_GAP = 6;
// Pravý okraj řádku hlaviček ve dvou sloupcích, aby dlouhý popisek s koncem
// vyučování nesahal za kruh.
constexpr int SCHOOL_TWO_DAY_HEADING_RIGHT = 162;
// "10." má 20,25 px; číslo je zarovnané doprava, takže mezera mezi sloupci
// dny je vidět větší než SCHOOL_TWO_DAY_GAP.
constexpr int SCHOOL_HOUR_WIDTH = 21;
constexpr int SCHOOL_COLUMN_GAP = 4;
// Mezera mezi popiskem dne a koncem vyučování.
constexpr int SCHOOL_END_GAP = 6;
constexpr int SCHOOL_DUE_WIDTH = 74;
// Druhá stránka začíná na stejné svislici jako sloupce rozvrhu; u horního
// a dolního okraje kruhu ustoupí schoolRowLeft() jen o pár pixelů vpravo.
constexpr int SCHOOL_NEWS_LEFT = SCHOOL_TWO_DAY_LEFT;
constexpr int SCHOOL_ROW_GAP = 2;
constexpr int SCHOOL_SECTION_GAP = 8;
constexpr int SCHOOL_BLOCK_TOP = -172;
constexpr int SCHOOL_BLOCK_HEIGHT = 345;
constexpr char SCHOOL_MORE_MARK[] = "...";

lv_obj_t *schoolPage = nullptr;
lv_obj_t *schoolHeaderLabel = nullptr;
lv_obj_t *schoolStatusLabel = nullptr;
lv_obj_t *schoolDayLabels[SCHOOL_ROUND_DAYS] = {};
lv_obj_t *schoolEndLabels[SCHOOL_ROUND_DAYS] = {};
lv_obj_t *schoolHomeworkHeading = nullptr;
lv_obj_t *schoolHourLabels[SCHOOL_ROUND_DAYS][SCHOOL_MAX_LESSONS] = {};
lv_obj_t *schoolSubjectLabels[SCHOOL_ROUND_DAYS][SCHOOL_MAX_LESSONS] = {};
lv_obj_t *schoolDueLabels[SCHOOL_MAX_HOMEWORK] = {};
lv_obj_t *schoolTaskLabels[SCHOOL_MAX_HOMEWORK] = {};
// Obědy pod rozvrhem: den vlevo (jen u prvního jídla dne), vedle "ZŠ: jídlo".
lv_obj_t *schoolMealsHeading = nullptr;
lv_obj_t *schoolMealWhenLabels[SCHOOL_MAX_MEALS] = {};
lv_obj_t *schoolMealTextLabels[SCHOOL_MAX_MEALS] = {};
// Další stránky se přepínají tažením prstu stejně jako druhá sada hodnot:
// druhá nese ohlášené testy a nové známky, třetí nepřečtené zprávy
// a nástěnku školky. Obrazovka se vždycky otevírá na rozvrhu.
lv_obj_t *schoolMessagesHeading = nullptr;
lv_obj_t *schoolMessageWhenLabels[SCHOOL_MAX_MESSAGES] = {};
lv_obj_t *schoolMessageTextLabels[SCHOOL_MAX_MESSAGES] = {};
// Zpráva, ze které server zapsal akci do kalendáře (zelený den), nebo kterou
// má zkontrolovat člověk na /hodiny/skola/ (modrý den).
SchoolCalendarMark schoolMessageCalendar[SCHOOL_MAX_MESSAGES] = {};
// Totéž u oznámení z nástěnky školky.
SchoolCalendarMark schoolNoticeCalendar[SCHOOL_MAX_NOTICES] = {};
lv_obj_t *schoolMarksHeading = nullptr;
lv_obj_t *schoolMarkWhenLabels[SCHOOL_MAX_MARKS] = {};
lv_obj_t *schoolMarkTextLabels[SCHOOL_MAX_MARKS] = {};
lv_obj_t *schoolTestsHeading = nullptr;
lv_obj_t *schoolTestWhenLabels[SCHOOL_MAX_TESTS] = {};
lv_obj_t *schoolTestTextLabels[SCHOOL_MAX_TESTS] = {};
// Test zapsaný v kalendáři má zelený den jako zpráva; napsaný a ještě
// neopravený tlumený.
SchoolCalendarMark schoolTestCalendar[SCHOOL_MAX_TESTS] = {};
bool schoolTestDone[SCHOOL_MAX_TESTS] = {};
lv_obj_t *schoolNoticesHeading = nullptr;
// Pod seznamy obou stránek, na místě legendy agendy: jak stará je kopie na
// serveru - na první stránce rozvrhu a obědů, na dalších zpráv, známek
// a nástěnky. Hodiny se serveru ptají po dvaceti minutách, server škol zdrojů
// mnohem řidčeji - rozhoduje to druhé.
lv_obj_t *schoolUpdatedLabel = nullptr;
char schoolNewsUpdated[SCHOOL_UPDATED_LENGTH] = "";
// Na první stránce týž label říká, jak starý je rozvrh a obědy.
char schoolTimetableUpdated[SCHOOL_UPDATED_LENGTH] = "";
constexpr int SCHOOL_UPDATED_Y = AGENDA_LEGEND_Y;
constexpr int SCHOOL_UPDATED_WIDTH = AGENDA_LEGEND_MAX_WIDTH;
lv_obj_t *schoolNoticeWhenLabels[SCHOOL_MAX_NOTICES] = {};
lv_obj_t *schoolNoticeTextLabels[SCHOOL_MAX_NOTICES] = {};
// Děti (omluvenky, spaní ve školce, příchod a odchod ze školy): vlastní
// stránka hned za rozvrhem, ať se nemíchají s nástěnkou školky.
lv_obj_t *schoolFamilyHeading = nullptr;
lv_obj_t *schoolFamilyWhenLabels[SCHOOL_MAX_FAMILY] = {};
lv_obj_t *schoolFamilyTextLabels[SCHOOL_MAX_FAMILY] = {};
// Řádky dětí se smějí zalomit na dva (stránka je jejich): na kolik se který
// láme, se měří při vložení textu jako u obědů.
uint8_t schoolFamilyLines[SCHOOL_MAX_FAMILY] = {};
bool schoolFeatureAvailable = false;
RssVisibilityCallback schoolVisibilityCallback = nullptr;
uint8_t schoolPageIndex = 0;
// Stav poslední předané odpovědi. Texty z ní leží v labelech; tady zůstává
// jen to, co potřebují barvy, zvýraznění a přepnutí jazyka.
bool schoolReady = false;
uint8_t schoolDayCount = 0;
bool schoolDayToday[SCHOOL_ROUND_DAYS] = {};
uint8_t schoolLessonCounts[SCHOOL_ROUND_DAYS] = {};
// "HH:MM" konce vyučování; prázdné, když všechno odpadá.
char schoolEndTimes[SCHOOL_ROUND_DAYS][SCHOOL_TIME_LENGTH] = {};
// Popisek dne, jak ho skládá clockDashboardSetSchool. Šířka se měří z téhle
// kopie: v režimu LV_LABEL_LONG_DOT může label vracet text už s tečkami.
char schoolHeadings[SCHOOL_ROUND_DAYS][2 * SCHOOL_DAY_LENGTH + 4] = {};
bool schoolHasHomework = false;
uint8_t schoolHomeworkCount = 0;
uint8_t schoolHomeworkTotal = 0;
uint8_t schoolMealCount = 0;
// Které jídlo je dnešní. Po hodině z nastavení (school.mealNextDayHour)
// dnešní obědy ustoupí zítřejším; kolik jich právě ustoupilo, drží
// schoolMealsHidden a přepočítá ho každé rozvržení.
bool schoolMealToday[SCHOOL_MAX_MEALS] = {};
uint8_t schoolMealsHidden = 0;
// Které jídlo otevírá nový den, a nese tedy nad sebou řádek s dnem.
bool schoolMealNewDay[SCHOOL_MAX_MEALS] = {};
// Kolik řádků které jídlo zabere: den nad ním plus jeden či dva řádky názvu.
uint8_t schoolMealRows[SCHOOL_MAX_MEALS] = {};
// Na kolik řádků se název láme; 2 jen tam, kde se do jednoho nevejde.
uint8_t schoolMealTextLines[SCHOOL_MAX_MEALS] = {};
bool schoolHasMessages = false;
uint8_t schoolMessageCount = 0;
uint8_t schoolMessageTotal = 0;
bool schoolHasMarks = false;
uint8_t schoolMarkCount = 0;
uint8_t schoolMarkTotal = 0;
bool schoolHasNotices = false;
uint8_t schoolNoticeCount = 0;
uint8_t schoolNoticeTotal = 0;
bool schoolHasFamily = false;
uint8_t schoolFamilyCount = 0;
uint8_t schoolFamilyTotal = 0;
bool schoolHasTests = false;
uint8_t schoolTestCount = 0;
uint8_t schoolTestTotal = 0;
SchoolLessonTime schoolLessonTimes[SCHOOL_ROUND_DAYS][SCHOOL_MAX_LESSONS];
SchoolLessonState schoolLessonStates[SCHOOL_ROUND_DAYS][SCHOOL_MAX_LESSONS] = {};
SchoolLayoutResult schoolVisible;
int schoolHighlightedLesson[SCHOOL_ROUND_DAYS] = {-1, -1};
char schoolMessage[SCHOOL_MESSAGE_LENGTH] = "";

// Seznamy dalších stránek. Stránka 1 jsou děti, stránka 2 testy nad
// známkami, stránka 3 zprávy nad nástěnkou školky; schoolListsLayout je čte
// v tomhle pořadí shora dolů.
enum SchoolNewsKind : uint8_t {
  SCHOOL_NEWS_TESTS = 0,
  SCHOOL_NEWS_MARKS,
  SCHOOL_NEWS_MESSAGES,
  SCHOOL_NEWS_NOTICES,
  SCHOOL_NEWS_FAMILY,
  SCHOOL_NEWS_KINDS,
};
constexpr uint8_t SCHOOL_PAGES = 4;
constexpr size_t SCHOOL_PAGE_SECTIONS = 2;
constexpr SchoolNewsKind SCHOOL_PAGE_KINDS[SCHOOL_PAGES][SCHOOL_PAGE_SECTIONS] = {
    {SCHOOL_NEWS_KINDS, SCHOOL_NEWS_KINDS},
    {SCHOOL_NEWS_FAMILY, SCHOOL_NEWS_KINDS},
    {SCHOOL_NEWS_TESTS, SCHOOL_NEWS_MARKS},
    {SCHOOL_NEWS_MESSAGES, SCHOOL_NEWS_NOTICES},
};
// Kolik seznamů která stránka nese (stránka dětí jen jeden).
constexpr size_t SCHOOL_PAGE_SECTION_COUNT[SCHOOL_PAGES] = {0, 1, 2, 2};
// Kolik řádků a jestli hlavičku má každý seznam na právě ukázané stránce;
// seznamy jiných stránek mají prázdný výsledek, a tedy jsou skryté.
SchoolListResult schoolNewsVisible[SCHOOL_NEWS_KINDS];

struct SchoolNewsLabels {
  lv_obj_t **when;
  lv_obj_t **text;
  size_t capacity;
};

const SchoolNewsLabels *schoolNewsLabels() {
  static const SchoolNewsLabels sections[SCHOOL_NEWS_KINDS] = {
      {schoolTestWhenLabels, schoolTestTextLabels, SCHOOL_MAX_TESTS},
      {schoolMarkWhenLabels, schoolMarkTextLabels, SCHOOL_MAX_MARKS},
      {schoolMessageWhenLabels, schoolMessageTextLabels, SCHOOL_MAX_MESSAGES},
      {schoolNoticeWhenLabels, schoolNoticeTextLabels, SCHOOL_MAX_NOTICES},
      {schoolFamilyWhenLabels, schoolFamilyTextLabels, SCHOOL_MAX_FAMILY},
  };
  return sections;
}

int schoolLineHeight() { return lv_font_get_line_height(&clock_czech_16); }
int schoolHeadingHeight() { return lv_font_get_line_height(&clock_czech_14); }

void placeSchoolLabel(lv_obj_t *label, int left, int top) {
  lv_obj_align(label, LV_ALIGN_TOP_LEFT, SCHOOL_RADIUS + left,
               SCHOOL_RADIUS + top);
}

// Levý okraj a šířka sloupce dne podle toho, kolik dnů se ukazuje.
int schoolColumnLeft(size_t day) {
  if (schoolDayCount < 2) return SCHOOL_LEFT;
  return SCHOOL_TWO_DAY_LEFT +
         static_cast<int>(day) * (SCHOOL_TWO_DAY_WIDTH + SCHOOL_TWO_DAY_GAP);
}

int schoolColumnWidth() {
  return schoolDayCount < 2 ? SCHOOL_RIGHT - SCHOOL_LEFT : SCHOOL_TWO_DAY_WIDTH;
}

int schoolSubjectWidth() {
  return schoolColumnWidth() - SCHOOL_HOUR_WIDTH - SCHOOL_COLUMN_GAP;
}

int schoolTextWidth(const char *text) {
  return lv_txt_get_width(text, strlen(text), &clock_czech_14, 0,
                          LV_TEXT_FLAG_NONE);
}

// Řádky sekcí jsou o dva stupně větší než hlavičky, a název oběda se měří
// proti nim: podle toho se láme do druhého řádku.
int schoolRowTextWidth(const char *text) {
  return lv_txt_get_width(text, strlen(text), &clock_czech_16, 0,
                          LV_TEXT_FLAG_NONE);
}

// Aktuální minuta dne, nebo -1 před synchronizací času.
#if HODINY_BOARD_LCD7
// Celá poslední odpověď pro školu 7", která kreslí všechno najednou a ne
// z popisků kulaté stránky. V PSRAM, zabírá kolem 12 kB.
SchoolFeed *schoolLcd7Feed = nullptr;
#endif
uint32_t schoolRevision = 0;

int schoolMinuteOfDay() {
  const time_t now = time(nullptr);
  if (now < 1700000000) return -1;
  struct tm local;
  if (localtime_r(&now, &local) == nullptr) return -1;
  return local.tm_hour * 60 + local.tm_min;
}

void applySchoolColors() {
  if (schoolPage == nullptr) return;
  const bool redNight = redNightVisualEnabled();
  const lv_color_t muted = redNight ? COLOR_ERROR : COLOR_MUTED;
  const lv_color_t text = redNight ? COLOR_ERROR : COLOR_TEXT;
  setTextColor(schoolStatusLabel, muted);
  setTextColor(schoolHomeworkHeading, muted);
  setTextColor(schoolMealsHeading, muted);
  for (size_t index = 0; index < SCHOOL_MAX_MEALS; ++index) {
    setTextColor(schoolMealWhenLabels[index],
                 redNight ? COLOR_ERROR : COLOR_ROOM);
    setTextColor(schoolMealTextLabels[index], text);
  }
  for (size_t day = 0; day < SCHOOL_ROUND_DAYS; ++day) {
    setTextColor(schoolDayLabels[day], muted);
    setTextColor(schoolEndLabels[day], text);
    for (size_t index = 0; index < SCHOOL_MAX_LESSONS; ++index) {
      const SchoolLessonState state = schoolLessonStates[day][index];
      const bool canceled = state == SchoolLessonState::Canceled;
      const bool changed = state == SchoolLessonState::Changed;
      const bool current =
          static_cast<int>(index) == schoolHighlightedLesson[day];
      lv_color_t hourColor = current ? COLOR_AIR : COLOR_MUTED;
      // Změna má přednost: suplování je zpráva i u právě probíhající hodiny.
      lv_color_t subjectColor =
          changed ? COLOR_ROOM : (current ? COLOR_AIR : COLOR_TEXT);
      if (canceled) hourColor = subjectColor = COLOR_MUTED;
      if (redNight) hourColor = subjectColor = COLOR_ERROR;
      setTextColor(schoolHourLabels[day][index], hourColor);
      setTextColor(schoolSubjectLabels[day][index], subjectColor);
    }
  }
  for (size_t index = 0; index < SCHOOL_MAX_HOMEWORK; ++index) {
    setTextColor(schoolDueLabels[index], redNight ? COLOR_ERROR : COLOR_ROOM);
    const bool moreMark = schoolVisible.homeworkEllipsis &&
                          index + 1 == schoolVisible.homework;
    setTextColor(schoolTaskLabels[index], moreMark ? muted : text);
  }
  // Nepřečtené zprávy, nové známky a ohlášené testy svítí oranžově jako
  // termíny; "žádné nové" je tlumené.
  setTextColor(schoolMessagesHeading,
               schoolMessageTotal > 0 && !redNight ? COLOR_ROOM : muted);
  setTextColor(schoolMarksHeading,
               schoolMarkTotal > 0 && !redNight ? COLOR_ROOM : muted);
  setTextColor(schoolTestsHeading,
               schoolTestTotal > 0 && !redNight ? COLOR_ROOM : muted);
  setTextColor(schoolNoticesHeading, muted);
  setTextColor(schoolFamilyHeading,
               schoolFamilyTotal > 0 && !redNight ? COLOR_ROOM : muted);
  setTextColor(schoolUpdatedLabel, muted);
  const lv_color_t when = redNight ? COLOR_ERROR : COLOR_ROOM;
  const SchoolNewsLabels *sections = schoolNewsLabels();
  for (size_t section = 0; section < SCHOOL_NEWS_KINDS; ++section) {
    const SchoolListResult &shown = schoolNewsVisible[section];
    for (size_t index = 0; index < sections[section].capacity; ++index) {
      const bool moreMark = shown.ellipsis && index + 1 == shown.rows;
      lv_color_t rowWhen = when;
      // Den podle kalendáře u zpráv, nástěnky a testů; v noci zůstává vše
      // červené.
      SchoolCalendarMark mark = SchoolCalendarMark::None;
      if (section == SCHOOL_NEWS_MESSAGES) {
        mark = schoolMessageCalendar[index];
      } else if (section == SCHOOL_NEWS_NOTICES) {
        mark = schoolNoticeCalendar[index];
      } else if (section == SCHOOL_NEWS_TESTS) {
        mark = schoolTestCalendar[index];
      }
      if (section == SCHOOL_NEWS_TESTS && schoolTestDone[index]) {
        rowWhen = muted;
      } else if (!redNight && mark == SchoolCalendarMark::Added) {
        rowWhen = COLOR_AIR;
      } else if (!redNight && mark == SchoolCalendarMark::Review) {
        rowWhen = COLOR_OUTSIDE;
      }
      setTextColor(sections[section].when[index], rowWhen);
      setTextColor(sections[section].text[index], moreMark ? muted : text);
    }
  }
}

// Zvýraznění dnešní hodiny se mění s časem, ne s daty, takže ho obnovuje
// i změna minuty.
void updateSchoolHighlight(bool force = false) {
  if (schoolPage == nullptr) return;
  const int minute = schoolMinuteOfDay();
  // Hodina, kdy dnešní oběd ustoupí zítřejšímu, padne mezi dvě stažení.
  // Rozvržení se proto přepočítá hned, jak nastane; layoutSchoolPage() si
  // schoolMealsHidden srovná a tohle volání se podruhé nespustí.
  if (schoolReady &&
      schoolMealsHiddenByHour(
          schoolMealToday, schoolMealCount, minute,
          dashboardRuntimeConfig.school.mealNextDayHour) != schoolMealsHidden) {
    layoutSchoolPage();
  }
  bool changed = force;
  for (size_t day = 0; day < SCHOOL_ROUND_DAYS; ++day) {
    int highlighted = -1;
    if (schoolReady && day < schoolDayCount && schoolDayToday[day]) {
      const uint8_t shown = schoolLessonCounts[day] < schoolVisible.lessons
                                ? schoolLessonCounts[day]
                                : schoolVisible.lessons;
      highlighted =
          schoolCurrentLesson(schoolLessonTimes[day], shown, minute);
    }
    if (highlighted != schoolHighlightedLesson[day]) {
      schoolHighlightedLesson[day] = highlighted;
      changed = true;
    }
  }
  if (changed) applySchoolColors();
}

void updateSchoolHeaderLabel() {
  if (schoolHeaderLabel == nullptr) return;
  char text[48];
  const bool haveText = composeStatusLineText(text, sizeof(text));
  setObjectVisible(schoolHeaderLabel, haveText);
  if (haveText) {
    setTextColor(schoolHeaderLabel, statusLineColor());
    lv_label_set_text(schoolHeaderLabel, text);
  }
  updateSchoolHighlight();
}

// Stránka s rozvrhem je vždycky; další jen, když server posílá aspoň jeden
// z jejích seznamů.
bool schoolPageAvailable(uint8_t page) {
  if (page == 0) return true;
  if (!schoolReady || page >= SCHOOL_PAGES) return false;
  // Děti jen tehdy, když je co říct; prázdná stránka by se jen přeskakovala.
  if (page == 1) return schoolHasFamily && schoolFamilyCount > 0;
  return page == 2 ? schoolHasTests || schoolHasMarks
                   : schoolHasMessages || schoolHasNotices;
}

// Řádky jedné sekce druhé stránky: termín vlevo, text vedle. Poslední
// viditelný řádek nahradí tečky, když se všechny položky nevejdou. Každý
// řádek si bere tolik místa vlevo, kolik v jeho výšce kruh dovolí.
int layoutSchoolNewsRows(lv_obj_t **whenLabels, lv_obj_t **textLabels,
                         size_t capacity, uint8_t visible, bool ellipsis,
                         int cursorY, const uint8_t *lines = nullptr) {
  for (size_t index = 0; index < capacity; ++index) {
    const bool shown = index < visible;
    const bool moreMark = shown && ellipsis && index + 1 == visible;
    setObjectVisible(whenLabels[index], shown && !moreMark);
    setObjectVisible(textLabels[index], shown);
    if (!shown) continue;
    if (moreMark) lv_label_set_text(textLabels[index], SCHOOL_MORE_MARK);
    // Zalomený řádek (děti) si bere místo podle obou řádků a zprava ho
    // ořízne kruh, stejně jako dvouřádkový oběd.
    const int rowLines = lines != nullptr && lines[index] > 1 && !moreMark ? lines[index] : 1;
    const int height = rowLines * schoolLineHeight();
    const int left =
        schoolRowLeft(SCHOOL_RADIUS, SCHOOL_NEWS_LEFT, cursorY, height);
    const int textLeft = left + SCHOOL_DUE_WIDTH + SCHOOL_COLUMN_GAP;
    int right = SCHOOL_RIGHT;
    if (lines != nullptr) {
      const int limit = -schoolRowLeft(SCHOOL_RADIUS, -SCHOOL_RADIUS, cursorY, height);
      if (limit < right) right = limit;
      lv_obj_set_height(textLabels[index], height);
    }
    placeSchoolLabel(whenLabels[index], left, cursorY);
    lv_obj_set_width(textLabels[index], right > textLeft ? right - textLeft : 1);
    placeSchoolLabel(textLabels[index], textLeft, cursorY);
    cursorY += height + SCHOOL_ROW_GAP;
  }
  return cursorY;
}

void layoutSchoolNewsPage(uint8_t page, bool english) {
  for (SchoolListResult &visible : schoolNewsVisible) visible = SchoolListResult{};
  const SchoolListInput inputs[SCHOOL_NEWS_KINDS] = {
      {schoolHasTests, schoolTestCount, schoolTestTotal},
      {schoolHasMarks, schoolMarkCount, schoolMarkTotal},
      {schoolHasMessages, schoolMessageCount, schoolMessageTotal},
      {schoolHasNotices, schoolNoticeCount, schoolNoticeTotal},
      {schoolHasFamily, schoolFamilyCount, schoolFamilyTotal},
  };
  const SchoolNewsKind *kinds =
      SCHOOL_PAGE_KINDS[page < SCHOOL_PAGES ? page : 0];
  const size_t sectionCount =
      SCHOOL_PAGE_SECTION_COUNT[page < SCHOOL_PAGES ? page : 0];
  if (page > 0 && page < SCHOOL_PAGES) {
    SchoolListInput pageInputs[SCHOOL_PAGE_SECTIONS];
    for (size_t slot = 0; slot < sectionCount; ++slot)
      pageInputs[slot] = inputs[kinds[slot]];
    const SchoolListsResult result = schoolListsLayout(
        pageInputs,
        SchoolLayoutMetrics{schoolLineHeight(), schoolHeadingHeight(),
                            SCHOOL_ROW_GAP, SCHOOL_SECTION_GAP,
                            SCHOOL_BLOCK_HEIGHT},
        sectionCount);
    for (size_t slot = 0; slot < sectionCount; ++slot)
      schoolNewsVisible[kinds[slot]] = result.sections[slot];
    if (kinds[0] == SCHOOL_NEWS_FAMILY)
      schoolNewsVisible[SCHOOL_NEWS_FAMILY] = schoolWrappedListLayout(
          inputs[SCHOOL_NEWS_FAMILY], schoolFamilyLines,
          SchoolLayoutMetrics{schoolLineHeight(), schoolHeadingHeight(),
                              SCHOOL_ROW_GAP, SCHOOL_SECTION_GAP,
                              SCHOOL_BLOCK_HEIGHT});
  }
  char messagesText[48];
  if (schoolMessageTotal == 0) {
    strlcpy(messagesText, english ? "NO NEW MESSAGES" : "ŽÁDNÉ NOVÉ ZPRÁVY",
            sizeof(messagesText));
  } else {
    snprintf(messagesText, sizeof(messagesText), "%s %u",
             english ? "UNREAD MESSAGES" : "NEPŘEČTENÉ ZPRÁVY",
             static_cast<unsigned>(schoolMessageTotal));
  }
  char testsText[32];
  if (schoolTestTotal == 0) {
    strlcpy(testsText, english ? "NO TESTS AHEAD" : "ŽÁDNÉ OHLÁŠENÉ TESTY",
            sizeof(testsText));
  } else {
    snprintf(testsText, sizeof(testsText), "%s %u",
             english ? "TESTS" : "TESTY",
             static_cast<unsigned>(schoolTestTotal));
  }
  // Napsaný a neopravený test stojí v seznamu, i když nadcházející nejsou:
  // pak je hlavička jen "TESTY".
  if (schoolTestTotal == 0 && schoolTestCount > 0)
    strlcpy(testsText, english ? "TESTS" : "TESTY", sizeof(testsText));
  const struct {
    lv_obj_t *label;
    const char *text;
    uint8_t count;
  } headings[SCHOOL_NEWS_KINDS] = {
      {schoolTestsHeading, testsText, schoolTestCount},
      {schoolMarksHeading,
       schoolMarkTotal == 0 ? (english ? "NO NEW MARKS" : "ŽÁDNÉ NOVÉ ZNÁMKY")
                            : (english ? "MARKS" : "ZNÁMKY"),
       schoolMarkCount},
      {schoolMessagesHeading, messagesText, schoolMessageCount},
      {schoolNoticesHeading,
       schoolNoticeTotal == 0
           ? (english ? "NOTHING NEW ON THE KINDERGARTEN BOARD"
                      : "NIC NOVÉHO NA NÁSTĚNCE MŠ")
           : (english ? "KINDERGARTEN BOARD" : "NÁSTĚNKA MŠ"),
       schoolNoticeCount},
      {schoolFamilyHeading, english ? "KIDS" : "DĚTI", schoolFamilyCount},
  };
  const SchoolNewsLabels *sections = schoolNewsLabels();
  // Seznamy jiných stránek se jen skryjí.
  for (size_t section = 0; section < SCHOOL_NEWS_KINDS; ++section) {
    setObjectVisible(headings[section].label, false);
    layoutSchoolNewsRows(sections[section].when, sections[section].text,
                         sections[section].capacity, 0, false, 0);
  }
  if (page == 0 || page >= SCHOOL_PAGES) return;
  int cursorY = SCHOOL_BLOCK_TOP;
  bool anyHeading = false;
  for (size_t slot = 0; slot < sectionCount; ++slot) {
    const size_t section = kinds[slot];
    const SchoolListResult &visible = schoolNewsVisible[section];
    setObjectVisible(headings[section].label, visible.heading);
    if (visible.heading) {
      if (anyHeading) cursorY += SCHOOL_SECTION_GAP;
      anyHeading = true;
      lv_label_set_text(headings[section].label, headings[section].text);
      const int left = schoolRowLeft(SCHOOL_RADIUS, SCHOOL_NEWS_LEFT, cursorY,
                                     schoolHeadingHeight());
      lv_obj_set_width(headings[section].label, SCHOOL_RIGHT - left);
      placeSchoolLabel(headings[section].label, left, cursorY);
      cursorY += schoolHeadingHeight() +
                 (headings[section].count > 0 ? SCHOOL_ROW_GAP : 0);
    }
    cursorY = layoutSchoolNewsRows(sections[section].when,
                                   sections[section].text,
                                   sections[section].capacity, visible.rows,
                                   visible.ellipsis, cursorY,
                                   section == SCHOOL_NEWS_FAMILY ? schoolFamilyLines : nullptr);
  }
}

// Rozmístí sloupce a řádky podle toho, kolik se jich vejde, a skryje zbytek.
// Hlavičky a hláška se skládají tady, aby je přepnutí jazyka přeložilo.
void layoutSchoolPage() {
  if (schoolPage == nullptr) return;
  const bool english = englishLanguage();
  // Data bez seznamů ukázané stránky vrátí obrazovku na rozvrh.
  if (!schoolPageAvailable(schoolPageIndex)) schoolPageIndex = 0;
  const bool newsPage = schoolPageIndex > 0;
  layoutSchoolNewsPage(schoolPageIndex, english);
  const char *updated = newsPage ? schoolNewsUpdated : schoolTimetableUpdated;
  const bool haveTime = schoolReady && updated[0] != '\0';
  setObjectVisible(schoolUpdatedLabel, haveTime);
  if (haveTime) {
    char text[SCHOOL_UPDATED_LENGTH + 24];
    formatUpdatedText(updated, text, sizeof(text));
    lv_label_set_text(schoolUpdatedLabel, text);
  }
  // Server s vypnutými úkoly klíč neposílá; pak se neukáže ani hlavička.
  const bool homeworkShown =
      dashboardRuntimeConfig.school.showHomework && schoolHasHomework;
  uint8_t rows = 0;
  for (size_t day = 0; day < schoolDayCount; ++day)
    if (schoolLessonCounts[day] > rows) rows = schoolLessonCounts[day];
  const bool haveDays = schoolReady && schoolDayCount > 0;
  // Kolik obědů schová hodina přepnutí na zítřek. Počítá se při rozvržení,
  // ne při stažení: ta hodina přijde uprostřed intervalu stahování.
  schoolMealsHidden = static_cast<uint8_t>(schoolMealsHiddenByHour(
      schoolMealToday, schoolMealCount, schoolMinuteOfDay(),
      dashboardRuntimeConfig.school.mealNextDayHour));
  const uint8_t mealsShown =
      static_cast<uint8_t>(schoolMealCount - schoolMealsHidden);
  // O prázdninách bez úkolů stačí "Žádné vyučování" uprostřed; "ŽÁDNÉ ÚKOLY"
  // patří jen pod rozvrh.
  schoolVisible = schoolLayout(
      schoolReady ? rows : 0,
      schoolReady && homeworkShown ? schoolHomeworkCount : 0,
      schoolReady && homeworkShown ? schoolHomeworkTotal : 0,
      haveDays && homeworkShown,
      SchoolLayoutMetrics{schoolLineHeight(), schoolHeadingHeight(),
                          SCHOOL_ROW_GAP, SCHOOL_SECTION_GAP,
                          SCHOOL_BLOCK_HEIGHT},
      schoolReady ? mealsShown : 0,
      schoolReady ? schoolMealRows + schoolMealsHidden : nullptr);
  // Na druhé stránce se rozvrh schová celý, včetně hlášky uprostřed.
  if (newsPage) schoolVisible = SchoolLayoutResult{};
  const bool showMessage =
      !newsPage && (!schoolReady || (!haveDays && schoolVisible.homework == 0 &&
                                     schoolVisible.meals == 0));
  setObjectVisible(schoolStatusLabel, showMessage);
  if (showMessage) {
    const char *text;
    if (!schoolReady && schoolMessage[0] != '\0') {
      text = schoolMessage;
    } else if (schoolReady) {
      text = english ? "No school coming up" : "Žádné vyučování";
    } else {
      text = english ? "Loading timetable..." : "Načítám rozvrh...";
    }
    lv_label_set_text(schoolStatusLabel, text);
  }

  const int top = SCHOOL_BLOCK_TOP;
  const int line = schoolLineHeight() + SCHOOL_ROW_GAP;
  const int lessonsTop = top + schoolHeadingHeight() + SCHOOL_ROW_GAP;
  for (size_t day = 0; day < SCHOOL_ROUND_DAYS; ++day) {
    // Prázdniny s úkoly: jediná hlavička "ŽÁDNÉ VYUČOVÁNÍ" nad úkoly.
    const bool heading = !newsPage && !showMessage &&
                         (day < schoolDayCount || (day == 0 && !haveDays));
    const bool showEnd = heading && day < schoolDayCount &&
                         schoolEndTimes[day][0] != '\0';
    const int left = schoolColumnLeft(day);
    const bool twoDays = schoolDayCount >= 2;
    // Ve dvou sloupcích stojí hlavička nad předměty, ne nad čísly hodin:
    // řádek hlaviček leží tam, kde je kruh nejužší.
    const int headingLeft =
        twoDays ? left + SCHOOL_HOUR_WIDTH + SCHOOL_COLUMN_GAP : left;
    int headingRight = left + schoolColumnWidth();
    if (twoDays && headingRight > SCHOOL_TWO_DAY_HEADING_RIGHT)
      headingRight = SCHOOL_TWO_DAY_HEADING_RIGHT;
    setObjectVisible(schoolDayLabels[day], heading);
    setObjectVisible(schoolEndLabels[day], showEnd);
    if (heading) {
      if (!haveDays) {
        strlcpy(schoolHeadings[day], english ? "NO SCHOOL" : "ŽÁDNÉ VYUČOVÁNÍ",
                sizeof(schoolHeadings[day]));
      }
      lv_label_set_text(schoolDayLabels[day], schoolHeadings[day]);
    }
    // Konec vyučování stojí hned za popiskem. Popisek se zkrátí jen tehdy,
    // když by se oba do sloupce nevešly - čas je důležitější než den v týdnu.
    char endText[24] = "";
    int endWidth = 0;
    if (showEnd) {
      snprintf(endText, sizeof(endText), "%s %s", english ? "to" : "do",
               schoolEndTimes[day]);
      endWidth = schoolTextWidth(endText);
    }
    if (heading) {
      const int available = headingRight - headingLeft -
                            (showEnd ? endWidth + SCHOOL_END_GAP : 0);
      int dayWidth = schoolTextWidth(schoolHeadings[day]);
      if (dayWidth > available) dayWidth = available;
      // Label o pixel širší než text: s přesnou šířkou LVGL občas usekne
      // poslední znak na tečky.
      lv_obj_set_width(schoolDayLabels[day], dayWidth + 1);
      placeSchoolLabel(schoolDayLabels[day], headingLeft, top);
      if (showEnd) {
        lv_label_set_text(schoolEndLabels[day], endText);
        lv_obj_set_width(schoolEndLabels[day], endWidth + 1);
        placeSchoolLabel(schoolEndLabels[day],
                         headingLeft + dayWidth + SCHOOL_END_GAP, top);
      }
    }
    int cursorY = lessonsTop;
    for (size_t index = 0; index < SCHOOL_MAX_LESSONS; ++index) {
      const bool visible = !newsPage && !showMessage && day < schoolDayCount &&
                           index < schoolLessonCounts[day] &&
                           index < schoolVisible.lessons;
      setObjectVisible(schoolHourLabels[day][index], visible);
      setObjectVisible(schoolSubjectLabels[day][index], visible);
      if (!visible) continue;
      lv_obj_set_width(schoolSubjectLabels[day][index], schoolSubjectWidth());
      placeSchoolLabel(schoolHourLabels[day][index], left, cursorY);
      placeSchoolLabel(schoolSubjectLabels[day][index],
                       left + SCHOOL_HOUR_WIDTH + SCHOOL_COLUMN_GAP, cursorY);
      cursorY += line;
    }
  }

  int cursorY = lessonsTop + schoolVisible.lessons * line;
  const bool mealsHeading = schoolVisible.meals > 0;
  setObjectVisible(schoolMealsHeading, mealsHeading);
  // Obědy stojí na stejné svislici jako čísla hodin v rozvrhu nad nimi, tedy
  // u levého okraje prvního sloupce - ve dvou dnech je ten o kus vlevo.
  const int mealTarget = schoolColumnLeft(0);
  if (mealsHeading) {
    cursorY += SCHOOL_SECTION_GAP;
    lv_label_set_text(schoolMealsHeading, english ? "LUNCH" : "OBĚDY");
    placeSchoolLabel(schoolMealsHeading,
                     schoolRowLeft(SCHOOL_RADIUS, mealTarget, cursorY,
                                   schoolHeadingHeight()),
                     cursorY);
    cursorY += schoolHeadingHeight() + SCHOOL_ROW_GAP;
  }
  for (size_t index = 0; index < SCHOOL_MAX_MEALS; ++index) {
    // Schované dnešní obědy zůstávají v labelech, jen se nekreslí.
    const bool visible = index >= schoolMealsHidden &&
                         index - schoolMealsHidden < schoolVisible.meals;
    // Den stojí jen u prvního jídla toho dne, a na vlastním řádku nad ním.
    // První ukázané jídlo ho nese vždycky, i když se celý dnešek schoval.
    const bool opensDay =
        visible && (schoolMealNewDay[index] || index == schoolMealsHidden);
    setObjectVisible(schoolMealWhenLabels[index], opensDay);
    setObjectVisible(schoolMealTextLabels[index], visible);
    if (!visible) continue;
    // Obědy leží u spodního okraje, kde je kruh užší: řádek se vejde celý
    // a tečky LONG_DOT padnou ještě na displej, ne za jeho okraj.
    const int height = schoolLineHeight();
    const int lines = schoolMealTextLines[index] > 0 ? schoolMealTextLines[index] : 1;
    if (opensDay) {
      lv_obj_set_width(schoolMealWhenLabels[index], SCHOOL_DUE_WIDTH);
      placeSchoolLabel(schoolMealWhenLabels[index],
                       schoolRowLeft(SCHOOL_RADIUS, mealTarget, cursorY, height),
                       cursorY);
      cursorY += line;
    }
    // Název jídla dostane celý řádek od levého okraje rozvrhu, a když se do
    // něj nevejde, druhý pod ním. Oba se měří na nejužším místě bloku, aby
    // se text nezalomil za okraj kruhu.
    const int textHeight = lines * height;
    const int left = schoolRowLeft(SCHOOL_RADIUS, mealTarget, cursorY, textHeight);
    const int limit =
        -schoolRowLeft(SCHOOL_RADIUS, -SCHOOL_RADIUS, cursorY, textHeight);
    const int right = limit < SCHOOL_RIGHT ? limit : SCHOOL_RIGHT;
    lv_obj_set_width(schoolMealTextLabels[index], right > left ? right - left : 1);
    // Výška na přesný počet řádků: LONG_DOT pak zalomí, co se vejde, a teprve
    // za druhým řádkem napíše tečky.
    lv_obj_set_height(schoolMealTextLabels[index], textHeight);
    placeSchoolLabel(schoolMealTextLabels[index], left, cursorY);
    cursorY += lines * line;
  }
  const bool homeworkHeading =
      schoolVisible.homework > 0 || schoolVisible.homeworkEmpty;
  setObjectVisible(schoolHomeworkHeading, homeworkHeading);
  if (homeworkHeading) {
    cursorY += SCHOOL_SECTION_GAP;
    lv_label_set_text(schoolHomeworkHeading,
                      schoolVisible.homeworkEmpty
                          ? (english ? "NO HOMEWORK" : "ŽÁDNÉ ÚKOLY")
                          : (english ? "HOMEWORK" : "ÚKOLY"));
    placeSchoolLabel(schoolHomeworkHeading, SCHOOL_LEFT, cursorY);
    cursorY += schoolHeadingHeight() + SCHOOL_ROW_GAP;
  }
  for (size_t index = 0; index < SCHOOL_MAX_HOMEWORK; ++index) {
    const bool visible = index < schoolVisible.homework;
    const bool moreMark =
        visible && schoolVisible.homeworkEllipsis &&
        index + 1 == schoolVisible.homework;
    setObjectVisible(schoolDueLabels[index], visible && !moreMark);
    setObjectVisible(schoolTaskLabels[index], visible);
    if (!visible) continue;
    // Tečky stojí pod textem, ne pod termínem: říkají "a další úkoly".
    if (moreMark) lv_label_set_text(schoolTaskLabels[index], SCHOOL_MORE_MARK);
    placeSchoolLabel(schoolDueLabels[index], SCHOOL_LEFT, cursorY);
    placeSchoolLabel(schoolTaskLabels[index],
                     SCHOOL_LEFT + SCHOOL_DUE_WIDTH + SCHOOL_COLUMN_GAP,
                     cursorY);
    cursorY += line;
  }
  updateSchoolHighlight(true);
}

// Stránka školy leží v PSRAM ze stejného důvodu jako agenda: přes šedesát
// štítků by jinak ukouslo interní RAM, kterou potřebuje TLS.
class SchoolPsramAllocations {
 public:
  SchoolPsramAllocations() { clockLvglPreferPsram(true); }
  ~SchoolPsramAllocations() { clockLvglPreferPsram(false); }

  SchoolPsramAllocations(const SchoolPsramAllocations &) = delete;
  SchoolPsramAllocations &operator=(const SchoolPsramAllocations &) = delete;
};

lv_obj_t *makeSchoolLabel(const lv_font_t *font, int width,
                          lv_text_align_t align) {
  lv_obj_t *label = makeLabel(schoolPage, font, COLOR_TEXT);
  lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
  lv_obj_set_width(label, width);
  lv_obj_set_style_text_align(label, align, 0);
  lv_label_set_text(label, "");
  lv_obj_add_flag(label, LV_OBJ_FLAG_HIDDEN);
  return label;
}

void createSchoolPage(lv_obj_t *screen) {
  SchoolPsramAllocations psram;
  schoolPage = lv_obj_create(screen);
  lv_obj_set_size(schoolPage, 480, 480);
  lv_obj_center(schoolPage);
  lv_obj_set_style_bg_color(schoolPage, COLOR_BACKGROUND, 0);
  lv_obj_set_style_bg_opa(schoolPage, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(schoolPage, 0, 0);
  lv_obj_set_style_pad_all(schoolPage, 0, 0);
  lv_obj_set_style_radius(schoolPage, 0, 0);
  lv_obj_clear_flag(schoolPage, LV_OBJ_FLAG_SCROLLABLE);

  schoolHeaderLabel = makeLabel(schoolPage, &clock_czech_20, COLOR_TEXT);
  lv_label_set_text(schoolHeaderLabel, "");
  alignCenter(schoolHeaderLabel, 0, STATUS_LINE_Y);

  schoolStatusLabel = makeLabel(schoolPage, &clock_czech_16, COLOR_MUTED);
  lv_label_set_long_mode(schoolStatusLabel, LV_LABEL_LONG_WRAP);
  lv_obj_set_width(schoolStatusLabel, 340);
  lv_obj_set_style_text_align(schoolStatusLabel, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_text(schoolStatusLabel, "");
  alignCenter(schoolStatusLabel, 0, 0);

  const int fullWidth = SCHOOL_RIGHT - SCHOOL_LEFT;
  for (size_t day = 0; day < SCHOOL_ROUND_DAYS; ++day) {
    schoolDayLabels[day] =
        makeSchoolLabel(&clock_czech_14, fullWidth, LV_TEXT_ALIGN_LEFT);
    schoolEndLabels[day] =
        makeSchoolLabel(&clock_czech_14, fullWidth, LV_TEXT_ALIGN_LEFT);
    for (size_t index = 0; index < SCHOOL_MAX_LESSONS; ++index) {
      schoolHourLabels[day][index] = makeSchoolLabel(
          &clock_czech_16, SCHOOL_HOUR_WIDTH, LV_TEXT_ALIGN_RIGHT);
      schoolSubjectLabels[day][index] =
          makeSchoolLabel(&clock_czech_16, fullWidth, LV_TEXT_ALIGN_LEFT);
    }
  }
  schoolHomeworkHeading =
      makeSchoolLabel(&clock_czech_14, fullWidth, LV_TEXT_ALIGN_LEFT);
  const int taskWidth = fullWidth - SCHOOL_DUE_WIDTH - SCHOOL_COLUMN_GAP;
  for (size_t index = 0; index < SCHOOL_MAX_HOMEWORK; ++index) {
    schoolDueLabels[index] = makeSchoolLabel(&clock_czech_16, SCHOOL_DUE_WIDTH,
                                             LV_TEXT_ALIGN_LEFT);
    schoolTaskLabels[index] =
        makeSchoolLabel(&clock_czech_16, taskWidth, LV_TEXT_ALIGN_LEFT);
  }
  schoolMealsHeading =
      makeSchoolLabel(&clock_czech_14, fullWidth, LV_TEXT_ALIGN_LEFT);
  for (size_t index = 0; index < SCHOOL_MAX_MEALS; ++index) {
    schoolMealWhenLabels[index] = makeSchoolLabel(
        &clock_czech_16, SCHOOL_DUE_WIDTH, LV_TEXT_ALIGN_LEFT);
    schoolMealTextLabels[index] =
        makeSchoolLabel(&clock_czech_16, taskWidth, LV_TEXT_ALIGN_LEFT);
  }
  schoolMessagesHeading =
      makeSchoolLabel(&clock_czech_14, fullWidth, LV_TEXT_ALIGN_LEFT);
  for (size_t index = 0; index < SCHOOL_MAX_MESSAGES; ++index) {
    schoolMessageWhenLabels[index] = makeSchoolLabel(
        &clock_czech_16, SCHOOL_DUE_WIDTH, LV_TEXT_ALIGN_LEFT);
    schoolMessageTextLabels[index] =
        makeSchoolLabel(&clock_czech_16, taskWidth, LV_TEXT_ALIGN_LEFT);
  }
  schoolMarksHeading =
      makeSchoolLabel(&clock_czech_14, fullWidth, LV_TEXT_ALIGN_LEFT);
  for (size_t index = 0; index < SCHOOL_MAX_MARKS; ++index) {
    schoolMarkWhenLabels[index] = makeSchoolLabel(
        &clock_czech_16, SCHOOL_DUE_WIDTH, LV_TEXT_ALIGN_LEFT);
    schoolMarkTextLabels[index] =
        makeSchoolLabel(&clock_czech_16, taskWidth, LV_TEXT_ALIGN_LEFT);
  }
  schoolTestsHeading =
      makeSchoolLabel(&clock_czech_14, fullWidth, LV_TEXT_ALIGN_LEFT);
  for (size_t index = 0; index < SCHOOL_MAX_TESTS; ++index) {
    schoolTestWhenLabels[index] = makeSchoolLabel(
        &clock_czech_16, SCHOOL_DUE_WIDTH, LV_TEXT_ALIGN_LEFT);
    schoolTestTextLabels[index] =
        makeSchoolLabel(&clock_czech_16, taskWidth, LV_TEXT_ALIGN_LEFT);
  }
  schoolNoticesHeading =
      makeSchoolLabel(&clock_czech_14, fullWidth, LV_TEXT_ALIGN_LEFT);
  for (size_t index = 0; index < SCHOOL_MAX_NOTICES; ++index) {
    schoolNoticeWhenLabels[index] = makeSchoolLabel(
        &clock_czech_16, SCHOOL_DUE_WIDTH, LV_TEXT_ALIGN_LEFT);
    schoolNoticeTextLabels[index] =
        makeSchoolLabel(&clock_czech_16, taskWidth, LV_TEXT_ALIGN_LEFT);
  }
  schoolFamilyHeading =
      makeSchoolLabel(&clock_czech_14, fullWidth, LV_TEXT_ALIGN_LEFT);
  for (size_t index = 0; index < SCHOOL_MAX_FAMILY; ++index) {
    schoolFamilyWhenLabels[index] = makeSchoolLabel(
        &clock_czech_16, SCHOOL_DUE_WIDTH, LV_TEXT_ALIGN_LEFT);
    schoolFamilyTextLabels[index] =
        makeSchoolLabel(&clock_czech_16, taskWidth, LV_TEXT_ALIGN_LEFT);
  }
  schoolUpdatedLabel = makeLabel(schoolPage, &clock_czech_14, COLOR_MUTED);
  lv_label_set_long_mode(schoolUpdatedLabel, LV_LABEL_LONG_DOT);
  lv_obj_set_width(schoolUpdatedLabel, SCHOOL_UPDATED_WIDTH);
  lv_obj_set_style_text_align(schoolUpdatedLabel, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_text(schoolUpdatedLabel, "");
  alignCenter(schoolUpdatedLabel, 0, SCHOOL_UPDATED_Y);
  lv_obj_add_flag(schoolUpdatedLabel, LV_OBJ_FLAG_HIDDEN);

  makeChildrenTapThrough(schoolPage);
  lv_obj_add_flag(schoolPage, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_flag(schoolPage, LV_OBJ_FLAG_HIDDEN);
  updateSchoolHeaderLabel();
  layoutSchoolPage();
  applySchoolColors();
}

// Obrazovka předpovědi má dvě stránky: graf příštích 24 hodin a po tažení
// prstem denní předpověď s kvalitou ovzduší. Svislé rozvržení je ve
// WeatherForecastLayout.h a měřítka grafu ve WeatherForecastChart.h, aby šly
// testovat bez LVGL; tady zůstává kreslení.
constexpr int FORECAST_DAY_ROW_HEIGHT = WEATHER_FORECAST_DAY_ROW_HEIGHT;
constexpr int FORECAST_AIR_LINE_COUNT = WEATHER_FORECAST_AIR_LINE_COUNT;
constexpr int FORECAST_AIR_LINE_HEIGHT = WEATHER_FORECAST_AIR_LINE_HEIGHT;
constexpr int FORECAST_AIR_TOP_Y = WEATHER_FORECAST_AIR_TOP_Y;
constexpr int FORECAST_RADIUS = 240;
constexpr int FORECAST_DIVIDER_INSET = 24;
static_assert(FORECAST_ICON_SIZE <= WEATHER_FORECAST_ROW_HEIGHT,
              "Forecast icons must fit within their rows");
constexpr int FORECAST_LABEL_X = -134;
constexpr int FORECAST_LABEL_WIDTH = 32;
constexpr int FORECAST_ICON_X = -96;
constexpr int FORECAST_TEMPERATURE_X = -49;
constexpr int FORECAST_TEMPERATURE_WIDTH = 70;
constexpr int FORECAST_PRECIPITATION_X = 28;
constexpr int FORECAST_PRECIPITATION_WIDTH = 76;
constexpr int FORECAST_WIND_X = 110;
constexpr int FORECAST_WIND_WIDTH = 84;
// Řádky jsou jen denní, na druhé stránce: vždy týden dopředu.
constexpr size_t FORECAST_MAX_ROWS = WEATHER_FORECAST_MAX_DAYS;
// Graf je široký, kolik dovolí kruh uprostřed výšky. V horním a dolním rohu
// je kruh užší, takže tam ikona nebo popisek, který by vyjel z displeje,
// vypadne (forecastChartInsideCircle).
constexpr int FORECAST_CHART_WIDTH = 336;
// Popisky a ikony musí zůstat kousek od okraje kruhu.
constexpr int FORECAST_CHART_SAFE_RADIUS = 236;
// Vlevo pruh pro popisky teplotní osy; sloupce hodin začínají až za ním.
constexpr int FORECAST_CHART_AXIS_WIDTH = 30;
constexpr int FORECAST_CHART_PLOT_WIDTH =
    FORECAST_CHART_WIDTH - FORECAST_CHART_AXIS_WIDTH;
// Nejvíc vodorovných čar teplotní osy, stejně jako na nástěnce.
constexpr int FORECAST_CHART_GRID_LINES = 4;
// Nahoře pás s ikonami, dole řádek hodin, řádek větru a jednotka větru;
// mezi nimi teplota a srážky.
constexpr int FORECAST_CHART_ICON_BAND = FORECAST_ICON_SIZE + 2;
constexpr int FORECAST_CHART_TEXT_LINE = 18;
constexpr int FORECAST_CHART_UNIT_LINE = 14;
constexpr int FORECAST_CHART_BOTTOM_BAND =
    2 * FORECAST_CHART_TEXT_LINE + FORECAST_CHART_UNIT_LINE + 2;
// Místo nad a pod teplotní čarou pro popisky maxima a minima.
constexpr int FORECAST_CHART_LABEL_ROOM = 18;
// Srážkové sloupce sahají nanejvýš do dvou pětin výšky grafu.
constexpr int FORECAST_CHART_RAIN_SHARE_PERCENT = 40;
// Popisky hodin musí být od sebe aspoň takhle daleko; dvě číslice písma
// clock_czech_16 mají kolem dvaceti pixelů a ikona 28.
constexpr float FORECAST_CHART_LABEL_SPACING = 32.0f;
// Ikon je tolik, kolik popisků hodin: při 24 hodinách po třech osm, s
// rezervou na posun první hodiny.
constexpr size_t FORECAST_CHART_MAX_ICONS =
    static_cast<size_t>(FORECAST_CHART_PLOT_WIDTH /
                        FORECAST_CHART_LABEL_SPACING) +
    1;

// Objekty obrazovky předpovědi se zakládají do PSRAM. Je jich přes padesát a
// v interní RAM by ubraly kolem dvanácti kilobajtů, o které pak přijde TLS:
// handshake si bere dva šestnáctikilobajtové buffery a bez souvislého místa
// selže s MBEDTLS_ERR_SSL_ALLOC_FAILED - a to i kanálu zpráv, který o
// předpovědi nic neví. Obrazovka se staví jednou a překresluje jen při změně
// dat, takže pomalejší přístup do PSRAM na ní není poznat.
class ForecastPsramAllocations {
 public:
  ForecastPsramAllocations() { clockLvglPreferPsram(true); }
  ~ForecastPsramAllocations() { clockLvglPreferPsram(false); }

  ForecastPsramAllocations(const ForecastPsramAllocations &) = delete;
  ForecastPsramAllocations &operator=(const ForecastPsramAllocations &) =
      delete;
};

// Jeden řádek předpovědi. Hodnota a jednotka sdílejí jeden popisek s recolor
// značkou: dva objekty na sloupec by na šestnácti řádcích znamenaly desítky
// kilobajtů paměti navíc.
struct ForecastRow {
  ForecastIconState iconState;
  lv_obj_t *label = nullptr;
  lv_obj_t *icon = nullptr;
  lv_obj_t *temperature = nullptr;
  lv_obj_t *precipitation = nullptr;
  lv_obj_t *wind = nullptr;
};

lv_obj_t *forecastHeaderLabel = nullptr;
lv_obj_t *forecastMessageLabel = nullptr;
lv_obj_t *forecastDivider = nullptr;
lv_obj_t *forecastAirLabels[FORECAST_AIR_LINE_COUNT] = {};
lv_obj_t *forecastChart = nullptr;
lv_obj_t *forecastChartIcons[FORECAST_CHART_MAX_ICONS] = {};
ForecastIconState forecastChartIconStates[FORECAST_CHART_MAX_ICONS];
ForecastRow forecastRows[FORECAST_MAX_ROWS];
// Stránky předpovědi. Tažením doleva se jde k budoucnosti (dny), doprava
// k minulosti (naměřených 24 hodin), jako by vlevo od grafu ležel včerejšek. Jako u školy si obrazovka stránku
// pamatuje i po odchodu na jinou obrazovku.
constexpr uint8_t FORECAST_PAGE_CHART = 0;
constexpr uint8_t FORECAST_PAGE_DAYS = 1;
constexpr uint8_t FORECAST_PAGE_HISTORY = 2;
// 7": předpověď na dalších 24 hodin (zítřek), tažením doleva od grafu.
constexpr uint8_t FORECAST_PAGE_NEXT = 3;
uint8_t forecastPageIndex = FORECAST_PAGE_CHART;
// Předpověď s 24 hodinami má přes kilobajt; drží se v PSRAM, aby neubírala
// interní RAM, na které závisí TLS. Založí se s první staženou předpovědí.
WeatherForecastData *forecastDisplayed = nullptr;
// Naměřených posledních 24 hodin ze serveru (history.json). Kreslí je třetí
// stránka a graf předpovědi vlevo od značky "teď". V PSRAM, založí se
// s první historií.
WeatherHistoryData *forecastHistory = nullptr;
bool forecastHistoryAvailable = false;
bool forecastDisplayedAvailable = false;
bool forecastFetchFailed = false;

// Šířka tětivy kruhu v dané výšce, zmenšená o okraj. Používá to jen dělicí
// čára, která má být tak dlouhá, jak jí displej dovolí.
int forecastChordWidth(int y, int inset) {
  const int extent = y < 0 ? -y : y;
  if (extent >= FORECAST_RADIUS) return 0;
  const float half =
      sqrtf(static_cast<float>(FORECAST_RADIUS) * FORECAST_RADIUS -
            static_cast<float>(extent) * extent);
  const int width = static_cast<int>(2.0f * half) - 2 * inset;
  return width < 0 ? 0 : width;
}

lv_color_t forecastMutedColor() {
  return redNightVisualEnabled() ? lv_color_make(140, 0, 0) : COLOR_MUTED;
}

// Teplotní škála pro hodinové i denní řádky. Denní řádek se barví podle
// maxima, protože to je z dvojice ta hodnota, kvůli které se člověk obléká.
lv_color_t forecastTemperatureColor(float degrees) {
  if (redNightVisualEnabled()) return COLOR_ERROR;
  if (std::isnan(degrees)) return COLOR_MUTED;
  if (degrees < 0.0f) return lv_color_make(143, 211, 255);
  if (degrees < 20.0f) return COLOR_OUTSIDE;
  if (degrees < 27.0f) return COLOR_TEXT;
  if (degrees < 32.0f) return COLOR_ROOM;
  return COLOR_ERROR;
}

lv_color_t forecastWindColor(float kmh) {
  if (redNightVisualEnabled()) return COLOR_ERROR;
  if (std::isnan(kmh)) return COLOR_MUTED;
  // Hranice odpovídají Beaufortově stupnici: od 6 stupně se hůř chodí, od 8
  // se lámou větve.
  if (kmh < 39.0f) return COLOR_MUTED;
  if (kmh < 62.0f) return COLOR_ROOM;
  return COLOR_ERROR;
}

// Pásma evropského indexu kvality ovzduší (0-20 dobrý až nad 100 mimořádně
// špatný), jak je definuje Evropská agentura pro životní prostředí.
lv_color_t forecastAqiColor(float aqi) {
  if (redNightVisualEnabled()) return COLOR_ERROR;
  if (std::isnan(aqi)) return COLOR_MUTED;
  if (aqi <= 20.0f) return COLOR_AIR;
  if (aqi <= 40.0f) return lv_color_make(168, 216, 84);
  if (aqi <= 60.0f) return lv_color_make(255, 213, 79);
  if (aqi <= 80.0f) return COLOR_ROOM;
  return COLOR_ERROR;
}

// Denní pásma PM2.5 podle stejné stupnice; pod 10 µg/m3 je vzduch dobrý.
lv_color_t forecastPm25Color(float value) {
  if (redNightVisualEnabled()) return COLOR_ERROR;
  if (std::isnan(value)) return COLOR_MUTED;
  if (value <= 10.0f) return COLOR_AIR;
  if (value <= 20.0f) return lv_color_make(168, 216, 84);
  if (value <= 25.0f) return lv_color_make(255, 213, 79);
  if (value <= 50.0f) return COLOR_ROOM;
  return COLOR_ERROR;
}

// Pyl trav v zrnech na krychlový metr. Alergikům začíná být nepříjemně kolem
// dvaceti zrn, nad padesáti je sezóna v plném proudu.
lv_color_t forecastPollenColor(float value) {
  if (redNightVisualEnabled()) return COLOR_ERROR;
  if (std::isnan(value)) return COLOR_MUTED;
  if (value < 1.0f) return COLOR_MUTED;
  if (value < 20.0f) return COLOR_AIR;
  if (value < 50.0f) return lv_color_make(255, 213, 79);
  if (value < 200.0f) return COLOR_ROOM;
  return COLOR_ERROR;
}

// Recolor značka LVGL: "#RRGGBB text#". Skládá se ručně, protože barvy jsou
// lv_color_t a v 16bitovém režimu se z nich musí složky vytáhnout zpátky.
void forecastAppendColorTag(char *destination, size_t capacity,
                            lv_color_t color) {
  const uint32_t rgb = lv_color_to32(color);
  snprintf(destination, capacity, "#%02X%02X%02X ",
           static_cast<unsigned>((rgb >> 16) & 0xFF),
           static_cast<unsigned>((rgb >> 8) & 0xFF),
           static_cast<unsigned>(rgb & 0xFF));
}

// Hodnota s jednotkou v jednom popisku. Jednotka je vždycky tlumená, aby
// z řádku vystoupilo číslo; prázdná hodnota se nekreslí vůbec.
void forecastSetValue(lv_obj_t *label, const char *value, const char *unit,
                      lv_color_t color) {
  if (label == nullptr) return;
  if (value == nullptr || value[0] == '\0') {
    lv_label_set_text(label, "");
    return;
  }
  setTextColor(label, color);
  if (unit == nullptr || unit[0] == '\0') {
    lv_label_set_text(label, value);
    return;
  }
  char tag[10];
  forecastAppendColorTag(tag, sizeof(tag), forecastMutedColor());
  char text[48];
  snprintf(text, sizeof(text), "%s %s%s#", value, tag, unit);
  lv_label_set_text(label, text);
}

// Zaokrouhlená hodnota, nebo pomlčky, když ji odpověď nenesla.
void forecastRoundedValue(char *destination, size_t capacity, float value) {
  if (std::isnan(value)) {
    snprintf(destination, capacity, "--");
    return;
  }
  snprintf(destination, capacity, "%d", static_cast<int>(std::lround(value)));
}

// Zkratka dne v týdnu. Dvě písmena drží sloupec úzký a v obou jazycích se
// v nich den pozná. Česky velkými písmeny, protože z háčků a čárek mají
// dashboardové fonty jen ty nad velkými - "Pá" by skončilo čtverečkem.
const char *forecastWeekdayName(int weekday) {
  static const char *const CZECH[] = {"NE", "PO", "ÚT", "ST",
                                      "ČT", "PÁ", "SO"};
  static const char *const ENGLISH[] = {"Su", "Mo", "Tu", "We",
                                        "Th", "Fr", "Sa"};
  if (weekday < 0 || weekday > 6) return "";
  return englishLanguage() ? ENGLISH[weekday] : CZECH[weekday];
}

// Řádky kreslí clock_czech_16, ne clock_czech_18: osmnáctka nemá stupeň ani
// mikro, takže by z "°C" i z "µg/m³" byly prázdné čtverečky.
lv_obj_t *createForecastValueLabel(int width) {
  lv_obj_t *label = makeLabel(forecastPage, &clock_czech_16, COLOR_TEXT);
  lv_label_set_recolor(label, true);
  lv_obj_set_width(label, width);
  lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_RIGHT, 0);
  lv_label_set_text(label, "");
  return label;
}

void createForecastRow(ForecastRow &row) {
  row.label = makeLabel(forecastPage, &clock_czech_16, COLOR_MUTED);
  lv_obj_set_width(row.label, FORECAST_LABEL_WIDTH);
  lv_obj_set_style_text_align(row.label, LV_TEXT_ALIGN_LEFT, 0);
  lv_label_set_text(row.label, "");

  row.icon = lv_obj_create(forecastPage);
  lv_obj_remove_style_all(row.icon);
  lv_obj_set_size(row.icon, FORECAST_ICON_SIZE, FORECAST_ICON_SIZE);
  lv_obj_clear_flag(row.icon, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_event_cb(row.icon, drawForecastIcon, LV_EVENT_DRAW_MAIN,
                      &row.iconState);
  lv_obj_add_flag(row.icon, LV_OBJ_FLAG_HIDDEN);

  row.temperature = createForecastValueLabel(FORECAST_TEMPERATURE_WIDTH);
  row.precipitation = createForecastValueLabel(FORECAST_PRECIPITATION_WIDTH);
  row.wind = createForecastValueLabel(FORECAST_WIND_WIDTH);
}

void layoutForecastRow(const ForecastRow &row, int y) {
  alignCenter(row.label, FORECAST_LABEL_X, y);
  alignCenter(row.icon, FORECAST_ICON_X, y);
  alignCenter(row.temperature, FORECAST_TEMPERATURE_X, y);
  alignCenter(row.precipitation, FORECAST_PRECIPITATION_X, y);
  alignCenter(row.wind, FORECAST_WIND_X, y);
}

void setForecastRowVisible(const ForecastRow &row, bool visible) {
  setObjectVisible(row.label, visible);
  setObjectVisible(row.temperature, visible);
  setObjectVisible(row.precipitation, visible);
  setObjectVisible(row.wind, visible);
  if (!visible) lv_obj_add_flag(row.icon, LV_OBJ_FLAG_HIDDEN);
}

// Dělicí čára mezi posledním dnem a kvalitou ovzduší.
int forecastDividerY() {
  const int lastDay =
      weatherForecastDayRowY(static_cast<uint8_t>(FORECAST_MAX_ROWS - 1)) +
      FORECAST_DAY_ROW_HEIGHT / 2;
  const int firstAir = FORECAST_AIR_TOP_Y - FORECAST_AIR_LINE_HEIGHT / 2;
  return (lastDay + firstAir) / 2;
}

void layoutForecastPage() {
  if (forecastPage == nullptr) return;
  if (forecastChart != nullptr) {
    lv_obj_set_size(forecastChart, FORECAST_CHART_WIDTH,
                    WEATHER_FORECAST_CHART_BOTTOM_Y -
                        WEATHER_FORECAST_CHART_TOP_Y);
    alignCenter(forecastChart, 0,
                (WEATHER_FORECAST_CHART_TOP_Y +
                 WEATHER_FORECAST_CHART_BOTTOM_Y) /
                    2);
  }
  for (size_t index = 0; index < FORECAST_MAX_ROWS; ++index)
    layoutForecastRow(forecastRows[index],
                      weatherForecastDayRowY(static_cast<uint8_t>(index)));
  const int dividerY = forecastDividerY();
  lv_obj_set_width(forecastDivider,
                   forecastChordWidth(dividerY, FORECAST_DIVIDER_INSET));
  alignCenter(forecastDivider, 0, dividerY);
  for (int line = 0; line < FORECAST_AIR_LINE_COUNT; ++line) {
    alignCenter(forecastAirLabels[line], 0,
                FORECAST_AIR_TOP_Y + line * FORECAST_AIR_LINE_HEIGHT);
  }
}

// --- Graf příštích hodin ---------------------------------------------------
// Stejný obsah jako graf "Další hodiny" na nástěnce, zmenšený na kruh:
// teplota čarou obarvenou podle teplotní škály, srážky sloupci odspodu, noc
// tmavším pozadím a zkratky dnů nahoře. Současný čas ukazuje čárkovaná čára
// s tečkou a teplotou.
// Popisky jen u maxima, minima a nejdeštivější hodiny, jinak by se slily.

// Místní hodina dané hodiny předpovědi, nebo -1.
int forecastLocalHour(const WeatherForecastHour &hour, struct tm *local) {
  const time_t stamp = static_cast<time_t>(hour.time);
  struct tm parts;
  if (localtime_r(&stamp, &parts) == nullptr) return -1;
  if (local != nullptr) *local = parts;
  return parts.tm_hour;
}

float forecastChartColumnWidth(size_t count) {
  return count == 0 ? 0.0f
                    : static_cast<float>(FORECAST_CHART_PLOT_WIDTH) /
                          static_cast<float>(count);
}

// Hodiny s popiskem a ikonou: ty, jejichž místní hodina je násobkem kroku,
// takže popisky padnou na 0, 3, 6 ... a nepřeskakují s každou novou hodinou.
bool forecastChartLabelled(const WeatherForecastHour &hour, int step) {
  const int localHour = forecastLocalHour(hour, nullptr);
  return localHour >= 0 && localHour % step == 0;
}

void forecastChartFill(lv_draw_ctx_t *context, int x1, int y1, int x2, int y2,
                       lv_color_t color, lv_opa_t opacity = LV_OPA_COVER,
                       lv_coord_t radius = 0) {
  if (x2 < x1 || y2 < y1) return;
  lv_draw_rect_dsc_t descriptor;
  lv_draw_rect_dsc_init(&descriptor);
  descriptor.bg_color = color;
  descriptor.bg_opa = opacity;
  descriptor.radius = radius;
  const lv_area_t area = {static_cast<lv_coord_t>(x1),
                          static_cast<lv_coord_t>(y1),
                          static_cast<lv_coord_t>(x2),
                          static_cast<lv_coord_t>(y2)};
  lv_draw_rect(context, &descriptor, &area);
}

// Leží obdélník (souřadnice od středu displeje) celý uvnitř kruhu?
bool forecastChartInsideCircle(int x1, int y1, int x2, int y2) {
  const int x = std::max(std::abs(x1), std::abs(x2));
  const int y = std::max(std::abs(y1), std::abs(y2));
  return x * x + y * y <=
         FORECAST_CHART_SAFE_RADIUS * FORECAST_CHART_SAFE_RADIUS;
}

// Písma grafu předpovědi. Široký graf 7" displeje si je při kreslení
// přepne na větší.
const lv_font_t *forecastChartSmallFont = &clock_czech_14;
const lv_font_t *forecastChartLabelFont = &clock_czech_16;

// Text vystředěný na `centerX`, ale nikdy přes okraj grafu. `top` je horní
// hrana textu. S `insideCircle` se text, který by vyjel z kruhu, nenakreslí.
void forecastChartText(lv_draw_ctx_t *context, const lv_area_t &bounds,
                       const char *text, const lv_font_t *font,
                       lv_color_t color, int centerX, int top,
                       bool insideCircle = false) {
  lv_point_t size;
  lv_txt_get_size(&size, text, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
  int x1 = centerX - size.x / 2;
  if (x1 + size.x - 1 > bounds.x2) x1 = bounds.x2 - size.x + 1;
  if (x1 < bounds.x1) x1 = bounds.x1;
  // Kruh ořezává jen graf v plné kulaté šířce, ne široký graf 7".
  if (insideCircle && lv_area_get_width(&bounds) == FORECAST_CHART_WIDTH) {
    // Střed displeje leží uprostřed šířky grafu a WEATHER_FORECAST_CHART_TOP_Y
    // nad jeho horní hranou.
    const int centerScreenX = bounds.x1 + FORECAST_CHART_WIDTH / 2;
    const int centerScreenY = bounds.y1 - WEATHER_FORECAST_CHART_TOP_Y;
    if (!forecastChartInsideCircle(
            x1 - centerScreenX, top - centerScreenY,
            x1 + size.x - 1 - centerScreenX,
            top + size.y - 1 - centerScreenY))
      return;
  }
  lv_draw_label_dsc_t descriptor;
  lv_draw_label_dsc_init(&descriptor);
  descriptor.font = font;
  descriptor.color = color;
  const lv_area_t area = {static_cast<lv_coord_t>(x1),
                          static_cast<lv_coord_t>(top),
                          static_cast<lv_coord_t>(x1 + size.x - 1),
                          static_cast<lv_coord_t>(top + size.y - 1)};
  lv_draw_label(context, &descriptor, &area, text, nullptr);
}

// Hodiny, které graf kreslí: předpověď se stahuje jen jednou za čas, takže
// se z ní vynechají ty starší než WEATHER_FORECAST_PAST_HOURS před současnou
// hodinou. Uplynulý kus grafu tak zůstává stejně dlouhý.
void forecastChartHours(const WeatherForecastData &data,
                        const WeatherForecastHour *&hours, size_t &count) {
  hours = data.hours;
  count = data.hourCount;
  const time_t now = time(nullptr);
  if (now < 1700000000) return;
  const int64_t cutoff =
      static_cast<int64_t>(now) - static_cast<int64_t>(now % 3600) -
      static_cast<int64_t>(WEATHER_FORECAST_PAST_HOURS) * 3600;
  while (count > 1 && hours[0].time < cutoff) {
    ++hours;
    --count;
  }
  // Graf "dnes" je vždycky jen 24 hodin dopředu; 7" stahuje víc pro zítřek.
  if (count > WEATHER_FORECAST_CHART_HOURS) count = WEATHER_FORECAST_CHART_HOURS;
}

// Hodiny za grafem "dnes" (7", stránka zítřka): od jeho poslední hodiny dál,
// aby čára navazovala.
bool forecastNextHours(const WeatherForecastData &data,
                       const WeatherForecastHour *&hours, size_t &count) {
  const WeatherForecastHour *today = nullptr;
  size_t todayCount = 0;
  forecastChartHours(data, today, todayCount);
  if (today == nullptr || todayCount < WEATHER_FORECAST_CHART_HOURS) return false;
  hours = today + todayCount - 1;
  const size_t remaining = static_cast<size_t>(data.hours + data.hourCount - hours);
  count = std::min<size_t>(remaining, 25);
  return count >= 2;
}

// Co graf právě kreslí: předpověď, nebo na stránce minulosti naměřených
// 24 hodin. Vrací false, když nemá co.
bool forecastChartView(const WeatherForecastHour *&hours, size_t &count,
                       bool &historyMode) {
  historyMode = forecastPageIndex == FORECAST_PAGE_HISTORY;
  if (historyMode) {
    if (!forecastHistoryAvailable || forecastHistory == nullptr) return false;
    hours = forecastHistory->hours;
    count = forecastHistory->hourCount;
    return count > 0;
  }
  if (!forecastDisplayedAvailable || forecastDisplayed == nullptr) return false;
  if (forecastPageIndex == FORECAST_PAGE_NEXT)
    return forecastNextHours(*forecastDisplayed, hours, count);
  forecastChartHours(*forecastDisplayed, hours, count);
  return count > 0;
}

void drawForecastChart(lv_event_t *event) {
  if (lv_event_get_code(event) != LV_EVENT_DRAW_MAIN) return;
  const WeatherForecastHour *hours = nullptr;
  size_t count = 0;
  bool historyMode = false;
  if (!forecastChartView(hours, count, historyMode)) return;
  lv_draw_ctx_t *context = lv_event_get_draw_ctx(event);
  lv_area_t bounds;
  lv_obj_get_coords(lv_event_get_target(event), &bounds);

  const bool redNight = redNightVisualEnabled();
  const lv_color_t muted = forecastMutedColor();
  const lv_color_t rainColor = redNight ? COLOR_ERROR : COLOR_OUTSIDE;
  const lv_color_t nightColor =
      redNight ? lv_color_make(36, 0, 0) : lv_color_make(22, 27, 38);
  // Sloupce podle skutečné šířky grafu: kulatý má FORECAST_CHART_WIDTH,
  // široký na 7" celou obrazovku.
  const int plotWidth = lv_area_get_width(&bounds) - FORECAST_CHART_AXIS_WIDTH;
  const float columnWidth =
      count == 0 ? 0.0f : static_cast<float>(plotWidth) / static_cast<float>(count);
  const int plotLeft = bounds.x1 + FORECAST_CHART_AXIS_WIDTH;
  const auto columnLeft = [&](size_t index) {
    return plotLeft +
           static_cast<int>(lroundf(static_cast<float>(index) * columnWidth));
  };
  const auto columnCenter = [&](size_t index) {
    return static_cast<float>(plotLeft) +
           (static_cast<float>(index) + 0.5f) * columnWidth;
  };
  const int plotTop = bounds.y1 + FORECAST_CHART_ICON_BAND;
  const int plotBottom = bounds.y2 - FORECAST_CHART_BOTTOM_BAND;
  if (plotBottom - plotTop < 2 * FORECAST_CHART_LABEL_ROOM) return;

  // Noc. Sousední noční hodiny splývají v jeden pruh.
  for (size_t index = 0; index < count; ++index) {
    if (hours[index].isDay) continue;
    forecastChartFill(context, columnLeft(index), plotTop,
                      columnLeft(index + 1) - 1, plotBottom, nightColor);
  }

  // Teď: poloha mezi hodinami podle aktuálního času (0 = první hodina
  // grafu). Vlevo od ní graf ukazuje naměřenou teplotu, vpravo předpověď.
  // Graf minulosti celý leží před "teď" a značku nemá.
  float nowPosition = 0.0f;
  const time_t nowTime = time(nullptr);
  // Zítřek (7") celý leží po "teď" a značku nemá stejně jako minulost.
  const bool nowKnown =
      !historyMode && forecastPageIndex != FORECAST_PAGE_NEXT && nowTime > 1700000000 &&
      weatherForecastChartNowPosition(hours, count,
                                      static_cast<int64_t>(nowTime),
                                      nowPosition);
  const size_t firstFuture =
      nowKnown ? static_cast<size_t>(nowPosition) : 0;
  const auto timePosition = [&](int64_t time) {
    return static_cast<float>(time - hours[0].time) / 3600.0f;
  };
  // Naměřená teplota ze serveru: body čáry od začátku grafu do "teď", na
  // stránce minulosti všechny.
  const WeatherHistoryData *history =
      forecastHistoryAvailable ? forecastHistory : nullptr;
  size_t lineFirst = 0;
  size_t lineEnd = 0;
  if (history != nullptr && (historyMode || nowKnown)) {
    const int64_t until = historyMode ? INT64_MAX : static_cast<int64_t>(nowTime);
    for (size_t index = 0; index < history->lineCount; ++index) {
      const int64_t time =
          history->lineStart + static_cast<int64_t>(index) * history->lineStep;
      if (time < hours[0].time) {
        lineFirst = index + 1;
        continue;
      }
      if (time > until) break;
      lineEnd = index + 1;
    }
  }
  const auto lineTime = [&](size_t index) {
    return history->lineStart + static_cast<int64_t>(index) * history->lineStep;
  };
  float measuredNow = NAN;
  float measuredStartPosition = NAN;
  float measuredStartValue = NAN;
  for (size_t index = lineFirst; index < lineEnd; ++index) {
    const float value = history->line[index];
    if (std::isnan(value)) continue;
    if (std::isnan(measuredStartPosition)) {
      measuredStartPosition = timePosition(lineTime(index));
      measuredStartValue = value;
    }
    measuredNow = value;
  }
  const bool measuredShown = !std::isnan(measuredStartPosition);
  // Teplota "teď": ta ze stavového řádku nahoře, aby se tečka s ním nikdy
  // nerozcházela; bez ní poslední naměřená.
  const float nowMeasured = !std::isnan(currentValues.outsideTemperatureC)
                                ? currentValues.outsideTemperatureC
                                : measuredNow;
  // Bod před začátkem grafu dovolí začít naměřenou čáru přímo na jeho levém
  // okraji: první měření v grafu přijde klidně až pár minut po celé hodině.
  if (measuredShown && measuredStartPosition > 0.0f) {
    const float edge = weatherHistoryLineAt(*history, hours[0].time);
    if (!std::isnan(edge)) {
      measuredStartPosition = 0.0f;
      measuredStartValue = edge;
    }
  }
  // Model kreslí uplynulé hodiny jen tam, kam měření nesahá.
  const float modelPastEnd =
      measuredShown ? std::min(nowPosition, measuredStartPosition)
                    : nowPosition;

  WeatherForecastChartRange range =
      weatherForecastChartRange(hours, count, firstFuture);
  weatherForecastChartExtendAxis(range, measuredStartValue);
  if (nowKnown) weatherForecastChartExtendAxis(range, nowMeasured);
  for (size_t index = lineFirst; index < lineEnd; ++index)
    weatherForecastChartExtendAxis(range, history->line[index]);
  if (!historyMode)
    for (size_t index = 0; index < firstFuture && index < count; ++index)
      if (static_cast<float>(index) < modelPastEnd)
        weatherForecastChartExtendAxis(range, hours[index].temperatureC);
  const float lineTop = static_cast<float>(plotTop + FORECAST_CHART_LABEL_ROOM);
  const float lineBottom =
      static_cast<float>(plotBottom - FORECAST_CHART_LABEL_ROOM);

  // Teplotní osa: vodorovné čáry po 1, 2, 5 nebo 10 stupních a popisky
  // vlevo od nich, jako na nástěnce.
  if (range.lowIndex >= 0) {
    const int step = weatherForecastChartGridStep(
        range.axisLowC, range.axisHighC, FORECAST_CHART_GRID_LINES);
    const lv_color_t gridColor =
        redNight ? lv_color_make(70, 0, 0) : lv_color_make(48, 56, 72);
    const int lineHeight = lv_font_get_line_height(forecastChartSmallFont);
    char label[12];
    for (int value =
             static_cast<int>(ceilf(range.axisLowC / step)) * step;
         value <= range.axisHighC; value += step) {
      const int y = static_cast<int>(lroundf(weatherForecastChartTemperatureY(
          range, static_cast<float>(value), lineTop, lineBottom)));
      forecastChartFill(context, plotLeft, y, bounds.x2, y, gridColor);
      snprintf(label, sizeof(label), "%d°", value);
      lv_point_t size;
      lv_txt_get_size(&size, label, forecastChartSmallFont, 0, 0, LV_COORD_MAX,
                      LV_TEXT_FLAG_NONE);
      forecastChartText(context, bounds, label, forecastChartSmallFont, muted,
                        plotLeft - 4 - size.x / 2, y - lineHeight / 2);
    }
  }

  // Zkratky dnů: ten, do kterého graf začíná, vlevo nahoře, a každý další od
  // své půlnoci. Půlnoc sama čáru nemá, čárkovaná je jen značka současného
  // času.
  for (size_t index = 0; index < count; ++index) {
    struct tm local;
    const int localHour = forecastLocalHour(hours[index], &local);
    if (localHour < 0 || (index > 0 && localHour != 0)) continue;
    const char *weekday = forecastWeekdayName(local.tm_wday);
    lv_point_t size;
    lv_txt_get_size(&size, weekday, forecastChartSmallFont, 0, 0, LV_COORD_MAX,
                    LV_TEXT_FLAG_NONE);
    const int left = index == 0 ? plotLeft : columnLeft(index);
    forecastChartText(context, bounds, weekday, forecastChartSmallFont, muted,
                      left + 4 + size.x / 2, plotTop + 2);
  }

  // Srážky odspodu. Sloupec je o pixel užší z každé strany, aby se sousední
  // hodiny nesplétly v jeden blok.
  const int rainHeight =
      (plotBottom - plotTop) * FORECAST_CHART_RAIN_SHARE_PERCENT / 100;
  for (size_t index = 0; index < count; ++index) {
    const int height = weatherForecastChartRainHeight(
        range, hours[index].precipitationMm, rainHeight);
    if (height == 0) continue;
    int left = columnLeft(index) + 1;
    int right = columnLeft(index + 1) - 2;
    if (right < left + 1) right = left + 1;
    forecastChartFill(context, left, plotBottom - height + 1, right,
                      plotBottom, rainColor, LV_OPA_COVER, 2);
  }

  // Teplota. Každý úsek má barvu podle průměru svých dvou hodin, stejně jako
  // hodnoty v denních řádcích.
  const auto temperatureY = [&](size_t index) {
    return weatherForecastChartTemperatureY(
        range, hours[index].temperatureC, lineTop, lineBottom);
  };
  const auto positionX = [&](float position) {
    return static_cast<float>(plotLeft) + (position + 0.5f) * columnWidth;
  };
  const auto drawSegment = [&](float x1, float y1, float x2, float y2,
                               lv_color_t color, lv_opa_t opacity) {
    lv_draw_line_dsc_t line;
    lv_draw_line_dsc_init(&line);
    line.color = color;
    line.opa = opacity;
    line.width = 3;
    line.round_start = true;
    line.round_end = true;
    const lv_point_t from = {static_cast<lv_coord_t>(lroundf(x1)),
                             static_cast<lv_coord_t>(lroundf(y1))};
    const lv_point_t to = {static_cast<lv_coord_t>(lroundf(x2)),
                           static_cast<lv_coord_t>(lroundf(y2))};
    lv_draw_line(context, &line, &from, &to);
  };
  const auto valueY = [&](float value) {
    return weatherForecastChartTemperatureY(range, value, lineTop, lineBottom);
  };
  // Čára předpovědi mezi polohami `from` a `to` (zlomky hodin). Každý úsek má
  // barvu podle průměru svých dvou hodin, stejně jako denní řádky.
  const auto drawForecastSpan = [&](float from, float to, lv_opa_t opacity) {
    for (size_t index = 0; index + 1 < count; ++index) {
      const float start = std::max(from, static_cast<float>(index));
      const float end = std::min(to, static_cast<float>(index + 1));
      if (end <= start) continue;
      const float first = hours[index].temperatureC;
      const float second = hours[index + 1].temperatureC;
      if (std::isnan(first) || std::isnan(second)) continue;
      const float a = first + (second - first) * (start - index);
      const float b = first + (second - first) * (end - index);
      drawSegment(positionX(start), valueY(a), positionX(end), valueY(b),
                  forecastTemperatureColor((first + second) / 2.0f), opacity);
    }
  };
  const float lastPosition = static_cast<float>(count - 1);
  if (historyMode) {
    // Minulost kreslí jen naměřenou čáru níž.
  } else if (!nowKnown) {
    drawForecastSpan(0.0f, lastPosition, LV_OPA_COVER);
  } else {
    // Uplynulý kus modelu jen tam, kam nesahá měření, a tlumeně.
    drawForecastSpan(0.0f, modelPastEnd, LV_OPA_40);
    drawForecastSpan(nowPosition, lastPosition, LV_OPA_COVER);
  }

  // Naměřená teplota. V grafu předpovědi až do "teď", tlumená jako všechno
  // uplynulé, ale výraznější než model, protože tohle se opravdu stalo; na
  // stránce minulosti naplno. Mezera v měření čáru přeruší.
  if (measuredShown) {
    const lv_opa_t opacity = historyMode ? LV_OPA_COVER : LV_OPA_70;
    float previousX = positionX(measuredStartPosition);
    float previousValue = measuredStartValue;
    const auto measuredStep = [&](float x, float value) {
      if (!std::isnan(previousValue))
        drawSegment(previousX, valueY(previousValue), x, valueY(value),
                    forecastTemperatureColor((previousValue + value) / 2.0f),
                    opacity);
      previousX = x;
      previousValue = value;
    };
    for (size_t index = lineFirst; index < lineEnd; ++index) {
      const float value = history->line[index];
      const float x = positionX(timePosition(lineTime(index)));
      if (std::isnan(value)) {
        previousValue = NAN;
        continue;
      }
      if (x < positionX(measuredStartPosition)) continue;
      measuredStep(x, value);
    }
    if (nowKnown && !std::isnan(nowMeasured))
      measuredStep(positionX(nowPosition), nowMeasured);
  }

  // Stránka minulosti říká, že je naměřená, ne předpovězená.
  if (historyMode) {
    const char *title = englishLanguage() ? "MEASURED" : "NAMĚŘENO";
    lv_point_t size;
    lv_txt_get_size(&size, title, forecastChartSmallFont, 0, 0, LV_COORD_MAX,
                    LV_TEXT_FLAG_NONE);
    forecastChartText(context, bounds, title, forecastChartSmallFont, muted,
                      bounds.x2 - 4 - size.x / 2, plotTop + 2);
  }

  // Čárkovaná svislá čára v aktuálním čase a na ní tečka s teplotou, která
  // platí právě teď: ze stavového řádku, a bez něj podle předpovědi.
  if (nowKnown) {
    const int x = static_cast<int>(lroundf(positionX(nowPosition)));
    lv_draw_line_dsc_t line;
    lv_draw_line_dsc_init(&line);
    line.color = redNight ? COLOR_ERROR : COLOR_TEXT;
    line.opa = LV_OPA_60;
    line.width = 1;
    line.dash_width = 3;
    line.dash_gap = 3;
    const lv_point_t from = {static_cast<lv_coord_t>(x),
                             static_cast<lv_coord_t>(plotTop)};
    const lv_point_t to = {static_cast<lv_coord_t>(x),
                           static_cast<lv_coord_t>(plotBottom)};
    lv_draw_line(context, &line, &from, &to);
    const float nowTemperature =
        !std::isnan(nowMeasured)
            ? nowMeasured
            : weatherForecastChartTemperatureAt(hours, count, nowPosition);
    if (!std::isnan(nowTemperature)) {
      const int y = static_cast<int>(lroundf(valueY(nowTemperature)));
      const lv_color_t color = forecastTemperatureColor(nowTemperature);
      forecastChartFill(context, x - 6, y - 6, x + 6, y + 6,
                        COLOR_BACKGROUND, LV_OPA_COVER, LV_RADIUS_CIRCLE);
      forecastChartFill(context, x - 4, y - 4, x + 4, y + 4, color,
                        LV_OPA_COVER, LV_RADIUS_CIRCLE);
      char nowText[12];
      snprintf(nowText, sizeof(nowText), "%d°",
               static_cast<int>(std::lround(nowTemperature)));
      lv_point_t size;
      lv_txt_get_size(&size, nowText, forecastChartLabelFont, 0, 0, LV_COORD_MAX,
                      LV_TEXT_FLAG_NONE);
      forecastChartText(context, bounds, nowText, forecastChartLabelFont, color,
                        x + 8 + size.x / 2,
                        y - 8 - lv_font_get_line_height(forecastChartLabelFont));
    }
  }

  // Maximum nad čarou, minimum pod ní. Při stejné teplotě po celý den
  // stačí jeden popisek.
  char text[16];
  const int labelHeight = lv_font_get_line_height(forecastChartLabelFont);
  if (range.highIndex >= 0) {
    const WeatherForecastHour &high = hours[range.highIndex];
    snprintf(text, sizeof(text), "%d°",
             static_cast<int>(std::lround(high.temperatureC)));
    forecastChartText(
        context, bounds, text, forecastChartLabelFont,
        forecastTemperatureColor(high.temperatureC),
        static_cast<int>(lroundf(columnCenter(range.highIndex))),
        static_cast<int>(lroundf(temperatureY(range.highIndex))) - 4 -
            labelHeight);
  }
  if (range.lowIndex >= 0 &&
      std::lround(hours[range.lowIndex].temperatureC) !=
          std::lround(hours[range.highIndex].temperatureC)) {
    const WeatherForecastHour &low = hours[range.lowIndex];
    snprintf(text, sizeof(text), "%d°",
             static_cast<int>(std::lround(low.temperatureC)));
    forecastChartText(context, bounds, text, forecastChartLabelFont,
                      forecastTemperatureColor(low.temperatureC),
                      static_cast<int>(lroundf(columnCenter(range.lowIndex))),
                      static_cast<int>(lroundf(temperatureY(range.lowIndex))) +
                          4);
  }

  // Nejdeštivější hodina dostane úhrn nad svůj sloupec.
  if (range.wettestIndex >= 0) {
    const float rain = hours[range.wettestIndex].precipitationMm;
    snprintf(text, sizeof(text), "%.1f mm", rain);
    const int height =
        weatherForecastChartRainHeight(range, rain, rainHeight);
    forecastChartText(
        context, bounds, text, forecastChartSmallFont, rainColor,
        static_cast<int>(lroundf(columnCenter(range.wettestIndex))),
        plotBottom - height - 2 - lv_font_get_line_height(forecastChartSmallFont));
  }

  // Pod grafem hodiny a pod nimi rychlost větru ve stejných sloupcích,
  // obarvená podle Beaufortovy stupnice jako v denních řádcích.
  const int step =
      weatherForecastChartLabelStep(columnWidth, FORECAST_CHART_LABEL_SPACING);
  const int hourTop = plotBottom + 2;
  const int windTop = hourTop + FORECAST_CHART_TEXT_LINE;
  for (size_t index = 0; index < count; ++index) {
    const WeatherForecastHour &hour = hours[index];
    if (!forecastChartLabelled(hour, step)) continue;
    const int x = static_cast<int>(lroundf(columnCenter(index)));
    snprintf(text, sizeof(text), "%02d", forecastLocalHour(hour, nullptr));
    forecastChartText(context, bounds, text, forecastChartLabelFont, muted, x,
                      hourTop, true);
    if (std::isnan(hour.windKmh)) continue;
    snprintf(text, sizeof(text), "%d",
             static_cast<int>(std::lround(hour.windKmh)));
    const lv_color_t windColor = forecastWindColor(hour.windKmh);
    forecastChartText(context, bounds, text, forecastChartLabelFont,
                      windColor.full == COLOR_MUTED.full ? COLOR_TEXT
                                                         : windColor,
                      x, windTop, true);
  }
  forecastChartText(context, bounds,
                    englishLanguage() ? "wind km/h" : "vítr km/h",
                    forecastChartSmallFont, muted,
                    (plotLeft + bounds.x2) / 2,
                    windTop + FORECAST_CHART_TEXT_LINE);
}

// Ikony nad hodinami s popiskem. Leží na stránce, ne v grafu, takže se jejich
// poloha počítá od středu displeje jako u ostatních objektů.
void updateForecastChartIcons(bool show) {
  size_t used = 0;
  const WeatherForecastHour *hours = nullptr;
  size_t count = 0;
  bool historyMode = false;
  if (show && forecastChartView(hours, count, historyMode)) {
    const float columnWidth = forecastChartColumnWidth(count);
    const int step = weatherForecastChartLabelStep(
        columnWidth, FORECAST_CHART_LABEL_SPACING);
    const int y = WEATHER_FORECAST_CHART_TOP_Y + FORECAST_ICON_SIZE / 2;
    const bool redNight = redNightVisualEnabled();
    for (size_t index = 0;
         index < count && used < FORECAST_CHART_MAX_ICONS; ++index) {
      const WeatherForecastHour &hour = hours[index];
      // Server v noci kód neurčí; ikona pak chybí, ne lže.
      if (!forecastChartLabelled(hour, step) || hour.weatherCode < 0) continue;
      const int x = static_cast<int>(lroundf(
          -FORECAST_CHART_WIDTH / 2.0f + FORECAST_CHART_AXIS_WIDTH +
          (static_cast<float>(index) + 0.5f) * columnWidth));
      const int half = FORECAST_ICON_SIZE / 2;
      if (!forecastChartInsideCircle(x - half, y - half, x + half, y + half))
        continue;
      forecastChartIconStates[used] = {hour.weatherCode, hour.isDay, redNight};
      lv_obj_t *icon = forecastChartIcons[used];
      alignCenter(icon, x, y);
      lv_obj_clear_flag(icon, LV_OBJ_FLAG_HIDDEN);
      lv_obj_invalidate(icon);
      ++used;
    }
  }
  for (size_t index = used; index < FORECAST_CHART_MAX_ICONS; ++index)
    if (forecastChartIcons[index] != nullptr)
      lv_obj_add_flag(forecastChartIcons[index], LV_OBJ_FLAG_HIDDEN);
}

void createForecastPage(lv_obj_t *screen) {
  const ForecastPsramAllocations psramAllocations;
  forecastPage = lv_obj_create(screen);
  lv_obj_set_size(forecastPage, 480, 480);
  lv_obj_center(forecastPage);
  lv_obj_set_style_bg_color(forecastPage, COLOR_BACKGROUND, 0);
  lv_obj_set_style_bg_opa(forecastPage, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(forecastPage, 0, 0);
  lv_obj_set_style_pad_all(forecastPage, 0, 0);
  lv_obj_set_style_radius(forecastPage, 0, 0);
  lv_obj_clear_flag(forecastPage, LV_OBJ_FLAG_SCROLLABLE);

  forecastHeaderLabel = makeLabel(forecastPage, &clock_czech_20, COLOR_TEXT);
  lv_label_set_text(forecastHeaderLabel, "");
  alignCenter(forecastHeaderLabel, 0, STATUS_LINE_Y);

  forecastMessageLabel =
      makeLabel(forecastPage, &clock_czech_20, COLOR_OUTSIDE);
  lv_label_set_long_mode(forecastMessageLabel, LV_LABEL_LONG_WRAP);
  lv_obj_set_width(forecastMessageLabel, 340);
  lv_obj_set_style_text_align(forecastMessageLabel, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_text(forecastMessageLabel, "");
  alignCenter(forecastMessageLabel, 0, 0);
  lv_obj_add_flag(forecastMessageLabel, LV_OBJ_FLAG_HIDDEN);

  forecastDivider = makeDivider(forecastPage, 300, 1, 0, 0);
  lv_obj_add_flag(forecastDivider, LV_OBJ_FLAG_HIDDEN);

  // Graf se kreslí v draw události přímo do displeje, bez vlastního bufferu;
  // ikony nad ním jsou samostatné objekty jako v denních řádcích.
  forecastChart = lv_obj_create(forecastPage);
  lv_obj_remove_style_all(forecastChart);
  lv_obj_clear_flag(forecastChart,
                    LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_event_cb(forecastChart, drawForecastChart, LV_EVENT_DRAW_MAIN,
                      nullptr);
  lv_obj_add_flag(forecastChart, LV_OBJ_FLAG_HIDDEN);
  for (size_t index = 0; index < FORECAST_CHART_MAX_ICONS; ++index) {
    lv_obj_t *icon = lv_obj_create(forecastPage);
    lv_obj_remove_style_all(icon);
    lv_obj_set_size(icon, FORECAST_ICON_SIZE, FORECAST_ICON_SIZE);
    lv_obj_clear_flag(icon, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(icon, drawForecastIcon, LV_EVENT_DRAW_MAIN,
                        &forecastChartIconStates[index]);
    lv_obj_add_flag(icon, LV_OBJ_FLAG_HIDDEN);
    forecastChartIcons[index] = icon;
  }

  for (ForecastRow &row : forecastRows) createForecastRow(row);

  for (int line = 0; line < FORECAST_AIR_LINE_COUNT; ++line) {
    lv_obj_t *label = makeLabel(forecastPage, &clock_czech_20, COLOR_TEXT);
    lv_label_set_recolor(label, true);
    lv_label_set_text(label, "");
    forecastAirLabels[line] = label;
  }

  makeChildrenTapThrough(forecastPage);
  lv_obj_add_flag(forecastPage, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_flag(forecastPage, LV_OBJ_FLAG_HIDDEN);
}

// --- Slunce a Měsíc ---------------------------------------------------------
// Časy a fázi spočítá WaveshareHodiny.ino z polohy (Astronomy.h); stránka je
// jen naformátuje podle jazyka. Kotouč Měsíce se kreslí do vlastního bufferu
// v PSRAM jako u radaru, protože LVGL srpek nakreslit neumí.
constexpr int SKY_SUN_TITLE_Y = -150;
constexpr int SKY_SUN_CAPTION_Y = -124;
constexpr int SKY_SUN_TIME_Y = -98;
// Svítání a soumrak stojí bez popisku pod východem a západem, stejně velkým
// písmem jako časy Měsíce. Montserrat 24 měří 27 px, takže řádek délky dne
// musí o kus níž, aby se s ním nepotkal.
constexpr int SKY_TWILIGHT_Y = -64;
constexpr int SKY_DAY_LENGTH_Y = -38;
constexpr int SKY_MOON_TITLE_Y = -12;
constexpr int SKY_MOON_Y = 50;
constexpr int SKY_MOON_CAPTION_OFFSET = -22;
constexpr int SKY_MOON_TIME_OFFSET = 4;
constexpr int SKY_COLUMN_X = 92;
constexpr int SKY_MOON_COLUMN_X = 128;
constexpr int SKY_PHASE_NAME_Y = 114;
constexpr int SKY_ILLUMINATION_Y = 138;
constexpr int SKY_NEXT_PHASES_Y = 166;
constexpr int SKY_MOON_SIZE = 88;
// Písma clock_czech nemají středovou tečku, takže údaje odděluje mezera.
constexpr char SKY_SEPARATOR[] = "     ";
const lv_color_t COLOR_SUN = LV_COLOR_MAKE(255, 184, 67);
const lv_color_t COLOR_MOON = LV_COLOR_MAKE(214, 226, 240);
// Neosvětlená část kotouče: jen naznačená, ať je vidět celý Měsíc.
const lv_color_t COLOR_MOON_DARK = LV_COLOR_MAKE(44, 48, 56);
const lv_color_t COLOR_MOON_DARK_NIGHT = LV_COLOR_MAKE(60, 8, 8);

lv_obj_t *skyPage = nullptr;
lv_obj_t *skyHeaderLabel = nullptr;
lv_obj_t *skySunTitleLabel = nullptr;
lv_obj_t *skyMoonTitleLabel = nullptr;
lv_obj_t *skyCaptionLabels[4] = {};
lv_obj_t *skyTimeLabels[4] = {};
lv_obj_t *skyTwilightLabels[2] = {};
lv_obj_t *skyDayLengthLabel = nullptr;
lv_obj_t *skyPhaseNameLabel = nullptr;
lv_obj_t *skyIlluminationLabel = nullptr;
lv_obj_t *skyNextPhasesLabel = nullptr;
lv_obj_t *skyMoonCanvas = nullptr;
// Roste s každým přepočtem Slunce a Měsíce (sloupec družic na 7").
uint32_t skyRevision = 0;
uint16_t *skyMoonPixels = nullptr;
ClockSkyData skyData;
bool skyFeatureAvailable = false;

class SkyPsramAllocations {
 public:
  SkyPsramAllocations() { clockLvglPreferPsram(true); }
  ~SkyPsramAllocations() { clockLvglPreferPsram(false); }

  SkyPsramAllocations(const SkyPsramAllocations &) = delete;
  SkyPsramAllocations &operator=(const SkyPsramAllocations &) = delete;
};

uint16_t skyRgb565(lv_color_t color) {
  return static_cast<uint16_t>(lv_color_to16(color));
}

// Osvětlená část kotouče. Terminátor je elipsa: v každém řádku leží hranice
// světla na x = w * cos(2π·fáze), kde w je půlšířka kotouče v tom řádku.
// Dorůstající Měsíc svítí na severní polokouli zprava, couvající zleva;
// na jižní je to obráceně.
void renderSkyMoon() {
  if (skyMoonPixels == nullptr) return;
  const bool redNight = redNightVisualEnabled();
  const uint16_t lit = skyRgb565(redNight ? COLOR_ERROR : COLOR_MOON);
  const uint16_t dark =
      skyRgb565(redNight ? COLOR_MOON_DARK_NIGHT : COLOR_MOON_DARK);
  const uint16_t background = skyRgb565(COLOR_BACKGROUND);
  const float radius = SKY_MOON_SIZE / 2.0f - 1.0f;
  const float center = (SKY_MOON_SIZE - 1) / 2.0f;
  const float phase = skyData.valid ? skyData.moonPhase : 0.0f;
  const float terminator = cosf(phase * 2.0f * static_cast<float>(M_PI));
  const bool waxing = phase < 0.5f;
  for (int row = 0; row < SKY_MOON_SIZE; ++row) {
    const float y = row - center;
    const float halfWidthSquared = radius * radius - y * y;
    for (int column = 0; column < SKY_MOON_SIZE; ++column) {
      uint16_t &pixel = skyMoonPixels[row * SKY_MOON_SIZE + column];
      float x = column - center;
      if (halfWidthSquared < 0.0f || x * x > halfWidthSquared) {
        pixel = background;
        continue;
      }
      if (skyData.southernHemisphere) x = -x;
      const float boundary = sqrtf(halfWidthSquared) * terminator;
      const bool illuminated = waxing ? x >= boundary : x <= -boundary;
      pixel = illuminated ? lit : dark;
    }
  }
  if (skyMoonCanvas != nullptr) lv_obj_invalidate(skyMoonCanvas);
#if HODINY_BOARD_LCD7
  // Sloupec družic na 7" kreslí tentýž buffer; nová revize ho překreslí.
  ++skyRevision;
#endif
}

void formatSkyTime(int64_t epoch, char *text, size_t capacity) {
  if (epoch <= 0) {
    strlcpy(text, "--:--", capacity);
    return;
  }
  const time_t value = static_cast<time_t>(epoch);
  struct tm local;
  if (localtime_r(&value, &local) == nullptr) {
    strlcpy(text, "--:--", capacity);
    return;
  }
  snprintf(text, capacity, "%02d:%02d", local.tm_hour, local.tm_min);
}

void formatSkyDate(int64_t epoch, char *text, size_t capacity) {
  const time_t value = static_cast<time_t>(epoch);
  struct tm local;
  if (epoch <= 0 || localtime_r(&value, &local) == nullptr) {
    strlcpy(text, "--", capacity);
    return;
  }
  if (englishLanguage())
    snprintf(text, capacity, "%d/%d", local.tm_mon + 1, local.tm_mday);
  else
    snprintf(text, capacity, "%d. %d.", local.tm_mday, local.tm_mon + 1);
}

void updateSkyHeaderLabel() {
  if (skyHeaderLabel == nullptr) return;
  char text[48];
  const bool haveText = composeStatusLineText(text, sizeof(text));
  setObjectVisible(skyHeaderLabel, haveText);
  if (!haveText) return;
  setTextColor(skyHeaderLabel, statusLineColor());
  lv_label_set_text(skyHeaderLabel, text);
}

void applySkyColors() {
#if HODINY_BOARD_LCD7
  // Kotouč Měsíce pro sloupec družic i bez kulaté stránky (noční paleta).
  if (skyPage == nullptr) renderSkyMoon();
#endif
  if (skyPage == nullptr) return;
  const bool redNight = redNightVisualEnabled();
  const lv_color_t muted = redNight ? COLOR_ERROR : COLOR_MUTED;
  setTextColor(skySunTitleLabel, redNight ? COLOR_ERROR : COLOR_SUN);
  setTextColor(skyMoonTitleLabel, redNight ? COLOR_ERROR : COLOR_MOON);
  for (int index = 0; index < 4; ++index) {
    setTextColor(skyCaptionLabels[index], muted);
    setTextColor(skyTimeLabels[index],
                 redNight ? COLOR_ERROR : (index < 2 ? COLOR_SUN : COLOR_MOON));
  }
  setTextColor(skyTwilightLabels[0], muted);
  setTextColor(skyTwilightLabels[1], muted);
  setTextColor(skyDayLengthLabel, redNight ? COLOR_ERROR : COLOR_TEXT);
  setTextColor(skyPhaseNameLabel, redNight ? COLOR_ERROR : COLOR_TEXT);
  setTextColor(skyIlluminationLabel, muted);
  setTextColor(skyNextPhasesLabel, muted);
  updateSkyHeaderLabel();
  renderSkyMoon();
}

// Texty Slunce a Měsíce do modelu (SkyViewModel). Kulatá stránka z něj plní
// popisky, sloupec družic na 7" ho čte přímo.
void composeSkyModel() {
  SkyViewModel &model = viewModels().sky;
  const bool english = englishLanguage();
  const char *captions[4] = {english ? "rise" : "východ",
                             english ? "set" : "západ",
                             english ? "rise" : "východ",
                             skyData.valid && skyData.moonsetNextDay
                                 ? (english ? "set tomorrow" : "západ zítra")
                                 : (english ? "set" : "západ")};
  const int64_t times[4] = {skyData.sunrise, skyData.sunset, skyData.moonrise,
                            skyData.moonset};
  for (int index = 0; index < 4; ++index) {
    strlcpy(model.captions[index], captions[index], sizeof(model.captions[index]));
    formatSkyTime(skyData.valid ? times[index] : 0, model.times[index],
                  sizeof(model.times[index]));
  }

  // Občanské svítání a soumrak. Za polárním kruhem v létě soumrak nenastane;
  // tam se oba časy schovají.
  const bool haveTwilight =
      skyData.valid && (skyData.civilDawn > 0 || skyData.civilDusk > 0);
  const int64_t twilight[2] = {skyData.civilDawn, skyData.civilDusk};
  for (int index = 0; index < 2; ++index) {
    model.twilight[index][0] = '\0';
    if (haveTwilight)
      formatSkyTime(twilight[index], model.twilight[index],
                    sizeof(model.twilight[index]));
  }

  char text[64];
  if (!skyData.valid) {
    strlcpy(model.dayLength,
            english ? "Waiting for time sync" : "Čekám na čas ze sítě",
            sizeof(model.dayLength));
  } else if (skyData.sunrise <= 0 && skyData.sunset <= 0) {
    // Za polárním kruhem Slunce některé dny nevyjde nebo nezapadne.
    strlcpy(model.dayLength,
            skyData.sunUpAllDay ? (english ? "Polar day" : "Polární den")
                                : (english ? "Polar night" : "Polární noc"),
            sizeof(model.dayLength));
  } else {
    const int minutes = skyData.dayLengthMinutes;
    snprintf(model.dayLength, sizeof(model.dayLength),
             english ? "Day length %d h %02d min" : "Délka dne %d h %02d min",
             minutes / 60, minutes % 60);
  }

  static constexpr const char *CZECH_PHASES[8] = {
      "Nov",          "Dorůstající srpek", "První čtvrť", "Dorůstající Měsíc",
      "Úplněk",       "Couvající Měsíc",   "Poslední čtvrť", "Couvající srpek"};
  static constexpr const char *ENGLISH_PHASES[8] = {
      "New moon",  "Waxing crescent", "First quarter", "Waxing gibbous",
      "Full moon", "Waning gibbous",  "Last quarter",  "Waning crescent"};
  const uint8_t phaseIndex = astronomyMoonPhaseIndex(skyData.moonPhase);
  strlcpy(model.phaseName,
          !skyData.valid ? ""
          : english      ? ENGLISH_PHASES[phaseIndex]
                         : CZECH_PHASES[phaseIndex],
          sizeof(model.phaseName));
  if (skyData.valid) {
    snprintf(model.illumination, sizeof(model.illumination),
             english ? "%d %% illuminated" : "osvětleno %d %%",
             static_cast<int>(lroundf(skyData.moonIllumination)));
  } else {
    model.illumination[0] = '\0';
  }

  char fullMoon[12];
  char newMoon[12];
  formatSkyDate(skyData.nextFullMoon, fullMoon, sizeof(fullMoon));
  formatSkyDate(skyData.nextNewMoon, newMoon, sizeof(newMoon));
  // Bližší událost jde první, ať se čte v pořadí, v jakém přijdou.
  const bool fullFirst = skyData.nextFullMoon <= skyData.nextNewMoon;
  const char *fullName = english ? "full" : "úplněk";
  const char *newName = english ? "new" : "nov";
  const int64_t now = static_cast<int64_t>(time(nullptr));
  const int64_t closest = fullFirst ? skyData.nextFullMoon : skyData.nextNewMoon;
  const bool closeUp = closest > 0 &&
                       closest - now <= SKY_PHASE_BEFORE_SECONDS &&
                       now - closest <= SKY_PHASE_AFTER_SECONDS;
  if (skyData.valid && closeUp) {
    // Blízká fáze i s časem, ta druhá je daleko a jen by zabírala místo.
    const time_t value = static_cast<time_t>(closest);
    struct tm local;
    localtime_r(&value, &local);
    // Česky „ve“ před dvě, tři, čtyři, dvanáct až čtrnáct a dvacítkami.
    const int hour = local.tm_hour;
    const bool ve = (hour >= 2 && hour <= 4) || (hour >= 12 && hour <= 14) ||
                    hour >= 20;
    snprintf(text, sizeof(text), "%s %s %s %d:%02d",
             english ? (fullFirst ? "full moon" : "new moon")
                     : (fullFirst ? fullName : newName),
             fullFirst ? fullMoon : newMoon,
             english ? "at" : (ve ? "ve" : "v"), hour, local.tm_min);
  } else if (skyData.valid) {
    snprintf(text, sizeof(text), "%s %s%s%s %s",
             fullFirst ? fullName : newName, fullFirst ? fullMoon : newMoon,
             SKY_SEPARATOR,
             fullFirst ? newName : fullName, fullFirst ? newMoon : fullMoon);
  } else {
    text[0] = '\0';
  }
  strlcpy(model.nextPhases, text, sizeof(model.nextPhases));
  ++model.revision;
}

void updateSkyPage() {
  composeSkyModel();
  if (skyPage == nullptr) {
#if HODINY_BOARD_LCD7
    // 7" kulatou stránku nemá: sloupec družic čte model a kotouč Měsíce.
    renderSkyMoon();
#endif
    return;
  }
  const SkyViewModel &model = viewModels().sky;
  const bool english = englishLanguage();
  lv_label_set_text(skySunTitleLabel, english ? "SUN" : "SLUNCE");
  lv_label_set_text(skyMoonTitleLabel, english ? "MOON" : "MĚSÍC");
  for (int index = 0; index < 4; ++index) {
    lv_label_set_text(skyCaptionLabels[index], model.captions[index]);
    lv_label_set_text(skyTimeLabels[index], model.times[index]);
  }
  for (int index = 0; index < 2; ++index)
    lv_label_set_text(skyTwilightLabels[index], model.twilight[index]);
  lv_label_set_text(skyDayLengthLabel, model.dayLength);
  lv_label_set_text(skyPhaseNameLabel, model.phaseName);
  lv_label_set_text(skyIlluminationLabel, model.illumination);
  lv_label_set_text(skyNextPhasesLabel, model.nextPhases);
  applySkyColors();
}

// Buffer kotouče Měsíce (88 x 88 RGB565, 15 kB v PSRAM). Na 7" ho kreslí
// sloupec družic, kulatá stránka Slunce a Měsíc tam nevzniká.
void allocateSkyMoonPixels() {
  if (skyMoonPixels != nullptr) return;
  skyMoonPixels = static_cast<uint16_t *>(heap_caps_malloc(
      SKY_MOON_SIZE * SKY_MOON_SIZE * sizeof(uint16_t),
      MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
}

void createSkyPage(lv_obj_t *screen) {
  const SkyPsramAllocations psramAllocations;
  skyPage = lv_obj_create(screen);
  lv_obj_set_size(skyPage, 480, 480);
  lv_obj_center(skyPage);
  lv_obj_set_style_bg_color(skyPage, COLOR_BACKGROUND, 0);
  lv_obj_set_style_bg_opa(skyPage, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(skyPage, 0, 0);
  lv_obj_set_style_pad_all(skyPage, 0, 0);
  lv_obj_set_style_radius(skyPage, 0, 0);
  lv_obj_clear_flag(skyPage, LV_OBJ_FLAG_SCROLLABLE);

  skyHeaderLabel = makeLabel(skyPage, &clock_czech_20, COLOR_TEXT);
  lv_label_set_text(skyHeaderLabel, "");
  alignCenter(skyHeaderLabel, 0, STATUS_LINE_Y);

  skySunTitleLabel = makeLabel(skyPage, &clock_czech_16, COLOR_SUN);
  alignCenter(skySunTitleLabel, 0, SKY_SUN_TITLE_Y);
  skyMoonTitleLabel = makeLabel(skyPage, &clock_czech_16, COLOR_MOON);
  alignCenter(skyMoonTitleLabel, 0, SKY_MOON_TITLE_Y);

  // Slunce má časy v řádku pod nadpisem, Měsíc po stranách kotouče.
  const int captionX[4] = {-SKY_COLUMN_X, SKY_COLUMN_X, -SKY_MOON_COLUMN_X,
                           SKY_MOON_COLUMN_X};
  const int captionY[4] = {SKY_SUN_CAPTION_Y, SKY_SUN_CAPTION_Y,
                           SKY_MOON_Y + SKY_MOON_CAPTION_OFFSET,
                           SKY_MOON_Y + SKY_MOON_CAPTION_OFFSET};
  const int timeY[4] = {SKY_SUN_TIME_Y, SKY_SUN_TIME_Y,
                        SKY_MOON_Y + SKY_MOON_TIME_OFFSET,
                        SKY_MOON_Y + SKY_MOON_TIME_OFFSET};
  for (int index = 0; index < 4; ++index) {
    skyCaptionLabels[index] = makeLabel(skyPage, &clock_czech_14, COLOR_MUTED);
    alignCenter(skyCaptionLabels[index], captionX[index], captionY[index]);
    skyTimeLabels[index] = makeLabel(
        skyPage, index < 2 ? &lv_font_montserrat_32 : &lv_font_montserrat_24,
        index < 2 ? COLOR_SUN : COLOR_MOON);
    lv_label_set_text(skyTimeLabels[index], "--:--");
    alignCenter(skyTimeLabels[index], captionX[index], timeY[index]);
  }

  for (int index = 0; index < 2; ++index) {
    skyTwilightLabels[index] =
        makeLabel(skyPage, &lv_font_montserrat_24, COLOR_MUTED);
    alignCenter(skyTwilightLabels[index], captionX[index], SKY_TWILIGHT_Y);
  }

  skyDayLengthLabel = makeLabel(skyPage, &clock_czech_16, COLOR_TEXT);
  alignCenter(skyDayLengthLabel, 0, SKY_DAY_LENGTH_Y);

  allocateSkyMoonPixels();
  if (skyMoonPixels != nullptr) {
    skyMoonCanvas = lv_canvas_create(skyPage);
    lv_canvas_set_buffer(skyMoonCanvas, skyMoonPixels, SKY_MOON_SIZE,
                         SKY_MOON_SIZE, LV_IMG_CF_TRUE_COLOR);
    alignCenter(skyMoonCanvas, 0, SKY_MOON_Y);
  }

  skyPhaseNameLabel = makeLabel(skyPage, &clock_czech_20, COLOR_TEXT);
  alignCenter(skyPhaseNameLabel, 0, SKY_PHASE_NAME_Y);
  skyIlluminationLabel = makeLabel(skyPage, &clock_czech_16, COLOR_MUTED);
  alignCenter(skyIlluminationLabel, 0, SKY_ILLUMINATION_Y);
  skyNextPhasesLabel = makeLabel(skyPage, &clock_czech_16, COLOR_MUTED);
  alignCenter(skyNextPhasesLabel, 0, SKY_NEXT_PHASES_Y);

  updateSkyPage();
  makeChildrenTapThrough(skyPage);
  lv_obj_add_flag(skyPage, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_flag(skyPage, LV_OBJ_FLAG_HIDDEN);
}

// --- Radar letadel ----------------------------------------------------------
// Mapa i letadla přijdou hotové z PlaneRadarService jako buffer RGB565; tady
// se jen podloží pod canvas. Text kolem je LVGL, protože drobné mapové písmo
// neumí malá písmena ani diakritiku, a jména měst z trasy je potřebují.
// Řádek s počtem letadel sedí těsně pod hodinami: podklad hodin sahá k y=66,
// řádek při písmu 14 měří 22 px, takže -158 nechá mezi oběma proužky 4 px.
// Výš už to nejde, aniž by se podklady slily do jednoho bloku.
constexpr int PLANES_STATUS_OFFSET_Y = -158;
constexpr int PLANES_RANGE_OFFSET_Y = 164;
constexpr int PLANES_DETAIL_WIDTH = 330;
// Šest řádků, registrace, dvě řádky trasy a poznámka o ztraceném
// signálu. Rohy panelu musí zůstat uvnitř kruhu displeje: 330x310 dává
// polovinu úhlopříčky 227 px proti poloměru 240 px.
constexpr int PLANES_DETAIL_HEIGHT = 310;
// První řádek a rozestup mezi řádky. Registrace stojí na vlastní řádce stejným
// písmem jako ostatní údaje, takže si bere výšku písma plus mezeru.
constexpr int PLANES_DETAIL_ROWS_TOP = 48;
constexpr int PLANES_DETAIL_ROW_STEP = 24;
constexpr int PLANES_DETAIL_REGISTRATION_HEIGHT = 22;
// Velká ikona vpravo vedle čtyř řádků s čísly (výška až stoupání). Řádky končí
// nejpozději kolem x = 220, takže zbývá okénko 72 x 72 u pravého okraje.
constexpr int PLANES_DETAIL_ICON_SIZE = 72;
constexpr int PLANES_DETAIL_ICON_RIGHT = 16;

// Kam padne který řádek. Řádky pod typem letadla uhýbají registraci.
int planesDetailRowY(uint8_t row) {
  const int shift =
      row > PLANES_DETAIL_TYPE_ROW ? PLANES_DETAIL_REGISTRATION_HEIGHT : 0;
  return PLANES_DETAIL_ROWS_TOP + row * PLANES_DETAIL_ROW_STEP + shift;
}

#if !HODINY_BOARD_LCD7
// Jen kulatý: 7" ukazuje detail letadla bez velké ikony, stejně jako dřív.
// Velká ikona letadla v detailu (podle MeteoPlaneRadar 0.9.9): typová ikona
// z mapy (PlaneIcon.h) zvětšená až třikrát, natočená stejně jako na mapě a ve
// stejné barvě. Detail je z popisků LVGL, takže se ikona kreslí do malého
// canvasu s bufferem v PSRAM - a jen když se změní druh, úhel, barva nebo
// místo, které jí řádky nechaly.
struct PlaneDetailIcon {
  lv_obj_t *canvas = nullptr;
  uint16_t *pixels = nullptr;
  int size = 0;
  bool drawn = false;
  uint8_t kind = 0;
  bool hasTrack = false;
  int16_t angle = 0;
  uint16_t color = 0;
  int16_t width = 0;
};

// Pod nejmenším zvětšením by ikona nebyla o nic čitelnější než na mapě.
constexpr float PLANE_DETAIL_ICON_MIN_ZOOM = 1.6f;
constexpr float PLANE_DETAIL_ICON_MAX_ZOOM = 3.0f;

void createPlaneDetailIcon(PlaneDetailIcon &icon, lv_obj_t *parent, int size) {
  icon.pixels = static_cast<uint16_t *>(heap_caps_malloc(
      static_cast<size_t>(size) * size * sizeof(uint16_t),
      MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (icon.pixels == nullptr) return;  // detail se ukáže bez ikony
  icon.size = size;
  icon.canvas = lv_canvas_create(parent);
  lv_canvas_set_buffer(icon.canvas, icon.pixels, size, size,
                       LV_IMG_CF_TRUE_COLOR);
  lv_obj_clear_flag(icon.canvas, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_flag(icon.canvas, LV_OBJ_FLAG_HIDDEN);
}

// Nakreslí ikonu z modelu. width je místo od pravého okraje canvasu, které
// ikoně zbylo po textu; ikona se k pravému okraji přimkne. false = ikona se
// nevejde dost velká, nebo canvas není; volající ji pak schová.
bool renderPlaneDetailIcon(PlaneDetailIcon &icon,
                           const PlaneDetailViewModel &model, int width) {
  if (icon.canvas == nullptr) return false;
  if (width > icon.size) width = icon.size;
  const float radius = PlaneIcon_Radius(model.iconKind, model.iconHasTrack);
  float zoom = static_cast<float>(width - 2) / (2.0f * radius);
  if (zoom > PLANE_DETAIL_ICON_MAX_ZOOM) zoom = PLANE_DETAIL_ICON_MAX_ZOOM;
  if (zoom < PLANE_DETAIL_ICON_MIN_ZOOM) return false;
  // Na stupeň přesně: jemnější rozdíl na displeji vidět není a překreslovalo
  // by se s každým stažením.
  int angle = static_cast<int>(std::lround(model.iconTrackDeg)) % 360;
  if (angle < 0) angle += 360;
  if (icon.drawn && icon.kind == model.iconKind &&
      icon.hasTrack == model.iconHasTrack && icon.angle == angle &&
      icon.color == model.iconColor && icon.width == width)
    return true;
  icon.drawn = true;
  icon.kind = model.iconKind;
  icon.hasTrack = model.iconHasTrack;
  icon.angle = static_cast<int16_t>(angle);
  icon.color = model.iconColor;
  icon.width = static_cast<int16_t>(width);
  // Podklad černý jako panel i sloupec 7".
  memset(icon.pixels, 0,
         static_cast<size_t>(icon.size) * icon.size * sizeof(uint16_t));
  MapCanvasSize canvasSize(icon.size, icon.size);
  const int half = static_cast<int>(std::ceil(radius * zoom));
  PlaneIcon_Draw(icon.pixels, icon.size - 1 - half, icon.size / 2,
                 static_cast<float>(angle), model.iconHasTrack, model.iconKind,
                 model.iconColor, zoom);
  lv_obj_invalidate(icon.canvas);
  return true;
}

PlaneDetailIcon planesDetailIcon;
#endif

// Objekty obrazovky se zakládají do PSRAM, ze stejného důvodu jako u
// předpovědi: v interní RAM by ubraly kilobajty, o které pak přijde TLS
// handshake - a to i službám, které o radaru letadel nic nevědí.
class PlanesPsramAllocations {
 public:
  PlanesPsramAllocations() { clockLvglPreferPsram(true); }
  ~PlanesPsramAllocations() { clockLvglPreferPsram(false); }

  PlanesPsramAllocations(const PlanesPsramAllocations &) = delete;
  PlanesPsramAllocations &operator=(const PlanesPsramAllocations &) = delete;
};

lv_obj_t *makePlanesOverlayLabel(lv_obj_t *parent, const lv_font_t *font,
                                 lv_color_t color, int offsetY) {
  // Tmavý podklad tu není ozdoba: řádek leží přímo na mapě a nad světlou
  // ikonou letadla by text zmizel.
  lv_obj_t *label = makeLabel(parent, font, color);
  lv_label_set_text(label, "");
  lv_obj_set_style_bg_color(label, COLOR_BACKGROUND, 0);
  lv_obj_set_style_bg_opa(label, LV_OPA_80, 0);
  lv_obj_set_style_pad_hor(label, 8, 0);
  lv_obj_set_style_pad_ver(label, 2, 0);
  alignCenter(label, 0, offsetY);
  return label;
}

void createPlanesPage(lv_obj_t *screen) {
  PlanesPsramAllocations psramAllocations;

  planesPage = lv_obj_create(screen);
  lv_obj_set_size(planesPage, 480, 480);
  lv_obj_center(planesPage);
  lv_obj_set_style_bg_color(planesPage, COLOR_BACKGROUND, 0);
  lv_obj_set_style_bg_opa(planesPage, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(planesPage, 0, 0);
  lv_obj_set_style_pad_all(planesPage, 0, 0);
  lv_obj_set_style_radius(planesPage, 0, 0);
  lv_obj_clear_flag(planesPage, LV_OBJ_FLAG_SCROLLABLE);

  planesCanvas = lv_canvas_create(planesPage);
  lv_obj_center(planesCanvas);
  lv_obj_add_flag(planesCanvas, LV_OBJ_FLAG_HIDDEN);
  lv_obj_clear_flag(planesCanvas, LV_OBJ_FLAG_CLICKABLE);

  planesClockLabel = makePlanesOverlayLabel(planesPage, &clock_czech_20,
                                            COLOR_TEXT, STATUS_LINE_Y);
  lv_obj_add_flag(planesClockLabel, LV_OBJ_FLAG_HIDDEN);
  planesStatusLabel = makePlanesOverlayLabel(
      planesPage, &clock_czech_14, COLOR_OUTSIDE, PLANES_STATUS_OFFSET_Y);
  lv_label_set_recolor(planesStatusLabel, true);
  planesRangeLabel = makePlanesOverlayLabel(
      planesPage, &clock_czech_20, COLOR_OUTSIDE, PLANES_RANGE_OFFSET_Y);

  // Detail letadla. Leží nad mapou a odchází se z něj klepnutím kamkoli, takže
  // sám žádné dotyky nechytá.
  planesDetailPanel = lv_obj_create(planesPage);
  lv_obj_set_size(planesDetailPanel, PLANES_DETAIL_WIDTH, PLANES_DETAIL_HEIGHT);
  lv_obj_center(planesDetailPanel);
  lv_obj_set_style_bg_color(planesDetailPanel, COLOR_BACKGROUND, 0);
  lv_obj_set_style_bg_opa(planesDetailPanel, LV_OPA_COVER, 0);
  lv_obj_set_style_border_color(planesDetailPanel, COLOR_OUTSIDE, 0);
  lv_obj_set_style_border_width(planesDetailPanel, 2, 0);
  lv_obj_set_style_radius(planesDetailPanel, 14, 0);
  lv_obj_set_style_pad_all(planesDetailPanel, 0, 0);
  lv_obj_clear_flag(planesDetailPanel, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(planesDetailPanel, LV_OBJ_FLAG_HIDDEN);

  planesDetailTitle = makeLabel(planesDetailPanel, &clock_czech_20, COLOR_ROOM);
  lv_label_set_text(planesDetailTitle, "");
  lv_obj_align(planesDetailTitle, LV_ALIGN_TOP_LEFT, 18, 14);

  // Křížek v rohu. Je to značka, ne tlačítko - zavírá kterékoli klepnutí.
  planesDetailClose = makeLabel(planesDetailPanel, &clock_czech_18, COLOR_ERROR);
  lv_label_set_text(planesDetailClose, "X");
  lv_obj_align(planesDetailClose, LV_ALIGN_TOP_RIGHT, -18, 14);

#if !HODINY_BOARD_LCD7
  // Velká ikona letadla. Založí se před řádky, aby text ležel nad ní: černý
  // podklad canvasu tak nikdy nepřekryje písmo, i kdyby řádek byl dlouhý.
  createPlaneDetailIcon(planesDetailIcon, planesDetailPanel,
                        PLANES_DETAIL_ICON_SIZE);
  if (planesDetailIcon.canvas != nullptr)
    lv_obj_align(planesDetailIcon.canvas, LV_ALIGN_TOP_RIGHT,
                 -PLANES_DETAIL_ICON_RIGHT,
                 planesDetailRowY(0) +
                     (4 * PLANES_DETAIL_ROW_STEP - PLANES_DETAIL_ICON_SIZE) / 2);
#endif

  for (uint8_t row = 0; row < PLANES_DETAIL_ROW_COUNT; ++row) {
    lv_obj_t *label = makeLabel(planesDetailPanel, &clock_czech_16, COLOR_TEXT);
    lv_label_set_recolor(label, true);
    lv_label_set_text(label, "");
    lv_obj_align(label, LV_ALIGN_TOP_LEFT, 18, planesDetailRowY(row));
    planesDetailRows[row] = label;
  }
  // Typ se píše slovy a nejdelší jména z databáze letadel mají přes čtyřicet
  // znaků, takže řádek dostane pevnou šířku a přeteklý zbytek uzavřou tři
  // tečky - jinak by text vylezl z panelu ven.
  lv_obj_set_width(planesDetailRows[PLANES_DETAIL_TYPE_ROW],
                   PLANES_DETAIL_WIDTH - 36);
  lv_label_set_long_mode(planesDetailRows[PLANES_DETAIL_TYPE_ROW],
                         LV_LABEL_LONG_DOT);

  // Registrace pod typem. Stejné písmo i barva jako řádek nad ním: je to
  // plnohodnotný údaj, ne poznámka pod čarou.
  planesDetailRegistration =
      makeLabel(planesDetailPanel, &clock_czech_16, COLOR_TEXT);
  lv_label_set_text(planesDetailRegistration, "");
  lv_obj_align(planesDetailRegistration, LV_ALIGN_TOP_LEFT, 18,
               planesDetailRowY(PLANES_DETAIL_TYPE_ROW) +
                   PLANES_DETAIL_ROW_STEP);

  // Trasa na DVĚ řádky. Jedna řádka se šipkou mezi městy se musela zmenšit,
  // aby se vedle sebe vešla dvě jména, a byla pak nečitelná; na půl má každá
  // celou šířku panelu. Barvu má stejnou jako údaje nad sebou, aby trasa
  // nevypadala jako méně důležitý dovětek.
  planesDetailRouteFrom =
      makeLabel(planesDetailPanel, &clock_czech_16, COLOR_TEXT);
  lv_label_set_text(planesDetailRouteFrom, "");
  lv_obj_align(planesDetailRouteFrom, LV_ALIGN_TOP_LEFT, 18,
               planesDetailRowY(PLANES_DETAIL_ROW_COUNT) + 6);
  planesDetailRouteTo =
      makeLabel(planesDetailPanel, &clock_czech_16, COLOR_TEXT);
  lv_label_set_text(planesDetailRouteTo, "");
  lv_obj_align(planesDetailRouteTo, LV_ALIGN_TOP_LEFT, 18,
               planesDetailRowY(PLANES_DETAIL_ROW_COUNT) + 28);

  planesDetailSignalLost =
      makeLabel(planesDetailPanel, &clock_czech_16, COLOR_ROOM);
  lv_label_set_text(planesDetailSignalLost, "");
  lv_obj_align(planesDetailSignalLost, LV_ALIGN_BOTTOM_RIGHT, -14, -8);
  lv_obj_add_flag(planesDetailSignalLost, LV_OBJ_FLAG_HIDDEN);

  makeChildrenTapThrough(planesPage);
  lv_obj_add_flag(planesPage, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_flag(planesPage, LV_OBJ_FLAG_HIDDEN);
}

// Hlavička obrazovky: čas a venkovní teplota, stejně jako ve stavovém řádku
// radaru. Předpověď totiž zabírá celý displej a ciferník pod ní není vidět.
void updateForecastHeaderLabel() {
  if (forecastHeaderLabel == nullptr) return;
  // Značka "teď" v grafu se posouvá s časem a s každou hodinou ubyde
  // nejstarší sloupec; stačí to překreslit jednou za minutu, stejně jako čas
  // v hlavičce.
  static long chartMinute = -1;
  const long minute = static_cast<long>(time(nullptr) / 60);
  if (minute != chartMinute && forecastChart != nullptr &&
      !lv_obj_has_flag(forecastChart, LV_OBJ_FLAG_HIDDEN)) {
    chartMinute = minute;
    lv_obj_invalidate(forecastChart);
    // S novou hodinou graf ubere nejstarší sloupec; ikony nad ním se musí
    // posunout s ním.
    updateForecastChartIcons(true);
  }
  char text[48];
  const bool haveText = composeStatusLineText(text, sizeof(text));
  setObjectVisible(forecastHeaderLabel, haveText);
  if (!haveText) return;
  setTextColor(forecastHeaderLabel, statusLineColor());
  lv_label_set_text(forecastHeaderLabel, text);
  alignCenter(forecastHeaderLabel, 0, STATUS_LINE_Y);
}

// Srážky pod desetinu milimetru nejsou déšť, jen vlhko ve vzduchu. Prázdný
// sloupec je čitelnější než les nul.
void forecastSetPrecipitation(lv_obj_t *label, float millimeters) {
  if (std::isnan(millimeters) || millimeters < 0.05f) {
    lv_label_set_text(label, "");
    return;
  }
  char value[12];
  snprintf(value, sizeof(value), "%.1f", millimeters);
  forecastSetValue(label, value, "mm",
                   redNightVisualEnabled() ? COLOR_ERROR : COLOR_OUTSIDE);
}

void forecastSetWind(lv_obj_t *label, float kmh) {
  if (std::isnan(kmh)) {
    lv_label_set_text(label, "");
    return;
  }
  char value[12];
  snprintf(value, sizeof(value), "%d", static_cast<int>(std::lround(kmh)));
  forecastSetValue(label, value, "km/h", forecastWindColor(kmh));
}

void forecastSetIcon(ForecastRow &row, int wmoCode, bool isDay) {
  row.iconState = {wmoCode, isDay, redNightVisualEnabled()};
  lv_obj_clear_flag(row.icon, LV_OBJ_FLAG_HIDDEN);
  lv_obj_invalidate(row.icon);
}

void updateForecastAirQuality(bool daysPage) {
  const bool show = daysPage && forecastDisplayedAvailable &&
                    forecastDisplayed->airAvailable;
  for (int line = 0; line < FORECAST_AIR_LINE_COUNT; ++line)
    setObjectVisible(forecastAirLabels[line], show);
  if (!show) return;
  const WeatherForecastAirQuality &air = forecastDisplayed->air;
  const bool english = englishLanguage();
  char muted[10];
  forecastAppendColorTag(muted, sizeof(muted), forecastMutedColor());
  char text[64];
  char number[12];

  forecastRoundedValue(number, sizeof(number), air.europeanAqi);
  snprintf(text, sizeof(text), "%sAQI# %s", muted, number);
  setTextColor(forecastAirLabels[0], forecastAqiColor(air.europeanAqi));
  lv_label_set_text(forecastAirLabels[0], text);

  forecastRoundedValue(number, sizeof(number), air.pm25);
  if (std::isnan(air.pm25)) {
    snprintf(text, sizeof(text), "%sPM2.5# %s", muted, number);
  } else {
    snprintf(text, sizeof(text), "%sPM2.5# %s %sµg/m³#", muted, number, muted);
  }
  setTextColor(forecastAirLabels[1], forecastPm25Color(air.pm25));
  lv_label_set_text(forecastAirLabels[1], text);

  // Mimo evropskou doménu modelu CAMS pyl nikdo nepočítá; řádek pak jen
  // přizná, že hodnotu nemá.
  forecastRoundedValue(number, sizeof(number), air.grassPollen);
  snprintf(text, sizeof(text), "%s%s# %s", muted,
           english ? "Grass pollen" : "Pyl trav", number);
  setTextColor(forecastAirLabels[2], forecastPollenColor(air.grassPollen));
  lv_label_set_text(forecastAirLabels[2], text);
  alignCenter(forecastAirLabels[0], 0, FORECAST_AIR_TOP_Y);
  alignCenter(forecastAirLabels[1], 0,
              FORECAST_AIR_TOP_Y + FORECAST_AIR_LINE_HEIGHT);
  alignCenter(forecastAirLabels[2], 0,
              FORECAST_AIR_TOP_Y + 2 * FORECAST_AIR_LINE_HEIGHT);
}

void updateForecastPage() {
  if (forecastPage == nullptr) return;
  updateForecastHeaderLabel();
  updateAgendaHeaderLabel();

  // Dokud předpověď nedorazila, drží obrazovku jediná hláška - poloprázdné
  // řádky by tvrdily, že data jsou a jen chybí čísla.
  const bool showRows = forecastDisplayedAvailable &&
                        forecastDisplayed->hourCount > 0;
  if (forecastPageIndex == FORECAST_PAGE_HISTORY && !forecastHistoryAvailable)
    forecastPageIndex = FORECAST_PAGE_CHART;
  const bool chartPage = forecastPageIndex != FORECAST_PAGE_DAYS;
  setObjectVisible(forecastMessageLabel, !showRows);
  setObjectVisible(forecastChart, showRows && chartPage);
  updateForecastChartIcons(showRows && chartPage);
  if (!showRows) {
    for (ForecastRow &row : forecastRows) setForecastRowVisible(row, false);
    setObjectVisible(forecastDivider, false);
    for (int line = 0; line < FORECAST_AIR_LINE_COUNT; ++line)
      setObjectVisible(forecastAirLabels[line], false);
    setTextColor(forecastMessageLabel,
                 redNightVisualEnabled() ? COLOR_ERROR : COLOR_OUTSIDE);
    // Verzálkami: z háčků a čárek mají dashboardové fonty jen ty nad velkými
    // písmeny, takže by z malého "ř" nebo "ě" byl prázdný čtvereček.
    const bool english = englishLanguage();
    lv_label_set_text(
        forecastMessageLabel,
        forecastFetchFailed
            ? (english ? "FORECAST IS NOT AVAILABLE"
                       : "PŘEDPOVĚĎ NENÍ DOSTUPNÁ")
            : (english ? "LOADING FORECAST..." : "NAČÍTÁM PŘEDPOVĚĎ..."));
    alignCenter(forecastMessageLabel, 0, 0);
    return;
  }
  if (chartPage) lv_obj_invalidate(forecastChart);

  const WeatherForecastData &data = *forecastDisplayed;
  char value[16];
  for (size_t index = 0; index < FORECAST_MAX_ROWS; ++index) {
    ForecastRow &row = forecastRows[index];
    const bool present = !chartPage && index < data.dayCount;
    setForecastRowVisible(row, present);
    if (!present) continue;
    const WeatherForecastDay &day = data.days[index];
    const time_t stamp = static_cast<time_t>(day.time);
    struct tm local;
    setTextColor(row.label, forecastMutedColor());
    lv_label_set_text(row.label, localtime_r(&stamp, &local) != nullptr
                                     ? forecastWeekdayName(local.tm_wday)
                                     : "");
    forecastSetIcon(row, day.weatherCode, true);
    if (std::isnan(day.maximumC) && std::isnan(day.minimumC)) {
      lv_label_set_text(row.temperature, "");
    } else if (std::isnan(day.minimumC)) {
      snprintf(value, sizeof(value), "%d",
               static_cast<int>(std::lround(day.maximumC)));
      forecastSetValue(row.temperature, value, "",
                       forecastTemperatureColor(day.maximumC));
    } else {
      // Maximum a minimum v jednom sloupci: "27/17" se vejde tam, kde by dvě
      // čísla s jednotkami řádek přetáhla přes okraj kruhu.
      snprintf(value, sizeof(value), "%d/%d",
               static_cast<int>(std::lround(day.maximumC)),
               static_cast<int>(std::lround(day.minimumC)));
      forecastSetValue(row.temperature, value, "",
                       forecastTemperatureColor(day.maximumC));
    }
    forecastSetPrecipitation(row.precipitation, day.precipitationMm);
    forecastSetWind(row.wind, day.windKmh);
  }

  setObjectVisible(forecastDivider,
                   !chartPage && data.dayCount > 0 && data.airAvailable);
  updateForecastAirQuality(!chartPage);
}

// Jedna tečka ukazatele. lv_obj_create přináší vlastní rámeček i odsazení,
// obojí je tady na obtíž, proto se ruší.
lv_obj_t *createRadarDot(lv_obj_t *parent, int diameter) {
  lv_obj_t *dot = lv_obj_create(parent);
  lv_obj_set_size(dot, diameter, diameter);
  lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_border_width(dot, 0, 0);
  lv_obj_set_style_pad_all(dot, 0, 0);
  lv_obj_set_style_bg_color(dot, COLOR_DIVIDER, 0);
  lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
  lv_obj_clear_flag(dot, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_clear_flag(dot, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_flag(dot, LV_OBJ_FLAG_HIDDEN);
  return dot;
}

// Podklad jedné řady teček. Kreslí se jako první, takže zůstane pod nimi.
lv_obj_t *createRadarDotBacking(lv_obj_t *parent) {
  lv_obj_t *backing = lv_obj_create(parent);
  lv_obj_set_style_radius(backing, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_border_width(backing, 0, 0);
  lv_obj_set_style_pad_all(backing, 0, 0);
  lv_obj_set_style_bg_color(backing, COLOR_BACKGROUND, 0);
  lv_obj_set_style_bg_opa(backing, LV_OPA_80, 0);
  lv_obj_clear_flag(backing, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_clear_flag(backing, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_flag(backing, LV_OBJ_FLAG_HIDDEN);
  return backing;
}

// Podklad podle počtu teček v řadě; skryje se s prázdnou řadou.
void layoutRadarDotBacking(lv_obj_t *backing, uint8_t count, int gap,
                           int diameter, int offsetY, int padding = 8) {
  if (backing == nullptr) return;
  if (count == 0) {
    lv_obj_add_flag(backing, LV_OBJ_FLAG_HIDDEN);
    return;
  }
  const int width = (count - 1) * gap + diameter + 12;
  lv_obj_set_size(backing, width, diameter + padding);
  lv_obj_align(backing, LV_ALIGN_CENTER, 0, offsetY);
  lv_obj_clear_flag(backing, LV_OBJ_FLAG_HIDDEN);
}

// Barva zvýrazněné tečky. Červená v nočním režimu a také tehdy, když se na
// pozadí teprve chystá kompletní animace - tuhle informaci dřív nesl pruh.
lv_color_t radarDotAccentColor() {
  if (redNightVisualEnabled()) return COLOR_ERROR;
  return radarFullPreparationInProgress ? COLOR_ERROR : COLOR_OUTSIDE;
}

// Kolik snímků radar ukazuje a který je právě vidět; 7" je kreslí ve
// sloupci vedle mapy.
uint8_t radarShownFrameCount = 0;
uint8_t radarShownFrameNumber = 0;

void updateRadarFrameDots(uint8_t frameCount, uint8_t currentFrameNumber) {
  radarShownFrameCount = frameCount;
  radarShownFrameNumber = currentFrameNumber;
  // Jediný snímek není animace, řada teček by o něm nic neřekla.
  const bool visibleRow = frameCount > 1 && currentFrameNumber > 0;
  const uint8_t shown =
      visibleRow ? min<uint8_t>(frameCount, RADAR_FRAME_DOT_CAPACITY) : 0;
  // Při patnácti snímcích by se řada s roztečí 16 px rozlezla přes celý kruh.
  const int gap = shown > 8 ? 12 : 16;
  const int firstX = -((shown - 1) * gap) / 2;
  const lv_color_t accent = radarDotAccentColor();
  layoutRadarDotBacking(radarFrameDotsBacking, shown, gap, 8,
                        RADAR_FRAME_DOTS_OFFSET_Y);
  for (uint8_t index = 0; index < RADAR_FRAME_DOT_CAPACITY; ++index) {
    lv_obj_t *dot = radarFrameDots[index];
    if (dot == nullptr) continue;
    if (index >= shown) {
      lv_obj_add_flag(dot, LV_OBJ_FLAG_HIDDEN);
      continue;
    }
    lv_obj_set_style_bg_color(
        dot, index + 1 == currentFrameNumber ? accent : COLOR_DIVIDER, 0);
    lv_obj_align(dot, LV_ALIGN_CENTER, firstX + index * gap,
                 RADAR_FRAME_DOTS_OFFSET_Y);
    lv_obj_clear_flag(dot, LV_OBJ_FLAG_HIDDEN);
  }
}

void updateRadarRangeDots(uint16_t radiusKm) {
  const int gap = 16;
  // Poslední tečka patří rozsahu "celá ČR". Ten má pevný střed Česka, takže
  // se mimo něj vůbec nenabízí; tečka, která by nikdy nesvítila, by na řadě
  // jen matoucně přebývala. Řada se proto zkrátí a znovu vystředí, stejně
  // jako to dělají tečky snímků při kratší animaci.
  const uint8_t shown =
      dashboardRuntimeConfigAvailable &&
              !clockConfigWholeCountryRangeAvailable(dashboardRuntimeConfig)
          ? RADAR_RANGE_DOT_COUNT - 1
          : RADAR_RANGE_DOT_COUNT;
  const int firstX = -((shown - 1) * gap) / 2;
  const lv_color_t accent =
      redNightVisualEnabled() ? COLOR_ERROR : COLOR_OUTSIDE;
  layoutRadarDotBacking(radarRangeDotsBacking, shown, gap, 6,
                        RADAR_RANGE_DOTS_OFFSET_Y);
  for (uint8_t index = 0; index < RADAR_RANGE_DOT_COUNT; ++index) {
    lv_obj_t *dot = radarRangeDots[index];
    if (dot == nullptr) continue;
    if (index >= shown) {
      lv_obj_add_flag(dot, LV_OBJ_FLAG_HIDDEN);
      continue;
    }
    lv_obj_set_style_bg_color(
        dot, RADAR_RANGE_DOT_RADII[index] == radiusKm ? accent : COLOR_DIVIDER,
        0);
    lv_obj_align(dot, LV_ALIGN_CENTER, firstX + index * gap,
                 RADAR_RANGE_DOTS_OFFSET_Y);
    lv_obj_clear_flag(dot, LV_OBJ_FLAG_HIDDEN);
  }
}

// Text prázdné obrazovky. Hlášky ze služby jsou diagnostické a jen česky
// ("Snimek CHMU se nepodarilo pripravit"), takže patří na stránku diagnostiky;
// na displeji stačí přeložený stav.
const char *radarEmptyStateText(bool busy) {
  if (busy) return englishLanguage() ? "Loading radar..." : "Načítám radar...";
  return englishLanguage() ? "No radar frame yet" : "Radar zatím nemá snímek";
}

// Barvy stupňů výstrah, jak je používá ČHMÚ na mapě.
lv_color_t warningLevelColor(uint8_t level) {
  if (level >= 4) return LV_COLOR_MAKE(255, 59, 48);
  if (level == 3) return LV_COLOR_MAKE(255, 138, 31);
  return LV_COLOR_MAKE(255, 210, 31);
}

// Výstraha se ukazuje bez ohledu na stavový řádek: je to informace sama
// o sobě, ne ozdoba.
void updateRadarWarningLabel() {
  if (radarWarningLabel == nullptr) return;
  if (radarWarningEvent[0] == '\0') {
    lv_obj_add_flag(radarWarningLabel, LV_OBJ_FLAG_HIDDEN);
    return;
  }
  // Zkracuje se jen název jevu; čas a počet dalších výstrah zůstanou celé.
  char event[sizeof(radarWarningEvent)];
  strlcpy(event, radarWarningEvent, sizeof(event));
  lv_point_t tailSize;
  lv_txt_get_size(&tailSize, radarWarningTail, &clock_czech_16, 0, 0,
                  LV_COORD_MAX, LV_TEXT_FLAG_NONE);
  fitLabelText(event, sizeof(event), &clock_czech_16,
               RADAR_WARNING_MAX_TEXT_WIDTH - tailSize.x, false);
  char text[sizeof(radarWarningEvent) + sizeof(radarWarningTail)];
  snprintf(text, sizeof(text), "%s%s", event, radarWarningTail);
  const lv_color_t color = redNightVisualEnabled()
                               ? COLOR_ERROR
                               : warningLevelColor(radarWarningLevel);
  setTextColor(radarWarningLabel, color);
  lv_obj_set_style_border_color(radarWarningLabel, color, 0);
  lv_label_set_text(radarWarningLabel, text);
  alignCenter(radarWarningLabel, 0, RADAR_WARNING_LABEL_OFFSET_Y);
  lv_obj_clear_flag(radarWarningLabel, LV_OBJ_FLAG_HIDDEN);
}

// Poznámka o dešti se ukáže i s vypnutým stavovým řádkem: bez ní by se
// hodiny přepnuly bez vysvětlení.
void updateRadarRainLabel() {
  if (radarRainLabel == nullptr) return;
  if (rainAlertNote[0] == '\0') {
    lv_obj_add_flag(radarRainLabel, LV_OBJ_FLAG_HIDDEN);
    return;
  }
  setTextColor(radarRainLabel,
               redNightVisualEnabled() ? COLOR_ERROR : COLOR_ROOM);
  lv_label_set_text(radarRainLabel, rainAlertNote);
  alignCenter(radarRainLabel, 0, RADAR_RAIN_LABEL_OFFSET_Y);
  lv_obj_clear_flag(radarRainLabel, LV_OBJ_FLAG_HIDDEN);
}

void updateRadarClockLabel() {
  if (radarClockLabel == nullptr) return;
  char text[72];
  const bool haveStatus =
      radarStatusLineEnabled && composeStatusLineText(text, sizeof(text));
  if (!haveStatus) text[0] = '\0';
  updateRadarRainLabel();
  if (text[0] == '\0') {
    lv_obj_add_flag(radarClockLabel, LV_OBJ_FLAG_HIDDEN);
    return;
  }
  setTextColor(radarClockLabel, statusLineColor());
  lv_label_set_text(radarClockLabel, text);
  alignCenter(radarClockLabel, 0, STATUS_LINE_Y);
  lv_obj_clear_flag(radarClockLabel, LV_OBJ_FLAG_HIDDEN);
}

void updatePlanesClockLabel() {
  if (planesClockLabel == nullptr) return;
  char text[48];
  // Stejný přepínač jako u meteoradaru: je to tentýž řádek na téže mapě.
  if (!radarStatusLineEnabled ||
      !composeStatusLineText(text, sizeof(text))) {
    lv_obj_add_flag(planesClockLabel, LV_OBJ_FLAG_HIDDEN);
    return;
  }
  setTextColor(planesClockLabel, statusLineColor());
  lv_label_set_text(planesClockLabel, text);
  alignCenter(planesClockLabel, 0, STATUS_LINE_Y);
  lv_obj_clear_flag(planesClockLabel, LV_OBJ_FLAG_HIDDEN);
}

// Čas a venkovní teplota stojí ve stavovém řádku radaru i v hlavičce
// předpovědi, agendy a zpráv, takže je všechny obnovuje jedno volání.
void updateOverlayStatusLabels() {
  updateRadarClockLabel();
  updatePlanesClockLabel();
  updateSatellitesClockLabel();
  updateTrafficClockLabel();
  updateForecastHeaderLabel();
  updateAgendaHeaderLabel();
  updateSchoolHeaderLabel();
  updateSkyHeaderLabel();
  updateRssHeaderLabel();
}

// Stáří snímku v minutách podle jeho času "HH:MM" v místním čase. Vrací -1,
// když čas ještě není synchronizovaný nebo je popisek nečitelný; půlnoc se
// řeší tím, že se záporný rozdíl posune o celý den.
int radarFrameMinutesAgo(const char *frameTime) {
  if (frameTime == nullptr || frameTime[0] == '\0') return -1;
  int frameHour = 0;
  int frameMinute = 0;
  if (sscanf(frameTime, "%d:%d", &frameHour, &frameMinute) != 2) return -1;
  const time_t now = time(nullptr);
  if (now < 1600000000) return -1;
  struct tm localNow;
  if (localtime_r(&now, &localNow) == nullptr) return -1;
  int minutes = (localNow.tm_hour * 60 + localNow.tm_min) -
                (frameHour * 60 + frameMinute);
  if (minutes < 0) minutes += 24 * 60;
  // Radar drží nanejvýš pár hodin dozadu; cokoliv víc znamená, že čas snímku
  // a hodiny nesedí, a tvrdit "-1400 min" by bylo horší než mlčet.
  if (minutes > 6 * 60) return -1;
  return minutes;
}

// Ukazatel obrazovek se zakládá až po všech stránkách, aby ležel nad nimi.
// Stránky se při přepnutí vytahují dopředu, takže si ho updateScreenDots()
// vytáhne zpátky nad ně.
void createScreenDots(lv_obj_t *screen) {
  screenDotsBacking = createRadarDotBacking(screen);
  for (uint8_t index = 0; index < SCREEN_DOT_COUNT; ++index)
    screenDots[index] = createRadarDot(screen, 8);
  updateScreenDots();
}

void updateScreenDots() {
  if (screenDotsBacking == nullptr) return;
  uint8_t activeIndex = 0;
  uint8_t count = 0;
  // Tečky se řadí podle pořadí z konfigurace, ne podle čísel obrazovek - jinak
  // by ukazatel sliboval jiný sled, než jakým se obrazovky střídají.
  for (uint8_t position = 0; position < SCREEN_DOT_COUNT; ++position) {
    const uint8_t screen =
        clockConfigScreenAt(dashboardRuntimeConfig, position);
    if (!screenAvailable(screen)) continue;
    if (screen == activeScreen) activeIndex = count;
    ++count;
  }
  // Jediná obrazovka nemá mezi čím přepínat a jedna tečka by o ničem
  // nevypovídala. Nastavení ani aktualizace firmwaru do rotace nepatří.
  const bool visible = count > 1 && !settingsVisible && !firmwareUpdateActive &&
                       ROUND_DIAL_INFO_SHOWN;
  // Stejná mezera jako v clockDashboardPageDotTap.
  const int gap = 20;
  const int firstX = -((count - 1) * gap) / 2;
  const lv_color_t accent =
      redNightVisualEnabled() ? COLOR_ERROR : COLOR_TEXT;
  layoutRadarDotBacking(screenDotsBacking, visible ? count : 0, gap, 8,
                        SCREEN_DOT_OFFSET_Y, SCREEN_DOT_BACKING_PADDING);
  lv_obj_move_foreground(screenDotsBacking);
  for (uint8_t index = 0; index < SCREEN_DOT_COUNT; ++index) {
    lv_obj_t *dot = screenDots[index];
    if (dot == nullptr) continue;
    if (!visible || index >= count) {
      lv_obj_add_flag(dot, LV_OBJ_FLAG_HIDDEN);
      continue;
    }
    lv_obj_set_style_bg_color(dot, index == activeIndex ? accent
                                                        : COLOR_DIVIDER,
                              0);
    lv_obj_align(dot, LV_ALIGN_CENTER, firstX + index * gap,
                 SCREEN_DOT_OFFSET_Y);
    lv_obj_clear_flag(dot, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(dot);
  }
}

void createRadarPage(lv_obj_t *screen) {
  radarPage = lv_obj_create(screen);
  lv_obj_set_size(radarPage, 480, 480);
  lv_obj_center(radarPage);
  lv_obj_set_style_bg_color(radarPage, COLOR_BACKGROUND, 0);
  lv_obj_set_style_bg_opa(radarPage, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(radarPage, 0, 0);
  lv_obj_set_style_pad_all(radarPage, 0, 0);
  lv_obj_set_style_radius(radarPage, 0, 0);
  lv_obj_clear_flag(radarPage, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(radarPage, LV_OBJ_FLAG_CLICKABLE);

  radarCanvas = lv_canvas_create(radarPage);
  lv_obj_center(radarCanvas);
  lv_obj_add_flag(radarCanvas, LV_OBJ_FLAG_HIDDEN);
  lv_obj_clear_flag(radarCanvas, LV_OBJ_FLAG_CLICKABLE);

  // Čas a venkovní teplota. Tmavý podklad tu není ozdoba: řádek leží přímo na
  // mapě a nad žlutými srážkami by bílý text zmizel.
  radarClockLabel = makeLabel(radarPage, &clock_czech_20, COLOR_TEXT);
  lv_label_set_text(radarClockLabel, "");
  lv_obj_set_style_bg_color(radarClockLabel, COLOR_BACKGROUND, 0);
  lv_obj_set_style_bg_opa(radarClockLabel, LV_OPA_80, 0);
  lv_obj_set_style_pad_hor(radarClockLabel, 8, 0);
  lv_obj_set_style_pad_ver(radarClockLabel, 2, 0);
  alignCenter(radarClockLabel, 0, STATUS_LINE_Y);
  lv_obj_add_flag(radarClockLabel, LV_OBJ_FLAG_HIDDEN);

  radarRainLabel = makeLabel(radarPage, &clock_czech_20, COLOR_ROOM);
  lv_label_set_text(radarRainLabel, "");
  lv_obj_set_style_bg_color(radarRainLabel, COLOR_BACKGROUND, 0);
  lv_obj_set_style_bg_opa(radarRainLabel, LV_OPA_80, 0);
  lv_obj_set_style_pad_hor(radarRainLabel, 8, 0);
  lv_obj_set_style_pad_ver(radarRainLabel, 2, 0);
  alignCenter(radarRainLabel, 0, RADAR_RAIN_LABEL_OFFSET_Y);
  lv_obj_add_flag(radarRainLabel, LV_OBJ_FLAG_HIDDEN);

  radarWarningLabel = makeLabel(radarPage, &clock_czech_16, COLOR_ROOM);
  lv_label_set_text(radarWarningLabel, "");
  lv_obj_set_style_bg_color(radarWarningLabel, COLOR_BACKGROUND, 0);
  lv_obj_set_style_bg_opa(radarWarningLabel, LV_OPA_80, 0);
  lv_obj_set_style_pad_hor(radarWarningLabel, 8, 0);
  lv_obj_set_style_pad_ver(radarWarningLabel, 2, 0);
  lv_obj_set_style_border_width(radarWarningLabel, 2, 0);
  lv_obj_set_style_radius(radarWarningLabel, 6, 0);
  alignCenter(radarWarningLabel, 0, RADAR_WARNING_LABEL_OFFSET_Y);
  lv_obj_add_flag(radarWarningLabel, LV_OBJ_FLAG_HIDDEN);

  radarTitleLabel = makeLabel(radarPage, &clock_czech_16, COLOR_OUTSIDE);
  lv_label_set_recolor(radarTitleLabel, true);
  lv_label_set_text(radarTitleLabel, "");
  lv_obj_set_style_bg_color(radarTitleLabel, COLOR_BACKGROUND, 0);
  lv_obj_set_style_bg_opa(radarTitleLabel, LV_OPA_80, 0);
  lv_obj_set_style_pad_hor(radarTitleLabel, 8, 0);
  lv_obj_set_style_pad_ver(radarTitleLabel, 2, 0);
  alignCenter(radarTitleLabel, 0, RADAR_FRAME_LABEL_OFFSET_Y);

  radarRangeLabel = makeLabel(radarPage, &clock_czech_20, COLOR_OUTSIDE);
  lv_label_set_text(radarRangeLabel, "");
  lv_obj_set_style_bg_color(radarRangeLabel, COLOR_BACKGROUND, 0);
  lv_obj_set_style_bg_opa(radarRangeLabel, LV_OPA_80, 0);
  lv_obj_set_style_pad_hor(radarRangeLabel, 8, 0);
  lv_obj_set_style_pad_ver(radarRangeLabel, 2, 0);
  alignCenter(radarRangeLabel, 0, RADAR_RANGE_LABEL_OFFSET_Y);

  radarFrameDotsBacking = createRadarDotBacking(radarPage);
  for (uint8_t index = 0; index < RADAR_FRAME_DOT_CAPACITY; ++index)
    radarFrameDots[index] = createRadarDot(radarPage, 8);
  radarRangeDotsBacking = createRadarDotBacking(radarPage);
  for (uint8_t index = 0; index < RADAR_RANGE_DOT_COUNT; ++index)
    radarRangeDots[index] = createRadarDot(radarPage, 6);

  // Dokud není ani jeden snímek, je obrazovka prázdná a hláška patří doprostřed
  // - u spodního okraje kruhu by se dlouhý text neměl kam zalomit.
  radarStatusLabel = makeLabel(radarPage, &clock_czech_20, COLOR_OUTSIDE);
  lv_label_set_long_mode(radarStatusLabel, LV_LABEL_LONG_WRAP);
  lv_obj_set_width(radarStatusLabel, 340);
  lv_obj_set_style_text_align(radarStatusLabel, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_text(radarStatusLabel, radarEmptyStateText(false));
  strlcpy(viewModels().radar.status, radarEmptyStateText(false),
          sizeof(viewModels().radar.status));
  lv_obj_set_style_bg_color(radarStatusLabel, COLOR_BACKGROUND, 0);
  lv_obj_set_style_bg_opa(radarStatusLabel, LV_OPA_80, 0);
  lv_obj_set_style_pad_all(radarStatusLabel, 6, 0);
  alignCenter(radarStatusLabel, 0, 0);

  makeChildrenTapThrough(radarPage);
  lv_obj_add_flag(radarPage, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_flag(radarPage, LV_OBJ_FLAG_HIDDEN);
}

void closeSettings(bool saveChanges) {
  if (!settingsVisible) return;
  disarmWebPasswordReset();
  if (saveChanges) {
    savedDayBrightness =
        static_cast<uint8_t>(lv_slider_get_value(dayBrightnessSlider));
    savedNightBrightness =
        static_cast<uint8_t>(lv_slider_get_value(nightBrightnessSlider));
    automaticDayNightEnabled =
        lv_obj_has_state(automaticDayNightSwitch, LV_STATE_CHECKED);
    applySelectedSecondMode(lv_dropdown_get_selected(secondModeDropdown));
    applySelectedWeatherIconMode(
        lv_dropdown_get_selected(weatherIconModeDropdown));
    automaticFirmwareUpdateEnabled =
        lv_obj_has_state(automaticUpdateSwitch, LV_STATE_CHECKED);
    selectedWebMode = lv_dropdown_get_selected(webModeDropdown);
    if (settingsSaveCallback != nullptr) {
      settingsSaveCallback(settingsSelectedClockStyle, savedDayBrightness,
                           savedNightBrightness,
                           automaticDayNightEnabled, secondRingEnabled,
                           secondEffect, animatedWeatherIconsEnabled,
                           configuredWeatherIconStyle,
                           automaticFirmwareUpdateEnabled, selectedWebMode);
    }
    renderSecondRing(millis());
  }
  if (automaticDayNightEnabled && currentValues.sunStateAvailable) {
    const bool lightForcesDay = currentValues.dayNightLightStateAvailable &&
                                currentValues.dayNightLightOn;
    clockDashboardSetNightMode(!currentValues.weatherIsDay && !lightForcesDay);
  } else if (brightnessPreviewCallback != nullptr) {
    brightnessPreviewCallback(nightModeEnabled ? savedNightBrightness
                                               : savedDayBrightness);
  }
  // Dotykový řadič hlásí stejné uvolnění také jako globální SINGLE_CLICK.
  // Zahodíme právě tento následující klik. Časový limit slouží jen jako
  // pojistka, aby se nepotlačil pozdější skutečný dotyk, kdyby řadič klik
  // po zavření překryvu výjimečně vůbec neposlal.
  suppressNextDashboardClick = true;
  suppressDashboardClickUntil = millis() + 3000;
  settingsVisible = false;
  lv_obj_add_flag(settingsPage, LV_OBJ_FLAG_HIDDEN);
  updateScreenDots();
}

void cancelSettingsEvent(lv_event_t *event) {
  if (lv_event_get_code(event) == LV_EVENT_SHORT_CLICKED) closeSettings(false);
}

void saveSettingsEvent(lv_event_t *event) {
  if (lv_event_get_code(event) == LV_EVENT_SHORT_CLICKED) closeSettings(true);
}

void brightnessSliderEvent(lv_event_t *event) {
  if (lv_event_get_code(event) != LV_EVENT_VALUE_CHANGED) return;
  lv_obj_t *slider = lv_event_get_target(event);
  const uint8_t brightness = static_cast<uint8_t>(lv_slider_get_value(slider));
  if (slider == dayBrightnessSlider) {
    updateBrightnessLabel(dayBrightnessValueLabel, brightness, 105, -72);
  } else {
    updateBrightnessLabel(nightBrightnessValueLabel, brightness, 105, 8);
  }
  if (brightnessPreviewCallback != nullptr) brightnessPreviewCallback(brightness);
}

void showSettingsSubpage(uint8_t page) {
  disarmWebPasswordReset();
  settingsPageIndex = constrain(page, static_cast<uint8_t>(0),
                                static_cast<uint8_t>(SETTINGS_PAGE_COUNT - 1));
  for (uint8_t index = 0; index < SETTINGS_PAGE_COUNT; ++index) {
    setObjectVisible(settingsContent[index], index == settingsPageIndex);
  }
  if (settingsPageNumberLabel != nullptr) {
    char pageNumber[2] = {static_cast<char>('1' + settingsPageIndex), '\0'};
    lv_label_set_text(settingsPageNumberLabel, pageNumber);
    alignCenter(settingsPageNumberLabel, 0, -184);
  }
  if (settingsPreviousButton != nullptr) {
    if (settingsPageIndex == 0)
      lv_obj_add_state(settingsPreviousButton, LV_STATE_DISABLED);
    else
      lv_obj_clear_state(settingsPreviousButton, LV_STATE_DISABLED);
  }
  if (settingsNextButton != nullptr) {
    if (settingsPageIndex == SETTINGS_PAGE_COUNT - 1)
      lv_obj_add_state(settingsNextButton, LV_STATE_DISABLED);
    else
      lv_obj_clear_state(settingsNextButton, LV_STATE_DISABLED);
  }
}

void settingsPreviousEvent(lv_event_t *event) {
  if (lv_event_get_code(event) == LV_EVENT_RELEASED &&
      settingsPageIndex > 0)
    showSettingsSubpage(settingsPageIndex - 1);
}

void settingsNextEvent(lv_event_t *event) {
  if (lv_event_get_code(event) == LV_EVENT_RELEASED &&
      settingsPageIndex < SETTINGS_PAGE_COUNT - 1)
    showSettingsSubpage(settingsPageIndex + 1);
}

void updateClockStyleCardSelection() {
  lv_obj_t *const cards[] = {digitalClockStyleCard, analogClockStyleCard,
                             valuesClockStyleCard};
  const uint8_t styles[] = {CLOCK_STYLE_DIGITAL, CLOCK_STYLE_ANALOG,
                            CLOCK_STYLE_VALUES};
  for (size_t index = 0; index < 3; ++index) {
    if (cards[index] == nullptr) continue;
    const bool selected = settingsSelectedClockStyle == styles[index];
    lv_obj_set_style_border_width(cards[index], selected ? 4 : 1, 0);
    lv_obj_set_style_border_color(
        cards[index], selected ? COLOR_OUTSIDE : COLOR_DIVIDER, 0);
  }
}

void clockStyleCardEvent(lv_event_t *event) {
  if (lv_event_get_code(event) != LV_EVENT_SHORT_CLICKED) return;
  settingsSelectedClockStyle = static_cast<uint8_t>(
      reinterpret_cast<uintptr_t>(lv_event_get_user_data(event)));
  updateClockStyleCardSelection();
}

void drawClockStylePreviewEvent(lv_event_t *event) {
  if (lv_event_get_code(event) != LV_EVENT_DRAW_MAIN) return;
  lv_obj_t *preview = lv_event_get_target(event);
  lv_draw_ctx_t *drawContext = lv_event_get_draw_ctx(event);
  lv_area_t coordinates;
  lv_obj_get_coords(preview, &coordinates);
  const lv_point_t center = {
      static_cast<lv_coord_t>((coordinates.x1 + coordinates.x2) / 2),
      static_cast<lv_coord_t>((coordinates.y1 + coordinates.y2) / 2),
  };
  const uint8_t style = static_cast<uint8_t>(
      reinterpret_cast<uintptr_t>(lv_event_get_user_data(event)));
  const AnalogDrawTarget target = {drawContext, nullptr};
  // Náhledy byly kresleny na 136 px široké kartě; tři karty se na kulatý
  // displej vejdou jen užší, takže se všechny poloměry škálují podle šířky.
  const float scale =
      static_cast<float>(coordinates.x2 - coordinates.x1 + 1) / 136.0f;
  const auto scaled = [scale](float value) {
    return static_cast<int>(std::lround(value * scale));
  };
  // Vodorovná čárka jako zástupný symbol textu v náhledu.
  const auto drawBar = [&](int offsetX, int offsetY, int halfWidth,
                           lv_color_t color, int thickness) {
    const lv_point_t from = {
        static_cast<lv_coord_t>(center.x + scaled(offsetX - halfWidth)),
        static_cast<lv_coord_t>(center.y + scaled(offsetY)),
    };
    const lv_point_t to = {
        static_cast<lv_coord_t>(center.x + scaled(offsetX + halfWidth)),
        from.y,
    };
    drawAnalogLine(target, from, to, color, thickness);
  };

  drawAnalogCircle(target, center, scaled(62), LV_COLOR_MAKE(8, 13, 17));
  drawAnalogArc(target, center, scaled(60),
                style == CLOCK_STYLE_ANALOG ? analogTone(0.65f)
                                            : COLOR_DIVIDER,
                2);

  if (style == CLOCK_STYLE_ANALOG) {
    for (uint8_t hour = 0; hour < 12; ++hour) {
      const bool cardinal = hour % 3 == 0;
      drawAnalogRadialLine(target, center, hour * 30.0f,
                           cardinal ? 49.0f * scale : 53.0f * scale,
                           57.0f * scale,
                           cardinal ? COLOR_ROOM : analogTone(0.7f),
                           cardinal ? 3 : 1);
    }
    drawAnalogLine(target, center,
                   analogPoint(center, 305.0f, 31.0f * scale), COLOR_TEXT, 6);
    drawAnalogLine(target, center, analogPoint(center, 50.0f, 45.0f * scale),
                   COLOR_TEXT, 4);
    drawAnalogLine(target, analogPoint(center, 180.0f, 13.0f * scale),
                   analogPoint(center, 180.0f, 51.0f * scale), analogTone(),
                   2);
    drawAnalogCircle(target, center, scaled(5), analogTone());
    drawAnalogCircle(target, center, scaled(2), COLOR_TEXT);
  } else if (style == CLOCK_STYLE_VALUES) {
    // Malý čas nahoře a mřížka 2 x 4 pod ním, ve stejném pořadí barev jako
    // na skutečné obrazovce.
    drawBar(0, -38, 20, COLOR_TEXT, 7);
    const lv_color_t columnColors[2] = {COLOR_OUTSIDE, COLOR_ROOM};
    for (int row = 0; row < 4; ++row) {
      for (int column = 0; column < 2; ++column) {
        const int offsetX = column == 0 ? -25 : 25;
        const int offsetY = -14 + row * 15;
        drawBar(offsetX, offsetY, 16, columnColors[column], 4);
      }
    }
  } else {
    const lv_point_t dividerFrom = {
        static_cast<lv_coord_t>(center.x + scaled(-42)),
        static_cast<lv_coord_t>(center.y + scaled(29)),
    };
    const lv_point_t dividerTo = {
        static_cast<lv_coord_t>(center.x + scaled(42)), dividerFrom.y,
    };
    drawAnalogLine(target, dividerFrom, dividerTo, COLOR_DIVIDER, 1);
    drawAnalogArc(target, center, scaled(54), COLOR_OUTSIDE, 2, LV_OPA_60);
  }
}

// Tři karty vedle sebe se musí vejít do kruhu o průměru 480 px: nejvzdálenější
// roh karty (144 + 66, 6 + 95) leží 233 px od středu, tedy uvnitř.
constexpr int CLOCK_STYLE_CARD_WIDTH = 132;
constexpr int CLOCK_STYLE_CARD_HEIGHT = 190;
constexpr int CLOCK_STYLE_CARD_PREVIEW = 104;

lv_obj_t *makeClockStyleCard(lv_obj_t *parent, uint8_t style, int x,
                             lv_obj_t **textLabel) {
  lv_obj_t *card = lv_btn_create(parent);
  lv_obj_set_size(card, CLOCK_STYLE_CARD_WIDTH, CLOCK_STYLE_CARD_HEIGHT);
  alignCenter(card, x, 6);
  lv_obj_set_style_radius(card, 20, 0);
  lv_obj_set_style_bg_color(card, LV_COLOR_MAKE(13, 18, 22), 0);
  lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
  lv_obj_set_style_shadow_width(card, 0, 0);
  lv_obj_set_style_pad_all(card, 0, 0);
  lv_obj_add_event_cb(card, clockStyleCardEvent, LV_EVENT_SHORT_CLICKED,
                      reinterpret_cast<void *>(static_cast<uintptr_t>(style)));

  lv_obj_t *preview = lv_obj_create(card);
  lv_obj_set_size(preview, CLOCK_STYLE_CARD_PREVIEW, CLOCK_STYLE_CARD_PREVIEW);
  alignCenter(preview, 0, -26);
  lv_obj_set_style_bg_opa(preview, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(preview, 0, 0);
  lv_obj_set_style_pad_all(preview, 0, 0);
  lv_obj_clear_flag(preview, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_clear_flag(preview, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(
      preview, drawClockStylePreviewEvent, LV_EVENT_DRAW_MAIN,
      reinterpret_cast<void *>(static_cast<uintptr_t>(style)));

  if (style == CLOCK_STYLE_DIGITAL) {
    lv_obj_t *time = makeLabel(preview, &lv_font_montserrat_20, COLOR_TEXT);
    lv_label_set_text(time, "10:09");
    alignCenter(time, 0, -15);
    lv_obj_t *date = makeLabel(preview, &lv_font_montserrat_12, COLOR_MUTED);
    lv_label_set_text(date, "SO 30. 8.");
    alignCenter(date, 0, 6);
    lv_obj_t *values =
        makeLabel(preview, &lv_font_montserrat_12, COLOR_OUTSIDE);
    lv_label_set_text(values, "22.4°  45%");
    alignCenter(values, 0, 24);
  }

  lv_obj_t *label = makeLabel(card, &clock_czech_16, COLOR_TEXT);
  if (textLabel != nullptr) *textLabel = label;
  lv_label_set_text(label,
                    style == CLOCK_STYLE_ANALOG   ? "ANALOGOVÉ"
                    : style == CLOCK_STYLE_VALUES ? "HODNOTY"
                                                  : "DIGITÁLNÍ");
  alignCenter(label, 0, 74);
  lv_obj_clear_flag(label, LV_OBJ_FLAG_CLICKABLE);
  return card;
}

lv_obj_t *makeSettingsSwitch(lv_obj_t *parent, const char *title, int y,
                             bool checked, lv_obj_t **titleLabel = nullptr) {
  lv_obj_t *label = makeLabel(parent, &clock_czech_16, COLOR_TEXT);
  if (titleLabel != nullptr) *titleLabel = label;
  lv_label_set_text(label, title);
  alignCenter(label, -55, y);
  lv_obj_t *control = lv_switch_create(parent);
  lv_obj_set_size(control, 54, 28);
  alignCenter(control, 132, y);
  lv_obj_set_style_bg_color(control, COLOR_DIVIDER, LV_PART_MAIN);
  lv_obj_set_style_bg_color(control, COLOR_AIR,
                            LV_PART_INDICATOR | LV_STATE_CHECKED);
  lv_obj_set_style_bg_color(control, COLOR_TEXT, LV_PART_KNOB);
  if (checked) lv_obj_add_state(control, LV_STATE_CHECKED);
  return control;
}

lv_obj_t *makeSettingsDropdown(lv_obj_t *parent, const char *title,
                               const char *options, int y, uint8_t selected,
                               int labelX = -92, int controlX = 95,
                               int controlWidth = 180,
                               int labelYOffset = 0,
                               bool centerText = false,
                               lv_obj_t **titleLabel = nullptr) {
  lv_obj_t *label = makeLabel(parent, &clock_czech_16, COLOR_TEXT);
  if (titleLabel != nullptr) *titleLabel = label;
  lv_label_set_text(label, title);
  alignCenter(label, labelX, y + labelYOffset);
  lv_obj_t *control = lv_dropdown_create(parent);
  lv_obj_set_size(control, controlWidth, 42);
  alignCenter(control, controlX, y);
  lv_dropdown_set_options(control, options);
  lv_dropdown_set_symbol(control, centerText ? nullptr : "v");
  lv_dropdown_set_selected(control, selected);
  lv_obj_set_style_bg_color(control, COLOR_DIVIDER, 0);
  lv_obj_set_style_text_color(control, COLOR_TEXT, 0);
  lv_obj_set_style_text_font(control, &clock_czech_16, 0);
  lv_obj_set_style_text_font(lv_dropdown_get_list(control), &clock_czech_16, 0);
  if (centerText) {
    lv_obj_set_style_text_align(control, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_align(lv_dropdown_get_list(control),
                                LV_TEXT_ALIGN_CENTER, 0);
  }
  return control;
}

void firmwareCheckEvent(lv_event_t *event) {
  if (lv_event_get_code(event) == LV_EVENT_SHORT_CLICKED &&
      firmwareCheckCallback != nullptr) firmwareCheckCallback();
}

void firmwareInstallEvent(lv_event_t *event) {
  if (lv_event_get_code(event) == LV_EVENT_SHORT_CLICKED &&
      firmwareInstallCallback != nullptr) firmwareInstallCallback();
}

void createSettingsPage(lv_obj_t *screen) {
  settingsPage = lv_obj_create(screen);
  lv_obj_set_size(settingsPage, 480, 480);
  lv_obj_center(settingsPage);
  lv_obj_set_style_bg_color(settingsPage, COLOR_BACKGROUND, 0);
  lv_obj_set_style_bg_opa(settingsPage, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(settingsPage, 0, 0);
  lv_obj_set_style_pad_all(settingsPage, 0, 0);
  lv_obj_set_style_radius(settingsPage, 0, 0);
  lv_obj_clear_flag(settingsPage, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t *settingsRing = lv_obj_create(settingsPage);
  lv_obj_set_size(settingsRing, 474, 474);
  lv_obj_center(settingsRing);
  lv_obj_set_style_radius(settingsRing, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_opa(settingsRing, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(settingsRing, 3, 0);
  lv_obj_set_style_border_color(settingsRing, COLOR_DIVIDER, 0);
  lv_obj_clear_flag(settingsRing, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_clear_flag(settingsRing, LV_OBJ_FLAG_CLICKABLE);

  settingsPreviousButton = lv_btn_create(settingsPage);
  lv_obj_set_size(settingsPreviousButton, 58, 50);
  alignCenter(settingsPreviousButton, -58, -184);
  lv_obj_set_style_bg_color(settingsPreviousButton, COLOR_ROOM, 0);
  lv_obj_set_style_bg_opa(settingsPreviousButton, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(settingsPreviousButton, 25, 0);
  lv_obj_set_style_shadow_width(settingsPreviousButton, 0, 0);
  lv_obj_set_style_border_width(settingsPreviousButton, 0, 0);
  lv_obj_add_event_cb(settingsPreviousButton, settingsPreviousEvent,
                      LV_EVENT_RELEASED, nullptr);
  lv_obj_t *previousLabel =
      makeLabel(settingsPreviousButton, &lv_font_montserrat_28, COLOR_BACKGROUND);
  lv_label_set_text(previousLabel, LV_SYMBOL_LEFT);
  lv_obj_center(previousLabel);
  lv_obj_clear_flag(previousLabel, LV_OBJ_FLAG_CLICKABLE);

  settingsNextButton = lv_btn_create(settingsPage);
  lv_obj_set_size(settingsNextButton, 58, 50);
  alignCenter(settingsNextButton, 58, -184);
  lv_obj_set_style_bg_color(settingsNextButton, COLOR_ROOM, 0);
  lv_obj_set_style_bg_opa(settingsNextButton, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(settingsNextButton, 25, 0);
  lv_obj_set_style_shadow_width(settingsNextButton, 0, 0);
  lv_obj_set_style_border_width(settingsNextButton, 0, 0);
  lv_obj_add_event_cb(settingsNextButton, settingsNextEvent,
                      LV_EVENT_RELEASED, nullptr);
  lv_obj_t *nextLabel =
      makeLabel(settingsNextButton, &lv_font_montserrat_28, COLOR_BACKGROUND);
  lv_label_set_text(nextLabel, LV_SYMBOL_RIGHT);
  lv_obj_center(nextLabel);
  lv_obj_clear_flag(nextLabel, LV_OBJ_FLAG_CLICKABLE);

  settingsPageNumberLabel =
      makeLabel(settingsPage, &lv_font_montserrat_28, COLOR_TEXT);
  lv_label_set_text(settingsPageNumberLabel, "1");
  alignCenter(settingsPageNumberLabel, 0, -184);

  for (lv_obj_t *&content : settingsContent) {
    content = lv_obj_create(settingsPage);
    lv_obj_set_size(content, 430, 315);
    alignCenter(content, 0, -5);
    lv_obj_set_style_bg_opa(content, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(content, 0, 0);
    lv_obj_set_style_pad_all(content, 0, 0);
    lv_obj_clear_flag(content, LV_OBJ_FLAG_SCROLLABLE);
  }

  clockStyleTitleLabel =
      makeLabel(settingsContent[0], &clock_czech_16, COLOR_MUTED);
  lv_label_set_text(clockStyleTitleLabel, "TYP HODIN");
  alignCenter(clockStyleTitleLabel, 0, -132);
  digitalClockStyleCard = makeClockStyleCard(
      settingsContent[0], CLOCK_STYLE_DIGITAL, -144, &digitalClockStyleLabel);
  analogClockStyleCard = makeClockStyleCard(
      settingsContent[0], CLOCK_STYLE_ANALOG, 0, &analogClockStyleLabel);
  valuesClockStyleCard = makeClockStyleCard(
      settingsContent[0], CLOCK_STYLE_VALUES, 144, &valuesClockStyleLabel);
  updateClockStyleCardSelection();

  dayBrightnessTitleLabel =
      makeLabel(settingsContent[1], &clock_czech_16, COLOR_ROOM);
  lv_label_set_text(dayBrightnessTitleLabel, "DENNÍ JAS");
  alignCenter(dayBrightnessTitleLabel, -55, -72);

  dayBrightnessValueLabel =
      makeLabel(settingsContent[1], &lv_font_montserrat_28, COLOR_TEXT);
  updateBrightnessLabel(dayBrightnessValueLabel, savedDayBrightness, 105, -72);

  dayBrightnessSlider = lv_slider_create(settingsContent[1]);
  lv_obj_set_size(dayBrightnessSlider, 330, 20);
  alignCenter(dayBrightnessSlider, 0, -40);
  lv_slider_set_range(dayBrightnessSlider, 1, 100);
  lv_slider_set_value(dayBrightnessSlider, savedDayBrightness, LV_ANIM_OFF);
  lv_obj_set_style_bg_color(dayBrightnessSlider, COLOR_DIVIDER, LV_PART_MAIN);
  lv_obj_set_style_bg_opa(dayBrightnessSlider, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_set_style_bg_color(dayBrightnessSlider, COLOR_ROOM,
                            LV_PART_INDICATOR);
  lv_obj_set_style_bg_opa(dayBrightnessSlider, LV_OPA_COVER,
                          LV_PART_INDICATOR);
  lv_obj_set_style_bg_color(dayBrightnessSlider, COLOR_TEXT, LV_PART_KNOB);
  lv_obj_set_style_pad_all(dayBrightnessSlider, 5, LV_PART_KNOB);
  lv_obj_add_event_cb(dayBrightnessSlider, brightnessSliderEvent, LV_EVENT_ALL,
                      nullptr);

  nightBrightnessTitleLabel =
      makeLabel(settingsContent[1], &clock_czech_16, COLOR_OUTSIDE);
  lv_label_set_text(nightBrightnessTitleLabel, "NOČNÍ JAS");
  alignCenter(nightBrightnessTitleLabel, -55, 8);

  nightBrightnessValueLabel =
      makeLabel(settingsContent[1], &lv_font_montserrat_28, COLOR_TEXT);
  updateBrightnessLabel(nightBrightnessValueLabel, savedNightBrightness, 105, 8);

  nightBrightnessSlider = lv_slider_create(settingsContent[1]);
  lv_obj_set_size(nightBrightnessSlider, 330, 20);
  alignCenter(nightBrightnessSlider, 0, 40);
  lv_slider_set_range(nightBrightnessSlider, 1, 100);
  lv_slider_set_value(nightBrightnessSlider, savedNightBrightness, LV_ANIM_OFF);
  lv_obj_set_style_bg_color(nightBrightnessSlider, COLOR_DIVIDER, LV_PART_MAIN);
  lv_obj_set_style_bg_opa(nightBrightnessSlider, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_set_style_bg_color(nightBrightnessSlider, COLOR_OUTSIDE,
                            LV_PART_INDICATOR);
  lv_obj_set_style_bg_opa(nightBrightnessSlider, LV_OPA_COVER,
                          LV_PART_INDICATOR);
  lv_obj_set_style_bg_color(nightBrightnessSlider, COLOR_TEXT, LV_PART_KNOB);
  lv_obj_set_style_pad_all(nightBrightnessSlider, 5, LV_PART_KNOB);
  lv_obj_add_event_cb(nightBrightnessSlider, brightnessSliderEvent, LV_EVENT_ALL,
                      nullptr);

  automaticDayNightSwitch = makeSettingsSwitch(
      settingsContent[1], "AUTOMATICKY DEN/NOC", 92, automaticDayNightEnabled,
      &automaticDayNightTitleLabel);

  weatherIconModeDropdown = makeSettingsDropdown(
      settingsContent[2], "IKONY POČASÍ",
      "STATICKÉ MONOCHROMATICKÉ\nANIMOVANÉ FLAT\nANIMOVANÉ LINE\nANIMOVANÉ MONOCHROMATICKÉ",
      -54, selectedWeatherIconMode(), 0, 0, 360, -40, true,
      &weatherIconModeTitleLabel);
  secondModeDropdown = makeSettingsDropdown(
      settingsContent[2], "VTEŘINY", "VYPNUTO\nTEČKY\nLINKA\nKOMETA", 50,
      selectedSecondMode(), 0, 0, 360, -40, true, &secondModeTitleLabel);

  wifiAddressLabel = makeLabel(settingsContent[3], &lv_font_montserrat_16, COLOR_MUTED);
  lv_label_set_text(wifiAddressLabel, "IP: —");
  alignCenter(wifiAddressLabel, 0, -112);
  firmwareVersionLabel = makeLabel(settingsContent[3], &lv_font_montserrat_16, COLOR_MUTED);
  lv_label_set_text(firmwareVersionLabel, "FIRMWARE: —");
  alignCenter(firmwareVersionLabel, 0, -88);
  deviceInfoLabel = makeLabel(settingsContent[3], &clock_czech_16, COLOR_MUTED);
  lv_label_set_text(deviceInfoLabel, "");
  alignCenter(deviceInfoLabel, 0, -64);
  webModeDropdown = makeSettingsDropdown(
      settingsContent[3], "WEB", "10 MINUT\nVŽDY\nVYPNUTÝ", -24,
      selectedWebMode, -92, 95, 180, 0, false, &webModeTitleLabel);
  automaticUpdateSwitch = makeSettingsSwitch(
      settingsContent[3], "AUTOMATICKÉ OTA", 30,
      automaticFirmwareUpdateEnabled, &automaticUpdateTitleLabel);

  firmwareCheckButton = lv_btn_create(settingsContent[3]);
  lv_obj_set_size(firmwareCheckButton, 190, 42);
  alignCenter(firmwareCheckButton, 0, 88);
  lv_obj_set_style_radius(firmwareCheckButton, 21, 0);
  lv_obj_set_style_bg_color(firmwareCheckButton, COLOR_HUMIDITY, 0);
  lv_obj_add_event_cb(firmwareCheckButton, firmwareCheckEvent, LV_EVENT_SHORT_CLICKED, nullptr);
  firmwareCheckLabel =
      makeLabel(firmwareCheckButton, &clock_czech_16, COLOR_TEXT);
  lv_label_set_text(firmwareCheckLabel, "ZKONTROLOVAT");
  lv_obj_center(firmwareCheckLabel);

  firmwareInstallButton = lv_btn_create(settingsContent[3]);
  lv_obj_set_size(firmwareInstallButton, 190, 42);
  alignCenter(firmwareInstallButton, 0, 88);
  lv_obj_set_style_radius(firmwareInstallButton, 21, 0);
  lv_obj_set_style_bg_color(firmwareInstallButton, COLOR_AIR, 0);
  lv_obj_add_event_cb(firmwareInstallButton, firmwareInstallEvent,
                      LV_EVENT_SHORT_CLICKED, nullptr);
  firmwareInstallLabel =
      makeLabel(firmwareInstallButton, &clock_czech_16, COLOR_BACKGROUND);
  lv_label_set_text(firmwareInstallLabel, "AKTUALIZOVAT");
  lv_obj_center(firmwareInstallLabel);
  lv_obj_add_flag(firmwareInstallButton, LV_OBJ_FLAG_HIDDEN);
  firmwareStatusLabel = makeLabel(settingsContent[3], &clock_czech_16, COLOR_MUTED);
  lv_obj_set_width(firmwareStatusLabel, 360);
  lv_obj_set_style_text_align(firmwareStatusLabel, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_text(firmwareStatusLabel, "");
  alignCenter(firmwareStatusLabel, 0, 123);

  webPasswordTitleLabel =
      makeLabel(settingsContent[4], &clock_czech_16, COLOR_MUTED);
  webPasswordStateLabel =
      makeLabel(settingsContent[4], &lv_font_montserrat_28, COLOR_TEXT);
  webPasswordResetButton = lv_btn_create(settingsContent[4]);
  lv_obj_set_size(webPasswordResetButton, 240, 48);
  alignCenter(webPasswordResetButton, 0, -20);
  lv_obj_set_style_radius(webPasswordResetButton, 24, 0);
  lv_obj_set_style_shadow_width(webPasswordResetButton, 0, 0);
  lv_obj_set_style_border_width(webPasswordResetButton, 1, 0);
  lv_obj_set_style_border_color(webPasswordResetButton, COLOR_ERROR, 0);
  lv_obj_add_event_cb(webPasswordResetButton, webPasswordResetEvent,
                      LV_EVENT_SHORT_CLICKED, nullptr);
  webPasswordResetLabel =
      makeLabel(webPasswordResetButton, &clock_czech_16, COLOR_TEXT);
  lv_obj_clear_flag(webPasswordResetLabel, LV_OBJ_FLAG_CLICKABLE);
  webPasswordHintLabel =
      makeLabel(settingsContent[4], &clock_czech_16, COLOR_MUTED);
  lv_obj_set_width(webPasswordHintLabel, 360);
  lv_obj_set_style_text_align(webPasswordHintLabel, LV_TEXT_ALIGN_CENTER, 0);
  updateWebPasswordPage();

  lv_obj_t *cancelButton = lv_btn_create(settingsPage);
  settingsCancelButton = cancelButton;
  lv_obj_set_size(cancelButton, 64, 64);
  alignCenter(cancelButton, 50, 180);
  lv_obj_set_style_radius(cancelButton, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(cancelButton, COLOR_ERROR, 0);
  lv_obj_add_event_cb(cancelButton, cancelSettingsEvent, LV_EVENT_SHORT_CLICKED, nullptr);
  lv_obj_t *cancelLabel = makeLabel(cancelButton, &lv_font_montserrat_28, COLOR_TEXT);
  lv_label_set_text(cancelLabel, LV_SYMBOL_CLOSE);
  lv_obj_center(cancelLabel);

  lv_obj_t *saveButton = lv_btn_create(settingsPage);
  settingsSaveButton = saveButton;
  lv_obj_set_size(saveButton, 64, 64);
  alignCenter(saveButton, -50, 180);
  lv_obj_set_style_radius(saveButton, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(saveButton, COLOR_AIR, 0);
  lv_obj_add_event_cb(saveButton, saveSettingsEvent, LV_EVENT_SHORT_CLICKED, nullptr);
  lv_obj_t *saveLabel = makeLabel(saveButton, &lv_font_montserrat_28, COLOR_BACKGROUND);
  lv_label_set_text(saveLabel, LV_SYMBOL_OK);
  lv_obj_center(saveLabel);

  showSettingsSubpage(0);

  lv_obj_add_flag(settingsPage, LV_OBJ_FLAG_HIDDEN);
#if HODINY_BOARD_LCD7
  // Na 7" přes celou obrazovku: hlavička, sekce vlevo, obsah vpravo.
  lcd7::adaptSettings();
#endif
}
// Čas a datum hodnotové obrazovky se řídí stejnými barvami jako digitální
// ciferník, včetně červené noční palety.
void applyValuesPageColors() {
  if (valuesTimeLabel == nullptr || valuesDateLabel == nullptr) return;
  const bool redNight = redNightVisualEnabled();
  setTextColor(valuesTimeLabel,
               redNight ? COLOR_ERROR : configuredColor(timeColor));
  setTextColor(valuesDateLabel,
               redNight ? COLOR_ERROR : configuredColor(dateColor));
  if (valuesNamedayLabel != nullptr)
    setTextColor(valuesNamedayLabel,
                 redNight ? COLOR_ERROR : configuredColor(dateColor));
}

}  // namespace

uint8_t clockDashboardWeatherIconStyle(uint8_t configuredStyle) {
  const bool monochromeAnalogValues =
      analogLayoutEnabled() && analogMonochromeValuesEnabled;
  return redNightVisualEnabled() || monochromeAnalogValues
             ? CLOCK_WEATHER_ICON_STYLE_MONOCHROME
             : configuredStyle;
}

// Obrazovka CLOCK_STYLE_VALUES: malý čas nahoře, osm hodnot v mřížce 2 x 4 a
// devátá na středu pod mřížkou. Kruhový displej ubírá šířku u okrajů, proto
// jsou sloupce blíž ke středu a krajní řádky se drží dál od okraje než
// prostřední. Devátý řádek drží stejnou rozteč 60 px jako mřížka; uprostřed
// je kruh nejširší, takže mu okraj zbude stejný jako času nahoře.
constexpr int VALUE_SLOT_COLUMN_X[2] = {-104, 104};
constexpr int VALUE_SLOT_ROW_Y[4] = {-72, -12, 48, 108};
constexpr int VALUE_SLOT_BOTTOM_Y = 168;
constexpr int VALUE_SLOT_CELL_WIDTH = 190;
constexpr int VALUE_SLOT_TITLE_OFFSET_Y = -17;
// Prázdná baterie u názvu: tělo s obrysem a výstupek vpravo. Kreslí se
// obdélníky, protože písmo názvů žádný symbol baterie nemá.
constexpr int BATTERY_ICON_BODY_WIDTH = 18;
constexpr int BATTERY_ICON_HEIGHT = 10;
constexpr int BATTERY_ICON_CAP_WIDTH = 3;
constexpr int BATTERY_ICON_CAP_HEIGHT = 4;
constexpr int BATTERY_ICON_WIDTH =
    BATTERY_ICON_BODY_WIDTH + BATTERY_ICON_CAP_WIDTH;
constexpr int BATTERY_ICON_GAP = 6;
// O tolik se název zúží a posune doleva, aby název s ikonou zůstaly
// vystředěné v buňce a ikona nevyběhla z kulatého displeje.
constexpr int BATTERY_ICON_SPACE = BATTERY_ICON_WIDTH + BATTERY_ICON_GAP;

lv_obj_t *makeBatteryIcon(lv_obj_t *parent) {
  lv_obj_t *icon = lv_obj_create(parent);
  lv_obj_set_size(icon, BATTERY_ICON_WIDTH, BATTERY_ICON_HEIGHT);
  lv_obj_set_style_bg_opa(icon, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(icon, 0, 0);
  lv_obj_set_style_pad_all(icon, 0, 0);
  lv_obj_set_style_radius(icon, 0, 0);
  lv_obj_clear_flag(icon, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t *body = lv_obj_create(icon);
  lv_obj_set_size(body, BATTERY_ICON_BODY_WIDTH, BATTERY_ICON_HEIGHT);
  lv_obj_set_pos(body, 0, 0);
  lv_obj_set_style_bg_opa(body, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(body, 2, 0);
  lv_obj_set_style_border_color(body, COLOR_ERROR, 0);
  lv_obj_set_style_radius(body, 2, 0);
  lv_obj_set_style_pad_all(body, 0, 0);
  lv_obj_clear_flag(body, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t *cap = lv_obj_create(icon);
  lv_obj_set_size(cap, BATTERY_ICON_CAP_WIDTH, BATTERY_ICON_CAP_HEIGHT);
  lv_obj_set_pos(cap, BATTERY_ICON_BODY_WIDTH,
                 (BATTERY_ICON_HEIGHT - BATTERY_ICON_CAP_HEIGHT) / 2);
  lv_obj_set_style_bg_color(cap, COLOR_ERROR, 0);
  lv_obj_set_style_bg_opa(cap, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(cap, 0, 0);
  lv_obj_set_style_radius(cap, 1, 0);
  lv_obj_set_style_pad_all(cap, 0, 0);
  lv_obj_clear_flag(cap, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_add_flag(icon, LV_OBJ_FLAG_HIDDEN);
  return icon;
}

struct ValueSlotPosition {
  int x;
  int y;
};

ValueSlotPosition valueSlotPosition(size_t index) {
  if (index >= CLOCK_VALUE_GRID_SLOT_COUNT) return {0, VALUE_SLOT_BOTTOM_Y};
  return {VALUE_SLOT_COLUMN_X[index % 2], VALUE_SLOT_ROW_Y[index / 2]};
}

// Čidlo slotu mlčí: Home Assistant ho hlásí jako odpojené, nebo má baterii
// na nule. HA dál drží poslední hodnotu, na hodinách patří pomlčky.
bool slotSensorDead(size_t index) {
  if (index >= CLOCK_VALUE_SLOT_COUNT) return false;
  if (((currentValues.slotOfflineMask | currentValues.slotBatteryOfflineMask) >>
       index) & 1UL)
    return true;
  const float battery = currentValues.slotBatteryPercent[index];
  return !std::isnan(battery) && battery <= CLOCK_DEAD_BATTERY_PERCENT;
}

float valueSlotReading(size_t index) {
  const float slotValue = currentValues.slotValues[index];
  if (!std::isnan(slotValue)) return slotValue;
  // Slot s vlastní entitou z Home Assistantu, která zrovna hodnotu nemá,
  // nesmí ukázat cizí veličinu z původní pozice (CO2 místo teploty).
  if (dashboardRuntimeConfig.dataSource != CLOCK_DATA_SOURCE_OPEN_METEO &&
      index < CLOCK_VALUE_SLOT_COUNT &&
      clockConfigValueSlot(dashboardRuntimeConfig, index).entityId[0] != '\0')
    return NAN;
  // Sloty 0-3 zrcadlí původní pozice, takže ukazují hodnotu i v režimu
  // Open-Meteo, kde se nečte z Home Assistantu a slotValues zůstávají prázdné.
  switch (index) {
    case 0: return currentValues.leftTemperatureC;
    case 1: return currentValues.rightTemperatureC;
    case 2: return currentValues.metricAValue;
    case 3: return currentValues.metricBValue;
    default: return NAN;
  }
}

void makeValuesPage(lv_obj_t *screen) {
  valuesPage = lv_obj_create(screen);
  lv_obj_set_size(valuesPage, 480, 480);
  lv_obj_center(valuesPage);
  // Průhledné pozadí nechá prosvítat vteřinový prstenec, stejně jako u
  // digitálního a analogového ciferníku. Podklad kreslí sama obrazovka.
  lv_obj_set_style_bg_opa(valuesPage, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(valuesPage, 0, 0);
  lv_obj_set_style_pad_all(valuesPage, 0, 0);
  lv_obj_set_style_radius(valuesPage, 0, 0);
  lv_obj_clear_flag(valuesPage, LV_OBJ_FLAG_SCROLLABLE);

  valuesTimeLabel = makeLabel(valuesPage, &lv_font_montserrat_48, COLOR_TEXT);
  lv_label_set_text(valuesTimeLabel, "--:--");
  alignCenter(valuesTimeLabel, 0, -168);
  valuesDateLabel = makeLabel(valuesPage, &clock_czech_16, COLOR_MUTED);
  lv_label_set_text(valuesDateLabel, "");
  alignCenter(valuesDateLabel, 0, -130);
  // Pod devátou hodnotou u spodního okraje; kruh je tu úzký, ale na blesk
  // a vzdálenost stačí.
  valuesLightningLabel =
      makeLabel(valuesPage, &lv_font_montserrat_16, COLOR_ERROR);
  lv_label_set_text(valuesLightningLabel, "");
  alignCenter(valuesLightningLabel, 0, 208);
  lv_obj_add_flag(valuesLightningLabel, LV_OBJ_FLAG_HIDDEN);

  valuesNamedayLabel = makeLabel(valuesPage, &clock_czech_16, COLOR_MUTED);
  lv_label_set_text(valuesNamedayLabel, "");
  alignCenter(valuesNamedayLabel, 0, -108);

  for (size_t index = 0; index < CLOCK_VALUE_PAGE_SLOT_COUNT; ++index) {
    const ValueSlotPosition position = valueSlotPosition(index);
    const int x = position.x;
    const int y = position.y;
    lv_obj_t *title = makeLabel(valuesPage, &clock_czech_16, COLOR_MUTED);
    lv_obj_set_width(title, VALUE_SLOT_CELL_WIDTH);
    lv_label_set_long_mode(title, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(title, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(title, "");
    alignCenter(title, x, y + VALUE_SLOT_TITLE_OFFSET_Y);
    valueSlotTitleLabels[index] = title;
    valueSlotBatteryIcons[index] = makeBatteryIcon(valuesPage);

    lv_obj_t *value = makeLabel(valuesPage, &lv_font_montserrat_28, COLOR_TEXT);
    lv_obj_set_width(value, VALUE_SLOT_CELL_WIDTH);
    lv_label_set_long_mode(value, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(value, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(value, "--");
    alignCenter(value, x, y + 11);
    valueSlotValueLabels[index] = value;
  }

  makeChildrenTapThrough(valuesPage);
  lv_obj_add_flag(valuesPage, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_flag(valuesPage, LV_OBJ_FLAG_HIDDEN);
}

// Popis jedné buňky. Sloty mají vlastní entitu jen v režimu Home Assistant;
// v režimu Open-Meteo se sloty 0-3 kreslí z původních čtyř pozic, které
// clockDashboardApplyConfiguration už přemapovala na názvy, jednotky a
// desetinná místa Open-Meteo, případně TMEP. Bez toho by mřížka ukazovala
// jména a jednotky zděděná po Home Assistantu.
struct ValueSlotDisplay {
  const char *name;
  const char *suffix;
  uint8_t decimals;
  const ClockMetricColorScale *colorScale;
};

ValueSlotDisplay valueSlotDisplay(size_t index,
                                  const ClockValueSlotConfig &slot) {
  const bool openMeteo =
      dashboardRuntimeConfig.dataSource == CLOCK_DATA_SOURCE_OPEN_METEO;
  if (!openMeteo || index > 3) {
    return {slot.name[0] != '\0' ? slot.name : slot.preset, slot.suffix,
            slot.decimals, &slot.colorScale};
  }
  switch (index) {
    case 0:
      return {dashboardRuntimeConfig.openMeteoSlots[0].name, outsideUnit,
              outsideDecimals, &leftValueColorScale};
    case 1:
      return {dashboardRuntimeConfig.openMeteoSlots[1].name, roomUnit,
              roomDecimals, &rightValueColorScale};
    case 2:
      return {metricAConfig.name, metricAConfig.suffix, metricAConfig.decimals,
              &metricAColorScale};
    default:
      return {metricBConfig.name, metricBConfig.suffix, metricBConfig.decimals,
              &metricBColorScale};
  }
}

// Přepíše devět buněk podle aktuální konfigurace a naměřených hodnot. Vypnutý
// slot zůstane prázdný, aby mřížka nedržela zbytek po dřívějším nastavení.
//
// Ikona slotu (slot.icon) se zatím nekreslí: písmo clock_icons_42 je vysoké
// 42 px, zatímco řádky mřížky mají rozteč 60 px a už je zabírá název s
// hodnotou. Doplnění vyžaduje menší řez ikon, ne úpravu tohoto souboru.
void updateValuesPage() {
  if (valuesPage == nullptr || !valuesLayoutEnabled()) return;
  const bool openMeteo =
      dashboardRuntimeConfig.dataSource == CLOCK_DATA_SOURCE_OPEN_METEO;
  for (size_t index = 0; index < CLOCK_VALUE_PAGE_SLOT_COUNT; ++index) {
    lv_obj_t *title = valueSlotTitleLabels[index];
    lv_obj_t *value = valueSlotValueLabels[index];
    lv_obj_t *battery = valueSlotBatteryIcons[index];
    if (title == nullptr || value == nullptr || battery == nullptr) continue;
    const size_t slotIndex = index + activeValuesPage * CLOCK_VALUE_PAGE_SLOT_COUNT;
    const ClockValueSlotConfig &slot =
        clockConfigValueSlot(dashboardRuntimeConfig, slotIndex);
    // Sloty 4-8 nemají v režimu Open-Meteo odkud brát hodnotu ani kde se
    // nastavit, takže by zůstaly natrvalo prázdné.
    if (!slot.enabled || (openMeteo && index > 3)) {
      setObjectVisible(title, false);
      setObjectVisible(value, false);
      setObjectVisible(battery, false);
      continue;
    }
    setObjectVisible(title, true);
    setObjectVisible(value, true);

    const ValueSlotDisplay display = valueSlotDisplay(slotIndex, slot);
    lv_label_set_text(title, display.name);

    // Slabá baterie čidla: název se zúží a posune doleva, ikona sedí hned za
    // jeho textem, takže dvojice zůstane vystředěná v buňce. Open-Meteo žádné
    // entity nečte, proto tam baterie nikdy nesvítí.
    const float batteryPercent = currentValues.slotBatteryPercent[slotIndex];
    const bool batteryLow = !openMeteo && !std::isnan(batteryPercent) &&
                            batteryPercent < CLOCK_LOW_BATTERY_PERCENT;
    const ValueSlotPosition position = valueSlotPosition(index);
    const int titleY = position.y + VALUE_SLOT_TITLE_OFFSET_Y;
    setObjectVisible(battery, batteryLow);
    if (batteryLow) {
      const int titleWidth = VALUE_SLOT_CELL_WIDTH - BATTERY_ICON_SPACE;
      const int titleX = position.x - BATTERY_ICON_SPACE / 2;
      lv_obj_set_width(title, titleWidth);
      alignCenter(title, titleX, titleY);
      lv_point_t size;
      lv_txt_get_size(&size, display.name, &clock_czech_16, 0, 0, LV_COORD_MAX,
                      LV_TEXT_FLAG_NONE);
      const int textWidth = size.x < titleWidth ? size.x : titleWidth;
      alignCenter(battery,
                  titleX + textWidth / 2 + BATTERY_ICON_GAP +
                      BATTERY_ICON_WIDTH / 2,
                  titleY);
    } else {
      lv_obj_set_width(title, VALUE_SLOT_CELL_WIDTH);
      alignCenter(title, position.x, titleY);
    }

    // Vybitá baterie: Home Assistant podrží poslední naměřenou hodnotu, ta by
    // tu visela jako živá. Pomlčky říkají, že čidlo mlčí.
    const bool batteryDead =
        !openMeteo && slotSensorDead(slotIndex);
    const float reading = batteryDead ? NAN : valueSlotReading(slotIndex);
    char number[16];
    formatMetricValue(number, sizeof(number), reading, display.decimals);
    char suffix[CLOCK_METRIC_SUFFIX_LENGTH];
    strlcpy(suffix, display.suffix, sizeof(suffix));
    normalizeMicroSign(suffix);
    char text[16 + CLOCK_METRIC_SUFFIX_LENGTH + 2];
    if (std::isnan(reading) || suffix[0] == '\0') {
      snprintf(text, sizeof(text), "%s", number);
    } else {
      snprintf(text, sizeof(text), "%s %s", number, suffix);
    }
    lv_label_set_text(value, text);

    if (redNightVisualEnabled()) {
      setTextColor(value, COLOR_ERROR);
      setTextColor(title, COLOR_ERROR);
    } else {
      setTextColor(value, metricColorForValue(reading, *display.colorScale));
      setTextColor(title, COLOR_MUTED);
    }
  }
}

// ---- Retro LCD a prstenec předpovědi (schéma 59) -------------------------

// Hodnota slotu pro retro LCD a segmentový ukazatel: stejné jméno, jednotka
// i desetinná místa jako na obrazovce hodnot. Vybitá baterie čidla dává
// pomlčky, stejně jako tam.
float retroSlotReading(size_t index) {
  if (index >= CLOCK_VALUE_SLOT_COUNT) return NAN;
  const bool openMeteo =
      dashboardRuntimeConfig.dataSource == CLOCK_DATA_SOURCE_OPEN_METEO;
  if (openMeteo && index % CLOCK_VALUE_PAGE_SLOT_COUNT > 3) return NAN;
  if (!openMeteo && slotSensorDead(index)) return NAN;
  return valueSlotReading(index);
}

void retroSlotValue(uint8_t source, uint8_t digits, RetroLcdValue &out,
                    char *unit, size_t unitCapacity) {
  out = {"", "", NAN, 0, digits, false};
  if (source == CLOCK_RETRO_SOURCE_WEATHER) {
    out.weather = true;
    return;
  }
  if (source >= CLOCK_VALUE_SLOT_COUNT) return;
  const ClockValueSlotConfig &slot =
      clockConfigValueSlot(dashboardRuntimeConfig, source);
  const ValueSlotDisplay display = valueSlotDisplay(source, slot);
  strlcpy(unit, display.suffix, unitCapacity);
  normalizeMicroSign(unit);
  out.name = display.name;
  out.unit = unit;
  out.decimals = display.decimals;
  out.value = retroSlotReading(source);
}

// Počet a pořadí teček obrazovek, stejně jako tečky na 7".
void retroScreenDots(uint8_t &count, uint8_t &active) {
  count = 0;
  active = 0;
  for (uint8_t position = 0; position < SCREEN_DOT_COUNT; ++position) {
    const uint8_t screen = clockConfigScreenAt(dashboardRuntimeConfig, position);
    if (!screenAvailable(screen)) continue;
    if (screen == activeScreen) active = count;
    ++count;
  }
}

// Plní retro LCD ze smyčky. Modul sám pozná, co se změnilo, a překreslí jen
// to; hodnoty stačí obnovit čtyřikrát za vteřinu, čas při každém průchodu.
void updateRetroFace(bool force = false) {
  if (retroLcdObject() == nullptr || !retroLayoutEnabled() ||
      !dashboardRuntimeConfigAvailable)
    return;
  const time_t now = time(nullptr);
  struct tm local = {};
  const bool timeValid = now > 1700000000 && localtime_r(&now, &local) != nullptr;
  retroLcdSetTime(local, timeValid);
  static uint32_t lastValuesAt = 0;
  const uint32_t ms = millis();
  if (!force && ms - lastValuesAt < 250) return;
  lastValuesAt = ms;
  const ClockFacesConfig &faces = dashboardRuntimeConfig.faces;
  retroLcdSetColors(faces.retroBackgroundColor, faces.retroForegroundColor,
                    faces.retroGhostPercent, redNightVisualEnabled());
  retroLcdSetOptions(faces.retroDateFormat, faces.retroFixedWeekday,
                     faces.retroSeconds, dashboardRuntimeConfig.showLeadingHourZero,
                     englishLanguage());
  char units[2][CLOCK_METRIC_SUFFIX_LENGTH];
  const uint8_t sources[2] = {faces.retroLeftSource, faces.retroRightSource};
  const uint8_t digits[2] = {faces.retroLeftDigits, faces.retroRightDigits};
  for (uint8_t i = 0; i < 2; ++i) {
    RetroLcdValue value;
    retroSlotValue(sources[i], digits[i], value, units[i], sizeof(units[i]));
    retroLcdSetValue(i, value);
  }
  retroLcdSetWeatherIcon(
      weatherConfigured
          ? openWeatherIconForCode(currentValues.weatherCode,
                                   currentValues.weatherIsDay)
          : nullptr);
  if (faces.retroBarSource < CLOCK_VALUE_SLOT_COUNT) {
    RetroLcdValue bar;
    char unit[CLOCK_METRIC_SUFFIX_LENGTH];
    retroSlotValue(faces.retroBarSource, 3, bar, unit, sizeof(unit));
    char label[CLOCK_METRIC_NAME_LENGTH + CLOCK_METRIC_SUFFIX_LENGTH + 4];
    if (unit[0] != '\0')
      snprintf(label, sizeof(label), "%s (%s)", bar.name, unit);
    else
      strlcpy(label, bar.name, sizeof(label));
    retroLcdSetBar(label, bar.value, faces.retroBarMin, faces.retroBarMax,
                   faces.retroBarSegments);
  } else {
    retroLcdSetBar(nullptr, NAN, 0, 100, faces.retroBarSegments);
  }
  retroLcdSetStatus(wifiConnected, webActive, currentValues.homeAssistantOnline,
                    homeAssistantStatusRelevant, lightningAlertActive);
  uint8_t count = 0, active = 0;
  retroScreenDots(count, active);
  retroLcdSetDots(count, active);
}

// Prstenec předpovědi jde kolem kulatého digitálního i analogového ciferníku
// (analogový je i na 7", vlevo). Digitální 7" má místo něj pás pod časem.
bool forecastFanFaceSupported() {
  if (analogLayoutEnabled()) return true;
  return !HODINY_BOARD_LCD7 && activeClockStyle == CLOCK_STYLE_DIGITAL;
}

bool forecastFanConfigured() {
  return dashboardRuntimeConfigAvailable &&
         dashboardRuntimeConfig.faces.forecastFanEnabled;
}

uint32_t forecastFanDataRevision = 0;

// Teplota z předpovědi na začátek dané hodiny (UTC sekundy), jinak NAN.
float forecastTemperatureAt(int64_t stamp) {
  if (!forecastDisplayedAvailable || forecastDisplayed == nullptr) return NAN;
  for (size_t i = 0; i < forecastDisplayed->hourCount; ++i) {
    const WeatherForecastHour &hour = forecastDisplayed->hours[i];
    if (hour.time == stamp) return hour.temperatureC;
    if (hour.time > stamp) break;
  }
  return NAN;
}

// Barvy pro 24 + 1 hodin od začátku té právě probíhající (pás na 7").
bool forecastStripColors(uint32_t *colors, int &minute) {
  const time_t now = time(nullptr);
  struct tm local = {};
  if (now < 1700000000 || localtime_r(&now, &local) == nullptr) return false;
  minute = local.tm_min;
  const int64_t first = static_cast<int64_t>(now) - now % 3600;
  bool any = false;
  for (int i = 0; i < FORECAST_STRIP_POINTS; ++i) {
    const float temperature = forecastTemperatureAt(first + i * 3600LL);
    any = any || std::isfinite(temperature);
    colors[i] = forecastFanTemperatureColor(temperature);
  }
  return any;
}

void placeForecastFanRing() {
  lv_obj_t *ring = forecastFanRingObject();
  if (ring == nullptr || dashboardContent == nullptr) return;
  if (analogLayoutEnabled() && analogDialLayer != nullptr) {
    // Nad ciferníkem z mezipaměti, pod hodnotami a ručičkami.
    if (lv_obj_get_parent(ring) != dashboardContent)
      lv_obj_set_parent(ring, dashboardContent);
    lv_obj_move_to_index(ring, lv_obj_get_index(analogDialLayer) + 1);
  } else {
    // Digitální obsah je posunutý o 10 px nahoru; prstenec patří ke středu
    // displeje, pod vteřinové tečky.
    if (lv_obj_get_parent(ring) != dashboardScreen)
      lv_obj_set_parent(ring, dashboardScreen);
    lv_obj_move_background(ring);
  }
  lv_obj_set_pos(ring, 0, 0);
}

void maintainForecastFan() {
  lv_obj_t *ring = forecastFanRingObject();
  if (ring == nullptr) return;
  static time_t keyMinute = 0;
  static uint32_t keyRevision = UINT32_MAX;
  static uint8_t keySectors = 0;
  static bool keyValid = false;
  // Vypnutý prstenec, nebo ciferník, který ho nemá (7" digitální má místo
  // něj pás, hodnoty a retro LCD nic): mezikruží se nedrží ani nedopočítává.
  if (!forecastFanConfigured() || !forecastFanFaceSupported()) {
    if (!lv_obj_has_flag(ring, LV_OBJ_FLAG_HIDDEN))
      lv_obj_add_flag(ring, LV_OBJ_FLAG_HIDDEN);
    forecastFanRingRelease();
    // Po návratu se klíč nastaví hned, ne až v další minutě.
    keyRevision = UINT32_MAX;
    return;
  }
  static uint8_t placedStyle = 0xFF;
  if (placedStyle != activeClockStyle) {
    placedStyle = activeClockStyle;
    placeForecastFanRing();
  }
  const bool shown = activeScreen == DASHBOARD_SCREEN_CLOCK && !settingsVisible &&
                     !redNightVisualEnabled();
  const time_t now = time(nullptr);
  const uint8_t sectors = dashboardRuntimeConfig.faces.forecastFanHours;
  if (now / 60 != keyMinute || keyRevision != forecastFanDataRevision ||
      keySectors != sectors) {
    keyMinute = now / 60;
    keyRevision = forecastFanDataRevision;
    keySectors = sectors;
    struct tm local = {};
    const bool timeValid = now > 1700000000 && localtime_r(&now, &local) != nullptr;
    float temperatures[FORECAST_FAN_MAX_SECTORS];
    bool any = false;
    const int64_t first = static_cast<int64_t>(now) - now % 3600 + 3600;
    for (int i = 0; i < sectors; ++i) {
      temperatures[i] = timeValid ? forecastTemperatureAt(first + i * 3600LL) : NAN;
      any = any || std::isfinite(temperatures[i]);
    }
    keyValid = timeValid && any;
    ForecastFanKey key;
    forecastFanBuildKey(temperatures, sectors, local.tm_hour, local.tm_min,
                        keyValid, key);
    forecastFanRingSetKey(key);
  }
  // Bez předpovědi prstenec nesvítí šedě, prostě není.
  const bool visible = shown && keyValid;
  const bool done = forecastFanRingMaintain(visible);
  const bool reveal = visible && done;
  if (reveal == lv_obj_has_flag(ring, LV_OBJ_FLAG_HIDDEN)) {
    if (reveal) lv_obj_clear_flag(ring, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(ring, LV_OBJ_FLAG_HIDDEN);
  }
}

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
                        ForecastVisibilityCallback forecastVisibility) {
  // Modely obrazovek hned na začátku, než se PSRAM rozdrobí.
  viewModels();
  savedDayBrightness = constrain(dayBrightness, 1, 100);
  savedNightBrightness = constrain(nightBrightness, 1, 100);
  automaticDayNightEnabled = automaticDayNight;
  brightnessPreviewCallback = brightnessPreview;
  settingsOpenCallback = settingsOpen;
  settingsSaveCallback = settingsSave;
  firmwareCheckCallback = firmwareCheck;
  firmwareInstallCallback = firmwareInstall;
  radarVisibilityCallback = radarVisibility;
  radarRangeCallback = radarRange;
  rssVisibilityCallback = rssVisibility;
  forecastVisibilityCallback = forecastVisibility;
  // Pozadí patří celé obrazovce, stránky jevišti (na 7" vpravo od pruhu).
  lv_obj_set_style_bg_color(lv_scr_act(), COLOR_BACKGROUND, 0);
  lv_obj_set_style_bg_opa(lv_scr_act(), LV_OPA_COVER, 0);
  lv_obj_clear_flag(lv_scr_act(), LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_t *screen = displayDriverStage();
  dashboardScreen = screen;

  // Prstenec předpovědi pod vteřinovými tečkami (u analogového ciferníku se
  // přestěhuje nad ciferník, placeForecastFanRing).
  forecastFanRingCreate(screen);
  makeSecondRing(screen);

  dashboardContent = lv_obj_create(screen);
  lv_obj_set_size(dashboardContent, 480, 480);
  lv_obj_set_pos(dashboardContent, 0, analogLayoutEnabled() ? 0 : -10);
  lv_obj_set_style_bg_opa(dashboardContent, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(dashboardContent, 0, 0);
  lv_obj_set_style_pad_all(dashboardContent, 0, 0);
  lv_obj_set_style_radius(dashboardContent, 0, 0);
  lv_obj_clear_flag(dashboardContent, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(dashboardContent, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_t *content = dashboardContent;

  timeLabel = makeLabel(content, &lv_font_montserrat_48, COLOR_TEXT);
  lv_label_set_recolor(timeLabel, true);
  lv_label_set_text(timeLabel, "--:--");
  alignCenter(timeLabel, 0, -105);

  dateLabel = makeLabel(content, &clock_czech_18, COLOR_MUTED);
  lv_obj_set_style_text_letter_space(dateLabel, 4, 0);
  lv_label_set_text(dateLabel, "");
  alignCenter(dateLabel, 0, -43);

  // Jmeniny pod datem. Font clock_czech má jen velká písmena s diakritikou,
  // proto jsou jména v tabulce už velkými písmeny.
  namedayLabel = makeLabel(content, &clock_czech_16, COLOR_MUTED);
  lv_obj_set_style_text_letter_space(namedayLabel, 2, 0);
  lv_label_set_text(namedayLabel, "");
  alignCenter(namedayLabel, 0, -20);
  // Kulatý kód datum a jmeniny nikde neodkrývá, stačí je na 7" schovat tady.
  setDialInfoVisible(dateLabel, true);
  setDialInfoVisible(namedayLabel, true);

  outsideTitleLabel = makeLabel(content, &clock_czech_20, COLOR_OUTSIDE);
  lv_obj_set_style_text_letter_space(outsideTitleLabel, 2, 0);
  lv_label_set_text(outsideTitleLabel, "VENKU");
  alignCenter(outsideTitleLabel, -122, 5);

  roomTitleLabel = makeLabel(content, &clock_czech_20, COLOR_ROOM);
  lv_obj_set_style_text_letter_space(roomTitleLabel, 2, 0);
  lv_label_set_text(roomTitleLabel, "MÍSTNOST");
  alignCenter(roomTitleLabel, 127, 5);

  outsideIntegerLabel = makeLabel(content, &lv_font_montserrat_48, COLOR_OUTSIDE);
  outsideDecimalLabel = makeLabel(content, &lv_font_montserrat_32, COLOR_OUTSIDE);
  outsideUnitLabel = makeLabel(content, &clock_unit_24, COLOR_OUTSIDE);
  lv_label_set_text(outsideUnitLabel, "°C");

  roomIntegerLabel = makeLabel(content, &lv_font_montserrat_48, COLOR_ROOM);
  roomDecimalLabel = makeLabel(content, &lv_font_montserrat_32, COLOR_ROOM);
  roomUnitLabel = makeLabel(content, &clock_unit_24, COLOR_ROOM);
  lv_label_set_text(roomUnitLabel, "°C");

  weatherImage = lv_img_create(content);
  alignCenter(weatherImage, -142, 107);

  roomWeatherImage = lv_img_create(content);
  alignCenter(roomWeatherImage, 142, 107);
  lv_obj_add_flag(roomWeatherImage, LV_OBJ_FLAG_HIDDEN);

  weatherAnimation = lv_gif_create(content);
  alignCenter(weatherAnimation, -142, 107);
  lv_obj_add_flag(weatherAnimation, LV_OBJ_FLAG_HIDDEN);

  roomWeatherAnimation = lv_gif_create(content);
  alignCenter(roomWeatherAnimation, 142, 107);
  lv_obj_add_flag(roomWeatherAnimation, LV_OBJ_FLAG_HIDDEN);

  outsideIconLabel = makeLabel(content, &clock_icons_42, COLOR_OUTSIDE);
  lv_label_set_text(outsideIconLabel, "");
  alignCenter(outsideIconLabel, -142, 107);
  lv_obj_add_flag(outsideIconLabel, LV_OBJ_FLAG_HIDDEN);

  roomIconLabel = makeLabel(content, &clock_icons_42, COLOR_ROOM);
  lv_label_set_text(roomIconLabel, "\xEF\x80\x95");  // home (U+F015)
  alignCenter(roomIconLabel, 142, 107);

  // Digitální středový oblouk: dvě svislé nohy, horní půlkruh a krátký dřík.
  digitalAirArc = lv_arc_create(content);
  lv_obj_set_size(digitalAirArc, 196, 196);
  lv_arc_set_bg_angles(digitalAirArc, 180, 360);
  lv_arc_set_range(digitalAirArc, 0, 100);
  lv_arc_set_value(digitalAirArc, 0);
  lv_obj_remove_style(digitalAirArc, nullptr, LV_PART_KNOB);
  lv_obj_remove_style(digitalAirArc, nullptr, LV_PART_INDICATOR);
  lv_obj_set_style_arc_width(digitalAirArc, 3, LV_PART_MAIN);
  lv_obj_set_style_arc_color(digitalAirArc, COLOR_DIVIDER, LV_PART_MAIN);
  lv_obj_set_style_arc_rounded(digitalAirArc, false, LV_PART_MAIN);
  alignCenter(digitalAirArc, 0, 142);
  lv_obj_clear_flag(digitalAirArc, LV_OBJ_FLAG_CLICKABLE);

  digitalAirStem = makeDivider(content, 3, 34, 0, 28);
  digitalAirLeftLeg = makeDivider(content, 3, 34, -97, 158);
  digitalAirRightLeg = makeDivider(content, 3, 34, 96, 158);

  co2TitleLabel = makeLabel(content, &clock_czech_16, COLOR_AIR);
  lv_label_set_text(co2TitleLabel, "CO₂");
  alignCenter(co2TitleLabel, 0, 69);

  co2ValueLabel = makeLabel(content, &lv_font_montserrat_32, COLOR_AIR);

  co2UnitLabel = makeLabel(content, &clock_czech_16, COLOR_AIR);
  lv_label_set_text(co2UnitLabel, "ppm");

  digitalMetricDivider = makeDivider(content, 152, 2, 0, 121);

  humidityTitleLabel =
      makeLabel(content, &clock_czech_16, COLOR_HUMIDITY);
  lv_label_set_text(humidityTitleLabel, "VLHKOST");
  alignCenter(humidityTitleLabel, -43, 151);

  humidityValueLabel = makeLabel(content, &lv_font_montserrat_36, COLOR_HUMIDITY);
  alignCenter(humidityValueLabel, 34, 151);

  humidityUnitLabel =
      makeLabel(content, &clock_czech_20, COLOR_HUMIDITY);
  lv_label_set_text(humidityUnitLabel, "%");
  alignCenter(humidityUnitLabel, 73, 154);

  digitalBottomDivider = makeDivider(content, 286, 2, 0, 174);

  wifiStatusLabel = makeLabel(content, &lv_font_montserrat_16, COLOR_ERROR);
  lv_label_set_text(wifiStatusLabel, LV_SYMBOL_WIFI);

  statusLabel = makeLabel(content, &lv_font_montserrat_16, COLOR_ERROR);
  lv_label_set_text(statusLabel, LV_SYMBOL_HOME);

  webStatusLabel = makeLabel(content, &lv_font_montserrat_16, COLOR_OUTSIDE);
  lv_label_set_text(webStatusLabel, LV_SYMBOL_SETTINGS);
  lv_obj_add_flag(webStatusLabel, LV_OBJ_FLAG_HIDDEN);

  lightningStatusLabel =
      makeLabel(content, &lv_font_montserrat_16, COLOR_ERROR);
  lv_label_set_text(lightningStatusLabel, LV_SYMBOL_CHARGE);
  strlcpy(viewModels().lightning.text, LV_SYMBOL_CHARGE,
          sizeof(viewModels().lightning.text));
  lv_obj_add_flag(lightningStatusLabel, LV_OBJ_FLAG_HIDDEN);
  alignConnectionStatusIcons();

  createAnalogLayout(content);

  clockDashboardUpdate(values);
  makeChildrenTapThrough(dashboardContent);
#if !HODINY_BOARD_LCD7
  // 7" má vlastní meteoradar (ClockDashboardLcd7.h) s textem z modelu
  // RadarViewModel; kulatá stránka by tam jen držela objekty v PSRAM.
  createRadarPage(screen);
#endif
  createRssPage(screen);
  createSettingsPage(screen);

  firmwareUpdateOverlay = lv_obj_create(screen);
  lv_obj_set_size(firmwareUpdateOverlay, 480, 480);
  lv_obj_set_pos(firmwareUpdateOverlay, 0, 0);
  lv_obj_set_style_bg_color(firmwareUpdateOverlay, COLOR_BACKGROUND, 0);
  lv_obj_set_style_bg_opa(firmwareUpdateOverlay, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(firmwareUpdateOverlay, 0, 0);
  lv_obj_set_style_radius(firmwareUpdateOverlay, 0, 0);
  lv_obj_clear_flag(firmwareUpdateOverlay, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(firmwareUpdateOverlay, LV_OBJ_FLAG_HIDDEN);
  firmwareUpdateTitleLabel =
      makeLabel(firmwareUpdateOverlay, &lv_font_montserrat_32, COLOR_TEXT);
  lv_obj_set_width(firmwareUpdateTitleLabel, 460);
  lv_obj_set_style_text_align(firmwareUpdateTitleLabel, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_text(firmwareUpdateTitleLabel, "AKTUALIZACE FIRMWARE");
  alignCenter(firmwareUpdateTitleLabel, 0, -38);
  firmwareUpdateCountdownLabel =
      makeLabel(firmwareUpdateOverlay, &lv_font_montserrat_48, COLOR_TEXT);
  lv_label_set_text(firmwareUpdateCountdownLabel, "5");
  alignCenter(firmwareUpdateCountdownLabel, 0, 35);
  makeValuesPage(screen);
#if !HODINY_BOARD_LCD7
  retroLcdCreate(screen, 0, 0);
#endif
  if (primaryClockPage() != dashboardContent) {
    lv_obj_add_flag(dashboardContent, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(primaryClockPage(), LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(primaryClockPage());
  }
  createScreenDots(screen);

  // Změna vzhledu musí znovu naplnit oba framebuffery celým shodným
  // ciferníkem. Teprve potom se vrátíme k částečnému direct-mode renderu.
  displayDriverSetPartialRefresh(partialRefreshLayout(), partialRefreshLayout());
#if HODINY_BOARD_LCD7
  memoryCensusCheckpoint("round-pages");
  lcd7::create();
  memoryCensusCheckpoint("lcd7-pages");
  lcd7::sync(true);
#endif
}

void clockDashboardApplyConfiguration(const ClockConfig &config) {
  dashboardRuntimeConfig = config;
  if (config.dataSource != CLOCK_DATA_SOURCE_HOME_ASSISTANT) activeValuesPage = 0;
  dashboardRuntimeConfigAvailable = true;
  radarFeatureAvailable = clockConfigRadarAvailable(config);
  radarStatusLineEnabled = config.radarStatusLine;
  clockDashboardSetRssAvailable(clockConfigRssAvailable(config));
  clockDashboardSetForecastAvailable(clockConfigForecastAvailable(config));
  clockDashboardSetPlanesAvailable(clockConfigPlanesAvailable(config));
  clockDashboardSetAgendaAvailable(clockConfigAgendaAvailable(config));
  clockDashboardSetSkyAvailable(clockConfigSkyAvailable(config));
  clockDashboardSetSchoolAvailable(clockConfigSchoolAvailable(config));
  clockDashboardSetSatellitesAvailable(clockConfigSatellitesAvailable(config));
  clockDashboardSetTrafficAvailable(clockConfigTrafficAvailable(config));
  clockDashboardSetControlsAvailable(clockConfigControlsAvailable(config));
  clockDashboardSetFamilyNewsAvailable(clockConfigFamilyNewsAvailable(config));
  // Vypínač úkolů mění rozvržení bez nového stažení.
  layoutSchoolPage();
  if (!radarFeatureAvailable && activeScreen == DASHBOARD_SCREEN_RADAR) {
    activeScreen = DASHBOARD_SCREEN_CLOCK;
    if (radarPage != nullptr) lv_obj_add_flag(radarPage, LV_OBJ_FLAG_HIDDEN);
    if (!settingsVisible && !firmwareUpdateActive) {
      lv_obj_clear_flag(primaryClockPage(), LV_OBJ_FLAG_HIDDEN);
      lv_obj_move_foreground(primaryClockPage());
    }
    if (radarVisibilityCallback != nullptr) radarVisibilityCallback(false);
  }
  language = constrain(config.language,
                       static_cast<uint8_t>(CLOCK_LANGUAGE_UNSET),
                       static_cast<uint8_t>(CLOCK_LANGUAGE_ENGLISH));
  applyDashboardLanguage();
  // Popisky Slunce a Měsíce se skládají podle jazyka.
  updateSkyPage();
  const bool wasRedNight = redNightVisualEnabled();
  const bool nightVisualChanged = nightVisualMode != config.nightVisualMode;
  nightVisualMode = config.nightVisualMode;
  metricAConfig = config.metricA;
  metricBConfig = config.metricB;
  leftValueConfig = config.leftValue;
  rightValueConfig = config.rightValue;
  normalizeMicroSign(leftValueConfig.suffix);
  normalizeMicroSign(rightValueConfig.suffix);
  normalizeMicroSign(metricAConfig.suffix);
  normalizeMicroSign(metricBConfig.suffix);
  leftValueColorScale = config.leftValueColorScale;
  rightValueColorScale = config.rightValueColorScale;
  metricAColorScale = config.metricAColorScale;
  metricBColorScale = config.metricBColorScale;
  const bool openMeteo = config.dataSource == CLOCK_DATA_SOURCE_OPEN_METEO;
  homeAssistantStatusRelevant = !openMeteo;
  const auto openMeteoUnit = [](const char *value) -> const char * {
    if (strcmp(value, "temperature_2m") == 0 ||
        strcmp(value, "apparent_temperature") == 0)
      return "°C";
    if (strcmp(value, "relative_humidity_2m") == 0 ||
        strcmp(value, "cloud_cover") == 0)
      return "%";
    if (strcmp(value, "pressure_msl") == 0 ||
        strcmp(value, "surface_pressure") == 0)
      return "hPa";
    if (strcmp(value, "wind_speed_10m") == 0 ||
        strcmp(value, "wind_gusts_10m") == 0)
      return "km/h";
    if (strcmp(value, "wind_direction_10m") == 0) return "°";
    if (strcmp(value, "snowfall") == 0) return "cm";
    if (strcmp(value, "precipitation") == 0 || strcmp(value, "rain") == 0 ||
        strcmp(value, "showers") == 0)
      return "mm";
    return "";
  };
  const auto slotUnit = [&](size_t index) -> const char * {
    return config.tmepSlots[index].enabled
               ? config.tmepSlots[index].unit
               : openMeteoUnit(config.openMeteoSlots[index].value);
  };
  const auto slotDecimals = [&](size_t index) -> uint8_t {
    return config.tmepSlots[index].decimals;
  };
  if (openMeteo) {
    clockConfigCopy(metricAConfig.name, sizeof(metricAConfig.name),
                    config.openMeteoSlots[2].name);
    clockConfigCopy(metricAConfig.suffix, sizeof(metricAConfig.suffix),
                    slotUnit(2));
    metricAConfig.decimals = slotDecimals(2);
    clockConfigCopy(metricBConfig.name, sizeof(metricBConfig.name),
                    config.openMeteoSlots[3].name);
    clockConfigCopy(metricBConfig.suffix, sizeof(metricBConfig.suffix),
                    slotUnit(3));
    metricBConfig.decimals = slotDecimals(3);
    metricAColorScale = ClockMetricColorScale{};
    metricAColorScale.points[0].color = config.openMeteoSlots[2].color;
    metricBColorScale = ClockMetricColorScale{};
    metricBColorScale.points[0].color = config.openMeteoSlots[3].color;
    leftValueColorScale = ClockMetricColorScale{};
    leftValueColorScale.points[0].color = config.openMeteoSlots[0].color;
    rightValueColorScale = ClockMetricColorScale{};
    rightValueColorScale.points[0].color = config.openMeteoSlots[1].color;
    strlcpy(outsideUnit, slotUnit(0), sizeof(outsideUnit));
    strlcpy(roomUnit, slotUnit(1), sizeof(roomUnit));
    outsideDecimals = slotDecimals(0);
    roomDecimals = slotDecimals(1);
  } else {
    strlcpy(outsideUnit, leftValueConfig.suffix, sizeof(outsideUnit));
    strlcpy(roomUnit, rightValueConfig.suffix, sizeof(roomUnit));
    outsideDecimals = leftValueConfig.decimals;
    roomDecimals = rightValueConfig.decimals;
  }
  automaticDayNightEnabled = config.automaticDayNight;
  const bool timeColonModeChanged =
      timeColonEffect != config.timeColonEffect;
  timeColonEffect = constrain(
      config.timeColonEffect, static_cast<uint8_t>(CLOCK_TIME_COLON_STEADY),
      static_cast<uint8_t>(CLOCK_TIME_COLON_FADE));
  secondRingEnabled = config.secondRingEnabled;
  secondEffect = constrain(
      config.secondEffect, static_cast<uint8_t>(CLOCK_SECOND_EFFECT_DOTS),
      static_cast<uint8_t>(CLOCK_SECOND_EFFECT_COMET));
  secondRingBackgroundColor = config.secondRingBackgroundColor & 0xFFFFFF;
  secondRingBackgroundBrightness = config.secondRingBackgroundBrightness;
  secondRingBackgroundDotSize =
      constrain(config.secondRingBackgroundDotSize, 1, 10);
  secondDotSize = constrain(config.secondDotSize, 1, 10);
  secondDotColor = config.secondDotColor & 0xFFFFFF;
  secondDotBrightness = config.secondDotBrightness;
  timeColor = config.timeColor & 0xFFFFFF;
  dateColor = config.dateColor & 0xFFFFFF;
  timeFont = constrain(config.timeFont,
                       static_cast<uint8_t>(CLOCK_TIME_FONT_BARLOW),
                       static_cast<uint8_t>(CLOCK_TIME_FONT_DOTO));
  lv_obj_set_style_text_font(timeLabel, configuredTimeFont(), 0);
  if (timeColonModeChanged) renderTimeColon(millis(), true);
  alignCenter(timeLabel, 0, -105);
  leftWeatherIconColor =
      (openMeteo ? config.openMeteoSlots[0].color
                 : config.leftWeatherIconColor) &
      0xFFFFFF;
  rightWeatherIconColor = config.rightWeatherIconColor & 0xFFFFFF;
  animatedWeatherIconsEnabled = config.animatedWeatherIcons;
  automaticFirmwareUpdateEnabled = config.automaticFirmwareUpdate;
  configuredWeatherIconStyle = constrain(
      config.weatherIconStyle,
      static_cast<uint8_t>(CLOCK_WEATHER_ICON_STYLE_MONOCHROME),
      static_cast<uint8_t>(CLOCK_WEATHER_ICON_STYLE_LINE));
  outsideUsesWeatherIcon = openMeteo || strcmp(config.leftSide.icon, "weather") == 0;
  roomUsesWeatherIcon = !openMeteo && strcmp(config.rightSide.icon, "weather") == 0;
  weatherConfigured = openMeteo || config.weatherEntityId[0] != '\0';
  outsideConfigured = openMeteo || config.leftSide.temperatureEntityId[0] != '\0';
  roomConfigured = openMeteo || config.rightSide.temperatureEntityId[0] != '\0';
  metricAConfigured = openMeteo || config.metricA.entityId[0] != '\0';
  metricBConfigured = openMeteo || config.metricB.entityId[0] != '\0';
  ensureWeatherAnimationDecoders();
  savedDayBrightness = constrain(config.dayBrightness, 1, 100);
  savedNightBrightness = constrain(config.nightBrightness, 1, 100);
  if (brightnessPreviewCallback != nullptr) {
    brightnessPreviewCallback(nightModeEnabled ? savedNightBrightness
                                               : savedDayBrightness);
  }
  renderSecondRing(millis());
  if (nightVisualChanged) {
    if (analogLayoutEnabled() && wasRedNight != redNightVisualEnabled()) {
      rebuildAnalogDialCache();
      if (analogDialLayer != nullptr) lv_obj_invalidate(analogDialLayer);
      invalidateAnalogHands();
    }
    applyDashboardColors();
  }
  lv_label_set_text(outsideTitleLabel, openMeteo
                                           ? config.openMeteoSlots[0].name
                                           : config.leftSide.name[0] == '\0'
                                           ? (englishLanguage() ? "ROOM" : "MÍSTNOST")
                                           : config.leftSide.name);
  alignCenter(outsideTitleLabel, -122, 5);
  setObjectVisible(outsideTitleLabel, outsideConfigured);
  setObjectVisible(outsideIntegerLabel, outsideConfigured);
  setObjectVisible(outsideDecimalLabel, outsideConfigured);
  setObjectVisible(outsideUnitLabel, outsideConfigured);
  lv_label_set_text(roomTitleLabel, openMeteo
                                        ? config.openMeteoSlots[1].name
                                        : config.rightSide.name[0] == '\0'
                                        ? (englishLanguage() ? "ROOM" : "MÍSTNOST")
                                        : config.rightSide.name);
  alignCenter(roomTitleLabel, 127, 5);
  setObjectVisible(roomTitleLabel, roomConfigured);
  setObjectVisible(roomIntegerLabel, roomConfigured);
  setObjectVisible(roomDecimalLabel, roomConfigured);
  setObjectVisible(roomUnitLabel, roomConfigured);
  lv_label_set_text(outsideUnitLabel, outsideUnit);
  lv_label_set_text(roomUnitLabel, roomUnit);
  const char *outsideIconGlyph = roomIconGlyph(openMeteo ? "weather" : config.leftSide.icon);
  lv_label_set_text(outsideIconLabel, outsideIconGlyph);
  if (!outsideConfigured || outsideIconGlyph[0] == '\0') {
    lv_obj_add_flag(outsideIconLabel, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_clear_flag(outsideIconLabel, LV_OBJ_FLAG_HIDDEN);
    alignCenter(outsideIconLabel, -142, 107);
  }
  const char *roomIconGlyphValue = roomIconGlyph(openMeteo ? "none" : config.rightSide.icon);
  lv_label_set_text(roomIconLabel, roomIconGlyphValue);
  if (!roomConfigured || roomIconGlyphValue[0] == '\0') {
    lv_obj_add_flag(roomIconLabel, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_clear_flag(roomIconLabel, LV_OBJ_FLAG_HIDDEN);
    alignCenter(roomIconLabel, 142, 107);
  }
  lv_label_set_text(co2TitleLabel, metricAConfig.name);
  lv_label_set_text(co2UnitLabel, metricAConfig.suffix);
  lv_label_set_text(humidityTitleLabel, metricBConfig.name);
  lv_label_set_text(humidityUnitLabel, metricBConfig.suffix);
  setObjectVisible(co2TitleLabel, metricAConfigured);
  setObjectVisible(co2ValueLabel, metricAConfigured);
  setObjectVisible(co2UnitLabel, metricAConfigured);
  setObjectVisible(humidityTitleLabel, metricBConfigured);
  setObjectVisible(humidityValueLabel, metricBConfigured);
  setObjectVisible(humidityUnitLabel, metricBConfigured);
  if (analogLayoutEnabled()) {
    lv_obj_clear_flag(analogDialLayer, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(analogHandsLayer, LV_OBJ_FLAG_HIDDEN);
    setDialInfoVisible(analogMetricDivider, true);
    lv_label_set_text(analogOutsideTitleLabel,
                      lv_label_get_text(outsideTitleLabel));
    lv_label_set_text(analogRoomTitleLabel, lv_label_get_text(roomTitleLabel));
    lv_label_set_text(analogMetricATitleLabel, metricAConfig.name);
    lv_label_set_text(analogMetricBTitleLabel, metricBConfig.name);
    alignCenter(analogOutsideTitleLabel, -112, -8);
    alignCenter(analogRoomTitleLabel, 112, -8);
    lv_obj_update_layout(analogMetricATitleLabel);
    lv_obj_update_layout(analogMetricBTitleLabel);
    lv_obj_update_layout(analogMetricAValueLabel);
    lv_obj_update_layout(analogMetricBValueLabel);
    lv_obj_update_layout(analogMetricAUnitLabel);
    lv_obj_update_layout(analogMetricBUnitLabel);
    alignAnalogMetricLine(analogMetricATitleLabel, analogMetricAValueLabel,
                          analogMetricAUnitLabel, 98);
    alignAnalogMetricLine(analogMetricBTitleLabel, analogMetricBValueLabel,
                          analogMetricBUnitLabel, 140, 4);
    updateAnalogMetricDivider();

    setDialInfoVisible(analogOutsideTitleLabel, outsideConfigured);
    setDialInfoVisible(analogOutsideValueLabel, outsideConfigured);
    setDialInfoVisible(analogOutsideDecimalLabel, outsideConfigured);
    setDialInfoVisible(analogOutsideUnitLabel, outsideConfigured);
    setDialInfoVisible(analogRoomTitleLabel, roomConfigured);
    setDialInfoVisible(analogRoomValueLabel, roomConfigured);
    setDialInfoVisible(analogRoomDecimalLabel, roomConfigured);
    setDialInfoVisible(analogRoomUnitLabel, roomConfigured);
    setDialInfoVisible(analogMetricATitleLabel, metricAConfigured);
    setDialInfoVisible(analogMetricAValueLabel, metricAConfigured);
    setDialInfoVisible(analogMetricAUnitLabel, metricAConfigured);
    setDialInfoVisible(analogMetricBTitleLabel, metricBConfigured);
    setDialInfoVisible(analogMetricBValueLabel, metricBConfigured);
    setDialInfoVisible(analogMetricBUnitLabel, metricBConfigured);

    lv_obj_t *digitalOnly[] = {
        timeLabel,          outsideTitleLabel,   outsideIntegerLabel,
        outsideDecimalLabel, outsideUnitLabel,   roomTitleLabel,
        roomIntegerLabel,   roomDecimalLabel,    roomUnitLabel,
        outsideIconLabel,   co2TitleLabel,       co2ValueLabel,
        co2UnitLabel,       humidityTitleLabel,  humidityValueLabel,
        humidityUnitLabel,  roomWeatherImage,    weatherAnimation,
        roomWeatherAnimation, roomIconLabel, digitalAirArc,
        digitalAirStem, digitalAirLeftLeg, digitalAirRightLeg,
        digitalMetricDivider, digitalBottomDivider,
    };
    for (lv_obj_t *object : digitalOnly)
      lv_obj_add_flag(object, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_text_font(dateLabel, &clock_czech_20, 0);
    alignCenter(dateLabel, 0, -142);
    alignCenter(namedayLabel, 0, -123);
    alignCenter(weatherImage, 0, -70);
    alignCenter(weatherAnimation, 0, -70);
  } else {
    lv_obj_t *analogOnly[] = {
        analogDialLayer,          analogHandsLayer,
        analogOutsideTitleLabel, analogOutsideValueLabel,
        analogOutsideDecimalLabel, analogOutsideUnitLabel,
        analogRoomTitleLabel,    analogRoomValueLabel,
        analogRoomDecimalLabel,  analogRoomUnitLabel,
        analogMetricATitleLabel, analogMetricAValueLabel,
        analogMetricAUnitLabel,  analogMetricBTitleLabel,
        analogMetricBValueLabel, analogMetricBUnitLabel,
        analogMetricDivider,
    };
    for (lv_obj_t *object : analogOnly)
      lv_obj_add_flag(object, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(timeLabel, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(digitalAirArc, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(digitalAirStem, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(digitalAirLeftLeg, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(digitalAirRightLeg, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(digitalMetricDivider, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(digitalBottomDivider, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_text_font(dateLabel, &clock_czech_18, 0);
    lv_obj_set_style_text_letter_space(dateLabel, 4, 0);
    alignCenter(dateLabel, 0, -43);
    alignCenter(namedayLabel, 0, -20);
    alignCenter(weatherImage, -142, 107);
    alignCenter(weatherAnimation, -142, 107);
    alignCenter(roomWeatherImage, 142, 107);
    alignCenter(roomWeatherAnimation, 142, 107);
  }
  lv_obj_set_pos(dashboardContent, 0, analogLayoutEnabled() ? 0 : -10);
  alignConnectionStatusIcons();
  renderSecondRing(millis());
  clockDashboardUpdate(currentValues);
  // Radar mohl přibýt nebo zmizet a stavový řádek se mohl vypnout.
  updateScreenDots();
}

bool clockDashboardSwipeValues() {
  if (activeScreen != DASHBOARD_SCREEN_CLOCK || settingsVisible ||
      firmwareUpdateActive || !valuesLayoutEnabled() ||
      dashboardRuntimeConfig.dataSource != CLOCK_DATA_SOURCE_HOME_ASSISTANT)
    return false;
  // Po aktualizaci je druhá sada vypnutá. Náhodné tažení by pak schovalo celou
  // mřížku a hodiny by vypadaly, že o hodnoty přišly. Zpátky na první sadu se
  // ale projít dá vždycky, i když majitel druhou mezitím vypnul.
  if (activeValuesPage == 0) {
    bool secondPageUsed = false;
    for (const ClockValueSlotConfig &slot : dashboardRuntimeConfig.secondPageSlots)
      secondPageUsed = secondPageUsed || slot.enabled;
    if (!secondPageUsed) return false;
  }
  activeValuesPage = 1 - activeValuesPage;
  updateValuesPage();
  return true;
}

void clockDashboardApplyAppearance(const ClockAppearanceConfig &appearance) {
  const uint8_t style = constrain(
      appearance.style, static_cast<uint8_t>(CLOCK_STYLE_DIGITAL),
      static_cast<uint8_t>(CLOCK_STYLE_LAST));
  const uint32_t tone = appearance.analogToneColor & 0xFFFFFF;
  const uint32_t handTone = appearance.analogHandToneColor & 0xFFFFFF;
  const uint32_t accentColor =
      appearance.analogCardinalAccentColor & 0xFFFFFF;
  const bool accentsEnabled = appearance.analogCardinalAccentsEnabled;
  const bool outlineHandsEnabled = appearance.analogOutlineHandsEnabled;
  const bool tintedDialEnabled = appearance.analogTintedDialEnabled;
  const bool tintedHandsEnabled = appearance.analogTintedHandsEnabled;
  const bool monochromeValuesEnabled =
      appearance.analogMonochromeValuesEnabled;
  const bool valuesAboveHandsEnabled =
      appearance.analogValuesAboveHandsEnabled;
  const uint32_t appearanceDateColor =
      appearance.analogDateColor & 0xFFFFFF;
  const uint32_t weatherColor =
      appearance.monochromeWeatherIconColor & 0xFFFFFF;
  if (activeClockStyle == style && analogToneColor == tone &&
      analogHandToneColor == handTone &&
      analogCardinalAccentColor == accentColor &&
      analogCardinalAccentsEnabled == accentsEnabled &&
      analogOutlineHandsEnabled == outlineHandsEnabled &&
      analogTintedDialEnabled == tintedDialEnabled &&
      analogTintedHandsEnabled == tintedHandsEnabled &&
      analogMonochromeValuesEnabled == monochromeValuesEnabled &&
      analogValuesAboveHandsEnabled == valuesAboveHandsEnabled &&
      analogDateColor == appearanceDateColor &&
      monochromeWeatherIconColor == weatherColor &&
      dashboardContent != nullptr) {
    return;
  }
  const bool styleChanged = activeClockStyle != style;
  const bool valueLayerChanged =
      analogValuesAboveHandsEnabled != valuesAboveHandsEnabled;
  const bool dialAppearanceChanged = analogToneColor != tone ||
                                     analogTintedDialEnabled != tintedDialEnabled ||
                                     analogCardinalAccentColor != accentColor ||
                                     analogCardinalAccentsEnabled !=
                                         accentsEnabled;
  if (styleChanged) activeValuesPage = 0;
  activeClockStyle = style;
  analogToneColor = tone;
  analogHandToneColor = handTone;
  analogCardinalAccentColor = accentColor;
  analogCardinalAccentsEnabled = accentsEnabled;
  analogOutlineHandsEnabled = outlineHandsEnabled;
  analogTintedDialEnabled = tintedDialEnabled;
  analogTintedHandsEnabled = tintedHandsEnabled;
  analogMonochromeValuesEnabled = monochromeValuesEnabled;
  analogValuesAboveHandsEnabled = valuesAboveHandsEnabled;
  analogDateColor = appearanceDateColor;
  monochromeWeatherIconColor = weatherColor;
  if (dashboardContent == nullptr || !dashboardRuntimeConfigAvailable) return;
  // Přepnutí stylu musí odkrýt právě jednu stránku; radar ani nastavení
  // přitom nesmí zmizet, proto se sahá jen na dvojici ciferníků.
  if (styleChanged && valuesPage != nullptr &&
      activeScreen == DASHBOARD_SCREEN_CLOCK && !settingsVisible &&
      !firmwareUpdateActive) {
    // Retro LCD na 7" patří domovské obrazovce 7", ne kulatému jevišti.
    lv_obj_t *pages[] = {dashboardContent, valuesPage,
                         HODINY_BOARD_LCD7 ? nullptr : retroLcdObject()};
    for (lv_obj_t *page : pages) {
      if (page != nullptr && page != primaryClockPage())
        lv_obj_add_flag(page, LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_clear_flag(primaryClockPage(), LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(primaryClockPage());
  }
  clockDashboardApplyConfiguration(dashboardRuntimeConfig);
  updateValuesPage();
  updateAnalogValueLayerOrder();
  if (analogLayoutEnabled() && (styleChanged || dialAppearanceChanged))
    rebuildAnalogDialCache();
  applyDashboardColors();
  if (styleChanged) {
    updateRetroFace(true);
    placeForecastFanRing();
  }
  displayDriverSetPartialRefresh(
      partialRefreshLayout(),
      (analogLayoutEnabled() && valueLayerChanged) ||
          (styleChanged && retroLayoutEnabled()));
  if (analogDialLayer != nullptr && analogLayoutEnabled())
    lv_obj_invalidate(analogDialLayer);
  invalidateAnalogHands();
}

void clockDashboardUpdate(const ClockValues &values) {
  char text[32];
  currentValues = values;
  if (firmwareUpdateActive) return;
  updateOverlayStatusLabels();
  updateValuesPage();

  const lv_img_dsc_t *weatherIcon =
      openWeatherIconForCode(values.weatherCode, values.weatherIsDay);
  if (analogLayoutEnabled()) {
    lv_obj_add_flag(roomWeatherAnimation, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(roomWeatherImage, LV_OBJ_FLAG_HIDDEN);
    char desiredAnimationKey[48] = "";
    const uint8_t effectiveWeatherIconStyle =
        clockDashboardWeatherIconStyle(configuredWeatherIconStyle);
    const bool hasDesiredAnimation = weatherAnimationAssetKey(
        desiredAnimationKey, sizeof(desiredAnimationKey), values.weatherCode,
        values.weatherIsDay, effectiveWeatherIconStyle);
    const bool useAnimation =
        animatedWeatherIconsEnabled && weatherAnimationAvailable &&
        !weatherAnimationRevealPending && hasDesiredAnimation &&
        strcmp(desiredAnimationKey, weatherAnimationKey) == 0;
    if (!weatherConfigured || weatherIcon == nullptr || useAnimation) {
      lv_obj_add_flag(weatherImage, LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_img_set_src(weatherImage, weatherIcon);
      lv_img_set_zoom(weatherImage, 256);
      alignCenter(weatherImage, 0, -70);
      setDialInfoVisible(weatherImage, true);
    }
    if (weatherConfigured && useAnimation) {
      alignCenter(weatherAnimation, 0, -70);
      setDialInfoVisible(weatherAnimation, true);
    } else {
      lv_obj_add_flag(weatherAnimation, LV_OBJ_FLAG_HIDDEN);
    }

    setAnalogTemperature(analogOutsideValueLabel, analogOutsideDecimalLabel,
                         analogOutsideUnitLabel, values.leftTemperatureC,
                         outsideDecimals, outsideUnit, -112, 28);
    setAnalogTemperature(analogRoomValueLabel, analogRoomDecimalLabel,
                         analogRoomUnitLabel, values.rightTemperatureC,
                         roomDecimals, roomUnit, 112, 28);
    const bool metricAChanged = setAnalogValue(
        analogMetricAValueLabel, analogMetricAUnitLabel, values.metricAValue,
        metricAConfig.decimals, metricAConfig.suffix, 28, 98);
    const bool metricBChanged = setAnalogValue(
        analogMetricBValueLabel, analogMetricBUnitLabel, values.metricBValue,
        metricBConfig.decimals, metricBConfig.suffix, 28, 140);
    if (metricAChanged)
      alignAnalogMetricLine(analogMetricATitleLabel, analogMetricAValueLabel,
                            analogMetricAUnitLabel, 98);
    if (metricBChanged)
      alignAnalogMetricLine(analogMetricBTitleLabel, analogMetricBValueLabel,
                            analogMetricBUnitLabel, 140, 4);
    if (metricAChanged || metricBChanged) updateAnalogMetricDivider();
    applyAnalogColors();
    applyConnectionStatusColors();
    if (automaticDayNightEnabled && currentValues.sunStateAvailable) {
      const bool lightForcesDay = currentValues.dayNightLightStateAvailable &&
                                  currentValues.dayNightLightOn;
      clockDashboardSetNightMode(!currentValues.weatherIsDay &&
                                 !lightForcesDay);
    }
    return;
  }
  char desiredAnimationKey[48] = "";
  const uint8_t effectiveWeatherIconStyle =
      clockDashboardWeatherIconStyle(configuredWeatherIconStyle);
  const bool hasDesiredAnimation = weatherAnimationAssetKey(
      desiredAnimationKey, sizeof(desiredAnimationKey), values.weatherCode,
      values.weatherIsDay, effectiveWeatherIconStyle);
  const bool useAnimation = animatedWeatherIconsEnabled &&
                            weatherAnimationAvailable &&
                            !weatherAnimationRevealPending &&
                            hasDesiredAnimation &&
                            strcmp(desiredAnimationKey, weatherAnimationKey) == 0;
  if (!outsideConfigured || !weatherConfigured || !outsideUsesWeatherIcon ||
      weatherIcon == nullptr || useAnimation) {
    lv_obj_add_flag(weatherImage, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_img_set_src(weatherImage, weatherIcon);
    setDialInfoVisible(weatherImage, true);
  }

  if (!roomConfigured || !weatherConfigured || !roomUsesWeatherIcon ||
      weatherIcon == nullptr || useAnimation) {
    lv_obj_add_flag(roomWeatherImage, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_img_set_src(roomWeatherImage, weatherIcon);
    lv_obj_clear_flag(roomWeatherImage, LV_OBJ_FLAG_HIDDEN);
  }

  if (outsideConfigured && weatherConfigured && outsideUsesWeatherIcon &&
      useAnimation) {
    setDialInfoVisible(weatherAnimation, true);
  } else {
    lv_obj_add_flag(weatherAnimation, LV_OBJ_FLAG_HIDDEN);
  }
  if (roomConfigured && weatherConfigured && roomUsesWeatherIcon &&
      useAnimation) {
    lv_obj_clear_flag(roomWeatherAnimation, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_add_flag(roomWeatherAnimation, LV_OBJ_FLAG_HIDDEN);
  }

  setTopValue(values.leftTemperatureC, outsideDecimals, 118,
              outsideIntegerLabel, outsideDecimalLabel, outsideUnitLabel);
  setTopValue(values.rightTemperatureC, roomDecimals, 367, roomIntegerLabel,
              roomDecimalLabel, roomUnitLabel);
  const lv_color_t outsideValueColor =
      redNightVisualEnabled()
          ? COLOR_ERROR
          : metricColorForValue(values.leftTemperatureC,
                                leftValueColorScale);
  const lv_color_t roomValueColor =
      redNightVisualEnabled()
          ? COLOR_ERROR
          : metricColorForValue(values.rightTemperatureC,
                                rightValueColorScale);
  lv_obj_t *outsideValueLabels[] = {outsideTitleLabel, outsideIntegerLabel,
                                    outsideDecimalLabel, outsideUnitLabel};
  lv_obj_t *roomValueLabels[] = {roomTitleLabel, roomIntegerLabel,
                                 roomDecimalLabel, roomUnitLabel};
  for (lv_obj_t *label : outsideValueLabels)
    setTextColor(label, outsideValueColor);
  for (lv_obj_t *label : roomValueLabels) setTextColor(label, roomValueColor);

  formatMetricValue(text, sizeof(text), values.metricAValue,
                    metricAConfig.decimals);
  lv_label_set_text(co2ValueLabel, text);
  alignCo2Value();
  const lv_color_t co2Color =
      metricColorForValue(values.metricAValue, metricAColorScale);
  lv_obj_set_style_text_color(co2TitleLabel, co2Color, 0);
  lv_obj_set_style_text_color(co2ValueLabel, co2Color, 0);
  lv_obj_set_style_text_color(co2UnitLabel, co2Color, 0);

  formatMetricValue(text, sizeof(text), values.metricBValue,
                    metricBConfig.decimals);
  lv_label_set_text(humidityValueLabel, text);
  alignMetricBValue();
  const lv_color_t metricBValueColor =
      metricColorForValue(values.metricBValue, metricBColorScale);
  lv_obj_set_style_text_color(humidityTitleLabel, metricBValueColor, 0);
  lv_obj_set_style_text_color(humidityValueLabel, metricBValueColor, 0);
  lv_obj_set_style_text_color(humidityUnitLabel, metricBValueColor, 0);

  lv_obj_set_style_text_color(statusLabel, homeAssistantStatusColor(COLOR_AIR),
                              0);
  if (automaticDayNightEnabled && currentValues.sunStateAvailable) {
    const bool lightForcesDay = currentValues.dayNightLightStateAvailable &&
                                currentValues.dayNightLightOn;
    clockDashboardSetNightMode(!currentValues.weatherIsDay && !lightForcesDay);
  } else {
    applyDashboardColors();
  }
}

void clockDashboardSetWeatherAnimation(const uint8_t *gifData, size_t size,
                                       const char *iconKey) {
  if (gifData == nullptr || size == 0 || iconKey == nullptr) return;
  weatherAnimationRevealPending = true;
  weatherAnimationRevealAt = millis() + WEATHER_ANIMATION_REVEAL_DELAY_MS;
  lv_obj_add_flag(weatherAnimation, LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_flag(roomWeatherAnimation, LV_OBJ_FLAG_HIDDEN);
  weatherAnimationSource = {};
  weatherAnimationSource.header.always_zero = 0;
  weatherAnimationSource.header.w = 84;
  weatherAnimationSource.header.h = 84;
  weatherAnimationSource.header.cf = LV_IMG_CF_RAW;
  weatherAnimationSource.data_size = size;
  weatherAnimationSource.data = gifData;
  weatherAnimationAvailable = true;
  strlcpy(weatherAnimationKey, iconKey, sizeof(weatherAnimationKey));
  ensureWeatherAnimationDecoders();
  applyDashboardColors();
  clockDashboardUpdate(currentValues);
}

namespace {
void maintainNotification();
}  // namespace

void clockDashboardLoop() {
  maintainNotification();
#if HODINY_BOARD_LCD7
  // I při aktualizaci firmwaru: domovská obrazovka se musí schovat za overlay.
  lcd7::sync(false);
#endif
  if (firmwareUpdateActive) return;
  const unsigned long now = millis();
  if (webPasswordResetArmedUntil != 0 && !webPasswordResetArmed())
    disarmWebPasswordReset();
  if (settingsVisible && settingsPageIndex == SETTINGS_PAGE_SYSTEM &&
      now - lastSettingsInfoRefreshAt >= 500) {
    lastSettingsInfoRefreshAt = now;
    char info[64];
    snprintf(info, sizeof(info),
             englishLanguage() ? "CPU: %u MHz   MEMORY: %lu kB"
                               : "CPU: %u MHz   PAMĚŤ: %lu kB",
             static_cast<unsigned>(getCpuFrequencyMhz()),
             static_cast<unsigned long>(ESP.getFreeHeap() / 1024));
    if (strcmp(displayedDeviceInfo, info) != 0) {
      strlcpy(displayedDeviceInfo, info, sizeof(displayedDeviceInfo));
      lv_label_set_text(deviceInfoLabel, displayedDeviceInfo);
      alignCenter(deviceInfoLabel, 0, -64);
    }
    const FirmwareUpdateSnapshot snapshot = firmwareUpdateServiceSnapshot();
    char statusText[160] = "";
    switch (snapshot.state) {
      case FirmwareUpdateState::Checking:
        strlcpy(statusText,
                englishLanguage() ? "CHECKING FOR UPDATE"
                                  : "KONTROLUJI AKTUALIZACI",
                sizeof(statusText));
        break;
      case FirmwareUpdateState::Available:
        snprintf(statusText, sizeof(statusText),
                 englishLanguage() ? "NEW VERSION  %s" : "NOVÁ VERZE  %s",
                 snapshot.serverVersion);
        break;
      case FirmwareUpdateState::Current:
        strlcpy(statusText,
                englishLanguage() ? "FIRMWARE IS UP TO DATE"
                                  : "FIRMWARE JE AKTUÁLNÍ",
                sizeof(statusText));
        break;
      case FirmwareUpdateState::Downloading:
        strlcpy(statusText,
                englishLanguage() ? "DOWNLOADING UPDATE"
                                  : "STAHUJI AKTUALIZACI",
                sizeof(statusText));
        break;
      case FirmwareUpdateState::Failed:
        strlcpy(statusText,
                englishLanguage() ? "UPDATE CHECK FAILED"
                                  : "KONTROLA SELHALA",
                sizeof(statusText));
        break;
      case FirmwareUpdateState::Restarting:
        strlcpy(statusText,
                englishLanguage() ? "RESTARTING DEVICE"
                                  : "RESTARTUJI ZAŘÍZENÍ",
                sizeof(statusText));
        break;
      default:
        strlcpy(statusText,
                snapshot.installationSupported
                    ? (englishLanguage() ? "UPDATE NOT CHECKED"
                                         : "AKTUALIZACE NEZKONTROLOVÁNA")
                    : (englishLanguage() ? "OTA IN RELEASE ONLY"
                                         : "OTA JEN V RELEASE"),
                sizeof(statusText));
        break;
    }
    if (strcmp(displayedFirmwareStatus, statusText) != 0) {
      strlcpy(displayedFirmwareStatus, statusText,
              sizeof(displayedFirmwareStatus));
      lv_label_set_text(firmwareStatusLabel, displayedFirmwareStatus);
      alignCenter(firmwareStatusLabel, 0, 123);
    }
    const bool canInstall = snapshot.updateAvailable &&
                            snapshot.installationSupported && !snapshot.busy;
    if (displayedCanInstall != canInstall) {
      displayedCanInstall = canInstall;
      setObjectVisible(firmwareInstallButton, canInstall);
      setObjectVisible(firmwareCheckButton, !canInstall);
    }
  }
  if (weatherAnimationRevealPending &&
      static_cast<long>(now - weatherAnimationRevealAt) >= 0) {
    weatherAnimationRevealPending = false;
    clockDashboardUpdate(currentValues);
  }
  updateRetroFace();
  maintainForecastFan();
  const bool smoothSecondEffectActive =
      !analogLayoutEnabled() && !retroLayoutEnabled() && secondRingEnabled &&
      (secondEffect == CLOCK_SECOND_EFFECT_LINE ||
       secondEffect == CLOCK_SECOND_EFFECT_COMET);
  const bool smoothTimeColonActive =
      !analogLayoutEnabled() && !retroLayoutEnabled() &&
      timeColonEffect == CLOCK_TIME_COLON_FADE;
  if (!secondFadeActive && !smoothSecondEffectActive &&
      !smoothTimeColonActive)
    return;
  const unsigned long frameInterval =
      SMOOTH_EFFECT_FRAME_MS;
  if (now - lastSecondFadeFrameAt < frameInterval) return;
  lastSecondFadeFrameAt = now;
  if (secondFadeActive || smoothSecondEffectActive) renderSecondRing(now);
  if (smoothTimeColonActive) renderTimeColon(now);
}

void clockDashboardShowSettings() {
  if (firmwareUpdateActive) return;
  showSettings();
}

void clockDashboardShowSettingsPage(uint8_t page) {
  if (firmwareUpdateActive) return;
  showSettings();
  showSettingsSubpage(page);
}

bool clockDashboardSettingsVisible() { return settingsVisible; }

// Podržení prstu opouští nastavení stejnou cestou jako tlačítko Zrušit: co
// nebylo uloženo, se zahodí.
void clockDashboardCloseSettings() {
  if (!settingsVisible) return;
  closeSettings(false);
  // Zavření gestem nekončí klepnutím, není tedy co potlačovat. Bez tohoto
  // řádku by potlačení spolklo první opravdové klepnutí po návratu.
  suppressNextDashboardClick = false;
}

// Ruční přepnutí obrazovky projde i přes otevřené nastavení; zastaví ho jen
// probíhající aktualizace firmwaru, do které se vstupovat nesmí.
bool clockDashboardManualScreenChangeAllowed() { return !firmwareUpdateActive; }

void clockDashboardSetNightMode(bool enabled) {
  const bool wasRedNight = redNightVisualEnabled();
  const bool modeChanged = nightModeEnabled != enabled;
  nightModeEnabled = enabled;
  if (modeChanged) recordDashboardEvent(enabled ? 101 : 100);
  if (firmwareUpdateActive) return;
  if (analogLayoutEnabled() && wasRedNight != redNightVisualEnabled()) {
    rebuildAnalogDialCache();
    if (analogDialLayer != nullptr) lv_obj_invalidate(analogDialLayer);
    invalidateAnalogHands();
  }
  applyDashboardColors();
  if (modeChanged) clockDashboardUpdate(currentValues);
  if (brightnessPreviewCallback != nullptr) {
    brightnessPreviewCallback(nightModeEnabled ? savedNightBrightness
                                               : savedDayBrightness);
  }
}

bool clockDashboardNightModeEnabled() { return nightModeEnabled; }

namespace {

// Klepnutí, kterým se zavíralo nastavení, se nesmí propsat do stránky pod ním.
// Vrací true, když se má právě zpracovávané klepnutí zahodit.
bool consumeSuppressedTap() {
  if (!suppressNextDashboardClick) return false;
  suppressNextDashboardClick = false;
  return static_cast<long>(millis() - suppressDashboardClickUntil) < 0;
}

}  // namespace

void clockDashboardHandleDoubleTap() {
  if (settingsVisible || firmwareUpdateActive) return;
  if (consumeSuppressedTap()) return;
  if (automaticDayNightEnabled) return;
  clockDashboardSetNightMode(!nightModeEnabled);
}

bool clockDashboardRadarVisible() {
  return activeScreen == DASHBOARD_SCREEN_RADAR;
}

bool clockDashboardRssVisible() {
  return activeScreen == DASHBOARD_SCREEN_RSS;
}

void clockDashboardSetRssVisible(bool visible) {
  setActiveScreen(visible ? DASHBOARD_SCREEN_RSS : DASHBOARD_SCREEN_CLOCK);
}

void clockDashboardSetRssAvailable(bool available) {
  if (rssFeatureAvailable == available) return;
  rssFeatureAvailable = available;
  if (!available && activeScreen == DASHBOARD_SCREEN_RSS) {
    activeScreen = DASHBOARD_SCREEN_CLOCK;
    closeRssDetail();
    if (rssPage != nullptr) lv_obj_add_flag(rssPage, LV_OBJ_FLAG_HIDDEN);
    if (!settingsVisible && !firmwareUpdateActive) {
      lv_obj_clear_flag(primaryClockPage(), LV_OBJ_FLAG_HIDDEN);
      lv_obj_move_foreground(primaryClockPage());
    }
  }
  // O jednu obrazovku v rotaci míň nebo víc: ukazatel musí ubrat či přidat
  // tečku, jinak by sliboval obrazovku, na kterou se nedá přepnout.
  updateScreenDots();
}

bool clockDashboardForecastVisible() {
  return activeScreen == DASHBOARD_SCREEN_FORECAST;
}

bool clockDashboardPlanesVisible() {
  return activeScreen == DASHBOARD_SCREEN_PLANES;
}

void clockDashboardSetPlanesVisible(bool visible) {
  setActiveScreen(visible ? DASHBOARD_SCREEN_PLANES : DASHBOARD_SCREEN_CLOCK);
}

void clockDashboardSetPlanesVisibilityCallback(
    RssVisibilityCallback visibility) {
  planesVisibilityCallback = visibility;
}

void clockDashboardSetPlanesAvailable(bool available) {
  // Stránka se zakládá až s prvním zapnutím obrazovky, takže dokud ji majitel
  // nechce, nestojí ani jeden objekt LVGL.
  if (available && !planesScreenCreated && dashboardScreen != nullptr) {
#if !HODINY_BOARD_LCD7
    createPlanesPage(dashboardScreen);
#endif
    planesScreenCreated = true;
  }
  if (planesFeatureAvailable == available) return;
  planesFeatureAvailable = available;
  if (!available && activeScreen == DASHBOARD_SCREEN_PLANES) {
    activeScreen = DASHBOARD_SCREEN_CLOCK;
    if (planesPage != nullptr)
      lv_obj_add_flag(planesPage, LV_OBJ_FLAG_HIDDEN);
    if (!settingsVisible && !firmwareUpdateActive) {
      lv_obj_clear_flag(primaryClockPage(), LV_OBJ_FLAG_HIDDEN);
      lv_obj_move_foreground(primaryClockPage());
    }
    if (planesVisibilityCallback != nullptr) planesVisibilityCallback(false);
  }
  // O jednu obrazovku v rotaci míň nebo víc: ukazatel musí ubrat či přidat
  // tečku, jinak by sliboval obrazovku, na kterou se nedá přepnout.
  updateScreenDots();
}

#if !HODINY_BOARD_LCD7
// Tečky obrazovek nahoře na kruhu (updateScreenDots): stejné rozložení,
// pruh na výšku třikrát vyšší než tečka, na šířku každé tečce celá mezera,
// aby se do nich dalo trefit prstem.
bool clockDashboardPageDotTap(int16_t x, int16_t y, uint8_t &screen) {
  screen = UINT8_MAX;
  if (settingsVisible || firmwareUpdateActive || !ROUND_DIAL_INFO_SHOWN) return false;
  constexpr int DOT_GAP = 20;
  constexpr int HIT_HALF_HEIGHT = 18;
  const int dotsY = STAGE_SIZE / 2 + SCREEN_DOT_OFFSET_Y;
  if (y < dotsY - HIT_HALF_HEIGHT || y > dotsY + HIT_HALF_HEIGHT) return false;
  uint8_t screens[SCREEN_DOT_COUNT];
  uint8_t count = 0;
  for (uint8_t position = 0; position < SCREEN_DOT_COUNT; ++position) {
    const uint8_t candidate = clockConfigScreenAt(dashboardRuntimeConfig, position);
    if (screenAvailable(candidate)) screens[count++] = candidate;
  }
  // Jediná tečka se neukazuje, takže na ni nejde ani klepnout.
  if (count < 2) return false;
  const int firstX = STAGE_SIZE / 2 - ((count - 1) * DOT_GAP) / 2;
  const int offset = x - firstX + DOT_GAP / 2;
  if (offset < 0 || offset >= count * DOT_GAP) return false;
  // Klepnutí, které zavřelo nastavení, se spolkne celé, i nad tečkami.
  if (!consumeSuppressedTap()) screen = screens[offset / DOT_GAP];
  return true;
}
#endif

void clockDashboardHandleSingleTap(int16_t x, int16_t y) {
  // Nad otevřeným nastavením a během aktualizace firmwaru zůstává activeScreen
  // na letadlech, i když je vidět jiná stránka. Klepnutí na ovladač v nastavení
  // by tedy vybíralo letadlo a rozjelo dotaz na jeho trasu.
  if (settingsVisible || firmwareUpdateActive) return;
  // Zahodit se musí i klepnutí mimo letadla: jinak by potlačení čekalo dál a
  // spolklo nejbližší dvojklepnutí, kterým se přepíná denní režim.
  if (consumeSuppressedTap()) return;
  if (activeScreen == DASHBOARD_SCREEN_CONTROLS) {
#if HODINY_BOARD_LCD7
    lcd7::controlsTap(static_cast<int16_t>(x + STAGE_X), y);
#else
    const int index = controlsTileAt(x, y);
    if (index >= 0 && homeControlServicePress(static_cast<uint8_t>(index)))
      clockDashboardMaintainControls();
#endif
    return;
  }
  if (activeScreen == DASHBOARD_SCREEN_SATELLITES) {
#if HODINY_BOARD_LCD7
    // Kulaté družice stojí na 7" u levého okraje, ne na místě jeviště.
    if (lcd7::stageAtLeft()) {
      x = static_cast<int16_t>(x + STAGE_X);
      if (x >= STAGE_SIZE) return;
    }
#endif
    satelliteServiceHandleTap(x, y);
    return;
  }
  if (activeScreen == DASHBOARD_SCREEN_RSS) {
#if HODINY_BOARD_LCD7
    // 7" má detail trvale vedle seznamu; klepnutí jen vybírá zprávu.
    lcd7::rssTap(static_cast<int16_t>(x + STAGE_X), y);
    return;
#endif
    // Na otevřeném detailu klepnutí nic nedělá; zpátky vede tažení prstu.
    if (rssDetailOpen) return;
    const int index = rssItemAt(y);
    if (index >= 0) openRssDetail(static_cast<size_t>(index));
    return;
  }
  if (activeScreen == DASHBOARD_SCREEN_FAMILY_NEWS) {
#if HODINY_BOARD_LCD7
    lcd7::familyTap(static_cast<int16_t>(x + STAGE_X), y);
#else
    familyRoundTap(x, y);
#endif
    return;
  }
  if (activeScreen != DASHBOARD_SCREEN_PLANES) return;
#if HODINY_BOARD_LCD7
  // Mapa letadel 7" leží od levého okraje pod lištou (40 px), ne na jevišti.
  x = static_cast<int16_t>(x + STAGE_X);
  y = static_cast<int16_t>(y - (SCREEN_HEIGHT - PLANE_RADAR_HEIGHT));
  if (x >= PLANE_RADAR_WIDTH || y < 0) return;
  if (planeRadarServiceHandleTap(x, y)) lcd7::sync(true);
  return;
#endif
  planeRadarServiceHandleTap(x, y);
}

namespace {

// Nouzový squawk přebírá řádek s počtem letadel. Řádek je jen jeden, takže se
// obojí nemůže překrýt - nouze prostě počet přebije.
const char *planesEmergencyText(const char *code) {
  const bool english = englishLanguage();
  if (strcmp(code, ADSB_SQUAWK_HIJACK) == 0)
    return english ? "HIJACK" : "ÚNOS";
  if (strcmp(code, ADSB_SQUAWK_RADIO) == 0)
    return english ? "RADIO FAILURE" : "PORUCHA RÁDIA";
  return english ? "EMERGENCY" : "NOUZE";
}

// Detail letadla do modelu (PlaneDetailViewModel): popisky a hodnoty zvlášť.
void composePlaneDetailModel(const PlaneRadarDetail &detail) {
  PlaneDetailViewModel &model = viewModels().planeDetail;
  ++model.revision;
  model.open = detail.open;
  if (!detail.open) return;
  const bool english = englishLanguage();
  const bool metric = dashboardRuntimeConfig.planes.metricUnits;

  // Nadpis: callsign, nebo ICAO adresa, když ho letadlo nevysílá.
  strlcpy(model.title,
          detail.callsign[0] != '\0' ? detail.callsign
                                     : (detail.hex[0] != '\0' ? detail.hex : "?"),
          sizeof(model.title));

  const auto setRow = [&](uint8_t row, const char *caption) {
    strlcpy(model.captions[row], caption, sizeof(model.captions[row]));
  };
  setRow(0, english ? "ALTITUDE" : "VÝŠKA");
  if (metric)
    snprintf(model.values[0], sizeof(model.values[0]), "%d m",
             static_cast<int>(std::lround(detail.altitudeFt * 0.3048f)));
  else
    snprintf(model.values[0], sizeof(model.values[0]), "%d ft",
             static_cast<int>(std::lround(detail.altitudeFt)));

  setRow(1, english ? "SPEED" : "RYCHLOST");
  if (metric)
    snprintf(model.values[1], sizeof(model.values[1]), "%d km/h",
             static_cast<int>(std::lround(detail.groundSpeedKt * 1.852f)));
  else
    snprintf(model.values[1], sizeof(model.values[1]), "%d kt",
             static_cast<int>(std::lround(detail.groundSpeedKt)));

  setRow(2, english ? "TRACK" : "SMĚR");
  if (detail.hasTrack)
    snprintf(model.values[2], sizeof(model.values[2]), "%d°",
             static_cast<int>(std::lround(detail.trackDeg)));
  else
    strlcpy(model.values[2], english ? "unknown" : "neznámý", sizeof(model.values[2]));

  // Stoupání a klesání se pozná ze znaménka. Šipka by byla hezčí, jenže písmo
  // clock_czech_16 je česká podmnožina a trojúhelníkové šipky v něm nejsou -
  // LVGL by nenakreslilo nic a řádek by končil prázdnou mezerou.
  setRow(3, english ? "CLIMB" : "STOUPÁNÍ");
  if (metric)
    snprintf(model.values[3], sizeof(model.values[3]), "%+.1f m/s",
             static_cast<double>(detail.verticalRateFtMin * 0.00508f));
  else
    snprintf(model.values[3], sizeof(model.values[3]), "%+d ft/min",
             static_cast<int>(std::lround(detail.verticalRateFtMin)));

  // Typ vypsaný slovy. "C152" pozná málokdo, "CESSNA 152" skoro každý. Server
  // jméno pošle jen u letadel ze své databáze; když ho nemá, stojí tu aspoň
  // zkratka. Obojí veze táž odpověď jako polohu, tedy zadarmo.
  const char *typeText = detail.description[0] != '\0' ? detail.description
                                                       : detail.type;
  if (typeText[0] != '\0' || detail.registration[0] != '\0')
    strlcpy(model.type, typeText[0] != '\0' ? typeText : "?", sizeof(model.type));
  else
    model.type[0] = '\0';

  // Registrace pod typem, bez nadpisu - "OK-SCT" se pozná samo. Za ní zdroj:
  // vlastní přijímač (ADS-B doma, "rx":1 od serveru), nebo jen internet.
  strlcpy(model.registration, detail.registration, sizeof(model.registration));
  strlcpy(model.source,
          detail.ownReceiver ? (english ? "own receiver" : "vlastní přijímač")
                             : (english ? "internet" : "internet"),
          sizeof(model.source));

  // Nouzový stav má vlastní řádek, ne náhradní místo po typu: letadlo, které
  // hlásí typ nebo registraci, by o něm jinak neřeklo vůbec nic.
  if (detail.emergency[0] != '\0')
    snprintf(model.emergency, sizeof(model.emergency), "%s  %s", detail.emergency,
             planesEmergencyText(detail.emergency));
  else
    model.emergency[0] = '\0';

  // Trasa. Spousta letů žádnou nemá - všeobecné letectví, vojenské stroje,
  // vrtulníky - a to je normální stav, ne chyba. Dřív po nich zůstalo prázdné
  // místo, nerozeznatelné od hledání, které ještě běží; teď se to napíše.
  for (char *caption : model.routeCaption) caption[0] = '\0';
  model.route[1][0] = '\0';
  switch (detail.routeState) {
    case PlaneRouteState::Pending:
      strlcpy(model.route[0], english ? "Looking up route..." : "Zjišťuji trasu...",
              sizeof(model.route[0]));
      break;
    case PlaneRouteState::Known:
      strlcpy(model.routeCaption[0], english ? "From" : "Z", sizeof(model.routeCaption[0]));
      strlcpy(model.route[0], detail.route.from[0] != '\0' ? detail.route.from : "?",
              sizeof(model.route[0]));
      strlcpy(model.routeCaption[1], english ? "To" : "Do", sizeof(model.routeCaption[1]));
      strlcpy(model.route[1], detail.route.to[0] != '\0' ? detail.route.to : "?",
              sizeof(model.route[1]));
      break;
    case PlaneRouteState::Unknown:
      strlcpy(model.route[0], english ? "Route unknown" : "Trasa neznámá",
              sizeof(model.route[0]));
      break;
  }

  // Meteosonda: nadpis místo volacího znaku (žádný nemá), typ ("RS41"),
  // sériové číslo na místě registrace a místo trasy předpověď přistání.
  if (detail.sonde) {
    strlcpy(model.title, english ? "RADIOSONDE" : "METEOSONDA", sizeof(model.title));
    for (char *caption : model.routeCaption) caption[0] = '\0';
    model.route[1][0] = '\0';
    const time_t landing = static_cast<time_t>(detail.landingEpoch);
    if (detail.hasLanding && detail.landingEpoch > 0) {
      struct tm local;
      localtime_r(&landing, &local);
      strlcpy(model.routeCaption[0], english ? "Landing" : "Přistání",
              sizeof(model.routeCaption[0]));
      snprintf(model.route[0], sizeof(model.route[0]), "~%02d:%02d", local.tm_hour,
               local.tm_min);
    } else if (detail.hasLanding) {
      strlcpy(model.route[0], english ? "Landing forecast" : "Předpověď přistání",
              sizeof(model.route[0]));
    } else {
      strlcpy(model.route[0], english ? "No landing forecast" : "Bez předpovědi přistání",
              sizeof(model.route[0]));
    }
    if (detail.hasLanding) {
      static const char *const czech[] = {"S", "SV", "V", "JV", "J", "JZ", "Z", "SZ"};
      static const char *const englishDirs[] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
      const int sector = static_cast<int>(std::lround(detail.landingBearingDeg / 45.0f)) % 8;
      snprintf(model.route[1], sizeof(model.route[1]), english ? "%d km %s of home"
                                                               : "%d km %s od domova",
               static_cast<int>(std::lround(detail.landingDistanceKm)),
               english ? englishDirs[sector] : czech[sector]);
    }
  }

  // Dokud letadlo v datech chybí, čísla nejsou živá; přiznat to je poctivější
  // než nechat zmrzlé hodnoty vypadat jako aktuální.
  model.signalLost = detail.signalLost;

#if !HODINY_BOARD_LCD7
  model.iconKind = detail.iconKind;
  model.iconHasTrack = detail.iconHasTrack;
  model.iconTrackDeg = detail.iconTrackDeg;
  model.iconColor = detail.iconColor;
#endif
}


// Kulatý panel detailu z modelu.
void updatePlanesDetail() {
  if (planesDetailPanel == nullptr) return;
  const PlaneDetailViewModel &model = viewModels().planeDetail;
  if (!model.open) {
    lv_obj_add_flag(planesDetailPanel, LV_OBJ_FLAG_HIDDEN);
    return;
  }
  const bool english = englishLanguage();
  lv_label_set_text(planesDetailTitle, model.title);

  char line[48];
  uint8_t row = 0;
  for (uint8_t index = 0; index < PlaneDetailViewModel::VALUE_ROWS; ++index) {
    snprintf(line, sizeof(line), "%s: %s", model.captions[index], model.values[index]);
    lv_label_set_text(planesDetailRows[row++], line);
  }

#if !HODINY_BOARD_LCD7
  // Ikona bere jen místo, které řádky s čísly nechaly volné (podle písma
  // a jednotek jich je různě); když by vyšla moc malá, nekreslí se vůbec.
  if (planesDetailIcon.canvas != nullptr) {
    lv_coord_t rowsRight = 0;
    for (uint8_t index = 0; index < PlaneDetailViewModel::VALUE_ROWS; ++index) {
      lv_obj_t *label = planesDetailRows[index];
      lv_obj_update_layout(label);
      const lv_coord_t right = lv_obj_get_x(label) + lv_obj_get_width(label);
      if (right > rowsRight) rowsRight = right;
    }
    lv_obj_update_layout(planesDetailIcon.canvas);
    const lv_coord_t iconRight = lv_obj_get_x(planesDetailIcon.canvas) +
                                 PLANES_DETAIL_ICON_SIZE;
    const bool shown = renderPlaneDetailIcon(
        planesDetailIcon, model, iconRight - (rowsRight + 8));
    if (shown)
      lv_obj_clear_flag(planesDetailIcon.canvas, LV_OBJ_FLAG_HIDDEN);
    else
      lv_obj_add_flag(planesDetailIcon.canvas, LV_OBJ_FLAG_HIDDEN);
  }
#endif

  if (model.type[0] != '\0')
    snprintf(line, sizeof(line), "%s: %s", english ? "TYPE" : "TYP", model.type);
  else
    line[0] = '\0';
  lv_label_set_text(planesDetailRows[row++], line);

  // Řádek má volnou šířku, takže se vejde registrace i zdroj a panel nemění
  // rozměry.
  if (model.registration[0] != '\0')
    snprintf(line, sizeof(line), "%s  ·  %s", model.registration, model.source);
  else
    snprintf(line, sizeof(line), "%s", model.source);
  lv_label_set_text(planesDetailRegistration, line);

  if (model.emergency[0] != '\0')
    snprintf(line, sizeof(line), "#FF4848 %s#", model.emergency);
  else
    line[0] = '\0';
  lv_label_set_text(planesDetailRows[row++], line);

  lv_obj_t *const routeLabels[2] = {planesDetailRouteFrom, planesDetailRouteTo};
  for (uint8_t index = 0; index < 2; ++index) {
    if (model.routeCaption[index][0] != '\0')
      snprintf(line, sizeof(line), "%s: %s", model.routeCaption[index],
               model.route[index]);
    else
      snprintf(line, sizeof(line), "%s", model.route[index]);
    lv_label_set_text(routeLabels[index], line);
  }

  if (model.signalLost) {
    lv_label_set_text(planesDetailSignalLost,
                      english ? "signal lost" : "signál ztracen");
    lv_obj_clear_flag(planesDetailSignalLost, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_add_flag(planesDetailSignalLost, LV_OBJ_FLAG_HIDDEN);
  }

  lv_obj_clear_flag(planesDetailPanel, LV_OBJ_FLAG_HIDDEN);
  lv_obj_move_foreground(planesDetailPanel);
}

}  // namespace

void clockDashboardSetPlanesSnapshot(const uint16_t *pixels, uint8_t shownCount,
                                     bool watchedVisible,
                                     const char *emergency, uint16_t rangeKm,
                                     const char *message, bool loading,
                                     bool haveAircraftData,
                                     const PlaneRadarDetail &detail) {
  composePlaneDetailModel(detail);
#if HODINY_BOARD_LCD7
  planesLcd7.shownCount = shownCount;
  planesLcd7.watchedVisible = watchedVisible;
  strlcpy(planesLcd7.emergency, emergency != nullptr ? emergency : "",
          sizeof(planesLcd7.emergency));
  planesLcd7.rangeKm = rangeKm;
  strlcpy(planesLcd7.message, message != nullptr ? message : "",
          sizeof(planesLcd7.message));
  planesLcd7.loading = loading;
  planesLcd7.haveAircraftData = haveAircraftData;
  planesLcd7.havePixels = pixels != nullptr;
  ++planesLcd7.revision;
  lcd7::planesFrameChanged(pixels);
#endif
  if (planesCanvas == nullptr || planesStatusLabel == nullptr ||
      planesRangeLabel == nullptr) {
    return;
  }
  const bool english = englishLanguage();

  if (pixels != nullptr) {
    lv_canvas_set_buffer(planesCanvas, const_cast<uint16_t *>(pixels),
                         PLANE_RADAR_WIDTH, PLANE_RADAR_HEIGHT,
                         LV_IMG_CF_TRUE_COLOR);
    lv_obj_clear_flag(planesCanvas, LV_OBJ_FLAG_HIDDEN);
    lv_obj_invalidate(planesCanvas);
  } else {
    lv_obj_add_flag(planesCanvas, LV_OBJ_FLAG_HIDDEN);
  }

  char text[64];
  if (emergency != nullptr && emergency[0] != '\0') {
    // Nouze přebíjí počet letadel; červeně, aby to nešlo přehlédnout.
    snprintf(text, sizeof(text), "#FF4848 %s  %s#", emergency,
             planesEmergencyText(emergency));
  } else if (message != nullptr && message[0] != '\0') {
    snprintf(text, sizeof(text), "#FFB843 %s#", message);
  } else if (pixels == nullptr || !haveAircraftData) {
    // Kruhy, mapa a stupnice stojí na displeji od otevření obrazovky; než
    // dorazí první letadla, píše se na místo jejich počtu, že se stahují.
    // Počet by tu lhal: "0 letadel" vypadá jako prázdná obloha.
    snprintf(text, sizeof(text), "#B5B5B5 %s#",
             loading ? (english ? "Loading aircraft..." : "Načítám letadla...")
                     : (english ? "Waiting for data" : "Čekám na data"));
  } else {
    const char *label = english ? "AIRCRAFT" : "LETADLA";
    snprintf(text, sizeof(text), "%s%s: %u%s",
             watchedVisible ? "#65C744 " : "", label,
             static_cast<unsigned>(shownCount),
             watchedVisible ? " *#" : "");
  }
  lv_label_set_text(planesStatusLabel, text);
  alignCenter(planesStatusLabel, 0, PLANES_STATUS_OFFSET_Y);

  snprintf(text, sizeof(text), "%u km", static_cast<unsigned>(rangeKm));
  lv_label_set_text(planesRangeLabel, text);
  alignCenter(planesRangeLabel, 0, PLANES_RANGE_OFFSET_Y);

  updatePlanesClockLabel();
  updatePlanesDetail();
}

namespace {

// --- Družice ------------------------------------------------------------------
// Pásy jako u radaru letadel: čas, pod ním počet družic, dole přelet družice.
constexpr int SATELLITES_STATUS_OFFSET_Y = -158;
// Níž je displej užší, a nejdelší řádek (SATGUS ZÍTRA … VIDITELNÁ) měří 327 px.
// Na 180 px pod středem by se do kruhu nevešel, o dvacet výš ano.
constexpr int SATELLITES_PASS_OFFSET_Y = 162;
// Šest řádků a nadpis; rohy panelu 330x260 leží uvnitř kruhu displeje.
constexpr int SATELLITES_DETAIL_WIDTH = 330;
constexpr int SATELLITES_DETAIL_HEIGHT = 260;
constexpr int SATELLITES_DETAIL_ROWS_TOP = 50;
constexpr int SATELLITES_DETAIL_ROW_STEP = 28;
const lv_color_t COLOR_SATELLITE_VISIBLE = LV_COLOR_MAKE(101, 199, 68);


void createSatellitesPage(lv_obj_t *screen) {
  PlanesPsramAllocations psramAllocations;

  satellitesPage = lv_obj_create(screen);
  lv_obj_set_size(satellitesPage, 480, 480);
  lv_obj_center(satellitesPage);
  lv_obj_set_style_bg_color(satellitesPage, COLOR_BACKGROUND, 0);
  lv_obj_set_style_bg_opa(satellitesPage, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(satellitesPage, 0, 0);
  lv_obj_set_style_pad_all(satellitesPage, 0, 0);
  lv_obj_set_style_radius(satellitesPage, 0, 0);
  lv_obj_clear_flag(satellitesPage, LV_OBJ_FLAG_SCROLLABLE);

  satellitesCanvas = lv_canvas_create(satellitesPage);
  lv_obj_center(satellitesCanvas);
  lv_obj_add_flag(satellitesCanvas, LV_OBJ_FLAG_HIDDEN);
  lv_obj_clear_flag(satellitesCanvas, LV_OBJ_FLAG_CLICKABLE);

  satellitesClockLabel = makePlanesOverlayLabel(
      satellitesPage, &clock_czech_20, COLOR_TEXT, STATUS_LINE_Y);
  lv_obj_add_flag(satellitesClockLabel, LV_OBJ_FLAG_HIDDEN);
  satellitesStatusLabel = makePlanesOverlayLabel(
      satellitesPage, &clock_czech_14, COLOR_OUTSIDE, SATELLITES_STATUS_OFFSET_Y);
  lv_label_set_recolor(satellitesStatusLabel, true);
  satellitesPassLabel = makePlanesOverlayLabel(
      satellitesPage, &clock_czech_16, COLOR_OUTSIDE, SATELLITES_PASS_OFFSET_Y);
  lv_label_set_recolor(satellitesPassLabel, true);
  lv_obj_add_flag(satellitesPassLabel, LV_OBJ_FLAG_HIDDEN);

  satellitesDetailPanel = lv_obj_create(satellitesPage);
  lv_obj_set_size(satellitesDetailPanel, SATELLITES_DETAIL_WIDTH,
                  SATELLITES_DETAIL_HEIGHT);
  lv_obj_center(satellitesDetailPanel);
  lv_obj_set_style_bg_color(satellitesDetailPanel, COLOR_BACKGROUND, 0);
  lv_obj_set_style_bg_opa(satellitesDetailPanel, LV_OPA_COVER, 0);
  lv_obj_set_style_border_color(satellitesDetailPanel, COLOR_OUTSIDE, 0);
  lv_obj_set_style_border_width(satellitesDetailPanel, 2, 0);
  lv_obj_set_style_radius(satellitesDetailPanel, 14, 0);
  lv_obj_set_style_pad_all(satellitesDetailPanel, 0, 0);
  lv_obj_clear_flag(satellitesDetailPanel, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(satellitesDetailPanel, LV_OBJ_FLAG_HIDDEN);

  satellitesDetailTitle =
      makeLabel(satellitesDetailPanel, &clock_czech_20, COLOR_ROOM);
  lv_label_set_text(satellitesDetailTitle, "");
  lv_obj_set_width(satellitesDetailTitle, SATELLITES_DETAIL_WIDTH - 70);
  lv_label_set_long_mode(satellitesDetailTitle, LV_LABEL_LONG_DOT);
  lv_obj_align(satellitesDetailTitle, LV_ALIGN_TOP_LEFT, 18, 14);
  satellitesDetailClose =
      makeLabel(satellitesDetailPanel, &clock_czech_18, COLOR_ERROR);
  lv_label_set_text(satellitesDetailClose, "X");
  lv_obj_align(satellitesDetailClose, LV_ALIGN_TOP_RIGHT, -18, 14);
  for (uint8_t row = 0; row < SATELLITES_DETAIL_ROW_COUNT; ++row) {
    lv_obj_t *label =
        makeLabel(satellitesDetailPanel, &clock_czech_16, COLOR_TEXT);
    lv_label_set_text(label, "");
    lv_label_set_recolor(label, true);
    lv_obj_align(label, LV_ALIGN_TOP_LEFT, 18,
                 SATELLITES_DETAIL_ROWS_TOP + row * SATELLITES_DETAIL_ROW_STEP);
    satellitesDetailRows[row] = label;
  }
  satellitesDetailLost =
      makeLabel(satellitesDetailPanel, &clock_czech_16, COLOR_ROOM);
  lv_label_set_text(satellitesDetailLost, "");
  lv_obj_align(satellitesDetailLost, LV_ALIGN_BOTTOM_RIGHT, -14, -8);
  lv_obj_add_flag(satellitesDetailLost, LV_OBJ_FLAG_HIDDEN);

  // Noční obloha: jména těles bez podkladu (leží na tmavé obloze vedle
  // tečky) a řádky úkazů se stejným podkladem jako ostatní řádky.
  for (lv_obj_t *&label : skyBodyLabels) {
    label = makeLabel(satellitesPage, &clock_czech_14, COLOR_TEXT);
    lv_label_set_text(label, "");
    lv_obj_add_flag(label, LV_OBJ_FLAG_HIDDEN);
  }
  for (uint8_t row = 0; row < SKY_MAX_EVENTS; ++row) {
    skyEventLabels[row] = makePlanesOverlayLabel(
        satellitesPage, &clock_czech_14, COLOR_TEXT,
        skyEventRowOffsetY(true, row));
    lv_label_set_recolor(skyEventLabels[row], true);
    lv_obj_add_flag(skyEventLabels[row], LV_OBJ_FLAG_HIDDEN);
  }
  // Detail zůstává nad jmény těles.
  lv_obj_move_foreground(satellitesDetailPanel);

  makeChildrenTapThrough(satellitesPage);
  lv_obj_add_flag(satellitesPage, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_flag(satellitesPage, LV_OBJ_FLAG_HIDDEN);
}

void updateSatellitesClockLabel() {
  if (satellitesClockLabel == nullptr) return;
  char text[48];
  // Stejný přepínač stavového řádku jako na obou radarech.
  if (!ROUND_SATELLITES_TEXT_SHOWN || !radarStatusLineEnabled ||
      !composeStatusLineText(text, sizeof(text))) {
    lv_obj_add_flag(satellitesClockLabel, LV_OBJ_FLAG_HIDDEN);
    return;
  }
  setTextColor(satellitesClockLabel, statusLineColor());
  lv_label_set_text(satellitesClockLabel, text);
  alignCenter(satellitesClockLabel, 0, STATUS_LINE_Y);
  lv_obj_clear_flag(satellitesClockLabel, LV_OBJ_FLAG_HIDDEN);
}

const char *satelliteGroupLabel(uint8_t group, bool english) {
  switch (group) {
    case SATELLITE_GROUP_STATIONS: return english ? "Space station" : "Vesmírná stanice";
    case SATELLITE_GROUP_VISUAL: return english ? "Bright satellite" : "Jasná družice";
    case SATELLITE_GROUP_WEATHER: return english ? "Weather" : "Meteorologická";
    case SATELLITE_GROUP_GNSS: return english ? "Navigation" : "Navigační";
    case SATELLITE_GROUP_AMATEUR: return english ? "Amateur radio" : "Radioamatérská";
    case SATELLITE_GROUP_STARLINK: return "Starlink";
    default: return "?";
  }
}

// Osm směrů po 45 stupních; česky S, SV, V, ... jako na kompasu.
const char *compassDirection(float azimuthDeg, bool english) {
  static const char *const CZECH[8] = {"S", "SV", "V", "JV", "J", "JZ", "Z", "SZ"};
  static const char *const ENGLISH[8] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
  float normalized = std::fmod(azimuthDeg, 360.0f);
  if (!std::isfinite(normalized)) normalized = 0.0f;
  if (normalized < 0.0f) normalized += 360.0f;
  const int index = static_cast<int>((normalized + 22.5f) / 45.0f) % 8;
  return english ? ENGLISH[index] : CZECH[index];
}

void updateSatellitesDetail(const SatelliteDetail &detail) {
  if (satellitesDetailPanel == nullptr) return;
  if (!detail.open) {
    lv_obj_add_flag(satellitesDetailPanel, LV_OBJ_FLAG_HIDDEN);
    return;
  }
  const bool english = englishLanguage();
  const bool redNight = redNightVisualEnabled();
  lv_label_set_text(satellitesDetailTitle,
                    detail.name[0] != '\0' ? detail.name : "?");
  char line[64];
  uint8_t row = 0;
  snprintf(line, sizeof(line), "%s: %d°",
           english ? "ELEVATION" : "NAD OBZOREM",
           static_cast<int>(std::lround(detail.elevationDeg)));
  lv_label_set_text(satellitesDetailRows[row++], line);
  snprintf(line, sizeof(line), "%s: %d° %s", english ? "AZIMUTH" : "AZIMUT",
           static_cast<int>(std::lround(detail.azimuthDeg)) % 360,
           compassDirection(detail.azimuthDeg, english));
  lv_label_set_text(satellitesDetailRows[row++], line);
  snprintf(line, sizeof(line), "%s: %u km", english ? "ALTITUDE" : "VÝŠKA",
           static_cast<unsigned>(detail.altitudeKm));
  lv_label_set_text(satellitesDetailRows[row++], line);
  snprintf(line, sizeof(line), "%s: %u km", english ? "RANGE" : "VZDÁLENOST",
           static_cast<unsigned>(detail.rangeKm));
  lv_label_set_text(satellitesDetailRows[row++], line);
  // Písmo nemá střední tečku, proto svislá čára.
  snprintf(line, sizeof(line), "%s  |  NORAD %lu",
           satelliteGroupLabel(detail.group, english),
           static_cast<unsigned long>(detail.noradId));
  lv_label_set_text(satellitesDetailRows[row++], line);
  // Viditelnost okem je to hlavní, proč se na detail člověk dívá.
  if (detail.visibleNow) {
    snprintf(line, sizeof(line), "#%s %s#", redNight ? "FF4848" : "65C744",
             english ? "Visible to the naked eye" : "Viditelná pouhým okem");
  } else if (detail.sunlit) {
    snprintf(line, sizeof(line), "%s",
             english ? "Sunlit, sky too bright" : "Na Slunci, obloha je světlá");
  } else {
    snprintf(line, sizeof(line), "%s",
             english ? "In Earth's shadow" : "Ve stínu Země");
  }
  lv_label_set_text(satellitesDetailRows[row++], line);
  if (detail.lost) {
    lv_label_set_text(satellitesDetailLost,
                      english ? "below the set elevation" : "pod nastavenou výškou");
    lv_obj_clear_flag(satellitesDetailLost, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_add_flag(satellitesDetailLost, LV_OBJ_FLAG_HIDDEN);
  }
  lv_obj_set_style_border_color(satellitesDetailPanel,
                                redNight ? COLOR_ERROR : COLOR_OUTSIDE, 0);
  setTextColor(satellitesDetailTitle, redNight ? COLOR_ERROR : COLOR_ROOM);
  for (lv_obj_t *label : satellitesDetailRows)
    setTextColor(label, redNight ? COLOR_ERROR : COLOR_TEXT);
  lv_obj_clear_flag(satellitesDetailPanel, LV_OBJ_FLAG_HIDDEN);
  lv_obj_move_foreground(satellitesDetailPanel);
}

// Přelet družice pod oblohou: ISS, nebo domácí SATGUS. Služba už vybrala ten,
// který je na řadě. Časy jsou v místním čase hodin.
// "ISS 21:40 max 54° VIDITELNÁ" (s recolor značkou), "TEĎ" u probíhajícího.
// false, když přelet není platný nebo už skončil.
bool formatSatellitePass(const SatellitePass &pass, char *text, size_t capacity) {
  const time_t now = time(nullptr);
  if (!pass.valid || now < 1700000000 || static_cast<int64_t>(now) > pass.set)
    return false;
  const bool english = englishLanguage();
  const bool redNight = redNightVisualEnabled();
  const char *visibleColor = redNight ? "FF4848" : "65C744";
  char visibleText[40] = "";
  if (pass.visible) {
    snprintf(visibleText, sizeof(visibleText), " #%s %s#", visibleColor,
             english ? "VISIBLE" : "VIDITELNÁ");
  }
  if (static_cast<int64_t>(now) >= pass.rise) {
    snprintf(text, capacity, "%s %s max %u°%s", pass.name,
             english ? "NOW" : "TEĎ",
             static_cast<unsigned>(pass.maxElevationDeg), visibleText);
  } else {
    const time_t rise = static_cast<time_t>(pass.rise);
    struct tm riseLocal;
    struct tm nowLocal;
    localtime_r(&rise, &riseLocal);
    localtime_r(&now, &nowLocal);
    const bool tomorrow = riseLocal.tm_yday != nowLocal.tm_yday;
    snprintf(text, capacity, "%s %s%02d:%02d max %u°%s", pass.name,
             tomorrow ? (english ? "TMRW " : "ZÍTRA ") : "",
             riseLocal.tm_hour, riseLocal.tm_min,
             static_cast<unsigned>(pass.maxElevationDeg), visibleText);
  }
  return true;
}

void updateSatellitesPassLabel(const SatelliteSnapshot &snapshot) {
  if (satellitesPassLabel == nullptr) return;
  char text[128];
  if (!ROUND_SATELLITES_TEXT_SHOWN ||
      !formatSatellitePass(snapshot.pass, text, sizeof(text))) {
    lv_obj_add_flag(satellitesPassLabel, LV_OBJ_FLAG_HIDDEN);
    return;
  }
  const bool redNight = redNightVisualEnabled();
  setTextColor(satellitesPassLabel, redNight ? COLOR_ERROR : COLOR_OUTSIDE);
  lv_label_set_text(satellitesPassLabel, text);
  alignCenter(satellitesPassLabel, 0, SATELLITES_PASS_OFFSET_Y);
  lv_obj_clear_flag(satellitesPassLabel, LV_OBJ_FLAG_HIDDEN);
}

// --- Noční obloha -------------------------------------------------------------
void hideSkyLabels() {
  for (lv_obj_t *label : skyBodyLabels)
    if (label != nullptr) lv_obj_add_flag(label, LV_OBJ_FLAG_HIDDEN);
  for (lv_obj_t *label : skyEventLabels)
    if (label != nullptr) lv_obj_add_flag(label, LV_OBJ_FLAG_HIDDEN);
}

// Číslo s desetinnou čárkou (česky) nebo tečkou.
void formatDecimal(char *output, size_t capacity, float value, int digits,
                   bool english) {
  snprintf(output, capacity, "%.*f", digits, static_cast<double>(value));
  if (english) return;
  for (char *cursor = output; *cursor != '\0'; ++cursor)
    if (*cursor == '.') *cursor = ',';
}

// Barva indexu Kp podle stupnice NOAA: do 4 klid, 5 slabá bouře (G1),
// 6 střední (G2), od 7 silná.
const char *kpColor(float kp, bool redNight) {
  if (redNight) return "FF4848";
  if (kp >= 7.0f) return "FF4848";
  if (kp >= 6.0f) return "FF8A1F";
  if (kp >= 5.0f) return "FFD21F";
  return "65C744";
}

void formatLocalClock(int64_t moment, char *output, size_t capacity) {
  if (moment <= 0) {
    strlcpy(output, "--:--", capacity);
    return;
  }
  const time_t when = static_cast<time_t>(moment);
  struct tm local;
  localtime_r(&when, &local);
  snprintf(output, capacity, "%02d:%02d", local.tm_hour, local.tm_min);
}

void updateSkyDetail(const SkyDetail &detail) {
  if (satellitesDetailPanel == nullptr) return;
  if (!detail.open) {
    lv_obj_add_flag(satellitesDetailPanel, LV_OBJ_FLAG_HIDDEN);
    return;
  }
  const bool english = englishLanguage();
  const bool redNight = redNightVisualEnabled();
  lv_label_set_text(satellitesDetailTitle, detail.name);
  char line[72];
  char number[16];
  uint8_t row = 0;
  const int altitude = static_cast<int>(std::lround(detail.altitudeDeg));
  snprintf(line, sizeof(line), "%s: %d°",
           altitude >= 0 ? (english ? "ELEVATION" : "NAD OBZOREM")
                         : (english ? "BELOW HORIZON" : "POD OBZOREM"),
           altitude);
  lv_label_set_text(satellitesDetailRows[row++], line);
  snprintf(line, sizeof(line), "%s: %d° %s", english ? "AZIMUTH" : "AZIMUT",
           static_cast<int>(std::lround(detail.azimuthDeg)) % 360,
           compassDirection(detail.azimuthDeg, english));
  lv_label_set_text(satellitesDetailRows[row++], line);
  if (detail.kind == SKY_BODY_STAR) {
    formatDecimal(number, sizeof(number), detail.magnitude, 1, english);
    snprintf(line, sizeof(line), "%s: %s mag", english ? "BRIGHTNESS" : "JASNOST",
             number);
    lv_label_set_text(satellitesDetailRows[row++], line);
  } else if (detail.kind == SKY_BODY_MOON) {
    snprintf(line, sizeof(line), "%s: %d %%", english ? "ILLUMINATED" : "OSVĚTLENO",
             static_cast<int>(std::lround(detail.illumination * 100.0f)));
    lv_label_set_text(satellitesDetailRows[row++], line);
    // Tisíce oddělené mezerou: 389 012 km.
    const unsigned long kilometres = detail.distanceKm;
    snprintf(line, sizeof(line), "%s: %lu %03lu km",
             english ? "DISTANCE" : "VZDÁLENOST", kilometres / 1000,
             kilometres % 1000);
    lv_label_set_text(satellitesDetailRows[row++], line);
  } else {
    if (detail.hasMagnitude) {
      formatDecimal(number, sizeof(number), detail.magnitude, 1, english);
      snprintf(line, sizeof(line), "%s: %s mag", english ? "BRIGHTNESS" : "JASNOST",
               number);
      lv_label_set_text(satellitesDetailRows[row++], line);
    }
    formatDecimal(number, sizeof(number), detail.distanceAu,
                  detail.distanceAu < 10.0f ? 2 : 1, english);
    snprintf(line, sizeof(line), "%s: %s AU", english ? "DISTANCE" : "VZDÁLENOST",
             number);
    lv_label_set_text(satellitesDetailRows[row++], line);
  }
  // Hvězda východ a západ z dat nemá; mnohé u nás navíc nezapadají.
  if (detail.kind != SKY_BODY_STAR) {
    char rise[8];
    char set[8];
    formatLocalClock(detail.rise, rise, sizeof(rise));
    formatLocalClock(detail.set, set, sizeof(set));
    snprintf(line, sizeof(line), "%s %s  |  %s %s", english ? "RISE" : "VÝCHOD",
             rise, english ? "SET" : "ZÁPAD", set);
    lv_label_set_text(satellitesDetailRows[row++], line);
  }
  if (detail.constellation[0] != '\0') {
    snprintf(line, sizeof(line), "%s: %s",
             english ? "CONSTELLATION" : "SOUHVĚZDÍ", detail.constellation);
    lv_label_set_text(satellitesDetailRows[row++], line);
  }
  while (row < SATELLITES_DETAIL_ROW_COUNT)
    lv_label_set_text(satellitesDetailRows[row++], "");
  lv_obj_add_flag(satellitesDetailLost, LV_OBJ_FLAG_HIDDEN);
  lv_obj_set_style_border_color(satellitesDetailPanel,
                                redNight ? COLOR_ERROR : COLOR_OUTSIDE, 0);
  setTextColor(satellitesDetailTitle, redNight ? COLOR_ERROR : COLOR_ROOM);
  for (lv_obj_t *label : satellitesDetailRows)
    setTextColor(label, redNight ? COLOR_ERROR : COLOR_TEXT);
  lv_obj_clear_flag(satellitesDetailPanel, LV_OBJ_FLAG_HIDDEN);
  lv_obj_move_foreground(satellitesDetailPanel);
}

}  // namespace

bool clockDashboardSatellitesVisible() {
  return activeScreen == DASHBOARD_SCREEN_SATELLITES;
}

void clockDashboardSetSatellitesVisible(bool visible) {
  setActiveScreen(visible ? DASHBOARD_SCREEN_SATELLITES : DASHBOARD_SCREEN_CLOCK);
}

void clockDashboardSetSatellitesVisibilityCallback(
    RssVisibilityCallback visibility) {
  satellitesVisibilityCallback = visibility;
}

void clockDashboardSetSatellitesAvailable(bool available) {
  // Stránka se zakládá až s prvním zapnutím obrazovky.
  if (available && satellitesPage == nullptr && dashboardScreen != nullptr)
    createSatellitesPage(dashboardScreen);
  if (satellitesFeatureAvailable == available) return;
  satellitesFeatureAvailable = available;
  if (!available && activeScreen == DASHBOARD_SCREEN_SATELLITES) {
    activeScreen = DASHBOARD_SCREEN_CLOCK;
    if (satellitesPage != nullptr)
      lv_obj_add_flag(satellitesPage, LV_OBJ_FLAG_HIDDEN);
    if (!settingsVisible && !firmwareUpdateActive) {
      lv_obj_clear_flag(primaryClockPage(), LV_OBJ_FLAG_HIDDEN);
      lv_obj_move_foreground(primaryClockPage());
    }
    if (satellitesVisibilityCallback != nullptr)
      satellitesVisibilityCallback(false);
  }
  updateScreenDots();
}

void clockDashboardSetSatellitesSnapshot(const SatelliteSnapshot &snapshot) {
  if (satellitesCanvas == nullptr || satellitesStatusLabel == nullptr) return;
#if HODINY_BOARD_LCD7
  satellitesLcd7PassCount = snapshot.passCount;
  for (uint8_t index = 0; index < snapshot.passCount; ++index)
    satellitesLcd7Passes[index] = snapshot.passes[index];
#endif
  const bool english = englishLanguage();
  const bool redNight = redNightVisualEnabled();

  if (snapshot.pixels != nullptr) {
    lv_canvas_set_buffer(satellitesCanvas, const_cast<uint16_t *>(snapshot.pixels),
                         SATELLITE_SKY_WIDTH, SATELLITE_SKY_HEIGHT,
                         LV_IMG_CF_TRUE_COLOR);
    lv_obj_clear_flag(satellitesCanvas, LV_OBJ_FLAG_HIDDEN);
    lv_obj_invalidate(satellitesCanvas);
  } else {
    lv_obj_add_flag(satellitesCanvas, LV_OBJ_FLAG_HIDDEN);
  }
  // Obloha má vlastní popisky; nakreslí je clockDashboardSetSkySnapshot.
  if (snapshot.skyPage) return;
  hideSkyLabels();

  char text[80];
  if (!snapshot.haveData) {
    // Hláška služby vysvětlí, proč data nejsou; bez ní se píše, že se stahují.
    if (snapshot.message[0] != '\0') {
      snprintf(text, sizeof(text), "#FFB843 %s#", snapshot.message);
    } else {
      snprintf(text, sizeof(text), "#B5B5B5 %s#",
               snapshot.loading
                   ? (english ? "Loading satellites..." : "Načítám družice...")
                   : (english ? "Waiting for data" : "Čekám na data"));
    }
  } else if (snapshot.observerDark) {
    snprintf(text, sizeof(text), "%s: %u   #%s %s: %u#",
             english ? "SATELLITES" : "DRUŽICE",
             static_cast<unsigned>(snapshot.shownCount),
             redNight ? "FF4848" : "65C744",
             english ? "VISIBLE" : "VIDITELNÉ",
             static_cast<unsigned>(snapshot.visibleCount));
  } else {
    snprintf(text, sizeof(text), "%s: %u", english ? "SATELLITES" : "DRUŽICE",
             static_cast<unsigned>(snapshot.shownCount));
  }
  setTextColor(satellitesStatusLabel, redNight ? COLOR_ERROR : COLOR_OUTSIDE);
  lv_label_set_text(satellitesStatusLabel, text);
  alignCenter(satellitesStatusLabel, 0, SATELLITES_STATUS_OFFSET_Y);
  // Obloha ho může schovat, když nemá co říct. Na 7" má počet družic sloupec.
  setObjectVisible(satellitesStatusLabel, ROUND_SATELLITES_TEXT_SHOWN);

  updateSatellitesPassLabel(snapshot);
  updateSatellitesClockLabel();
  updateSatellitesDetail(snapshot.detail);
}

void clockDashboardSetSkySnapshot(const SkySnapshot &sky) {
  if (satellitesStatusLabel == nullptr || !satellitesSkyPage) return;
  const bool english = englishLanguage();
  const bool redNight = redNightVisualEnabled();
  lv_obj_add_flag(satellitesPassLabel, LV_OBJ_FLAG_HIDDEN);

  // Horní řádek: kdy je tma (ve dne místo ní kdy svítí Slunce) a kdy je
  // nahoře Měsíc. Index Kp jen tehdy, když se blíží prahu upozornění, a od
  // prahu místo všeho ostatního polární záře.
  char text[128];
  char kp[12];
  if (!sky.haveData) {
    if (sky.message[0] != '\0')
      snprintf(text, sizeof(text), "#FFB843 %s#", sky.message);
    else
      snprintf(text, sizeof(text), "#B5B5B5 %s#",
               sky.loading ? (english ? "Loading the sky..." : "Načítám oblohu...")
                           : (english ? "Waiting for data" : "Čekám na data"));
  } else {
    const uint8_t threshold = dashboardRuntimeConfig.nightSky.auroraKp;
    const int64_t now = static_cast<int64_t>(time(nullptr));
    if (sky.hasKp && sky.kp >= threshold) {
      formatDecimal(kp, sizeof(kp), sky.kp, 1, english);
      snprintf(text, sizeof(text), "#%s %s  Kp %s#", kpColor(sky.kp, redNight),
               english ? "AURORA POSSIBLE" : "MOŽNÁ POLÁRNÍ ZÁŘE", kp);
    } else {
      text[0] = '\0';
      auto append = [&](const char *part) {
        if (part[0] == '\0') return;
        if (text[0] != '\0') strlcat(text, "   ", sizeof(text));
        strlcat(text, part, sizeof(text));
      };
      // Kp stojí za řeč o stupeň pod prahem, nebo když ho předpověď na den
      // přesahuje; klidné "Kp 0,7" nic neříká.
      const bool kpNear = sky.hasKp && sky.kp + 1.0f >= threshold;
      const bool forecastHigh = sky.hasKpMax && sky.kpMax >= threshold;
      char part[48];
      if (kpNear || forecastHigh) {
        char maximum[24] = "";
        if (forecastHigh && (!sky.hasKp || sky.kpMax >= sky.kp + 1.0f)) {
          char value[12];
          formatDecimal(value, sizeof(value), sky.kpMax, 0, english);
          snprintf(maximum, sizeof(maximum), " (max %s)", value);
        }
        if (sky.hasKp)
          formatDecimal(kp, sizeof(kp), sky.kp, 1, english);
        else
          strlcpy(kp, "-", sizeof(kp));
        snprintf(part, sizeof(part), "#%s Kp %s%s#",
                 kpColor(forecastHigh ? sky.kpMax : sky.kp, redNight), kp,
                 maximum);
        append(part);
      }
      // Ve dne Slunce od východu do západu; tma přijde na řadu po západu.
      const bool daytime = sky.sunUp && sky.dayFrom <= now && sky.dayTo > now &&
                           now > 1700000000;
      // Na 7" jsou Slunce a Měsíc ve sloupci vedle oblohy, v kruhu se neopakují.
      if (daytime && !HODINY_BOARD_LCD7) {
        char from[8];
        char to[8];
        formatLocalClock(sky.dayFrom, from, sizeof(from));
        formatLocalClock(sky.dayTo, to, sizeof(to));
        // V barvě Slunce a jeho dráhy; v červeném nočním režimu červeně.
        snprintf(part, sizeof(part), "#%06lX %s %s-%s#",
                 redNight ? 0xFF4848UL
                          : static_cast<unsigned long>(SKY_SUN_RGB),
                 english ? "SUN" : "SLUNCE", from, to);
        append(part);
      }
      // Tma: dokdy, když už je, jinak od kdy do kdy.
      if (!daytime && sky.darkTo > now && now > 1700000000) {
        char from[8];
        char to[8];
        formatLocalClock(sky.darkFrom, from, sizeof(from));
        formatLocalClock(sky.darkTo, to, sizeof(to));
        if (sky.darkFrom <= now)
          snprintf(part, sizeof(part), "%s %s", english ? "DARK UNTIL" : "TMA DO",
                   to);
        else
          snprintf(part, sizeof(part), "%s %s-%s", english ? "DARK" : "TMA", from,
                   to);
        append(part);
      }
      // Měsíc: nahoře je, když dřív zapadne, než vyjde.
      if (!HODINY_BOARD_LCD7 && sky.hasMoon && (sky.moonRise > 0 || sky.moonSet > 0)) {
        const bool up = sky.moonSet > 0 &&
                        (sky.moonRise == 0 || sky.moonSet < sky.moonRise);
        char clock[8];
        formatLocalClock(up ? sky.moonSet : sky.moonRise, clock, sizeof(clock));
        const char *label =
            up ? (english ? "MOON UNTIL" : "MĚSÍC DO")
               : (english ? "MOON FROM" : "MĚSÍC OD");
        // V barvě Měsíce a jeho dráhy.
        snprintf(part, sizeof(part), "#%06lX %s %s (%d %%)#",
                 redNight ? 0xFF4848UL
                          : static_cast<unsigned long>(SKY_MOON_RGB),
                 label, clock,
                 static_cast<int>(std::lround(sky.moonIllumination * 100.0f)));
        append(part);
      }
    }
  }
  // Na 158 px nad středem má kruh displeje asi 350 px.
  fitLabelText(text, sizeof(text), &clock_czech_14, 320, true);
  setTextColor(satellitesStatusLabel, redNight ? COLOR_ERROR : COLOR_OUTSIDE);
  lv_label_set_text(satellitesStatusLabel, text);
  alignCenter(satellitesStatusLabel, 0, SATELLITES_STATUS_OFFSET_Y);
  // Letní noc bez tmy, bez Měsíce a s klidným Kp: prázdný řádek by byl jen
  // podklad bez textu.
  if (text[0] == '\0')
    lv_obj_add_flag(satellitesStatusLabel, LV_OBJ_FLAG_HIDDEN);
  else
    lv_obj_clear_flag(satellitesStatusLabel, LV_OBJ_FLAG_HIDDEN);

  // Jména těles vedle teček.
  for (uint8_t index = 0; index < SKY_MAX_BODIES; ++index) {
    lv_obj_t *label = skyBodyLabels[index];
    if (label == nullptr) continue;
    if (!sky.haveData || index >= sky.labelCount) {
      lv_obj_add_flag(label, LV_OBJ_FLAG_HIDDEN);
      continue;
    }
    const SkyLabel &entry = sky.labels[index];
    lv_label_set_text(label, entry.name);
    setTextColor(label, redNight ? COLOR_ERROR : lv_color_hex(entry.color));
    lv_obj_set_pos(label, entry.x, entry.y);
    lv_obj_clear_flag(label, LV_OBJ_FLAG_HIDDEN);
  }

  // Úkazy: datum tlumeně, text normálně. Leží nad severní oblohou, kde je
  // SkyRender nechal volné.
  const bool eventsAtTop =
      skyEventsAtTop(dashboardRuntimeConfig.satellites.topBearingDeg,
                     dashboardRuntimeConfig.openMeteoLatitude);
  const time_t now = time(nullptr);
  for (uint8_t row = 0; row < SKY_MAX_EVENTS; ++row) {
    lv_obj_t *label = skyEventLabels[row];
    if (label == nullptr) continue;
    if (!sky.haveData || row >= sky.eventCount || now < 1700000000 ||
        dashboardRuntimeConfig.nightSky.hideEvents) {
      lv_obj_add_flag(label, LV_OBJ_FLAG_HIDDEN);
      continue;
    }
    char when[24];
    skyEventWhen(sky.events[row], static_cast<int64_t>(now), english, when,
                 sizeof(when));
    char line[SKY_EVENT_TEXT_LENGTH + 40];
    snprintf(line, sizeof(line), "#%s %s#  %s", redNight ? "FF4848" : "B5B5B5",
             when, sky.events[row].text);
    // Řádek nejdál od středu je nejužší: na 164 px od středu má kruh 350 px.
    const int offsetY = skyEventRowOffsetY(eventsAtTop, row);
    const int halfChord = static_cast<int>(
        std::sqrt(static_cast<float>(236 * 236 - offsetY * offsetY)));
    fitLabelText(line, sizeof(line), &clock_czech_14, 2 * halfChord - 30, true);
    setTextColor(label, redNight ? COLOR_ERROR : COLOR_TEXT);
    lv_label_set_text(label, line);
    alignCenter(label, 0, offsetY);
    lv_obj_clear_flag(label, LV_OBJ_FLAG_HIDDEN);
  }

  updateSatellitesClockLabel();
  updateSkyDetail(sky.detail);
}

bool clockDashboardSwipeSatellites() {
  if (activeScreen != DASHBOARD_SCREEN_SATELLITES || satellitesPage == nullptr ||
      settingsVisible || firmwareUpdateActive || !nightSkyAvailable)
    return false;
  clockDashboardSetSatellitesSkyPage(!satellitesSkyPage);
  return true;
}

bool clockDashboardSatellitesSkyPage() {
  return nightSkyAvailable && satellitesSkyPage;
}

void clockDashboardSetSatellitesSkyPage(bool sky) {
  sky = sky && nightSkyAvailable;
  if (sky == satellitesSkyPage) return;
  // Detail patří té stránce, na které se otevřel.
  satelliteServiceCloseDetail();
  if (satellitesDetailPanel != nullptr)
    lv_obj_add_flag(satellitesDetailPanel, LV_OBJ_FLAG_HIDDEN);
  satellitesSkyPage = sky;
  hideSkyLabels();
  // Řádek oblohy (tma, Kp) do stránky družic na 7" nepatří a počet družic,
  // který by ho jinak přepsal, se tam neukazuje.
  if (!sky && !ROUND_SATELLITES_TEXT_SHOWN && satellitesStatusLabel != nullptr)
    lv_obj_add_flag(satellitesStatusLabel, LV_OBJ_FLAG_HIDDEN);
  // Do příchodu prvního snímku druhé stránky zůstane vidět ta první;
  // plátno se proto schová a vrátí se s dalším snímkem.
  if (satellitesCanvas != nullptr)
    lv_obj_add_flag(satellitesCanvas, LV_OBJ_FLAG_HIDDEN);
}

void clockDashboardSetNightSkyAvailable(bool available) {
  if (nightSkyAvailable == available) return;
  nightSkyAvailable = available;
  if (!available && satellitesSkyPage) {
    satellitesSkyPage = false;
    hideSkyLabels();
  }
}

void clockDashboardSetForecastVisible(bool visible) {
  setActiveScreen(visible ? DASHBOARD_SCREEN_FORECAST
                          : DASHBOARD_SCREEN_CLOCK);
}

void clockDashboardSetForecastAvailable(bool available) {
  if (available && forecastPage == nullptr && dashboardScreen != nullptr) {
    createForecastPage(dashboardScreen);
    layoutForecastPage();
    updateForecastPage();
  }
  if (forecastFeatureAvailable == available) return;
  forecastFeatureAvailable = available;
  // Prstenec předpovědi data potřebuje i bez obrazovky; služba je pak také
  // nezahazuje (maintainForecastFetch).
  if (!available && !forecastFanConfigured()) {
    // Služba mezipaměť zahodí také, takže po opětovném zapnutí nesmí na
    // obrazovce bliknout předpověď z minulé konfigurace.
    forecastDisplayedAvailable = false;
    forecastFetchFailed = false;
    ++forecastFanDataRevision;
    updateForecastPage();
  }
  if (!available && activeScreen == DASHBOARD_SCREEN_FORECAST) {
    activeScreen = DASHBOARD_SCREEN_CLOCK;
    if (forecastPage != nullptr)
      lv_obj_add_flag(forecastPage, LV_OBJ_FLAG_HIDDEN);
    if (!settingsVisible && !firmwareUpdateActive) {
      lv_obj_clear_flag(primaryClockPage(), LV_OBJ_FLAG_HIDDEN);
      lv_obj_move_foreground(primaryClockPage());
    }
    if (forecastVisibilityCallback != nullptr)
      forecastVisibilityCallback(false);
  }
  // O jednu obrazovku v rotaci míň nebo víc: ukazatel musí ubrat či přidat
  // tečku, jinak by sliboval obrazovku, na kterou se nedá přepnout.
  updateScreenDots();
}

void clockDashboardSetForecast(const WeatherForecastData &forecast) {
  if (forecastDisplayed == nullptr) {
    void *memory = heap_caps_malloc(sizeof(WeatherForecastData),
                                    MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (memory == nullptr) return;
    forecastDisplayed = new (memory) WeatherForecastData();
  }
  *forecastDisplayed = forecast;
  forecastDisplayedAvailable = true;
  ++forecastFanDataRevision;
  forecastFetchFailed = false;
  updateForecastPage();
}

void clockDashboardSetWeatherHistory(const WeatherHistoryData *history) {
  if (history != nullptr) {
    if (forecastHistory == nullptr) {
      void *memory = heap_caps_malloc(sizeof(WeatherHistoryData),
                                      MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
      if (memory == nullptr) return;
      forecastHistory = new (memory) WeatherHistoryData();
    }
    *forecastHistory = *history;
  }
  forecastHistoryAvailable = history != nullptr;
  updateForecastPage();
}

void clockDashboardSetForecastFailed(bool failed) {
  forecastFetchFailed = failed;
  // Hláška se ukáže jen tam, kde ještě není co kreslit; stará předpověď na
  // obrazovce je pořád lepší než oznámení, že se ji nepovedlo obnovit.
  if (!forecastDisplayedAvailable) updateForecastPage();
}

void clockDashboardSetRssStatus(const char *message, uint8_t count,
                                int64_t updatedAt) {
  if (rssPage == nullptr) return;
  ++rssRevision;
  rssUpdatedAt = updatedAt;
  const bool footer = updatedAt > 0 && count > 0;
  if (count != rssVisibleItemCount || footer != rssFooterShown) {
    rssFooterShown = footer;
    layoutRssItems(count);
  }
  const bool showMessage = count == 0;
  setObjectVisible(rssStatusLabel, showMessage);
  if (showMessage) {
    const char *text = message != nullptr && message[0] != '\0'
                           ? message
                           : (englishLanguage() ? "Loading news..."
                                                : "Načítám zprávy...");
    lv_label_set_text(rssStatusLabel, text);
  }
  applyRssColors();
}

void clockDashboardSetRssItem(size_t index, const char *title,
                              const char *time, const char *summary) {
  if (rssPage == nullptr || index >= rssVisibleItemCount) return;
  ++rssRevision;
  lv_obj_t *titleLabel = rssTitleLabels[index];
  if (titleLabel == nullptr) return;
  const bool hasTime = time != nullptr && time[0] != '\0';
  String text;
  // Arduino String roste na přesnou délku, takže bez rezervace by každý
  // připsaný znak znamenal realloc. Zdvojené '#' se do odhadu vejdou.
  text.reserve(2 * (title != nullptr ? strlen(title) : 0) +
               2 * (hasTime ? strlen(time) : 0) + RSS_COLOR_TAG_LENGTH +
               sizeof(RSS_TIME_SEPARATOR) + 2);
  if (hasTime) {
    char tag[RSS_COLOR_TAG_LENGTH + 1];
    rssBuildColorTag(tag, rssTimeColor());
    text += tag;
    rssAppendEscaped(text, time);
    text += '#';
    text += RSS_TIME_SEPARATOR;
  }
  rssAppendEscaped(text, title != nullptr ? title : "");
  rssItemHasTime[index] = hasTime;
  lv_label_set_text(titleLabel, text.c_str());
  setObjectVisible(titleLabel, true);

  // Pro detail. Otevřený detail má texty ve vlastních labelech, takže ho
  // obnovení kanálu pod rukama nepřepíše.
  RssDetailText *texts = ensureRssDetailTexts();
  if (texts == nullptr) return;
  RssDetailText &stored = texts[index];
  strlcpy(stored.title, title != nullptr ? title : "", sizeof(stored.title));
  strlcpy(stored.time, hasTime ? time : "", sizeof(stored.time));
  strlcpy(stored.summary, summary != nullptr ? summary : "",
          sizeof(stored.summary));
}

bool clockDashboardSwipeRss() {
  if (activeScreen != DASHBOARD_SCREEN_RSS || !rssDetailOpen ||
      settingsVisible || firmwareUpdateActive)
    return false;
  closeRssDetail();
  return true;
}

bool clockDashboardRssDetailOpen() {
  return activeScreen == DASHBOARD_SCREEN_RSS && rssDetailOpen;
}

void clockDashboardMaintainRssDetail() {
  if (rssDetailOpen && millis() - rssDetailOpenedAt >= RSS_DETAIL_TIMEOUT_MS)
    closeRssDetail();
}

bool clockDashboardSkyVisible() {
  return activeScreen == DASHBOARD_SCREEN_SKY;
}

void clockDashboardSetSkyVisible(bool visible) {
  setActiveScreen(visible ? DASHBOARD_SCREEN_SKY : DASHBOARD_SCREEN_CLOCK);
}

void clockDashboardSetSkyAvailable(bool available) {
#if HODINY_BOARD_LCD7
  // 7" samostatnou obrazovku Slunce a Měsíc nemá: údaje ukazuje sloupec
  // družic z modelu (SkyViewModel) a kotouč Měsíce ze skyMoonPixels. Kulatá
  // stránka nevzniká.
  if (skyMoonPixels == nullptr) {
    allocateSkyMoonPixels();
    updateSkyPage();
  }
  available = false;
#endif
  // Stránka se zakládá až s prvním zapnutím obrazovky, stejně jako agenda.
  if (available && skyPage == nullptr && dashboardScreen != nullptr)
    createSkyPage(dashboardScreen);
  if (skyFeatureAvailable == available) return;
  skyFeatureAvailable = available;
  if (!available && activeScreen == DASHBOARD_SCREEN_SKY) {
    activeScreen = DASHBOARD_SCREEN_CLOCK;
    if (skyPage != nullptr) lv_obj_add_flag(skyPage, LV_OBJ_FLAG_HIDDEN);
    if (!settingsVisible && !firmwareUpdateActive) {
      lv_obj_clear_flag(primaryClockPage(), LV_OBJ_FLAG_HIDDEN);
      lv_obj_move_foreground(primaryClockPage());
    }
  }
  updateScreenDots();
}

void clockDashboardSetSky(const ClockSkyData &data) {
  skyData = data;
  ++skyRevision;
  updateSkyPage();
}

bool clockDashboardAgendaVisible() {
  return activeScreen == DASHBOARD_SCREEN_AGENDA;
}

void clockDashboardSetAgendaVisible(bool visible) {
  setActiveScreen(visible ? DASHBOARD_SCREEN_AGENDA : DASHBOARD_SCREEN_CLOCK);
}

void clockDashboardSetAgendaVisibilityCallback(
    RssVisibilityCallback visibility) {
  agendaVisibilityCallback = visibility;
}

void clockDashboardSetAgendaAvailable(bool available) {
  // Stránka se zakládá až s prvním zapnutím obrazovky, takže dokud ji majitel
  // nechce, nestojí ani jeden objekt LVGL.
  if (available && !agendaScreenCreated && dashboardScreen != nullptr) {
#if !HODINY_BOARD_LCD7
    createAgendaPage(dashboardScreen);
#endif
    agendaScreenCreated = true;
  }
  if (agendaFeatureAvailable == available) return;
  agendaFeatureAvailable = available;
  if (!available && activeScreen == DASHBOARD_SCREEN_AGENDA) {
    activeScreen = DASHBOARD_SCREEN_CLOCK;
    if (agendaPage != nullptr)
      lv_obj_add_flag(agendaPage, LV_OBJ_FLAG_HIDDEN);
    if (!settingsVisible && !firmwareUpdateActive) {
      lv_obj_clear_flag(primaryClockPage(), LV_OBJ_FLAG_HIDDEN);
      lv_obj_move_foreground(primaryClockPage());
    }
    if (agendaVisibilityCallback != nullptr) agendaVisibilityCallback(false);
  }
  // O jednu obrazovku v rotaci míň nebo víc: ukazatel musí ubrat či přidat
  // tečku, jinak by sliboval obrazovku, na kterou se nedá přepnout.
  updateScreenDots();
}

void clockDashboardSetAgendaStatus(const char *message, uint8_t count,
                                   bool ready) {
  if (!agendaScreenCreated) return;
  AgendaViewModel &model = viewModels().agenda;
  ++model.revision;
  if (count > CLOCK_AGENDA_MAX_ITEMS) count = CLOCK_AGENDA_MAX_ITEMS;
  model.count = count;
  agendaEllipsisRow = -1;
  for (AgendaRowViewModel &row : model.rows) row.startsDay = false;
  const bool showMessage = count == 0;
  if (showMessage) {
    // Text si obrazovka skládá sama, aby se přepnutím jazyka přeložil i on.
    // Úspěšné stažení prázdného kalendáře není chyba: den bez události je
    // platný výsledek, takže se místo hlášky o nedostupnosti řekne, že prostě
    // nic není.
    const char *text;
    if (message != nullptr && message[0] != '\0') {
      text = message;
    } else if (ready) {
      text = englishLanguage() ? "Nothing scheduled" : "Nic naplánovaného";
    } else {
      text = englishLanguage() ? "Loading agenda..." : "Načítám agendu...";
    }
    strlcpy(model.status, text, sizeof(model.status));
  }
  if (agendaPage == nullptr) return;
  setObjectVisible(agendaStatusLabel, showMessage);
  if (showMessage) {
    lv_label_set_text(agendaStatusLabel, model.status);
    // Řádky po předchozím naplnění musí zmizet, jinak by hláška ležela přes ně.
    layoutAgendaItems();
  }
  applyAgendaColors();
}

void clockDashboardSetAgendaItem(size_t index, const char *day,
                                 const char *time, const char *title,
                                 uint8_t calendar) {
  AgendaViewModel &model = viewModels().agenda;
  if (!agendaScreenCreated || index >= model.count) return;
  AgendaRowViewModel &row = model.rows[index];
  row.startsDay = day != nullptr && day[0] != '\0';
  strlcpy(row.day, row.startsDay ? day : "", sizeof(row.day));
  strlcpy(row.time, time != nullptr ? time : "", sizeof(row.time));
  strlcpy(row.title, title != nullptr ? title : "", sizeof(row.title));
  row.calendar = calendar;
  ++model.revision;

  if (agendaPage == nullptr) return;
  lv_obj_t *dayLabel = agendaDayLabels[index];
  lv_obj_t *timeLabel = agendaTimeLabels[index];
  lv_obj_t *titleLabel = agendaTitleLabels[index];
  if (dayLabel == nullptr || timeLabel == nullptr || titleLabel == nullptr) {
    return;
  }
  if (row.startsDay) lv_label_set_text(dayLabel, row.day);
  // Celodenní událost nemá čas; kulatá stránka místo něj píše pomlčku.
  lv_label_set_text(timeLabel, row.time[0] != '\0' ? row.time : AGENDA_ALL_DAY_MARK);
  setTextColor(timeLabel, agendaCalendarColor(calendar));
  lv_label_set_text(titleLabel, row.title);

  // Rozmístit jde až po posledním řádku: dřív není známo, kde leží hranice dnů,
  // a řádek s hlavičkou je o její výšku vyšší než ostatní.
  if (index + 1 == model.count) layoutAgendaItems();
}

void clockDashboardSetAgendaCalendars(const char *const *names, size_t count,
                                      const char *updated) {
  ++viewModels().agenda.revision;
  strlcpy(agendaUpdated, updated != nullptr ? updated : "",
          sizeof(agendaUpdated));
  if (count > AGENDA_MAX_CALENDARS) count = AGENDA_MAX_CALENDARS;
  agendaCalendarCount = count;
  for (size_t index = 0; index < count; ++index) {
    strlcpy(agendaCalendarNames[index], names[index] != nullptr ? names[index] : "",
            AGENDA_CALENDAR_NAME_LENGTH);
  }
  updateAgendaLegendLabel();
}

bool clockDashboardSwipeForecast(int8_t direction) {
  if (activeScreen != DASHBOARD_SCREEN_FORECAST || forecastPage == nullptr ||
      settingsVisible || firmwareUpdateActive || direction == 0)
    return false;
  // Tažení doleva (+1) jde k budoucnosti, doprava (-1) k minulosti; z krajní
  // stránky dál nevede nic.
  uint8_t next = forecastPageIndex;
#if HODINY_BOARD_LCD7
  // Na 7" jsou dny trvale pod grafem; tažení střídá naměřených 24 hodin,
  // předpověď a zítřek (doleva k budoucnosti).
  if (forecastPageIndex == FORECAST_PAGE_DAYS) forecastPageIndex = FORECAST_PAGE_CHART;
  const WeatherForecastHour *ignoredHours = nullptr;
  size_t ignoredCount = 0;
  const bool nextAvailable = forecastDisplayedAvailable && forecastDisplayed != nullptr &&
                             forecastNextHours(*forecastDisplayed, ignoredHours, ignoredCount);
  if (direction > 0) {
    if (forecastPageIndex == FORECAST_PAGE_HISTORY) next = FORECAST_PAGE_CHART;
    else if (forecastPageIndex == FORECAST_PAGE_CHART && nextAvailable)
      next = FORECAST_PAGE_NEXT;
  } else {
    if (forecastPageIndex == FORECAST_PAGE_NEXT) next = FORECAST_PAGE_CHART;
    else if (forecastPageIndex == FORECAST_PAGE_CHART && forecastHistoryAvailable)
      next = FORECAST_PAGE_HISTORY;
  }
#else
  if (direction > 0) {
    if (forecastPageIndex == FORECAST_PAGE_HISTORY) next = FORECAST_PAGE_CHART;
    else if (forecastPageIndex == FORECAST_PAGE_CHART) next = FORECAST_PAGE_DAYS;
  } else {
    if (forecastPageIndex == FORECAST_PAGE_DAYS) next = FORECAST_PAGE_CHART;
    else if (forecastPageIndex == FORECAST_PAGE_CHART && forecastHistoryAvailable)
      next = FORECAST_PAGE_HISTORY;
  }
#endif
  if (next == forecastPageIndex) return false;
  forecastPageIndex = next;
  updateForecastPage();
  updateForecastChartIcons(next != FORECAST_PAGE_DAYS);
  if (forecastChart != nullptr) lv_obj_invalidate(forecastChart);
  return true;
}

size_t clockDashboardRecentEvents(uint32_t *seconds, uint8_t *codes,
                                  size_t capacity) {
  const uint32_t total = eventCount;
  const size_t count = std::min<size_t>(capacity, std::min<size_t>(total, EVENT_HISTORY));
  for (size_t index = 0; index < count; ++index) {
    const size_t slot = (total - count + index) % EVENT_HISTORY;
    seconds[index] = eventSeconds[slot];
    codes[index] = eventCodes[slot];
  }
  return count;
}

bool clockDashboardSwipeSchool() {
#if HODINY_BOARD_LCD7
  // 7" má všechno na jedné stránce; tažení vede na další obrazovku.
  return false;
#endif
  if (activeScreen != DASHBOARD_SCREEN_SCHOOL || schoolPage == nullptr ||
      settingsVisible || firmwareUpdateActive)
    return false;
  // Rozvrh, testy a známky, zprávy a nástěnka dokola; stránka, pro kterou
  // server nic neposílá, se přeskočí. Zpátky na rozvrh se dá vždycky.
  uint8_t next = schoolPageIndex;
  do {
    next = static_cast<uint8_t>((next + 1) % SCHOOL_PAGES);
  } while (!schoolPageAvailable(next));
  if (next == schoolPageIndex) return false;
  schoolPageIndex = next;
  layoutSchoolPage();
  return true;
}

bool clockDashboardSchoolVisible() {
  return activeScreen == DASHBOARD_SCREEN_SCHOOL;
}

void clockDashboardSetSchoolVisible(bool visible) {
  setActiveScreen(visible ? DASHBOARD_SCREEN_SCHOOL : DASHBOARD_SCREEN_CLOCK);
}

void clockDashboardSetSchoolVisibilityCallback(
    RssVisibilityCallback visibility) {
  schoolVisibilityCallback = visibility;
}

void clockDashboardSetSchoolAvailable(bool available) {
  // Stránka se zakládá až s prvním zapnutím obrazovky, stejně jako agenda.
  if (available && schoolPage == nullptr && dashboardScreen != nullptr)
    createSchoolPage(dashboardScreen);
  if (schoolFeatureAvailable == available) return;
  schoolFeatureAvailable = available;
  if (!available && activeScreen == DASHBOARD_SCREEN_SCHOOL) {
    activeScreen = DASHBOARD_SCREEN_CLOCK;
    if (schoolPage != nullptr) lv_obj_add_flag(schoolPage, LV_OBJ_FLAG_HIDDEN);
    if (!settingsVisible && !firmwareUpdateActive) {
      lv_obj_clear_flag(primaryClockPage(), LV_OBJ_FLAG_HIDDEN);
      lv_obj_move_foreground(primaryClockPage());
    }
    if (schoolVisibilityCallback != nullptr) schoolVisibilityCallback(false);
  }
  updateScreenDots();
}

bool clockDashboardSetSchool(const SchoolFeed *feed, const char *message) {
  if (schoolPage == nullptr) return false;
  ++schoolRevision;
#if HODINY_BOARD_LCD7
  if (feed != nullptr) {
    if (schoolLcd7Feed == nullptr)
      schoolLcd7Feed = static_cast<SchoolFeed *>(
          heap_caps_malloc(sizeof(SchoolFeed), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (schoolLcd7Feed != nullptr) memcpy(schoolLcd7Feed, feed, sizeof(SchoolFeed));
  }
#endif
  schoolReady = feed != nullptr;
  strlcpy(schoolMessage, message != nullptr ? message : "",
          sizeof(schoolMessage));
  if (feed == nullptr) {
    schoolDayCount = 0;
    schoolHasHomework = false;
    schoolHomeworkCount = 0;
    schoolHomeworkTotal = 0;
    schoolMealCount = 0;
    for (bool &today : schoolMealToday) today = false;
    for (bool &newDay : schoolMealNewDay) newDay = false;
    for (uint8_t &rows : schoolMealRows) rows = 0;
    for (uint8_t &lines : schoolMealTextLines) lines = 0;
    schoolHasMessages = schoolHasMarks = schoolHasNotices = false;
    schoolHasTests = false;
    schoolTestCount = schoolTestTotal = 0;
    schoolMessageCount = schoolMessageTotal = 0;
    schoolMarkCount = schoolMarkTotal = 0;
    schoolNoticeCount = schoolNoticeTotal = 0;
    schoolHasFamily = false;
    schoolFamilyCount = schoolFamilyTotal = 0;
    schoolNewsUpdated[0] = '\0';
    schoolTimetableUpdated[0] = '\0';
    layoutSchoolPage();
    return true;
  }
  // Počet dnů určuje šířku sloupců, a tu potřebuje výběr mezi plným názvem
  // předmětu a zkratkou níž.
  // Kulatá stránka má dva sloupce; 7" drží ve feedu dnů víc (týdenní mřížka).
  schoolDayCount = static_cast<uint8_t>(
      feed->dayCount < SCHOOL_ROUND_DAYS ? feed->dayCount : SCHOOL_ROUND_DAYS);
  const int subjectWidth = schoolSubjectWidth();
  for (size_t dayIndex = 0; dayIndex < SCHOOL_ROUND_DAYS; ++dayIndex) {
    const bool present = dayIndex < feed->dayCount;
    schoolLessonCounts[dayIndex] =
        present ? static_cast<uint8_t>(feed->days[dayIndex].lessonCount) : 0;
    schoolDayToday[dayIndex] = present && feed->days[dayIndex].today;
    schoolEndTimes[dayIndex][0] = '\0';
    for (size_t index = 0; index < SCHOOL_MAX_LESSONS; ++index) {
      schoolLessonStates[dayIndex][index] = SchoolLessonState::Normal;
      schoolLessonTimes[dayIndex][index] = SchoolLessonTime{};
    }
    if (!present) continue;
    const SchoolDay &day = feed->days[dayIndex];
    strlcpy(schoolEndTimes[dayIndex], day.end, sizeof(schoolEndTimes[dayIndex]));
    // Ve dvou sloupcích se den v týdnu nevejde; "DNES" a "ZÍTRA" vedle sebe
    // stačí a vzdálenější den nese datum.
    char *heading = schoolHeadings[dayIndex];
    const size_t headingSize = sizeof(schoolHeadings[dayIndex]);
    if (feed->dayCount < 2 && day.weekday[0] != '\0') {
      snprintf(heading, headingSize, "%s, %s", day.day, day.weekday);
    } else {
      strlcpy(heading, day.day, headingSize);
    }
    for (size_t index = 0; index < day.lessonCount; ++index) {
      const SchoolLesson &lesson = day.lessons[index];
      schoolLessonStates[dayIndex][index] = lesson.state;
      schoolLessonTimes[dayIndex][index] = schoolLessonTime(lesson);
      lv_label_set_text(schoolHourLabels[dayIndex][index], lesson.hour);
      const bool canceled = lesson.state == SchoolLessonState::Canceled;
      // Odpadlá hodina nese poznámku přímo za předmětem.
      const char *suffix =
          canceled ? (englishLanguage() ? " - off" : " - odpadá") : "";
      const auto fits = [&](const char *name) {
        char text[SCHOOL_SUBJECT_LENGTH + 16];
        snprintf(text, sizeof(text), "%s%s", name, suffix);
        return lv_txt_get_width(text, strlen(text), &clock_czech_16, 0,
                                LV_TEXT_FLAG_NONE) <= subjectWidth;
      };
      // Plný název, dokud se vejde; zkratka "Čj" řekne víc než useknuté
      // "Český jazyk a l...".
      const char *subject = lesson.subject;
      if (lesson.abbrev[0] != '\0' && !fits(lesson.subject))
        subject = lesson.abbrev;
      char text[SCHOOL_SUBJECT_LENGTH + 16];
      snprintf(text, sizeof(text), "%s%s", subject, suffix);
      lv_label_set_text(schoolSubjectLabels[dayIndex][index], text);
    }
  }
  schoolHasHomework = feed->hasHomework;
  schoolHomeworkCount = static_cast<uint8_t>(feed->homeworkCount);
  schoolHomeworkTotal = static_cast<uint8_t>(
      feed->homeworkTotal < UINT8_MAX ? feed->homeworkTotal : UINT8_MAX);
  for (size_t index = 0; index < feed->homeworkCount; ++index) {
    const SchoolHomework &task = feed->homework[index];
    lv_label_set_text(schoolDueLabels[index], task.due);
    char text[SCHOOL_SHORT_LENGTH + SCHOOL_TITLE_LENGTH + 4];
    if (task.abbrev[0] != '\0') {
      snprintf(text, sizeof(text), "%s: %s", task.abbrev, task.title);
    } else {
      strlcpy(text, task.title, sizeof(text));
    }
    lv_label_set_text(schoolTaskLabels[index], text);
  }
  const auto clampCount = [](size_t value) {
    return static_cast<uint8_t>(value < UINT8_MAX ? value : UINT8_MAX);
  };
  schoolMealCount = clampCount(feed->mealCount);
  for (size_t index = 0; index < feed->mealCount; ++index) {
    const SchoolMeal &meal = feed->meals[index];
    // Den se píše jednou za den, nad jídla, která pod něj patří.
    schoolMealToday[index] = meal.today;
    schoolMealNewDay[index] =
        index == 0 || strcmp(meal.when, feed->meals[index - 1].when) != 0;
    lv_label_set_text(schoolMealWhenLabels[index], meal.when);
    char text[SCHOOL_MEAL_WHO_LENGTH + SCHOOL_TITLE_LENGTH + 4];
    if (meal.who[0] != '\0') {
      snprintf(text, sizeof(text), "%s: %s", meal.who, meal.text);
    } else {
      strlcpy(text, meal.text, sizeof(text));
    }
    lv_label_set_text(schoolMealTextLabels[index], text);
    // Na kolik řádků se název láme, se měří tady, z právě složeného textu.
    // V popisku už ho měřit nejde: LONG_DOT přepíše to, co se nevešlo, třemi
    // tečkami přímo v jeho textu, takže zkrácený název by se pak vždycky
    // "vešel" na jeden řádek a na druhý by se nikdy nedostal.
    const int rowWidth = SCHOOL_RIGHT - schoolColumnLeft(0);
    const int lines = schoolRowTextWidth(text) > rowWidth ? 2 : 1;
    schoolMealTextLines[index] = static_cast<uint8_t>(lines);
    schoolMealRows[index] =
        static_cast<uint8_t>(lines + (schoolMealNewDay[index] ? 1 : 0));
    // Výška hned při vložení textu: LONG_DOT se jinak rozhodne podle staré
    // jednořádkové výšky a zkrátí i to, co se na dva řádky vejde.
    lv_obj_set_width(schoolMealTextLabels[index], rowWidth);
    lv_obj_set_height(schoolMealTextLabels[index], lines * schoolLineHeight());
  }
  schoolHasMessages = feed->hasMessages;
  schoolMessageCount = clampCount(feed->messageCount);
  schoolMessageTotal = clampCount(feed->messageTotal);
  for (size_t index = 0; index < feed->messageCount; ++index) {
    const SchoolMessage &message = feed->messages[index];
    schoolMessageCalendar[index] = message.calendar;
    lv_label_set_text(schoolMessageWhenLabels[index], message.when);
    char text[SCHOOL_SENDER_LENGTH + SCHOOL_TITLE_LENGTH + 4];
    if (message.sender[0] != '\0') {
      snprintf(text, sizeof(text), "%s: %s", message.sender, message.title);
    } else {
      strlcpy(text, message.title, sizeof(text));
    }
    lv_label_set_text(schoolMessageTextLabels[index], text);
  }
  schoolHasMarks = feed->hasMarks;
  schoolMarkCount = clampCount(feed->markCount);
  schoolMarkTotal = clampCount(feed->markTotal);
  for (size_t index = 0; index < feed->markCount; ++index) {
    const SchoolMark &mark = feed->marks[index];
    lv_label_set_text(schoolMarkWhenLabels[index], mark.when);
    // "M 1  Násobilka": zkratka předmětu, známka a téma, pokud je.
    const char *subject = mark.abbrev[0] != '\0' ? mark.abbrev : mark.subject;
    char text[SCHOOL_SUBJECT_LENGTH + SCHOOL_MARK_LENGTH +
              SCHOOL_TITLE_LENGTH + 8];
    snprintf(text, sizeof(text), "%s%s%s%s%s", subject,
             subject[0] != '\0' ? " " : "", mark.mark,
             mark.theme[0] != '\0' ? "  " : "", mark.theme);
    lv_label_set_text(schoolMarkTextLabels[index], text);
  }
  schoolHasTests = feed->hasTests;
  schoolTestCount = clampCount(feed->testCount);
  schoolTestTotal = clampCount(feed->testTotal);
  for (size_t index = 0; index < feed->testCount; ++index) {
    const SchoolTest &test = feed->tests[index];
    schoolTestCalendar[index] = test.calendar;
    schoolTestDone[index] = test.done;
    lv_label_set_text(schoolTestWhenLabels[index], test.when);
    // "M  Test - převody jednotek": zkratka předmětu a téma.
    const char *subject = test.abbrev[0] != '\0' ? test.abbrev : test.subject;
    char text[SCHOOL_SUBJECT_LENGTH + SCHOOL_TITLE_LENGTH + 4];
    snprintf(text, sizeof(text), "%s%s%s", subject,
             subject[0] != '\0' && test.theme[0] != '\0' ? "  " : "",
             test.theme);
    lv_label_set_text(schoolTestTextLabels[index], text);
  }
  schoolHasNotices = feed->hasNotices;
  schoolNoticeCount = clampCount(feed->noticeCount);
  schoolNoticeTotal = clampCount(feed->noticeTotal);
  strlcpy(schoolNewsUpdated, feed->newsUpdated, sizeof(schoolNewsUpdated));
  strlcpy(schoolTimetableUpdated, feed->timetableUpdated,
          sizeof(schoolTimetableUpdated));
  for (size_t index = 0; index < feed->noticeCount; ++index) {
    const SchoolNotice &notice = feed->notices[index];
    schoolNoticeCalendar[index] = notice.calendar;
    lv_label_set_text(schoolNoticeWhenLabels[index], notice.when);
    // "Střevní problémy: děti v budově..." - label useknutý na jeden řádek.
    char text[2 * SCHOOL_TITLE_LENGTH + 4];
    if (notice.text[0] != '\0') {
      snprintf(text, sizeof(text), "%s: %s", notice.title, notice.text);
    } else {
      strlcpy(text, notice.title, sizeof(text));
    }
    lv_label_set_text(schoolNoticeTextLabels[index], text);
  }
  schoolHasFamily = feed->hasFamily;
  schoolFamilyCount = clampCount(feed->familyCount);
  schoolFamilyTotal = clampCount(feed->familyTotal);
  for (size_t index = 0; index < schoolFamilyCount; ++index) {
    const SchoolNotice &line = feed->family[index];
    lv_label_set_text(schoolFamilyWhenLabels[index], line.when);
    // "Adam vychází 13:35–13:48: ve škole od 7:33" jako u nástěnky.
    char text[2 * SCHOOL_TITLE_LENGTH + 4];
    if (line.text[0] != '\0') {
      snprintf(text, sizeof(text), "%s: %s", line.title, line.text);
    } else {
      strlcpy(text, line.title, sizeof(text));
    }
    lv_label_set_text(schoolFamilyTextLabels[index], text);
    // Na dva řádky jen to, co se do jednoho nevejde (měřeno proti nejužšímu
    // místu kruhu, kam řádek dětí padne); výška hned, jinak LONG_DOT zkrátí
    // podle staré jednořádkové.
    const int rowWidth = SCHOOL_RIGHT - SCHOOL_NEWS_LEFT - SCHOOL_DUE_WIDTH - SCHOOL_COLUMN_GAP;
    schoolFamilyLines[index] = schoolRowTextWidth(text) > rowWidth ? 2 : 1;
    lv_obj_set_height(schoolFamilyTextLabels[index],
                      schoolFamilyLines[index] * schoolLineHeight());
  }
  layoutSchoolPage();
  return true;
}

void clockDashboardSetRadarVisible(bool visible) { setRadarVisible(visible); }

void clockDashboardSetRadarWarning(const char *event, const char *tail,
                                   uint8_t level) {
  const char *name = event == nullptr ? "" : event;
  const char *rest = tail == nullptr ? "" : tail;
  if (strcmp(radarWarningEvent, name) == 0 &&
      strcmp(radarWarningTail, rest) == 0 && radarWarningLevel == level)
    return;
  strlcpy(radarWarningEvent, name, sizeof(radarWarningEvent));
  strlcpy(radarWarningTail, rest, sizeof(radarWarningTail));
  radarWarningLevel = level;
  updateRadarWarningLabel();
}

void clockDashboardSetRainAlertNote(const char *note) {
  const char *text = note == nullptr ? "" : note;
  if (strcmp(rainAlertNote, text) == 0) return;
  strlcpy(rainAlertNote, text, sizeof(rainAlertNote));
  updateRadarClockLabel();
}

bool clockDashboardAutomaticRotationAllowed() {
  return !settingsVisible && !firmwareUpdateActive;
}

// Hláška, řádek o snímku a rozsah do modelu radaru (RadarViewModel).
void composeRadarModel(bool haveFrame, const char *frameTime, uint16_t radiusKm,
                       bool busy, bool latestFrame, uint8_t currentFrameNumber,
                       uint16_t displayedRadiusKm, bool mapOnly) {
  RadarViewModel &model = viewModels().radar;
  ++model.revision;
  model.haveFrame = haveFrame;
  if (haveFrame) model.frameShown = true;
  // Bez snímku jen hláška; řádek o snímku a rozsah zůstanou z minula.
  if (!haveFrame) {
    strlcpy(model.status, radarEmptyStateText(busy), sizeof(model.status));
    return;
  }

  // Řádek o snímku: nejnovější se pojmenuje "NYNÍ" a zezelená, starší nese
  // svoje stáří. Bez zelené v nočním červeném režimu, kde by byla jediná
  // barevná věc na displeji.
  char *frameText = model.frame;
  const size_t frameCapacity = sizeof(model.frame);
  const bool haveTime = frameTime != nullptr && frameTime[0] != '\0';
  if (haveTime && latestFrame) {
    const bool highlight = !redNightVisualEnabled();
    snprintf(frameText, frameCapacity, "%s%s %s%s",
             highlight ? "#65FF45 " : "", englishLanguage() ? "NOW" : "NYNÍ",
             frameTime, highlight ? "#" : "");
  } else if (haveTime) {
    const int minutesAgo = radarFrameMinutesAgo(frameTime);
    if (minutesAgo > 0)
      snprintf(frameText, frameCapacity, "-%d %s  %s", minutesAgo,
               englishLanguage() ? "min" : "min", frameTime);
    else
      snprintf(frameText, frameCapacity, "%s", frameTime);
  } else if (currentFrameNumber == 0 && !mapOnly) {
    // Zatím jen podkladová mapa: na místo času snímku patří, že se radar
    // načítá. Prázdný řádek vypadal, jako by se nic nedělo.
    snprintf(frameText, frameCapacity, "%s", radarEmptyStateText(busy));
  } else {
    frameText[0] = '\0';
  }

  // Rozsah dole nad svými tečkami. Zdroj dat se nejmenuje: vybírá se
  // v nastavení a mění se nanejvýš jednou za život hodin, takže by na každém
  // snímku jen ubíral místo. Kdo ho potřebuje ověřit, najde ho na záložce
  // Meteoradar i na stránce diagnostiky. U RainVieweru je v popisku poloměr,
  // který vybrané přiblížení opravdu dává.
  // Verzálkami: z háčků a čárek mají dashboardové fonty jen ty nad velkými
  // písmeny, takže malé "á" v "Celá ČR" by skončilo prázdným čtverečkem.
  if (radiusKm == 0)
    snprintf(model.range, sizeof(model.range), "%s",
             englishLanguage() ? "ALL OF CZECHIA" : "CELÁ ČR");
  else
    snprintf(model.range, sizeof(model.range), "%u km", displayedRadiusKm);
  model.rangeKm = radiusKm;
}

void clockDashboardSetRadarSnapshot(const uint16_t *pixels,
                                    const char *frameTime, uint16_t radiusKm,
                                    const char *message, bool loading,
                                    bool fullPreparationInProgress,
                                    bool latestFrame,
                                    uint8_t currentFrameNumber,
                                    uint8_t animationFrameCount,
                                    uint16_t displayedRadiusKm, bool mapOnly) {
  const bool haveFrame = pixels != nullptr;
#if HODINY_BOARD_LCD7
  // 7" kreslí z modelu a vlastního plátna; kulatá stránka mu není potřeba.
  radarFullPreparationInProgress = fullPreparationInProgress;
  composeRadarModel(haveFrame, frameTime, radiusKm,
                    loading || fullPreparationInProgress, latestFrame,
                    currentFrameNumber, displayedRadiusKm, mapOnly);
  lcd7::radarFrameChanged(pixels);
  // Počet snímků a právě zobrazený snímek pro tečky ve sloupci 7".
  updateRadarFrameDots(haveFrame ? animationFrameCount : 0, currentFrameNumber);
#endif
  if (radarCanvas == nullptr || radarStatusLabel == nullptr ||
      radarTitleLabel == nullptr || radarRangeLabel == nullptr)
    return;
#if !HODINY_BOARD_LCD7
  radarFullPreparationInProgress = fullPreparationInProgress;
  composeRadarModel(haveFrame, frameTime, radiusKm,
                    loading || fullPreparationInProgress, latestFrame,
                    currentFrameNumber, displayedRadiusKm, mapOnly);
#endif
  const RadarViewModel &model = viewModels().radar;
  if (haveFrame) {
    lv_canvas_set_buffer(radarCanvas, const_cast<uint16_t *>(pixels),
                         CHMI_RADAR_VIEW_WIDTH, CHMI_RADAR_VIEW_HEIGHT,
                         LV_IMG_CF_TRUE_COLOR);
    lv_obj_clear_flag(radarCanvas, LV_OBJ_FLAG_HIDDEN);
    lv_obj_invalidate(radarCanvas);
  }
  updateRadarFrameDots(haveFrame ? animationFrameCount : 0, currentFrameNumber);
  updateRadarRangeDots(radiusKm);
  updateOverlayStatusLabels();

  // Bez jediného snímku není co překrývat: doprostřed přijde hláška a zbytek
  // výbavy obrazovky se schová, aby prázdný kruh nevypadal jako porucha.
  if (!haveFrame) {
    lv_label_set_text(radarStatusLabel, model.status);
    alignCenter(radarStatusLabel, 0, 0);
    lv_obj_clear_flag(radarStatusLabel, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(radarTitleLabel, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(radarRangeLabel, LV_OBJ_FLAG_HIDDEN);
    return;
  }
  lv_obj_add_flag(radarStatusLabel, LV_OBJ_FLAG_HIDDEN);

  lv_label_set_text(radarTitleLabel, model.frame);
  alignCenter(radarTitleLabel, 0, RADAR_FRAME_LABEL_OFFSET_Y);
  setObjectVisible(radarTitleLabel, model.frame[0] != '\0');

  lv_label_set_text(radarRangeLabel, model.range);
  alignCenter(radarRangeLabel, 0, RADAR_RANGE_LABEL_OFFSET_Y);
  lv_obj_clear_flag(radarRangeLabel, LV_OBJ_FLAG_HIDDEN);
}

void clockDashboardSetWifiAddress(const char *ipAddress) {
  if (firmwareUpdateActive) return;
  if (wifiAddressLabel == nullptr) return;
  if (ipAddress == nullptr || ipAddress[0] == '\0') {
    lv_label_set_text(wifiAddressLabel, "");
    return;
  }
  char text[32];
  snprintf(text, sizeof(text), "IP  %s", ipAddress);
  lv_label_set_text(wifiAddressLabel, text);
  alignCenter(wifiAddressLabel, 0, -112);
}

void clockDashboardSetFirmwareVersion(const char *version,
                                      bool updateAvailable) {
  if (firmwareUpdateActive) return;
  if (firmwareVersionLabel == nullptr) return;
  if (version == nullptr || version[0] == '\0') {
    lv_label_set_text(firmwareVersionLabel, "");
    return;
  }
  char text[32];
  snprintf(text, sizeof(text), "FW  %s", version);
  lv_label_set_text(firmwareVersionLabel, text);
  lv_obj_set_style_text_color(
      firmwareVersionLabel, updateAvailable ? COLOR_ERROR : COLOR_MUTED, 0);
  alignCenter(firmwareVersionLabel, 0, -88);
}

void clockDashboardSetFirmwareUpdateActive(bool active) {
  if (firmwareUpdateOverlay == nullptr || firmwareUpdateActive == active) return;
  firmwareUpdateActive = active;
  if (active) {
    clockDashboardHideNotification();
    clockDashboardSetFirmwareUpdateBlack(false);
    lv_obj_add_flag(primaryClockPage(), LV_OBJ_FLAG_HIDDEN);
    if (radarPage != nullptr) lv_obj_add_flag(radarPage, LV_OBJ_FLAG_HIDDEN);
    if (rssPage != nullptr) lv_obj_add_flag(rssPage, LV_OBJ_FLAG_HIDDEN);
    if (agendaPage != nullptr) lv_obj_add_flag(agendaPage, LV_OBJ_FLAG_HIDDEN);
    if (schoolPage != nullptr) lv_obj_add_flag(schoolPage, LV_OBJ_FLAG_HIDDEN);
    if (forecastPage != nullptr)
      lv_obj_add_flag(forecastPage, LV_OBJ_FLAG_HIDDEN);
    if (planesPage != nullptr)
      lv_obj_add_flag(planesPage, LV_OBJ_FLAG_HIDDEN);
    if (satellitesPage != nullptr)
      lv_obj_add_flag(satellitesPage, LV_OBJ_FLAG_HIDDEN);
    if (trafficPage != nullptr)
      lv_obj_add_flag(trafficPage, LV_OBJ_FLAG_HIDDEN);
    if (controlsPage != nullptr)
      lv_obj_add_flag(controlsPage, LV_OBJ_FLAG_HIDDEN);
    if (familyPage != nullptr) lv_obj_add_flag(familyPage, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(settingsPage, LV_OBJ_FLAG_HIDDEN);
    if (activeScreen == DASHBOARD_SCREEN_RADAR &&
        radarVisibilityCallback != nullptr)
      radarVisibilityCallback(false);
    // Radar letadel stahuje jen zapnutý; bez tohohle by během aktualizace
    // soupeřil o síť s OTA.
    if (activeScreen == DASHBOARD_SCREEN_PLANES &&
        planesVisibilityCallback != nullptr)
      planesVisibilityCallback(false);
    if (activeScreen == DASHBOARD_SCREEN_SATELLITES &&
        satellitesVisibilityCallback != nullptr)
      satellitesVisibilityCallback(false);
    if (activeScreen == DASHBOARD_SCREEN_TRAFFIC &&
        trafficVisibilityCallback != nullptr)
      trafficVisibilityCallback(false);
    if (activeScreen == DASHBOARD_SCREEN_CONTROLS &&
        controlsVisibilityCallback != nullptr)
      controlsVisibilityCallback(false);
    lv_obj_clear_flag(firmwareUpdateOverlay, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(firmwareUpdateOverlay);
    updateScreenDots();
  } else {
    lv_obj_add_flag(firmwareUpdateOverlay, LV_OBJ_FLAG_HIDDEN);
    if (settingsVisible) {
      lv_obj_clear_flag(settingsPage, LV_OBJ_FLAG_HIDDEN);
    } else if (activeScreen == DASHBOARD_SCREEN_RADAR) {
      if (radarPage != nullptr) lv_obj_clear_flag(radarPage, LV_OBJ_FLAG_HIDDEN);
      if (radarVisibilityCallback != nullptr) radarVisibilityCallback(true);
    } else if (activeScreen == DASHBOARD_SCREEN_RSS && rssPage != nullptr) {
      lv_obj_clear_flag(rssPage, LV_OBJ_FLAG_HIDDEN);
    } else if (activeScreen == DASHBOARD_SCREEN_AGENDA && agendaScreenCreated) {
      if (agendaPage != nullptr) lv_obj_clear_flag(agendaPage, LV_OBJ_FLAG_HIDDEN);
      // Bez tohohle by se po přerušené aktualizaci obrazovka vrátila, ale
      // služba by zůstala vypnutá a už nikdy nic nestáhla.
      if (agendaVisibilityCallback != nullptr) agendaVisibilityCallback(true);
    } else if (activeScreen == DASHBOARD_SCREEN_SCHOOL &&
               schoolPage != nullptr) {
      lv_obj_clear_flag(schoolPage, LV_OBJ_FLAG_HIDDEN);
      if (schoolVisibilityCallback != nullptr) schoolVisibilityCallback(true);
    } else if (activeScreen == DASHBOARD_SCREEN_FORECAST &&
               forecastPage != nullptr) {
      lv_obj_clear_flag(forecastPage, LV_OBJ_FLAG_HIDDEN);
    } else if (activeScreen == DASHBOARD_SCREEN_PLANES && planesScreenCreated) {
      if (planesPage != nullptr) lv_obj_clear_flag(planesPage, LV_OBJ_FLAG_HIDDEN);
      // Bez tohohle by se po přerušené aktualizaci obrazovka vrátila, ale
      // služba by zůstala vypnutá a už nikdy nic nestáhla.
      if (planesVisibilityCallback != nullptr) planesVisibilityCallback(true);
    } else if (activeScreen == DASHBOARD_SCREEN_SATELLITES &&
               satellitesPage != nullptr) {
      lv_obj_clear_flag(satellitesPage, LV_OBJ_FLAG_HIDDEN);
      // Jinak by služba po přerušené aktualizaci zůstala vypnutá.
      if (satellitesVisibilityCallback != nullptr)
        satellitesVisibilityCallback(true);
    } else if (activeScreen == DASHBOARD_SCREEN_TRAFFIC &&
               trafficPage != nullptr) {
      lv_obj_clear_flag(trafficPage, LV_OBJ_FLAG_HIDDEN);
      if (trafficVisibilityCallback != nullptr) trafficVisibilityCallback(true);
    } else if (activeScreen == DASHBOARD_SCREEN_CONTROLS &&
               controlsPage != nullptr) {
      lv_obj_clear_flag(controlsPage, LV_OBJ_FLAG_HIDDEN);
      if (controlsVisibilityCallback != nullptr) controlsVisibilityCallback(true);
    } else if (activeScreen == DASHBOARD_SCREEN_FAMILY_NEWS &&
               familyPage != nullptr) {
      lv_obj_clear_flag(familyPage, LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_obj_clear_flag(primaryClockPage(), LV_OBJ_FLAG_HIDDEN);
    }
    clockDashboardUpdate(currentValues);
    updateScreenDots();
  }
  lv_obj_invalidate(lv_scr_act());
}

void clockDashboardSetFirmwareUpdateBlack(bool black) {
  if (firmwareUpdateTitleLabel == nullptr ||
      firmwareUpdateCountdownLabel == nullptr) return;
  if (black) {
    lv_obj_add_flag(firmwareUpdateTitleLabel, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(firmwareUpdateCountdownLabel, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_clear_flag(firmwareUpdateTitleLabel, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(firmwareUpdateCountdownLabel, LV_OBJ_FLAG_HIDDEN);
  }
  lv_obj_invalidate(firmwareUpdateOverlay);
}

void clockDashboardSetFirmwareUpdateCountdown(uint8_t seconds) {
  if (firmwareUpdateTitleLabel == nullptr ||
      firmwareUpdateCountdownLabel == nullptr) return;
  char text[4];
  snprintf(text, sizeof(text), "%u", seconds);
  lv_obj_clear_flag(firmwareUpdateTitleLabel, LV_OBJ_FLAG_HIDDEN);
  lv_obj_clear_flag(firmwareUpdateCountdownLabel, LV_OBJ_FLAG_HIDDEN);
  lv_obj_set_style_text_opa(firmwareUpdateTitleLabel, LV_OPA_COVER, 0);
  lv_obj_set_style_text_opa(firmwareUpdateCountdownLabel, LV_OPA_COVER, 0);
  lv_label_set_text(firmwareUpdateCountdownLabel, text);
  alignCenter(firmwareUpdateCountdownLabel, 0, 35);
  lv_obj_move_foreground(firmwareUpdateTitleLabel);
  lv_obj_move_foreground(firmwareUpdateCountdownLabel);
  lv_obj_invalidate(firmwareUpdateOverlay);
}

void clockDashboardSetWebActive(bool active) {
  webActive = active;
  if (firmwareUpdateActive) return;
  applyDashboardColors();
}

void clockDashboardSetLightningAlert(bool active, float nearestKm) {
  if (lightningStatusLabel == nullptr) return;
  char text[24] = LV_SYMBOL_CHARGE;
  if (active) {
    // Pod kilometr je lokalizace úderu hrubší než číslo.
    if (nearestKm >= 1.0f)
      snprintf(text, sizeof(text), LV_SYMBOL_CHARGE " %d km",
               static_cast<int>(lroundf(nearestKm)));
    else
      strlcpy(text, LV_SYMBOL_CHARGE " <1 km", sizeof(text));
  }
  LightningViewModel &model = viewModels().lightning;
  if (active == lightningAlertActive && strcmp(model.text, text) == 0) return;
  lightningAlertActive = active;
  model.active = active;
  strlcpy(model.text, text, sizeof(model.text));
  lv_label_set_text(lightningStatusLabel, model.text);
  if (valuesLightningLabel != nullptr) {
    lv_label_set_text(valuesLightningLabel, text);
    alignCenter(valuesLightningLabel, 0, 208);
    setObjectVisible(valuesLightningLabel, active);
  }
  if (firmwareUpdateActive) return;
  alignConnectionStatusIcons();
}

void clockDashboardSetWifiConnected(bool connected) {
  wifiConnected = connected;
  if (firmwareUpdateActive) return;
  applyDashboardColors();
}

void clockDashboardSetWebPasswordResetCallback(
    WebPasswordResetCallback callback) {
  webPasswordResetCallback = callback;
}

void clockDashboardSetWebPasswordConfigured(bool configured) {
  webPasswordConfigured = configured;
  webPasswordResetArmedUntil = 0;
  webPasswordResetResult = WebPasswordResetResult::None;
  updateWebPasswordPage();
}

void clockDashboardSetWebMode(uint8_t mode) {
  selectedWebMode = constrain(mode, static_cast<uint8_t>(0),
                              static_cast<uint8_t>(2));
  if (webModeDropdown != nullptr)
    lv_dropdown_set_selected(webModeDropdown, selectedWebMode);
}

void clockDashboardSetDate(const char *dateText) {
  if (firmwareUpdateActive) return;
  if (valuesDateLabel != nullptr) lv_label_set_text(valuesDateLabel, dateText);
  DateViewModel &model = viewModels().date;
  if (strcmp(model.date, dateText) != 0) {
    strlcpy(model.date, dateText, sizeof(model.date));
    ++model.revision;
  }
  if (strcmp(lv_label_get_text(dateLabel), model.date) == 0) return;
  lv_label_set_text(dateLabel, model.date);
  alignCenter(dateLabel, 0, analogLayoutEnabled() ? -142 : -43);
}

void clockDashboardSetNameday(const char *nameday) {
  if (firmwareUpdateActive) return;
  const char *value = nameday != nullptr ? nameday : "";
  if (valuesNamedayLabel != nullptr) {
    lv_label_set_text(valuesNamedayLabel, value);
    alignCenter(valuesNamedayLabel, 0, -108);
  }
  DateViewModel &model = viewModels().date;
  if (strcmp(model.nameday, value) != 0) {
    strlcpy(model.nameday, value, sizeof(model.nameday));
    ++model.revision;
  }
  if (namedayLabel == nullptr) return;
  if (strcmp(lv_label_get_text(namedayLabel), model.nameday) == 0) return;
  lv_label_set_text(namedayLabel, model.nameday);
  alignCenter(namedayLabel, 0, analogLayoutEnabled() ? -123 : -20);
}

void clockDashboardSetSecond(uint8_t second) {
  if (firmwareUpdateActive) return;
  if (second > SECOND_DOT_COUNT) second = SECOND_DOT_COUNT;
  if (displayedSecond == second) return;
  const bool minuteRolledOver = displayedSecond >= 59 && second <= 1;
  if (analogLayoutEnabled()) invalidateAnalogHands();
  displayedSecond = second;
  secondTickStartedAt = millis();
  lastRenderedTimeColonColor = UINT32_MAX;
  if (minuteRolledOver) {
    secondFadeActive = true;
    secondFadeStartedAt = millis();
    lastSecondFadeFrameAt = 0;
  }
  if (analogLayoutEnabled()) {
    secondFadeActive = false;
    invalidateAnalogHands();
  } else {
    renderSecondRing(millis());
  }
  if (timeColonEffect != CLOCK_TIME_COLON_STEADY)
    renderTimeColon(millis(), true);
}

void clockDashboardSetTime(const char *timeText) {
  if (firmwareUpdateActive) return;
  if (valuesTimeLabel != nullptr) lv_label_set_text(valuesTimeLabel, timeText);
  if (valuesLayoutEnabled()) {
    strlcpy(displayedTimeText, timeText, sizeof(displayedTimeText));
    updateOverlayStatusLabels();
    return;
  }
  if (analogLayoutEnabled() && strcmp(displayedTimeText, timeText) == 0) {
    lv_obj_add_flag(timeLabel, LV_OBJ_FLAG_HIDDEN);
    updateOverlayStatusLabels();
    return;
  }
  lv_obj_set_style_text_font(timeLabel, configuredTimeFont(), 0);
  if (analogLayoutEnabled()) invalidateAnalogHands(true, false);
  strlcpy(displayedTimeText, timeText, sizeof(displayedTimeText));
  updateOverlayStatusLabels();
  if (analogLayoutEnabled()) {
    lv_obj_add_flag(timeLabel, LV_OBJ_FLAG_HIDDEN);
    invalidateAnalogHands(true, false);
    return;
  }
  renderTimeColon(millis(), true);
}

// --- Doprava ------------------------------------------------------------------
// Mapa přijde hotová z TrafficService jako buffer RGB565 a podloží se pod
// canvas; nadpis s časem dat, stavový řádek a dvě textové stránky (cesty a D1,
// výstrahy a odjezdy) jsou popisky LVGL v českém písmu. Text drží uvnitř kruhu:
// řádky jsou vystředěné, mají pevnou šířku i výšku a co se nevejde, skončí
// třemi tečkami.
namespace {

// Řádky textových stránek. Šířka podle toho, kolik kruhu je v dané výšce.
constexpr int TRAFFIC_TEXT_TOP_Y = -126;
constexpr int TRAFFIC_TEXT_WIDTH = 340;
constexpr int TRAFFIC_TEXT_NARROW_WIDTH = 310;
constexpr int TRAFFIC_TEXT_GAP = 8;

lv_color_t trafficRgb(uint32_t rgb) {
  return lv_color_make((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF);
}

lv_color_t trafficTone(lv_color_t color) {
  return redNightVisualEnabled() ? COLOR_ERROR : color;
}

lv_color_t trafficMutedTone() {
  return redNightVisualEnabled() ? lv_color_make(150, 0, 0) : COLOR_MUTED;
}

// Barva cesty podle zdržení proti obvyklé době: od pěti minut oranžová, od
// deseti červená.
lv_color_t trafficDriveColor(const TrafficDrive &drive) {
  if (drive.minutes >= 0 && drive.usualMinutes >= 0) {
    const int extra = drive.minutes - drive.usualMinutes;
    if (extra >= 10) return trafficRgb(trafficLevelRgb(TRAFFIC_LEVEL_STANDING));
    if (extra >= 5) return trafficRgb(trafficLevelRgb(TRAFFIC_LEVEL_JAM));
  }
  return COLOR_TEXT;
}

// Barva textu o D1 podle toho, co v něm server píše.
lv_color_t trafficSentenceColor(const char *text) {
  if (strstr(text, "stojí") != nullptr || strstr(text, "uzav") != nullptr ||
      strstr(text, "stopped") != nullptr || strstr(text, "closed") != nullptr)
    return trafficRgb(trafficLevelRgb(TRAFFIC_LEVEL_STANDING));
  if (strstr(text, "kolon") != nullptr || strstr(text, "pomal") != nullptr ||
      strstr(text, "jam") != nullptr || strstr(text, "slow") != nullptr)
    return trafficRgb(trafficLevelRgb(TRAFFIC_LEVEL_JAM));
  return COLOR_TEXT;
}

class TrafficPsramAllocations {
 public:
  TrafficPsramAllocations() { clockLvglPreferPsram(true); }
  ~TrafficPsramAllocations() { clockLvglPreferPsram(false); }
  TrafficPsramAllocations(const TrafficPsramAllocations &) = delete;
  TrafficPsramAllocations &operator=(const TrafficPsramAllocations &) = delete;
};

void createTrafficPage(lv_obj_t *screen) {
  TrafficPsramAllocations psramAllocations;
  trafficPage = lv_obj_create(screen);
  lv_obj_set_size(trafficPage, 480, 480);
  lv_obj_center(trafficPage);
  lv_obj_set_style_bg_color(trafficPage, COLOR_BACKGROUND, 0);
  lv_obj_set_style_bg_opa(trafficPage, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(trafficPage, 0, 0);
  lv_obj_set_style_pad_all(trafficPage, 0, 0);
  lv_obj_set_style_radius(trafficPage, 0, 0);
  lv_obj_clear_flag(trafficPage, LV_OBJ_FLAG_SCROLLABLE);

  trafficCanvas = lv_canvas_create(trafficPage);
  lv_obj_center(trafficCanvas);
  lv_obj_add_flag(trafficCanvas, LV_OBJ_FLAG_HIDDEN);
  lv_obj_clear_flag(trafficCanvas, LV_OBJ_FLAG_CLICKABLE);

  trafficTextPanel = lv_obj_create(trafficPage);
  lv_obj_set_size(trafficTextPanel, 480, 480);
  lv_obj_center(trafficTextPanel);
  lv_obj_set_style_bg_opa(trafficTextPanel, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(trafficTextPanel, 0, 0);
  lv_obj_set_style_pad_all(trafficTextPanel, 0, 0);
  lv_obj_clear_flag(trafficTextPanel, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(trafficTextPanel, LV_OBJ_FLAG_HIDDEN);
  for (uint8_t index = 0; index < TRAFFIC_TEXT_ROW_COUNT; ++index) {
    lv_obj_t *row = makeLabel(trafficTextPanel, &clock_czech_16, COLOR_TEXT);
    lv_label_set_text(row, "");
    lv_obj_set_style_text_align(row, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(row, LV_LABEL_LONG_DOT);
    lv_obj_add_flag(row, LV_OBJ_FLAG_HIDDEN);
    trafficTextRows[index] = row;
  }

  trafficClockLabel = makePlanesOverlayLabel(trafficPage, &clock_czech_20,
                                             COLOR_TEXT, STATUS_LINE_Y);
  lv_obj_add_flag(trafficClockLabel, LV_OBJ_FLAG_HIDDEN);
  trafficTitleLabel = makePlanesOverlayLabel(
      trafficPage, &clock_czech_14, COLOR_OUTSIDE, TRAFFIC_TITLE_OFFSET_Y);
  lv_label_set_recolor(trafficTitleLabel, true);
  trafficStatusLabel = makePlanesOverlayLabel(
      trafficPage, &clock_czech_14, COLOR_ROOM, TRAFFIC_STATUS_OFFSET_Y);
  lv_obj_add_flag(trafficStatusLabel, LV_OBJ_FLAG_HIDDEN);

  makeChildrenTapThrough(trafficPage);
  lv_obj_add_flag(trafficPage, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_flag(trafficPage, LV_OBJ_FLAG_HIDDEN);
}

void updateTrafficClockLabel() {
  if (trafficClockLabel == nullptr) return;
  char text[48];
  // Stejný přepínač stavového řádku jako na mapových obrazovkách.
  if (!radarStatusLineEnabled ||
      !composeStatusLineText(text, sizeof(text))) {
    lv_obj_add_flag(trafficClockLabel, LV_OBJ_FLAG_HIDDEN);
    return;
  }
  setTextColor(trafficClockLabel, statusLineColor());
  lv_label_set_text(trafficClockLabel, text);
  alignCenter(trafficClockLabel, 0, STATUS_LINE_Y);
  lv_obj_clear_flag(trafficClockLabel, LV_OBJ_FLAG_HIDDEN);
}

// Řádek textové stránky: vystředěný, pevná šířka a nejvýš `lines` řádků písma.
// Vrací y pod ním.
int placeTrafficRow(uint8_t &used, int top, const char *text,
                    const lv_font_t *font, lv_color_t color, int width,
                    uint8_t lines) {
  if (used >= TRAFFIC_TEXT_ROW_COUNT || text == nullptr || text[0] == '\0')
    return top;
  lv_obj_t *row = trafficTextRows[used++];
  const int lineHeight = lv_font_get_line_height(font);
  const int height = lineHeight * lines;
  lv_obj_set_style_text_font(row, font, 0);
  setTextColor(row, color);
  lv_obj_set_size(row, width, height);
  lv_label_set_text(row, text);
  // Jednořádkový text se nesmí zalomit, víceřádkový končí třemi tečkami.
  lv_label_set_long_mode(row, LV_LABEL_LONG_DOT);
  lv_obj_align(row, LV_ALIGN_TOP_MID, 0, 240 + top);
  lv_obj_clear_flag(row, LV_OBJ_FLAG_HIDDEN);
  return top + height;
}

// Kolik řádků zabere text daným písmem v dané šířce (nejvýš `limit`).
uint8_t trafficLineCount(const char *text, const lv_font_t *font, int width,
                         uint8_t limit) {
  lv_point_t size;
  lv_txt_get_size(&size, text, font, 0, 0, width, LV_TEXT_FLAG_NONE);
  const int lineHeight = lv_font_get_line_height(font);
  int lines = lineHeight > 0 ? (size.y + lineHeight - 1) / lineHeight : 1;
  if (lines < 1) lines = 1;
  return static_cast<uint8_t>(lines > limit ? limit : lines);
}

void layoutTrafficDrives(const TrafficTexts &texts, bool english,
                         uint8_t &used) {
  int y = TRAFFIC_TEXT_TOP_Y;
  char line[96];
  // Čtyři cesty (do Prahy, z Prahy, do Benešova, z Benešova), každá se svým
  // řádkem, kudy jet; se starším serverem dvě s obvyklou dobou a zpáteční.
  const uint8_t gap = texts.driveCount > 2 ? TRAFFIC_TEXT_GAP / 2 : TRAFFIC_TEXT_GAP;
  for (uint8_t index = 0; index < texts.driveCount && index < 4; ++index) {
    const TrafficDrive &drive = texts.drives[index];
    if (drive.minutes >= 0)
      snprintf(line, sizeof(line), "%s %d min", drive.to, drive.minutes);
    else
      snprintf(line, sizeof(line), "%s ?", drive.to);
    y = placeTrafficRow(used, y, line, &clock_czech_20,
                        trafficTone(trafficDriveColor(drive)),
                        TRAFFIC_TEXT_WIDTH, 1);
    if (texts.driveCount > 2) {
      // Řádek kudy jet: modře, když se jedna cesta vyplatí, barvou kolony,
      // když v něm kolona je, jinak tlumeně.
      if (drive.detail[0] != '\0') {
        const lv_color_t sentence = trafficSentenceColor(drive.detail);
        const lv_color_t color =
            drive.better ? trafficTone(COLOR_OUTSIDE)
            : lv_color_to32(sentence) == lv_color_to32(COLOR_TEXT)
                ? trafficMutedTone()
                : trafficTone(sentence);
        y = placeTrafficRow(used, y, drive.detail, &clock_czech_14, color,
                            TRAFFIC_TEXT_WIDTH, 1);
      }
      y += gap;
      continue;
    }
    line[0] = '\0';
    if (drive.usualMinutes >= 0 && drive.backMinutes >= 0)
      snprintf(line, sizeof(line), english ? "usually %d, back %d"
                                           : "obvykle %d, zpět %d",
               drive.usualMinutes, drive.backMinutes);
    else if (drive.usualMinutes >= 0)
      snprintf(line, sizeof(line), english ? "usually %d" : "obvykle %d",
               drive.usualMinutes);
    else if (drive.backMinutes >= 0)
      snprintf(line, sizeof(line), english ? "back %d" : "zpět %d",
               drive.backMinutes);
    y = placeTrafficRow(used, y, line, &clock_czech_14, trafficMutedTone(),
                        TRAFFIC_TEXT_WIDTH, 1);
    if (drive.detail[0] != '\0') {
      const uint8_t lines = trafficLineCount(drive.detail, &clock_czech_14,
                                             TRAFFIC_TEXT_WIDTH, 2);
      y = placeTrafficRow(used, y, drive.detail, &clock_czech_14,
                          trafficTone(trafficSentenceColor(drive.detail)),
                          TRAFFIC_TEXT_WIDTH, lines);
    }
    y += gap;
  }
  y += TRAFFIC_TEXT_GAP / 2;
  for (uint8_t index = 0; index < texts.textCount && index < 3; ++index) {
    const char *text = texts.texts[index];
    const uint8_t lines =
        trafficLineCount(text, &clock_czech_16, TRAFFIC_TEXT_NARROW_WIDTH, 2);
    // Pod dolní okraj kruhu se nekreslí.
    if (y + lines * lv_font_get_line_height(&clock_czech_16) > 172) break;
    y = placeTrafficRow(used, y, text, &clock_czech_16,
                        trafficTone(trafficSentenceColor(text)),
                        TRAFFIC_TEXT_NARROW_WIDTH, lines);
    y += TRAFFIC_TEXT_GAP / 2;
  }
  if (used == 0)
    placeTrafficRow(used, -12, english ? "No drives yet" : "Cesty zatím nejsou",
                    &clock_czech_16, trafficMutedTone(), TRAFFIC_TEXT_WIDTH, 1);
}

void layoutTrafficNotices(const TrafficTexts &texts, bool english,
                          uint8_t &used) {
  int y = TRAFFIC_TEXT_TOP_Y;
  for (uint8_t index = 0; index < texts.warningCount && index < 3; ++index) {
    const char *text = texts.warnings[index];
    const uint8_t lines =
        trafficLineCount(text, &clock_czech_16, TRAFFIC_TEXT_WIDTH, 2);
    y = placeTrafficRow(used, y, text, &clock_czech_16, trafficTone(COLOR_ROOM),
                        TRAFFIC_TEXT_WIDTH, lines);
    y += TRAFFIC_TEXT_GAP / 2;
  }
  if (texts.departureCount > 0) {
    if (texts.warningCount > 0) y += TRAFFIC_TEXT_GAP;
    y = placeTrafficRow(used, y, english ? "Departures" : "Odjezdy",
                        &clock_czech_16, trafficTone(COLOR_OUTSIDE),
                        TRAFFIC_TEXT_WIDTH, 1);
    for (uint8_t index = 0; index < texts.departureCount && index < 4; ++index) {
      if (y + lv_font_get_line_height(&clock_czech_16) > 172) break;
      y = placeTrafficRow(used, y, texts.departures[index], &clock_czech_16,
                          trafficTone(COLOR_TEXT), TRAFFIC_TEXT_NARROW_WIDTH, 1);
    }
  }
}

// Třetí stránka má smysl jen s výstrahou nebo odjezdem.
bool trafficNoticesAvailable(const TrafficSnapshot &snapshot) {
  return snapshot.haveData && (snapshot.texts.warningCount > 0 ||
                               snapshot.texts.departureCount > 0);
}

void applyTrafficSnapshot(const TrafficSnapshot &snapshot) {
  if (trafficPage == nullptr) return;
  const bool english = englishLanguage();
  const bool redNight = redNightVisualEnabled();
  if (trafficPageShown == TRAFFIC_PAGE_NOTICES &&
      !trafficNoticesAvailable(snapshot))
    trafficPageShown = TRAFFIC_PAGE_DRIVES;

  // Mapa jen na první stránce.
  if (trafficPageShown == TRAFFIC_PAGE_MAP && snapshot.pixels != nullptr) {
    lv_canvas_set_buffer(trafficCanvas, const_cast<uint16_t *>(snapshot.pixels),
                         TRAFFIC_FRAME_WIDTH, TRAFFIC_FRAME_HEIGHT,
                         LV_IMG_CF_TRUE_COLOR);
    lv_obj_clear_flag(trafficCanvas, LV_OBJ_FLAG_HIDDEN);
    lv_obj_invalidate(trafficCanvas);
  } else {
    lv_obj_add_flag(trafficCanvas, LV_OBJ_FLAG_HIDDEN);
  }

  // Nadpis: čas vzorku provozu, u starých dat s upozorněním.
  char title[96];
  const char *name = english ? "Traffic" : "Doprava";
  char clock[8] = "";
  const int64_t sampleTime =
      snapshot.texts.sampleTime > 0 ? snapshot.texts.sampleTime : snapshot.texts.now;
  if (snapshot.haveData && sampleTime > 0) {
    const time_t when = static_cast<time_t>(sampleTime);
    struct tm local;
    if (localtime_r(&when, &local) != nullptr)
      strftime(clock, sizeof(clock), "%H:%M", &local);
  }
  const char *muted = redNight ? "960000" : "B5B5B5";
  if (clock[0] != '\0' && snapshot.texts.stale)
    snprintf(title, sizeof(title), "%s  #%s %s#  #%s %s#", name, muted, clock,
             redNight ? "FF4848" : "FFB843",
             english ? "old data" : "stará data");
  else if (clock[0] != '\0')
    snprintf(title, sizeof(title), "%s  #%s %s#", name, muted, clock);
  else
    snprintf(title, sizeof(title), "%s", name);
  setTextColor(trafficTitleLabel, redNight ? COLOR_ERROR : COLOR_OUTSIDE);
  lv_label_set_text(trafficTitleLabel, title);
  alignCenter(trafficTitleLabel, 0, TRAFFIC_TITLE_OFFSET_Y);

  // Stavový řádek dole: chyba, načítání nebo nic.
  const char *status = nullptr;
  char statusText[96];
  if (snapshot.message[0] != '\0') {
    if (snapshot.haveData) {
      status = snapshot.message;
    } else {
      snprintf(statusText, sizeof(statusText), "%s",
               english ? "Traffic is not available right now"
                       : "Doprava teď není k dispozici");
      status = statusText;
    }
  } else if (!snapshot.haveData) {
    status = snapshot.loading
                 ? (english ? "Loading traffic..." : "Načítám dopravu...")
                 : (english ? "Waiting for data" : "Čekám na data");
  }
  if (status != nullptr) {
    setTextColor(trafficStatusLabel, redNight ? COLOR_ERROR : COLOR_ROOM);
    lv_label_set_text(trafficStatusLabel, status);
    alignCenter(trafficStatusLabel, 0, TRAFFIC_STATUS_OFFSET_Y);
    lv_obj_clear_flag(trafficStatusLabel, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_add_flag(trafficStatusLabel, LV_OBJ_FLAG_HIDDEN);
  }

  // Textové stránky.
  uint8_t used = 0;
  if (trafficPageShown != TRAFFIC_PAGE_MAP && snapshot.haveData) {
    if (trafficPageShown == TRAFFIC_PAGE_DRIVES)
      layoutTrafficDrives(snapshot.texts, english, used);
    else
      layoutTrafficNotices(snapshot.texts, english, used);
  }
  for (uint8_t index = used; index < TRAFFIC_TEXT_ROW_COUNT; ++index)
    lv_obj_add_flag(trafficTextRows[index], LV_OBJ_FLAG_HIDDEN);
  if (trafficPageShown == TRAFFIC_PAGE_MAP)
    lv_obj_add_flag(trafficTextPanel, LV_OBJ_FLAG_HIDDEN);
  else
    lv_obj_clear_flag(trafficTextPanel, LV_OBJ_FLAG_HIDDEN);

  updateTrafficClockLabel();
}

}  // namespace

bool clockDashboardTrafficVisible() {
  return activeScreen == DASHBOARD_SCREEN_TRAFFIC;
}

void clockDashboardSetTrafficVisible(bool visible) {
  setActiveScreen(visible ? DASHBOARD_SCREEN_TRAFFIC : DASHBOARD_SCREEN_CLOCK);
}

void clockDashboardSetTrafficVisibilityCallback(
    RssVisibilityCallback visibility) {
  trafficVisibilityCallback = visibility;
}

void clockDashboardSetTrafficAvailable(bool available) {
  // Stránka se zakládá až s prvním zapnutím obrazovky.
  if (available && trafficPage == nullptr && dashboardScreen != nullptr)
    createTrafficPage(dashboardScreen);
  if (trafficFeatureAvailable == available) return;
  trafficFeatureAvailable = available;
  if (!available && activeScreen == DASHBOARD_SCREEN_TRAFFIC) {
    activeScreen = DASHBOARD_SCREEN_CLOCK;
    if (trafficPage != nullptr) lv_obj_add_flag(trafficPage, LV_OBJ_FLAG_HIDDEN);
    if (!settingsVisible && !firmwareUpdateActive) {
      lv_obj_clear_flag(primaryClockPage(), LV_OBJ_FLAG_HIDDEN);
      lv_obj_move_foreground(primaryClockPage());
    }
    if (trafficVisibilityCallback != nullptr) trafficVisibilityCallback(false);
  }
  updateScreenDots();
}

void clockDashboardSetTrafficSnapshot(const TrafficSnapshot &snapshot) {
  if (trafficPage == nullptr) return;
  if (trafficLastSnapshot == nullptr) {
    void *memory = heap_caps_calloc(1, sizeof(TrafficSnapshot),
                                    MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (memory != nullptr) trafficLastSnapshot = new (memory) TrafficSnapshot();
  }
  if (trafficLastSnapshot != nullptr && trafficLastSnapshot != &snapshot)
    *trafficLastSnapshot = snapshot;
  applyTrafficSnapshot(snapshot);
#if HODINY_BOARD_LCD7
  ++trafficRevision;
  lcd7::trafficFrameChanged(snapshot.pixels);
#endif
}

bool clockDashboardSwipeTraffic(int8_t direction) {
#if HODINY_BOARD_LCD7
  // 7" má mapu i cesty na jedné stránce; tažení vede na další obrazovku.
  (void)direction;
  return false;
#endif
  if (activeScreen != DASHBOARD_SCREEN_TRAFFIC || trafficPage == nullptr ||
      settingsVisible || firmwareUpdateActive)
    return false;
  const bool notices =
      trafficLastSnapshot != nullptr && trafficNoticesAvailable(*trafficLastSnapshot);
  const uint8_t count = notices ? TRAFFIC_PAGE_COUNT : TRAFFIC_PAGE_COUNT - 1;
  // Tažení doleva (+1) jde dál, doprava zpět; za poslední stránkou je mapa.
  const int step = direction < 0 ? -1 : 1;
  trafficPageShown =
      static_cast<uint8_t>((trafficPageShown + count + step) % count);
  if (trafficLastSnapshot != nullptr) applyTrafficSnapshot(*trafficLastSnapshot);
  return true;
}

bool clockDashboardTrafficMapPage() {
  return trafficPageShown == TRAFFIC_PAGE_MAP;
}

// --- Ovládání ----------------------------------------------------------------

// Text stavu dlaždice: "ZAP · 70 %", "ZAP · 23 W", "VYP", "nedostupné"...
// Společný pro kulatou stránku i 7". Kulaté písmo tečku "·" nemá, proto
// oddělovač volí volající.
void controlsStateText(const HomeControlTile &tile, bool english,
                       const char *separator, char *out, size_t capacity) {
  const HomeControlItem &item = tile.item;
  switch (item.state) {
    case HomeControlState::Unavailable:
      strlcpy(out, english ? "unavailable" : "nedostupné", capacity);
      return;
    case HomeControlState::Stateless:
      strlcpy(out, english ? "run" : "spustit", capacity);
      return;
    case HomeControlState::Off:
      strlcpy(out, english ? "OFF" : "VYP", capacity);
      return;
    case HomeControlState::On:
      break;
  }
  const char *on = english ? "ON" : "ZAP";
  // Čekající přepnutí ještě nemá jas ani příkon nového stavu.
  if (!tile.pending && item.brightnessPercent >= 0) {
    snprintf(out, capacity, "%s%s%d %%", on, separator, item.brightnessPercent);
  } else if (!tile.pending && item.powerWatts >= 1000.0f) {
    snprintf(out, capacity, "%s%s%.1f kW", on, separator,
             item.powerWatts / 1000.0f);
    if (!english) {
      char *dot = strrchr(out, '.');
      if (dot != nullptr) *dot = ',';
    }
  } else if (!tile.pending && item.powerWatts >= 0.5f) {
    snprintf(out, capacity, "%s%s%d W", on, separator,
             static_cast<int>(item.powerWatts + 0.5f));
  } else {
    strlcpy(out, on, capacity);
  }
}

// Řádek pod dlaždicemi: načítání, chyba, prázdný štítek, nebo nic.
void controlsStatusText(const HomeControlSnapshot &snapshot, uint8_t shown,
                        bool english, char *out, size_t capacity) {
  out[0] = '\0';
  if (snapshot.message[0] != '\0') {
    strlcpy(out, snapshot.message, capacity);
  } else if (!snapshot.haveData) {
    strlcpy(out, english ? "Loading..." : "Načítám...", capacity);
  } else if (snapshot.count == 0) {
    strlcpy(out,
            english ? "No entities with the label in Home Assistant"
                    : "V Home Assistantu nic nemá štítek",
            capacity);
  } else if (snapshot.count > shown) {
    snprintf(out, capacity, english ? "+%u more" : "a %u další",
             static_cast<unsigned>(snapshot.count - shown));
  }
}

lv_color_t controlsTileColor(const HomeControlTile &tile) {
  const bool night = redNightVisualEnabled();
  if (tile.item.state == HomeControlState::On)
    return night ? lv_color_make(72, 0, 0) : lv_color_make(196, 140, 40);
  return night ? lv_color_make(20, 0, 0) : lv_color_make(34, 34, 34);
}

lv_color_t controlsTextColor(const HomeControlTile &tile) {
  if (redNightVisualEnabled()) return COLOR_ERROR;
  if (tile.item.state == HomeControlState::Unavailable) return COLOR_MUTED;
  return tile.item.state == HomeControlState::On ? COLOR_BACKGROUND : COLOR_TEXT;
}

// Kulatá stránka: 2×2 dlaždice uprostřed kruhu (rohy bloku 350×260 leží
// 218 px od středu, kruh má poloměr 240).
constexpr int ROUND_CONTROLS_TILE_W = 165;
constexpr int ROUND_CONTROLS_TILE_H = 120;
constexpr int ROUND_CONTROLS_GAP = 20;
constexpr int ROUND_CONTROLS_TOP = 240 - ROUND_CONTROLS_TILE_H - ROUND_CONTROLS_GAP / 2 + 10;

int roundControlsTileX(uint8_t index) {
  return 240 - ROUND_CONTROLS_TILE_W - ROUND_CONTROLS_GAP / 2 +
         (index % 2) * (ROUND_CONTROLS_TILE_W + ROUND_CONTROLS_GAP);
}

int roundControlsTileY(uint8_t index) {
  return ROUND_CONTROLS_TOP + (index / 2) * (ROUND_CONTROLS_TILE_H + ROUND_CONTROLS_GAP);
}

int controlsTileAt(int16_t x, int16_t y) {
  if (controlsSnapshot == nullptr) return -1;
  const uint8_t shown = controlsSnapshot->count < ROUND_CONTROLS_TILES
                            ? controlsSnapshot->count
                            : ROUND_CONTROLS_TILES;
  for (uint8_t index = 0; index < shown; ++index) {
    const int left = roundControlsTileX(index);
    const int top = roundControlsTileY(index);
    if (x >= left && x < left + ROUND_CONTROLS_TILE_W && y >= top &&
        y < top + ROUND_CONTROLS_TILE_H)
      return index;
  }
  return -1;
}

void applyControlsRound() {
  if (controlsPage == nullptr || controlsSnapshot == nullptr) return;
  const bool english = englishLanguage();
  const bool night = redNightVisualEnabled();
  lv_label_set_text(controlsTitleLabel, english ? "CONTROLS" : "OVLÁDÁNÍ");
  setTextColor(controlsTitleLabel, night ? COLOR_ERROR : COLOR_MUTED);
  const HomeControlSnapshot &snapshot = *controlsSnapshot;
  const uint8_t shown =
      snapshot.count < ROUND_CONTROLS_TILES ? snapshot.count : ROUND_CONTROLS_TILES;
  char text[64];
  for (uint8_t index = 0; index < ROUND_CONTROLS_TILES; ++index) {
    lv_obj_t *tile = controlsTiles[index];
    if (index >= shown) {
      lv_obj_add_flag(tile, LV_OBJ_FLAG_HIDDEN);
      continue;
    }
    const HomeControlTile &data = snapshot.tiles[index];
    lv_obj_clear_flag(tile, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_bg_color(tile, controlsTileColor(data), 0);
    // Čekající přepnutí: obrys, dokud ho HA nepotvrdí.
    lv_obj_set_style_border_width(tile, data.pending ? 3 : 0, 0);
    lv_obj_set_style_border_color(tile, night ? COLOR_ERROR : COLOR_TEXT, 0);
    lv_label_set_text(controlsTileNames[index], data.item.name);
    controlsStateText(data, english, "  ", text, sizeof(text));
    lv_label_set_text(controlsTileStates[index], text);
    setTextColor(controlsTileNames[index], controlsTextColor(data));
    setTextColor(controlsTileStates[index], controlsTextColor(data));
  }
  controlsStatusText(snapshot, shown, english, text, sizeof(text));
  lv_label_set_text(controlsStatusLabel, text);
  setTextColor(controlsStatusLabel,
               night ? COLOR_ERROR
                     : (snapshot.message[0] != '\0' ? COLOR_ERROR : COLOR_MUTED));
}

void createControlsPage(lv_obj_t *screen) {
  controlsPage = lv_obj_create(screen);
  lv_obj_set_size(controlsPage, 480, 480);
  lv_obj_center(controlsPage);
  lv_obj_set_style_bg_color(controlsPage, COLOR_BACKGROUND, 0);
  lv_obj_set_style_bg_opa(controlsPage, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(controlsPage, 0, 0);
  lv_obj_set_style_pad_all(controlsPage, 0, 0);
  lv_obj_set_style_radius(controlsPage, 0, 0);
  lv_obj_clear_flag(controlsPage, LV_OBJ_FLAG_SCROLLABLE);

  controlsTitleLabel = makeLabel(controlsPage, &clock_czech_20, COLOR_MUTED);
  lv_obj_set_width(controlsTitleLabel, 300);
  lv_obj_set_style_text_align(controlsTitleLabel, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_pos(controlsTitleLabel, 90, 62);
  for (uint8_t index = 0; index < ROUND_CONTROLS_TILES; ++index) {
    lv_obj_t *tile = lv_obj_create(controlsPage);
    lv_obj_set_size(tile, ROUND_CONTROLS_TILE_W, ROUND_CONTROLS_TILE_H);
    lv_obj_set_pos(tile, roundControlsTileX(index), roundControlsTileY(index));
    lv_obj_set_style_radius(tile, 18, 0);
    lv_obj_set_style_border_width(tile, 0, 0);
    lv_obj_set_style_pad_all(tile, 10, 0);
    lv_obj_set_style_bg_opa(tile, LV_OPA_COVER, 0);
    lv_obj_clear_flag(tile, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *name = makeLabel(tile, &clock_czech_18, COLOR_TEXT);
    lv_obj_set_width(name, ROUND_CONTROLS_TILE_W - 20);
    lv_label_set_long_mode(name, LV_LABEL_LONG_DOT);
    lv_obj_set_height(name, 44);
    lv_obj_set_pos(name, 0, 0);
    lv_obj_t *state = makeLabel(tile, &clock_czech_20, COLOR_TEXT);
    lv_obj_set_width(state, ROUND_CONTROLS_TILE_W - 20);
    lv_label_set_long_mode(state, LV_LABEL_LONG_DOT);
    lv_obj_align(state, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    lv_obj_add_flag(tile, LV_OBJ_FLAG_HIDDEN);
    controlsTiles[index] = tile;
    controlsTileNames[index] = name;
    controlsTileStates[index] = state;
  }
  controlsStatusLabel = makeLabel(controlsPage, &clock_czech_16, COLOR_MUTED);
  lv_obj_set_width(controlsStatusLabel, 320);
  lv_obj_set_style_text_align(controlsStatusLabel, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_long_mode(controlsStatusLabel, LV_LABEL_LONG_DOT);
  lv_obj_set_pos(controlsStatusLabel, 80,
                 roundControlsTileY(2) + ROUND_CONTROLS_TILE_H + 14);

  makeChildrenTapThrough(controlsPage);
  lv_obj_add_flag(controlsPage, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_flag(controlsPage, LV_OBJ_FLAG_HIDDEN);
}

bool clockDashboardControlsVisible() {
  return activeScreen == DASHBOARD_SCREEN_CONTROLS;
}

void clockDashboardSetControlsVisible(bool visible) {
  setActiveScreen(visible ? DASHBOARD_SCREEN_CONTROLS : DASHBOARD_SCREEN_CLOCK);
}

void clockDashboardSetControlsVisibilityCallback(
    RssVisibilityCallback visibility) {
  controlsVisibilityCallback = visibility;
}

void clockDashboardSetControlsAvailable(bool available) {
  // Stránka i snímek vznikají až s prvním zapnutím obrazovky.
  if (available && controlsSnapshot == nullptr) {
    void *memory = heap_caps_calloc(1, sizeof(HomeControlSnapshot),
                                    MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (memory != nullptr) {
      controlsSnapshot = new (memory) HomeControlSnapshot();
      controlsSnapshot->generation = UINT32_MAX;
    }
  }
  if (available && controlsPage == nullptr && dashboardScreen != nullptr &&
      controlsSnapshot != nullptr) {
#if HODINY_BOARD_LCD7
    // 7" kreslí vlastní stránku přes celý displej; kulatá by jen zabírala
    // LVGL objekty. Prázdná stránka zůstává kvůli overlayPage().
    controlsPage = lv_obj_create(dashboardScreen);
    lv_obj_set_size(controlsPage, 1, 1);
    lv_obj_set_style_bg_opa(controlsPage, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(controlsPage, 0, 0);
    lv_obj_add_flag(controlsPage, LV_OBJ_FLAG_HIDDEN);
#else
    createControlsPage(dashboardScreen);
#endif
  }
  if (controlsFeatureAvailable == available) return;
  controlsFeatureAvailable = available;
  if (!available && activeScreen == DASHBOARD_SCREEN_CONTROLS) {
    activeScreen = DASHBOARD_SCREEN_CLOCK;
    if (controlsPage != nullptr) lv_obj_add_flag(controlsPage, LV_OBJ_FLAG_HIDDEN);
    if (!settingsVisible && !firmwareUpdateActive) {
      lv_obj_clear_flag(primaryClockPage(), LV_OBJ_FLAG_HIDDEN);
      lv_obj_move_foreground(primaryClockPage());
    }
    if (controlsVisibilityCallback != nullptr) controlsVisibilityCallback(false);
  }
  updateScreenDots();
}

void clockDashboardMaintainControls() {
  if (controlsSnapshot == nullptr || activeScreen != DASHBOARD_SCREEN_CONTROLS)
    return;
  // Noční režim a jazyk mění barvy a texty i bez nových dat.
  static bool drawnNight = false;
  static bool drawnEnglish = false;
  const bool night = redNightVisualEnabled();
  const bool english = englishLanguage();
  const bool fresh =
      homeControlServiceSnapshot(*controlsSnapshot, controlsSnapshot->generation);
  if (!fresh && night == drawnNight && english == drawnEnglish) return;
  drawnNight = night;
  drawnEnglish = english;
  ++controlsRevision;
#if !HODINY_BOARD_LCD7
  applyControlsRound();
#endif
}

// --- Rodokmen ----------------------------------------------------------------
// Novinky z rodokmenu: vlastní řádky v PSRAM, společné pro kulatý displej
// (seznam po čtyřech a detail po klepnutí) i 7" (seznam vlevo, text vpravo
// jako u zpráv). Dnešní výročí jsou jeden řádek na začátku seznamu, jejich
// výčet je v textu. Tlačítko OK se ukazuje, jen když se obrazovka otevřela
// sama (clockDashboardSetFamilyNewsHeld).
constexpr uint8_t FAMILY_MAX_ROWS = 18;

struct FamilyRow {
  int64_t at = 0;
  bool fresh = false;
  bool events = false;
  char tree[FAMILY_NEWS_TREE_LENGTH] = "";
  char title[FAMILY_NEWS_TITLE_LENGTH] = "";
  char text[FAMILY_NEWS_TEXT_LENGTH] = "";
};

struct FamilyModel {
  bool haveData = false;
  uint8_t count = 0;
  char message[64] = "";
  FamilyRow rows[FAMILY_MAX_ROWS];
};

FamilyModel *familyModel = nullptr;
uint32_t familyRevision = 0;
bool familyHeld = false;
bool familyDetailOpen = false;

const char *familyStatusText() {
  if (familyModel != nullptr && familyModel->message[0] != '\0')
    return familyModel->message;
  if (familyModel != nullptr && familyModel->haveData)
    return englishLanguage() ? "No news from the family tree"
                             : "Z rodokmenu nejsou žádné novinky";
  return englishLanguage() ? "Loading family news..." : "Načítám novinky z rodokmenu...";
}

// "DNES 10:20", "VČERA 19:04", "PO 21.12." a za ním strom, když se ukazují oba.
void familyMomentText(const FamilyRow &row, const char *separator, char *text,
                      size_t capacity) {
  const bool english = englishLanguage();
  if (row.events) {
    strlcpy(text, english ? "TODAY IN THE FAMILY" : "DNES V RODINĚ", capacity);
    return;
  }
  const time_t value = static_cast<time_t>(row.at);
  const time_t now = time(nullptr);
  const time_t dayBefore = now - 24 * 60 * 60;
  struct tm moment = {};
  struct tm today = {};
  struct tm yesterday = {};
  localtime_r(&value, &moment);
  localtime_r(&now, &today);
  localtime_r(&dayBefore, &yesterday);
  const auto sameDay = [&moment](const struct tm &other) {
    return moment.tm_year == other.tm_year && moment.tm_yday == other.tm_yday;
  };
  char when[24];
  if (sameDay(today) || sameDay(yesterday)) {
    const char *day = sameDay(today) ? (english ? "TODAY" : "DNES")
                                     : (english ? "YESTERDAY" : "VČERA");
    snprintf(when, sizeof(when), "%s %d:%02d", day, moment.tm_hour, moment.tm_min);
  } else if (english) {
    snprintf(when, sizeof(when), "%s %d/%d", forecastWeekdayName(moment.tm_wday),
             moment.tm_mon + 1, moment.tm_mday);
  } else {
    snprintf(when, sizeof(when), "%s %d.%d.", forecastWeekdayName(moment.tm_wday),
             moment.tm_mday, moment.tm_mon + 1);
  }
  snprintf(text, capacity, "%s%s%s", when, row.tree[0] != '\0' ? separator : "",
           row.tree);
}

#if !HODINY_BOARD_LCD7
constexpr uint8_t FAMILY_ROUND_ROWS = 4;
// Společná šířka řádků: rohy bloku 344 x 284 leží 223 px od středu.
constexpr int FAMILY_ROUND_WIDTH = 344;
constexpr int FAMILY_ROUND_TOP = 98;
constexpr int FAMILY_ROUND_PITCH = 74;
constexpr int FAMILY_ROUND_FOOTER_Y = 186;
constexpr int FAMILY_ROUND_OK_W = 130;
constexpr int FAMILY_ROUND_OK_H = 46;
constexpr int FAMILY_ROUND_OK_TOP = 398;
// Text detailu smí dolů jen nad tlačítko OK, nebo nad okraj kruhu.
constexpr int FAMILY_ROUND_TEXT_BOTTOM = 420;
constexpr int FAMILY_ROUND_TEXT_BOTTOM_HELD = FAMILY_ROUND_OK_TOP - 10;
constexpr unsigned long FAMILY_DETAIL_TIMEOUT_MS = 3UL * 60UL * 1000UL;

lv_obj_t *familyClockLabel = nullptr;
lv_obj_t *familyStatusLabel = nullptr;
lv_obj_t *familyFooterLabel = nullptr;
lv_obj_t *familyWhen[FAMILY_ROUND_ROWS] = {};
lv_obj_t *familyTitles[FAMILY_ROUND_ROWS] = {};
lv_obj_t *familyDetailPanel = nullptr;
lv_obj_t *familyDetailWhen = nullptr;
lv_obj_t *familyDetailTitle = nullptr;
lv_obj_t *familyDetailText = nullptr;
lv_obj_t *familyOkButton = nullptr;
lv_obj_t *familyOkLabel = nullptr;
uint8_t familyPageShown = 0;
uint8_t familyDetailIndex = 0;
unsigned long familyDetailOpenedAt = 0;

lv_obj_t *familyFullPanel(lv_obj_t *parent) {
  lv_obj_t *object = lv_obj_create(parent);
  lv_obj_set_size(object, 480, 480);
  lv_obj_center(object);
  lv_obj_set_style_bg_color(object, COLOR_BACKGROUND, 0);
  lv_obj_set_style_bg_opa(object, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(object, 0, 0);
  lv_obj_set_style_pad_all(object, 0, 0);
  lv_obj_set_style_radius(object, 0, 0);
  lv_obj_clear_flag(object, LV_OBJ_FLAG_SCROLLABLE);
  return object;
}

void createFamilyPage(lv_obj_t *screen) {
  TrafficPsramAllocations psramAllocations;
  familyPage = familyFullPanel(screen);
  familyClockLabel = makeLabel(familyPage, &clock_czech_20, COLOR_TEXT);
  lv_label_set_text(familyClockLabel, "");
  alignCenter(familyClockLabel, 0, STATUS_LINE_Y);
  familyStatusLabel = makeLabel(familyPage, &clock_czech_16, COLOR_OUTSIDE);
  lv_label_set_long_mode(familyStatusLabel, LV_LABEL_LONG_WRAP);
  lv_obj_set_width(familyStatusLabel, 340);
  lv_obj_set_style_text_align(familyStatusLabel, LV_TEXT_ALIGN_CENTER, 0);
  alignCenter(familyStatusLabel, 0, 0);
  for (uint8_t slot = 0; slot < FAMILY_ROUND_ROWS; ++slot) {
    const int top = FAMILY_ROUND_TOP + slot * FAMILY_ROUND_PITCH;
    familyWhen[slot] = makeLabel(familyPage, &clock_czech_14, COLOR_OUTSIDE);
    lv_obj_set_pos(familyWhen[slot], 240 - FAMILY_ROUND_WIDTH / 2, top);
    lv_obj_t *title = makeLabel(familyPage, &clock_czech_16, COLOR_TEXT);
    lv_label_set_long_mode(title, LV_LABEL_LONG_DOT);
    lv_obj_set_size(title, FAMILY_ROUND_WIDTH,
                    2 * lv_font_get_line_height(&clock_czech_16));
    lv_obj_set_pos(title, 240 - FAMILY_ROUND_WIDTH / 2, top + 20);
    familyTitles[slot] = title;
  }
  familyFooterLabel = makeLabel(familyPage, &clock_czech_14, COLOR_MUTED);

  familyDetailPanel = familyFullPanel(familyPage);
  familyDetailWhen = makeLabel(familyDetailPanel, &clock_czech_14, COLOR_OUTSIDE);
  familyDetailTitle = makeLabel(familyDetailPanel, &clock_czech_20, COLOR_TEXT);
  lv_label_set_long_mode(familyDetailTitle, LV_LABEL_LONG_WRAP);
  lv_obj_set_width(familyDetailTitle, 300);
  lv_obj_set_style_text_align(familyDetailTitle, LV_TEXT_ALIGN_CENTER, 0);
  familyDetailText = makeLabel(familyDetailPanel, &clock_czech_16, COLOR_TEXT);
  lv_obj_set_width(familyDetailText, FAMILY_ROUND_WIDTH);
  lv_obj_set_style_text_line_space(familyDetailText, 2, 0);
  lv_obj_add_flag(familyDetailPanel, LV_OBJ_FLAG_HIDDEN);

  familyOkButton = lv_obj_create(familyPage);
  lv_obj_set_size(familyOkButton, FAMILY_ROUND_OK_W, FAMILY_ROUND_OK_H);
  lv_obj_set_pos(familyOkButton, 240 - FAMILY_ROUND_OK_W / 2, FAMILY_ROUND_OK_TOP);
  lv_obj_set_style_radius(familyOkButton, FAMILY_ROUND_OK_H / 2, 0);
  lv_obj_set_style_border_width(familyOkButton, 0, 0);
  lv_obj_set_style_pad_all(familyOkButton, 0, 0);
  lv_obj_clear_flag(familyOkButton, LV_OBJ_FLAG_SCROLLABLE);
  familyOkLabel = makeLabel(familyOkButton, &clock_czech_20, COLOR_BACKGROUND);
  lv_label_set_text(familyOkLabel, "OK");
  lv_obj_center(familyOkLabel);
  lv_obj_add_flag(familyOkButton, LV_OBJ_FLAG_HIDDEN);

  makeChildrenTapThrough(familyPage);
  lv_obj_add_flag(familyPage, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_flag(familyPage, LV_OBJ_FLAG_HIDDEN);
}

uint8_t familyPageCount() {
  const uint8_t count = familyModel != nullptr ? familyModel->count : 0;
  return (count + FAMILY_ROUND_ROWS - 1) / FAMILY_ROUND_ROWS;
}

// Kdy, titulek a text pod sebou, svisle na střed místa nad tlačítkem. Text,
// který se nevejde, končí třemi tečkami na posledním celém řádku.
void drawFamilyDetail() {
  const FamilyRow &row = familyModel->rows[familyDetailIndex];
  const bool night = redNightVisualEnabled();
  char when[64];
  familyMomentText(row, "  ", when, sizeof(when));
  lv_label_set_text(familyDetailWhen, when);
  setTextColor(familyDetailWhen, night ? COLOR_ERROR : COLOR_OUTSIDE);
  lv_label_set_text(familyDetailTitle, row.title);
  setTextColor(familyDetailTitle, night ? COLOR_ERROR : COLOR_TEXT);
  setTextColor(familyDetailText, night ? COLOR_ERROR : COLOR_TEXT);
  lv_label_set_long_mode(familyDetailText, LV_LABEL_LONG_WRAP);
  lv_obj_set_height(familyDetailText, LV_SIZE_CONTENT);
  lv_label_set_text(familyDetailText, row.text);
  lv_obj_update_layout(familyDetailPanel);
  constexpr int GAP = 10;
  constexpr int TOP_LIMIT = 42;
  const int bottom = familyHeld ? FAMILY_ROUND_TEXT_BOTTOM_HELD : FAMILY_ROUND_TEXT_BOTTOM;
  const int whenHeight = lv_obj_get_height(familyDetailWhen);
  const int titleHeight = lv_obj_get_height(familyDetailTitle);
  int textHeight = lv_obj_get_height(familyDetailText);
  const int head = whenHeight + GAP + titleHeight + GAP;
  const int room = bottom - TOP_LIMIT - head;
  if (textHeight > room) {
    const int lineHeight = lv_font_get_line_height(&clock_czech_16) + 2;
    textHeight = std::max(1, room / lineHeight) * lineHeight;
    lv_label_set_long_mode(familyDetailText, LV_LABEL_LONG_DOT);
    lv_obj_set_height(familyDetailText, textHeight);
  }
  int top = std::max(TOP_LIMIT, (TOP_LIMIT + bottom - head - textHeight) / 2);
  lv_obj_align(familyDetailWhen, LV_ALIGN_TOP_MID, 0, top);
  top += whenHeight + GAP;
  lv_obj_align(familyDetailTitle, LV_ALIGN_TOP_MID, 0, top);
  top += titleHeight + GAP;
  lv_obj_align(familyDetailText, LV_ALIGN_TOP_MID, 0, top);
}

void drawFamilyPage() {
  if (familyPage == nullptr || familyModel == nullptr) return;
  const bool night = redNightVisualEnabled();
  const uint8_t count = familyModel->count;
  const uint8_t pages = familyPageCount();
  if (familyPageShown >= pages) familyPageShown = 0;
  char text[64];
  const bool haveClock = composeStatusLineText(text, sizeof(text));
  setObjectVisible(familyClockLabel, haveClock);
  if (haveClock) {
    setTextColor(familyClockLabel, statusLineColor());
    lv_label_set_text(familyClockLabel, text);
  }
  setObjectVisible(familyStatusLabel, count == 0);
  lv_label_set_text(familyStatusLabel, familyStatusText());
  setTextColor(familyStatusLabel, night ? COLOR_ERROR : COLOR_OUTSIDE);
  for (uint8_t slot = 0; slot < FAMILY_ROUND_ROWS; ++slot) {
    const uint8_t index = familyPageShown * FAMILY_ROUND_ROWS + slot;
    const bool shown = index < count;
    setObjectVisible(familyWhen[slot], shown);
    setObjectVisible(familyTitles[slot], shown);
    if (!shown) continue;
    const FamilyRow &row = familyModel->rows[index];
    const bool bright = row.fresh || row.events;
    familyMomentText(row, "  ", text, sizeof(text));
    lv_label_set_text(familyWhen[slot], text);
    setTextColor(familyWhen[slot], night ? COLOR_ERROR : bright ? COLOR_OUTSIDE : COLOR_MUTED);
    lv_label_set_text(familyTitles[slot], row.title);
    setTextColor(familyTitles[slot], night ? COLOR_ERROR : COLOR_TEXT);
  }
  const char *name = englishLanguage() ? "FAMILY TREE" : "RODOKMEN";
  if (pages > 1)
    snprintf(text, sizeof(text), "%s  %u/%u", name, familyPageShown + 1U, pages + 0U);
  else
    strlcpy(text, name, sizeof(text));
  lv_label_set_text(familyFooterLabel, text);
  setTextColor(familyFooterLabel, night ? COLOR_ERROR : COLOR_MUTED);
  alignCenter(familyFooterLabel, 0, FAMILY_ROUND_FOOTER_Y);
  setObjectVisible(familyFooterLabel, !familyHeld);
  setObjectVisible(familyOkButton, familyHeld);
  lv_obj_set_style_bg_color(familyOkButton, night ? COLOR_ERROR : COLOR_AIR, 0);
  if (familyDetailOpen) {
    if (familyDetailIndex >= count) {
      familyDetailOpen = false;
    } else {
      drawFamilyDetail();
    }
  }
  setObjectVisible(familyDetailPanel, familyDetailOpen);
  lv_obj_move_foreground(familyOkButton);
}

void familyRoundTap(int16_t x, int16_t y) {
  (void)x;
  if (familyModel == nullptr || familyDetailOpen) return;
  const int slot = (y - FAMILY_ROUND_TOP + 7) / FAMILY_ROUND_PITCH;
  if (y < FAMILY_ROUND_TOP - 7 || slot < 0 || slot >= FAMILY_ROUND_ROWS) return;
  const uint8_t index = familyPageShown * FAMILY_ROUND_ROWS + slot;
  if (index >= familyModel->count) return;
  familyDetailIndex = index;
  familyDetailOpen = true;
  familyDetailOpenedAt = millis();
  drawFamilyPage();
}
#else
// 7" kreslí celou stránku samo (ClockDashboardLcd7.h); překresluje se podle
// familyRevision.
void drawFamilyPage() {}
#endif

bool clockDashboardFamilyNewsVisible() {
  return activeScreen == DASHBOARD_SCREEN_FAMILY_NEWS;
}

void clockDashboardSetFamilyNewsVisible(bool visible) {
  setActiveScreen(visible ? DASHBOARD_SCREEN_FAMILY_NEWS : DASHBOARD_SCREEN_CLOCK);
}

void clockDashboardSetFamilyNewsVisibilityCallback(RssVisibilityCallback visibility) {
  familyVisibilityCallback = visibility;
}

void clockDashboardSetFamilyNewsAvailable(bool available) {
  // Stránka i řádky vznikají až s prvním zapnutím obrazovky.
  if (available && familyModel == nullptr) {
    void *memory = heap_caps_calloc(1, sizeof(FamilyModel),
                                    MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (memory != nullptr) familyModel = new (memory) FamilyModel();
  }
  if (available && familyPage == nullptr && dashboardScreen != nullptr &&
      familyModel != nullptr) {
#if HODINY_BOARD_LCD7
    // Prázdná stránka jen kvůli overlayPage(), stejně jako u Ovládání.
    familyPage = lv_obj_create(dashboardScreen);
    lv_obj_set_size(familyPage, 1, 1);
    lv_obj_set_style_bg_opa(familyPage, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(familyPage, 0, 0);
    lv_obj_add_flag(familyPage, LV_OBJ_FLAG_HIDDEN);
#else
    createFamilyPage(dashboardScreen);
#endif
  }
  if (familyFeatureAvailable == available) return;
  familyFeatureAvailable = available;
  if (!available && activeScreen == DASHBOARD_SCREEN_FAMILY_NEWS) {
    activeScreen = DASHBOARD_SCREEN_CLOCK;
    if (familyPage != nullptr) lv_obj_add_flag(familyPage, LV_OBJ_FLAG_HIDDEN);
    if (!settingsVisible && !firmwareUpdateActive) {
      lv_obj_clear_flag(primaryClockPage(), LV_OBJ_FLAG_HIDDEN);
      lv_obj_move_foreground(primaryClockPage());
    }
    if (familyVisibilityCallback != nullptr) familyVisibilityCallback(false);
  }
  updateScreenDots();
}

void clockDashboardSetFamilyNews(const FamilyNewsData &data, uint8_t treeMask) {
  if (familyModel == nullptr) return;
  FamilyModel &model = *familyModel;
  const time_t now = time(nullptr);
  struct tm local = {};
  localtime_r(&now, &local);
  const int32_t today =
      (local.tm_year + 1900) * 10000 + (local.tm_mon + 1) * 100 + local.tm_mday;
  const bool english = englishLanguage();
  uint8_t treesShown = 0;
  for (uint8_t tree = 1; tree <= data.treeCount; ++tree)
    if (familyNewsTreeWanted(treeMask, tree)) ++treesShown;
  model.count = 0;
  model.haveData = true;
  model.message[0] = '\0';

  const size_t events = familyNewsEventCount(data, treeMask, today);
  if (events > 0 && !familyNewsHasFresh(data, treeMask, now)) {
    FamilyRow &row = model.rows[model.count++];
    row = FamilyRow();
    row.events = true;
    size_t written = 0;
    for (uint8_t index = 0; index < data.eventCount; ++index) {
      const FamilyNewsEvent &event = data.events[index];
      if (!familyNewsTreeWanted(treeMask, event.tree)) continue;
      char line[FAMILY_NEWS_NAME_LENGTH + 48];
      familyNewsEventText(event, english, line, sizeof(line));
      if (row.title[0] == '\0') strlcpy(row.title, line, sizeof(row.title));
      // Jen celé věty: useknutá by mohla skončit půlkou znaku.
      const size_t length = strlen(line) + (written > 0 ? 1 : 0);
      if (written + length >= sizeof(row.text)) break;
      written += snprintf(row.text + written, sizeof(row.text) - written, "%s%s",
                          written > 0 ? "\n" : "", line);
    }
    if (events == 1) {
      row.text[0] = '\0';
    } else {
      const size_t length = strlen(row.title);
      snprintf(row.title + length, sizeof(row.title) - length,
               english ? " and %u more" : " a další %u",
               static_cast<unsigned>(events - 1));
    }
  }
  for (uint8_t index = 0; index < data.itemCount && model.count < FAMILY_MAX_ROWS;
       ++index) {
    const FamilyNewsItem &item = data.items[index];
    if (!familyNewsTreeWanted(treeMask, item.tree)) continue;
    FamilyRow &row = model.rows[model.count++];
    row = FamilyRow();
    row.at = item.at;
    row.fresh = now - item.seen < FAMILY_NEWS_FRESH_SECONDS;
    if (treesShown > 1)
      strlcpy(row.tree, data.trees[item.tree - 1], sizeof(row.tree));
    strlcpy(row.title, item.title, sizeof(row.title));
    strlcpy(row.text, item.text, sizeof(row.text));
  }
  ++familyRevision;
  drawFamilyPage();
}

void clockDashboardSetFamilyNewsMessage(const char *message) {
  if (familyModel == nullptr) return;
  familyModel->haveData = false;
  familyModel->count = 0;
  strlcpy(familyModel->message, message != nullptr ? message : "",
          sizeof(familyModel->message));
  ++familyRevision;
  drawFamilyPage();
}

bool clockDashboardFamilyNewsHasRows() {
  return familyModel != nullptr && familyModel->count > 0;
}

void clockDashboardSetFamilyNewsHeld(bool held) {
  if (familyHeld == held) return;
  familyHeld = held;
#if !HODINY_BOARD_LCD7
  if (held) {
    // Samo se otevírá vždycky na nejnovějších novinkách.
    familyPageShown = 0;
    familyDetailOpen = false;
  }
#endif
  ++familyRevision;
  drawFamilyPage();
}

bool clockDashboardFamilyNewsOkTap(int16_t x, int16_t y) {
  if (!familyHeld || activeScreen != DASHBOARD_SCREEN_FAMILY_NEWS ||
      settingsVisible || firmwareUpdateActive)
    return false;
#if HODINY_BOARD_LCD7
  return lcd7::familyOkHit(static_cast<int16_t>(x + STAGE_X), y);
#else
  // O pár pixelů víc než tlačítko: u spodního okraje kruhu se míří hůř.
  constexpr int SLACK = 12;
  return abs(x - 240) <= FAMILY_ROUND_OK_W / 2 + SLACK &&
         y >= FAMILY_ROUND_OK_TOP - 6;
#endif
}

bool clockDashboardSwipeFamilyNews(int8_t direction) {
#if HODINY_BOARD_LCD7
  // Listování obstará lcd7::handleSwipe.
  (void)direction;
  return false;
#else
  if (activeScreen != DASHBOARD_SCREEN_FAMILY_NEWS || familyModel == nullptr ||
      settingsVisible || firmwareUpdateActive)
    return false;
  const uint8_t pages = familyPageCount();
  if (familyDetailOpen) {
    familyDetailOpen = false;
  } else if (pages > 1) {
    familyPageShown = (familyPageShown + (direction < 0 ? 1 : pages - 1)) % pages;
  }
  drawFamilyPage();
  return true;
#endif
}

bool clockDashboardFamilyNewsDetailOpen() {
  return activeScreen == DASHBOARD_SCREEN_FAMILY_NEWS && familyDetailOpen;
}

// Zavře zapomenutý detail a překreslí stránku, když se změní minuta, noční
// vzhled nebo jazyk.
void clockDashboardMaintainFamilyNews() {
#if !HODINY_BOARD_LCD7
  if (activeScreen != DASHBOARD_SCREEN_FAMILY_NEWS) {
    familyDetailOpen = false;
    return;
  }
  static uint32_t drawnSignature = 0;
  const uint32_t signature =
      static_cast<uint32_t>(time(nullptr) / 60) * 4U +
      (redNightVisualEnabled() ? 2U : 0U) + (englishLanguage() ? 1U : 0U);
  const bool expired =
      familyDetailOpen && millis() - familyDetailOpenedAt >= FAMILY_DETAIL_TIMEOUT_MS;
  if (expired) familyDetailOpen = false;
  if (!expired && signature == drawnSignature) return;
  drawnSignature = signature;
  drawFamilyPage();
#endif
}

// --- Notifikace z ovládacího API -------------------------------------------
// Neprůhledná vrstva na lv_layer_top(): leží nad každou obrazovkou i nad
// nastavením, takže se o ni stránky při přepínání nemusí starat, a LVGL pod ní
// nic nepřekresluje. Písma Barlow (lcd7_text28/22) mají češtinu na obou
// deskách; kulatý je jinak nepoužívá. Na kulatém leží text v užším sloupci,
// aby se vešel do kruhu.
namespace {
#if HODINY_BOARD_LCD7
constexpr lv_coord_t NOTIFICATION_TITLE_WIDTH = 720;
constexpr lv_coord_t NOTIFICATION_MESSAGE_WIDTH = 720;
constexpr lv_coord_t NOTIFICATION_MESSAGE_MAX_HEIGHT = 330;
#else
constexpr lv_coord_t NOTIFICATION_TITLE_WIDTH = 330;
constexpr lv_coord_t NOTIFICATION_MESSAGE_WIDTH = 350;
constexpr lv_coord_t NOTIFICATION_MESSAGE_MAX_HEIGHT = 210;
#endif
constexpr lv_coord_t NOTIFICATION_TITLE_MAX_LINES = 2;

lv_obj_t *notificationLayer = nullptr;
lv_obj_t *notificationTitle = nullptr;
lv_obj_t *notificationMessage = nullptr;
bool notificationShown = false;
bool notificationDrawnRed = false;
unsigned long notificationShownAt = 0;
uint32_t notificationDurationMs = 0;
uint32_t notificationTextColor = 0xFFFFFF;
uint32_t notificationBackgroundColor = 0x000000;

void createNotificationLayer() {
  if (notificationLayer != nullptr) return;
  notificationLayer = lv_obj_create(lv_layer_top());
  lv_obj_remove_style_all(notificationLayer);
  lv_obj_set_size(notificationLayer, SCREEN_WIDTH, SCREEN_HEIGHT);
  lv_obj_set_pos(notificationLayer, 0, 0);
  lv_obj_set_style_bg_opa(notificationLayer, LV_OPA_COVER, 0);
  lv_obj_clear_flag(notificationLayer, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_clear_flag(notificationLayer, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_flex_flow(notificationLayer, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(notificationLayer, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(notificationLayer, 18, 0);
  lv_obj_add_flag(notificationLayer, LV_OBJ_FLAG_HIDDEN);
  notificationTitle = lv_label_create(notificationLayer);
  lv_obj_set_style_text_font(notificationTitle, &lcd7_text28, 0);
  lv_obj_set_style_text_align(notificationTitle, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_width(notificationTitle, NOTIFICATION_TITLE_WIDTH);
  notificationMessage = lv_label_create(notificationLayer);
  lv_obj_set_style_text_font(notificationMessage, &lcd7_text22, 0);
  lv_obj_set_style_text_align(notificationMessage, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_style_text_line_space(notificationMessage, 4, 0);
  lv_obj_set_width(notificationMessage, NOTIFICATION_MESSAGE_WIDTH);
}

// Text se zalomí; co se nevejde, skončí třemi tečkami.
void fitNotificationLabel(lv_obj_t *label, const char *text,
                          lv_coord_t maxHeight) {
  lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
  lv_obj_set_height(label, LV_SIZE_CONTENT);
  lv_label_set_text(label, text);
  lv_obj_update_layout(label);
  if (lv_obj_get_height(label) > maxHeight) {
    lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
    lv_obj_set_height(label, maxHeight);
  }
}

// V červeném nočním režimu červený text na černé, jako zbytek hodin; po
// návratu do dne se vrátí barvy z požadavku.
void applyNotificationColors() {
  if (notificationLayer == nullptr) return;
  notificationDrawnRed = redNightVisualEnabled();
  const lv_color_t text =
      notificationDrawnRed ? COLOR_ERROR : lv_color_hex(notificationTextColor);
  lv_obj_set_style_bg_color(
      notificationLayer,
      notificationDrawnRed ? COLOR_BACKGROUND
                           : lv_color_hex(notificationBackgroundColor),
      0);
  lv_obj_set_style_text_color(notificationTitle, text, 0);
  lv_obj_set_style_text_color(notificationMessage, text, 0);
}

void maintainNotification() {
  if (!notificationShown) return;
  if (notificationDurationMs != 0 &&
      millis() - notificationShownAt >= notificationDurationMs) {
    clockDashboardHideNotification();
    return;
  }
  if (notificationDrawnRed != redNightVisualEnabled()) applyNotificationColors();
}
}  // namespace

bool clockDashboardShowNotification(const DisplayNotification &notification) {
  if (firmwareUpdateActive) return false;
  createNotificationLayer();
  notificationTextColor = notification.textColor;
  notificationBackgroundColor = notification.backgroundColor;
  applyNotificationColors();
  fitNotificationLabel(notificationTitle, notification.title,
                       lv_font_get_line_height(&lcd7_text28) *
                           NOTIFICATION_TITLE_MAX_LINES);
  fitNotificationLabel(notificationMessage, notification.message,
                       NOTIFICATION_MESSAGE_MAX_HEIGHT);
  lv_obj_clear_flag(notificationLayer, LV_OBJ_FLAG_HIDDEN);
  lv_obj_invalidate(notificationLayer);
  notificationShown = true;
  notificationShownAt = millis();
  notificationDurationMs = notification.durationSeconds * 1000UL;
  return true;
}

bool clockDashboardHideNotification() {
  if (!notificationShown) return false;
  notificationShown = false;
  lv_obj_add_flag(notificationLayer, LV_OBJ_FLAG_HIDDEN);
  // Obrazovka pod vrstvou se mezitím nekreslila; po zavření celá znovu.
  lv_obj_invalidate(lv_scr_act());
  return true;
}

bool clockDashboardNotificationVisible() { return notificationShown; }

// --- Řádek o nedostupném zdroji dat ------------------------------------------
// Na lv_layer_top() jako notifikace, aby ležel nad každou stránkou a stránky se
// o něj při přepínání nemusely starat. Podklad je neprůhledný, takže se dá
// přečíst i nad radarem nebo mapou. Písmo Barlow (lcd7_text15) má na rozdíl
// od kulatého písma tečku "·" a češtinu na obou deskách.
namespace {
#if HODINY_BOARD_LCD7
// Jeden řádek vlevo dole; vpravo dole je "aktualizováno ...".
constexpr lv_coord_t SOURCE_STATUS_MAX_WIDTH = 500;
#else
// Dva řádky dole uprostřed, tak aby se rohy podkladu vešly do kruhu.
constexpr lv_coord_t SOURCE_STATUS_MAX_WIDTH = 236;
constexpr lv_coord_t SOURCE_STATUS_OFFSET_Y = 172;
#endif
const lv_color_t COLOR_SOURCE_STATUS = LV_COLOR_MAKE(255, 184, 67);

lv_obj_t *sourceStatusPill = nullptr;
lv_obj_t *sourceStatusLabel = nullptr;
char sourceStatusText[96] = "";
bool sourceStatusRed = false;

void createSourceStatus() {
  if (sourceStatusPill != nullptr) return;
  sourceStatusPill = lv_obj_create(lv_layer_top());
  lv_obj_remove_style_all(sourceStatusPill);
  lv_obj_set_size(sourceStatusPill, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_style_bg_color(sourceStatusPill, COLOR_BACKGROUND, 0);
  lv_obj_set_style_bg_opa(sourceStatusPill, LV_OPA_90, 0);
  lv_obj_set_style_radius(sourceStatusPill, 10, 0);
  lv_obj_set_style_border_width(sourceStatusPill, 1, 0);
  lv_obj_set_style_pad_hor(sourceStatusPill, 10, 0);
  lv_obj_set_style_pad_ver(sourceStatusPill, 4, 0);
  lv_obj_clear_flag(sourceStatusPill, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_clear_flag(sourceStatusPill, LV_OBJ_FLAG_CLICKABLE);
  sourceStatusLabel = lv_label_create(sourceStatusPill);
  lv_obj_set_style_text_font(sourceStatusLabel, &lcd7_text15, 0);
  lv_obj_set_style_text_align(sourceStatusLabel, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_text(sourceStatusLabel, "");
}
}  // namespace

void clockDashboardSetSourceStatus(const char *text) {
  if (text == nullptr) text = "";
  const bool red = redNightVisualEnabled();
  if (strcmp(text, sourceStatusText) == 0 && red == sourceStatusRed) return;
  strlcpy(sourceStatusText, text, sizeof(sourceStatusText));
  sourceStatusRed = red;
  if (sourceStatusText[0] == '\0') {
    if (sourceStatusPill != nullptr)
      lv_obj_add_flag(sourceStatusPill, LV_OBJ_FLAG_HIDDEN);
    return;
  }
  createSourceStatus();
  const lv_color_t color = red ? COLOR_ERROR : COLOR_SOURCE_STATUS;
  lv_obj_set_style_text_color(sourceStatusLabel, color, 0);
  lv_obj_set_style_border_color(sourceStatusPill, color, 0);
  lv_obj_set_style_border_opa(sourceStatusPill, LV_OPA_40, 0);
  // Krátký text dostane podklad na míru, dlouhý se zalomí do nejvyšší šířky.
  lv_label_set_long_mode(sourceStatusLabel, LV_LABEL_LONG_WRAP);
  lv_obj_set_width(sourceStatusLabel, LV_SIZE_CONTENT);
  lv_label_set_text(sourceStatusLabel, sourceStatusText);
  lv_obj_update_layout(sourceStatusLabel);
  if (lv_obj_get_width(sourceStatusLabel) > SOURCE_STATUS_MAX_WIDTH)
    lv_obj_set_width(sourceStatusLabel, SOURCE_STATUS_MAX_WIDTH);
#if HODINY_BOARD_LCD7
  lv_obj_align(sourceStatusPill, LV_ALIGN_BOTTOM_LEFT, 14, -6);
#else
  lv_obj_align(sourceStatusPill, LV_ALIGN_CENTER, 0, SOURCE_STATUS_OFFSET_Y);
#endif
  lv_obj_clear_flag(sourceStatusPill, LV_OBJ_FLAG_HIDDEN);
}

#if HODINY_BOARD_LCD7
#include "ClockDashboardLcd7.h"
#endif

#if HODINY_BOARD_LCD7
void clockDashboardLcd7SetSky(const SkySnapshot &sky) {
  if (skyLcd7 == nullptr) {
    void *memory = heap_caps_calloc(1, sizeof(SkySnapshot), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (memory == nullptr) return;
    skyLcd7 = new (memory) SkySnapshot();
  }
  *skyLcd7 = sky;
  ++skyLcd7Revision;
}

bool clockDashboardLcd7PageDotTap(int16_t x, int16_t y, uint8_t &screen) {
  screen = UINT8_MAX;
  if (settingsVisible || firmwareUpdateActive) return false;
  const int target = lcd7::pageDotScreenAt(static_cast<int16_t>(x + STAGE_X), y);
  if (target < 0) return false;
  // Klepnutí, které zavřelo nastavení, se spolkne celé, i nad tečkami.
  if (!consumeSuppressedTap()) screen = static_cast<uint8_t>(target);
  return true;
}

bool clockDashboardLcd7Swipe(int8_t direction) {
  if (settingsVisible || firmwareUpdateActive) return false;
  return lcd7::handleSwipe(direction);
}

void clockDashboardLcd7StageHistory(size_t slot, const float *buckets, float dayLow, float dayHigh) {
  lcd7::stageHistory(slot, buckets, dayLow, dayHigh);
}
#endif

#if HODINY_BOARD_LCD7 && !FIRMWARE_RELEASE
void clockDashboardLcd7HistoryDemo() { lcd7::fillHistoryDemo(); }

void clockDashboardLcd7AgendaDemo(uint8_t variant) {
  struct Event {
    const char *day;
    const char *time;
    const char *title;
    uint8_t calendar;
  };
  // 0: týden jako v návrhu; 1: přeplněný dnešek, který pokračuje vpravo
  // a nevejde se celý.
  static const Event WEEK[] = {
      {"DNES", "15:00", "Streetdance", 1},
      {"", "18:00", "Popelnice – která?", 0},
      {"ZÍTRA", "", "N s Bocanovou", 0},
      {"", "08:00", "Školení", 0},
      {"", "17:00", "Daník hasiči Tremblaty", 1},
      {"čt 15.10.", "07:30", "Výlet 1. třída", 1},
      {"", "19:00", "Volejbal", 0},
      {"pá 16.10.", "14:00", "Mléko", 0},
      {"", "15:00", "Florbal boty, pití", 1},
      {"", "16:00", "Sokol", 1},
      {"so 17.10.", "10:00", "Trh na náměstí", 0},
      {"ne 18.10.", "", "Babička 80", 0},
  };
  static const Event BUSY[] = {
      {"DNES", "", "Celodenní školení v Brně a večeře s týmem", 0},
      {"", "07:00", "Snídaně", 1},
      {"", "08:00", "Školka", 1},
      {"", "09:30", "Zubař", 0},
      {"", "11:00", "Porada", 0},
      {"", "12:30", "Oběd s Petrem", 0},
      {"", "14:00", "Streetdance", 1},
      {"", "15:30", "Nákup", 0},
      {"", "16:00", "Sokol", 1},
      {"", "17:30", "Florbal", 1},
      {"", "18:00", "Popelnice", 0},
      {"", "19:00", "Volejbal", 0},
      {"ZÍTRA", "08:00", "Školení", 0},
      {"", "10:00", "Kadeřník", 2},
      {"pá 16.10.", "14:00", "Mléko", 0},
      {"so 17.10.", "10:00", "Trh na náměstí", 3},
  };
  const Event *events = variant == 1 ? BUSY : WEEK;
  const size_t count = variant == 1 ? sizeof(BUSY) / sizeof(BUSY[0])
                                    : sizeof(WEEK) / sizeof(WEEK[0]);
  clockDashboardSetAgendaAvailable(true);
  const char *names[] = {"Neumannovi", "Adámek", "Škola", "Práce"};
  clockDashboardSetAgendaCalendars(names, variant == 1 ? 4 : 2, "14:56");
  clockDashboardSetAgendaStatus(nullptr, static_cast<uint8_t>(count), true);
  for (size_t index = 0; index < count; ++index)
    clockDashboardSetAgendaItem(index, events[index].day, events[index].time,
                                events[index].title, events[index].calendar);
}

void clockDashboardLcd7RssDemo(uint8_t variant) {
  struct Story {
    const char *time;
    const char *title;
    const char *summary;
  };
  // 0: pět zpráv z návrhu; 1: šest zpráv, jedna bez času a textu a jedna
  // s dlouhým textem, který se musí zmenšit a utnout.
  static const Story STORIES[] = {
      {"09:12", "Na D1 u Mirošovic začne v pondělí oprava mostu, ve směru na Prahu zůstane jeden pruh",
       "Opravy mostu na 21. kilometru potrvají do konce listopadu. Ředitelství silnic a dálnic doporučuje řidičům z Benešovska ráno počítat se zdržením až deset minut, objízdná trasa vede přes Strančice."},
      {"08:47", "Meteorologové varují před silným větrem, nárazy až 70 km/h",
       "Žlutá výstraha platí pro Středočeský kraj do 18 hodin. Hasiči doporučují uklidit volně ležící předměty z balkonů a zahrad a nezdržovat se v lese."},
      {"08:20", "Benešov otevře v listopadu zrekonstruovaný krytý bazén",
       "Rekonstrukce trvala dva roky. Vstupné zůstane na stejné úrovni jako před uzavřením, nově přibude dětské brouzdaliště a sauna."},
      {"07:55", "Orionidy vrcholí příští týden, nejvíc meteorů bude vidět po půlnoci",
       "Za jasné oblohy lze napočítat až dvacet meteorů za hodinu. Nejlepší podmínky budou mimo města, Měsíc v té době zapadá před půlnocí."},
      {"07:30", "Školy v kraji dostanou peníze na nové jídelny", ""},
      {"", "Vláda schválila návrh rozpočtu na příští rok, schodek má klesnout pod dvě stě miliard korun a výdaje na obranu porostou",
       "Ministr financí uvedl, že rozpočet počítá s růstem ekonomiky o dvě procenta a s inflací kolem 2,5 procenta. Opozice návrh kritizuje jako nerealistický a upozorňuje, že příjmy z daní jsou nadhodnocené. Sněmovna by o rozpočtu měla poprvé hlasovat v listopadu, konečné schválení se čeká v prosinci. Kraje a obce mají dostat o tři procenta víc než letos, učitelé si polepší o pět procent. Na dopravní stavby půjde rekordních 150 miliard, nejvíc na dálnice D35 a D49 a na modernizaci železničních koridorů."},
  };
  const uint8_t count = variant == 1 ? 6 : 5;
  clockDashboardSetRssAvailable(true);
  clockDashboardSetRssStatus(nullptr, count, static_cast<int64_t>(time(nullptr)) - 600);
  for (uint8_t index = 0; index < count; ++index) {
    const Story &story = STORIES[variant == 1 ? 5 - index : index];
    clockDashboardSetRssItem(index, story.title, story.time, story.summary);
  }
}

void clockDashboardLcd7SchoolDemo() {
  // Dnešní hodiny kolem aktuálního času, aby bylo vidět zvýraznění.
  const int now = schoolMinuteOfDay() >= 0 ? schoolMinuteOfDay() : 9 * 60;
  const int first = now - 70;
  static const char *const SUBJECTS[][2] = {
      {"Český jazyk", "Čj"}, {"Matematika", "M"}, {"Anglický jazyk", "Aj"},
      {"Prvouka", "Prv"}, {"Hudební výchova", "Hv"}, {"Tělesná výchova", "Tv"}};
  // Týden pro mřížku PO-PÁ: dnešek a čtyři další školní dny jako ze serveru
  // s ?days=5. O víkendu se dnešek tváří jako pondělí, aby bylo vidět
  // zvýraznění.
  static const char *const WEEKDAYS[][2] = {{"PONDĚLÍ", "PO"}, {"ÚTERÝ", "ÚT"},
                                            {"STŘEDA", "ST"},  {"ČTVRTEK", "ČT"},
                                            {"PÁTEK", "PÁ"}};
  const time_t clock = time(nullptr);
  struct tm local = {};
  localtime_r(&clock, &local);
  int weekday = (local.tm_wday + 6) % 7;
  if (weekday > 4) weekday = 0;
  String json;
  json.reserve(8192);
  json += "{\"days\":[{\"day\":\"DNES\",\"weekday\":\"";
  json += WEEKDAYS[weekday][0];
  json += "\",\"today\":true,\"lessons\":[";
  char lesson[256];
  for (int index = 0; index < 5; ++index) {
    const int start = first + index * 55;
    const int end = start + 45;
    const int state = index == 2 ? 1 : (index == 4 ? 2 : 0);
    snprintf(lesson, sizeof(lesson),
             "%s{\"hour\":\"%d.\",\"start\":\"%d:%02d\",\"end\":\"%d:%02d\","
             "\"subject\":\"%s\",\"abbrev\":\"%s\",\"note\":\"%s\",\"state\":%d}",
             index > 0 ? "," : "", index + 1, (start / 60) % 24, start % 60,
             (end / 60) % 24, end % 60, SUBJECTS[index][0], SUBJECTS[index][1],
             state == 1 ? "supl. Nováková" : "", state);
    json += lesson;
  }
  // Poslední hodina odpadá, vyučování tedy končí se čtvrtou.
  const int lastEnd = first + 3 * 55 + 45;
  snprintf(lesson, sizeof(lesson), "],\"end\":\"%d:%02d\"},", (lastEnd / 60) % 24,
           lastEnd % 60);
  json += lesson;
  // Další čtyři dny: třetí s nultou hodinou, ve čtvrtém se supluje, v pátém
  // odpadá poslední hodina.
  static const int COUNTS[] = {6, 7, 5, 6};
  int offset = 0;
  for (int day = 0; day < 4; ++day) {
    const int previous = weekday;
    weekday = weekday == 4 ? 0 : weekday + 1;
    offset += weekday == 0 && previous == 4 ? 3 : 1;
    const time_t then = clock + static_cast<time_t>(offset) * 86400;
    struct tm date = {};
    localtime_r(&then, &date);
    char label[24];
    if (offset == 1)
      strlcpy(label, "ZÍTRA", sizeof(label));
    else
      snprintf(label, sizeof(label), "%s %d.%d.", WEEKDAYS[weekday][1], date.tm_mday,
               date.tm_mon + 1);
    snprintf(lesson, sizeof(lesson), "%s{\"day\":\"%s\",\"weekday\":\"%s\",\"lessons\":[",
             day > 0 ? "," : "", label, WEEKDAYS[weekday][0]);
    json += lesson;
    const int firstHour = day == 1 ? 0 : 1;
    int lastEnd = 0;
    for (int index = 0; index < COUNTS[day]; ++index) {
      const int hour = firstHour + index;
      const int start = 8 * 60 + (hour - 1) * 55;
      const int state = day == 2 && index == 1 ? 1 : (day == 3 && index == COUNTS[day] - 1 ? 2 : 0);
      if (state != 2) lastEnd = start + 45;
      const int subject = (index + day + 1) % 6;
      snprintf(lesson, sizeof(lesson),
               "%s{\"hour\":\"%d.\",\"start\":\"%d:%02d\",\"end\":\"%d:%02d\","
               "\"subject\":\"%s\",\"abbrev\":\"%s\",\"note\":\"%s\",\"state\":%d}",
               index > 0 ? "," : "", hour, start / 60, start % 60, (start + 45) / 60,
               (start + 45) % 60, SUBJECTS[subject][0], SUBJECTS[subject][1],
               state == 1 ? "supl. Dvořák" : "", state);
      json += lesson;
    }
    snprintf(lesson, sizeof(lesson), "],\"end\":\"%d:%02d\"}", lastEnd / 60, lastEnd % 60);
    json += lesson;
  }
  json += "],"
          "\"homework\":[{\"due\":\"PO\",\"subject\":\"Anglický jazyk\",\"abbrev\":\"Aj\","
          "\"title\":\"slovíčka lekce 3\"},{\"due\":\"ÚT\",\"subject\":\"Český jazyk\","
          "\"abbrev\":\"Čj\",\"title\":\"pracovní sešit str. 14, cvičení 3 a 4\"}],"
          "\"testCount\":2,\"tests\":[{\"when\":\"PÁ 16.10.\",\"subject\":\"Matematika\","
          "\"abbrev\":\"M\",\"theme\":\"Násobilka 7 a 8\"},{\"when\":\"VČERA\","
          "\"subject\":\"Český jazyk\",\"abbrev\":\"Čj\",\"theme\":\"Diktát\",\"done\":true}],"
          "\"markCount\":2,\"marks\":[{\"when\":\"DNES\",\"subject\":\"Matematika\","
          "\"abbrev\":\"M\",\"mark\":\"1\",\"theme\":\"převody jednotek\"},"
          "{\"when\":\"VČERA\",\"subject\":\"Český jazyk\",\"abbrev\":\"Čj\",\"mark\":\"2\","
          "\"theme\":\"diktát\"}],"
          "\"messageCount\":1,\"messages\":[{\"when\":\"VČERA\",\"sender\":\"Nováková\","
          "\"title\":\"Třídní schůzky\"}],"
          "\"meals\":[{\"when\":\"PO\",\"who\":\"ZŠ\",\"text\":\"Kuřecí rizoto se sýrem, "
          "okurkový salát\"},{\"when\":\"PO\",\"who\":\"MŠ\",\"text\":\"Svíčková na smetaně\"}],"
          "\"timetableUpdated\":\"20:05\"}";
  SchoolFeed *feed = static_cast<SchoolFeed *>(
      heap_caps_malloc(sizeof(SchoolFeed), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (feed == nullptr) return;
  new (feed) SchoolFeed();
  schoolParseFeed(json.c_str(), json.length(), *feed);
  clockDashboardSetSchoolAvailable(true);
  clockDashboardSetSchool(feed, nullptr);
  heap_caps_free(feed);
}
#endif
