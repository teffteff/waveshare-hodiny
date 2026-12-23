#include <Arduino.h>
#include <HTTPClient.h>
#include <ESPmDNS.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <esp_heap_caps.h>
#include <esp_sntp.h>
#include <esp_task_wdt.h>
#include <freertos/idf_additions.h>
#include <time.h>

#include <new>

#include "ClockDashboard.h"
#include "DisplayNotification.h"
#if HODINY_BOARD_LCD21
#include "TCA9554PWR.h"
#endif
#include "ClockConfig.h"
#include "CrashLog.h"
#include "ClockNamedays.h"
#include "ChmiRadarService.h"
#include "PlaneRadarService.h"
#include "PushAlertsService.h"
#include "RemoteConfigService.h"
#include "RainAlertService.h"
#include "WeatherWarningService.h"
#include "SatelliteService.h"
#include "TrafficService.h"
#include "HomeControlService.h"
#include "FamilyNewsService.h"
#include <Preferences.h>
#include "SharedFrames.h"
#include "MemoryCensus.h"
#include "HaHistoryBuckets.h"
#include "HomeAssistantTemplate.h"
#include "HttpDownload.h"
#include "AgendaService.h"
#include "SchoolService.h"
#include "Astronomy.h"
#include "RssService.h"
#include "SettingsShareService.h"
#include "ConfigurationWeb.h"
#include "DayNightLogic.h"
#include "DeviceName.h"
#include "BoardDisplay.h"
#include "DisplayDriver.h"
#include "FirmwareBuild.h"
#include "FirmwareHubCa.h"
#include "FirmwareUpdateService.h"
#include "ImprovSerialService.h"
#include "LightningService.h"
#include "NetworkDiagnostics.h"
#include "NetworkCoordinator.h"
#include "NightDisplay.h"
#include "SourceHealth.h"
#include "NetPoll.h"
#include "TlsBundle.h"
#include "TlsMemory.h"
#include "TmepService.h"
#include "WifiOnboarding.h"
#include "WifiProvisioning.h"
#include "ScreenSchedule.h"
#include "WeatherAnimationService.h"
#include "WeatherForecastService.h"
#include "WeatherHistoryService.h"
#include "WeatherIconMapping.h"

// Zásobník úlohy loop musí unést LVGL render, webový server i TLS. Kopie
// ClockConfig se do něj od schématu 29 (přes 5 kB) nevejde, proto ji úlohy
// drží ve sdílených bufferech v .bss; viz loopConfigSnapshot().
SET_LOOP_TASK_STACK_SIZE(16 * 1024);

#if !FIRMWARE_RELEASE && __has_include("local/secrets.h")
#include "local/secrets.h"
#define HAS_WIFI_SECRETS 1
#else
#define HAS_WIFI_SECRETS 0
#endif

#if HAS_WIFI_SECRETS && defined(HOME_ASSISTANT_URL) && \
    defined(HOME_ASSISTANT_TOKEN) && defined(HA_ENTITY_WEATHER_CODE) && \
    defined(HA_ENTITY_OUTSIDE_TEMPERATURE) && \
    defined(HA_ENTITY_ROOM_TEMPERATURE) && defined(HA_ENTITY_ROOM_CO2) && \
    defined(HA_ENTITY_ROOM_HUMIDITY) && defined(HA_ENTITY_SUN)
#define HAS_HOME_ASSISTANT_SECRETS 1
#else
#define HAS_HOME_ASSISTANT_SECRETS 0
#endif

// Adresa zpráv je nezávislá na Home Assistantu; kanál běží na vlastním serveru,
// takže se předvyplní i v sestavení bez HA sekce v .env.
#if HAS_WIFI_SECRETS && defined(NEWS_URL)
#define HAS_NEWS_SECRETS 1
#else
#define HAS_NEWS_SECRETS 0
#endif

// Adresa dopravy (toulky přes Caddy, /doprava.json) nese heslo, a proto ji
// předvyplní jen vývojové sestavení z local/secrets.h.
#if HAS_WIFI_SECRETS && defined(DOPRAVA_URL)
#define HAS_TRAFFIC_SECRETS 1
#else
#define HAS_TRAFFIC_SECRETS 0
#endif

namespace {
ClockValues sampleValues;
// Šest kopií po 5,7 kB, viz clockConfigAllocate().
ClockConfig &runtimeConfig = clockConfigAllocate();
ClockConfig &persistedConfig = clockConfigAllocate();
ClockConfig &configSaveBuffer = clockConfigAllocate();
ClockConfig &dashboardConfigBuffer = clockConfigAllocate();
ClockConfig &loopConfigBuffer = clockConfigAllocate();
ClockConfig &homeAssistantConfigBuffer = clockConfigAllocate();
ClockAppearanceConfig persistedAppearance;
ClockAppearanceConfig activeAppearance;
ClockAppearanceConfig pendingAppearance;
SemaphoreHandle_t runtimeConfigMutex = nullptr;
TaskHandle_t homeAssistantTaskHandle = nullptr;
// USB HISTORYRELOAD: znovu načíst průběh hodnot z historie HA (7").
volatile bool historyReloadRequested = false;
// Kroky textového pracovníka net-text (NetPoll.h); -1, dokud nejsou
// zaregistrované. netPollWake() nahrazuje dřívější notifikaci vlastních úloh.
int rssJob = -1;
int agendaJob = -1;
int schoolJob = -1;
int forecastJob = -1;
String usbCommand;
bool screenshotTransferActive = false;
unsigned long displayResyncAt = 0;
int lastDisplayedSecond = -1;
#if !FIRMWARE_RELEASE
int32_t displayTimeOffsetSeconds = 0;
#endif
bool wifiWasConnected = false;
bool timeWasSynchronized = false;
ClockValues pendingHomeAssistantValues;
portMUX_TYPE homeAssistantValuesMux = portMUX_INITIALIZER_UNLOCKED;
volatile bool homeAssistantUpdatePending = false;
volatile bool dayNightLightRefreshRequested = false;
portMUX_TYPE dayNightLightRefreshMux = portMUX_INITIALIZER_UNLOCKED;
bool mdnsStarted = false;
// Název hodin v síti (DeviceName.h) a kdy mDNS přejde na nový. Přejmenování
// počká pár vteřin, aby stránka ještě stihla pod starou adresou načíst
// uložené nastavení.
char networkDeviceName[DEVICE_NAME_LENGTH] = "";
unsigned long mdnsRestartAt = 0;
constexpr unsigned long MDNS_RENAME_DELAY_MS = 3000;
String displayedWifiIp;
bool runtimeConfigurationApplyPending = false;
bool clockAppearanceApplyPending = false;
unsigned long runtimeConfigurationApplyAt = 0;
int lastAutomaticFirmwareCheckDate = -1;
unsigned long lastFirmwareDisplayRefreshAt = 0;
char displayedFirmwareVersion[24] = "";
bool displayedFirmwareUpdateAvailable = false;
bool firmwareDisplayInitialized = false;
#if !FIRMWARE_RELEASE
bool forceNightTestActive = false;
#endif
uint8_t currentDisplayBrightness = 35;
bool displayForcedOff = false;
// Displej zhasnutý v noci (NightDisplay.h, volba schématu 58). Jen
// podsvícení: panel i LVGL běží dál, takže dotyk rozsvítí hned hotový obraz.
NightDisplay nightDisplay;
bool nightDisplayDark = false;
// Drželo minule nějaké upozornění obrazovku? Rozsvítí se jen na začátku
// držení, ne při každém jeho prodloužení deštěm v okolí.
bool nightDisplayAlertWasHolding = false;
volatile bool firmwareUpdateDisplayRequested = false;
volatile bool firmwareUpdateDisplayPresented = false;
volatile bool firmwareUpdateBlackRequested = false;
volatile bool firmwareUpdateBlackPresented = false;
volatile bool firmwareUpdateCountdownStarted = false;
volatile unsigned long firmwareUpdateCountdownStartedAt = 0;
uint8_t firmwareUpdateCountdownDisplayed = 0;
bool firmwareUpdateDisplayActive = false;
uint32_t displayedRadarGeneration = UINT32_MAX;
char displayedRadarTime[6] = "";
bool displayedRadarBusy = false;
uint16_t displayedRadarRadiusKm = 50;
bool radarRadiusApplyPending = false;
unsigned long radarRadiusApplyAt = 0;
bool automaticRotationPaused = true;
uint32_t displayedRssGeneration = UINT32_MAX;
uint32_t displayedAgendaGeneration = UINT32_MAX;
uint32_t displayedSchoolGeneration = UINT32_MAX;
uint32_t displayedForecastGeneration = UINT32_MAX;
uint32_t displayedPlanesGeneration = UINT32_MAX;
// Obloha s družicemi se překresluje každou vteřinu; obrazovka převezme každý
// nový snímek a mezi nimi i změnu hlášky nebo načítání.
uint32_t displayedSatellitesGeneration = UINT32_MAX;
bool displayedSatellitesLoading = false;
bool displayedSatellitesDetailOpen = false;
char displayedSatellitesMessage[64] = "";
// Doprava: mapa i texty se překreslují s generací služby; hláška a načítání
// zvlášť, stejně jako u letadel.
uint32_t displayedTrafficGeneration = UINT32_MAX;
bool displayedTrafficLoading = false;
char displayedTrafficMessage[64] = "";
// Detail se překresluje mimo generaci snímku: klepnutí na letadlo mění panel,
// ne mapu pod ním, takže by se jinak ukázal až s dalším stažením.
bool displayedPlanesDetailOpen = false;
PlaneRouteState displayedPlanesRouteState = PlaneRouteState::Pending;
char displayedPlanesDetailHex[8] = "";
// Hláška se porovnává zvlášť: chyba, po které se vůbec nekreslilo, generaci
// snímku neposune, a obrazovka by o ní jinak nikdy nedala vědět.
char displayedPlanesMessage[64] = "";
// Dosah se porovnává zvlášť, aby se popisek po přetažení prstem přepsal hned.
// Nový snímek přijde až po stažení, které na pomalé síti trvá i vteřiny, a do
// té doby by pod prstem svítil starý údaj.
uint16_t displayedPlanesRangeKm = 0;
// Stejně tak stahování: první snímek s kruhy je na displeji dřív, než začne
// první stažení, a řádek nad ním se musí přepnout na "Načítám letadla..."
// i bez nového snímku.
bool displayedPlanesLoading = false;
unsigned long displayModeStartedAt = 0;
bool radarRotationWaitingForCycle = false;
// Plán obrazovek. Obrazovka, kterou právě drží okno plánu, nebo
// CLOCK_SCREEN_ORDER_UNUSED mimo okno. Dokud ji drží, automatické střídání
// stojí; ruční přepnutí platí, ale po SCHEDULE_RETURN_MS bez dalšího se
// hodiny k obrazovce plánu vrátí.
uint8_t scheduleHeldScreen = CLOCK_SCREEN_ORDER_UNUSED;
// Upozornění na déšť. Do kdy drží radar, nebo 0 mimo upozornění. Drží se
// stejně jako okno plánu, jen má přednost: je to výjimka na pár minut, kdežto
// plán platí celé okno.
unsigned long rainAlertHeldUntil = 0;
unsigned long rainAlertRaisedAt = 0;
unsigned long rainAlertCheckedAt = 0;
bool rainAlertEverRaised = false;
// Obrazovka, ze které upozornění na déšť nebo výstraha přeplo na radar. Až
// radar pustí, hodiny se na ni vrátí (nebo na obrazovku plánu, má-li okno).
uint8_t alertReturnScreen = CLOCK_SCREEN_ORDER_UNUSED;
bool alertReturnPending = false;
// Obrazovka, kterou upozornění drží a ze které se vrací: radar (déšť,
// výstraha, blesky), nebo letadla (letadlo poblíž).
uint8_t alertReturnFrom = CLOCK_SCREEN_RADAR;
// Letadlo poblíž: do kdy drží obrazovku letadel, nebo 0 mimo držení. Je to
// upozornění jako déšť, jen krátké, a stejnou cestou se z něj vrací.
unsigned long planeNearbyHeldUntil = 0;
unsigned long planeNearbyCheckedAt = 0;
// Dosah radaru letadel před dočasným přiblížením na letadlo poblíž a dosah
// z nastavení v té chvíli. Vrátí se při odchodu z obrazovky; UINT8_MAX = nic.
uint8_t planeNearbySavedRange = UINT8_MAX;
uint8_t planeNearbySavedConfiguredRange = UINT8_MAX;
// Novinky z rodokmenu: do kdy drží svou obrazovku, nebo 0. Co se ukázalo
// naposled a kdy, si hodiny pamatují v NVS, aby po restartu neotevřely totéž.
unsigned long familyNewsHeldUntil = 0;
unsigned long familyNewsCheckedAt = 0;
int64_t familyNewsHeldSeen = 0;
int64_t familyNewsAnnouncedSeen = 0;
int64_t familyNewsOpenedAt = 0;
bool familyNewsMemoryLoaded = false;
bool familyNewsForced = false;
// Přepnutí na radar kvůli bleskům v okruhu výstrahy.
unsigned long lightningHeldUntil = 0;
unsigned long lightningRaisedAt = 0;
bool lightningEverRaised = false;
// Blýská teď v okruhu výstrahy? Počítá maintainLightning.
bool lightningNearNow = false;
// Po skončení držení se radar drží dál, dokud v širokém okolí prší; znovu se
// to posoudí po tomhle odstupu. Server srážek se ptá po pěti minutách.
constexpr unsigned long ALERT_RAIN_RECHECK_MS = 5UL * 60UL * 1000UL;
// Výstraha ČHMÚ drží radar stejně jako déšť. Hodiny se přepnou jen jednou pro
// každou výstrahu; id těch, na které už upozornily, si pamatují, dokud je
// server posílá. Zmizí-li a později se vrátí, upozorní se znovu.
constexpr size_t WARNING_ALERTED_CAPACITY = 8;
unsigned long warningHeldUntil = 0;
unsigned long warningCheckedAt = 0;
char warningAlerted[WARNING_ALERTED_CAPACITY][WEATHER_WARNING_ID_LENGTH] = {};
size_t warningAlertedCount = 0;
// Polární záře drží noční oblohu na obrazovce družic.
unsigned long auroraHeldUntil = 0;
unsigned long auroraRaisedAt = 0;
unsigned long auroraCheckedAt = 0;
bool auroraEverRaised = false;
bool scheduleCheckPending = true;
unsigned long scheduleCheckedAt = 0;
unsigned long lastManualScreenChangeAt = 0;
bool startupScreenShown = false;
uint32_t radarRotationCycleAtTimeout = 0;
bool radarRedNightModeApplied = false;

constexpr uint32_t LOOP_WATCHDOG_TIMEOUT_MS = 20UL * 1000UL;
constexpr uint32_t NTP_SYNC_INTERVAL_MS = 60UL * 60UL * 1000UL;
constexpr uint32_t HOME_ASSISTANT_REFRESH_MS = 60UL * 1000UL;
constexpr uint32_t HOME_ASSISTANT_RETRY_MS = 5UL * 1000UL;
// Baterie čidel se mění po dnech, takže se jejich entity nečtou s každým
// obnovením, ale jednou za delší dobu; ušetří to až 18 požadavků za minutu.
constexpr uint32_t HOME_ASSISTANT_BATTERY_REFRESH_MS = 10UL * 60UL * 1000UL;
constexpr uint32_t HOME_ASSISTANT_CONNECT_TIMEOUT_MS = 5000;
constexpr uint32_t HOME_ASSISTANT_RESPONSE_TIMEOUT_MS = 8000;
constexpr uint8_t HOME_ASSISTANT_REQUEST_ATTEMPTS = 2;
constexpr uint32_t HOME_ASSISTANT_REQUEST_RETRY_DELAY_MS = 250;
// Pauza mezi entitami, ve které smyčka nedrží zámek sítě.
constexpr uint32_t HOME_ASSISTANT_ENTITY_YIELD_MS = 20;
// Když /api/template s tímto tokenem nejde (token bez práv administrátora,
// HA bez šablon), čtou se entity po jedné a šablona se zkusí znovu za hodinu
// nebo hned po změně adresy či tokenu.
constexpr uint32_t HOME_ASSISTANT_TEMPLATE_RETRY_MS = 60UL * 60UL * 1000UL;
constexpr uint32_t OPEN_METEO_REFRESH_MS = 10UL * 60UL * 1000UL;
constexpr uint32_t TMEP_REFRESH_MS = 60UL * 1000UL;
constexpr uint32_t EXTERNAL_DATA_RETRY_MS = 60UL * 1000UL;
// Kanál zpráv se po chybě zkouší dřív než v nastaveném intervalu, ale ne tak
// často, aby při trvale nedostupném serveru zatěžoval síť.
constexpr uint32_t RSS_RETRY_MS = 2UL * 60UL * 1000UL;
constexpr uint32_t AGENDA_RETRY_MS = 2UL * 60UL * 1000UL;
// Otevření obrazovky zpráv stáhne kanál znovu, jsou-li titulky starší. Stejná
// mez jako u radaru: bez ní by rotace i gesto listovaly zprávami staré tolik,
// kolik je nastavený interval, s ní zase kratší mez znamená stahování při
// každém průletu rotace.
constexpr uint32_t RSS_VISIBILITY_REFRESH_MS = 5UL * 60UL * 1000UL;
// Server agendu přepočítává po čtvrthodině, takže mladší data otevření
// obrazovky obnovovat nemusí - stejně by přišla stejná odpověď.
constexpr uint32_t AGENDA_VISIBILITY_REFRESH_MS = 10UL * 60UL * 1000UL;
// Škola: server se Školy OnLine ptá po dvaceti minutách, takže mladší data
// otevření obrazovky neobnovuje.
constexpr uint32_t SCHOOL_RETRY_MS = 2UL * 60UL * 1000UL;
constexpr uint32_t SCHOOL_VISIBILITY_REFRESH_MS = 10UL * 60UL * 1000UL;
// Předpověď se mění po hodinách, takže otevření obrazovky nemá cenu
// stahovat znovu dřív než po čtvrthodině.
constexpr uint32_t FORECAST_VISIBILITY_REFRESH_MS = 15UL * 60UL * 1000UL;
constexpr uint32_t FORECAST_RETRY_MS = 2UL * 60UL * 1000UL;
constexpr time_t VALID_TIME_THRESHOLD = 1700000000;

const char *CZECH_WEEKDAYS[] = {
    "NEDĚLE", "PONDĚLÍ", "ÚTERÝ", "STŘEDA",
    "ČTVRTEK", "PÁTEK", "SOBOTA",
};
const char *CZECH_MONTHS[] = {
    "LEDNA", "ÚNORA", "BŘEZNA", "DUBNA", "KVĚTNA", "ČERVNA",
    "ČERVENCE", "SRPNA", "ZÁŘÍ", "ŘÍJNA", "LISTOPADU", "PROSINCE",
};
const char *ENGLISH_WEEKDAYS[] = {
    "SUNDAY", "MONDAY", "TUESDAY", "WEDNESDAY",
    "THURSDAY", "FRIDAY", "SATURDAY",
};
const char *ENGLISH_MONTHS[] = {
    "JANUARY", "FEBRUARY", "MARCH", "APRIL", "MAY", "JUNE",
    "JULY", "AUGUST", "SEPTEMBER", "OCTOBER", "NOVEMBER", "DECEMBER",
};

void applyDevelopmentDefaults(ClockConfig &config);

void copyRuntimeConfig(ClockConfig &destination) {
  if (runtimeConfigMutex == nullptr) {
    destination = runtimeConfig;
    return;
  }
  xSemaphoreTake(runtimeConfigMutex, portMAX_DELAY);
  destination = runtimeConfig;
  xSemaphoreGive(runtimeConfigMutex);
}

// Zkouška kanálu z webu. Ověření proti svazku kořenů Mozilly potřebuje víc
// zásobníku, než má celá smyčka (16 kB, a leží v ní i LVGL a web server),
// takže se stahování předává úloze kanálu, která na to má vyměřených 20 kB.
// Web server je jednovláknový, takže stačí jediná žádost.
struct AgendaProbeRequest {
  ClockAgendaConfig config;
  ClockAgendaCalendarsConfig calendars;
  int httpStatus = 0;
  bool ok = false;
  char error[AGENDA_MESSAGE_LENGTH] = "";
};
AgendaProbeRequest agendaProbeRequest;
volatile bool agendaProbePending = false;
volatile bool agendaProbeDone = false;
constexpr uint32_t AGENDA_PROBE_TIMEOUT_MS = 30UL * 1000UL;

// Zkouška adresy rozvrhu z webu. Stejně jako u agendy ji provede úloha školy,
// která má zásobník na ověření proti svazku kořenů Mozilly.
struct SchoolProbeRequest {
  ClockSchoolConfig config;
  int httpStatus = 0;
  bool ok = false;
  char error[SCHOOL_MESSAGE_LENGTH] = "";
};
SchoolProbeRequest schoolProbeRequest;
volatile bool schoolProbePending = false;
volatile bool schoolProbeDone = false;
constexpr uint32_t SCHOOL_PROBE_TIMEOUT_MS = 30UL * 1000UL;

// Přenos zálohy nastavení na server a zpět. Potřebuje stejné ověření proti
// svazku kořenů Mozilly jako agenda, takže ho obstará úloha agendy; web server
// jen předá žádost a počká. Web server je jednovláknový, takže stačí jediná.
SettingsShareRequest settingsShareRequest;
SettingsShareResult settingsShareResult;
volatile bool settingsSharePending = false;
volatile bool settingsShareDone = false;
// Nad součtem stropů přenosu: 10 s čekání na síť, 5 s spojení, 8 s odpověď.
constexpr uint32_t SETTINGS_SHARE_TIMEOUT_MS = 30UL * 1000UL;

struct RssProbeRequest {
  ClockRssConfig config;
  RssLocation location;
  int httpStatus = 0;
  bool ok = false;
  char error[RSS_MESSAGE_LENGTH] = "";
};
RssProbeRequest rssProbeRequest;
volatile bool rssProbePending = false;
volatile bool rssProbeDone = false;
// Nad součtem vlastních stropů stahování: 10 s čekání na síť, 5 s spojení,
// 8 s odpověď. Kratší mez by hlásila chybu kanálu, který se ještě stahuje.
constexpr uint32_t RSS_PROBE_TIMEOUT_MS = 30UL * 1000UL;

// Úloha agendy si stejně jako kanál zpráv nebere celou ClockConfig, aby
// nepotřebovala další pětikilobajtový buffer ani ho neměla na zásobníku vedle
// TLS.
void copyRuntimeAgendaConfig(ClockAgendaConfig &destination,
                             ClockAgendaCalendarsConfig &calendars) {
  if (runtimeConfigMutex == nullptr) {
    destination = runtimeConfig.agenda;
    calendars = runtimeConfig.agendaCalendars;
    return;
  }
  xSemaphoreTake(runtimeConfigMutex, portMAX_DELAY);
  destination = runtimeConfig.agenda;
  calendars = runtimeConfig.agendaCalendars;
  xSemaphoreGive(runtimeConfigMutex);
}

void copyRuntimeSchoolConfig(ClockSchoolConfig &destination) {
  if (runtimeConfigMutex != nullptr)
    xSemaphoreTake(runtimeConfigMutex, portMAX_DELAY);
  destination = runtimeConfig.school;
  if (runtimeConfigMutex != nullptr) xSemaphoreGive(runtimeConfigMutex);
}

// Úloha kanálu zpráv si nebere celou ClockConfig, aby nepotřebovala další
// pětikilobajtový buffer ani ho neměla na zásobníku vedle TLS.
// Poloha jde s ní, protože adresa kanálu si ji může vyžádat značkami
// {city}, {lat} a {lon}.
void copyRuntimeRssConfig(ClockRssConfig *destination, RssLocation &location) {
  if (runtimeConfigMutex != nullptr)
    xSemaphoreTake(runtimeConfigMutex, portMAX_DELAY);
  if (destination != nullptr) *destination = runtimeConfig.rss;
  strlcpy(location.city, runtimeConfig.openMeteoCity, sizeof(location.city));
  location.latitude = runtimeConfig.openMeteoLatitude;
  location.longitude = runtimeConfig.openMeteoLongitude;
  if (runtimeConfigMutex != nullptr) xSemaphoreGive(runtimeConfigMutex);
}

// Úloha předpovědi si bere jen to, na čem stojí její stahování: souřadnice,
// interval a přepínač kvality ovzduší. Celá ClockConfig by na jejím zásobníku
// ležela vedle TLS relace.
struct ForecastTaskConfig {
  ClockForecastConfig forecast;
  // Prstenec předpovědi kolem ciferníku stojí na stejných datech, takže se
  // stahují i s vypnutou obrazovkou předpovědi.
  bool forecastFan = false;
  float latitude = 0.0f;
  float longitude = 0.0f;
  // Naměřená historie se stahuje ve stejné úloze. Entita venkovní teploty
  // stavového řádku jde serveru s ní, aby graf ukazoval totéž čidlo; prázdná,
  // když hodnoty nejdou z Home Assistantu.
  char historyUrl[CLOCK_HISTORY_URL_LENGTH] = "";
  char temperatureEntity[CLOCK_ENTITY_ID_LENGTH] = "";
};

void copyRuntimeForecastConfig(ForecastTaskConfig &destination) {
  if (runtimeConfigMutex != nullptr)
    xSemaphoreTake(runtimeConfigMutex, portMAX_DELAY);
  destination.forecast = runtimeConfig.forecast;
  destination.forecastFan = runtimeConfig.faces.forecastFanEnabled;
  destination.latitude = runtimeConfig.openMeteoLatitude;
  destination.longitude = runtimeConfig.openMeteoLongitude;
  memcpy(destination.historyUrl, runtimeConfig.historyUrl,
         sizeof(destination.historyUrl));
  if (runtimeConfig.dataSource == CLOCK_DATA_SOURCE_HOME_ASSISTANT) {
    memcpy(destination.temperatureEntity,
           runtimeConfig.radarStatusTemperatureEntityId,
           sizeof(destination.temperatureEntity));
  } else {
    destination.temperatureEntity[0] = '\0';
  }
  if (runtimeConfigMutex != nullptr) xSemaphoreGive(runtimeConfigMutex);
}

// Od schématu 29 má ClockConfig přes 5 kB. Vracet ho hodnotou znamenalo kopii
// na zásobníku v každém volajícím; jen samotné loop() si tak alokovalo 10 kB
// ze 16 kB zásobníku úlohy a na LVGL ani na uložení nastavení už nezbývalo.
// Úloha loop je jednovláknová, proto všechna její volání sdílí jediný buffer.
// Vrácená reference platí do dalšího volání ze stejné úlohy a smí se měnit -
// je to pracovní kopie, ne sdílený stav.
ClockConfig &loopConfigSnapshot() {
  copyRuntimeConfig(loopConfigBuffer);
  return loopConfigBuffer;
}

// Úloha home-assistant běží souběžně s loop, proto má vlastní buffer.
const ClockConfig &homeAssistantConfigSnapshot() {
  copyRuntimeConfig(homeAssistantConfigBuffer);
  return homeAssistantConfigBuffer;
}

void loadRuntimeConfigForWeb(ClockConfig &config) {
  copyRuntimeConfig(config);
}

bool saveRuntimeConfig(const ClockConfig &config, bool tokenWasSubmitted) {
  configSaveBuffer = config;
  if (!tokenWasSubmitted) {
    clockConfigCopy(configSaveBuffer.homeAssistantToken,
                    sizeof(configSaveBuffer.homeAssistantToken),
                    persistedConfig.homeAssistantToken);
  }
  if (!clockConfigSave(configSaveBuffer)) return false;
  radarRadiusApplyPending = false;
  xSemaphoreTake(runtimeConfigMutex, portMAX_DELAY);
  persistedConfig = configSaveBuffer;
  runtimeConfig = configSaveBuffer;
  applyDevelopmentDefaults(runtimeConfig);
  xSemaphoreGive(runtimeConfigMutex);
  runtimeConfigurationApplyPending = true;
  runtimeConfigurationApplyAt = millis() + 250;
  if (homeAssistantTaskHandle != nullptr) xTaskNotifyGive(homeAssistantTaskHandle);
  // Bez tohoto by se změna adresy nebo zapnutí kanálu projevily až po
  // doběhnutí nastaveného intervalu, tedy klidně za dvě hodiny.
  netPollWake(rssJob);
  netPollWake(agendaJob);
  netPollWake(schoolJob);
  netPollWake(forecastJob);
  return true;
}

void loadClockAppearanceForWeb(ClockAppearanceConfig &saved,
                               ClockAppearanceConfig &active) {
  saved = persistedAppearance;
  active = activeAppearance;
}

bool previewClockAppearanceFromWeb(const ClockAppearanceConfig &appearance) {
  activeAppearance = appearance;
  activeAppearance.style = constrain(
      activeAppearance.style, static_cast<uint8_t>(CLOCK_STYLE_DIGITAL),
      static_cast<uint8_t>(CLOCK_STYLE_LAST));
  activeAppearance.analogToneColor &= 0xFFFFFF;
  activeAppearance.analogHandToneColor &= 0xFFFFFF;
  activeAppearance.analogCardinalAccentColor &= 0xFFFFFF;
  activeAppearance.analogDateFormat = constrain(
      activeAppearance.analogDateFormat,
      static_cast<uint8_t>(CLOCK_DATE_FORMAT_WEEKDAY_DAY_MONTH),
      static_cast<uint8_t>(CLOCK_DATE_FORMAT_DAY_MONTH));
  activeAppearance.analogDateColor &= 0xFFFFFF;
  activeAppearance.monochromeWeatherIconColor &= 0xFFFFFF;
  pendingAppearance = activeAppearance;
  clockAppearanceApplyPending = true;
  return true;
}

bool saveClockAppearanceFromWeb(const ClockAppearanceConfig &appearance) {
  ClockAppearanceConfig normalized = appearance;
  normalized.style = constrain(
      normalized.style, static_cast<uint8_t>(CLOCK_STYLE_DIGITAL),
      static_cast<uint8_t>(CLOCK_STYLE_LAST));
  normalized.analogToneColor &= 0xFFFFFF;
  normalized.analogHandToneColor &= 0xFFFFFF;
  normalized.analogCardinalAccentColor &= 0xFFFFFF;
  normalized.analogDateFormat = constrain(
      normalized.analogDateFormat,
      static_cast<uint8_t>(CLOCK_DATE_FORMAT_WEEKDAY_DAY_MONTH),
      static_cast<uint8_t>(CLOCK_DATE_FORMAT_DAY_MONTH));
  normalized.analogDateColor &= 0xFFFFFF;
  normalized.monochromeWeatherIconColor &= 0xFFFFFF;
  if (!clockAppearanceSave(normalized)) return false;
  persistedAppearance = normalized;
  activeAppearance = normalized;
  pendingAppearance = normalized;
  clockAppearanceApplyPending = true;
  return true;
}

void applyPendingClockAppearance() {
  if (!clockAppearanceApplyPending) return;
  clockAppearanceApplyPending = false;
  clockDashboardApplyAppearance(pendingAppearance);
}

// Radar letadel se musí dozvědět o každé změně nastavení - dosah, azimut,
// filtr výšky i hlídaný let mění to, na co se serveru ptáme a co se kreslí.
// Zapnuté střídání navíc drží stahování i se schovanou obrazovkou, jinak by
// rotace obrazovku přeskakovala pořád dokola: čeká na první snímek, který by
// se bez stahování nikdy nevykreslil.
// Letadlo poblíž potřebuje stahování i se schovanou obrazovkou, ať je
// střídání zapnuté, nebo ne; služba se pak ptá jen na malý okruh kolem domova.
PlaneNearbySettings planeNearbySettings(const ClockConfig &config) {
  const ClockPlanesExtrasConfig &extras = config.planesExtras;
  PlaneNearbySettings settings;
  settings.enabled = extras.nearbyEnabled;
  settings.radiusKm = extras.nearbyRadiusKm;
  settings.windowEnabled = extras.windowEnabled;
  settings.windowDirection = extras.windowDirection;
  settings.windowWidthDeg = extras.windowWidthDeg;
  settings.windowRangeKm = extras.windowRangeKm;
  return settings;
}

void applyPlaneRadarState(const ClockConfig &config, bool visible) {
  const bool planesAvailable = clockConfigPlanesAvailable(config);
  planeRadarServiceSetNearby(planeNearbySettings(config));
  planeRadarServiceSetActive(
      planesAvailable && visible,
      planesAvailable && (config.planes.automaticRotation ||
                          config.planesExtras.nearbyEnabled),
      config.openMeteoLatitude, config.openMeteoLongitude, config.planes,
      config.planesFeedUrl, config.planesMapLabel,
      config.planesExtras.showSondes);
}

void applyPlaneRadarState(const ClockConfig &config) {
  applyPlaneRadarState(config, clockDashboardPlanesVisible());
}

// Družice stahují jen viditelné, nebo řídce ve střídání, aby měla rotace
// s čím obrazovku otevřít.
void applySatellitesState(const ClockConfig &config, bool visible) {
  const bool available = clockConfigSatellitesAvailable(config);
  const bool skyAvailable = clockConfigNightSkyAvailable(config);
  clockDashboardSetNightSkyAvailable(skyAvailable);
  // Na stránce oblohy se dráhy družic dál stahují řídce na pozadí, aby byly
  // po přetažení zpátky hned po ruce.
  const bool skyPage = visible && clockDashboardSatellitesSkyPage();
  satelliteServiceSetActive(
      available && visible && !skyPage,
      available && (config.satellites.automaticRotation || skyPage),
      config.openMeteoLatitude, config.openMeteoLongitude, config.satellites,
      config.language == CLOCK_LANGUAGE_ENGLISH);
#if HODINY_BOARD_LCD7
  // 7" nemá stránku oblohy, tma, Kp a úkazy patří do sloupce družic.
  satelliteServiceSetNightSky(available, skyPage, config.nightSky.hideEvents);
#else
  satelliteServiceSetNightSky(skyAvailable, skyPage, config.nightSky.hideEvents);
#endif
}

void applySatellitesState(const ClockConfig &config) {
  applySatellitesState(config, clockDashboardSatellitesVisible());
}

// Doprava stahuje viditelná každou minutu; schovaná jen tehdy, když je ve
// střídání, a to po pěti minutách.
void applyTrafficState(const ClockConfig &config, bool visible) {
  const bool available = clockConfigTrafficAvailable(config);
  trafficServiceSetActive(available && visible,
                          available && config.traffic.automaticRotation,
                          available ? config.traffic.url : "",
                          config.language == CLOCK_LANGUAGE_ENGLISH);
}

void applyTrafficState(const ClockConfig &config) {
  applyTrafficState(config, clockDashboardTrafficVisible());
}

// Novinky z rodokmenu se stahují pořád, i se schovanou obrazovkou: otevírají ji.
void applyFamilyNewsState(const ClockConfig &config) {
  const bool available = clockConfigFamilyNewsAvailable(config);
  familyNewsServiceSetActive(available, available ? config.familyNews.url : "");
}

// Ovládání čte stav z HA jen tehdy, když je obrazovka vidět.
void applyControlsState(const ClockConfig &config, bool visible) {
  const bool available = clockConfigControlsAvailable(config);
  homeControlServiceSetActive(available && visible, config.homeAssistantUrl,
                              config.homeAssistantToken, config.controls.label);
}

void applyControlsState(const ClockConfig &config) {
  applyControlsState(config, clockDashboardControlsVisible());
}

// Upozornění na telefon hlídá server podle nastavení domácnosti; hodiny si ho
// jen čtou (nízký přelet na obrazovce letadel, přehled na stránce nastavení).
// Nezáleží na obrazovkách ani na radaru.
void applyPushAlertsState(const ClockConfig &config) {
  pushAlertsServiceSetConfig(config.pushAlerts, config.openMeteoLatitude,
                             config.openMeteoLongitude);
}

// Upozornění na déšť se ptá serveru bez ohledu na to, která obrazovka je právě
// vidět: jeho smysl je přepnout na radar ve chvíli, kdy se na hodiny nikdo
// nedívá. Radar vypnutý v pořadí obrazovek ale nemá kam přepnout, takže se
// v tom případě nestahuje nic.
#if !FIRMWARE_RELEASE
// USB RADARSERVER: jiný server snímků radaru do restartu.
String radarServerOverride;
#endif

void applyRainAlertState(const ClockConfig &config) {
  // Server srážkové předpovědi vykresluje i snímky radaru (7").
#if !FIRMWARE_RELEASE
  chmiRadarServiceSetFrameServer(radarServerOverride.length() > 0
                                     ? radarServerOverride.c_str()
                                     : config.rainAlert.url);
#else
  chmiRadarServiceSetFrameServer(config.rainAlert.url);
#endif
  const bool available =
      config.rainAlert.enabled && clockConfigRadarAvailable(config);
  rainAlertServiceSetActive(available, config.rainAlert.url,
                            config.openMeteoLatitude,
                            config.openMeteoLongitude,
                            config.rainAlert.radiusKm,
                            config.radarAlerts.keepWhileRainKm,
                            config.rainAlert.refreshMinutes);
}

// Výstrahy se stahují bez ohledu na to, co je vidět: řádek na radaru má být
// hotový, když se na radar přepne, a přepnutí je celý smysl. Bez radaru
// v pořadí obrazovek se nestahuje nic.
void applyWarningState(const ClockConfig &config) {
  weatherWarningServiceSetActive(clockConfigWarningsAvailable(config),
                                 config.warnings.url, config.openMeteoLatitude,
                                 config.openMeteoLongitude,
                                 config.language == CLOCK_LANGUAGE_ENGLISH,
                                 config.warnings.refreshMinutes);
}

void applyPendingRuntimeConfiguration() {
  if (!runtimeConfigurationApplyPending ||
      static_cast<long>(millis() - runtimeConfigurationApplyAt) < 0) {
    return;
  }
  runtimeConfigurationApplyPending = false;
  runtimeConfigurationApplyAt = 0;
  automaticRotationPaused = true;
  radarRotationWaitingForCycle = false;
  xSemaphoreTake(runtimeConfigMutex, portMAX_DELAY);
  dashboardConfigBuffer = runtimeConfig;
  xSemaphoreGive(runtimeConfigMutex);
  clockDashboardApplyConfiguration(dashboardConfigBuffer);
  const bool radarAvailable =
      clockConfigRadarAvailable(dashboardConfigBuffer);
  chmiRadarServiceSetActive(
      radarAvailable && clockDashboardRadarVisible(),
      radarAvailable && dashboardConfigBuffer.automaticRadarRotation,
      dashboardConfigBuffer.openMeteoLatitude,
      dashboardConfigBuffer.openMeteoLongitude,
      dashboardConfigBuffer.radarRadiusKm,
      dashboardConfigBuffer.radarFrameCount,
      dashboardConfigBuffer.radarMapOpacity,
      dashboardConfigBuffer.radarPauseSeconds,
      dashboardConfigBuffer.radarLegend,
      dashboardConfigBuffer.radarPrecipitation,
      dashboardConfigBuffer.radarSource);
  applyPlaneRadarState(dashboardConfigBuffer);
  applySatellitesState(dashboardConfigBuffer);
  applyTrafficState(dashboardConfigBuffer);
  applyControlsState(dashboardConfigBuffer);
  applyFamilyNewsState(dashboardConfigBuffer);
  applyRainAlertState(dashboardConfigBuffer);
  applyWarningState(dashboardConfigBuffer);
  applyPushAlertsState(dashboardConfigBuffer);
  // Nový plán nebo vypnutá obrazovka platí hned, ne až při další kontrole.
  scheduleCheckPending = true;
  // Zápis do flash může na ESP32-S3 rozhodit vertikální synchronizaci RGB
  // panelu. Provádíme ji až po dokončení obsluhy HTTP požadavku.
  LCD_Resync();
  displayResyncAt = millis() + 750;
}

void applyDevelopmentDefaults(ClockConfig &config) {
#if HAS_HOME_ASSISTANT_SECRETS && defined(WAVESHARE_DEVELOPMENT_BUILD)
  if (config.homeAssistantUrl[0] == '\0') {
    clockConfigCopy(config.homeAssistantUrl, sizeof(config.homeAssistantUrl),
                    HOME_ASSISTANT_URL);
  }
  if (config.homeAssistantToken[0] == '\0') {
    clockConfigCopy(config.homeAssistantToken,
                    sizeof(config.homeAssistantToken), HOME_ASSISTANT_TOKEN);
  }
  if (config.weatherEntityId[0] == '\0') {
    clockConfigCopy(config.weatherEntityId, sizeof(config.weatherEntityId),
                    HA_ENTITY_WEATHER_CODE);
  }
  if (config.leftSide.temperatureEntityId[0] == '\0') {
    clockConfigCopy(config.leftSide.temperatureEntityId,
                    sizeof(config.leftSide.temperatureEntityId),
                    HA_ENTITY_OUTSIDE_TEMPERATURE);
  }
  if (config.rightSide.temperatureEntityId[0] == '\0') {
    clockConfigCopy(config.rightSide.temperatureEntityId,
                    sizeof(config.rightSide.temperatureEntityId),
                    HA_ENTITY_ROOM_TEMPERATURE);
  }
  if (config.metricA.entityId[0] == '\0') {
    clockConfigCopy(config.metricA.entityId, sizeof(config.metricA.entityId),
                    HA_ENTITY_ROOM_CO2);
  }
  if (config.metricB.entityId[0] == '\0') {
    clockConfigCopy(config.metricB.entityId, sizeof(config.metricB.entityId),
                    HA_ENTITY_ROOM_HUMIDITY);
  }
  if (config.sunEntityId[0] == '\0') {
    clockConfigCopy(config.sunEntityId, sizeof(config.sunEntityId), HA_ENTITY_SUN);
  }
#endif
#if HAS_NEWS_SECRETS && defined(WAVESHARE_DEVELOPMENT_BUILD)
  // Jen prázdné pole, stejně jako u ostatních výchozích hodnot: ručně zadanou
  // adresu tím nepřepíšeme. Obrazovku samotnou nezapínáme, to je volba uživatele.
  if (config.rss.url[0] == '\0') {
    clockConfigCopy(config.rss.url, sizeof(config.rss.url), NEWS_URL);
  }
#endif
#if HAS_TRAFFIC_SECRETS && defined(WAVESHARE_DEVELOPMENT_BUILD)
  // Jen prázdné pole: ručně zadanou adresu nepřepíšeme. Na rozdíl od zpráv
  // obrazovku při prvním předvyplnění zapneme, adresa slouží jen jí.
  if (config.traffic.url[0] == '\0') {
    clockConfigCopy(config.traffic.url, sizeof(config.traffic.url), DOPRAVA_URL);
    config.traffic.enabled = true;
  }
#endif
}

// Jediné místo, které za běhu nastavuje podsvícení: vypnutý displej z webu
// i zhasnutí v noci mají přednost před jasem.
void applyBacklight() {
  Set_Backlight(displayForcedOff || nightDisplayDark ? 0
                                                     : currentDisplayBrightness);
}

void handleBrightnessPreview(uint8_t brightness) {
  currentDisplayBrightness = constrain(brightness, 1, 100);
  applyBacklight();
}

// Začátek dotyku (DisplayDriver). Na displeji zhasnutém v noci dotyk jen
// rozsvítí a gesto se zahodí; na rozsvíceném prodlouží dobu a projde.
// Displej vypnutý z webu se dotykem nerozsvěcuje, jako dosud.
bool handleTouchStart() {
  if (displayForcedOff) return false;
  const uint32_t wakeMs =
      static_cast<uint32_t>(
          loopConfigSnapshot().displayExtras.nightWakeSeconds) *
      1000UL;
  const bool swallow = nightDisplay.touch(millis(), wakeMs);
  if (nightDisplayDark) {
    nightDisplayDark = false;
    applyBacklight();
  }
  return swallow;
}

void handleDisplayPower(bool forcedOff) {
  if (displayForcedOff == forcedOff) return;
  displayForcedOff = forcedOff;
  if (displayForcedOff) {
    Set_Backlight(0);
    LCD_Sleep();
    return;
  }
  LCD_Wake();
  displayDriverRefresh();
  // Kdo displej zapne z webu, chce ho vidět i v noci, kdy by jinak zhasl.
  nightDisplay.wakeFor(
      millis(), static_cast<uint32_t>(
                    loopConfigSnapshot().displayExtras.nightWakeSeconds) *
                    1000UL);
  nightDisplayDark = false;
  applyBacklight();
}

bool displayPowerForcedOff() {
  return displayForcedOff;
}

void handleSettingsOpen() {
  configurationWebEnsureActive();
  clockDashboardSetWebMode(configurationWebMode());
  clockDashboardSetWebPasswordConfigured(configurationWebPasswordConfigured());
}

// Kanál zpráv se stahuje na pozadí i se zavřenou obrazovkou, takže otevření
// nic nezapíná; jen zkrátí čekání, když jsou zprávy v mezipaměti staré.
void handleAgendaVisibility(bool visible) {
  if (!visible || agendaJob < 0) return;
  const ClockConfig &config = loopConfigSnapshot();
  if (!clockConfigAgendaAvailable(config)) return;
  AgendaStatus status;
  // Zamčená mezipaměť: raději nestahovat než stahovat naslepo. Otevření
  // obrazovky se zopakuje, jakmile se na ni přepne příště.
  if (!agendaServiceStatus(status)) return;
  if (status.ready && status.lastSuccessAvailable &&
      status.lastSuccessAgeMs < AGENDA_VISIBILITY_REFRESH_MS) {
    return;
  }
  // Probuzení kroku agendy nuluje deadline, takže se stahuje hned.
  netPollWake(agendaJob);
}

void handleSchoolVisibility(bool visible) {
  if (!visible || schoolJob < 0) return;
  const ClockConfig &config = loopConfigSnapshot();
  if (!clockConfigSchoolAvailable(config)) return;
  SchoolStatus status;
  if (!schoolServiceStatus(status) || status.loading) return;
  if (status.ready && status.lastSuccessAvailable &&
      status.lastSuccessAgeMs < SCHOOL_VISIBILITY_REFRESH_MS) {
    return;
  }
  netPollWake(schoolJob);
}

void handleRssVisibility(bool visible) {
  if (!visible || rssJob < 0) return;
  const ClockConfig &config = loopConfigSnapshot();
  if (!clockConfigRssAvailable(config)) return;
  RssStatus status;
  // Zamčená mezipaměť znamená "nevím", ne "nic tu není". Bez téhle podmínky
  // by se při každém takovém otevření stahovalo znovu, i kdyby byly zprávy
  // čerstvé.
  if (!rssServiceStatus(status)) return;
  if (status.loading) return;
  if (status.lastSuccessAvailable &&
      status.lastSuccessAgeMs < RSS_VISIBILITY_REFRESH_MS) {
    return;
  }
  // Probuzení kroku zpráv nuluje deadline, takže se stahuje hned.
  netPollWake(rssJob);
}

// Přijme zkoušku kanálu z web serveru a počká na úlohu kanálu, která ji
// provede. Čeká se po malých krocích a mezi nimi se krmí watchdog smyčky:
// stahování smí trvat přes dvacet sekund, což je jeho mez.
bool runAgendaProbeFromWeb(const ClockAgendaConfig &config,
                           const ClockAgendaCalendarsConfig &calendars,
                           int &httpStatus, String &error) {
  error = "";
  if (agendaJob < 0) {
    error = F("Úloha agendy neběží.");
    return false;
  }
  if (agendaProbePending) {
    error = F("Zkouška už probíhá.");
    return false;
  }
  agendaProbeRequest.config = config;
  agendaProbeRequest.calendars = calendars;
  agendaProbeRequest.httpStatus = 0;
  agendaProbeRequest.ok = false;
  agendaProbeRequest.error[0] = '\0';
  agendaProbeDone = false;
  agendaProbePending = true;
  netPollWake(agendaJob);

  const unsigned long deadline = millis() + AGENDA_PROBE_TIMEOUT_MS;
  while (!agendaProbeDone) {
    if (static_cast<long>(millis() - deadline) >= 0) {
      // Žádost zůstává rozpracovaná; agendaProbePending pustí další zkoušku,
      // až ta současná doběhne.
      error = F("Zkouška se nedokončila včas.");
      return false;
    }
    delay(20);
  }
  httpStatus = agendaProbeRequest.httpStatus;
  if (!agendaProbeRequest.ok) error = agendaProbeRequest.error;
  return agendaProbeRequest.ok;
}

// Přijme přenos zálohy z web serveru a počká na úlohu agendy. Stejně jako u
// zkoušky kanálu se mezitím kreslí displej a krmí watchdog smyčky.
bool runSettingsShareFromWeb(const SettingsShareRequest &request,
                             SettingsShareResult &result) {
  result = SettingsShareResult{};
  if (agendaJob < 0) {
    strlcpy(result.error, "Úloha pro přenos zálohy neběží.",
            sizeof(result.error));
    return false;
  }
  if (settingsSharePending || agendaProbePending) {
    strlcpy(result.error, "Jiný přenos ještě probíhá.", sizeof(result.error));
    return false;
  }
  settingsShareRequest = request;
  settingsShareDone = false;
  settingsSharePending = true;
  netPollWake(agendaJob);

  const unsigned long deadline = millis() + SETTINGS_SHARE_TIMEOUT_MS;
  while (!settingsShareDone) {
    if (static_cast<long>(millis() - deadline) >= 0) {
      // Žádost zůstává rozpracovaná; settingsSharePending pustí další přenos,
      // až úloha agendy tenhle dokončí.
      strlcpy(result.error, "Server neodpověděl včas.", sizeof(result.error));
      return false;
    }
    if (!screenshotTransferActive) {
      clockDashboardLoop();
      displayDriverLoop();
    }
    delay(5);
    feedLoopWDT();
  }
  result = settingsShareResult;
  return result.ok;
}

// Odvození klíče šifrované zálohy trvá sekundy. Přímo ve web serveru by po
// tu dobu stál displej, proto ho počítá vlastní úloha a smyčka mezitím kreslí
// a krmí watchdog, stejně jako při přenosu zálohy. Úloha vznikne při první
// záloze a pak jen čeká; zásobník leží v PSRAM.
TaskHandle_t backgroundWorkTaskHandle = nullptr;
void (*backgroundWork)(void *) = nullptr;
void *backgroundWorkContext = nullptr;
volatile bool backgroundWorkDone = false;

void backgroundWorkTask(void *) {
  while (true) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    if (backgroundWork != nullptr) backgroundWork(backgroundWorkContext);
    backgroundWorkDone = true;
  }
}

// Volá se jen ze smyčky (web server), takže dvě práce naráz nepřijdou. Čeká
// bez limitu: práce je omezená (SETTINGS_BACKUP_KDF_MAX_ITERATIONS) a její
// kontext leží na zásobníku volajícího, takže odejít dřív by nešlo.
bool runBackgroundWorkFromWeb(void (*work)(void *), void *context) {
  if (backgroundWorkTaskHandle == nullptr &&
      xTaskCreatePinnedToCoreWithCaps(
          backgroundWorkTask, "web-work", 6144, nullptr, 1,
          &backgroundWorkTaskHandle, 0,
          MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
    backgroundWorkTaskHandle = nullptr;
    return false;
  }
  backgroundWork = work;
  backgroundWorkContext = context;
  backgroundWorkDone = false;
  xTaskNotifyGive(backgroundWorkTaskHandle);
  while (!backgroundWorkDone) {
    if (!screenshotTransferActive) {
      clockDashboardLoop();
      displayDriverLoop();
    }
    delay(5);
    feedLoopWDT();
  }
  return true;
}

bool runSchoolProbeFromWeb(const ClockSchoolConfig &config, int &httpStatus,
                           String &error) {
  httpStatus = 0;
  if (schoolJob < 0) {
    error = F("Úloha rozvrhu neběží.");
    return false;
  }
  if (schoolProbePending) {
    error = F("Zkouška rozvrhu už probíhá.");
    return false;
  }
  schoolProbeRequest.config = config;
  schoolProbeRequest.httpStatus = 0;
  schoolProbeRequest.ok = false;
  schoolProbeRequest.error[0] = '\0';
  schoolProbeDone = false;
  schoolProbePending = true;
  netPollWake(schoolJob);

  const unsigned long deadline = millis() + SCHOOL_PROBE_TIMEOUT_MS;
  while (!schoolProbeDone) {
    if (static_cast<long>(millis() - deadline) >= 0) {
      error = F("Zkouška rozvrhu se nedočkala odpovědi.");
      return false;
    }
    // Stejně jako u zkoušky kanálu: displej nesmí zamrznout a watchdog
    // smyčky musí dostat najíst.
    if (!screenshotTransferActive) {
      clockDashboardLoop();
      displayDriverLoop();
    }
    delay(5);
    feedLoopWDT();
  }
  httpStatus = schoolProbeRequest.httpStatus;
  if (!schoolProbeRequest.ok) error = schoolProbeRequest.error;
  return schoolProbeRequest.ok;
}

// Zkouška adresy serveru družic z webu. Provede ji úloha družic; web server
// mezitím nesmí zamrznout displej ani nechat hladovět watchdog smyčky.
constexpr uint32_t SATELLITES_PROBE_TIMEOUT_MS = 30UL * 1000UL;

bool runSatellitesProbeFromWeb(const ClockSatellitesConfig &config,
                               SatelliteProbeResult &result) {
  result = SatelliteProbeResult{};
  const ClockConfig &current = loopConfigSnapshot();
  if (!satelliteServiceStartProbe(config, current.openMeteoLatitude,
                                  current.openMeteoLongitude)) {
    strlcpy(result.error, "Zkouška družic už probíhá nebo úloha neběží.",
            sizeof(result.error));
    return false;
  }
  const unsigned long deadline = millis() + SATELLITES_PROBE_TIMEOUT_MS;
  while (!satelliteServiceProbeResult(result)) {
    if (static_cast<long>(millis() - deadline) >= 0) {
      satelliteServiceAbandonProbe();
      result = SatelliteProbeResult{};
      strlcpy(result.error, "Zkouška družic se nedočkala odpovědi.",
              sizeof(result.error));
      return false;
    }
    if (!screenshotTransferActive) {
      clockDashboardLoop();
      displayDriverLoop();
    }
    delay(5);
    feedLoopWDT();
  }
  return result.ok;
}

bool runRssProbeFromWeb(const ClockRssConfig &config, int &httpStatus,
                        String &error) {
  httpStatus = 0;
  if (rssJob < 0) {
    error = F("Úloha kanálu zpráv neběží.");
    return false;
  }
  if (rssProbePending) {
    error = F("Zkouška kanálu už probíhá.");
    return false;
  }
  rssProbeRequest.config = config;
  // Zkouška bere uloženou polohu, ne tu z formuláře: kanál pak na hodinách
  // ukáže totéž, co zkouška.
  copyRuntimeRssConfig(nullptr, rssProbeRequest.location);
  rssProbeRequest.httpStatus = 0;
  rssProbeRequest.ok = false;
  rssProbeRequest.error[0] = '\0';
  rssProbeDone = false;
  rssProbePending = true;
  netPollWake(rssJob);

  const unsigned long deadline = millis() + RSS_PROBE_TIMEOUT_MS;
  while (!rssProbeDone) {
    if (static_cast<long>(millis() - deadline) >= 0) {
      // Žádost zůstává rozpracovaná; rssProbePending pustí další zkoušku, až
      // ji úloha kanálu dokončí, takže se požadavky nepřekryjí.
      error = F("Zkouška kanálu se nedočkala odpovědi.");
      return false;
    }
    // Zkouška smí trvat desítky sekund, ale hodiny na stole mezitím nesmí
    // zamrznout. LVGL běží v téhle úloze, takže se stačí prokousat jeho
    // časovači stejně, jako to dělá smyčka; gesta se schválně neobsluhují,
    // aby se během čekání nepřepínaly obrazovky.
    if (!screenshotTransferActive) {
      clockDashboardLoop();
      displayDriverLoop();
    }
    delay(5);
    feedLoopWDT();
  }
  httpStatus = rssProbeRequest.httpStatus;
  if (!rssProbeRequest.ok) error = rssProbeRequest.error;
  return rssProbeRequest.ok;
}

// Předpověď se stahuje na pozadí i se zavřenou obrazovkou, takže otevření nic
// nezapíná; jen zkrátí čekání, když jsou data v mezipaměti stará.
void handleForecastVisibility(bool visible) {
  displayModeStartedAt = millis();
  automaticRotationPaused = false;
  if (!visible || forecastJob < 0) return;
  const ClockConfig &config = loopConfigSnapshot();
  if (!clockConfigForecastAvailable(config)) return;
  WeatherForecastStatus status;
  weatherForecastServiceStatus(status);
  if (status.loading) return;
  if (status.lastSuccessAvailable &&
      status.lastSuccessAgeMs < FORECAST_VISIBILITY_REFRESH_MS) {
    return;
  }
  // Probuzení kroku předpovědi nuluje deadline, takže se stahuje hned.
  netPollWake(forecastJob);
}

void handleRadarVisibility(bool visible) {
  displayModeStartedAt = millis();
  automaticRotationPaused = false;
  radarRotationWaitingForCycle = false;
  const ClockConfig &config = loopConfigSnapshot();
  const bool radarAvailable = clockConfigRadarAvailable(config);
  chmiRadarServiceSetActive(radarAvailable && visible,
                            radarAvailable && config.automaticRadarRotation,
                            config.openMeteoLatitude,
                            config.openMeteoLongitude, config.radarRadiusKm,
                            config.radarFrameCount, config.radarMapOpacity,
                            config.radarPauseSeconds, config.radarLegend,
                            config.radarPrecipitation, config.radarSource);
}

// Radar letadel stahuje jen když je vidět, nebo když si ho majitel pustil do
// rotace - adsb.fi je API zdarma a hodiny z něj nemají tahat data pořád.
void handlePlanesVisibility(bool visible) {
  displayModeStartedAt = millis();
  automaticRotationPaused = false;
  if (visible) {
    // Odchod z obrazovky canvas schová a odkrýt ho umí jen předání snímku.
    // Beze změny dat by se ale žádné nekonalo - třeba když jsou hodiny offline -
    // a mapa by po návratu zůstala černá, i když hotový snímek pořád leží
    // v paměti. Vynulovaná generace vynutí jedno předání hned.
    displayedPlanesGeneration = UINT32_MAX;
  }
  // Odchod z obrazovky vrátí dosah z doby před letadlem poblíž. Když ho
  // mezitím změnil web, platí ten z webu.
  if (!visible && planeNearbySavedRange != UINT8_MAX) {
    if (loopConfigSnapshot().planes.rangeIndex ==
        planeNearbySavedConfiguredRange)
      planeRadarServiceRestoreRange(planeNearbySavedRange);
    planeNearbySavedRange = UINT8_MAX;
  }
  // Bere se předaná hodnota, ne to, co zrovna ukazuje activeScreen: při
  // aktualizaci firmwaru přijde false ještě dřív, než se obrazovka přepne, a
  // odvozením by radar dál stahoval přes celé odpočítávání OTA.
  applyPlaneRadarState(loopConfigSnapshot(), visible);
}

void handleSatellitesVisibility(bool visible) {
  displayModeStartedAt = millis();
  automaticRotationPaused = false;
  // Canvas se při odchodu schová; vynulovaná generace ho po návratu odkryje
  // i tehdy, když se mezitím nic nepřekreslilo.
  if (visible) displayedSatellitesGeneration = UINT32_MAX;
  applySatellitesState(loopConfigSnapshot(), visible);
}

void handleTrafficVisibility(bool visible) {
  displayModeStartedAt = millis();
  automaticRotationPaused = false;
  // Canvas se při odchodu schová; vynulovaná generace ho po návratu odkryje.
  if (visible) displayedTrafficGeneration = UINT32_MAX;
  applyTrafficState(loopConfigSnapshot(), visible);
}

void handleControlsVisibility(bool visible) {
  displayModeStartedAt = millis();
  automaticRotationPaused = false;
  applyControlsState(loopConfigSnapshot(), visible);
}

void handleFamilyNewsVisibility(bool visible) {
  displayModeStartedAt = millis();
  automaticRotationPaused = false;
  if (visible) familyNewsServiceRefreshIfOld();
}

void handleRadarRangeChange(int8_t direction) {
  // Řada rozsahů patří desce (Board.h); 7" vynechává 200 km.
  const uint16_t *RADAR_RADII = BOARD_PROFILE.radarRanges;
  constexpr size_t RADII_COUNT = BOARD_PROFILE.radarRangeCount;
  const ClockConfig &config = loopConfigSnapshot();
  if (!clockConfigRadarAvailable(config)) return;
  // Poslední rozsah je "celá ČR" s pevným středem Česka; mimo něj řada končí
  // nejdelším rozsahem kolem domova, aby swipe nepřehodil obraz na cizí zemi.
  const size_t rangeCount =
      clockConfigWholeCountryRangeAvailable(config) ? RADII_COUNT : RADII_COUNT - 1;
  size_t index = 1;
  for (size_t candidate = 0; candidate < rangeCount; ++candidate) {
    if (RADAR_RADII[candidate] == config.radarRadiusKm) {
      index = candidate;
      break;
    }
  }
  if (direction > 0 && index + 1 < rangeCount)
    ++index;
  else if (direction < 0 && index > 0)
    --index;
  else
    return;
  xSemaphoreTake(runtimeConfigMutex, portMAX_DELAY);
  runtimeConfig.radarRadiusKm = RADAR_RADII[index];
  xSemaphoreGive(runtimeConfigMutex);
  radarRadiusApplyPending = true;
  radarRadiusApplyAt = millis() + 350;
  displayModeStartedAt = millis();
  radarRotationWaitingForCycle = false;
}

void maintainRadarRangeChange() {
  if (radarRadiusApplyPending &&
      static_cast<long>(millis() - radarRadiusApplyAt) >= 0) {
    radarRadiusApplyPending = false;
    radarRadiusApplyAt = 0;
    const ClockConfig &config = loopConfigSnapshot();
    if (clockConfigRadarAvailable(config) &&
        (clockDashboardRadarVisible() || config.automaticRadarRotation)) {
      chmiRadarServiceSetActive(clockDashboardRadarVisible(),
                                config.automaticRadarRotation,
                                config.openMeteoLatitude,
                                config.openMeteoLongitude,
                                config.radarRadiusKm,
                                config.radarFrameCount,
                                config.radarMapOpacity,
                                config.radarPauseSeconds,
                                config.radarLegend,
                                config.radarPrecipitation, config.radarSource);
    }
  }
}

void loadRadarRangeStateForWeb(uint16_t &savedRadiusKm,
                               uint16_t &activeRadiusKm) {
  savedRadiusKm = persistedConfig.radarRadiusKm;
  activeRadiusKm = loopConfigSnapshot().radarRadiusKm;
}

bool previewRadarRangeFromWeb(uint16_t radiusKm) {
  xSemaphoreTake(runtimeConfigMutex, portMAX_DELAY);
  if (!clockConfigRadarAvailable(runtimeConfig)) {
    xSemaphoreGive(runtimeConfigMutex);
    return false;
  }
  runtimeConfig.radarRadiusKm = radiusKm;
  xSemaphoreGive(runtimeConfigMutex);
  // Kopie hodnotou by si na zásobníku loop vzala přes 8 kB z šestnácti;
  // viz loopConfigSnapshot().
  const ClockConfig &config = loopConfigSnapshot();
  radarRadiusApplyPending = false;
  radarRadiusApplyAt = 0;
  displayModeStartedAt = millis();
  radarRotationWaitingForCycle = false;
  if (clockDashboardRadarVisible() || config.automaticRadarRotation) {
    chmiRadarServiceSetActive(clockDashboardRadarVisible(),
                              config.automaticRadarRotation,
                              config.openMeteoLatitude,
                              config.openMeteoLongitude,
                              config.radarRadiusKm,
                              config.radarFrameCount,
                              config.radarMapOpacity,
                              config.radarPauseSeconds,
                              config.radarLegend, config.radarPrecipitation,
                              config.radarSource);
  }
  return true;
}

// Ciferník, radar, zprávy, předpověď a nastavení se střídají na jednom místě.
// Podržení prstu prochází celý tento cyklus, automatická rotace jen jeho
// datovou část; nedostupná obrazovka se přeskočí. Čísla obrazovek odpovídají
// ClockOrderedScreen, takže se jimi dá indexovat pořadí z konfigurace.
constexpr uint8_t ROTATION_SCREEN_CLOCK = CLOCK_SCREEN_CLOCK;
constexpr uint8_t ROTATION_SCREEN_RADAR = CLOCK_SCREEN_RADAR;
constexpr uint8_t ROTATION_SCREEN_RSS = CLOCK_SCREEN_RSS;
constexpr uint8_t ROTATION_SCREEN_FORECAST = CLOCK_SCREEN_FORECAST;
constexpr uint8_t ROTATION_SCREEN_PLANES = CLOCK_SCREEN_PLANES;
constexpr uint8_t ROTATION_SCREEN_AGENDA = CLOCK_SCREEN_AGENDA;
constexpr uint8_t ROTATION_SCREEN_SKY = CLOCK_SCREEN_SKY;
constexpr uint8_t ROTATION_SCREEN_SCHOOL = CLOCK_SCREEN_SCHOOL;
constexpr uint8_t ROTATION_SCREEN_SATELLITES = CLOCK_SCREEN_SATELLITES;
constexpr uint8_t ROTATION_SCREEN_TRAFFIC = CLOCK_SCREEN_TRAFFIC;
constexpr uint8_t ROTATION_SCREEN_CONTROLS = CLOCK_SCREEN_CONTROLS;
constexpr uint8_t ROTATION_SCREEN_FAMILY_NEWS = CLOCK_SCREEN_FAMILY_NEWS;
constexpr uint8_t ROTATION_SCREEN_SETTINGS = CLOCK_SCREEN_ORDER_COUNT;
constexpr uint8_t ROTATION_SCREEN_COUNT = CLOCK_SCREEN_ORDER_COUNT + 1;

// Pořadí obrazovek v cyklu si skládá majitel na webu; nastavení v něm zůstává
// poslední, aby se z něj odcházelo vždycky stejným směrem. Cyklus se proto
// prochází po pozicích, ne po číslech obrazovek.
uint8_t rotationScreenAtPosition(const ClockConfig &config, uint8_t position) {
  if (position >= CLOCK_SCREEN_ORDER_COUNT) return ROTATION_SCREEN_SETTINGS;
  return clockConfigScreenAt(config, position);
}

uint8_t rotationScreenPosition(const ClockConfig &config, uint8_t screen) {
  if (screen == ROTATION_SCREEN_SETTINGS) return CLOCK_SCREEN_ORDER_COUNT;
  return clockConfigScreenPosition(config, screen);
}

uint8_t activeRotationScreen() {
  // Nastavení je překryv nad ostatními stránkami, takže rozhoduje první.
  if (clockDashboardSettingsVisible()) return ROTATION_SCREEN_SETTINGS;
  if (clockDashboardRadarVisible()) return ROTATION_SCREEN_RADAR;
  if (clockDashboardRssVisible()) return ROTATION_SCREEN_RSS;
  if (clockDashboardForecastVisible()) return ROTATION_SCREEN_FORECAST;
  if (clockDashboardPlanesVisible()) return ROTATION_SCREEN_PLANES;
  if (clockDashboardAgendaVisible()) return ROTATION_SCREEN_AGENDA;
  if (clockDashboardSkyVisible()) return ROTATION_SCREEN_SKY;
  if (clockDashboardSchoolVisible()) return ROTATION_SCREEN_SCHOOL;
  if (clockDashboardSatellitesVisible()) return ROTATION_SCREEN_SATELLITES;
  if (clockDashboardTrafficVisible()) return ROTATION_SCREEN_TRAFFIC;
  if (clockDashboardControlsVisible()) return ROTATION_SCREEN_CONTROLS;
  if (clockDashboardFamilyNewsVisible()) return ROTATION_SCREEN_FAMILY_NEWS;
  return ROTATION_SCREEN_CLOCK;
}

void showRotationScreen(uint8_t screen) {
  if (screen == ROTATION_SCREEN_SETTINGS) {
    clockDashboardShowSettings();
    return;
  }
  // Pod otevřeným nastavením se stránka přepnout nedá, nejdřív ho zavřeme.
  clockDashboardCloseSettings();
  switch (screen) {
    case ROTATION_SCREEN_RADAR:
      clockDashboardSetRadarVisible(true);
      break;
    case ROTATION_SCREEN_RSS:
      clockDashboardSetRssVisible(true);
      break;
    case ROTATION_SCREEN_FORECAST:
      clockDashboardSetForecastVisible(true);
      break;
    case ROTATION_SCREEN_PLANES:
      clockDashboardSetPlanesVisible(true);
      break;
    case ROTATION_SCREEN_AGENDA:
      clockDashboardSetAgendaVisible(true);
      break;
    case ROTATION_SCREEN_SKY:
      clockDashboardSetSkyVisible(true);
      break;
    case ROTATION_SCREEN_SCHOOL:
      clockDashboardSetSchoolVisible(true);
      break;
    case ROTATION_SCREEN_SATELLITES:
      clockDashboardSetSatellitesVisible(true);
      break;
    case ROTATION_SCREEN_TRAFFIC:
      clockDashboardSetTrafficVisible(true);
      break;
    case ROTATION_SCREEN_CONTROLS:
      clockDashboardSetControlsVisible(true);
      break;
    case ROTATION_SCREEN_FAMILY_NEWS:
      clockDashboardSetFamilyNewsVisible(true);
      break;
    default:
      // Všechny překryvné stránky se skrývají stejnou cestou zpět na ciferník.
      clockDashboardSetRadarVisible(false);
      clockDashboardSetRssVisible(false);
      clockDashboardSetForecastVisible(false);
      clockDashboardSetPlanesVisible(false);
      clockDashboardSetAgendaVisible(false);
      clockDashboardSetSkyVisible(false);
      clockDashboardSetSchoolVisible(false);
      clockDashboardSetSatellitesVisible(false);
      clockDashboardSetTrafficVisible(false);
      clockDashboardSetControlsVisible(false);
      clockDashboardSetFamilyNewsVisible(false);
      break;
  }
}

// Obrazovka je v cyklu ručního gesta, tedy nastavená a použitelná. Nastavení
// vypnout nejde; jinak by hodiny bez radaru i zpráv neměly cestu k webu.
// Drží upozornění na déšť právě teď radar?
bool rainAlertHolding() {
  return rainAlertHeldUntil != 0 &&
         static_cast<long>(millis() - rainAlertHeldUntil) < 0;
}

bool warningHolding() {
  return warningHeldUntil != 0 &&
         static_cast<long>(millis() - warningHeldUntil) < 0;
}

bool lightningHolding() {
  return lightningHeldUntil != 0 &&
         static_cast<long>(millis() - lightningHeldUntil) < 0;
}

// Drží radar některé upozornění na počasí (déšť, výstraha, blesky)?
bool radarAlertHolding() {
  return rainAlertHolding() || warningHolding() || lightningHolding();
}

bool auroraHolding() {
  return auroraHeldUntil != 0 &&
         static_cast<long>(millis() - auroraHeldUntil) < 0;
}

bool planeNearbyHolding() {
  return planeNearbyHeldUntil != 0 &&
         static_cast<long>(millis() - planeNearbyHeldUntil) < 0;
}

bool familyNewsHolding() {
  return familyNewsHeldUntil != 0 &&
         static_cast<long>(millis() - familyNewsHeldUntil) < 0;
}

// Dotyk během držení novinek: někdo čte, takže se doba počítá znovu.
void extendFamilyNewsHold() {
  if (!familyNewsHolding()) return;
  familyNewsHeldUntil =
      millis() +
      std::max<unsigned long>(1, loopConfigSnapshot().familyNews.holdSeconds) * 1000UL;
  if (familyNewsHeldUntil == 0) familyNewsHeldUntil = 1;
}

// Prst během držení letadla poblíž: kdo sáhne na displej, chce zůstat. Návrat
// se zruší a počítá se to jako ruční přepnutí, takže ani plán hodiny hned
// nestrhne jinam.
void cancelPlaneNearbyHold() {
  if (!planeNearbyHolding()) return;
  planeNearbyHeldUntil = 0;
  // Detail, který ještě čekal na konec mapy, se už neotevře.
  planeRadarServiceEndNearby();
  alertReturnScreen = CLOCK_SCREEN_ORDER_UNUSED;
  alertReturnFrom = ROTATION_SCREEN_RADAR;
  displayModeStartedAt = millis();
  lastManualScreenChangeAt = millis();
}

// Drží teď obrazovku některé upozornění (déšť, výstraha, blesky, polární záře,
// letadlo poblíž, novinky z rodokmenu)?
bool alertHolding() {
  return radarAlertHolding() || auroraHolding() || planeNearbyHolding() ||
         familyNewsHolding();
}

// Obrazovka, kterou něco drží, nebo CLOCK_SCREEN_ORDER_UNUSED. Upozornění na
// déšť přebíjí okno plánu: trvá jen pár minut a pak obrazovku zase pustí.
uint8_t heldScreen() {
  if (radarAlertHolding()) return static_cast<uint8_t>(CLOCK_SCREEN_RADAR);
  if (planeNearbyHolding()) return static_cast<uint8_t>(CLOCK_SCREEN_PLANES);
  if (familyNewsHolding()) return static_cast<uint8_t>(CLOCK_SCREEN_FAMILY_NEWS);
  if (auroraHolding()) return static_cast<uint8_t>(CLOCK_SCREEN_SATELLITES);
  return scheduleHeldScreen;
}

bool rotationScreenAvailable(const ClockConfig &config, uint8_t screen) {
  switch (screen) {
    case ROTATION_SCREEN_RADAR: return clockConfigRadarAvailable(config);
    case ROTATION_SCREEN_RSS: return clockConfigRssAvailable(config);
    case ROTATION_SCREEN_FORECAST:
      return clockConfigForecastAvailable(config);
    case ROTATION_SCREEN_PLANES:
      return clockConfigPlanesAvailable(config);
    case ROTATION_SCREEN_AGENDA:
      return clockConfigAgendaAvailable(config);
    case ROTATION_SCREEN_SKY:
      // 7" samostatnou obrazovku Slunce a Měsíc nemá (údaje jsou u družic);
      // bez téhle výjimky by podržení prstu skočilo na hodiny.
      return BOARD_PROFILE.skyScreen && clockConfigSkyAvailable(config);
    case ROTATION_SCREEN_SCHOOL:
      return clockConfigSchoolAvailable(config);
    case ROTATION_SCREEN_SATELLITES:
      return clockConfigSatellitesAvailable(config);
    case ROTATION_SCREEN_TRAFFIC:
      return clockConfigTrafficAvailable(config);
    case ROTATION_SCREEN_CONTROLS:
      return clockConfigControlsAvailable(config);
    case ROTATION_SCREEN_FAMILY_NEWS:
      return clockConfigFamilyNewsAvailable(config);
    default: return true;
  }
}

// Obrazovka se navíc účastní automatické rotace. Nastavení do ní nepatří:
// rozečtenou stránku nesmí čas odklikat pryč.
bool rotationScreenEnabled(const ClockConfig &config, uint8_t screen) {
  switch (screen) {
    case ROTATION_SCREEN_RADAR:
      return clockConfigRadarAvailable(config) && config.automaticRadarRotation;
    case ROTATION_SCREEN_RSS:
      return clockConfigRssAvailable(config) && config.rss.automaticRotation;
    case ROTATION_SCREEN_FORECAST:
      return clockConfigForecastAvailable(config) &&
             config.forecast.automaticRotation;
    case ROTATION_SCREEN_PLANES:
      return clockConfigPlanesAvailable(config) &&
             config.planes.automaticRotation;
    case ROTATION_SCREEN_AGENDA:
      return clockConfigAgendaAvailable(config) &&
             config.agenda.automaticRotation;
    case ROTATION_SCREEN_SKY:
      return BOARD_PROFILE.skyScreen && clockConfigSkyAvailable(config) &&
             config.sky.automaticRotation;
    case ROTATION_SCREEN_SCHOOL:
      return clockConfigSchoolAvailable(config) &&
             config.school.automaticRotation;
    case ROTATION_SCREEN_SATELLITES:
      return clockConfigSatellitesAvailable(config) &&
             config.satellites.automaticRotation;
    case ROTATION_SCREEN_TRAFFIC:
      return clockConfigTrafficAvailable(config) &&
             config.traffic.automaticRotation;
    case ROTATION_SCREEN_CONTROLS:
      return clockConfigControlsAvailable(config) &&
             config.controls.automaticRotation;
    case ROTATION_SCREEN_FAMILY_NEWS:
      return clockConfigFamilyNewsAvailable(config) &&
             config.familyNews.automaticRotation;
    case ROTATION_SCREEN_SETTINGS:
      return false;
    default: return true;
  }
}

// Automatická rotace nesmí obrazovku otevřít, dokud nemá co ukázat. Ruční
// gesto zůstává neblokované a přepne kdykoliv.
bool rotationScreenReady(const ClockConfig &config, uint8_t screen) {
  if (screen == ROTATION_SCREEN_RADAR) {
    ChmiRadarSnapshot snapshot;
    chmiRadarServiceSnapshot(snapshot);
    if (!snapshot.ready || snapshot.loading ||
        snapshot.fullPreparationInProgress)
      return false;
    if (snapshot.mapOnly) return true;
    // RainViewer nabídne jen tolik snímků, kolik jich zrovna má - bývá jich
    // kolem třinácti. Trvat na přesném počtu by radar do rotace nikdy nepustil.
    if (snapshot.rainViewerSource) return snapshot.animationFrameCount > 0;
    return snapshot.animationFrameCount == config.radarFrameCount;
  }
  if (screen == ROTATION_SCREEN_RSS) {
    RssStatus status;
    // Zamčená mezipaměť neznamená prázdný kanál; rotace to zkusí za chvíli
    // znovu, místo aby obrazovku přeskočila jako nepřipravenou.
    if (!rssServiceStatus(status)) return false;
    return status.ready && status.count > 0;
  }
  if (screen == ROTATION_SCREEN_FORECAST) {
    WeatherForecastStatus status;
    weatherForecastServiceStatus(status);
    return status.ready && status.hourCount > 0;
  }
  if (screen == ROTATION_SCREEN_AGENDA) {
    AgendaStatus status;
    // Zamčená mezipaměť neznamená prázdnou agendu; rotace to zkusí za chvíli
    // znovu, místo aby obrazovku přeskočila jako nepřipravenou.
    if (!agendaServiceStatus(status)) return false;
    // Prázdný den je platný výsledek, ale rotovat na obrazovku, která řekne
    // jen "nic nemáš", nemá cenu - ruční gesto na ni pustí pořád.
    return status.ready && status.count > 0;
  }
  if (screen == ROTATION_SCREEN_SCHOOL) {
    SchoolStatus status;
    // Zamčená mezipaměť neznamená prázdný rozvrh; zkusí se za chvíli znovu.
    if (!schoolServiceStatus(status)) return false;
    // O prázdninách bez úkolů a obědů by obrazovka řekla jen "žádné
    // vyučování"; ruční gesto na ni pustí pořád.
    return status.ready && (status.lessonCount > 0 || status.homeworkCount > 0 ||
                            status.mealCount > 0);
  }
  if (screen == ROTATION_SCREEN_SATELLITES) {
    // Dráhy z řídkého stahování na pozadí musí pokrývat tuhle chvíli; prázdná
    // obloha nad nastavenou výškou je přitom platný stav.
    return satelliteServiceHasCurrentData();
  }
  if (screen == ROTATION_SCREEN_TRAFFIC) {
    // Mapa se po otevření nakreslí hned z dat v paměti; stačí, že nějaká jsou.
    return trafficServiceHasData();
  }
  if (screen == ROTATION_SCREEN_FAMILY_NEWS)
    return clockDashboardFamilyNewsHasRows();
  if (screen == ROTATION_SCREEN_PLANES) {
    // Prázdná obloha je platný stav, takže se čeká jen na první vykreslený
    // snímek - ne na to, až nějaké letadlo přiletí. Snímek samotný tu být
    // nemusí: schovaná obrazovka ho mohla přenechat družicím (SharedFrames)
    // a po otevření se nakreslí hned.
    PlaneRadarSnapshot snapshot;
    planeRadarServiceSnapshot(snapshot);
    return snapshot.ready;
  }
  return true;
}

unsigned long rotationDurationMs(const ClockConfig &config, uint8_t screen) {
  switch (screen) {
    case ROTATION_SCREEN_RADAR:
      return static_cast<unsigned long>(config.radarDisplaySeconds) * 1000UL;
    case ROTATION_SCREEN_RSS:
      return static_cast<unsigned long>(config.rss.displaySeconds) * 1000UL;
    case ROTATION_SCREEN_FORECAST:
      return static_cast<unsigned long>(config.forecast.displaySeconds) *
             1000UL;
    case ROTATION_SCREEN_PLANES:
      return static_cast<unsigned long>(config.planes.displaySeconds) * 1000UL;
    case ROTATION_SCREEN_AGENDA:
      return static_cast<unsigned long>(config.agenda.displaySeconds) * 1000UL;
    case ROTATION_SCREEN_SKY:
      return static_cast<unsigned long>(config.sky.displaySeconds) * 1000UL;
    case ROTATION_SCREEN_SCHOOL:
      return static_cast<unsigned long>(config.school.displaySeconds) * 1000UL;
    case ROTATION_SCREEN_SATELLITES:
      return static_cast<unsigned long>(config.satellites.displaySeconds) *
             1000UL;
    case ROTATION_SCREEN_TRAFFIC:
      return static_cast<unsigned long>(config.traffic.displaySeconds) * 1000UL;
    case ROTATION_SCREEN_CONTROLS:
      return static_cast<unsigned long>(config.controls.displaySeconds) * 1000UL;
    case ROTATION_SCREEN_FAMILY_NEWS:
      return static_cast<unsigned long>(config.familyNews.displaySeconds) *
             1000UL;
    default:
      return static_cast<unsigned long>(config.clockDisplaySeconds) * 1000UL;
  }
}

void maintainAutomaticScreenRotation() {
  const ClockConfig &config = loopConfigSnapshot();
  const bool anyRotation =
      rotationScreenEnabled(config, ROTATION_SCREEN_RADAR) ||
      rotationScreenEnabled(config, ROTATION_SCREEN_RSS) ||
      rotationScreenEnabled(config, ROTATION_SCREEN_FORECAST) ||
      rotationScreenEnabled(config, ROTATION_SCREEN_PLANES) ||
      rotationScreenEnabled(config, ROTATION_SCREEN_AGENDA) ||
      rotationScreenEnabled(config, ROTATION_SCREEN_SKY) ||
      rotationScreenEnabled(config, ROTATION_SCREEN_SCHOOL) ||
      rotationScreenEnabled(config, ROTATION_SCREEN_SATELLITES) ||
      rotationScreenEnabled(config, ROTATION_SCREEN_TRAFFIC) ||
      rotationScreenEnabled(config, ROTATION_SCREEN_CONTROLS) ||
      rotationScreenEnabled(config, ROTATION_SCREEN_FAMILY_NEWS);
  // Okno plánu i upozornění na déšť drží svou obrazovku; střídání se rozběhne
  // až po nich. Stejně tak rozečtený detail zprávy.
  const bool allowed = anyRotation && WiFi.status() == WL_CONNECTED &&
                       timeWasSynchronized && !displayForcedOff &&
                       clockDashboardAutomaticRotationAllowed() &&
                       !clockDashboardRssDetailOpen() &&
                       !clockDashboardFamilyNewsDetailOpen() &&
                       heldScreen() == CLOCK_SCREEN_ORDER_UNUSED;
  if (!allowed) {
    automaticRotationPaused = true;
    radarRotationWaitingForCycle = false;
    return;
  }
  const unsigned long now = millis();
  if (automaticRotationPaused) {
    automaticRotationPaused = false;
    displayModeStartedAt = now;
    radarRotationWaitingForCycle = false;
    return;
  }
  const uint8_t current = activeRotationScreen();
  // Obrazovka mimo střídání sama nezmizí. Bez toho by ručně otevřený radar
  // zavřela zapnutá rotace zpráv a naopak, přestože je jeho vlastní rotace
  // vypnutá.
  if (!rotationScreenEnabled(config, current)) return;
  if (now - displayModeStartedAt < rotationDurationMs(config, current)) return;

  if (current == ROTATION_SCREEN_RADAR) {
    ChmiRadarSnapshot snapshot;
    chmiRadarServiceSnapshot(snapshot);
    const bool staticRadarReady =
        snapshot.ready && snapshot.animationFrameCount <= 1;
    if (!staticRadarReady) {
      if (!radarRotationWaitingForCycle) {
        // Nastavený čas je pouze minimum. Od této chvíle čekáme na dokončení
        // právě rozběhnutého cyklu včetně koncové pauzy.
        radarRotationWaitingForCycle = true;
        radarRotationCycleAtTimeout = snapshot.completedAnimationCycles;
        return;
      }
      if (snapshot.completedAnimationCycles == radarRotationCycleAtTimeout)
        return;
    }
  }

  const uint8_t currentPosition = rotationScreenPosition(config, current);
  for (uint8_t step = 1; step < ROTATION_SCREEN_COUNT; ++step) {
    const uint8_t candidate = rotationScreenAtPosition(
        config,
        static_cast<uint8_t>((currentPosition + step) % ROTATION_SCREEN_COUNT));
    if (!rotationScreenEnabled(config, candidate)) continue;
    if (!rotationScreenReady(config, candidate)) continue;
    radarRotationWaitingForCycle = false;
    showRotationScreen(candidate);
    displayModeStartedAt = millis();
    return;
  }
  // Žádná další obrazovka není připravená; zkusíme to v dalším průchodu.
}

bool showScreenFromWeb(uint8_t screen);

// --- Notifikace z ovládacího API ---------------------------------------------
// Pípnutí: kulatý 2,1" má bzučák na EXIO8 expandéru TCA9554 (stejně jako
// v upstreamu). I2C sběrnici používá jinak jen dotyk z lv_timer_handler, tedy
// taky z hlavní smyčky, takže se sběrnice nemusí zamykat. 7" bzučák nemá.
#if HODINY_BOARD_LCD21
bool buzzerOn = false;
unsigned long buzzerOffAt = 0;

void setBuzzer(bool on) {
  Set_EXIO(EXIO_PIN8, on ? High : Low);
  buzzerOn = on;
}

// 0 zastaví případné předchozí pípnutí.
void startBeep(uint16_t milliseconds) {
  if (milliseconds == 0) {
    if (buzzerOn) setBuzzer(false);
    return;
  }
  setBuzzer(true);
  buzzerOffAt = millis() + milliseconds;
}

void maintainBuzzer() {
  if (buzzerOn && static_cast<long>(millis() - buzzerOffAt) >= 0)
    setBuzzer(false);
}
#else
void maintainBuzzer() {}
#endif

// Nová notifikace nahradí předchozí i její pípnutí. Pípá jednou při přijetí,
// nezávisle na době zobrazení a na zavření klepnutím.
bool showNotificationFromWeb(const DisplayNotification &notification,
                             bool &beeped) {
  beeped = false;
  if (!clockDashboardShowNotification(notification)) return false;
#if HODINY_BOARD_LCD21
  startBeep(notification.beepMs);
  beeped = notification.beepMs > 0;
#endif
  return true;
}

bool dismissNotificationFromWeb() {
#if HODINY_BOARD_LCD21
  startBeep(0);
#endif
  return clockDashboardHideNotification();
}

void dismissFamilyNews();

// Klepnutí v souřadnicích jeviště, od prstu i z USB příkazu TAP.
void handleShortTap(int16_t x, int16_t y) {
  if (familyNewsHolding() && clockDashboardFamilyNewsOkTap(x, y)) {
    dismissFamilyNews();
    return;
  }
  extendFamilyNewsHold();
#if HODINY_BOARD_LCD7
  // Tečka vpravo nahoře přepne rovnou na svou obrazovku; počítá se jako
  // ruční přepnutí, stejně jako z webu.
  uint8_t dotScreen = UINT8_MAX;
  if (clockDashboardLcd7PageDotTap(x, y, dotScreen)) {
    if (dotScreen != UINT8_MAX && dotScreen != activeRotationScreen())
      showScreenFromWeb(dotScreen);
    return;
  }
#else
  // Na kulatém totéž s tečkami nahoře na kruhu.
  uint8_t dotScreen = UINT8_MAX;
  if (clockDashboardPageDotTap(x, y, dotScreen)) {
    if (dotScreen != UINT8_MAX && dotScreen != activeRotationScreen())
      showScreenFromWeb(dotScreen);
    return;
  }
#endif
  clockDashboardHandleSingleTap(x, y);
}

void maintainDisplayGestures() {
  // Notifikace bere všechna gesta: jakékoli klepnutí, podržení nebo tažení ji
  // zavře a pod ní se nic nepřepne.
  if (clockDashboardNotificationVisible()) {
    int16_t tapX = 0;
    int16_t tapY = 0;
    bool touched = displayDriverTakeScreenHold() != 0;
    touched = displayDriverTakeRangeSwipe() != 0 || touched;
    touched = displayDriverTakeShortTap(tapX, tapY) || touched;
    touched = displayDriverTakeDoubleTap() || touched;
    if (touched) {
      clockDashboardHideNotification();
      cancelPlaneNearbyHold();
    }
    return;
  }
  const ClockConfig &config = loopConfigSnapshot();
  const bool radarAvailable = clockConfigRadarAvailable(config);
  // Podržení prstu prochází cyklus obrazovek. Vlevo od svislé osy zpět,
  // vpravo vpřed; nastavení je v cyklu poslední a odchází se z něj stejně.
  const int8_t holdDirection = displayDriverTakeScreenHold();
  if (holdDirection != 0) cancelPlaneNearbyHold();
  if (holdDirection != 0 && clockDashboardManualScreenChangeAllowed()) {
    const uint8_t current =
        rotationScreenPosition(config, activeRotationScreen());
    for (uint8_t step = 1; step < ROTATION_SCREEN_COUNT; ++step) {
      const uint8_t candidate = rotationScreenAtPosition(
          config, static_cast<uint8_t>(
                      (current + ROTATION_SCREEN_COUNT + holdDirection * step) %
                      ROTATION_SCREEN_COUNT));
      if (!rotationScreenAvailable(config, candidate)) continue;
      showRotationScreen(candidate);
      displayModeStartedAt = millis();
      radarRotationWaitingForCycle = false;
      lastManualScreenChangeAt = millis();
      break;
    }
  }
  const int8_t rangeSwipeDirection = displayDriverTakeRangeSwipe();
  if (rangeSwipeDirection != 0) {
    cancelPlaneNearbyHold();
    extendFamilyNewsHold();
  }
  if (rangeSwipeDirection != 0 && clockDashboardAutomaticRotationAllowed()) {
#if HODINY_BOARD_LCD7
    const bool lcd7Swipe = clockDashboardLcd7Swipe(rangeSwipeDirection);
#else
    constexpr bool lcd7Swipe = false;
#endif
    if (lcd7Swipe) {
      displayModeStartedAt = millis();
    } else if (clockDashboardSwipeValues() || clockDashboardSwipeSchool() ||
        clockDashboardSwipeRss() ||
        clockDashboardSwipeForecast(rangeSwipeDirection)) {
      displayModeStartedAt = millis();
    } else if (clockDashboardSwipeFamilyNews(rangeSwipeDirection)) {
      displayModeStartedAt = millis();
    } else if (clockDashboardSwipeTraffic(rangeSwipeDirection)) {
      // Stránku přepíná obrazovka sama; služba kreslí mapu dál.
      displayModeStartedAt = millis();
    } else if (clockDashboardSwipeSatellites()) {
      // Služba musí vědět, kterou stránku kreslit.
      applySatellitesState(config);
      displayedSatellitesGeneration = UINT32_MAX;
      displayModeStartedAt = millis();
    } else if (radarAvailable && clockDashboardRadarVisible()) {
      handleRadarRangeChange(rangeSwipeDirection);
    } else if (clockDashboardPlanesVisible()) {
      planeRadarServiceChangeRange(rangeSwipeDirection);
      // Dosah si zvolil prst; po odchodu se nevrací ten před letadlem poblíž.
      planeNearbySavedRange = UINT8_MAX;
      displayModeStartedAt = millis();
    }
  }
  int16_t tapX = 0;
  int16_t tapY = 0;
  // Jedno klepnutí vybírá letadlo na radaru nebo zavírá jeho detail a na
  // zprávách otevírá detail zprávy; jinde nedělá nic. Denní režim přepíná až dvojklepnutí, protože jedno klepnutí se
  // pletlo s podržením prstu a místo obrazovky přepínalo den a noc.
  if (displayDriverTakeShortTap(tapX, tapY)) {
    cancelPlaneNearbyHold();
    handleShortTap(tapX, tapY);
  }
  if (displayDriverTakeDoubleTap()) {
    cancelPlaneNearbyHold();
    clockDashboardHandleDoubleTap();
  }
  clockDashboardMaintainRssDetail();
}

// Přepne na obrazovku, pokud je zapnutá. Nastavení na displeji zavře; když
// běží aktualizace firmwaru, nepřepne nic.
bool switchToScreen(const ClockConfig &config, uint8_t screen) {
  if (screen >= CLOCK_SCREEN_ORDER_COUNT ||
      !rotationScreenAvailable(config, screen) ||
      !clockDashboardManualScreenChangeAllowed())
    return false;
  showRotationScreen(screen);
  displayModeStartedAt = millis();
  radarRotationWaitingForCycle = false;
  return true;
}

// Přepnutí z webu nebo z ovládacího API se počítá jako ruční: plán se k své
// obrazovce vrátí za pět minut, stejně jako po přetažení prstem.
bool showScreenFromWeb(uint8_t screen) {
  if (!switchToScreen(loopConfigSnapshot(), screen)) return false;
  lastManualScreenChangeAt = millis();
  return true;
}

uint8_t currentScreenForWeb() {
  const uint8_t screen = activeRotationScreen();
  return screen == ROTATION_SCREEN_SETTINGS ? CLOCK_SCREEN_ORDER_COUNT : screen;
}

constexpr unsigned long SCHEDULE_CHECK_MS = 30UL * 1000UL;
constexpr unsigned long SCHEDULE_RETURN_MS = 5UL * 60UL * 1000UL;

// Výchozí obrazovka po startu a plán obrazovek. Plán se počítá z času
// a polohy, takže se po restartu uprostřed okna chytí sám; kontroluje se
// jednou za půl minuty a hned po změně nastavení.
void maintainScreenSchedule() {
  const ClockConfig &config = loopConfigSnapshot();
  const unsigned long now = millis();
  if (!startupScreenShown) {
    // Hned po startu, ještě bez času ze sítě: plán se chytí, jakmile čas
    // dorazí, a výchozí obrazovku případně vystřídá.
    startupScreenShown = true;
    const uint8_t startup = config.screenSchedule.startupScreen;
    if (startup != CLOCK_SCREEN_CLOCK) switchToScreen(config, startup);
  }
  if (!timeWasSynchronized) return;

  if (scheduleCheckPending || now - scheduleCheckedAt >= SCHEDULE_CHECK_MS) {
    scheduleCheckPending = false;
    scheduleCheckedAt = now;
    const int rule = screenScheduleActiveRule(
        config.screenSchedule, static_cast<int64_t>(time(nullptr)),
        config.openMeteoLatitude, config.openMeteoLongitude);
    uint8_t screen = rule >= 0 ? config.screenSchedule.rules[rule].screen
                               : CLOCK_SCREEN_ORDER_UNUSED;
    // Pravidlo pro vypnutou obrazovku nic nedrží, jinak by stálo i střídání.
    if (screen != CLOCK_SCREEN_ORDER_UNUSED &&
        !rotationScreenAvailable(config, screen))
      screen = CLOCK_SCREEN_ORDER_UNUSED;
    if (screen != scheduleHeldScreen) {
      const bool ended = scheduleHeldScreen != CLOCK_SCREEN_ORDER_UNUSED &&
                         screen == CLOCK_SCREEN_ORDER_UNUSED;
      scheduleHeldScreen = screen;
      if (!clockDashboardSettingsVisible()) {
        if (screen != CLOCK_SCREEN_ORDER_UNUSED) {
          switchToScreen(config, screen);
        } else if (ended) {
          // Konec okna vrací výchozí obrazovku a střídání jede od ní dál.
          if (!switchToScreen(config, config.screenSchedule.startupScreen))
            switchToScreen(config, CLOCK_SCREEN_CLOCK);
        }
      }
    }
  }

  // Ručně odbočené hodiny se k obrazovce plánu vrátí po pěti minutách.
  // Otevřené nastavení na displeji se nezavírá: kdo v něm je, něco dělá.
  // Dokud drží upozornění na déšť, plán svou obrazovku nevynucuje - jinak by
  // se ty dvě přetahovaly o displej každou půlminutu.
  if (scheduleHeldScreen != CLOCK_SCREEN_ORDER_UNUSED && !alertHolding() &&
      !clockDashboardSettingsVisible() &&
      activeRotationScreen() != scheduleHeldScreen &&
      now - lastManualScreenChangeAt >= SCHEDULE_RETURN_MS) {
    switchToScreen(config, scheduleHeldScreen);
  }
}

constexpr unsigned long RAIN_ALERT_CHECK_MS = 10UL * 1000UL;

// Zapamatuje si, odkud upozornění přepíná na radar. Když už radar drží jiné
// upozornění, platí obrazovka z prvního; z radaru samotného se nevrací nikam.
void rememberAlertReturnScreen() {
  // Radar má před letadlem poblíž přednost: držení letadla končí bez návratu
  // a radar se pak vrátí tam, odkud letadlo přišlo, ne na letadla.
  if (planeNearbyHolding()) {
    planeNearbyHeldUntil = 0;
    planeRadarServiceEndNearby();
    alertReturnFrom = ROTATION_SCREEN_RADAR;
    return;
  }
  // Totéž s novinkami z rodokmenu. Nezapíšou se jako ukázané, takže se po
  // upozornění otevřou znovu.
  if (familyNewsHolding()) {
    familyNewsHeldUntil = 0;
    familyNewsHeldSeen = 0;
    alertReturnFrom = ROTATION_SCREEN_RADAR;
    return;
  }
  if (radarAlertHolding()) return;
  alertReturnFrom = ROTATION_SCREEN_RADAR;
  const uint8_t current = activeRotationScreen();
  alertReturnScreen =
      current == ROTATION_SCREEN_RADAR || current == ROTATION_SCREEN_SETTINGS
          ? CLOCK_SCREEN_ORDER_UNUSED
          : current;
}

// Držení upozornění skončilo. Když je radar pořád na displeji a v nastaveném
// širokém okolí prší nebo podle předpovědi bude - nebo pořád blýská v okruhu
// výstrahy, přepínají-li blesky -, držení se prodlouží a za chvíli se posoudí
// znovu. Jinak radar pustí a smyčka hodiny vrátí tam, odkud přišly
// (maintainAlertReturn).
void endAlertHold(const ClockConfig &config, unsigned long &heldUntil,
                  unsigned long now) {
  if (activeRotationScreen() == ROTATION_SCREEN_RADAR) {
    bool keep = config.radarAlerts.lightningSwitch && lightningNearNow;
    if (!keep && config.radarAlerts.keepWhileRainKm > 0 &&
        config.rainAlert.enabled) {
      RainAlertStatus status;
      rainAlertServiceStatus(status);
      keep = status.ready && rainForecastWideRain(status.forecast,
                                                  config.rainAlert.minimumDbz);
    }
    if (keep) {
      heldUntil = now + ALERT_RAIN_RECHECK_MS;
      return;
    }
  }
  heldUntil = 0;
  displayModeStartedAt = now;
  scheduleCheckPending = true;
  alertReturnPending = true;
}

// Návrat po upozornění, až radar nedrží nic. Okno plánu má přednost: začalo-li
// mezitím nebo trvá, patří displej jemu. Když radar mezitím vystřídalo něco
// jiného - plán, gesto, web -, zůstane to, co je na displeji.
void maintainAlertReturn() {
  if (!alertReturnPending || alertHolding()) return;
  alertReturnPending = false;
  const uint8_t from = alertReturnFrom;
  alertReturnFrom = ROTATION_SCREEN_RADAR;
  // Vypnutý návrat: radar zůstane, dokud ho nevystřídá střídání nebo plán.
  // Letadlo poblíž se vrací vždycky - drží jen pár vteřin.
  if (from == ROTATION_SCREEN_RADAR &&
      !loopConfigSnapshot().radarAlerts.returnToPrevious) {
    alertReturnScreen = CLOCK_SCREEN_ORDER_UNUSED;
    return;
  }
  const uint8_t target = scheduleHeldScreen != CLOCK_SCREEN_ORDER_UNUSED
                             ? scheduleHeldScreen
                             : alertReturnScreen;
  alertReturnScreen = CLOCK_SCREEN_ORDER_UNUSED;
  if (target == CLOCK_SCREEN_ORDER_UNUSED || target == from ||
      clockDashboardSettingsVisible() || activeRotationScreen() != from)
    return;
  switchToScreen(loopConfigSnapshot(), target);
}

// Upozornění na déšť: když se do nastaveného horizontu blíží srážky, přepne se
// na radar a chvíli se na něm podrží. Předpověď vozí vlastní server, rozhodnutí
// padá tady - stejně jako u blesků, kde server vozí údery a poplach vyhlašuje
// ciferník.
void maintainRainAlert() {
  const ClockConfig &config = loopConfigSnapshot();
  const unsigned long now = millis();
  const bool enabled =
      config.rainAlert.enabled && clockConfigRadarAvailable(config);

  if (!enabled) {
    if (rainAlertHeldUntil != 0) {
      rainAlertHeldUntil = 0;
      clockDashboardSetRainAlertNote("");
      scheduleCheckPending = true;
    }
    return;
  }

  // Konec držení: "Déšť za 10 min" už neplatí, i když radar zůstane kvůli
  // dešti v okolí.
  if (rainAlertHeldUntil != 0 &&
      static_cast<long>(now - rainAlertHeldUntil) >= 0) {
    clockDashboardSetRainAlertNote("");
    endAlertHold(config, rainAlertHeldUntil, now);
  }

  if (now - rainAlertCheckedAt < RAIN_ALERT_CHECK_MS) return;
  rainAlertCheckedAt = now;

  RainAlertStatus status;
  rainAlertServiceStatus(status);
  // Bez čerstvé předpovědi se nevyhlašuje nic. Stará by přepnula na déšť,
  // který už dávno přešel.
  if (!status.ready) return;

  RainAlertDecision decision;
  if (!rainAlertEvaluate(status.forecast, config.rainAlert.minimumDbz,
                         config.rainAlert.horizonMinutes, decision))
    return;

  // Prodleva mezi dvěma spuštěními, aby jedna fronta nepřepínala pořád dokola.
  if (rainAlertEverRaised &&
      now - rainAlertRaisedAt <
          static_cast<unsigned long>(config.rainAlert.cooldownMinutes) * 60000UL)
    return;
  // V noci se nepřepíná, když si to majitel přeje. Noční režim je tu měřítkem:
  // je to tentýž přepínač, podle kterého displej ztmavne.
  if (config.rainAlert.quietAtNight && clockDashboardNightModeEnabled()) return;
  // Otevřené nastavení na displeji se nezavírá: kdo v něm je, něco dělá.
  if (clockDashboardSettingsVisible()) return;
  rememberAlertReturnScreen();
  if (!switchToScreen(config, CLOCK_SCREEN_RADAR)) return;

  rainAlertHeldUntil =
      now + static_cast<unsigned long>(config.rainAlert.holdMinutes) * 60000UL;
  rainAlertRaisedAt = now;
  rainAlertEverRaised = true;
  char note[24];
  snprintf(note, sizeof(note),
           config.language == CLOCK_LANGUAGE_ENGLISH ? "Rain in %u min"
                                                     : "Déšť za %u min",
           static_cast<unsigned>(decision.minutesAway));
  clockDashboardSetRainAlertNote(note);
}

constexpr unsigned long WARNING_CHECK_MS = 10UL * 1000UL;

// Výstrahy ČHMÚ: řádek na meteoradaru s tou nejvážnější a u vážných jednou
// přepnutí na radar. Výstrahy vozí vlastní server, rozhodnutí padá tady -
// stejně jako u deště.
void maintainWeatherWarnings() {
  const ClockConfig &config = loopConfigSnapshot();
  const unsigned long now = millis();
  const bool enabled = clockConfigWarningsAvailable(config);
  if (!enabled) {
    clockDashboardSetRadarWarning("", "", 0);
    warningAlertedCount = 0;
    if (warningHeldUntil != 0) {
      warningHeldUntil = 0;
      scheduleCheckPending = true;
    }
    return;
  }

  // Konec držení, stejně jako u deště.
  if (warningHeldUntil != 0 &&
      static_cast<long>(now - warningHeldUntil) >= 0) {
    endAlertHold(config, warningHeldUntil, now);
  }

  if (now - warningCheckedAt < WARNING_CHECK_MS) return;
  warningCheckedAt = now;

  // Stav služby nese seznam výstrah (kolem 700 bajtů); leží v PSRAM.
  static WeatherWarningStatus *status = nullptr;
  if (status == nullptr) {
    void *memory = heap_caps_calloc(1, sizeof(WeatherWarningStatus),
                                    MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (memory == nullptr) return;
    status = new (memory) WeatherWarningStatus();
  }
  weatherWarningServiceStatus(*status);
  const time_t wallClock = time(nullptr);
  // Bez čerstvých dat nebo přesného času se neukazuje nic: stará výstraha
  // by mohla hlásit něco, co už skončilo.
  if (!status->ready || wallClock < 1700000000) {
    clockDashboardSetRadarWarning("", "", 0);
    return;
  }
  const WeatherWarningFeed &feed = status->feed;
  const int64_t epoch = static_cast<int64_t>(wallClock);
  const bool english = config.language == CLOCK_LANGUAGE_ENGLISH;

  uint8_t others = 0;
  const WeatherWarning *top =
      weatherWarningsTop(feed, config.warnings.minimumLevel, epoch, others);
  if (top == nullptr) {
    clockDashboardSetRadarWarning("", "", 0);
  } else {
    char tail[48];
    weatherWarningBannerTail(*top, others, epoch, english, tail, sizeof(tail));
    clockDashboardSetRadarWarning(top->event, tail, top->level);
  }

  // Výstrahy, které server už neposílá, se zapomenou: kdyby se vrátily,
  // hodiny na ně upozorní znovu.
  size_t kept = 0;
  for (size_t index = 0; index < warningAlertedCount; ++index) {
    bool present = false;
    for (size_t item = 0; item < feed.count && !present; ++item)
      present = strcmp(feed.items[item].id, warningAlerted[index]) == 0;
    if (!present) continue;
    if (kept != index)
      strlcpy(warningAlerted[kept], warningAlerted[index],
              sizeof(warningAlerted[kept]));
    ++kept;
  }
  warningAlertedCount = kept;

  const WeatherWarning *announce = weatherWarningsToAnnounce(
      feed, config.warnings.switchLevel, epoch, warningAlerted,
      warningAlertedCount);
  if (announce == nullptr) return;
  // V noci se nepřepíná, když si to majitel přeje; výstraha počká na ráno,
  // pokud ještě bude platit. Otevřené nastavení se nezavírá.
  if (config.warnings.quietAtNight && clockDashboardNightModeEnabled()) return;
  if (clockDashboardSettingsVisible()) return;
  rememberAlertReturnScreen();
  if (!switchToScreen(config, CLOCK_SCREEN_RADAR)) return;

  if (warningAlertedCount < WARNING_ALERTED_CAPACITY) {
    strlcpy(warningAlerted[warningAlertedCount], announce->id,
            sizeof(warningAlerted[warningAlertedCount]));
    ++warningAlertedCount;
  }
  // Výstraha přebíjí oblohu: polární záře počká.
  auroraHeldUntil = 0;
  warningHeldUntil =
      now + static_cast<unsigned long>(config.warnings.holdMinutes) * 60000UL;
}

constexpr unsigned long AURORA_CHECK_MS = 30UL * 1000UL;

// Polární záře: když index Kp dosáhne prahu a je tma, otevře se noční obloha
// a chvíli se na ní podrží. Kp vozí server družic, rozhodnutí padá tady.
void maintainAuroraAlert() {
  const ClockConfig &config = loopConfigSnapshot();
  const unsigned long now = millis();
  const bool enabled =
      clockConfigNightSkyAvailable(config) && config.nightSky.auroraAlert;
  if (!enabled) {
    if (auroraHeldUntil != 0) {
      auroraHeldUntil = 0;
      scheduleCheckPending = true;
    }
    return;
  }
  if (auroraHeldUntil != 0 && static_cast<long>(now - auroraHeldUntil) >= 0) {
    auroraHeldUntil = 0;
    displayModeStartedAt = now;
    scheduleCheckPending = true;
  }

  if (now - auroraCheckedAt < AURORA_CHECK_MS) return;
  auroraCheckedAt = now;

  float kp = 0.0f;
  if (!satelliteServiceAuroraKp(kp)) return;
  if (kp < config.nightSky.auroraKp) return;
  // Za světla polární záři nikdo neuvidí. Slunce se počítá přímo v hodinách.
  const time_t wallClock = time(nullptr);
  if (wallClock < 1700000000) return;
  if (astronomyAltitudeDeg(AstronomyBody::Sun, static_cast<int64_t>(wallClock),
                           config.openMeteoLatitude,
                           config.openMeteoLongitude) >
      ASTRONOMY_CIVIL_TWILIGHT_DEG)
    return;
  // Bouře trvá hodiny; prodleva brání tomu, aby obloha skákala celou noc.
  if (auroraEverRaised &&
      now - auroraRaisedAt <
          static_cast<unsigned long>(config.nightSky.cooldownMinutes) * 60000UL)
    return;
  // Déšť, výstraha a blesky mají přednost; obloha počká, až radar pustí.
  // Stejně tak počká na konec krátkého držení letadla poblíž a novinek.
  if (radarAlertHolding() || planeNearbyHolding() || familyNewsHolding()) return;
  if (clockDashboardSettingsVisible()) return;
  if (!switchToScreen(config, CLOCK_SCREEN_SATELLITES)) return;
  clockDashboardSetSatellitesSkyPage(true);
  applySatellitesState(config);
  displayedSatellitesGeneration = UINT32_MAX;

  auroraHeldUntil =
      now + static_cast<unsigned long>(config.nightSky.holdMinutes) * 60000UL;
  auroraRaisedAt = now;
  auroraEverRaised = true;
}

void pushRssItemToDashboard(size_t index, const RssDisplayItem &item, void *) {
  clockDashboardSetRssItem(index, item.title, item.time, item.summary);
}

void pushAgendaItemToDashboard(size_t index, const AgendaDisplayItem &item,
                               void *) {
  clockDashboardSetAgendaItem(index, item.day, item.time, item.title,
                              item.calendar);
}

// Předá obrazovce novou předpověď, jakmile ji služba stáhne. Generace se mění
// i po neúspěšném pokusu, takže se hláška o nedostupnosti dostane na displej
// stejnou cestou jako data.
void maintainForecastDisplay() {
  WeatherForecastStatus status;
  weatherForecastServiceStatus(status);
  if (status.generation == displayedForecastGeneration) return;
  if (status.ready) {
    // Kopie má s 24 hodinami přes kilobajt, proto leží v PSRAM a ne v
    // interní RAM, kterou potřebuje TLS.
    static WeatherForecastData *forecast = nullptr;
    if (forecast == nullptr) {
      void *memory = heap_caps_malloc(sizeof(WeatherForecastData),
                                      MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
      if (memory == nullptr) return;
      forecast = new (memory) WeatherForecastData();
    }
    if (!weatherForecastServiceSnapshot(*forecast)) return;
    clockDashboardSetForecast(*forecast);
  } else {
    clockDashboardSetForecastFailed(status.failed);
  }
  displayedForecastGeneration = status.generation;
}

// Předá obrazovce novou naměřenou historii, nebo její smazání.
void maintainHistoryDisplay() {
  static uint32_t generation = 0;
  static WeatherHistoryData *history = nullptr;
  if (history == nullptr) {
    void *memory = heap_caps_malloc(sizeof(WeatherHistoryData),
                                    MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (memory == nullptr) return;
    history = new (memory) WeatherHistoryData();
  }
  bool ready = false;
  if (!weatherHistoryServiceSnapshot(generation, *history, ready)) return;
  clockDashboardSetWeatherHistory(ready ? history : nullptr);
}

void maintainRssDisplay() {
  RssStatus status;
  // Bez téhle podmínky by zamčená mezipaměť vypadala jako prázdný kanál a
  // obrazovka by na jeden průchod zhasla a ukázala "Načítám zprávy…".
  if (!rssServiceStatus(status)) return;
  if (status.generation == displayedRssGeneration) return;
  clockDashboardSetRssStatus(status.message,
                             static_cast<uint8_t>(status.count),
                             status.updatedAt);
  // Když je mezipaměť právě zamčená stahováním, generaci si nezapíšeme a
  // řádky doplníme při dalším průchodu.
  if (status.count > 0 &&
      !rssServiceVisitItems(pushRssItemToDashboard, nullptr)) {
    return;
  }
  displayedRssGeneration = status.generation;
}

void maintainAgendaDisplay() {
  AgendaStatus status;
  // Bez téhle podmínky by zamčená mezipaměť vypadala jako prázdná agenda a
  // obrazovka by na jeden průchod zhasla a ukázala "Načítám agendu…".
  if (!agendaServiceStatus(status)) return;
  if (status.generation == displayedAgendaGeneration) return;
  // Legenda musí stát dřív než řádky: bez jmen by se po prvním stažení
  // nakreslila prázdná a doplnila se až při dalším.
  const char *calendarNames[AGENDA_MAX_CALENDARS];
  for (size_t index = 0; index < status.calendarCount; ++index) {
    calendarNames[index] = status.calendars[index];
  }
  clockDashboardSetAgendaCalendars(calendarNames, status.calendarCount,
                                   status.updated);
  clockDashboardSetAgendaStatus(
      status.message, static_cast<uint8_t>(status.count), status.ready);
  // Když je mezipaměť právě zamčená stahováním, generaci si nezapíšeme a
  // řádky doplníme při dalším průchodu.
  if (status.count > 0 &&
      !agendaServiceVisitItems(pushAgendaItemToDashboard, nullptr)) {
    return;
  }
  displayedAgendaGeneration = status.generation;
}

void pushSchoolToDashboard(const SchoolFeed &feed, void *context) {
  *static_cast<bool *>(context) = clockDashboardSetSchool(&feed, "");
}

void maintainSchoolDisplay() {
  SchoolStatus status;
  // Zamčená mezipaměť by jinak vypadala jako nenačtený rozvrh.
  if (!schoolServiceStatus(status)) return;
  if (status.generation == displayedSchoolGeneration) return;
  // Stránka se zakládá až se zapnutím obrazovky. Kdyby první stažení doběhlo
  // dřív, generace se nezapíše a data se předají, jakmile stránka vznikne.
  bool shown = false;
  if (status.ready) {
    // Když je mezipaměť právě zamčená, generace se nezapíše a zkusí se znovu.
    if (!schoolServiceVisit(pushSchoolToDashboard, &shown)) return;
  } else {
    shown = clockDashboardSetSchool(nullptr, status.message);
  }
  if (shown) displayedSchoolGeneration = status.generation;
}

// Snímek radaru letadel na obrazovku. Generace se mění i po neúspěšném
// stažení, takže se hláška dostane na displej stejnou cestou jako data.
void maintainPlanesDisplay() {
  if (!clockDashboardPlanesVisible()) return;
  PlaneRadarSnapshot snapshot;
  planeRadarServiceSnapshot(snapshot);
  // Detail i hláška se překreslují i beze změny generace: klepnutí na letadlo
  // mění jen panel, ne mapu pod ním, a chyba, po které se vůbec nekreslilo -
  // třeba čekání na síť nebo nedostatek PSRAM - generaci neposune vůbec. Bez
  // porovnání hlášky by obrazovka mlčky visela na starém snímku.
  if (snapshot.generation == displayedPlanesGeneration &&
      snapshot.detail.open == displayedPlanesDetailOpen &&
      snapshot.detail.routeState == displayedPlanesRouteState &&
      strcmp(snapshot.detail.hex, displayedPlanesDetailHex) == 0 &&
      snapshot.rangeKm == displayedPlanesRangeKm &&
      snapshot.loading == displayedPlanesLoading &&
      strcmp(snapshot.message, displayedPlanesMessage) == 0) {
    return;
  }
  clockDashboardSetPlanesSnapshot(snapshot.pixels, snapshot.shownCount,
                                  snapshot.watchedVisible, snapshot.emergency,
                                  snapshot.rangeKm, snapshot.message,
                                  snapshot.loading, snapshot.haveAircraftData,
                                  snapshot.detail);
  displayedPlanesGeneration = snapshot.generation;
  displayedPlanesDetailOpen = snapshot.detail.open;
  displayedPlanesRouteState = snapshot.detail.routeState;
  strlcpy(displayedPlanesDetailHex, snapshot.detail.hex,
          sizeof(displayedPlanesDetailHex));
  strlcpy(displayedPlanesMessage, snapshot.message,
          sizeof(displayedPlanesMessage));
  displayedPlanesRangeKm = snapshot.rangeKm;
  displayedPlanesLoading = snapshot.loading;
}

// Mapa a texty dopravy na obrazovku. Snímek nese přes dva kilobajty textů,
// takže leží v PSRAM a texty se do něj kopírují jen při změně.
void maintainTrafficDisplay() {
  if (!clockDashboardTrafficVisible()) return;
  static TrafficSnapshot *snapshot = nullptr;
  if (snapshot == nullptr) {
    void *memory = heap_caps_calloc(1, sizeof(TrafficSnapshot),
                                    MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (memory == nullptr) return;
    snapshot = new (memory) TrafficSnapshot();
  }
  trafficServiceSnapshot(*snapshot);
  if (snapshot->generation == displayedTrafficGeneration &&
      snapshot->loading == displayedTrafficLoading &&
      strcmp(snapshot->message, displayedTrafficMessage) == 0)
    return;
  clockDashboardSetTrafficSnapshot(*snapshot);
  displayedTrafficGeneration = snapshot->generation;
  displayedTrafficLoading = snapshot->loading;
  strlcpy(displayedTrafficMessage, snapshot->message,
          sizeof(displayedTrafficMessage));
}

void maintainSatellitesDisplay() {
  if (!clockDashboardSatellitesVisible()) return;
  static SatelliteSnapshot snapshot;
  // Obloha má kolem 700 bajtů popisků a úkazů; leží v PSRAM, interní RAM
  // patří TLS.
  static SkySnapshot *sky = nullptr;
  if (sky == nullptr) {
    void *memory = heap_caps_calloc(1, sizeof(SkySnapshot),
                                    MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (memory != nullptr) sky = new (memory) SkySnapshot();
  }
  satelliteServiceSnapshot(snapshot);
  const bool skyPage = snapshot.skyPage && sky != nullptr;
#if HODINY_BOARD_LCD7
  // Sloupec 7" ukazuje úkazy a tmu i na stránce družic.
  if (sky != nullptr) {
    satelliteServiceSkySnapshot(*sky);
    static uint32_t lastSkyGeneration = UINT32_MAX;
    if (sky->generation != lastSkyGeneration) {
      lastSkyGeneration = sky->generation;
      clockDashboardLcd7SetSky(*sky);
    }
  }
#else
  if (skyPage) satelliteServiceSkySnapshot(*sky);
#endif
  const bool loading = skyPage ? sky->loading : snapshot.loading;
  const bool detailOpen = skyPage ? sky->detail.open : snapshot.detail.open;
  const char *message = skyPage ? sky->message : snapshot.message;
  if (snapshot.generation == displayedSatellitesGeneration &&
      loading == displayedSatellitesLoading &&
      detailOpen == displayedSatellitesDetailOpen &&
      strcmp(message, displayedSatellitesMessage) == 0) {
    return;
  }
  clockDashboardSetSatellitesSnapshot(snapshot);
  if (skyPage) clockDashboardSetSkySnapshot(*sky);
  displayedSatellitesGeneration = snapshot.generation;
  displayedSatellitesLoading = loading;
  displayedSatellitesDetailOpen = detailOpen;
  strlcpy(displayedSatellitesMessage, message,
          sizeof(displayedSatellitesMessage));
}

void maintainRadarDisplay() {
  ChmiRadarSnapshot snapshot;
  chmiRadarServiceSnapshot(snapshot);
  // Konec stahování generaci neposouvá vždycky - nepovedené stažení jen
  // přepíše hlášku. Bez porovnání by pod mapou zůstalo viset "Načítám radar".
  const bool busy = snapshot.loading || snapshot.fullPreparationInProgress;
  if (snapshot.generation == displayedRadarGeneration &&
      strcmp(snapshot.frameTime, displayedRadarTime) == 0 &&
      busy == displayedRadarBusy)
    return;
  displayedRadarGeneration = snapshot.generation;
  displayedRadarBusy = busy;
  displayedRadarRadiusKm = snapshot.radiusKm;
  strlcpy(displayedRadarTime, snapshot.frameTime,
          sizeof(displayedRadarTime));
  clockDashboardSetRadarSnapshot(snapshot.pixels, snapshot.frameTime,
                                 displayedRadarRadiusKm,
                                 snapshot.message, snapshot.loading,
                                 snapshot.fullPreparationInProgress,
                                 snapshot.latestFrame,
                                 snapshot.currentFrameNumber,
                                 snapshot.animationFrameCount,
                                 snapshot.effectiveRadiusKm, snapshot.mapOnly);
}

// Blesky z vlastního serveru: předá službě kruh výstrahy i pohled radaru,
// radaru nastavení překryvu a ciferníku výstrahu.
void maintainLightning() {
  const ClockConfig &config = loopConfigSnapshot();
  const bool enabled = clockConfigLightningAvailable(config);
  const float latitude = config.openMeteoLatitude;
  const float longitude = config.openMeteoLongitude;
  const bool overlay = enabled && config.lightning.radarOverlay &&
                       clockConfigRadarAvailable(config);
  float viewLatitude = latitude;
  float viewLongitude = longitude;
  float viewRadiusKm = 0.0f;
  if (overlay)
    chmiRadarViewCircle(latitude, longitude, config.radarRadiusKm, viewLatitude,
                        viewLongitude, viewRadiusKm);
  lightningServiceSetActive(enabled, config.lightning.url, latitude, longitude,
                            config.lightning.alarmRadiusKm, viewLatitude,
                            viewLongitude, viewRadiusKm,
                            overlay && clockDashboardRadarVisible());
  chmiRadarServiceSetLightning(overlay, latitude, longitude,
                               config.lightning.alarmRadiusKm,
                               config.lightning.alarmMinutes);

  // Výstraha se přepočítává jednou za pět sekund; údery chodí nejčastěji po
  // dvaceti a stárnou po minutách.
  static unsigned long checkedAt = 0;
  const unsigned long now = millis();
  if (checkedAt != 0 && now - checkedAt < 5000) return;
  checkedAt = now;
  LightningProximity proximity;
  // Okruh výstrahy se hlídá pro ikonu na ciferníku i pro přepnutí na radar;
  // každé z nich jde vypnout zvlášť.
  lightningNearNow =
      enabled &&
      (config.lightning.clockAlert || config.radarAlerts.lightningSwitch) &&
      lightningServiceProximity(latitude, longitude,
                                config.lightning.alarmRadiusKm,
                                config.lightning.alarmMinutes * 60U,
                                proximity) &&
      proximity.count > 0;
  clockDashboardSetLightningAlert(
      lightningNearNow && config.lightning.clockAlert, proximity.nearestKm);
}

// Blesky v okruhu výstrahy přepnou na radar a chvíli ho podrží, stejně jako
// blížící se déšť. Údery hlídá maintainLightning; tady se jen rozhoduje.
void maintainLightningAlert() {
  const ClockConfig &config = loopConfigSnapshot();
  const unsigned long now = millis();
  if (!config.radarAlerts.lightningSwitch || !config.lightning.enabled) {
    if (lightningHeldUntil != 0) {
      lightningHeldUntil = 0;
      scheduleCheckPending = true;
    }
    return;
  }
  if (lightningHeldUntil != 0 &&
      static_cast<long>(now - lightningHeldUntil) >= 0) {
    endAlertHold(config, lightningHeldUntil, now);
  }
  if (!lightningNearNow || lightningHolding()) return;
  if (lightningEverRaised &&
      now - lightningRaisedAt <
          static_cast<unsigned long>(
              config.radarAlerts.lightningCooldownMinutes) *
              60000UL)
    return;
  if (config.radarAlerts.lightningQuietAtNight &&
      clockDashboardNightModeEnabled())
    return;
  if (clockDashboardSettingsVisible()) return;
  // Radar už drží déšť nebo výstraha: stačí prodloužit, přepínat není kam.
  const bool radarHeld = radarAlertHolding();
  if (!radarHeld) rememberAlertReturnScreen();
  if (!radarHeld && !switchToScreen(config, CLOCK_SCREEN_RADAR)) return;
  auroraHeldUntil = 0;
  lightningHeldUntil =
      now + static_cast<unsigned long>(config.radarAlerts.lightningHoldMinutes) *
                60000UL;
  lightningRaisedAt = now;
  lightningEverRaised = true;
}

constexpr unsigned long PLANE_NEARBY_CHECK_MS = 1000;

// Letadlo poblíž (podle MeteoPlaneRadar 0.8.0): přiblíží-li se letadlo
// k domovu nebo vletí do výhledu z okna, hodiny přepnou na radar letadel,
// otevřou jeho detail (nebo nejdřív ukážou mapu, či jen mapu - 0.9.8/0.9.9)
// a po nastavené době se vrátí tam, odkud přišly. Které
// letadlo to je, vybírá služba po každém stažení (PlaneNearby.h); tady se jen
// rozhoduje, jestli se smí přepnout. Funguje i bez automatického střídání.
void maintainPlaneNearby() {
  const ClockConfig &config = loopConfigSnapshot();
  const unsigned long now = millis();
  const bool enabled = config.planesExtras.nearbyEnabled &&
                       rotationScreenAvailable(config, ROTATION_SCREEN_PLANES);
  if (planeNearbyHeldUntil != 0) {
    if (!enabled || activeRotationScreen() != ROTATION_SCREEN_PLANES) {
      // Letadla mezitím vystřídalo něco jiného - gesto, web, aktualizace -,
      // nebo se funkce vypnula: držení končí a nikam se nevrací.
      planeNearbyHeldUntil = 0;
      planeRadarServiceEndNearby();
      alertReturnScreen = CLOCK_SCREEN_ORDER_UNUSED;
      alertReturnFrom = ROTATION_SCREEN_RADAR;
      displayModeStartedAt = now;
      scheduleCheckPending = true;
    } else if (static_cast<long>(now - planeNearbyHeldUntil) >= 0) {
      planeNearbyHeldUntil = 0;
      planeRadarServiceEndNearby();
      displayModeStartedAt = now;
      scheduleCheckPending = true;
      alertReturnPending = true;
    }
    return;
  }
  if (!enabled) return;
  if (now - planeNearbyCheckedAt < PLANE_NEARBY_CHECK_MS) return;
  planeNearbyCheckedAt = now;
  PlaneRadarNearbyCandidate candidate;
  // Na obrazovce letadel se nepřepíná nic. Letadlo poblíž tam ale člověk
  // vidí, takže se bere jako ukázané - jinak by hodiny hned po odchodu
  // z obrazovky skočily zpátky kvůli letadlu, na které se právě díval.
  if (clockDashboardPlanesVisible()) {
    planeRadarServiceTakeNearby(candidate);
    return;
  }
  // Jinak čeká, dokud displej patří někomu jinému: nastavení, notifikaci,
  // aktualizaci, jinému upozornění (radar má přednost) nebo vypnutému displeji.
  if (!timeWasSynchronized || displayForcedOff ||
      firmwareUpdateDisplayRequested ||
      !clockDashboardManualScreenChangeAllowed() ||
      clockDashboardSettingsVisible() || clockDashboardNotificationVisible() ||
      alertHolding() || alertReturnPending)
    return;
  if (!config.planesExtras.nearbyAtNight && clockDashboardNightModeEnabled())
    return;
  if (!planeRadarServiceTakeNearby(candidate)) return;
  const uint8_t current = activeRotationScreen();
  if (!switchToScreen(config, ROTATION_SCREEN_PLANES)) return;
  alertReturnScreen = current == ROTATION_SCREEN_SETTINGS
                          ? CLOCK_SCREEN_ORDER_UNUSED
                          : current;
  alertReturnFrom = ROTATION_SCREEN_PLANES;
  const unsigned long holdMs =
      static_cast<unsigned long>(config.planesExtras.nearbyHoldSeconds) * 1000UL;
  // Jak letadlo ukázat: hned detail, nejdřív mapa (čtvrtina doby), nebo jen
  // mapa. Celková doba ukázání je ve všech režimech stejná.
  const PlaneNearbyAlertMode alertMode =
      config.planesExtras.nearbyAlertMode < PLANE_NEARBY_ALERT_MODE_COUNT
          ? static_cast<PlaneNearbyAlertMode>(config.planesExtras.nearbyAlertMode)
          : PlaneNearbyAlertMode::Detail;
  const uint8_t previousRange = planeRadarServiceShowNearby(
      candidate, alertMode, planeNearbyMapStepMs(holdMs));
  if (planeNearbySavedRange == UINT8_MAX) {
    planeNearbySavedRange = previousRange;
    planeNearbySavedConfiguredRange = config.planes.rangeIndex;
  }
  planeNearbyHeldUntil = now + (holdMs > 0 ? holdMs : 1000UL);
  if (planeNearbyHeldUntil == 0) planeNearbyHeldUntil = 1;
}

constexpr unsigned long FAMILY_NEWS_CHECK_MS = 5000;

void loadFamilyNewsMemory() {
  if (familyNewsMemoryLoaded) return;
  familyNewsMemoryLoaded = true;
  Preferences preferences;
  if (!preferences.begin("family-news", true)) return;
  familyNewsAnnouncedSeen = preferences.getLong64("seen", 0);
  familyNewsOpenedAt = preferences.getLong64("opened", 0);
  preferences.end();
}

// Smí se volat jen ze smyčky: zápis do NVS z úlohy se zásobníkem v PSRAM desku
// shodí.
void rememberFamilyNewsShown(int64_t seen, int64_t openedAt) {
  if (seen <= familyNewsAnnouncedSeen && openedAt == familyNewsOpenedAt) return;
  familyNewsAnnouncedSeen = std::max(seen, familyNewsAnnouncedSeen);
  familyNewsOpenedAt = openedAt;
  Preferences preferences;
  if (!preferences.begin("family-news", false)) return;
  preferences.putLong64("seen", familyNewsAnnouncedSeen);
  preferences.putLong64("opened", familyNewsOpenedAt);
  preferences.end();
}

// Držení skončilo a novinky jsou ukázané: samy se už neotevřou ani po
// restartu. Vynucené otevření z USB se nezapisuje.
void finishFamilyNewsHold() {
  familyNewsHeldUntil = 0;
  if (familyNewsHeldSeen > 0)
    rememberFamilyNewsShown(familyNewsHeldSeen, static_cast<int64_t>(time(nullptr)));
  familyNewsHeldSeen = 0;
  displayModeStartedAt = millis();
  scheduleCheckPending = true;
}

struct FamilyNewsSeen {
  uint8_t mask;
  bool importantOnly;
  int64_t newest;
  int64_t newestOfAll;
};

// Novinky z rodokmenu: přijdou-li nové, hodiny na chvíli otevřou obrazovku
// Rodokmen a po nastavené době, nebo po klepnutí na OK, se vrátí tam, odkud
// přišly. Přednost má radar; když držení přeruší, novinky se otevřou znovu.
void maintainFamilyNewsAlert() {
  const ClockConfig &config = loopConfigSnapshot();
  const ClockFamilyNewsConfig &family = config.familyNews;
  const unsigned long now = millis();
  const bool available = clockConfigFamilyNewsAvailable(config);
  if (familyNewsHeldUntil != 0) {
    if (!available || activeRotationScreen() != ROTATION_SCREEN_FAMILY_NEWS) {
      // Odešlo se jinam gestem, z webu nebo plánem: nikam se nevrací.
      finishFamilyNewsHold();
      alertReturnScreen = CLOCK_SCREEN_ORDER_UNUSED;
      alertReturnFrom = ROTATION_SCREEN_RADAR;
    } else if (static_cast<long>(now - familyNewsHeldUntil) >= 0) {
      finishFamilyNewsHold();
      alertReturnPending = true;
    }
    clockDashboardSetFamilyNewsHeld(familyNewsHeldUntil != 0);
    return;
  }
  // Držení mohl ukončit i radar (rememberAlertReturnScreen).
  clockDashboardSetFamilyNewsHeld(false);
  if (!available || (!family.autoOpen && !familyNewsForced)) return;
  if (!familyNewsForced && now - familyNewsCheckedAt < FAMILY_NEWS_CHECK_MS) return;
  familyNewsCheckedAt = now;
  if (!timeWasSynchronized || displayForcedOff || firmwareUpdateDisplayRequested ||
      !clockDashboardManualScreenChangeAllowed() || clockDashboardSettingsVisible() ||
      clockDashboardNotificationVisible() || alertHolding() || alertReturnPending ||
      !clockDashboardFamilyNewsHasRows())
    return;

  FamilyNewsSeen seen = {family.trees, family.importantOnly, 0, 0};
  if (!familyNewsServiceVisit(
          [](const FamilyNewsData &data, void *context) {
            FamilyNewsSeen &result = *static_cast<FamilyNewsSeen *>(context);
            result.newest =
                familyNewsNewestSeen(data, result.mask, result.importantOnly);
            result.newestOfAll = familyNewsNewestSeen(data, UINT8_MAX, false);
          },
          &seen))
    return;
  loadFamilyNewsMemory();
  const int64_t wallClock = static_cast<int64_t>(time(nullptr));
  if (!familyNewsForced) {
    if (familyNewsAnnouncedSeen == 0) {
      // Úplně poprvé: co už na serveru je, není novinka.
      rememberFamilyNewsShown(seen.newestOfAll > 0 ? seen.newestOfAll : wallClock, 0);
      return;
    }
    if (family.quietAtNight && clockDashboardNightModeEnabled()) return;
    const time_t current = static_cast<time_t>(wallClock);
    const time_t opened = static_cast<time_t>(familyNewsOpenedAt);
    struct tm today = {};
    struct tm openedDay = {};
    localtime_r(&current, &today);
    localtime_r(&opened, &openedDay);
    FamilyNewsOpenCheck check;
    check.daily = family.openMode == CLOCK_FAMILY_NEWS_OPEN_DAILY;
    check.minIntervalHours = family.minIntervalHours;
    check.dailyMinute = family.dailyMinute;
    check.newestSeen = seen.newest;
    check.announcedSeen = familyNewsAnnouncedSeen;
    check.openedAt = familyNewsOpenedAt;
    check.now = wallClock;
    check.minuteOfDay = static_cast<uint16_t>(today.tm_hour * 60 + today.tm_min);
    check.openedToday = familyNewsOpenedAt > 0 &&
                        today.tm_year == openedDay.tm_year &&
                        today.tm_yday == openedDay.tm_yday;
    if (!familyNewsShouldOpen(check)) return;
  }
  const uint8_t current = activeRotationScreen();
  if (current == ROTATION_SCREEN_FAMILY_NEWS && !familyNewsForced &&
      !family.automaticRotation) {
    // Obrazovku si někdo otevřel sám a novinky na ní vidí.
    rememberFamilyNewsShown(seen.newest, wallClock);
    return;
  }
  if (current != ROTATION_SCREEN_FAMILY_NEWS &&
      !switchToScreen(config, ROTATION_SCREEN_FAMILY_NEWS))
    return;
  // Přivedlo-li sem střídání, drží se na místě a pak se střídá dál.
  alertReturnScreen = current == ROTATION_SCREEN_FAMILY_NEWS
                          ? CLOCK_SCREEN_ORDER_UNUSED
                          : current;
  alertReturnFrom = ROTATION_SCREEN_FAMILY_NEWS;
  familyNewsHeldSeen = familyNewsForced ? 0 : seen.newest;
  familyNewsForced = false;
  familyNewsHeldUntil = now + std::max<unsigned long>(1, family.holdSeconds) * 1000UL;
  if (familyNewsHeldUntil == 0) familyNewsHeldUntil = 1;
  clockDashboardSetFamilyNewsHeld(true);
}

// Klepnutí na OK: hned zpátky. Kdo přišel ze střídání nebo po startu, nemá se
// kam vrátit, a dostane hodiny.
void dismissFamilyNews() {
  finishFamilyNewsHold();
  if (alertReturnScreen == CLOCK_SCREEN_ORDER_UNUSED)
    alertReturnScreen = ROTATION_SCREEN_CLOCK;
  alertReturnFrom = ROTATION_SCREEN_FAMILY_NEWS;
  alertReturnPending = true;
  clockDashboardSetFamilyNewsHeld(false);
}

// Předá obrazovce novinky, když se změní data, výběr stromů nebo jazyk, a
// jednou za čtvrt hodiny kvůli půlnoci a stáří novinek.
void maintainFamilyNewsDisplay() {
  const ClockConfig &config = loopConfigSnapshot();
  if (!clockConfigFamilyNewsAvailable(config)) return;
  clockDashboardMaintainFamilyNews();
  FamilyNewsStatus status;
  familyNewsServiceStatus(status);
  static uint32_t shownGeneration = UINT32_MAX;
  static uint32_t shownVariant = UINT32_MAX;
  const uint32_t variant = static_cast<uint32_t>(time(nullptr) / 900) * 16U +
                           (config.language == CLOCK_LANGUAGE_ENGLISH ? 8U : 0U) +
                           (config.familyNews.trees & 7U);
  if (status.generation == shownGeneration && variant == shownVariant) return;
  if (status.ready) {
    uint8_t trees = config.familyNews.trees;
    if (!familyNewsServiceVisit(
            [](const FamilyNewsData &data, void *context) {
              clockDashboardSetFamilyNews(data, *static_cast<uint8_t *>(context));
            },
            &trees))
      return;
  } else {
    clockDashboardSetFamilyNewsMessage(status.message);
  }
  shownGeneration = status.generation;
  shownVariant = variant;
}

// Do kdy drží obrazovku upozornění, které drží nejdéle; 0 = žádné.
unsigned long alertHoldRemainingMs(unsigned long now) {
  unsigned long longest = 0;
  const unsigned long holds[] = {rainAlertHeldUntil, warningHeldUntil,
                                 lightningHeldUntil, auroraHeldUntil,
                                 planeNearbyHeldUntil, familyNewsHeldUntil};
  for (const unsigned long until : holds) {
    if (until == 0 || static_cast<long>(now - until) >= 0) continue;
    if (until - now > longest) longest = until - now;
  }
  return longest;
}

// Displej zhasnutý v noci. Rozsvítí ho den, vypnutí volby, dotyk
// (handleTouchStart), začátek držení upozornění (déšť, výstraha, blesky,
// polární záře, letadlo poblíž) na dobu držení, notifikace z API po dobu,
// kdy je na displeji, a aktualizace firmwaru. Upozornění na telefon hodiny
// jen čtou a obrazovku nepřepínají, takže displej nerozsvěcují.
void maintainNightDisplay() {
  const ClockConfig &config = loopConfigSnapshot();
  const unsigned long now = millis();
  const bool holding = alertHolding();
  if (holding && !nightDisplayAlertWasHolding)
    nightDisplay.wakeFor(now, alertHoldRemainingMs(now));
  nightDisplayAlertWasHolding = holding;
  const bool keepAwake = clockDashboardNotificationVisible() ||
                         firmwareUpdateDisplayRequested;
  const bool dark =
      nightDisplay.update(now, config.displayExtras.nightDisplayOff,
                          clockDashboardNightModeEnabled(), keepAwake);
  if (dark == nightDisplayDark) return;
  nightDisplayDark = dark;
  applyBacklight();
}

// Zdroj dat, na kterém obrazovka stojí, pro společný řádek o nedostupnosti
// (SourceHealth.h). staleData říká, že obrazovka při výpadku dál ukazuje
// poslední stažená data, takže je řádek označí "Stará data". Radar letadel
// stáří letadel píše sám ("Stará data: N min"), proto ho řádek neopakuje.
// Slunce a Měsíc se počítají v hodinách, zdroj nemají.
bool screenSource(const ClockConfig &config, uint8_t screen,
                  ClockSource &source, bool &staleData) {
  staleData = true;
  switch (screen) {
    case ROTATION_SCREEN_CLOCK:
    case ROTATION_SCREEN_CONTROLS:
      source = config.dataSource == CLOCK_DATA_SOURCE_OPEN_METEO &&
                       screen == ROTATION_SCREEN_CLOCK
                   ? ClockSource::OpenMeteo
                   : ClockSource::HomeAssistant;
      return true;
    case ROTATION_SCREEN_RADAR: source = ClockSource::Radar; return true;
    case ROTATION_SCREEN_RSS: source = ClockSource::Rss; return true;
    case ROTATION_SCREEN_FORECAST:
      // Předpověď je hlavní; naměřená historie se hlásí, jen když předpověď
      // jde a historie ne.
      source = sourceHealthGet(ClockSource::Forecast).down()
                   ? ClockSource::Forecast
                   : ClockSource::History;
      return true;
    case ROTATION_SCREEN_PLANES:
      source = ClockSource::Planes;
      staleData = false;
      return true;
    case ROTATION_SCREEN_AGENDA: source = ClockSource::Agenda; return true;
    case ROTATION_SCREEN_SCHOOL: source = ClockSource::School; return true;
    case ROTATION_SCREEN_SATELLITES:
      source = ClockSource::Satellites;
      return true;
    case ROTATION_SCREEN_TRAFFIC: source = ClockSource::Traffic; return true;
    case ROTATION_SCREEN_FAMILY_NEWS:
      source = ClockSource::FamilyNews;
      return true;
    default: return false;
  }
}

constexpr unsigned long SOURCE_STATUS_REFRESH_MS = 1000;

// Společný řádek "Zdroj nedostupný · další pokus za N min" pro obrazovku na
// displeji. Obnovuje se po vteřině, aby odpočet seděl.
void maintainSourceStatus() {
  static unsigned long refreshedAt = 0;
  const unsigned long now = millis();
  if (now - refreshedAt < SOURCE_STATUS_REFRESH_MS) return;
  refreshedAt = now;
  char text[96];
  text[0] = '\0';
  const ClockConfig &config = loopConfigSnapshot();
  ClockSource source = ClockSource::Count;
  bool staleData = false;
  // Nastavení, notifikace ani aktualizace firmwaru se řádkem nepřekrývají.
  if (!clockDashboardSettingsVisible() && !clockDashboardNotificationVisible() &&
      !firmwareUpdateDisplayRequested && !firmwareUpdateBlackRequested &&
      screenSource(config, activeRotationScreen(), source, staleData)) {
    const SourceHealth health = sourceHealthGet(source);
    sourceHealthFormat(health, static_cast<uint32_t>(now),
                       staleData && health.everOk,
                       config.language == CLOCK_LANGUAGE_ENGLISH, text,
                       sizeof(text));
  }
  clockDashboardSetSourceStatus(text);
}

// Dnešní místní půlnoc a délka dne v sekundách; při změně času má den 23 nebo
// 25 hodin.
void localDayBounds(time_t epoch, int64_t &dayStart, int64_t &dayLength) {
  struct tm local;
  localtime_r(&epoch, &local);
  local.tm_hour = 0;
  local.tm_min = 0;
  local.tm_sec = 0;
  local.tm_isdst = -1;
  dayStart = static_cast<int64_t>(mktime(&local));
  local.tm_mday += 1;
  local.tm_isdst = -1;
  dayLength = static_cast<int64_t>(mktime(&local)) - dayStart;
}

// S Open-Meteo se den a noc počítají ze Slunce na zařízení, ne z odpovědi
// počasí: ta chodí po deseti minutách, takže přepnutí přicházelo pozdě,
// a při výpadku sítě zamrzlo. Home Assistant má vlastní entitu slunce.
// Poslední výsledek se drží, aby výpočet neběžel v každé smyčce.
struct LocalSunCache {
  bool valid = false;
  unsigned long computedAt = 0;
  float latitude = NAN;
  float longitude = NAN;
  int8_t sunriseOffset = 0;
  int8_t sunsetOffset = 0;
  ClockLocalSunState state;
};
LocalSunCache localSunCache;

bool applyLocalSunState(const ClockConfig &config, ClockValues &values) {
  if (config.dataSource != CLOCK_DATA_SOURCE_OPEN_METEO) return false;
  const time_t epoch = time(nullptr);
  if (epoch < VALID_TIME_THRESHOLD) return false;
  const unsigned long now = millis();
  const bool settingsChanged =
      config.openMeteoLatitude != localSunCache.latitude ||
      config.openMeteoLongitude != localSunCache.longitude ||
      config.sunriseOffsetMinutes != localSunCache.sunriseOffset ||
      config.sunsetOffsetMinutes != localSunCache.sunsetOffset;
  // Po dvaceti sekundách: přechod pak přijde nejvýš tak pozdě, a hledání
  // událostí stojí jen pár milisekund.
  if (!localSunCache.valid || settingsChanged ||
      now - localSunCache.computedAt >= 20000) {
    int64_t dayStart = 0;
    int64_t dayLength = 0;
    localDayBounds(epoch, dayStart, dayLength);
    localSunCache.state = clockLocalSunState(
        epoch, dayStart, dayLength, config.openMeteoLatitude,
        config.openMeteoLongitude, config.sunriseOffsetMinutes,
        config.sunsetOffsetMinutes);
    localSunCache.valid = true;
    localSunCache.computedAt = now;
    localSunCache.latitude = config.openMeteoLatitude;
    localSunCache.longitude = config.openMeteoLongitude;
    localSunCache.sunriseOffset = config.sunriseOffsetMinutes;
    localSunCache.sunsetOffset = config.sunsetOffsetMinutes;
  }
  const bool changed =
      !values.sunStateAvailable ||
      values.weatherIsDay != localSunCache.state.isDay ||
      values.nextSunriseTimestamp !=
          static_cast<uint64_t>(localSunCache.state.sunrise) ||
      values.nextSunsetTimestamp !=
          static_cast<uint64_t>(localSunCache.state.sunset);
  values.weatherIsDay = localSunCache.state.isDay;
  values.sunStateAvailable = true;
  values.nextSunriseTimestamp =
      static_cast<uint64_t>(localSunCache.state.sunrise);
  values.nextSunsetTimestamp = static_cast<uint64_t>(localSunCache.state.sunset);
  return changed;
}

void maintainLocalSunState() {
#if !FIRMWARE_RELEASE
  if (forceNightTestActive) return;
#endif
  if (applyLocalSunState(loopConfigSnapshot(), sampleValues))
    clockDashboardUpdate(sampleValues);
}

// Slunce a Měsíc pro obrazovku. Počítá se jen se zapnutou obrazovkou, jednou
// za minutu a hned po změně polohy nebo jazyka - hledání východů projde den
// po deseti minutách, což je pár milisekund, ale v každé smyčce zbytečných.
void maintainSkyData() {
  const ClockConfig &config = loopConfigSnapshot();
  // 7" ukazuje Slunce a Měsíc ve sloupci družic, takže počítá vždycky.
  if (BOARD_PROFILE.skyScreen && !clockConfigSkyAvailable(config)) return;
  static unsigned long computedAt = 0;
  static float computedLatitude = NAN;
  static float computedLongitude = NAN;
  static bool computedValid = false;
  const unsigned long now = millis();
  const time_t epoch = time(nullptr);
  const bool valid = epoch >= VALID_TIME_THRESHOLD;
  const bool moved = config.openMeteoLatitude != computedLatitude ||
                     config.openMeteoLongitude != computedLongitude;
  if (!moved && valid == computedValid && computedAt != 0 &&
      now - computedAt < 60000)
    return;
  computedAt = now;
  computedLatitude = config.openMeteoLatitude;
  computedLongitude = config.openMeteoLongitude;
  computedValid = valid;

  ClockSkyData data;
  if (valid) {
    const double latitude = config.openMeteoLatitude;
    const double longitude = config.openMeteoLongitude;
    // Den se počítá od místní půlnoci, ne od teď: odpolední obrazovka má
    // ukázat dnešní ranní východ, ne ten zítřejší.
    int64_t dayStart = 0;
    int64_t dayLength = 0;
    localDayBounds(epoch, dayStart, dayLength);
    int64_t event = 0;
    if (astronomyFindEvent(AstronomyBody::Sun, true, dayStart, dayLength,
                           latitude, longitude, event))
      data.sunrise = event;
    if (astronomyFindEvent(AstronomyBody::Sun, false, dayStart, dayLength,
                           latitude, longitude, event))
      data.sunset = event;
    if (astronomyFindSunAltitude(ASTRONOMY_CIVIL_TWILIGHT_DEG, true, dayStart,
                                 dayLength, latitude, longitude, event))
      data.civilDawn = event;
    if (astronomyFindSunAltitude(ASTRONOMY_CIVIL_TWILIGHT_DEG, false, dayStart,
                                 dayLength, latitude, longitude, event))
      data.civilDusk = event;
    const ClockMoonTimes moon =
        clockLocalMoonTimes(epoch, dayStart, dayLength, latitude, longitude);
    data.moonrise = moon.rise;
    data.moonset = moon.set;
    data.moonsetNextDay = moon.setNextDay;
    const int64_t noon = dayStart + dayLength / 2;
    data.sunUpAllDay =
        astronomyHorizonMarginDeg(AstronomyBody::Sun, noon, latitude,
                                  longitude) > 0.0;
    if (data.sunrise > 0 && data.sunset > data.sunrise) {
      data.dayLengthMinutes =
          static_cast<int>((data.sunset - data.sunrise + 30) / 60);
    } else if (data.sunrise > 0 || data.sunset > 0) {
      // Západ před východem: den začal včera, nebo skončí zítra. Délka světla
      // je doplněk tmy mezi nimi.
      const int64_t dark = data.sunrise > data.sunset && data.sunset > 0
                               ? data.sunrise - data.sunset
                               : 0;
      data.dayLengthMinutes =
          static_cast<int>((dayLength - dark + 30) / 60);
    }
    const AstronomyMoonPhase phase = astronomyMoonPhase(epoch);
    data.moonPhase = static_cast<float>(phase.phase);
    data.moonIllumination = static_cast<float>(phase.illuminationPercent);
    // Hledá se od včerejška: den po úplňku nebo novu obrazovka ještě ukazuje
    // jeho čas, teprve pak přejde na další.
    constexpr int64_t LUNATION_SEARCH_SECONDS = 31LL * 24 * 60 * 60;
    const int64_t phaseFrom = epoch - SKY_PHASE_AFTER_SECONDS;
    if (astronomyFindMoonPhase(0.5, phaseFrom, LUNATION_SEARCH_SECONDS, event))
      data.nextFullMoon = event;
    if (astronomyFindMoonPhase(0.0, phaseFrom, LUNATION_SEARCH_SECONDS, event))
      data.nextNewMoon = event;
    data.southernHemisphere = latitude < 0.0;
    data.valid = true;
  }
  clockDashboardSetSky(data);
}

void maintainRadarNightVisual() {
  const ClockConfig &config = loopConfigSnapshot();
  const bool enabled =
      clockDashboardNightModeEnabled() &&
      config.nightVisualMode == CLOCK_NIGHT_VISUAL_RED;
  if (radarRedNightModeApplied == enabled) return;
  radarRedNightModeApplied = enabled;
  chmiRadarServiceSetRedNightMode(enabled);
  planeRadarServiceSetRedNightMode(enabled);
  satelliteServiceSetRedNightMode(enabled);
  trafficServiceSetRedNightMode(enabled);
}

void handleConfigurationWebStatus(bool active) {
  clockDashboardSetWebActive(active);
}

void loadSunTransitionTimesForWeb(uint64_t &nextSunriseTimestamp,
                                  uint64_t &nextSunsetTimestamp) {
  nextSunriseTimestamp = sampleValues.nextSunriseTimestamp;
  nextSunsetTimestamp = sampleValues.nextSunsetTimestamp;
}

bool requestHomeAssistantRefreshFromWeb() {
  if (homeAssistantTaskHandle == nullptr) return false;
  portENTER_CRITICAL(&dayNightLightRefreshMux);
  dayNightLightRefreshRequested = true;
  portEXIT_CRITICAL(&dayNightLightRefreshMux);
  xTaskNotifyGive(homeAssistantTaskHandle);
  return true;
}

bool consumeDayNightLightRefreshRequest() {
  portENTER_CRITICAL(&dayNightLightRefreshMux);
  const bool requested = dayNightLightRefreshRequested;
  dayNightLightRefreshRequested = false;
  portEXIT_CRITICAL(&dayNightLightRefreshMux);
  return requested;
}

void loadDayNightStatusForWeb(bool &sunAvailable, bool &sunIsDay,
                              bool &lightAvailable, bool &lightOn,
                              bool &nightMode) {
  sunAvailable = sampleValues.sunStateAvailable;
  sunIsDay = sampleValues.weatherIsDay;
  lightAvailable = sampleValues.dayNightLightStateAvailable;
  lightOn = sampleValues.dayNightLightOn;
  nightMode = clockDashboardNightModeEnabled();
}

void handleSettingsSave(uint8_t clockStyle, uint8_t dayBrightness,
                        uint8_t nightBrightness,
                        bool automaticDayNight, bool secondRingEnabled,
                        uint8_t selectedSecondEffect,
                        bool animatedWeatherIcons, uint8_t weatherIconStyle,
                        bool automaticFirmwareUpdate, uint8_t webMode) {
  ClockConfig &config = loopConfigSnapshot();
  config.dayBrightness = constrain(dayBrightness, 1, 100);
  config.nightBrightness = constrain(nightBrightness, 1, 100);
  config.automaticDayNight = automaticDayNight;
  config.secondRingEnabled = secondRingEnabled;
  config.secondEffect = selectedSecondEffect;
  config.animatedWeatherIcons = animatedWeatherIcons;
  config.weatherIconStyle = weatherIconStyle;
  config.automaticFirmwareUpdate = automaticFirmwareUpdate;
  if (saveRuntimeConfig(config, false)) {
    ClockAppearanceConfig appearance = persistedAppearance;
    appearance.style = constrain(
        clockStyle, static_cast<uint8_t>(CLOCK_STYLE_DIGITAL),
        static_cast<uint8_t>(CLOCK_STYLE_LAST));
    if (appearance.style != persistedAppearance.style)
      saveClockAppearanceFromWeb(appearance);
    configurationWebSetMode(static_cast<ConfigurationWebMode>(webMode));
    clockDashboardSetWebMode(configurationWebMode());
  }
}

void handleSettingsFirmwareCheck() {
  firmwareUpdateServiceRequestCheck(false);
}

void handleSettingsFirmwareInstall() {
  firmwareUpdateServiceRequestCheck(true);
}

void handleUsbCommands() {
#if !FIRMWARE_RELEASE
  while (Serial.available() > 0) {
    const char character = static_cast<char>(Serial.read());
    if (character == '\n' || character == '\r') {
      usbCommand.trim();
      // Obrazovka otevřená přes USB (RADARSHOW, PLANESSHOW, ...) se počítá
      // jako ruční přepnutí, stejně jako z webu. Jinak by ji automatická
      // rotace, jejíž čas běžel od posledního střídání, hned přepnula na
      // další obrazovku a screenshot by zachytil jinou.
      if (usbCommand.endsWith("SHOW") && !screenshotTransferActive) {
        displayModeStartedAt = millis();
        radarRotationWaitingForCycle = false;
        lastManualScreenChangeAt = millis();
      }
      if (usbCommand == "SCREENSHOT" && !screenshotTransferActive) {
        Serial.println("WSFB1_BEGIN");
        if (!displayDriverBeginFramebufferCapture(Serial)) {
          Serial.println("WSFB1_ERROR");
        } else {
          screenshotTransferActive = true;
        }
      } else if (usbCommand == "SETTINGS" && !screenshotTransferActive) {
        clockDashboardShowSettings();
        Serial.println("SETTINGS_OPEN");
      } else if (usbCommand == "SETTINGS2" && !screenshotTransferActive) {
        clockDashboardShowSettingsPage(1);
        Serial.println("SETTINGS_OPEN");
      } else if (usbCommand == "SETTINGS3" && !screenshotTransferActive) {
        clockDashboardShowSettingsPage(2);
        Serial.println("SETTINGS_OPEN");
      } else if (usbCommand == "SETTINGS4" && !screenshotTransferActive) {
        clockDashboardShowSettingsPage(3);
        Serial.println("SETTINGS_OPEN");
      } else if (usbCommand == "SETTINGS5" && !screenshotTransferActive) {
        clockDashboardShowSettingsPage(4);
        Serial.println("SETTINGS_OPEN");
      } else if (usbCommand == "LCDSLIP" && !screenshotTransferActive) {
        // Napodobí zápis do flash: přerušení RGB panelu běží na tomto jádře,
        // takže vypadne několik doplnění bounce bufferu a obraz se posune.
        portDISABLE_INTERRUPTS();
        esp_rom_delay_us(3000);
        portENABLE_INTERRUPTS();
        Serial.println("LCD_SLIP");
      } else if (usbCommand.startsWith("CLOCKSTYLE") &&
                 !screenshotTransferActive) {
        // Náhled vzhledu pro screenshot bez uložení: CLOCKSTYLE0 digitální,
        // 1 analogový, 2 hodnoty. Přes web to nejde - otevření portu desku
        // resetuje a náhled by zmizel.
        ClockAppearanceConfig appearance = activeAppearance;
        appearance.style = static_cast<uint8_t>(usbCommand.substring(10).toInt());
        previewClockAppearanceFromWeb(appearance);
        Serial.println("CLOCKSTYLE_SET");
#if HODINY_BOARD_LCD7
      } else if (usbCommand.startsWith("SWIPE ")) {
        // "SWIPE L 600 200": tah doleva (L/R) nebo nahoru/dolů (U/D) začínající
        // v bodě obrazovky, stejnou cestou jako prst.
        const char axis = usbCommand.length() > 6 ? usbCommand[6] : 'L';
        char *rest = nullptr;
        const long x = strtol(usbCommand.c_str() + 7, &rest, 10);
        const long y = strtol(rest, nullptr, 10);
        const bool vertical = axis == 'U' || axis == 'D';
        const int8_t direction = (axis == 'L' || axis == 'U') ? (vertical ? -1 : 1) : (vertical ? 1 : -1);
        displayDriverInjectSwipe(direction, static_cast<int16_t>(x), static_cast<int16_t>(y), vertical);
        Serial.println("SWIPE_DONE");
      } else if (usbCommand == "HISTORYRELOAD") {
        historyReloadRequested = true;
        if (homeAssistantTaskHandle != nullptr) xTaskNotifyGive(homeAssistantTaskHandle);
        Serial.println("HISTORY_RELOAD");
      } else if (usbCommand == "HISTORYDEMO" && !screenshotTransferActive) {
        clockDashboardLcd7HistoryDemo();
        Serial.println("HISTORY_DEMO");
      } else if (usbCommand.startsWith("AGENDADEMO") && !screenshotTransferActive) {
        clockDashboardLcd7AgendaDemo(
            static_cast<uint8_t>(usbCommand.substring(10).toInt()));
        Serial.println("AGENDA_DEMO");
      } else if (usbCommand.startsWith("RSSDEMO") && !screenshotTransferActive) {
        clockDashboardLcd7RssDemo(static_cast<uint8_t>(usbCommand.substring(7).toInt()));
        Serial.println("RSS_DEMO");
      } else if (usbCommand == "SCHOOLDEMO" && !screenshotTransferActive) {
        clockDashboardLcd7SchoolDemo();
        Serial.println("SCHOOL_DEMO");
#endif
      } else if ((usbCommand == "RADARRANGE+" || usbCommand == "RADARRANGE-") &&
                 !screenshotTransferActive) {
        // Změna rozsahu jako tažením po radaru, pro měření posunu obrazu.
        handleRadarRangeChange(usbCommand.endsWith("+") ? 1 : -1);
        Serial.println("RADAR_RANGE");
      } else if (usbCommand == "LCDSYNC") {
        Serial.printf("LCD_SYNC_REPAIRS=%" PRIu32 " GLITCHES=%" PRIu32
                      " LATE_VSYNCS=%" PRIu32 "\n",
                      LCD_SyncRepairCount(), LCD_PhaseGlitchCount(),
                      LCD_LateVsyncCount());
      } else if (usbCommand == "NIGHT" && !screenshotTransferActive) {
        clockDashboardSetNightMode(true);
        Serial.println("NIGHT_OPEN");
      } else if (usbCommand == "DAY" && !screenshotTransferActive) {
        // Opak NIGHT: denní vzhled pro screenshot i večer.
        clockDashboardSetNightMode(false);
        Serial.println("DAY_OPEN");
      } else if (usbCommand == "NIGHTTEST" && !screenshotTransferActive) {
        forceNightTestActive = true;
        sampleValues.weatherIsDay = false;
        sampleValues.sunStateAvailable = true;
        clockDashboardUpdate(sampleValues);
        Serial.println("NIGHT_TEST_ON");
      } else if (usbCommand == "NIGHTTESTOFF" && !screenshotTransferActive) {
        forceNightTestActive = false;
        if (homeAssistantTaskHandle != nullptr)
          xTaskNotifyGive(homeAssistantTaskHandle);
        Serial.println("NIGHT_TEST_OFF");
      } else if (usbCommand == "RSSOFF" && !screenshotTransferActive) {
        // Záchranná brzda: kanál se dá vypnout i s nefunkčním webem.
        ClockConfig &config = loopConfigSnapshot();
        config.rss.enabled = false;
        Serial.println(saveRuntimeConfig(config, true) ? "RSS_OFF"
                                                       : "RSS_OFF_FAILED");
      } else if (usbCommand == "RSSON" && !screenshotTransferActive) {
        ClockConfig &config = loopConfigSnapshot();
        config.rss.enabled = true;
        Serial.println(saveRuntimeConfig(config, true) ? "RSS_ON"
                                                       : "RSS_ON_FAILED");
      } else if ((usbCommand == "SKYON" || usbCommand == "SKYOFF") &&
                 !screenshotTransferActive) {
        ClockConfig &config = loopConfigSnapshot();
        config.sky.enabled = usbCommand == "SKYON";
        Serial.println(saveRuntimeConfig(config, true) ? "SKY_SET" : "SKY_SET_FAILED");
      } else if ((usbCommand == "PLANESON" || usbCommand == "PLANESOFF") &&
                 !screenshotTransferActive) {
        // Radar letadel bez webu, stejně jako RSSON/RSSOFF.
        ClockConfig &config = loopConfigSnapshot();
        config.planes.enabled = usbCommand == "PLANESON";
        Serial.println(saveRuntimeConfig(config, true) ? "PLANES_SET"
                                                       : "PLANES_SET_FAILED");
      } else if (usbCommand == "RSSFETCH" && !screenshotTransferActive) {
        // Probuzení kroku zpráv nuluje deadline, takže tohle opravdu vynutí
        // stažení i uprostřed nastaveného intervalu.
        netPollWake(rssJob);
        Serial.println("RSS_FETCH_REQUESTED");
      } else if (usbCommand == "RSSSHOW" && !screenshotTransferActive) {
        // Otevření sériem: připojení k portu desku resetuje, takže ručně
        // nalistovanou obrazovku by screenshot nikdy nezastihl.
        clockDashboardSetRssVisible(true);
        Serial.println("RSS_SHOWN");
      } else if (usbCommand == "FORECASTOFF" && !screenshotTransferActive) {
        // Záchranná brzda: obrazovka se dá vypnout i s nefunkčním webem.
        ClockConfig &config = loopConfigSnapshot();
        config.forecast.enabled = false;
        Serial.println(saveRuntimeConfig(config, true) ? "FORECAST_OFF"
                                                       : "FORECAST_OFF_FAILED");
      } else if (usbCommand == "FORECASTON" && !screenshotTransferActive) {
        ClockConfig &config = loopConfigSnapshot();
        config.forecast.enabled = true;
        Serial.println(saveRuntimeConfig(config, true) ? "FORECAST_ON"
                                                       : "FORECAST_ON_FAILED");
      } else if ((usbCommand == "CONTROLSON" || usbCommand == "CONTROLSOFF") &&
                 !screenshotTransferActive) {
        ClockConfig &config = loopConfigSnapshot();
        config.controls.enabled = usbCommand == "CONTROLSON";
        Serial.println(saveRuntimeConfig(config, true) ? "CONTROLS_SAVED"
                                                       : "CONTROLS_SAVE_FAILED");
      } else if (usbCommand.startsWith("RADARSERVER")) {
        // "RADARSERVER http://pocitac:18096/rain.json": snímky radaru do
        // restartu z jiného serveru (zkouška nové verze infra/rain bez
        // nasazení); samotné "RADARSERVER" vrátí adresu z nastavení.
        radarServerOverride = usbCommand.substring(strlen("RADARSERVER"));
        radarServerOverride.trim();
        applyRainAlertState(loopConfigSnapshot());
        Serial.println("RADAR_SERVER_SET");
      } else if ((usbCommand == "RADARCHMI" ||
                  usbCommand == "RADARRAINVIEWER") &&
                 !screenshotTransferActive) {
        // Zdroj radaru pro test obou cest kreslení bez webového formuláře.
        ClockConfig &config = loopConfigSnapshot();
        config.radarSource = usbCommand == "RADARCHMI"
                                 ? CLOCK_RADAR_SOURCE_CHMI
                                 : CLOCK_RADAR_SOURCE_RAINVIEWER;
        Serial.println(saveRuntimeConfig(config, true) ? "RADAR_SOURCE_SET"
                                                       : "RADAR_SOURCE_FAILED");
      } else if (usbCommand == "FORECASTFETCH" && !screenshotTransferActive) {
        // Probuzení kroku předpovědi nuluje deadline, takže tohle opravdu
        // vynutí stažení i uprostřed nastaveného intervalu.
        netPollWake(forecastJob);
        Serial.println("FORECAST_FETCH_REQUESTED");
      } else if (usbCommand == "FORECASTSHOW" && !screenshotTransferActive) {
        // Ze stejného důvodu jako RSSSHOW: připojení k portu desku resetuje,
        // takže ručně nalistovaná předpověď by screenshot nikdy nezastihl.
        clockDashboardSetForecastVisible(true);
        Serial.println("FORECAST_SHOWN");
      } else if (usbCommand == "CLOCKSHOW" && !screenshotTransferActive) {
        // Zpátky na ciferník pro screenshot: plán obrazovek může po startu
        // otevřít třeba agendu, takže by ciferník screenshot nezastihl.
        clockDashboardSetAgendaVisible(false);
        Serial.println("CLOCK_SHOWN");
      } else if (usbCommand == "AGENDASHOW" && !screenshotTransferActive) {
        // Ze stejného důvodu jako RSSSHOW: připojení k portu desku resetuje,
        // takže ručně nalistovaná agenda by screenshot nikdy nezastihl.
        clockDashboardSetAgendaVisible(true);
        Serial.println("AGENDA_SHOWN");
      } else if (usbCommand == "SCHOOLSHOW" && !screenshotTransferActive) {
        // Ze stejného důvodu jako RSSSHOW: připojení k portu desku resetuje.
        clockDashboardSetSchoolVisible(true);
        Serial.println("SCHOOL_SHOWN");
      } else if (usbCommand == "SCHOOLNEWS" && !screenshotTransferActive) {
        // Druhá stránka Školy pro screenshot: tažení prstu přes USB poslat nejde.
        clockDashboardSetSchoolVisible(true);
        Serial.println(clockDashboardSwipeSchool() ? "SCHOOL_NEWS_SHOWN"
                                                   : "SCHOOL_NEWS_UNAVAILABLE");
      } else if (usbCommand.startsWith("FORECASTSWIPE") && !screenshotTransferActive) {
        // Další stránka předpovědi pro screenshot, stejně jako SCHOOLNEWS:
        // "FORECASTSWIPE L" jako tažení doleva (dny), jinak doprava (minulost).
        clockDashboardSetForecastVisible(true);
        const bool left = usbCommand.endsWith("L");
        Serial.println(clockDashboardSwipeForecast(left ? 1 : -1)
                           ? "FORECAST_PAGE_SWITCHED"
                           : "FORECAST_PAGE_UNAVAILABLE");
      } else if (usbCommand.startsWith("TAP ") && !screenshotTransferActive) {
        // Klepnutí na souřadnice displeje, stejnou cestou jako prst: na
        // zprávách tak jde otevřít detail pro screenshot.
        char *rest = nullptr;
        const long x = strtol(usbCommand.c_str() + 4, &rest, 10);
        const long y = strtol(rest, nullptr, 10);
        handleShortTap(static_cast<int16_t>(x), static_cast<int16_t>(y));
        Serial.println(clockDashboardRssDetailOpen() ? "TAP_DONE_RSS_DETAIL"
                                                     : "TAP_DONE");
      } else if (usbCommand == "RSSBACK" && !screenshotTransferActive) {
        // Tažení prstu, kterým se z detailu zprávy vrací na seznam.
        Serial.println(clockDashboardSwipeRss() ? "RSS_LIST_SHOWN"
                                                : "RSS_DETAIL_NOT_OPEN");
      } else if (usbCommand == "SKYSHOW" && !screenshotTransferActive) {
        // Ze stejného důvodu jako RSSSHOW: připojení k portu desku resetuje,
        // takže ručně nalistovanou obrazovku by screenshot nikdy nezastihl.
        clockDashboardSetSkyVisible(true);
        Serial.println("SKY_SHOWN");
      } else if (usbCommand == "RADARSHOW" && !screenshotTransferActive) {
        // Ze stejného důvodu jako RSSSHOW: připojení k portu desku resetuje,
        // takže ručně nalistovaný radar by screenshot nikdy nezastihl.
        clockDashboardSetRadarVisible(true);
        Serial.println("RADAR_SHOWN");
      } else if (usbCommand == "PLANESSHOW" && !screenshotTransferActive) {
        // Ze stejného důvodu jako RSSSHOW: připojení k portu desku resetuje,
        // takže ručně nalistovaná letadla by screenshot nikdy nezastihl.
        clockDashboardSetPlanesVisible(true);
        Serial.println("PLANES_SHOWN");
      } else if (usbCommand == "PLANEPICK" && !screenshotTransferActive) {
        // Klepne na první letadlo: trefit pohyblivé letadlo přes TAP po
        // osmivteřinovém screenshotu je loterie.
        int16_t x = 0;
        int16_t y = 0;
        if (planeRadarServiceFirstPoint(x, y)) {
#if HODINY_BOARD_LCD7
          clockDashboardHandleSingleTap(static_cast<int16_t>(x - STAGE_X),
                                        static_cast<int16_t>(y + SCREEN_HEIGHT -
                                                             PLANE_RADAR_HEIGHT));
#else
          clockDashboardHandleSingleTap(x, y);
#endif
          Serial.println("PLANE_PICKED");
        } else {
          Serial.println("PLANE_NONE");
        }
      } else if (usbCommand == "TRAFFICSHOW" && !screenshotTransferActive) {
        // Ze stejného důvodu jako RSSSHOW: připojení k portu desku resetuje.
        // Viditelná doprava se hned ptá serveru, mapa přijde po stažení.
        clockDashboardSetTrafficVisible(true);
        applyTrafficState(runtimeConfig, true);
        Serial.println("TRAFFIC_SHOWN");
      } else if (usbCommand == "FAMILYSHOW" && !screenshotTransferActive) {
        clockDashboardSetFamilyNewsVisible(true);
        Serial.println("FAMILY_SHOWN");
      } else if (usbCommand == "RAINALERT" && !screenshotTransferActive) {
        // Přepnutí na radar na 15 s, jako by se blížil déšť: zkouška přednosti
        // před letadlem poblíž a novinkami z rodokmenu.
        rememberAlertReturnScreen();
        const bool shown = switchToScreen(loopConfigSnapshot(), CLOCK_SCREEN_RADAR);
        if (shown) rainAlertHeldUntil = millis() + 15000UL;
        Serial.println(shown ? "RAIN_ALERT_FORCED" : "RAIN_ALERT_REJECTED");
      } else if (usbCommand == "FAMILYALERT" && !screenshotTransferActive) {
        // Otevře novinky, jako by právě přišly; nic se o tom nezapíše.
        familyNewsForced = true;
        Serial.println("FAMILY_ALERT_FORCED");
      } else if (usbCommand == "CONTROLSSHOW" && !screenshotTransferActive) {
        clockDashboardSetControlsVisible(true);
        applyControlsState(runtimeConfig, true);
        Serial.println("CONTROLS_SHOWN");
      } else if (usbCommand.startsWith("CONTROLSPRESS") &&
                 !screenshotTransferActive) {
        // Stisk dlaždice podle pořadí (CONTROLSPRESS0), jako klepnutí prstem.
        const int index = usbCommand.substring(13).toInt();
        Serial.println(homeControlServicePress(static_cast<uint8_t>(index))
                           ? "CONTROLS_PRESSED"
                           : "CONTROLS_PRESS_REJECTED");
      } else if (usbCommand == "TRAFFICSWIPE" && !screenshotTransferActive) {
        // Další stránka dopravy pro screenshot, jako tažení prstem.
        clockDashboardSetTrafficVisible(true);
        Serial.println(clockDashboardSwipeTraffic(1) ? "TRAFFIC_PAGE_SWITCHED"
                                                     : "TRAFFIC_PAGE_UNAVAILABLE");
      } else if (usbCommand == "SATELLITESSHOW" && !screenshotTransferActive) {
        // Ze stejného důvodu jako RSSSHOW: připojení k portu desku resetuje.
        clockDashboardSetSatellitesVisible(true);
        Serial.println("SATELLITES_SHOWN");
      } else if (usbCommand == "NIGHTSKYSHOW" && !screenshotTransferActive) {
        // Druhá stránka družic pro screenshot, jako SCHOOLNEWS u školy.
        clockDashboardSetSatellitesVisible(true);
        clockDashboardSetSatellitesSkyPage(true);
        applySatellitesState(loopConfigSnapshot());
        displayedSatellitesGeneration = UINT32_MAX;
        Serial.println(clockDashboardSatellitesSkyPage() ? "NIGHT_SKY_SHOWN"
                                                         : "NIGHT_SKY_UNAVAILABLE");
      } else if (usbCommand.startsWith("RADARSOURCE") &&
                 !screenshotTransferActive) {
        // Přepnutí zdroje srážek bez webu, aby šly obě varianty porovnat.
        const long source = strtol(usbCommand.substring(11).c_str(), nullptr, 10);
        if (source < CLOCK_RADAR_SOURCE_CHMI ||
            source > CLOCK_RADAR_SOURCE_CHMI_MASKED) {
          Serial.println("RADAR_SOURCE_ERROR");
        } else {
          ClockConfig &config = loopConfigSnapshot();
          config.radarSource = static_cast<uint8_t>(source);
          Serial.println(saveRuntimeConfig(config, true) ? "RADAR_SOURCE_SET"
                                                         : "RADAR_SOURCE_FAILED");
        }
      } else if (usbCommand.startsWith("RSSITEMS") &&
                 !screenshotTransferActive) {
        const long items = strtol(usbCommand.substring(8).c_str(), nullptr, 10);
        if (items < CLOCK_RSS_MIN_ITEMS || items > CLOCK_RSS_MAX_ITEMS) {
          Serial.println("RSS_ITEMS_ERROR");
        } else {
          ClockConfig &config = loopConfigSnapshot();
          config.rss.itemCount = static_cast<uint8_t>(items);
          Serial.println(saveRuntimeConfig(config, true) ? "RSS_ITEMS_SET"
                                                         : "RSS_ITEMS_FAILED");
        }
      } else if (usbCommand == "WEBLOCK" && !screenshotTransferActive) {
        configurationWebLockForTest();
        Serial.println("WEB_CONFIG_LOCKED");
      } else if (usbCommand == "WEBUNLOCK" && !screenshotTransferActive) {
        configurationWebUnlockForTest();
        Serial.println("WEB_CONFIG_UNLOCKED");
      } else if (usbCommand.startsWith("TIMEOFFSET") &&
                 !screenshotTransferActive) {
        const String minutesText = usbCommand.substring(10);
        char *end = nullptr;
        const long minutes = strtol(minutesText.c_str(), &end, 10);
        if (end != minutesText.c_str() && *end == '\0' &&
            minutes >= -720 && minutes <= 720) {
          displayTimeOffsetSeconds = static_cast<int32_t>(minutes * 60L);
          lastDisplayedSecond = -1;
          Serial.printf("TIME_OFFSET_MINUTES=%ld\n", minutes);
        } else {
          Serial.println("TIME_OFFSET_ERROR");
        }
      }
      usbCommand = "";
    } else if (usbCommand.length() < 200) {
      // Delší kvůli adrese v RADARSERVER.
      usbCommand += character;
    } else {
      usbCommand = "";
    }
  }
#endif
}

void streamScreenshot() {
#if !FIRMWARE_RELEASE
  if (!screenshotTransferActive) return;
  if (!displayDriverStreamFramebufferChunk(Serial)) return;

  Serial.println();
  Serial.println("WSFB1_END");
  screenshotTransferActive = false;
  LCD_Resync();
#endif
}

void maintainDisplaySync() {
  LCD_MaintainSync();
  if (displayResyncAt == 0 ||
      static_cast<long>(millis() - displayResyncAt) < 0) {
    return;
  }
  LCD_Resync();
  displayResyncAt = 0;
}

void initializeNetworkTime() {
  configTzTime("CET-1CEST,M3.5.0/2,M10.5.0/3", "pool.ntp.org",
               "time.cloudflare.com");
  sntp_set_sync_interval(NTP_SYNC_INTERVAL_MS);
#if !FIRMWARE_RELEASE
#if HAS_WIFI_SECRETS
  Serial.println("Wi-Fi a NTP inicializovany");
#else
  Serial.println("Wi-Fi konfigurace chybi; cas zustava demonstracni");
#endif
#endif
}

void startMdns() {
  mdnsStarted = MDNS.begin(networkDeviceName);
  if (!mdnsStarted) return;
  MDNS.addService("http", "tcp", 80);
#if !FIRMWARE_RELEASE
  Serial.printf("Nastaveni: http://%s.local/\n", networkDeviceName);
#endif
}

void handleDeviceNameChanged(const char *name) {
  clockConfigCopy(networkDeviceName, sizeof(networkDeviceName), name);
  // DHCP jméno převezme router při dalším připojení k Wi-Fi.
  WiFi.setHostname(networkDeviceName);
  remoteConfigServiceSetDeviceName(networkDeviceName);
  mdnsRestartAt = (millis() + MDNS_RENAME_DELAY_MS) | 1;
}

void maintainNetworkTime() {
  const bool wifiConnected = WiFi.status() == WL_CONNECTED;
  if (!wifiConnected) {
    if (!displayedWifiIp.isEmpty()) {
      displayedWifiIp = "";
      clockDashboardSetWifiAddress("");
    }
    if (wifiWasConnected) clockDashboardSetWifiConnected(false);
    wifiWasConnected = false;
    return;
  }

  const String wifiIp = WiFi.localIP().toString();
  if (wifiIp != displayedWifiIp) {
    displayedWifiIp = wifiIp;
    clockDashboardSetWifiAddress(displayedWifiIp.c_str());
  }

  if (!wifiWasConnected) {
    wifiWasConnected = true;
    clockDashboardSetWifiConnected(true);
    displayResyncAt = millis() + 2000;
#if !FIRMWARE_RELEASE
    Serial.println("Wi-Fi pripojena, cekam na NTP");
    // Který přístupový bod a čí DHCP: cizí DHCP server v síti se jinak
    // pozná jen podle podivné adresy.
    Serial.printf("Wi-Fi %s bssid=%s ch=%d rssi=%d ip=%s mask=%s gw=%s dns=%s\n",
                  WiFi.SSID().c_str(), WiFi.BSSIDstr().c_str(), WiFi.channel(),
                  WiFi.RSSI(), WiFi.localIP().toString().c_str(),
                  WiFi.subnetMask().toString().c_str(),
                  WiFi.gatewayIP().toString().c_str(),
                  WiFi.dnsIP(0).toString().c_str());
#endif
    if (!mdnsStarted) startMdns();
  }
  if (mdnsRestartAt != 0 &&
      static_cast<long>(millis() - mdnsRestartAt) >= 0) {
    mdnsRestartAt = 0;
    if (mdnsStarted) MDNS.end();
    mdnsStarted = false;
    startMdns();
  }

  time_t now;
  time(&now);
  if (now < VALID_TIME_THRESHOLD) return;
  if (!timeWasSynchronized) {
    timeWasSynchronized = true;
    if (homeAssistantTaskHandle != nullptr) {
      xTaskNotifyGive(homeAssistantTaskHandle);
    }
    // Čas se právě synchronizoval, takže teď má smysl stáhnout zprávy: bez něj
    // by se u nich nedal spočítat místní čas vydání.
    netPollWake(rssJob);
    const ClockConfig &config = loopConfigSnapshot();
    const bool radarAvailable = clockConfigRadarAvailable(config);
    chmiRadarServiceSetActive(
        radarAvailable && clockDashboardRadarVisible(),
        radarAvailable && config.automaticRadarRotation,
        config.openMeteoLatitude, config.openMeteoLongitude,
        config.radarRadiusKm, config.radarFrameCount,
        config.radarMapOpacity, config.radarPauseSeconds,
        config.radarLegend, config.radarPrecipitation, config.radarSource);
    applyPlaneRadarState(config);
    applySatellitesState(config);
    applyTrafficState(config);
    applyControlsState(config);
    applyFamilyNewsState(config);
#if !FIRMWARE_RELEASE
    Serial.println("NTP synchronizovano");
#endif
  }

  time_t displayedNow = now;
#if !FIRMWARE_RELEASE
  displayedNow += displayTimeOffsetSeconds;
#endif
  struct tm localTime;
  localtime_r(&displayedNow, &localTime);
  if (localTime.tm_sec == lastDisplayedSecond) return;
  lastDisplayedSecond = localTime.tm_sec;

  const ClockConfig &config = loopConfigSnapshot();
  char timeText[6];
  snprintf(timeText, sizeof(timeText), config.showLeadingHourZero ? "%02d:%02d"
                                                                  : "%d:%02d",
           localTime.tm_hour, localTime.tm_min);
  clockDashboardSetTime(timeText);
  clockDashboardSetSecond(static_cast<uint8_t>(localTime.tm_sec));

  char dateText[64];
  const bool english = config.language == CLOCK_LANGUAGE_ENGLISH;
  const char *const *weekdays = english ? ENGLISH_WEEKDAYS : CZECH_WEEKDAYS;
  const char *const *months = english ? ENGLISH_MONTHS : CZECH_MONTHS;
  const uint8_t displayedDateFormat =
      activeAppearance.style == CLOCK_STYLE_ANALOG
          ? activeAppearance.analogDateFormat
          : config.dateFormat;
  switch (displayedDateFormat) {
    case CLOCK_DATE_FORMAT_HIDDEN:
      dateText[0] = '\0';
      break;
    case CLOCK_DATE_FORMAT_NUMERIC:
      if (english) {
        snprintf(dateText, sizeof(dateText), "%04d-%02d-%02d",
                 localTime.tm_year + 1900, localTime.tm_mon + 1,
                 localTime.tm_mday);
      } else {
        snprintf(dateText, sizeof(dateText), "%02d.%02d.%04d",
                 localTime.tm_mday, localTime.tm_mon + 1,
                 localTime.tm_year + 1900);
      }
      break;
    case CLOCK_DATE_FORMAT_DAY_MONTH:
      snprintf(dateText, sizeof(dateText), "%02d.%02d.",
               localTime.tm_mday, localTime.tm_mon + 1);
      break;
    case CLOCK_DATE_FORMAT_DAY_MONTH_YEAR:
      if (english)
        snprintf(dateText, sizeof(dateText), "%s %d, %d",
                 months[localTime.tm_mon], localTime.tm_mday,
                 localTime.tm_year + 1900);
      else
        snprintf(dateText, sizeof(dateText), "%d. %s %d", localTime.tm_mday,
                 months[localTime.tm_mon], localTime.tm_year + 1900);
      break;
    case CLOCK_DATE_FORMAT_WEEKDAY_DAY_MONTH_YEAR:
      if (english)
        snprintf(dateText, sizeof(dateText), "%s, %s %d, %d",
                 weekdays[localTime.tm_wday], months[localTime.tm_mon],
                 localTime.tm_mday, localTime.tm_year + 1900);
      else
        snprintf(dateText, sizeof(dateText), "%s, %d. %s %d",
                 weekdays[localTime.tm_wday], localTime.tm_mday,
                 months[localTime.tm_mon], localTime.tm_year + 1900);
      break;
    case CLOCK_DATE_FORMAT_WEEKDAY_DAY_MONTH:
    default:
      if (english)
        snprintf(dateText, sizeof(dateText), "%s, %s %d",
                 weekdays[localTime.tm_wday], months[localTime.tm_mon],
                 localTime.tm_mday);
      else
        snprintf(dateText, sizeof(dateText), "%s, %d. %s",
                 weekdays[localTime.tm_wday], localTime.tm_mday,
                 months[localTime.tm_mon]);
      break;
  }
  clockDashboardSetDate(dateText);

  // Jmeniny jsou český pojem, takže se ukazují jen u českého data. Tabulka je
  // pevná funkce kalendáře, počítá se přímo na zařízení bez sítě. Se skrytým
  // datem mizí i ony: samotné jméno bez data je na ciferníku bezprizorní.
  const bool namedayVisible =
      !english && displayedDateFormat != CLOCK_DATE_FORMAT_HIDDEN;
  clockDashboardSetNameday(
      namedayVisible ? czechNamedayFor(localTime.tm_mon + 1, localTime.tm_mday)
                     : nullptr);
}

void handleFirmwareUpdateLifecycle(bool updating) {
  weatherAnimationServiceSetFirmwareUpdateActive(updating);
  if (homeAssistantTaskHandle != nullptr) {
    if (updating) {
      vTaskSuspend(homeAssistantTaskHandle);
    } else {
      vTaskResume(homeAssistantTaskHandle);
    }
  }
  firmwareUpdateDisplayRequested = updating;
  if (updating) {
    displayResyncAt = 0;
    firmwareUpdateDisplayPresented = false;
    const unsigned long deadline = millis() + 1000;
    while (!firmwareUpdateDisplayPresented &&
           static_cast<long>(deadline - millis()) > 0) {
      delay(5);
    }
    firmwareUpdateBlackPresented = false;
    firmwareUpdateCountdownStartedAt = millis();
    firmwareUpdateCountdownStarted = true;
    const unsigned long blackDeadline = millis() + 7000;
    while (!firmwareUpdateBlackPresented &&
           static_cast<long>(blackDeadline - millis()) > 0) {
      delay(5);
    }
    // Necháme několik obnovovacích cyklů naplnit framebuffer i RGB bounce
    // buffery čistou černou ještě před prvním zápisem OTA do flash.
    delay(500);
    chmiRadarServicePrepareForFirmwareUpdate();
    planeRadarServicePrepareForFirmwareUpdate();
    satelliteServicePrepareForFirmwareUpdate();
    trafficServicePrepareForFirmwareUpdate();
    homeControlServicePrepareForFirmwareUpdate();
    familyNewsServicePrepareForFirmwareUpdate();
    lightningServicePrepareForFirmwareUpdate();
    rainAlertServicePrepareForFirmwareUpdate();
    weatherWarningServicePrepareForFirmwareUpdate();
    pushAlertsServicePrepareForFirmwareUpdate();
    remoteConfigServicePrepareForFirmwareUpdate();
  } else {
    chmiRadarServiceBegin();
    planeRadarServiceBegin();
    // Příprava na aktualizaci službu vypnula. Se schovanou obrazovkou by ji
    // nikdo nezapnul zpátky - callback viditelnosti se nezavolá - a radar by po
    // přerušené aktualizaci mlčel až do restartu, včetně vypadnutí ze střídání.
    applyPlaneRadarState(loopConfigSnapshot());
    satelliteServiceBegin();
    applySatellitesState(loopConfigSnapshot());
    trafficServiceBegin();
    applyTrafficState(loopConfigSnapshot());
    homeControlServiceBegin();
    applyControlsState(loopConfigSnapshot());
    familyNewsServiceBegin();
    applyFamilyNewsState(loopConfigSnapshot());
    // Ze stejného důvodu jako u letadel a družic: příprava na aktualizaci
    // úlohu zastavila a po přerušené aktualizaci by mlčela až do restartu.
    rainAlertServiceBegin();
    applyRainAlertState(loopConfigSnapshot());
    weatherWarningServiceBegin();
    applyWarningState(loopConfigSnapshot());
    pushAlertsServiceBegin();
    remoteConfigServiceBegin();
    firmwareUpdateCountdownStarted = false;
    firmwareUpdateBlackRequested = false;
    displayResyncAt = millis() + 500;
  }
}

void applyFirmwareUpdateDisplayRequest() {
  const bool requested = firmwareUpdateDisplayRequested;
  if (firmwareUpdateDisplayActive == requested) return;
  firmwareUpdateDisplayActive = requested;
  clockDashboardSetFirmwareUpdateActive(requested);
  if (!requested) clockDashboardSetFirmwareUpdateBlack(false);
}

void maintainAutomaticFirmwareUpdate() {
  if (!IS_RELEASE_FIRMWARE || !timeWasSynchronized ||
      WiFi.status() != WL_CONNECTED) {
    return;
  }
  const ClockConfig &config = loopConfigSnapshot();
  if (!config.automaticFirmwareUpdate) return;
  time_t now;
  time(&now);
  struct tm localTime;
  localtime_r(&now, &localTime);
  if (localTime.tm_hour < 4 ||
      (localTime.tm_hour == 4 && localTime.tm_min < 10)) {
    return;
  }
  const int dateKey = (localTime.tm_year + 1900) * 1000 + localTime.tm_yday;
  if (dateKey == lastAutomaticFirmwareCheckDate) return;
  if (firmwareUpdateServiceRequestCheck(true)) {
    lastAutomaticFirmwareCheckDate = dateKey;
  }
}

void maintainFirmwareDisplayStatus() {
  const unsigned long now = millis();
  if (firmwareDisplayInitialized &&
      now - lastFirmwareDisplayRefreshAt < 250) {
    return;
  }
  lastFirmwareDisplayRefreshAt = now;
  const FirmwareUpdateSnapshot snapshot = firmwareUpdateServiceSnapshot();
  if (firmwareDisplayInitialized &&
      strcmp(displayedFirmwareVersion, snapshot.currentVersion) == 0 &&
      displayedFirmwareUpdateAvailable == snapshot.updateAvailable) {
    return;
  }
  strlcpy(displayedFirmwareVersion, snapshot.currentVersion,
          sizeof(displayedFirmwareVersion));
  displayedFirmwareUpdateAvailable = snapshot.updateAvailable;
  firmwareDisplayInitialized = true;
  clockDashboardSetFirmwareVersion(displayedFirmwareVersion,
                                   displayedFirmwareUpdateAvailable);
}

bool extractJsonStringField(const String &payload, const char *key,
                            String &value) {
  const String quotedKey = String('"') + key + '"';
  const int keyPosition = payload.indexOf(quotedKey);
  if (keyPosition < 0) return false;
  const int colonPosition = payload.indexOf(':', keyPosition + quotedKey.length());
  const int openingQuote = payload.indexOf('"', colonPosition + 1);
  if (colonPosition < 0 || openingQuote < 0) return false;
  value = "";
  bool escaped = false;
  for (int index = openingQuote + 1; index < payload.length(); ++index) {
    const char character = payload[index];
    if (escaped) {
      value += character;
      escaped = false;
    } else if (character == '\\') {
      escaped = true;
    } else if (character == '"') {
      return true;
    } else {
      value += character;
    }
  }
  return false;
}

bool extractJsonNumberField(const String &payload, const char *key,
                            double &value) {
  const String quotedKey = String('"') + key + '"';
  int searchFrom = 0;
  while (true) {
    const int keyPosition = payload.indexOf(quotedKey, searchFrom);
    if (keyPosition < 0) return false;
    const int colonPosition =
        payload.indexOf(':', keyPosition + quotedKey.length());
    if (colonPosition < 0) return false;
    const char *start = payload.c_str() + colonPosition + 1;
    while (*start == ' ' || *start == '\t' || *start == '\r' ||
           *start == '\n' || *start == '[')
      ++start;
    char *end = nullptr;
    value = strtod(start, &end);
    if (end != start && std::isfinite(value)) return true;
    searchFrom = keyPosition + quotedKey.length();
  }
}

bool stateAsFloat(const String &state, float &value);
int weatherCodeForState(const String &state);

bool fetchOpenMeteo(const ClockConfig &config, ClockValues &values) {
  networkDiagnosticsBegin(NetworkDiagnosticKind::OpenMeteoRuntime);
  NetworkOperationGuard networkGuard(HOME_ASSISTANT_RESPONSE_TIMEOUT_MS);
  if (!networkGuard) {
    networkDiagnosticsEnd(NetworkDiagnosticKind::OpenMeteoRuntime, false,
                          HTTPC_ERROR_CONNECTION_REFUSED);
    return false;
  }
  String url = F("https://api.open-meteo.com/v1/forecast?latitude=");
  url += String(config.openMeteoLatitude, 5);
  url += F("&longitude=");
  url += String(config.openMeteoLongitude, 5);
  url += F("&current=temperature_2m,relative_humidity_2m,apparent_temperature,is_day,precipitation,rain,showers,snowfall,weather_code,cloud_cover,pressure_msl,surface_pressure,wind_speed_10m,wind_direction_10m,wind_gusts_10m,uv_index&daily=sunrise,sunset&timeformat=unixtime&timezone=auto&forecast_days=1");
  WiFiClientSecure client;
  client.setCACert(FIRMWARE_RELEASE_ROOT_CA);
  client.setHandshakeTimeout(NETWORK_TLS_HANDSHAKE_TIMEOUT_S);
  HTTPClient http;
  http.setConnectTimeout(HOME_ASSISTANT_CONNECT_TIMEOUT_MS);
  http.setTimeout(HOME_ASSISTANT_RESPONSE_TIMEOUT_MS);
  int status = HTTPC_ERROR_CONNECTION_REFUSED;
  String payload;
  if (http.begin(client, url)) {
    status = http.GET();
    if (status == HTTP_CODE_OK) payload = http.getString();
    http.end();
  }
  if (status != HTTP_CODE_OK) {
    networkDiagnosticsEnd(NetworkDiagnosticKind::OpenMeteoRuntime, false,
                          status);
    return false;
  }
  double number = 0;
  bool ok = extractJsonNumberField(payload, "weather_code", number);
  if (ok) values.weatherCode = weatherCodeFromWmo(lround(number));
  if (extractJsonNumberField(payload, "is_day", number)) {
    values.weatherIsDay = number >= 0.5;
    values.sunStateAvailable = true;
  }
  if (extractJsonNumberField(payload, "sunrise", number))
    values.nextSunriseTimestamp = static_cast<uint64_t>(number);
  if (extractJsonNumberField(payload, "sunset", number))
    values.nextSunsetTimestamp = static_cast<uint64_t>(number);
  if (values.nextSunriseTimestamp > 0 && values.nextSunsetTimestamp > 0) {
    const time_t now = time(nullptr);
    if (now >= VALID_TIME_THRESHOLD) {
      const time_t dayStarts =
          static_cast<time_t>(values.nextSunriseTimestamp) +
          config.sunriseOffsetMinutes * 60;
      const time_t dayEnds = static_cast<time_t>(values.nextSunsetTimestamp) +
                             config.sunsetOffsetMinutes * 60;
      values.weatherIsDay = now >= dayStarts && now < dayEnds;
      values.sunStateAvailable = true;
    }
  }
  // Stavový řádek radaru chce teplotu venku bez ohledu na to, co si majitel
  // nastavil do čtyř pozic ciferníku; odpověď ji nese vždycky.
  values.outsideTemperatureC =
      extractJsonNumberField(payload, "temperature_2m", number)
          ? static_cast<float>(number)
          : NAN;
  float *destinations[] = {&values.leftTemperatureC, &values.rightTemperatureC,
                           &values.metricAValue, &values.metricBValue};
  for (size_t index = 0; index < 4; ++index) {
    if (config.tmepSlots[index].enabled) continue;
    if (extractJsonNumberField(payload, config.openMeteoSlots[index].value,
                               number)) {
      *destinations[index] = static_cast<float>(number);
    } else {
      *destinations[index] = NAN;
      ok = false;
    }
  }
  values.homeAssistantOnline = false;
  networkDiagnosticsSetDetail(NetworkDiagnosticKind::OpenMeteoRuntime,
                              ok ? F("Aktuální data načtena")
                                 : F("Odpověď neobsahuje všechny hodnoty"));
  networkDiagnosticsEnd(NetworkDiagnosticKind::OpenMeteoRuntime, ok, status);
  return ok;
}

bool tmepSlotsEnabled(const ClockConfig &config) {
  for (const ClockTmepSlotConfig &slot : config.tmepSlots) {
    if (slot.enabled) return true;
  }
  return false;
}

struct TmepValuesContext {
  const ClockConfig &config;
  ClockValues &values;
  bool complete = true;
};

void applyTmepValues(const TmepCatalog &catalog, void *rawContext) {
  TmepValuesContext &context =
      *static_cast<TmepValuesContext *>(rawContext);
  float *destinations[] = {&context.values.leftTemperatureC,
                           &context.values.rightTemperatureC,
                           &context.values.metricAValue,
                           &context.values.metricBValue};
  for (size_t index = 0; index < 4; ++index) {
    const ClockTmepSlotConfig &slot = context.config.tmepSlots[index];
    if (!slot.enabled) continue;
    const TmepSensor *sensor = tmepFindSensor(catalog, slot.sensorId);
    const TmepValue *value =
        sensor == nullptr ? nullptr : tmepFindValue(*sensor, slot.field);
    if (value == nullptr || !value->available) {
      *destinations[index] = NAN;
      context.complete = false;
      continue;
    }
    *destinations[index] = value->value;
  }
}

bool fetchTmepValues(const ClockConfig &config, ClockValues &values) {
  TmepValuesContext context{config, values};
  int status = HTTPC_ERROR_CONNECTION_REFUSED;
  String error;
  if (!tmepFetchCatalog(config.tmepExportId, config.tmepExportKey,
                        applyTmepValues, &context,
                        NetworkDiagnosticKind::TmepRuntime, status, error)) {
    return false;
  }

  if (!context.complete) {
    networkDiagnosticsSetDetail(
        NetworkDiagnosticKind::TmepRuntime,
        F("Export neobsahuje všechny vybrané hodnoty."));
  }
  return context.complete;
}

// "unavailable"/"unknown" z HA: hodnoty z této entity se vymažou (ukáže se
// "--"), jinak by na hodinách nehybně visela poslední platná. 25. 10. 2026 tak
// po výpadku Netatmo ukazovaly den staré teploty. Slunce a světlo noci se
// nemažou: mají vlastní záložní výpočet a stav.
bool clearUnavailableHomeAssistantState(const ClockConfig &config,
                                        const String &entityId,
                                        const String &state,
                                        ClockValues &values) {
  if (state != "unavailable" && state != "unknown") return false;
  for (size_t index = 0; index < CLOCK_VALUE_SLOT_COUNT; ++index) {
    const ClockValueSlotConfig &slot = clockConfigValueSlot(config, index);
    if (entityId == slot.entityId) values.slotValues[index] = NAN;
    if (entityId == clockConfigValueSlotBatteryEntityId(config, index))
      values.slotBatteryPercent[index] = NAN;
  }
  if (entityId == config.radarStatusTemperatureEntityId)
    values.outsideTemperatureC = NAN;
  if (entityId == config.weatherEntityId) values.weatherCode = -1;
  if (entityId == config.leftSide.temperatureEntityId)
    values.leftTemperatureC = NAN;
  if (entityId == config.rightSide.temperatureEntityId)
    values.rightTemperatureC = NAN;
  if (entityId == config.metricA.entityId) values.metricAValue = NAN;
  if (entityId == config.metricB.entityId) values.metricBValue = NAN;
  return true;
}

// Zapíše odpojené čidlo ke všem slotům, které entitu používají. Vrací true,
// když je to entita baterie.
bool markSensorOffline(const ClockConfig &config, const char *entityId,
                       ClockValues &values) {
  bool battery = false;
  for (size_t index = 0; index < CLOCK_VALUE_SLOT_COUNT; ++index) {
    const ClockValueSlotConfig &slot = clockConfigValueSlot(config, index);
    if (!slot.enabled) continue;
    if (strcmp(slot.entityId, entityId) == 0)
      values.slotOfflineMask |= 1UL << index;
    if (strcmp(clockConfigValueSlotBatteryEntityId(config, index), entityId) == 0) {
      values.slotBatteryOfflineMask |= 1UL << index;
      battery = true;
    }
  }
  return battery;
}

bool applyHomeAssistantState(const ClockConfig &config, const String &entityId,
                             const String &state, ClockValues &values) {
  float number;
  // Sloty se plní nezávisle na řetězci níže: jedna entita může krmit zároveň
  // starou pozici (metricA) i slot obrazovky CLOCK_STYLE_VALUES.
  bool filledSlot = false;
  if (stateAsFloat(state, number)) {
    for (size_t index = 0; index < CLOCK_VALUE_SLOT_COUNT; ++index) {
      const ClockValueSlotConfig &slot = clockConfigValueSlot(config, index);
      if (!slot.enabled || slot.entityId[0] == '\0') continue;
      if (entityId != slot.entityId) continue;
      values.slotValues[index] = number;
      filledSlot = true;
    }
    // Entita baterie slotu; jedna entita může hlídat víc slotů téhož čidla.
    for (size_t index = 0; index < CLOCK_VALUE_SLOT_COUNT; ++index) {
      const ClockValueSlotConfig &slot = clockConfigValueSlot(config, index);
      const char *batteryEntityId =
          clockConfigValueSlotBatteryEntityId(config, index);
      if (!slot.enabled || batteryEntityId[0] == '\0') continue;
      if (entityId != batteryEntityId) continue;
      values.slotBatteryPercent[index] = number;
      filledSlot = true;
    }
  }
  // Teplota pro radar se plní nezávisle na řetězci níže, stejně jako sloty:
  // jedna entita může krmit zároveň pozici na ciferníku i stavový řádek.
  bool filledRadarTemperature = false;
  if (config.radarStatusTemperatureEntityId[0] != '\0' &&
      entityId == config.radarStatusTemperatureEntityId &&
      stateAsFloat(state, number)) {
    values.outsideTemperatureC = number;
    filledRadarTemperature = true;
  }
  if (entityId == config.weatherEntityId) {
    values.weatherCode = weatherCodeForState(state);
  } else if (entityId == config.leftSide.temperatureEntityId &&
             stateAsFloat(state, number)) {
    values.leftTemperatureC = number;
  } else if (entityId == config.rightSide.temperatureEntityId &&
             stateAsFloat(state, number)) {
    values.rightTemperatureC = number;
  } else if (entityId == config.metricA.entityId && stateAsFloat(state, number)) {
    values.metricAValue = number;
  } else if (entityId == config.metricB.entityId && stateAsFloat(state, number)) {
    values.metricBValue = number;
  } else if (entityId == config.sunEntityId &&
             (state == "above_horizon" || state == "below_horizon")) {
    values.weatherIsDay = state == "above_horizon";
    values.sunStateAvailable = true;
  } else if (entityId == config.dayNightLightEntityId &&
             (state == "on" || state == "off")) {
    values.dayNightLightOn = state == "on";
    values.dayNightLightStateAvailable = true;
  } else {
    return filledSlot || filledRadarTemperature;
  }
  return true;
}

bool shouldRetryHomeAssistantRequest(int status) {
  return status <= 0 || status == 408 || status == 429 ||
         status >= 500;
}

bool requestHomeAssistantState(NetworkClient &client,
                               const ClockConfig &config,
                               const char *entityId, String &payload,
                               int &lastStatus) {
  if (entityId[0] == '\0') return false;
  NetworkOperationGuard networkGuard(HOME_ASSISTANT_RESPONSE_TIMEOUT_MS);
  if (!networkGuard) {
    lastStatus = HTTPC_ERROR_CONNECTION_REFUSED;
    return false;
  }
  const String url = String(config.homeAssistantUrl) + "/api/states/" + entityId;
  for (uint8_t attempt = 0; attempt < HOME_ASSISTANT_REQUEST_ATTEMPTS;
       ++attempt) {
    HTTPClient http;
    http.setConnectTimeout(HOME_ASSISTANT_CONNECT_TIMEOUT_MS);
    http.setTimeout(HOME_ASSISTANT_RESPONSE_TIMEOUT_MS);
    http.setReuse(true);
    if (!http.begin(client, url)) {
      lastStatus = HTTPC_ERROR_CONNECTION_REFUSED;
    } else {
      http.addHeader("Authorization",
                     String("Bearer ") + config.homeAssistantToken);
      http.addHeader("Accept", "application/json");
      lastStatus = http.GET();
      if (lastStatus == HTTP_CODE_OK) payload = http.getString();
      http.end();
      if (lastStatus == HTTP_CODE_OK) return true;
    }
    if (!shouldRetryHomeAssistantRequest(lastStatus) ||
        attempt + 1 >= HOME_ASSISTANT_REQUEST_ATTEMPTS) {
      break;
    }
    delay(HOME_ASSISTANT_REQUEST_RETRY_DELAY_MS);
  }
  return false;
}

bool parseIso8601Timestamp(const String &value, time_t &timestamp) {
  if (value.length() < 19) return false;
  int year = 0;
  int month = 0;
  int day = 0;
  int hour = 0;
  int minute = 0;
  int second = 0;
  if (sscanf(value.c_str(), "%4d-%2d-%2dT%2d:%2d:%2d", &year, &month, &day,
             &hour, &minute, &second) != 6) {
    return false;
  }
  const char *end = value.c_str() + 19;
  while ((*end >= '0' && *end <= '9') || *end == '.') ++end;
  long offsetSeconds = 0;
  if (*end == '+' || *end == '-') {
    const int direction = *end == '+' ? 1 : -1;
    int hours = 0;
    int minutes = 0;
    if (sscanf(end + 1, "%2d:%2d", &hours, &minutes) != 2) return false;
    offsetSeconds = direction * (hours * 3600L + minutes * 60L);
  } else if (*end != 'Z' && *end != '\0') {
    return false;
  }
  year -= month <= 2;
  const int era = (year >= 0 ? year : year - 399) / 400;
  const unsigned yearOfEra = static_cast<unsigned>(year - era * 400);
  const unsigned dayOfYear =
      (153U * static_cast<unsigned>(month + (month > 2 ? -3 : 9)) + 2U) /
          5U +
      static_cast<unsigned>(day - 1);
  const unsigned dayOfEra =
      yearOfEra * 365U + yearOfEra / 4U - yearOfEra / 100U + dayOfYear;
  const int64_t daysSinceEpoch =
      static_cast<int64_t>(era) * 146097 + dayOfEra - 719468;
  timestamp = static_cast<time_t>(daysSinceEpoch * 86400 + hour * 3600 +
                                  minute * 60 + second - offsetSeconds);
  return timestamp > 0;
}

bool previousLocalDayTimestamp(time_t nextTimestamp,
                               time_t &previousTimestamp) {
  if (nextTimestamp <= 0) return false;
  struct tm localTransition;
  if (localtime_r(&nextTimestamp, &localTransition) == nullptr) return false;
  --localTransition.tm_mday;
  localTransition.tm_isdst = -1;
  previousTimestamp = mktime(&localTransition);
  return previousTimestamp > 0 && previousTimestamp < nextTimestamp;
}

// Texty atributů jsou prázdné, když je odpověď nenese; čas se pak nepřečte
// stejně jako u chybějícího klíče.
bool applySunStateFields(const ClockConfig &config, const String &state,
                         const String &sunriseText, const String &sunsetText,
                         const String &lastChangedText, ClockValues &values) {
  values.sunStateAvailable = false;
  if (state != "above_horizon" && state != "below_horizon") return false;
  time_t sunrise = 0;
  time_t sunset = 0;
  if (parseIso8601Timestamp(sunriseText, sunrise)) {
    values.nextSunriseTimestamp = static_cast<uint64_t>(sunrise);
  }
  if (parseIso8601Timestamp(sunsetText, sunset)) {
    values.nextSunsetTimestamp = static_cast<uint64_t>(sunset);
  }
  const bool horizonIsDay = state == "above_horizon";
  time_t lastChanged = 0;
  time_t expectedCompletedTransition = 0;
  const time_t nextSameTransition = horizonIsDay ? sunrise : sunset;
  const time_t nextUpcomingTransition = horizonIsDay ? sunset : sunrise;
  const time_t now = time(nullptr);
  const bool lastChangedAvailable =
      parseIso8601Timestamp(lastChangedText, lastChanged);
  const bool expectedCompletedTransitionAvailable = previousLocalDayTimestamp(
      nextSameTransition, expectedCompletedTransition);
  int64_t completedTransition = 0;
  const bool completedTransitionAvailable =
      clockSelectCompletedTransitionTimestamp(
          lastChangedAvailable, static_cast<int64_t>(lastChanged),
          expectedCompletedTransitionAvailable,
          static_cast<int64_t>(expectedCompletedTransition),
          completedTransition);
  const bool nextTransitionAvailable = nextUpcomingTransition > 0;
  const ClockSunDecision decision = clockEvaluateSunDecision(
      horizonIsDay, config.sunriseOffsetMinutes, config.sunsetOffsetMinutes,
      static_cast<int64_t>(now), completedTransitionAvailable,
      completedTransition, nextTransitionAvailable,
      static_cast<int64_t>(nextUpcomingTransition));
  if (decision == ClockSunDecision::Unavailable) return false;
  values.weatherIsDay = decision == ClockSunDecision::Day;
  values.sunStateAvailable = true;
  return true;
}

bool applySunState(const ClockConfig &config, const String &payload,
                   const String &state, ClockValues &values) {
  String sunriseText;
  String sunsetText;
  String lastChangedText;
  if (!extractJsonStringField(payload, "next_rising", sunriseText))
    sunriseText = "";
  if (!extractJsonStringField(payload, "next_setting", sunsetText))
    sunsetText = "";
  if (!extractJsonStringField(payload, "last_changed", lastChangedText))
    lastChangedText = "";
  return applySunStateFields(config, state, sunriseText, sunsetText,
                             lastChangedText, values);
}

// Přijímá odpověď šablony do pevného bufferu. Nad kapacitu přestane přijímat
// a nahlásí přetečení, aby se useknutá odpověď nevydávala za úplnou.
class HomeAssistantTemplateSink : public Print {
 public:
  HomeAssistantTemplateSink(uint8_t *buffer, size_t capacity)
      : buffer_(buffer), capacity_(capacity) {}

  size_t write(uint8_t value) override { return write(&value, 1); }

  size_t write(const uint8_t *data, size_t size) override {
    const size_t remaining = capacity_ - length_;
    const size_t accepted = size < remaining ? size : remaining;
    if (accepted > 0) memcpy(buffer_ + length_, data, accepted);
    length_ += accepted;
    if (accepted != size) overflowed_ = true;
    return accepted;
  }

  size_t length() const { return length_; }
  bool overflowed() const { return overflowed_; }

 private:
  uint8_t *buffer_;
  size_t capacity_;
  size_t length_ = 0;
  bool overflowed_ = false;
};

// Buffer dotazu i odpovědi šablony. Bere se jednou a drží se po celý běh:
// po hodinách běhu by se blok téhle velikosti v rozdrobené PSRAM nemusel
// najít. Když se nepodaří hned, zkusí se to při dalším obnovení a do té doby
// se čte po entitách.
uint8_t *homeAssistantTemplateBuffer() {
  static uint8_t *buffer = nullptr;
  if (buffer == nullptr) {
    buffer = static_cast<uint8_t *>(heap_caps_malloc(
        HA_TEMPLATE_BUFFER_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  }
  return buffer;
}

// Otisk adresy a tokenu, aby se po jejich změně šablona zkusila hned znovu.
uint32_t homeAssistantTemplateConfigHash(const ClockConfig &config) {
  uint32_t hash = 2166136261u;
  for (const char *text : {config.homeAssistantUrl, config.homeAssistantToken}) {
    for (const char *cursor = text; *cursor != '\0'; ++cursor) {
      hash = (hash ^ static_cast<uint8_t>(*cursor)) * 16777619u;
    }
    hash = (hash ^ 0xFFu) * 16777619u;
  }
  return hash;
}

uint32_t homeAssistantTemplateBlockedHash = 0;
unsigned long homeAssistantTemplateBlockedAt = 0;
bool homeAssistantTemplateBlocked = false;

enum class HomeAssistantTemplateResult : uint8_t {
  Ok,
  // HA nedostupný (spojení, zámek sítě): dotazy po entitách by dopadly
  // stejně, jen mnohokrát pomaleji.
  Unreachable,
  // HA odpověděl, ale šablona nepomohla: zkusí se dotazy po entitách.
  Failed,
};

// Všechny entity jedním POST /api/template. Při Ok jsou v `entities` údaje
// pro každou pozici seznamu a ukazují do bufferu šablony.
HomeAssistantTemplateResult requestHomeAssistantTemplate(
    NetworkClient &client, const ClockConfig &config,
    const char *const *entityIds, size_t entityCount,
    HaTemplateEntity *entities, int &lastStatus) {
  if (homeAssistantTemplateBlocked) {
    if (homeAssistantTemplateBlockedHash ==
            homeAssistantTemplateConfigHash(config) &&
        millis() - homeAssistantTemplateBlockedAt <
            HOME_ASSISTANT_TEMPLATE_RETRY_MS) {
      return HomeAssistantTemplateResult::Failed;
    }
    homeAssistantTemplateBlocked = false;
  }
  uint8_t *buffer = homeAssistantTemplateBuffer();
  if (buffer == nullptr) return HomeAssistantTemplateResult::Failed;
  NetworkOperationGuard networkGuard(HOME_ASSISTANT_RESPONSE_TIMEOUT_MS);
  if (!networkGuard) {
    lastStatus = HTTPC_ERROR_CONNECTION_REFUSED;
    return HomeAssistantTemplateResult::Unreachable;
  }
  const String url = String(config.homeAssistantUrl) + "/api/template";
  char *text = reinterpret_cast<char *>(buffer);
  for (uint8_t attempt = 0; attempt < HOME_ASSISTANT_REQUEST_ATTEMPTS;
       ++attempt) {
    // Tělo se skládá znovu před každým pokusem: odpověď předchozího ho
    // v bufferu mohla přepsat. Pozice 5 je entita slunce.
    const size_t bodyLength = haTemplateBuildRequest(
        entityIds, entityCount, 5, text, HA_TEMPLATE_BUFFER_BYTES);
    if (bodyLength == 0) return HomeAssistantTemplateResult::Failed;
    HTTPClient http;
    http.setConnectTimeout(HOME_ASSISTANT_CONNECT_TIMEOUT_MS);
    http.setTimeout(HOME_ASSISTANT_RESPONSE_TIMEOUT_MS);
    http.setReuse(true);
    httpDownloadPrepare(http);
    bool parsed = false;
    if (!http.begin(client, url)) {
      lastStatus = HTTPC_ERROR_CONNECTION_REFUSED;
    } else {
      http.addHeader("Authorization",
                     String("Bearer ") + config.homeAssistantToken);
      http.addHeader("Accept", "application/json");
      http.addHeader("Content-Type", "application/json");
      lastStatus = http.POST(buffer, bodyLength);
      if (lastStatus == HTTP_CODE_OK) {
        HomeAssistantTemplateSink sink(buffer, HA_TEMPLATE_BUFFER_BYTES);
        const int read = httpDownloadBody(http, sink,
                                          HOME_ASSISTANT_RESPONSE_TIMEOUT_MS);
        parsed = read >= 0 && !sink.overflowed() &&
                 haTemplateParseResponse(text, sink.length(), entityIds,
                                         entityCount, entities);
        if (!parsed) {
          Serial.printf("[HA] odpoved sablony nepouzitelna (%d, %s)\n", read,
                        sink.overflowed() ? "preteceni" : "obsah");
        }
      }
      http.end();
    }
    if (parsed) return HomeAssistantTemplateResult::Ok;
    // Odpověď 200, ze které nic nejde přečíst, se opakováním nespraví.
    if (lastStatus == HTTP_CODE_OK) return HomeAssistantTemplateResult::Failed;
    if (!shouldRetryHomeAssistantRequest(lastStatus) ||
        attempt + 1 >= HOME_ASSISTANT_REQUEST_ATTEMPTS) {
      break;
    }
    delay(HOME_ASSISTANT_REQUEST_RETRY_DELAY_MS);
  }
  if (lastStatus <= 0) return HomeAssistantTemplateResult::Unreachable;
  // 400 chyba šablony, 401/403 token bez práv administrátora (šablony je
  // vyžadují), 404/405 HA bez šablon: s tímto nastavením se nic nezmění.
  if (lastStatus == 400 || lastStatus == 401 || lastStatus == 403 ||
      lastStatus == 404 || lastStatus == 405) {
    homeAssistantTemplateBlocked = true;
    homeAssistantTemplateBlockedHash = homeAssistantTemplateConfigHash(config);
    homeAssistantTemplateBlockedAt = millis();
    Serial.printf("[HA] /api/template vraci %d, entity se ctou po jedne\n",
                  lastStatus);
  }
  return HomeAssistantTemplateResult::Failed;
}

bool fetchHomeAssistantStates(NetworkClient &client, const ClockConfig &config,
                              ClockValues &values, bool includeBatteries) {
  networkDiagnosticsBegin(NetworkDiagnosticKind::HomeAssistantRuntime);
  // Osm pevných entit plus entity zapnutých slotů a jednou za čas i entity
  // jejich baterií. Duplicity se vynechají, aby se stejný senzor nestahoval
  // dvakrát.
  const char *entityIds[8 + 2 * CLOCK_VALUE_SLOT_COUNT] = {
      config.weatherEntityId,
      config.leftSide.temperatureEntityId,
      config.rightSide.temperatureEntityId,
      config.metricA.entityId,
      config.metricB.entityId,
      config.sunEntityId,
      config.dayNightLightEntityId,
      // Teplota do stavového řádku radaru. Leží až za entitou SUN, aby index
      // 5 níže dál ukazoval na ni.
      config.radarStatusTemperatureEntityId,
  };
  size_t entityCount = 8;
  for (size_t index = 0; index < CLOCK_VALUE_SLOT_COUNT; ++index) {
    const ClockValueSlotConfig &slot = clockConfigValueSlot(config, index);
    if (!slot.enabled || slot.entityId[0] == '\0') continue;
    bool alreadyListed = false;
    for (size_t listed = 0; listed < entityCount; ++listed) {
      if (strcmp(entityIds[listed], slot.entityId) == 0) {
        alreadyListed = true;
        break;
      }
    }
    if (!alreadyListed) entityIds[entityCount++] = slot.entityId;
  }
  for (size_t index = 0; index < CLOCK_VALUE_SLOT_COUNT; ++index) {
    const ClockValueSlotConfig &slot = clockConfigValueSlot(config, index);
    const char *batteryEntityId =
        clockConfigValueSlotBatteryEntityId(config, index);
    if (!slot.enabled || batteryEntityId[0] == '\0') {
      // Bez entity nesmí u slotu viset baterie z dřívějšího nastavení.
      values.slotBatteryPercent[index] = NAN;
      values.slotBatteryOfflineMask &= ~(1UL << index);
      continue;
    }
    if (!includeBatteries) continue;
    bool alreadyListed = false;
    for (size_t listed = 0; listed < entityCount; ++listed) {
      if (strcmp(entityIds[listed], batteryEntityId) == 0) {
        alreadyListed = true;
        break;
      }
    }
    if (!alreadyListed) entityIds[entityCount++] = batteryEntityId;
  }
  values.sunStateAvailable = false;
  values.dayNightLightStateAvailable = false;
  // Bez vybrané entity nemá stavový řádek radaru odkud teplotu vzít; stará
  // hodnota by tam jinak visela dál a tvářila se jako aktuální.
  if (config.radarStatusTemperatureEntityId[0] == '\0')
    values.outsideTemperatureC = NAN;
  uint8_t configuredCount = 0;
  uint8_t successfulCount = 0;
  uint8_t unavailableCount = 0;
  uint8_t offlineCount = 0;
  int lastStatus = 0;

  // Nejdřív všechny entity jedním dotazem na šablonu.
  // Statické: přes 4 kB by zbytečně ukrajovaly ze zásobníku úlohy.
  static HaTemplateEntity entities[sizeof(entityIds) / sizeof(entityIds[0])];
  const HomeAssistantTemplateResult templateResult =
      requestHomeAssistantTemplate(client, config, entityIds, entityCount,
                                   entities, lastStatus);
  const bool viaTemplate = templateResult == HomeAssistantTemplateResult::Ok;
  if (viaTemplate) {
    values.slotOfflineMask = 0;
    if (includeBatteries) values.slotBatteryOfflineMask = 0;
    // Stav může mít až 255 znaků (strop HA), časy slunce jsou krátké.
    static char state[256];
    static char sunrise[HA_TEMPLATE_ATTRIBUTE_MAX_CHARS + 1];
    static char sunset[HA_TEMPLATE_ATTRIBUTE_MAX_CHARS + 1];
    static char lastChanged[48];
    for (size_t index = 0; index < entityCount; ++index) {
      if (entityIds[index][0] == '\0') continue;
      ++configuredCount;
      // Entita, kterou HA nezná, v odpovědi chybí; dřív to byla 404.
      const HaTemplateEntity &entity = entities[index];
      if (!entity.found) continue;
      haTemplateCopyText(entity.state, state, sizeof(state));
      bool applied = false;
      if (index == 5) {
        haTemplateCopyText(entity.nextRising, sunrise, sizeof(sunrise));
        haTemplateCopyText(entity.nextSetting, sunset, sizeof(sunset));
        haTemplateCopyText(entity.lastChanged, lastChanged,
                           sizeof(lastChanged));
        applied = applySunStateFields(config, String(state), String(sunrise),
                                      String(sunset), String(lastChanged),
                                      values);
      } else if (entity.offline) {
        // Hodnota odpojeného čidla se maže jako "unavailable"; stav baterie
        // zůstává, ať je vidět proč.
        if (!markSensorOffline(config, entityIds[index], values))
          clearUnavailableHomeAssistantState(config, entityIds[index],
                                             "unavailable", values);
        else
          applyHomeAssistantState(config, entityIds[index], String(state),
                                  values);
        ++offlineCount;
        applied = true;
      } else if (clearUnavailableHomeAssistantState(config, entityIds[index],
                                                    String(state), values)) {
        ++unavailableCount;
      } else {
        applied = applyHomeAssistantState(config, entityIds[index],
                                          String(state), values);
      }
      if (applied) ++successfulCount;
    }
  } else if (templateResult == HomeAssistantTemplateResult::Failed) {
    // Jednotlivé dotazy odpojení neprozradí; starý příznak by tu uvízl.
    values.slotOfflineMask = 0;
    values.slotBatteryOfflineMask = 0;
    // Šablona nejde (typicky token bez práv administrátora): po jedné jako
    // dřív.
    for (size_t index = 0; index < entityCount; ++index) {
      if (entityIds[index][0] == '\0') continue;
      ++configuredCount;
      // Zámek sítě se bere zvlášť pro každou entitu. Bez pauzy po jeho
      // uvolnění si ho tahle smyčka vezme zpátky dřív, než se probuzený
      // čekatel vůbec dostane ke slovu, a kontrola firmware nebo zprávy
      // vyprší i po deseti pokusech. Krátký spánek dá frontu čekatelů
      // dopředu.
      if (configuredCount > 1) delay(HOME_ASSISTANT_ENTITY_YIELD_MS);
      String payload;
      if (!requestHomeAssistantState(client, config, entityIds[index],
                                     payload, lastStatus)) {
        continue;
      }
      String state;
      if (!extractJsonStringField(payload, "state", state)) continue;
      bool applied = false;
      if (index == 5) {
        applied = applySunState(config, payload, state, values);
      } else if (clearUnavailableHomeAssistantState(config, entityIds[index],
                                                    state, values)) {
        ++unavailableCount;
      } else {
        applied =
            applyHomeAssistantState(config, entityIds[index], state, values);
      }
      if (applied) ++successfulCount;
    }
  } else {
    for (size_t index = 0; index < entityCount; ++index) {
      if (entityIds[index][0] != '\0') ++configuredCount;
    }
  }
  // Nedostupné entity jsou také odpověď HA: když vypadne integrace se všemi
  // entitami hodin, HA běží dál a ikona má být oranžová, ne červená.
  const bool apiResponded = successfulCount > 0 || unavailableCount > 0;
  values.homeAssistantDegraded =
      apiResponded && unavailableCount * 4 >= configuredCount;
  String detail = String(successfulCount) + '/' + configuredCount;
  detail += viaTemplate ? F(" entit načteno šablonou") : F(" entit načteno");
  if (unavailableCount > 0) {
    detail += F(", nedostupných ");
    detail += unavailableCount;
  }
  if (offlineCount > 0) {
    detail += F(", odpojených ");
    detail += offlineCount;
  }
  if (!apiResponded && lastStatus != 0) {
    detail += F(", poslední výsledek ");
    detail += lastStatus;
  }
  networkDiagnosticsSetDetail(NetworkDiagnosticKind::HomeAssistantRuntime,
                              detail);
  networkDiagnosticsEnd(NetworkDiagnosticKind::HomeAssistantRuntime,
                        apiResponded,
                        apiResponded ? HTTP_CODE_OK : lastStatus);
  return apiResponded;
}

bool fetchHomeAssistantStates(const ClockConfig &config, ClockValues &values,
                              bool includeBatteries) {
  if (config.homeAssistantUrl[0] == '\0' ||
      config.homeAssistantToken[0] == '\0') {
    return false;
  }
  if (String(config.homeAssistantUrl).startsWith("https://")) {
    WiFiClientSecure client;
    client.setInsecure();
    client.setHandshakeTimeout(NETWORK_TLS_HANDSHAKE_TIMEOUT_S);
    return fetchHomeAssistantStates(client, config, values, includeBatteries);
  }
  WiFiClient client;
  return fetchHomeAssistantStates(client, config, values, includeBatteries);
}

#if HODINY_BOARD_LCD7
// Průběh hodnot za 24 h z historie Home Assistantu, aby dlaždice 7" měly
// graf hned po startu, ne až za den. Jedna entita na dotaz; odpověď (u čidla
// měnícího se každou minutu desítky kB) se čte po kouscích (HaHistoryBuckets).
// Bit = hodnota, která průběh ještě nemá. Čte se jen ta, takže další pokus
// dožene, co minule nevyšlo (obsazená síť po startu, výpadek HA).
static_assert(CLOCK_VALUE_SLOT_COUNT <= 32, "historyMissing má 32 bitů");
constexpr uint32_t HISTORY_ALL_MISSING = 0xFFFFFFFFUL;
uint32_t historyMissing = HISTORY_ALL_MISSING;

void streamHomeAssistantHistory(NetworkClient &client, const ClockConfig &config) {
  constexpr size_t POINTS = 96;
  constexpr int64_t STEP = 15 * 60;
  const time_t now = time(nullptr);
  if (now < VALID_TIME_THRESHOLD) return;
  const int64_t start = static_cast<int64_t>(now) - POINTS * STEP;
  const time_t startTime = static_cast<time_t>(start);
  struct tm utc;
  gmtime_r(&startTime, &utc);
  char startText[24];
  strftime(startText, sizeof(startText), "%Y-%m-%dT%H:%M:%SZ", &utc);
  static float buckets[POINTS];
  // Min a max od místní půlnoci, jako je počítá Home Assistant.
  struct tm local;
  localtime_r(&now, &local);
  local.tm_hour = 0;
  local.tm_min = 0;
  local.tm_sec = 0;
  local.tm_isdst = -1;
  const int64_t midnight = static_cast<int64_t>(mktime(&local));
  for (size_t slotIndex = 0; slotIndex < CLOCK_VALUE_SLOT_COUNT; ++slotIndex) {
    const ClockValueSlotConfig &slot = clockConfigValueSlot(config, slotIndex);
    const uint32_t bit = 1UL << slotIndex;
    if ((historyMissing & bit) == 0) continue;
    if (!slot.enabled || slot.entityId[0] == '\0') {
      historyMissing &= ~bit;
      continue;
    }
    NetworkOperationGuard networkGuard(HOME_ASSISTANT_RESPONSE_TIMEOUT_MS);
    if (!networkGuard) return;
    const String url = String(config.homeAssistantUrl) + "/api/history/period/" +
                       startText + "?filter_entity_id=" + slot.entityId +
                       "&minimal_response&no_attributes";
    HTTPClient http;
    http.useHTTP10(true);  // bez chunked kódování, tělo jde rovnou ze socketu
    http.setConnectTimeout(HOME_ASSISTANT_CONNECT_TIMEOUT_MS);
    http.setTimeout(HOME_ASSISTANT_RESPONSE_TIMEOUT_MS);
    if (!http.begin(client, url)) continue;
    http.addHeader("Authorization", String("Bearer ") + config.homeAssistantToken);
    http.addHeader("Accept", "application/json");
    if (http.GET() != HTTP_CODE_OK) {
      http.end();
      continue;
    }
    const int expected = http.getSize();
    int received = 0;
    HaHistoryBuckets parser(start, STEP, POINTS);
    parser.setRangeFrom(midnight);
    NetworkClient *stream = http.getStreamPtr();
    char chunk[512];
    unsigned long lastDataAt = millis();
    // Historie nemá strop velikosti a čte se, dokud server posílá; bez
    // celkového stropu by ji pomalý přenos mohl táhnout libovolně dlouho.
    const DownloadDeadline deadline(millis(), DOWNLOAD_LARGE_BUDGET_MS);
    bool expired = false;
    while (http.connected() || stream->available()) {
      if (deadline.expired(millis())) {
        expired = true;
        break;
      }
      const int available = stream->available();
      if (available <= 0) {
        if (millis() - lastDataAt > HOME_ASSISTANT_RESPONSE_TIMEOUT_MS) break;
        delay(5);
        continue;
      }
      const int read = stream->readBytes(chunk, std::min<int>(available, sizeof(chunk)));
      if (read <= 0) break;
      parser.feed(chunk, static_cast<size_t>(read));
      received += read;
      lastDataAt = millis();
    }
    http.end();
    // Useknutá historie by vypadala jako celá, jen kratší.
    if (expired || received == 0 || (expected > 0 && received < expected)) continue;
    // Prázdná historie je taky odpověď: entita za 24 h nic neposlala.
    historyMissing &= ~bit;
    const size_t records = parser.finish(buckets);
    if (records > 0)
      clockDashboardLcd7StageHistory(slotIndex, buckets, parser.rangeLow(),
                                     parser.rangeHigh());
    Serial.printf("[historie] %s: %u zaznamu, %.1f %.1f %.1f\n", slot.entityId,
                  static_cast<unsigned>(records), buckets[0], buckets[POINTS / 2],
                  buckets[POINTS - 1]);
  }
}

void fetchHomeAssistantHistory(const ClockConfig &config) {
  // Vyšší bity než počet hodnot nikomu nepatří.
  for (size_t bit = CLOCK_VALUE_SLOT_COUNT; bit < 32; ++bit)
    historyMissing &= ~(1UL << bit);
  if (config.homeAssistantUrl[0] == '\0' || config.homeAssistantToken[0] == '\0')
    return;
  if (String(config.homeAssistantUrl).startsWith("https://")) {
    WiFiClientSecure client;
    client.setInsecure();
    client.setHandshakeTimeout(NETWORK_TLS_HANDSHAKE_TIMEOUT_S);
    streamHomeAssistantHistory(client, config);
    return;
  }
  WiFiClient client;
  streamHomeAssistantHistory(client, config);
}
#endif

bool fetchDayNightStates(NetworkClient &client, const ClockConfig &config,
                         ClockValues &values) {
  values.sunStateAvailable = false;
  values.dayNightLightStateAvailable = false;
  bool sunUpdated = false;
  bool lightUpdated = false;
  String payload;
  int status = 0;
  if (requestHomeAssistantState(client, config, config.sunEntityId, payload,
                                status)) {
    String state;
    if (extractJsonStringField(payload, "state", state)) {
      sunUpdated = applySunState(config, payload, state, values);
    }
  }
  payload = "";
  if (requestHomeAssistantState(client, config,
                                config.dayNightLightEntityId, payload,
                                status)) {
    String state;
    if (extractJsonStringField(payload, "state", state)) {
      lightUpdated = applyHomeAssistantState(
          config, config.dayNightLightEntityId, state, values);
    }
  }
  return sunUpdated || lightUpdated;
}

bool fetchDayNightStates(const ClockConfig &config, ClockValues &values) {
  if (config.homeAssistantUrl[0] == '\0' ||
      config.homeAssistantToken[0] == '\0') {
    return false;
  }
  if (String(config.homeAssistantUrl).startsWith("https://")) {
    WiFiClientSecure client;
    client.setInsecure();
    client.setHandshakeTimeout(NETWORK_TLS_HANDSHAKE_TIMEOUT_S);
    return fetchDayNightStates(client, config, values);
  }
  WiFiClient client;
  return fetchDayNightStates(client, config, values);
}


bool stateAsFloat(const String &state, float &value) {
  char *end = nullptr;
  value = strtof(state.c_str(), &end);
  return end != state.c_str() && *end == '\0' && std::isfinite(value);
}

void publishHomeAssistantValues(const ClockValues &values) {
  portENTER_CRITICAL(&homeAssistantValuesMux);
  pendingHomeAssistantValues = values;
  homeAssistantUpdatePending = true;
  portEXIT_CRITICAL(&homeAssistantValuesMux);
}

int weatherCodeForState(const String &state) {
  char *end = nullptr;
  const long numericCode = strtol(state.c_str(), &end, 10);
  if (end != state.c_str() && *end == '\0') return numericCode;
  if (state == "sunny" || state == "clear-night") return 800;
  if (state == "partlycloudy") return 801;
  if (state == "cloudy") return 804;
  if (state == "fog") return 741;
  if (state == "rainy") return 500;
  if (state == "pouring") return 502;
  if (state == "lightning") return 200;
  if (state == "lightning-rainy") return 202;
  if (state == "exceptional") return 200;
  if (state == "snowy") return 600;
  if (state == "snowy-rainy") return 616;
  if (state == "hail") return 511;
  if (state == "windy" || state == "windy-variant") return 771;
  return -1;
}

// Agenda běží mimo home-assistant (v net-text) ze stejného důvodu jako kanál
// zpráv: adresu zadává majitel, takže se ověřuje proti svazku kořenů Mozilly,
// a ten potřebuje výrazně víc zásobníku než jeden připnutý kořen.
// Vrací, za jak dlouho je další pokus, nebo 0, když se agenda nepoužívá.
unsigned long maintainAgendaFetch(const ClockAgendaConfig &config,
                                  const ClockAgendaCalendarsConfig &calendars,
                                  unsigned long &nextAgendaRefreshAt,
                                  char *lastFetchedUrl,
                                  size_t lastFetchedUrlSize,
                                  ClockAgendaCalendarsConfig &lastCalendars) {
  if (!(config.enabled && config.url[0] != '\0')) {
    if (lastFetchedUrl[0] != '\0') {
      // Agenda se vypnula nebo se jí vymazala adresa; staré události nesmí
      // zůstat na obrazovce.
      agendaServiceClear();
      lastFetchedUrl[0] = '\0';
    }
    nextAgendaRefreshAt = 0;
    sourceHealthReset(ClockSource::Agenda);
    return 0;
  }
  const bool calendarsChanged =
      lastCalendars.hiddenMask != calendars.hiddenMask ||
      strcmp(lastCalendars.privateKey, calendars.privateKey) != 0;
  if (strcmp(lastFetchedUrl, config.url) != 0 || calendarsChanged) {
    // Jiný server nebo jiný výběr kalendářů: zahodíme staré události a
    // stáhneme hned. U výběru je to důležité kvůli soukromému kalendáři -
    // po odebrání hesla nesmí jeho události zůstat na displeji do dalšího
    // úspěšného stažení, které se třeba vůbec nepovede.
    if (lastFetchedUrl[0] != '\0') agendaServiceClear();
    sourceHealthReset(ClockSource::Agenda);
    strlcpy(lastFetchedUrl, config.url, lastFetchedUrlSize);
    lastCalendars = calendars;
    nextAgendaRefreshAt = 0;
  }
  const unsigned long now = millis();
  if (nextAgendaRefreshAt != 0 &&
      static_cast<long>(now - nextAgendaRefreshAt) < 0) {
    return nextAgendaRefreshAt - now;
  }
  int httpStatus = 0;
  String error;
  const bool ok = agendaServiceFetch(config, calendars,
                                    NetworkDiagnosticKind::AgendaRuntime,
                                    httpStatus, error);
  const unsigned long interval =
      ok ? static_cast<unsigned long>(config.refreshMinutes) * 60UL * 1000UL
         : AGENDA_RETRY_MS;
  nextAgendaRefreshAt = millis() + interval;
  sourceHealthRecord(ClockSource::Agenda, ok, interval);
  return interval;
}

// Provede zkoušku adresy, o kterou si řekl web server. Výsledek nesahá na
// mezipaměť obrazovky, takže zkoušená adresa nepřepíše zobrazené události.
void runPendingAgendaProbe() {
  int httpStatus = 0;
  String error;
  const bool ok =
      agendaServiceProbe(agendaProbeRequest.config,
                         agendaProbeRequest.calendars, httpStatus, error);
  agendaProbeRequest.httpStatus = httpStatus;
  agendaProbeRequest.ok = ok;
  strlcpy(agendaProbeRequest.error, error.c_str(),
          sizeof(agendaProbeRequest.error));
  // Pořadí je závazné: agendaProbePending pouští další žádost, takže se nuluje
  // až po zapsání celého výsledku.
  agendaProbeDone = true;
  agendaProbePending = false;
}

// Stav kroků textového pracovníka. Dřív ležel na zásobnících vlastních úloh
// v PSRAM; adresy by ve statických proměnných braly vnitřní RAM, proto je
// struktura v PSRAM (textJobsBegin). Čte a píše ji jen pracovník net-text.
struct TextJobsState {
  unsigned long nextAgendaRefreshAt = 0;
  char lastAgendaUrl[CLOCK_AGENDA_URL_LENGTH] = "";
  ClockAgendaCalendarsConfig lastCalendars;
  unsigned long nextSchoolRefreshAt = 0;
  char lastSchoolUrl[CLOCK_SCHOOL_URL_LENGTH] = "";
  unsigned long nextRssRefreshAt = 0;
  char lastRssUrl[CLOCK_RSS_URL_LENGTH] = "";
  RssLocation lastRssLocation;
  unsigned long nextForecastRefreshAt = 0;
  unsigned long nextHistoryAt = 0;
  bool forecastCacheHolds = false;
  // Probuzení nuluje termíny předpovědi jen po čekání na další stažení, ne
  // po čekání na síť - stejně jako dřív notifikace forecastTask.
  bool forecastWakeResets = false;
  float lastForecastLatitude = NAN;
  float lastForecastLongitude = NAN;
};
TextJobsState *textJobs = nullptr;

// Jeden průchod dřívější úlohy "agenda". Vrací, kdy ho pracovník zavolá znovu.
uint32_t agendaStep(bool woken) {
  TextJobsState &state = *textJobs;
  // Probuzení kvůli zkoušce nesmí zahodit naplánované stažení.
  if (woken && !agendaProbePending && !settingsSharePending)
    state.nextAgendaRefreshAt = 0;
  // Zkouška z webu má přednost, stejně jako u kanálu zpráv.
  if (agendaProbePending) {
    runPendingAgendaProbe();
    return 0;
  }
  if (settingsSharePending) {
    settingsShareExecute(settingsShareRequest, settingsShareResult);
    // Stejné pořadí jako u zkoušky: pending pouští další žádost, takže se
    // nuluje až po zapsání výsledku.
    settingsShareDone = true;
    settingsSharePending = false;
    return 0;
  }
  ClockAgendaConfig config;
  ClockAgendaCalendarsConfig calendars;
  copyRuntimeAgendaConfig(config, calendars);
  if (WiFi.status() != WL_CONNECTED) {
    state.nextAgendaRefreshAt = 0;
    return HOME_ASSISTANT_RETRY_MS;
  }
  const unsigned long waitMs = maintainAgendaFetch(
      config, calendars, state.nextAgendaRefreshAt, state.lastAgendaUrl,
      sizeof(state.lastAgendaUrl), state.lastCalendars);
  // Vypnutá agenda nemá kdy pokračovat sama; probudí ji až uložení nastavení.
  return waitMs == 0 ? NET_POLL_IDLE : waitMs;
}

// Škola běží v net-text ze stejného důvodu jako agenda: adresu zadává
// majitel, ověřuje se proti svazku kořenů Mozilly a zásobník leží v PSRAM.
// Vrací, za jak dlouho je další pokus, nebo 0, když se škola nepoužívá.
unsigned long maintainSchoolFetch(const ClockSchoolConfig &config,
                                  unsigned long &nextRefreshAt,
                                  char *lastFetchedUrl,
                                  size_t lastFetchedUrlSize) {
  if (!(config.enabled && config.url[0] != '\0')) {
    if (lastFetchedUrl[0] != '\0') {
      // Obrazovka se vypnula nebo přišla o adresu; rozvrh nesmí zůstat.
      schoolServiceClear();
      lastFetchedUrl[0] = '\0';
    }
    nextRefreshAt = 0;
    sourceHealthReset(ClockSource::School);
    return 0;
  }
  if (strcmp(lastFetchedUrl, config.url) != 0) {
    // Jiný server: rozvrh z toho původního pryč a stáhnout hned.
    if (lastFetchedUrl[0] != '\0') schoolServiceClear();
    sourceHealthReset(ClockSource::School);
    strlcpy(lastFetchedUrl, config.url, lastFetchedUrlSize);
    nextRefreshAt = 0;
  }
  const unsigned long now = millis();
  if (nextRefreshAt != 0 && static_cast<long>(now - nextRefreshAt) < 0) {
    return nextRefreshAt - now;
  }
  int httpStatus = 0;
  String error;
  const bool ok = schoolServiceFetch(
      config, NetworkDiagnosticKind::SchoolRuntime, httpStatus, error);
  const unsigned long interval =
      ok ? static_cast<unsigned long>(config.refreshMinutes) * 60UL * 1000UL
         : SCHOOL_RETRY_MS;
  nextRefreshAt = millis() + interval;
  sourceHealthRecord(ClockSource::School, ok, interval);
  return interval;
}

uint32_t schoolStep(bool woken) {
  TextJobsState &state = *textJobs;
  // Probuzení kvůli zkoušce nesmí zahodit naplánované stažení.
  if (woken && !schoolProbePending) state.nextSchoolRefreshAt = 0;
  if (schoolProbePending) {
    int httpStatus = 0;
    String error;
    const bool ok =
        schoolServiceProbe(schoolProbeRequest.config, httpStatus, error);
    schoolProbeRequest.httpStatus = httpStatus;
    schoolProbeRequest.ok = ok;
    strlcpy(schoolProbeRequest.error, error.c_str(),
            sizeof(schoolProbeRequest.error));
    // Pending pouští další žádost, takže se nuluje až po zapsání výsledku.
    schoolProbeDone = true;
    schoolProbePending = false;
    return 0;
  }
  ClockSchoolConfig config;
  copyRuntimeSchoolConfig(config);
  if (WiFi.status() != WL_CONNECTED) {
    state.nextSchoolRefreshAt = 0;
    // Bez sítě se nestahuje, takže by stáří rozvrhu nikdo nehlídal.
    schoolServiceExpireStale();
    return HOME_ASSISTANT_RETRY_MS;
  }
  const unsigned long waitMs =
      maintainSchoolFetch(config, state.nextSchoolRefreshAt,
                          state.lastSchoolUrl, sizeof(state.lastSchoolUrl));
  return waitMs == 0 ? NET_POLL_IDLE : waitMs;
}

// Kanál zpráv běží v net-text. Do úlohy home-assistant se nevešel: její
// zásobník je vyměřený na TLS s jedním připnutým kořenem a na parsování JSON,
// kdežto ověření proti svazku kořenů Mozilly potřebuje výrazně víc.
// Vrací, za jak dlouho je další pokus, nebo 0, když se kanál nepoužívá.
bool sameRssLocation(const RssLocation &left, const RssLocation &right) {
  return strcmp(left.city, right.city) == 0 &&
         left.latitude == right.latitude && left.longitude == right.longitude;
}

unsigned long maintainRssFetch(const ClockRssConfig &config,
                               const RssLocation &location,
                               unsigned long &nextRssRefreshAt,
                               char *lastFetchedUrl, size_t lastFetchedUrlSize,
                               RssLocation &lastLocation) {
  if (!(config.enabled && config.url[0] != '\0')) {
    if (lastFetchedUrl[0] != '\0') {
      // Kanál se vypnul nebo se mu vymazala adresa; staré zprávy nesmí zůstat.
      rssServiceClear();
      lastFetchedUrl[0] = '\0';
    }
    nextRssRefreshAt = 0;
    sourceHealthReset(ClockSource::Rss);
    return 0;
  }
  // Nová poloha se počítá jako jiný zdroj jen u adresy, která ji nese; jinak
  // by přesun hodin zbytečně smazal a znovu stáhl tentýž kanál.
  const bool usesLocation = strchr(config.url, '{') != nullptr;
  if (strcmp(lastFetchedUrl, config.url) != 0 ||
      (usesLocation && !sameRssLocation(lastLocation, location))) {
    // Jiný zdroj: zahodíme zprávy z toho původního a stáhneme hned.
    if (lastFetchedUrl[0] != '\0') rssServiceClear();
    sourceHealthReset(ClockSource::Rss);
    strlcpy(lastFetchedUrl, config.url, lastFetchedUrlSize);
    lastLocation = location;
    nextRssRefreshAt = 0;
  }
  const unsigned long now = millis();
  if (nextRssRefreshAt != 0 &&
      static_cast<long>(now - nextRssRefreshAt) < 0) {
    return nextRssRefreshAt - now;
  }
  int httpStatus = 0;
  String error;
  const bool ok = rssServiceFetch(config, location,
                                  NetworkDiagnosticKind::RssRuntime, httpStatus,
                                  error);
  const unsigned long interval =
      ok ? static_cast<unsigned long>(config.refreshMinutes) * 60UL * 1000UL
         : RSS_RETRY_MS;
  nextRssRefreshAt = millis() + interval;
  sourceHealthRecord(ClockSource::Rss, ok, interval);
  return interval;
}

// Provede zkoušku kanálu, o kterou si řekl web server. Výsledek nesahá na
// mezipaměť obrazovky, takže zkoušená adresa nepřepíše zobrazené zprávy.
void runPendingRssProbe() {
  int httpStatus = 0;
  String error;
  const bool ok = rssServiceProbe(rssProbeRequest.config,
                                  rssProbeRequest.location, httpStatus, error);
  rssProbeRequest.httpStatus = httpStatus;
  rssProbeRequest.ok = ok;
  strlcpy(rssProbeRequest.error, error.c_str(),
          sizeof(rssProbeRequest.error));
  // Pořadí je závazné: rssProbePending pouští další žádost, takže se nuluje
  // až po zapsání celého výsledku.
  rssProbeDone = true;
  rssProbePending = false;
}

uint32_t rssStep(bool woken) {
  TextJobsState &state = *textJobs;
  // Probuzení kvůli zkoušce nesmí zahodit naplánované stažení: zkouška
  // kanálu není jeho obnovením, takže deadline platí dál.
  if (woken && !rssProbePending) state.nextRssRefreshAt = 0;
  // Zkouška z webu má přednost. Běží tady právě proto, že ověření proti
  // svazku kořenů Mozilly se do zásobníku smyčky displeje nevejde.
  if (rssProbePending) {
    runPendingRssProbe();
    return 0;
  }
  ClockRssConfig config;
  RssLocation location;
  copyRuntimeRssConfig(&config, location);
  if (WiFi.status() != WL_CONNECTED) {
    state.nextRssRefreshAt = 0;
    return HOME_ASSISTANT_RETRY_MS;
  }
  const unsigned long waitMs = maintainRssFetch(
      config, location, state.nextRssRefreshAt, state.lastRssUrl,
      sizeof(state.lastRssUrl), state.lastRssLocation);
  // Vypnutý kanál nemá kdy pokračovat sám; probudí ho až uložení nastavení.
  return waitMs == 0 ? NET_POLL_IDLE : waitMs;
}

// Vrací, za jak dlouho je další pokus, nebo 0, když se předpověď nepoužívá.
unsigned long maintainForecastFetch(const ForecastTaskConfig &config,
                                    unsigned long &nextRefreshAt,
                                    bool &cacheHolds) {
  if (!config.forecast.enabled && !config.forecastFan) {
    if (cacheHolds) {
      // Obrazovka se vypnula; stará předpověď nesmí zůstat v paměti.
      weatherForecastServiceClear();
      cacheHolds = false;
    }
    nextRefreshAt = 0;
    sourceHealthReset(ClockSource::Forecast);
    return 0;
  }
  const unsigned long now = millis();
  if (nextRefreshAt != 0 && static_cast<long>(now - nextRefreshAt) < 0) {
    return nextRefreshAt - now;
  }
  const bool ok = weatherForecastServiceFetch(
      config.latitude, config.longitude,
      NetworkDiagnosticKind::ForecastRuntime);
  if (ok) cacheHolds = true;
  const unsigned long interval =
      ok ? static_cast<unsigned long>(config.forecast.refreshMinutes) * 60UL *
               1000UL
         : FORECAST_RETRY_MS;
  nextRefreshAt = millis() + interval;
  sourceHealthRecord(ClockSource::Forecast, ok, interval);
  return interval;
}

// Naměřená historie: server ji přepočítává z čidel průběžně, deset minut
// stačí, aby graf "teď" nedohánělo. Vrací čekání jako maintainForecastFetch.
constexpr unsigned long HISTORY_REFRESH_MS = 10UL * 60UL * 1000UL;
constexpr unsigned long HISTORY_RETRY_MS = 2UL * 60UL * 1000UL;

unsigned long maintainHistoryFetch(const ForecastTaskConfig &config,
                                   unsigned long &nextRefreshAt) {
  if (!config.forecast.enabled || config.historyUrl[0] == '\0') {
    weatherHistoryServiceClear();
    nextRefreshAt = 0;
    sourceHealthReset(ClockSource::History);
    return 0;
  }
  const unsigned long now = millis();
  if (nextRefreshAt != 0 && static_cast<long>(now - nextRefreshAt) < 0)
    return nextRefreshAt - now;
  char url[CLOCK_HISTORY_URL_LENGTH + CLOCK_ENTITY_ID_LENGTH + 16];
  const bool ok =
      weatherHistoryBuildUrl(config.historyUrl, config.temperatureEntity, url,
                             sizeof(url)) &&
      weatherHistoryServiceFetch(url);
  const unsigned long interval = ok ? HISTORY_REFRESH_MS : HISTORY_RETRY_MS;
  nextRefreshAt = millis() + interval;
  sourceHealthRecord(ClockSource::History, ok, interval);
  return interval;
}

uint32_t forecastStep(bool woken) {
  TextJobsState &state = *textJobs;
  if (woken && state.forecastWakeResets) {
    state.nextForecastRefreshAt = 0;
    state.nextHistoryAt = 0;
  }
  state.forecastWakeResets = false;
  ForecastTaskConfig config;
  copyRuntimeForecastConfig(config);
  // Bez času ze sítě by TLS odmítlo každý certifikát jako "ještě neplatný" a
  // předpověď by se navíc neměla podle čeho oříznout na hodiny od současné
  // dál. Čekání na NTP je tedy levnější než pokus, který nemůže vyjít.
  if (WiFi.status() != WL_CONNECTED || time(nullptr) < VALID_TIME_THRESHOLD) {
    state.nextForecastRefreshAt = 0;
    return HOME_ASSISTANT_RETRY_MS;
  }
  // Jiné město znamená jinou předpověď; ta stará se nesmí dokreslit vedle
  // nové hlavičky.
  if (config.latitude != state.lastForecastLatitude ||
      config.longitude != state.lastForecastLongitude) {
    if (state.forecastCacheHolds) {
      weatherForecastServiceClear();
      state.forecastCacheHolds = false;
    }
    sourceHealthReset(ClockSource::Forecast);
    sourceHealthReset(ClockSource::History);
    state.lastForecastLatitude = config.latitude;
    state.lastForecastLongitude = config.longitude;
    state.nextForecastRefreshAt = 0;
  }
  unsigned long waitMs = maintainForecastFetch(
      config, state.nextForecastRefreshAt, state.forecastCacheHolds);
  const unsigned long historyWaitMs =
      maintainHistoryFetch(config, state.nextHistoryAt);
  if (historyWaitMs != 0 && (waitMs == 0 || historyWaitMs < waitMs))
    waitMs = historyWaitMs;
  state.forecastWakeResets = true;
  // Vypnutá obrazovka nemá kdy pokračovat sama; probudí ji až uložení
  // nastavení.
  return waitMs == 0 ? NET_POLL_IDLE : waitMs;
}

// Zaregistruje kroky textového pracovníka. Pořadí je priorita: agenda nese
// i přenos zálohy a zkoušky z webu, na které čeká formulář; zprávy stahují
// nejdéle, proto jsou poslední.
void textJobsBegin() {
  void *memory = heap_caps_calloc(1, sizeof(TextJobsState),
                                  MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  textJobs = memory != nullptr ? new (memory) TextJobsState()
                               : new (std::nothrow) TextJobsState();
  if (textJobs == nullptr) return;
  agendaJob = netPollRegister(NetPollWorker::Text, "agenda", agendaStep);
  schoolJob = netPollRegister(NetPollWorker::Text, "school", schoolStep);
  forecastJob = netPollRegister(NetPollWorker::Text, "forecast", forecastStep);
  rssJob = netPollRegister(NetPollWorker::Text, "rss", rssStep);
}

void homeAssistantTask(void *) {
  ClockValues lastAvailableValues;
  unsigned long nextOpenMeteoRefreshAt = 0;
  unsigned long nextTmepRefreshAt = 0;
  // Nula = baterie se přečtou hned: po startu, po ztrátě Wi-Fi i po uložení
  // nastavení, kde se entity mohly změnit.
  unsigned long nextBatteryRefreshAt = 0;
  bool tmepCatalogPrimed = false;
  for (;;) {
    const ClockConfig &config = homeAssistantConfigSnapshot();
    ClockValues values = lastAvailableValues;
    if (WiFi.status() != WL_CONNECTED) {
      nextOpenMeteoRefreshAt = 0;
      nextTmepRefreshAt = 0;
      nextBatteryRefreshAt = 0;
      tmepCatalogPrimed = false;
      publishHomeAssistantValues(ClockValues{});
      ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(HOME_ASSISTANT_RETRY_MS));
      continue;
    }

    if (config.dataSource == CLOCK_DATA_SOURCE_OPEN_METEO) {
      const auto deadlineReached = [](unsigned long now,
                                      unsigned long deadline) {
        return deadline == 0 || static_cast<long>(now - deadline) >= 0;
      };
      unsigned long now = millis();
      bool valuesUpdated = false;
      if (deadlineReached(now, nextOpenMeteoRefreshAt)) {
        const bool responded = fetchOpenMeteo(config, values);
        const unsigned long openMeteoWaitMs =
            responded ? OPEN_METEO_REFRESH_MS : EXTERNAL_DATA_RETRY_MS;
        nextOpenMeteoRefreshAt = millis() + openMeteoWaitMs;
        sourceHealthRecord(ClockSource::OpenMeteo, responded, openMeteoWaitMs);
        valuesUpdated = true;
      }

      const bool tmepEnabled = tmepSlotsEnabled(config);
      const bool tmepConfigured = config.tmepExportId[0] != '\0' &&
                                  config.tmepExportKey[0] != '\0';
      now = millis();
      const bool tmepRefreshDue =
          tmepConfigured && deadlineReached(now, nextTmepRefreshAt) &&
          (tmepEnabled || !tmepCatalogPrimed);
      if (tmepRefreshDue) {
        const bool responded = fetchTmepValues(config, values);
        tmepCatalogPrimed = responded;
        nextTmepRefreshAt =
            millis() + (responded ? TMEP_REFRESH_MS : EXTERNAL_DATA_RETRY_MS);
        valuesUpdated = tmepEnabled;
      } else if (!tmepConfigured) {
        nextTmepRefreshAt = 0;
        tmepCatalogPrimed = false;
      }

      if (valuesUpdated) {
        lastAvailableValues = values;
        publishHomeAssistantValues(values);
      }

      now = millis();
      unsigned long waitMs =
          deadlineReached(now, nextOpenMeteoRefreshAt)
              ? 0
              : nextOpenMeteoRefreshAt - now;
      if (tmepConfigured && (tmepEnabled || !tmepCatalogPrimed)) {
        const unsigned long tmepWaitMs =
            deadlineReached(now, nextTmepRefreshAt)
                ? 0
                : nextTmepRefreshAt - now;
        if (tmepWaitMs < waitMs) waitMs = tmepWaitMs;
      }
      if (ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(waitMs)) > 0) {
        nextOpenMeteoRefreshAt = 0;
        nextTmepRefreshAt = 0;
        tmepCatalogPrimed = false;
      }
      continue;
    }

    nextOpenMeteoRefreshAt = 0;
    nextTmepRefreshAt = 0;
    tmepCatalogPrimed = false;

    if (config.homeAssistantUrl[0] == '\0' ||
        config.homeAssistantToken[0] == '\0') {
      sourceHealthReset(ClockSource::HomeAssistant);
      publishHomeAssistantValues(ClockValues{});
      ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(HOME_ASSISTANT_RETRY_MS));
      continue;
    }

    const bool includeBatteries =
        nextBatteryRefreshAt == 0 ||
        static_cast<long>(millis() - nextBatteryRefreshAt) >= 0;
    const bool apiResponded =
        fetchHomeAssistantStates(config, values, includeBatteries);
    values.homeAssistantOnline = apiResponded;
    sourceHealthRecord(
        ClockSource::HomeAssistant, apiResponded,
        apiResponded ? HOME_ASSISTANT_REFRESH_MS : HOME_ASSISTANT_RETRY_MS);
    if (apiResponded) {
      lastAvailableValues = values;
      if (includeBatteries)
        nextBatteryRefreshAt = millis() + HOME_ASSISTANT_BATTERY_REFRESH_MS;
    }
    publishHomeAssistantValues(values);
    if (!apiResponded) {
      ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(HOME_ASSISTANT_RETRY_MS));
      continue;
    }
#if HODINY_BOARD_LCD7
    // Po startu, až HA poprvé odpoví a je známý čas (a na USB
    // HISTORYRELOAD). Hned po startu stahuje všechno najednou a zámek sítě
    // se nemusí uvolnit včas: jediný pokus pak nechal dlaždice bez grafů až
    // do dalšího restartu. Co chybí, se proto zkouší znovu po každém čtení
    // HA; strop je kvůli entitě, jejíž historii HA nikdy nevydá.
    static uint8_t historyAttempts = 0;
    constexpr uint8_t HISTORY_MAX_ATTEMPTS = 30;
    if (historyReloadRequested) {
      historyReloadRequested = false;
      historyMissing = HISTORY_ALL_MISSING;
      historyAttempts = 0;
    }
    if (historyMissing != 0 && historyAttempts < HISTORY_MAX_ATTEMPTS &&
        time(nullptr) >= VALID_TIME_THRESHOLD) {
      ++historyAttempts;
      fetchHomeAssistantHistory(config);
    }
#endif

    const unsigned long fullRefreshAt = millis() + HOME_ASSISTANT_REFRESH_MS;
    while (static_cast<long>(millis() - fullRefreshAt) < 0) {
      const unsigned long remaining = fullRefreshAt - millis();
      if (ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(remaining)) == 0) break;
      if (!consumeDayNightLightRefreshRequest()) {
        // Uložené nastavení mohlo změnit entity baterií.
        nextBatteryRefreshAt = 0;
        break;
      }

      static ClockConfig &lightConfig = clockConfigAllocate();
      static ClockValues lightValues;
      copyRuntimeConfig(lightConfig);
      lightValues = lastAvailableValues;
      fetchDayNightStates(lightConfig, lightValues);
      lastAvailableValues.weatherIsDay = lightValues.weatherIsDay;
      lastAvailableValues.sunStateAvailable = lightValues.sunStateAvailable;
      lastAvailableValues.dayNightLightStateAvailable =
          lightValues.dayNightLightStateAvailable;
      lastAvailableValues.dayNightLightOn = lightValues.dayNightLightOn;
      publishHomeAssistantValues(lightValues);
    }
  }
}

void applyPendingHomeAssistantValues() {
  if (!homeAssistantUpdatePending) return;
  ClockValues values;
  portENTER_CRITICAL(&homeAssistantValuesMux);
  values = pendingHomeAssistantValues;
  homeAssistantUpdatePending = false;
  portEXIT_CRITICAL(&homeAssistantValuesMux);
#if !FIRMWARE_RELEASE
  if (forceNightTestActive) {
    values.weatherIsDay = false;
    values.sunStateAvailable = true;
  }
#endif
  sampleValues = values;
#if !FIRMWARE_RELEASE
  if (!forceNightTestActive)
#endif
    applyLocalSunState(loopConfigSnapshot(), sampleValues);
  clockDashboardUpdate(sampleValues);
}
}  // namespace

void setup() {
  Serial.setTxBufferSize(4096);
  Serial.begin(FIRMWARE_RELEASE ? 115200 : 921600);
  delay(300);
#if !FIRMWARE_RELEASE
  Serial.println("Waveshare Hodiny startuji");
#endif
  // Dřív než cokoli otevře první TLS spojení: handshaky pak berou paměť
  // z PSRAM a vnitřní SRAM nerozdrobí.
  tlsMemoryBegin();
  // Svazek kořenů se nastaví jednou, než ho začnou služby souběžně používat.
  tlsBundleBegin();
  memoryCensusCheckpoint("start");

  boardInit();
  runtimeConfigMutex = xSemaphoreCreateMutex();
  // Případná migrace konfigurace zapisuje do flash. Proveď ji dříve, než
  // spustíme RGB panel nad framebufferem v PSRAM, jinak může první start po
  // OTA rozhodit řádkovou synchronizaci displeje.
  if (!clockConfigBegin() || !clockConfigLoad(persistedConfig)) {
    clockConfigApplyDefaults(persistedConfig);
#if !FIRMWARE_RELEASE
    Serial.println("Konfiguracni pamet se nepodarilo nacist");
#endif
  }
  // Výpis pádu se po přečtení maže z flash, takže stejně jako migrace
  // konfigurace musí proběhnout před spuštěním displeje.
  crashLogBegin();
  memoryCensusCheckpoint("config");
  uint32_t legacyWeatherIconColor = persistedConfig.leftWeatherIconColor;
  if (persistedConfig.dataSource == CLOCK_DATA_SOURCE_OPEN_METEO) {
    legacyWeatherIconColor = persistedConfig.openMeteoSlots[0].color;
  } else if (strcmp(persistedConfig.leftSide.icon, "weather") != 0 &&
             strcmp(persistedConfig.rightSide.icon, "weather") == 0) {
    legacyWeatherIconColor = persistedConfig.rightWeatherIconColor;
  }
  clockAppearanceLoad(persistedAppearance, legacyWeatherIconColor,
                      persistedConfig.dateFormat, persistedConfig.dateColor);
  activeAppearance = persistedAppearance;
  runtimeConfig = persistedConfig;
  applyDevelopmentDefaults(runtimeConfig);
  networkCoordinatorBegin();
  tmepServiceBegin();
  rssServiceBegin();
  agendaServiceBegin();
  schoolServiceBegin();
  weatherForecastServiceBegin();
  weatherHistoryServiceBegin();
  memoryCensusCheckpoint("services-text");
  LCD_Init();
  currentDisplayBrightness = runtimeConfig.dayBrightness;
  Set_Backlight(currentDisplayBrightness);
  displayDriverInit();
  displayDriverSetTouchStartHook(handleTouchStart);
  memoryCensusCheckpoint("display");
  deviceNameLoad(networkDeviceName, sizeof(networkDeviceName));
  // Jméno pro DHCP se předává při startu rozhraní, proto před Wi-Fi.
  WiFi.setHostname(networkDeviceName);
#if FIRMWARE_RELEASE
  improvSerialServiceInit(wifiProvisioningStart);
#endif
  wifiProvisioningBegin();
  memoryCensusCheckpoint("wifi");
  // Release bez dosažitelné sítě zůstane v nastavovacím portálu (QR kód,
  // přístupový bod) a po zadání sítě se restartuje. Vývojové buildy pokračují.
  wifiOnboardingRequireConnection();
  clockDashboardApplyAppearance(activeAppearance);
  clockDashboardInit(sampleValues, runtimeConfig.dayBrightness,
                       runtimeConfig.nightBrightness,
                       runtimeConfig.automaticDayNight,
                       handleBrightnessPreview, handleSettingsOpen,
                       handleSettingsSave, handleSettingsFirmwareCheck,
                       handleSettingsFirmwareInstall, handleRadarVisibility,
                       handleRadarRangeChange, handleRssVisibility,
                       handleForecastVisibility);
  clockDashboardSetPlanesVisibilityCallback(handlePlanesVisibility);
  clockDashboardSetAgendaVisibilityCallback(handleAgendaVisibility);
  clockDashboardSetSchoolVisibilityCallback(handleSchoolVisibility);
  clockDashboardSetSatellitesVisibilityCallback(handleSatellitesVisibility);
  clockDashboardSetTrafficVisibilityCallback(handleTrafficVisibility);
  clockDashboardSetControlsVisibilityCallback(handleControlsVisibility);
  clockDashboardSetFamilyNewsVisibilityCallback(handleFamilyNewsVisibility);
  clockDashboardSetWebPasswordResetCallback(configurationWebClearPassword);
  clockDashboardApplyConfiguration(runtimeConfig);
  memoryCensusCheckpoint("dashboard");
  // Snímky letadel a družic se berou hned, dokud je PSRAM celá: později ji
  // rozdrobí radar ČHMÚ a dva bloky po 461 kB by se už nemusely najít. Na 7"
  // do nich skládá obraz i meteoradar.
  if ((HODINY_BOARD_LCD7 && clockConfigRadarAvailable(runtimeConfig)) ||
      clockConfigPlanesAvailable(runtimeConfig) ||
      clockConfigSatellitesAvailable(runtimeConfig) ||
      clockConfigNightSkyAvailable(runtimeConfig) ||
      clockConfigTrafficAvailable(runtimeConfig)) {
    sharedFramesReserve();
  }
  memoryCensusCheckpoint("shared-frames");
  if (clockConfigPlanesAvailable(runtimeConfig))
    planeRadarServiceReserveStorage(runtimeConfig.planesFeedUrl[0] != '\0');
  memoryCensusCheckpoint("planes-reserve");
  if (clockConfigSatellitesAvailable(runtimeConfig) ||
      clockConfigNightSkyAvailable(runtimeConfig)) {
    satelliteServiceReserveStorage();
  }
  memoryCensusCheckpoint("satellites-reserve");
  chmiRadarServiceBegin();
  planeRadarServiceBegin();
  satelliteServiceBegin();
  trafficServiceBegin();
  homeControlServiceBegin();
  familyNewsServiceBegin();
  applyFamilyNewsState(runtimeConfig);
  lightningServiceBegin();
  rainAlertServiceBegin();
  applyRainAlertState(runtimeConfig);
  weatherWarningServiceBegin();
  applyWarningState(runtimeConfig);
  pushAlertsServiceBegin();
  applyPushAlertsState(runtimeConfig);
  memoryCensusCheckpoint("services-map");
  chmiRadarServiceSetActive(
      false, false,
      runtimeConfig.openMeteoLatitude, runtimeConfig.openMeteoLongitude,
      runtimeConfig.radarRadiusKm, runtimeConfig.radarFrameCount,
      runtimeConfig.radarMapOpacity, runtimeConfig.radarPauseSeconds,
      runtimeConfig.radarLegend, runtimeConfig.radarPrecipitation,
      runtimeConfig.radarSource);
  // Poloha a nastavení se službě předají hned; stahovat začne až po
  // synchronizaci času, kdy applyPlaneRadarState() doplní skutečný stav.
  planeRadarServiceSetActive(false, false, runtimeConfig.openMeteoLatitude,
                             runtimeConfig.openMeteoLongitude,
                             runtimeConfig.planes,
                             runtimeConfig.planesFeedUrl,
                             runtimeConfig.planesMapLabel,
                             runtimeConfig.planesExtras.showSondes);
  // Stejně jako letadla: nastavení hned, stahovat se začne po synchronizaci času.
  satelliteServiceSetActive(false, false, runtimeConfig.openMeteoLatitude,
                            runtimeConfig.openMeteoLongitude,
                            runtimeConfig.satellites,
                            runtimeConfig.language == CLOCK_LANGUAGE_ENGLISH);
  clockDashboardSetSecond(60);
  displayResyncAt = millis() + 2000;
  initializeNetworkTime();
  // Zásobník musí pokrýt kopii ClockConfig (schéma 29 má přes 5 kB) i TLS
  // a parsování JSON ve fetch* funkcích. Při 12288 B kanárek přetekl.
  xTaskCreatePinnedToCoreWithCaps(
      homeAssistantTask, "home-assistant", 20480, nullptr, 1,
      &homeAssistantTaskHandle, 0,
      MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  configurationWebSetHomeAssistantTask(homeAssistantTaskHandle);
  // Zprávy, agenda, rozvrh a předpověď se ověřují proti svazku kořenů
  // Mozilly; handshake projde stovky certifikátů a je na zásobník výrazně
  // náročnější než jeden připnutý kořen v úloze home-assistant. Místo čtyř
  // vlastních úloh jsou to kroky jednoho pracovníka net-text (NetPoll.h);
  // rezervu jeho zásobníku ukazuje diagnostika ("Zásobník zpráv" a netPoll).
  textJobsBegin();
  const TaskHandle_t textWorker = netPollWorkerTask(NetPollWorker::Text);
  configurationWebSetRssTask(textWorker);
  configurationWebSetRssProbe(runRssProbeFromWeb);
  configurationWebSetAgendaTask(textWorker);
  configurationWebSetAgendaProbe(runAgendaProbeFromWeb);
  configurationWebSetSettingsShare(runSettingsShareFromWeb);
  configurationWebSetSchoolTask(textWorker);
  configurationWebSetSchoolProbe(runSchoolProbeFromWeb);
  configurationWebSetSatellitesProbe(runSatellitesProbeFromWeb);
  configurationWebSetBackgroundWork(runBackgroundWorkFromWeb);
  configurationWebSetDeviceNameChanged(handleDeviceNameChanged);
  configurationWebSetScreenControl(showScreenFromWeb, currentScreenForWeb);
  configurationWebSetNotificationControl(showNotificationFromWeb,
                                         dismissNotificationFromWeb);
  firmwareUpdateServiceBegin(handleFirmwareUpdateLifecycle);
  maintainFirmwareDisplayStatus();
  configurationWebBegin(loadRuntimeConfigForWeb, saveRuntimeConfig,
                        handleConfigurationWebStatus,
                        loadSunTransitionTimesForWeb,
                        requestHomeAssistantRefreshFromWeb,
                        loadDayNightStatusForWeb, handleDisplayPower,
                        displayPowerForcedOff, loadRadarRangeStateForWeb,
                        previewRadarRangeFromWeb, loadClockAppearanceForWeb,
                        previewClockAppearanceFromWeb,
                        saveClockAppearanceFromWeb);
  clockDashboardSetWebMode(configurationWebMode());
  // Až po webu: požadavky ze serveru jdou na něj a nesou jeho klíč loopbacku.
  remoteConfigServiceBegin();

  const esp_task_wdt_config_t watchdogConfig = {
      .timeout_ms = LOOP_WATCHDOG_TIMEOUT_MS,
      .idle_core_mask = 0,
      .trigger_panic = true,
  };
  if (esp_task_wdt_reconfigure(&watchdogConfig) == ESP_OK) enableLoopWDT();
}

void loop() {
  // Paměť po ustálení: obrazovky si své buffery berou až při prvním načtení.
  if (millis() > 120000) memoryCensusCheckpoint("after-2min");
  if (millis() > 600000) memoryCensusCheckpoint("after-10min");
  firmwareUpdateServiceParkLoopBeforeRestart();
  firmwareUpdateServiceConfirmHealthyBoot();
  maintainBuzzer();
#if FIRMWARE_RELEASE
  improvSerialServiceLoop();
#else
  handleUsbCommands();
#endif
  wifiProvisioningLoop();
  applyFirmwareUpdateDisplayRequest();
  maintainNetworkTime();
  maintainAutomaticFirmwareUpdate();
  maintainFirmwareDisplayStatus();
  applyPendingHomeAssistantValues();
  const ClockConfig &animationConfig = loopConfigSnapshot();
  const uint8_t weatherIconStyle =
      clockDashboardWeatherIconStyle(animationConfig.weatherIconStyle);
  weatherAnimationServiceLoop(sampleValues.weatherCode,
                              sampleValues.weatherIsDay,
                              weatherIconStyle,
                              !clockDashboardRadarVisible() &&
                                  animationConfig.animatedWeatherIcons &&
                                  (activeAppearance.style ==
                                       CLOCK_STYLE_ANALOG ||
                                   animationConfig.dataSource ==
                                       CLOCK_DATA_SOURCE_OPEN_METEO ||
                                   strcmp(animationConfig.leftSide.icon,
                                          "weather") == 0 ||
                                   strcmp(animationConfig.rightSide.icon,
                                          "weather") == 0));
  configurationWebLoop();
  applyPendingRuntimeConfiguration();
  applyPendingClockAppearance();
  maintainDisplayGestures();
  maintainRadarNightVisual();
  maintainRadarRangeChange();
  maintainLightning();
  maintainLocalSunState();
  maintainSkyData();
  maintainRadarDisplay();
  maintainPlanesDisplay();
  maintainSatellitesDisplay();
  maintainTrafficDisplay();
  clockDashboardMaintainControls();
  maintainFamilyNewsDisplay();
  maintainRssDisplay();
  maintainAgendaDisplay();
  maintainSchoolDisplay();
  maintainForecastDisplay();
  maintainHistoryDisplay();
  maintainScreenSchedule();
  maintainRainAlert();
  maintainWeatherWarnings();
  maintainLightningAlert();
  maintainPlaneNearby();
  maintainFamilyNewsAlert();
  maintainAlertReturn();
  maintainNightDisplay();
  maintainSourceStatus();
  maintainAuroraAlert();
  maintainAutomaticScreenRotation();
  // Během DEV screenshotu už přenášíme neměnnou kopii framebufferu. Dočasné
  // pozastavení LVGL timerů zabrání tomu, aby GIF dekodér soupeřil s USB CDC;
  // po dokončení přenosu se animace plynule rozběhne od dalšího snímku.
  if (!screenshotTransferActive) {
    clockDashboardLoop();
    displayDriverLoop();
  }
  if (firmwareUpdateDisplayRequested && firmwareUpdateDisplayActive) {
    firmwareUpdateDisplayPresented = true;
  }
  if (firmwareUpdateCountdownStarted && !firmwareUpdateBlackPresented) {
    const unsigned long elapsed = millis() - firmwareUpdateCountdownStartedAt;
    if (elapsed < 5000) {
      const uint8_t seconds = 5 - static_cast<uint8_t>(elapsed / 1000);
      if (seconds != firmwareUpdateCountdownDisplayed) {
        firmwareUpdateCountdownDisplayed = seconds;
        clockDashboardSetFirmwareUpdateCountdown(seconds);
      }
    } else {
      firmwareUpdateBlackRequested = true;
      firmwareUpdateCountdownStarted = false;
    }
  }
  if (firmwareUpdateBlackRequested && !firmwareUpdateBlackPresented) {
    clockDashboardSetFirmwareUpdateBlack(true);
    displayDriverLoop();
    firmwareUpdateBlackPresented = true;
  }
#if !FIRMWARE_RELEASE
  streamScreenshot();
#endif
  maintainDisplaySync();
  delay(5);
}
