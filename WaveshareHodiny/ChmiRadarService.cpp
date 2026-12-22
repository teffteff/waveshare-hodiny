#include "ChmiRadarService.h"

// LVGL (písmo popisků) před PNGdec: jeho zlib si definuje makro local, se
// kterým by se hlavičky LVGL nepřeložily.
#include "MapLabelFont.h"
#if HODINY_BOARD_LCD7
#include "Lcd7Fonts.h"
#endif

#include <HTTPClient.h>
#include <PNGdec.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <esp_heap_caps.h>
#include <freertos/idf_additions.h>

#include <cctype>
#include <cmath>
#include <cstring>
#include <new>
#include <time.h>

#include "ChmiCa.h"
#include "ChmiFrameNames.h"
#include "ClockConfig.h"
#include "CzechMapData.h"
#include "EuropeMapData.h"
#include "HttpDownload.h"
#include "LightningService.h"
#include "MapCanvas.h"
#include "RainViewerSource.h"
#include "NetworkCoordinator.h"
#include "RadarBundle.h"
#include "SharedFrames.h"
#include "SourceHealth.h"
#include "TlsBundle.h"

namespace {
constexpr char FRAME_BASE_URL[] =
    "https://opendata.chmi.cz/meteorology/weather/radar/composite/maxz/png/";
// Stejná kompozice s maskou: srážky, které pravděpodobně nedopadají na zem,
// mají vlastní bledé indexy palety (o 60 níž), které chmiLevel() ani server
// nepřevedou na stupeň, takže zůstanou nenakreslené. Názvy souborů, rozměr
// i paleta jsou stejné jako u FRAME_BASE_URL.
constexpr char MASKED_FRAME_BASE_URL[] =
    "https://opendata.chmi.cz/meteorology/weather/radar/composite/maxz/png_masked/";
constexpr char FILE_PREFIX[] = "pacz2gmaps3.z_max3d.";
// Kolik slotů zpět se smí hledat ten nejnovější publikovaný.
constexpr uint8_t NEWEST_SLOT_PROBES = 4;
constexpr size_t FILE_NAME_CAPACITY = CHMI_FRAME_NAME_CAPACITY;
constexpr size_t PNG_CAPACITY = 131072;
constexpr size_t MAX_ANIMATION_FRAME_COUNT = 15;
// Snímky z obou zdrojů leží ve stejných polích, takže se stropy nesmí rozejít.
static_assert(RAIN_VIEWER_MAX_FRAMES <= MAX_ANIMATION_FRAME_COUNT,
              "RainViewer must not return more frames than the animation holds.");
constexpr size_t MAX_PENDING_REFRESH_FRAMES = 4;
constexpr size_t DISPLAY_BUFFER_COUNT = 2;
constexpr size_t RADAR_PIXEL_COUNT = CHMI_RADAR_WIDTH * CHMI_RADAR_HEIGHT;
// Obraz na displeji. Na kulatém je to přímo snímek s mapou zapečenou při
// dekódování. Na 7" (LAYERED_VIEW) drží snímky jen srážky a obraz 640 x 480 se
// skládá při každém kroku animace do sdíleného páru snímků (SharedFrames):
// zvětšené srážky, přes ně ostrá mapa a blesky.
constexpr bool LAYERED_VIEW = HODINY_BOARD_LCD7;
// Kopie stažených PNG drží kulatý, aby změna rozsahu jen přepočítala výřez.
// Na 7" je to ~140 kB PSRAM, která chybí; změna rozsahu tam snímky stáhne znovu.
constexpr bool CACHE_PNG = !LAYERED_VIEW;
// Kolik nových snímků se smí doplnit posunem animace. Buffer prvního se drží
// od začátku (ensureBuffers): po hodinách provozu se snímek v kuse (230 kB na
// kulatém, 77 kB na 7") v rozdrobené PSRAM nenašel a obnova se zasekla na
// starých snímcích. Na 7" se doplňuje jen jeden; víc nových snímků najednou
// (radar dlouho schovaný) se přepíše do stávajících snímků celým načtením.
constexpr size_t MAX_REFRESH_SHIFT = LAYERED_VIEW ? 1 : MAX_PENDING_REFRESH_FRAMES;
// RainViewer na obou deskách doplňuje jen do slotu vyhrazeného od začátku:
// snímek vydává po deseti minutách, takže při obnově po pěti přibude nejvýš
// jeden. Víc (po výpadku sítě) se načte celé do stávajících snímků, místo aby
// kulatý dodatečně sháněl další 230kB buffery, které dřív nepotřeboval.
constexpr size_t RAIN_VIEWER_REFRESH_SHIFT = 1;
constexpr int VIEW_WIDTH = CHMI_RADAR_VIEW_WIDTH;
constexpr int VIEW_HEIGHT = CHMI_RADAR_VIEW_HEIGHT;
constexpr size_t VIEW_PIXEL_COUNT = VIEW_WIDTH * VIEW_HEIGHT;
static_assert(!LAYERED_VIEW || VIEW_PIXEL_COUNT <= SHARED_FRAME_PIXELS,
              "Obraz radaru 7\" se skládá do sdílených snímků");

// Leží bod (od středu obrázku width x height) na displeji? Na kulatém uvnitř
// kruhu o poloměru radius, na obdélníkovém 7" uvnitř obdélníku se stejným
// okrajem, jaký kruh nechává u kraje čtverce 480 x 480 (přepočteným na
// rozlišení obrázku).
inline bool radarInside(int dx, int dy, int radius, int width, int height) {
  if (SCREEN_ROUND) return dx * dx + dy * dy <= radius * radius;
  const int margin = height / 2 - radius * height / 480;
  return abs(dx) <= width / 2 - margin && abs(dy) <= height / 2 - margin;
}

// Ve snímku srážek.
inline bool radarInsideView(int dx, int dy, int radius) {
  return radarInside(dx, dy, radius, CHMI_RADAR_WIDTH, CHMI_RADAR_HEIGHT);
}

// V obrazu, kam se kreslí mapa a blesky.
inline bool mapInsideView(int dx, int dy, int radius) {
  return radarInside(dx, dy, radius, VIEW_WIDTH, VIEW_HEIGHT);
}
constexpr unsigned long REFRESH_INTERVAL_MS = 300000;
constexpr unsigned long RETRY_INTERVAL_MS = 60000;
// Dokud radar nemá co ukázat (typicky první načtení hned po startu, kdy síť
// a DNS ještě nejsou ustálené), zkouší se dřív: 10, 20 a 40 s, pak po minutě.
constexpr unsigned long FIRST_RETRY_MS = 10000;
constexpr uint8_t FAST_RETRIES = 3;
constexpr time_t VALID_TIME_THRESHOLD = 1700000000;
constexpr unsigned long ANIMATION_STEP_MS = 500;
constexpr unsigned long PREPARATION_FRAME_MIN_MS = 500;
constexpr int RADAR_SOURCE_WIDTH = 680;
constexpr int RADAR_SOURCE_HEIGHT = 460;
constexpr size_t DOWNLOAD_CHUNK_SIZE = 512;
constexpr unsigned long DOWNLOAD_CHUNK_PAUSE_MS = 4;

constexpr float LON_LEFT = 11.267f;
constexpr float LON_RIGHT = 20.770f;
constexpr float LAT_TOP = 52.167f;
constexpr float LAT_BOTTOM = 48.047f;
constexpr float LON_DATA_RIGHT = 19.624f;
constexpr float LAT_DATA_TOP = 51.458f;
constexpr float WHOLE_COUNTRY_LATITUDE = 49.805f;
constexpr float WHOLE_COUNTRY_LONGITUDE = 15.475f;
// Svislý poloměr pohledu na celou republiku, podle tvaru displeje (Board.h).
constexpr uint16_t WHOLE_COUNTRY_RADIUS_KM = BOARD_PROFILE.radarWholeCountryRadiusKm;

// Spojení pro snímky žije mezi stahováními, aby si každý snímek nemusel platit
// vlastní TLS handshake. Stejný důvod i stejný postup jako u dlaždic
// RainVieweru, které to takhle dělají od začátku.
WiFiClientSecure frameClient;

TaskHandle_t taskHandle = nullptr;
portMUX_TYPE stateMux = portMUX_INITIALIZER_UNLOCKED;
bool active = false;
bool visible = false;
float centerLatitude = 49.90461f;
float centerLongitude = 14.7842f;
uint16_t centerRadiusKm = 50;
uint8_t requestedFrameCount = 6;
uint8_t mapOpacity = 100;
uint8_t pauseSeconds = 5;
uint16_t *displayBuffers[DISPLAY_BUFFER_COUNT] = {};
// Celoplošný dekódovací buffer už není: snímky z ČHMÚ PNG a RainVieweru se
// dekódují po řádcích rovnou do cílového snímku a snímky ze serveru se při
// každém kroku animace rozbalují po řádcích (RadarBundleRows, okno 32 kB).
uint8_t *preparedFrames[MAX_ANIMATION_FRAME_COUNT] = {};
bool preparedFrameReady[MAX_ANIMATION_FRAME_COUNT] = {};
uint32_t preparedFrameRevisions[MAX_ANIMATION_FRAME_COUNT] = {};
char preparedFrameTimes[MAX_ANIMATION_FRAME_COUNT][6] = {};
char preparedFrameNames[MAX_ANIMATION_FRAME_COUNT][FILE_NAME_CAPACITY] = {};
// Čas snímku RainVieweru (sekundy UTC z indexu). Spolu s cestou v
// preparedFrameNames určuje snímek, který se při obnově nemusí stahovat znovu.
int64_t preparedFrameStamps[MAX_ANIMATION_FRAME_COUNT] = {};
uint8_t activeDisplayBuffer = 0;
uint16_t activeRadiusKm = 50;
bool rebuildFromCacheRequested = false;
bool reloadRequested = false;
bool showBaseMapRequested = false;
bool restartAnimationRequested = false;
bool redNightMode = false;
bool legendEnabled = true;
// Bez srážek radar nestahuje a do bufferu kreslí jen podkladovou mapu.
bool precipitationEnabled = true;
uint8_t radarSource = CLOCK_RADAR_SOURCE_CHMI;
// Změna zdroje (SetActive) zahodí stažená PNG, takže se snímky obou
// kompozic nikdy nepomíchají.
const char *frameBaseUrl() {
  return radarSource == CLOCK_RADAR_SOURCE_CHMI_MASKED ? MASKED_FRAME_BASE_URL
                                                       : FRAME_BASE_URL;
}
bool nightVisualRedrawRequested = false;
// Blesky přes radar. Údery kreslí úloha radaru do každého snímku znovu podle
// skutečného času, ne podle času snímku: animace ukazuje minulé srážky, ale
// stáří úderu se má počítat od teď.
bool lightningOverlayEnabled = false;
float lightningAlarmLatitude = 0.0f;
float lightningAlarmLongitude = 0.0f;
uint8_t lightningAlarmRadiusKm = 10;
uint8_t lightningAlarmMinutes = 10;
LightningStroke *overlayStrokes = nullptr;
uint32_t overlayGeneration = 0;
unsigned long overlayDrawnAt = 0;
size_t animationFrameCount = 0;
int displayedFrame = -1;
uint32_t generation = 0;
uint32_t completedAnimationCycles = 0;
bool loading = false;
bool ready = false;
bool animationPause = false;
bool preparationInProgress = false;
bool fullPreparationInProgress = false;
unsigned long lastAnimationStepAt = 0;
unsigned long animationPauseStartedAt = 0;
unsigned long lastProgressiveFrameShownAt = 0;
char frameTime[6] = "";
char statusMessage[64] = "Čekám na otevření radaru";
// "Stáhni hned" je tady millis(), ne nula: static_cast<long>(now - 0) >= 0
// přestane platit, jakmile millis() přeteče přes 2^31 (25. až 50. den běhu),
// a radar by po návratu s hotovými snímky v paměti ukazoval staré.
unsigned long nextAttemptAt = 0;
uint8_t consecutiveFailures = 0;
unsigned long lastSuccessfulRefreshAt = 0;
uint32_t requestRevision = 0;
int lastHttpStatus = 0;
size_t lastDownloadedBytes = 0;
int lastDecodeResult = PNG_SUCCESS;
uint16_t lastDecodedLineCount = 0;
bool acceptedCompleteDecodeError = false;
char latestIndexFile[FILE_NAME_CAPACITY] = "";
char currentFile[FILE_NAME_CAPACITY] = "";

PNG *pngDecoder = nullptr;
uint8_t *pngBuffer = nullptr;
uint8_t *cachedPngFrames[MAX_ANIMATION_FRAME_COUNT] = {};
size_t cachedPngSizes[MAX_ANIMATION_FRAME_COUNT] = {};
size_t cachedPngCapacities[MAX_ANIMATION_FRAME_COUNT] = {};
char cachedPngNames[MAX_ANIMATION_FRAME_COUNT][FILE_NAME_CAPACITY] = {};
size_t cachedPngCount = 0;
uint8_t *pendingPreparedFrames[MAX_PENDING_REFRESH_FRAMES] = {};
uint8_t *pendingPngFrames[MAX_PENDING_REFRESH_FRAMES] = {};
size_t pendingPngSizes[MAX_PENDING_REFRESH_FRAMES] = {};
size_t pendingPngCapacities[MAX_PENDING_REFRESH_FRAMES] = {};
char pendingFrameNames[MAX_PENDING_REFRESH_FRAMES][FILE_NAME_CAPACITY] = {};
char pendingFrameTimes[MAX_PENDING_REFRESH_FRAMES][6] = {};
uint32_t pendingFrameRevisions[MAX_PENDING_REFRESH_FRAMES] = {};
int64_t pendingFrameStamps[MAX_PENDING_REFRESH_FRAMES] = {};
size_t pendingRefreshCount = 0;
// Pohled, pro který se naposledy celé načetly snímky RainVieweru. Na kulatém
// je v nich zapečená mapa, takže obnova posunem smí navázat jen na stejný
// pohled; jinak se načte celá animace.
struct RainViewerFramesView {
  float latitude = 0.0f;
  float longitude = 0.0f;
  uint16_t radiusKm = 0;
  uint8_t mapOpacity = 0;
  bool valid = false;
};
RainViewerFramesView rainViewerFramesView;
// Poslední index RainVieweru. Sdílí ho obnova s celým načtením, do kterého
// obnova přejde, aby se index nestahoval dvakrát.
RainViewerIndex rainViewerIndex;
uint16_t *lineBuffer = nullptr;
size_t lineCapacity = 0;
// Snímek (prepared nebo pending), do kterého se právě dekóduje PNG ČHMÚ.
// Na kulatém do něj jdou barvy RGB332, na 7" stupně odrazivosti (viz
// chmiLevel), oboje bajt na pixel.
uint8_t *decodeTarget = nullptr;
bool decodeTargetHoldsLevels = false;
// Stupně dvou posledních řádků zdroje pro vyhlazené vzorkování.
uint8_t *levelLines[2] = {};
int imageWidth = 0;
int imageHeight = 0;
int sourceX[CHMI_RADAR_WIDTH] = {};
int sourceY[CHMI_RADAR_HEIGHT] = {};
// Středy pixelů snímku ve zdroji, v 1/256 pixelu (vyhlazené vzorkování).
int32_t sourceXFixed[CHMI_RADAR_WIDTH] = {};
int32_t sourceYFixed[CHMI_RADAR_HEIGHT] = {};
int dataX1 = 0;
int dataY0 = 0;
uint16_t decodedLineCount = 0;
bool decodedLinesSequential = true;

// --- Snímky ze serveru --------------------------------------------------------
// Server vedle srážkové předpovědi (/radar.bin, RadarBundle.h) posílá hotové
// snímky stupňů odrazivosti zabalené zlibem. Hodiny je drží zabalené ve dvou
// bufferech (do jednoho se stahuje, z druhého se kreslí) a při každém kroku
// animace snímek rozbalí po řádcích přímo do obrazu (RadarBundleRows, okno
// 32 kB místo celého snímku). Odpadne PNG dekodér, stažené PNG
// i rozbalené snímky (na 7" 6 x 70 kB, na kulatém 6 x 230 kB) a s nimi i práce,
// při které RGB panel ztrácel synchronizaci. Kulatý pak mapu a prstenec kreslí
// do každého kroku animace (composeRoundFrame) stejně jako 7". Bez serveru
// nebo při jeho výpadku se stahuje z ČHMÚ jako dřív.
constexpr bool SERVER_FRAMES = true;
// Šest snímků lehkého deště má na 7" 20 kB a na kulatém 35 kB, celé Česko
// pod deštěm odhadem čtyřikrát tolik. Co se nevejde, server ubere od
// nejstaršího snímku.
constexpr size_t SERVER_BUNDLE_CAPACITY = (LAYERED_VIEW ? 96 : 160) * 1024;
// Po chybě serveru se čtvrt hodiny stahuje rovnou z ČHMÚ.
constexpr unsigned long SERVER_RETRY_MS = 15UL * 60UL * 1000UL;
char serverUrl[CLOCK_RAIN_URL_LENGTH] = "";
uint8_t *serverBundles[2] = {};
uint8_t activeServerBundle = 0;
RadarBundle serverBundle;
bool serverFramesActive = false;
uint32_t serverBundleGeneration = 0;
unsigned long serverFailedAt = 0;
bool serverFailed = false;
int serverHttpStatus = 0;
uint32_t serverBundleBytes = 0;
char serverEtag[48] = "";

void advanceAnimation(unsigned long now);
bool showPreparedFrame(size_t index, unsigned long now);
bool beginServerFrame(size_t index, RadarBundleRows &rows);
int firstPreparedFrame();
uint8_t rgb565ToRgb332(uint16_t color);
uint16_t nightRadarColor(uint8_t color);
void applyNightRadarPalette(uint16_t *buffer);

bool ensurePngDecoder() {
  if (pngDecoder != nullptr) return true;
  void *storage = heap_caps_malloc(sizeof(PNG),
                                   MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (storage == nullptr) return false;
  pngDecoder = new (storage) PNG();
  return true;
}

unsigned long millisecondsUntilNextRefreshSlot() {
  const time_t now = time(nullptr);
  if (now < VALID_TIME_THRESHOLD) return REFRESH_INTERVAL_MS;
  struct tm localTime = {};
  if (localtime_r(&now, &localTime) == nullptr) return REFRESH_INTERVAL_MS;

  // ČHMÚ publikuje pravidelné snímky po pěti minutách. Kontrolujeme je
  // pevně o minutu později (:01, :06, :11, ...), aby se interval neposouval
  // podle délky předchozího stahování.
  int targetMinute = (localTime.tm_min / 5) * 5 + 1;
  if (targetMinute < localTime.tm_min ||
      (targetMinute == localTime.tm_min && localTime.tm_sec >= 0))
    targetMinute += 5;
  int delaySeconds =
      (targetMinute - localTime.tm_min) * 60 - localTime.tm_sec;
  if (delaySeconds <= 0) delaySeconds += 300;
  return static_cast<unsigned long>(delaySeconds) * 1000UL;
}

bool requestMatches(uint32_t revision) {
  portENTER_CRITICAL(&stateMux);
  const bool matches = active && revision == requestRevision;
  portEXIT_CRITICAL(&stateMux);
  return matches;
}

float mercatorY(float latitude) {
  const float radians = latitude * 0.017453292519943295f;
  return logf(tanf(0.7853981633974483f + radians * 0.5f));
}

long daysFromCivil(int year, unsigned month, unsigned day) {
  year -= month <= 2;
  const int era = (year >= 0 ? year : year - 399) / 400;
  const unsigned yearOfEra = static_cast<unsigned>(year - era * 400);
  const unsigned dayOfYear =
      (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
  const unsigned dayOfEra =
      yearOfEra * 365 + yearOfEra / 4 - yearOfEra / 100 + dayOfYear;
  return static_cast<long>(era) * 146097 + static_cast<long>(dayOfEra) -
         719468;
}

int longitudeToX(float longitude) {
  return lroundf((longitude - LON_LEFT) * (imageWidth - 1) /
                 (LON_RIGHT - LON_LEFT));
}

int latitudeToY(float latitude) {
  const float top = mercatorY(LAT_TOP);
  const float bottom = mercatorY(LAT_BOTTOM);
  return lroundf((top - mercatorY(latitude)) * (imageHeight - 1) /
                 (top - bottom));
}

void setStatus(bool isLoading, const char *message) {
  portENTER_CRITICAL(&stateMux);
  loading = isLoading;
  strlcpy(statusMessage, message, sizeof(statusMessage));
  portEXIT_CRITICAL(&stateMux);
}

// Okno rozbalování snímků ze serveru (~33 kB); ČHMÚ PNG ani RainViewer ho
// nepotřebují.
void releaseInflatedLevels() { radarBundleRowsRelease(); }

// Obrazové buffery kulatého; na 7" se obraz skládá do sdílených snímků
// (composeView), takže tam není co alokovat.
bool ensureDisplayBuffers() {
  for (uint16_t *&buffer : displayBuffers) {
    if (LAYERED_VIEW) break;
    if (buffer == nullptr) {
      buffer = static_cast<uint16_t *>(heap_caps_malloc(
          RADAR_PIXEL_COUNT * sizeof(uint16_t),
          MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    }
    if (buffer == nullptr) return false;
  }
  return true;
}

// Buffery pro snímky z ČHMÚ PNG a RainVieweru.
bool ensureBuffers() {
  if (!ensureDisplayBuffers()) return false;
  // Bez vyhrazeného bufferu radar funguje dál, jen obnova pak volí celé
  // načtení (viz refreshAnimation).
  if (pendingPreparedFrames[0] == nullptr) {
    pendingPreparedFrames[0] = static_cast<uint8_t *>(heap_caps_malloc(
        RADAR_PIXEL_COUNT, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  }
  if (pngBuffer == nullptr) {
    pngBuffer = static_cast<uint8_t *>(heap_caps_malloc(
        PNG_CAPACITY, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  }
  return pngBuffer != nullptr;
}

bool ensurePreparedFrame(size_t index) {
  if (index >= MAX_ANIMATION_FRAME_COUNT) return false;
  if (preparedFrames[index] == nullptr) {
    preparedFrames[index] = static_cast<uint8_t *>(heap_caps_malloc(
        RADAR_PIXEL_COUNT, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  }
  return preparedFrames[index] != nullptr;
}

bool cacheDownloadedPng(size_t index, size_t size, const char *fileName) {
  if (index >= MAX_ANIMATION_FRAME_COUNT || size == 0 || size > PNG_CAPACITY)
    return false;
  if (!CACHE_PNG) {
    // Jen jméno a velikost; data zůstávají v pngBuffer do dalšího stažení.
    cachedPngSizes[index] = size;
    strlcpy(cachedPngNames[index], fileName, FILE_NAME_CAPACITY);
    return true;
  }
  if (cachedPngCapacities[index] < size) {
    uint8_t *replacement = static_cast<uint8_t *>(heap_caps_malloc(
        size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (replacement == nullptr) return false;
    if (cachedPngFrames[index] != nullptr) heap_caps_free(cachedPngFrames[index]);
    cachedPngFrames[index] = replacement;
    cachedPngCapacities[index] = size;
  }
  memcpy(cachedPngFrames[index], pngBuffer, size);
  cachedPngSizes[index] = size;
  strlcpy(cachedPngNames[index], fileName, FILE_NAME_CAPACITY);
  return true;
}

// Je snímek pro tenhle slot už venku? Ptáme se metodou HEAD, tedy na hlavičky
// bez těla: odpověď má pár set bajtů proti čtyřiceti kilobajtům samotného PNG.
bool frameExists(const char *fileName, uint32_t revision) {
  NetworkOperationGuard networkGuard(15000);
  if (!networkGuard) return false;
  // Vlastní krátkodobý klient, ne ten pro snímky: přes HEAD se spojení znovu
  // použít nedá a měřením vyšlo, že to stahování snímků naopak zdrží.
  WiFiClientSecure client;
  client.setCACert(CHMI_ROOT_CA);
  client.setHandshakeTimeout(NETWORK_TLS_HANDSHAKE_TIMEOUT_S);
  HTTPClient http;
  http.useHTTP10(true);
  http.setConnectTimeout(6000);
  http.setTimeout(15000);
  const String url = String(frameBaseUrl()) + fileName;
  if (!http.begin(client, url)) return false;
  const int status = http.sendRequest("HEAD");
  http.end();
  portENTER_CRITICAL(&stateMux);
  lastHttpStatus = status;
  portEXIT_CRITICAL(&stateMux);
  if (!requestMatches(revision)) return false;
  return status == HTTP_CODE_OK;
}

// Nejnovější slot, který server opravdu má. Obnova běží minutu po hranici
// slotu a publikace se o pár desítek vteřin opozdit může, takže se v takovém
// případě ustoupí o slot zpět. Čtyři pokusy pokryjí dvacet minut výpadku
// publikace; delší výpadek je porucha na straně ČHMÚ, ne věc, kterou by měly
// hodiny přečkat dalšími dotazy.
bool newestPublishedSlot(time_t &slot, uint32_t revision) {
  const time_t now = time(nullptr);
  if (now < VALID_TIME_THRESHOLD) return false;
  time_t candidate = chmiFrameSlotAt(now);
  for (uint8_t probe = 0; probe < NEWEST_SLOT_PROBES; ++probe) {
    if (!requestMatches(revision)) return false;
    char fileName[FILE_NAME_CAPACITY] = "";
    chmiFrameName(candidate, fileName, sizeof(fileName));
    if (fileName[0] == '\0') return false;
    if (frameExists(fileName, revision)) {
      slot = candidate;
      return true;
    }
    candidate -= CHMI_FRAME_SLOT_SECONDS;
  }
  return false;
}

// Jména nejnovějších snímků, vzestupně od nejstaršího - v tomhle pořadí je
// čte animace.
//
// Dřív se sahalo pro výpis adresáře, jenže ten má přes 300 kB: ČHMÚ v něm drží
// týden snímků po pěti minutách a hodiny z něj potřebovaly jediný údaj, totiž
// kde seznam končí. Stahoval se přitom při každé obnově, tedy dvanáctkrát za
// hodinu, a po celou dobu držel zámek sítě ostatním službám. Jména jsou
// dokonale pravidelná, takže se dopočítají z hodin; ze sítě zbyl jediný dotaz
// na to, jestli je nejnovější slot už publikovaný.
bool latestFileNames(char output[][FILE_NAME_CAPACITY], size_t &count,
                     uint32_t revision) {
  count = 0;
  memset(output, 0,
         MAX_ANIMATION_FRAME_COUNT * FILE_NAME_CAPACITY * sizeof(char));
  time_t newest = 0;
  if (!newestPublishedSlot(newest, revision)) return false;
  if (!chmiFrameNamesEndingAt(newest, output, MAX_ANIMATION_FRAME_COUNT))
    return false;
  count = MAX_ANIMATION_FRAME_COUNT;
  portENTER_CRITICAL(&stateMux);
  lastDownloadedBytes = 0;
  strlcpy(latestIndexFile, output[count - 1], sizeof(latestIndexFile));
  portEXIT_CRITICAL(&stateMux);
  return true;
}

bool downloadPng(HTTPClient &http, const char *fileName, size_t &outputSize,
                 uint32_t revision) {
  outputSize = 0;
  const String url = String(frameBaseUrl()) + fileName;
  portENTER_CRITICAL(&stateMux);
  strlcpy(currentFile, fileName, sizeof(currentFile));
  lastDownloadedBytes = 0;
  portEXIT_CRITICAL(&stateMux);
  if (!http.begin(frameClient, url)) return false;
  const int status = http.GET();
  portENTER_CRITICAL(&stateMux);
  lastHttpStatus = status;
  portEXIT_CRITICAL(&stateMux);
  if (status != HTTP_CODE_OK) {
    http.end();
    // Tělo chybové odpovědi zůstalo nepřečtené a keep-alive stojí na tom, že se
    // odpověď dočte celá; další snímek by si ho jinak přečetl jako svůj.
    frameClient.stop();
    return false;
  }
  // Bez ohlášené délky se s keep-alive nedá poznat, kde odpověď končí. ČHMÚ ji
  // u statických souborů posílá vždy; kdyby jednou ne, radši se nestahuje.
  const int declaredSize = http.getSize();
  if (declaredSize < 0 || declaredSize > static_cast<int>(PNG_CAPACITY)) {
    http.end();
    frameClient.stop();
    return false;
  }

  WiFiClient *stream = http.getStreamPtr();
  int remaining = declaredSize;
  unsigned long lastDataAt = millis();
  // Celkový strop: limit nečinnosti sám pomalý přenos po kapkách neukončí.
  const DownloadDeadline deadline(millis(), DOWNLOAD_RADAR_BUDGET_MS);
  while (outputSize < PNG_CAPACITY &&
         (remaining > 0 || remaining == -1)) {
    if (deadline.expired(millis())) break;
    if (!requestMatches(revision)) {
      http.end();
      frameClient.stop();
      return false;
    }
    const size_t available = stream->available();
    if (available == 0) {
      const unsigned long idleFor = millis() - lastDataAt;
      if (idleFor > 15000 || (!http.connected() && idleFor > 750)) break;
      delay(2);
      continue;
    }
    const size_t capacity = PNG_CAPACITY - outputSize;
    const size_t wanted = min(min(available, capacity), DOWNLOAD_CHUNK_SIZE);
    const int count = stream->readBytes(pngBuffer + outputSize, wanted);
    if (count <= 0) break;
    outputSize += static_cast<size_t>(count);
    lastDataAt = millis();
    if (remaining > 0) remaining -= count;
    portENTER_CRITICAL(&stateMux);
    lastDownloadedBytes = outputSize;
    portEXIT_CRITICAL(&stateMux);
    advanceAnimation(millis());
    delay(DOWNLOAD_CHUNK_PAUSE_MS);
  }
  http.end();
  if (outputSize != static_cast<size_t>(declaredSize)) {
    // Nedočtená odpověď nechává ve spojení zbytek, který nikomu nepatří.
    frameClient.stop();
    return false;
  }
  static const uint8_t signature[] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a,
                                      '\n'};
  return outputSize >= sizeof(signature) &&
         memcmp(pngBuffer, signature, sizeof(signature)) == 0;
}

bool downloadPngWithRetry(HTTPClient &http, const char *fileName,
                          size_t &outputSize, uint32_t revision) {
  constexpr uint8_t maxAttempts = 5;
  for (uint8_t attempt = 0; attempt < maxAttempts; ++attempt) {
    if (downloadPng(http, fileName, outputSize, revision)) return true;
    // Neúspěch často znamená, že spojení je pryč. Zahodíme ho, aby si další
    // pokus postavil nové místo zápisu do mrtvého socketu.
    frameClient.stop();
    if (!requestMatches(revision)) return false;
    // Snímek, který server nemá, se opakováním neobjeví. Od té doby, co se
    // jména počítají z času, může takový dotaz vzniknout - dřív pocházela ze
    // seznamu, kde stálo jen to, co opravdu leží na disku. Pět pokusů se
    // zdržením by za takovou díru zaplatilo pěti handshaky navíc.
    portENTER_CRITICAL(&stateMux);
    const bool missing = lastHttpStatus == HTTP_CODE_NOT_FOUND;
    portEXIT_CRITICAL(&stateMux);
    if (missing) return false;
    if (attempt + 1 < maxAttempts) delay(500UL * (attempt + 1));
  }
  return false;
}

// Paleta ČHMÚ: patnáct stupňů odrazivosti po 4 dBZ od nejslabšího (1) po
// nejsilnější (15) a šedá pro oblast bez dat. Ve snímku 7" leží stupeň
// krát LEVEL_STEP, aby se při vzorkování dal držet i zlomek stupně.
constexpr uint16_t rgb565(uint8_t red, uint8_t green, uint8_t blue) {
  return static_cast<uint16_t>(((red >> 3) << 11) | ((green >> 2) << 5) |
                               (blue >> 3));
}
constexpr uint16_t CHMI_LEVEL_COLORS[16] = {
    0x0000,
    rgb565(56, 0, 112),   rgb565(48, 0, 168),    rgb565(0, 0, 252),
    rgb565(0, 108, 192),  rgb565(0, 160, 0),     rgb565(0, 188, 0),
    rgb565(52, 216, 0),   rgb565(156, 220, 0),   rgb565(224, 220, 0),
    rgb565(252, 176, 0),  rgb565(252, 132, 0),   rgb565(252, 88, 0),
    rgb565(252, 0, 0),    rgb565(160, 0, 0),     rgb565(252, 252, 252)};
constexpr uint16_t CHMI_NO_DATA_COLOR = rgb565(196, 196, 196);
constexpr uint8_t LEVEL_STEP = 16;
constexpr uint8_t LEVEL_NO_DATA = 255;

uint8_t chmiLevel(uint16_t color) {
  if (color == 0) return 0;
  for (uint8_t level = 1; level < 16; ++level)
    if (CHMI_LEVEL_COLORS[level] == color) return level * LEVEL_STEP;
  return color == CHMI_NO_DATA_COLOR ? LEVEL_NO_DATA : 0;
}

// Jeden pixel snímku z okolních čtyř pixelů zdroje. Vyhlazuje se stupeň, ne
// barva: mezi modrou a červenou tak vyjdou stupně mezi nimi, ne fialová,
// a okraj srážek leží na půl cesty k nule místo zubatých schodů.
inline uint8_t blendLevels(uint8_t topLeft, uint8_t topRight,
                           uint8_t bottomLeft, uint8_t bottomRight,
                           uint32_t weightX, uint32_t weightY) {
  const uint8_t nearest = weightY < 128 ? (weightX < 128 ? topLeft : topRight)
                                        : (weightX < 128 ? bottomLeft
                                                         : bottomRight);
  const auto rain = [](uint8_t value) -> uint32_t {
    return value == LEVEL_NO_DATA ? 0 : value;
  };
  const uint32_t top =
      rain(topLeft) * (256 - weightX) + rain(topRight) * weightX;
  const uint32_t bottom =
      rain(bottomLeft) * (256 - weightX) + rain(bottomRight) * weightX;
  const uint8_t value =
      static_cast<uint8_t>((top * (256 - weightY) + bottom * weightY) >> 16);
  return value < LEVEL_STEP / 2 && nearest == LEVEL_NO_DATA ? LEVEL_NO_DATA
                                                            : value;
}

void drawDecodedLevelLine(PNGDRAW *draw) {
  uint8_t *current = levelLines[draw->y & 1];
  const uint8_t *previous = levelLines[(draw->y + 1) & 1];
  const bool lineHasData = draw->y >= dataY0;
  for (int x = 0; x < imageWidth; ++x)
    current[x] =
        lineHasData && x <= dataX1 ? chmiLevel(lineBuffer[x]) : 0;
  uint8_t *target = decodeTarget;
  for (int targetY = 0; targetY < CHMI_RADAR_HEIGHT; ++targetY) {
    // Řádek snímku leží mezi řádky zdroje upper a upper + 1. Kreslí se, jakmile
    // dorazí ten spodní; u horního a dolního kraje zdroje se řádek zopakuje.
    const int32_t fixedY = sourceYFixed[targetY];
    const int upper = fixedY >> 8;
    const uint8_t *upperLine = nullptr;
    const uint8_t *lowerLine = nullptr;
    if (upper == draw->y - 1 && draw->y > 0) {
      upperLine = previous;
      lowerLine = current;
    } else if ((upper == -1 && draw->y == 0) ||
               (upper == draw->y && draw->y == imageHeight - 1)) {
      upperLine = current;
      lowerLine = current;
    } else {
      continue;
    }
    const uint32_t weightY = static_cast<uint32_t>(fixedY & 0xff);
    uint8_t *row = target + targetY * CHMI_RADAR_WIDTH;
    const long dy = targetY - CHMI_RADAR_HEIGHT / 2;
    for (int targetX = 0; targetX < CHMI_RADAR_WIDTH; ++targetX) {
      const long dx = targetX - CHMI_RADAR_WIDTH / 2;
      if (!radarInsideView(dx, dy, 238)) continue;
      const int32_t fixedX = sourceXFixed[targetX];
      int left = fixedX >> 8;
      if (left < -1 || left >= imageWidth) continue;
      int right = left + 1;
      if (left < 0) left = 0;
      if (right >= imageWidth) right = imageWidth - 1;
      row[targetX] = blendLevels(upperLine[left], upperLine[right],
                                 lowerLine[left], lowerLine[right],
                                 static_cast<uint32_t>(fixedX & 0xff),
                                 weightY);
    }
    if ((targetY & 7) == 0) {
      advanceAnimation(millis());
      delay(1);
    }
  }
}

void drawDecodedLine(PNGDRAW *draw) {
  if (decodeTarget == nullptr || lineBuffer == nullptr) return;
  if (draw->y != decodedLineCount) decodedLinesSequential = false;
  ++decodedLineCount;
  pngDecoder->getLineAsRGB565(draw, lineBuffer, PNG_RGB565_LITTLE_ENDIAN,
                              0x00000000);
  if (decodeTargetHoldsLevels) {
    drawDecodedLevelLine(draw);
    return;
  }
  // Řádek zdroje se převádí do RGB332 rovnou při zápisu do snímku. Dřív šel
  // celý obraz nejdřív do RGB565 a balil se až potom; převod pixelu je týž.
  for (int targetY = 0; targetY < CHMI_RADAR_HEIGHT; ++targetY) {
    if (sourceY[targetY] != draw->y) continue;
    uint8_t *row = decodeTarget + targetY * CHMI_RADAR_WIDTH;
    const long dy = targetY - CHMI_RADAR_HEIGHT / 2;
    for (int targetX = 0; targetX < CHMI_RADAR_WIDTH; ++targetX) {
      const long dx = targetX - CHMI_RADAR_WIDTH / 2;
      if (!radarInsideView(dx, dy, 238)) continue;
      const int source = sourceX[targetX];
      if (source >= 0 && source < imageWidth && source <= dataX1 &&
          draw->y >= dataY0) {
        row[targetX] = rgb565ToRgb332(lineBuffer[source]);
      }
    }
    if ((targetY & 7) == 0) {
      advanceAnimation(millis());
      delay(1);
    }
  }
}

// Oba zdroje kreslí stejnou mapovou vrstvu, jen do jiné projekce. ČHMÚ ji
// odvozuje z výřezu své kompozice, RainViewer si ji drží sám podle přiblížení,
// které vybral pro dlaždice.
struct RadarProjection {
  bool rainViewer = false;
  int cropX1 = 0;
  int cropX2 = 0;
  int cropY1 = 0;
  int cropY2 = 0;
};

// Bod mapy v pixelech obrazu (VIEW_WIDTH x VIEW_HEIGHT).
void projectRadarPoint(const RadarProjection &projection, float latitude,
                       float longitude, int &x, int &y) {
  if (projection.rainViewer) {
    // RainViewer promítá do snímku srážek; obraz je CHMI_RADAR_ZOOM větší.
    rainViewerProject(latitude, longitude, x, y);
    x *= CHMI_RADAR_ZOOM;
    y *= CHMI_RADAR_ZOOM;
    return;
  }
  x = static_cast<int64_t>(longitudeToX(longitude) - projection.cropX1) *
      VIEW_WIDTH / (projection.cropX2 - projection.cropX1 + 1);
  y = static_cast<int64_t>(latitudeToY(latitude) - projection.cropY1) *
      VIEW_HEIGHT / (projection.cropY2 - projection.cropY1 + 1);
}

// Mapa 7" se kreslí až do hotového obrazu, tedy po noční paletě srážek; její
// barvy proto noční paletou prochází hned při kreslení. Na kulatém se
// paleta použije na celý snímek najednou a mapNight zůstává vypnuté.
bool mapNight = false;
uint16_t nightRadarColor(uint8_t color);
uint16_t mapTint(uint16_t color) {
  return mapNight ? nightRadarColor(rgb565ToRgb332(color)) : color;
}

#if HODINY_BOARD_LCD7
// Popisky 7" Barlow (jako zbytek rozhraní), malými písmeny. Patří úloze radaru.
MapLabelFont mapLabelFont(&lcd7_text15, false);
#endif

void drawMapLabel(uint16_t *buffer, int x, int y, const char *text,
                  uint16_t color, uint8_t opacity) {
#if HODINY_BOARD_LCD7
  mapLabelFont.draw(buffer, x, y, text, color, opacity);
#else
  drawMapText(buffer, x, y, text, color, opacity);
#endif
}

// Snímky kulatého (RGB332) píší popisky vždy pixelovým písmem.
void drawMapLabel(uint8_t *buffer, int x, int y, const char *text,
                  uint16_t color, uint8_t opacity) {
  drawMapText(buffer, x, y, text, color, opacity);
}

int mapLabelWidth(const char *text) {
#if HODINY_BOARD_LCD7
  return mapLabelFont.width(text);
#else
  return mapTextWidth(text);
#endif
}

// Výška verzálek písma popisků.
int mapLabelCapHeight() {
#if HODINY_BOARD_LCD7
  return mapLabelFont.labelHeight() - 6;
#else
  return MAP_CANVAS_GLYPH_HEIGHT;
#endif
}

// Mapa se kreslí do obrazu RGB565 (7", kulatý ze serveru) i rovnou do
// uložených snímků RGB332 (kulatý z PNG ČHMÚ a RainVieweru), proto šablony
// podle typu pixelu.
inline void storeRadarPixel(uint16_t &pixel, uint16_t color) { pixel = color; }
inline void storeRadarPixel(uint8_t &pixel, uint16_t color) {
  pixel = mapRgb565ToRgb332(color);
}

// Úsečka mapy. Na 7" dvojitá: jednopixelová hranice v plném rozlišení by
// byla proti zvětšeným srážkám skoro neviditelná.
template <typename Pixel>
void drawMapStroke(Pixel *buffer, int x0, int y0, int x1, int y1,
                   uint16_t color, uint8_t opacity) {
  drawMapLine(buffer, x0, y0, x1, y1, color, opacity);
  if (CHMI_RADAR_ZOOM > 1)
    drawMapLine(buffer, x0 + 1, y0 + 1, x1 + 1, y1 + 1, color, opacity);
}

// Stupnice intenzity srážek. Šest odstínů palety ČHMÚ od nejsilnějšího po
// nejslabší, u každého odrazivost v dBZ a jí odpovídající srážky v mm/h podle
// Marshallova-Palmerova vztahu. Odstíny jsou přesně ty, které dorazí z PNG,
// takže je noční paleta obarví stejně jako samotné srážky na mapě.
// Bez řádku se jménem zdroje: ten se vybírá v nastavení a na každém snímku by
// jen ubíral místo. Stupnici popisují její vlastní čísla. Na 7" leží vlevo
// dole, Barlow, s většími vzorky.
constexpr int LEGEND_ROW = LAYERED_VIEW ? 19 : 13;
constexpr int LEGEND_SWATCH = LAYERED_VIEW ? 12 : 9;
constexpr int LEGEND_HEADER = LAYERED_VIEW ? 18 : 12;
constexpr int LEGEND_WIDTH = LAYERED_VIEW ? 112 : 96;
constexpr int LEGEND_HEIGHT = LEGEND_HEADER + 6 * LEGEND_ROW + 2;
constexpr int LEGEND_X = LAYERED_VIEW ? 12 : 30;
constexpr int LEGEND_Y = LAYERED_VIEW ? VIEW_HEIGHT - LEGEND_HEIGHT - 8 : 142;

template <typename Pixel>
void drawIntensityLegend(Pixel *buffer, bool rainViewerSource) {
  // Paleta musí sedět s tím, co je zrovna na displeji - stejná žlutá znamená
  // na jedné stupnici 40 dBZ a na druhé 35 - proto si každý zdroj nese vlastní
  // tabulku a stupnice říká, kterou z nich právě čteš. Sloupec mm/h je
  // Marshallův-Palmerův převod (Z = 200 R^1.6), takže se obě čtou stejně.
  static const uint16_t chmiColors[6] = {0xa000, 0xf800, 0xfc20,
                                         0xe6e0, 0x05e0, 0x001f};
  // dBZ podle indexu palety ČHMÚ (182 = 56 dBZ, po 4 dolů, jako server
  // infra/rain): oranžová je 44, žlutá 36, zelená 24 a modrá 12 dBZ. Stupnice
  // dřív uváděla 46/40/32/20 a podle toho i mm/h; chybu našel MeteoPlaneRadar
  // (0.8.5) na skutečných snímcích.
  static const char *chmiLabels[6] = {">56 / >100", "52 / 65", "44 / 20",
                                      "36 / 6.5",   "24 / 1.2", "12 / 0.2"};
  static const uint16_t rainViewerColors[6] = {0xfd5f, 0xc000, 0xfa20,
                                               0xfd40, 0x02b1, 0x051c};
  static const char *rainViewerLabels[6] = {">55 / >100", "50 / 49", "45 / 24",
                                            "40 / 12",    "30 / 2.7", "20 / 0.7"};
  const uint16_t *levelColors = rainViewerSource ? rainViewerColors : chmiColors;
  const char *const *levelLabels =
      rainViewerSource ? rainViewerLabels : chmiLabels;
  const uint16_t unitColor = mapTint(0x8410);
  const uint16_t labelColor = mapTint(0xffff);
  const uint16_t swatchEdge = mapTint(0x4208);
  constexpr int swatch = LEGEND_SWATCH;
  // Text se svisle vystředí na vzorek.
  const int textOffset = (swatch - mapLabelCapHeight() + 1) / 2;
  fillMapRect(buffer, LEGEND_X - 2, LEGEND_Y - 2, LEGEND_WIDTH, LEGEND_HEIGHT,
              0x0000, 100);
  drawMapLabel(buffer, LEGEND_X, LEGEND_Y + (LAYERED_VIEW ? 2 : 0),
               LAYERED_VIEW ? "dBZ / mm/h" : "DBZ / MM/H", unitColor, 100);
  for (int level = 0; level < 6; ++level) {
    const int rowY = LEGEND_Y + LEGEND_HEADER + level * LEGEND_ROW;
    fillMapRect(buffer, LEGEND_X, rowY, swatch, swatch,
                mapTint(levelColors[level]), 100);
    for (int offset = 0; offset < swatch; ++offset) {
      setMapPixel(buffer, LEGEND_X + offset, rowY, swatchEdge, 100);
      setMapPixel(buffer, LEGEND_X + offset, rowY + swatch - 1, swatchEdge, 100);
      setMapPixel(buffer, LEGEND_X, rowY + offset, swatchEdge, 100);
      setMapPixel(buffer, LEGEND_X + swatch - 1, rowY + offset, swatchEdge, 100);
    }
    drawMapLabel(buffer, LEGEND_X + swatch + 5, rowY + textOffset,
                 levelLabels[level], labelColor, 100);
  }
}

// Jedno město: tečka a vedle ní popisek. Vrací false, když se na displej nebo
// mezi ostatní popisky nevešlo.
template <typename Pixel>
bool drawMapCity(Pixel *buffer, const RadarProjection &projection,
                 MapLabelPlacer &placer, float latitude, float longitude,
                 const char *label, uint16_t cityColor, uint8_t opacity) {
  int x = 0;
  int y = 0;
  projectRadarPoint(projection, latitude, longitude, x, y);
  const int deltaX = x - VIEW_WIDTH / 2;
  const int deltaY = y - VIEW_HEIGHT / 2;
  if (!mapInsideView(deltaX, deltaY, 225)) return false;

  const int capHeight = mapLabelCapHeight();
  const int padding = LAYERED_VIEW ? 3 : 2;
  const int dot = LAYERED_VIEW ? 3 : 2;
  const int textWidth = mapLabelWidth(label);
  MapLabelBox box = {x + dot + 4, y - capHeight / 2 - padding,
                     textWidth + 2 * padding, capHeight + 2 * padding};
  if (box.x + box.width >= VIEW_WIDTH) box.x = x - dot - 4 - box.width;
  // Na kulatém nahoře leží řádek s časem; na 7" je čas ve sloupci vedle.
  const int topLimit = SCREEN_ROUND ? 54 : 4;
  if (box.x < 0 || box.y < topLimit || box.y + box.height >= VIEW_HEIGHT)
    return false;
  if (!placer.claim(box)) return false;

  const uint16_t white = mapTint(0xffff);
  for (int offsetY = -dot; offsetY <= dot; ++offsetY)
    for (int offsetX = -dot; offsetX <= dot; ++offsetX)
      if (offsetX * offsetX + offsetY * offsetY <= dot * dot)
        setMapPixel(buffer, x + offsetX, y + offsetY, white, opacity);
  fillMapRect(buffer, box.x, box.y, box.width, box.height, 0x0000, opacity);
  drawMapLabel(buffer, box.x + padding, box.y + padding, label, cityColor,
               opacity);
  return true;
}

// Mapa ČR: hranice státu a krajská města. Kompozice ČHMÚ nikdy nesahá dál,
// takže se tady nic ořezávat nemusí.
template <typename Pixel>
void drawCzechMapLayer(Pixel *buffer, const RadarProjection &projection,
                       MapLabelPlacer &placer, uint16_t radiusKm,
                       uint16_t borderColor, uint16_t cityColor,
                       uint8_t opacity) {
  int previousX = 0;
  int previousY = 0;
  for (size_t index = 0;
       index < sizeof(CZECH_MAP_BORDER) / sizeof(CZECH_MAP_BORDER[0]);
       ++index) {
    const float longitude =
        CZECH_MAP_LON_ORIGIN +
        CZECH_MAP_BORDER[index].longitude * CZECH_MAP_COORD_SCALE;
    const float latitude =
        CZECH_MAP_LAT_ORIGIN +
        CZECH_MAP_BORDER[index].latitude * CZECH_MAP_COORD_SCALE;
    int x = 0;
    int y = 0;
    projectRadarPoint(projection, latitude, longitude, x, y);
    if (index > 0)
      drawMapStroke(buffer, previousX, previousY, x, y, borderColor, opacity);
    previousX = x;
    previousY = y;
  }

  // Na 7" je na celá jména místa dost; kdo se nevejde, toho placer vynechá.
  const bool showFullNames = LAYERED_VIEW || (radiusKm > 0 && radiusKm <= 50);
  for (uint8_t tier = 1; tier <= 2; ++tier)
    for (const CzechMapCity &city : CZECH_MAP_CITIES) {
      if (city.tier != tier) continue;
      drawMapCity(buffer, projection, placer, city.latitude, city.longitude,
                  showFullNames ? city.name : city.label, cityColor, opacity);
    }
}

// Leží české město ve vlastním seznamu? Porovnává se poloha, ne jméno:
// evropská data píší některá jinak ("Usti nad Labem" proti našemu "Usti n.
// L.") a podle jména by se nakreslila dvakrát.
bool haveCzechCity(float latitude, float longitude) {
  constexpr float TOLERANCE = 0.05f;  // zhruba pět kilometrů
  for (const CzechMapCity &city : CZECH_MAP_CITIES)
    if (fabsf(city.latitude - latitude) <= TOLERANCE &&
        fabsf(city.longitude - longitude) <= TOLERANCE)
      return true;
  return false;
}

// Mapa Evropy pro RainViewer. Pokrývá celý kontinent, ale na displeji je vždy
// jen výsek, takže se všechno nejdřív ořeže viditelným oknem; bez toho by se
// kreslení třiceti tisíc bodů vleklo.
template <typename Pixel>
void drawEuropeMapLayer(Pixel *buffer, const RadarProjection &projection,
                        MapLabelPlacer &placer, uint16_t radiusKm,
                        uint16_t borderColor, uint16_t cityColor,
                        uint8_t opacity) {
  float southLatitude = 0.0f;
  float northLatitude = 0.0f;
  float westLongitude = 0.0f;
  float eastLongitude = 0.0f;
  rainViewerWindow(southLatitude, northLatitude, westLongitude,
                   eastLongitude);

  const auto pointLongitude = [](uint16_t value) {
    return EU_LON_ORIGIN + value * EU_COORD_SCALE;
  };
  const auto pointLatitude = [](uint16_t value) {
    return EU_LAT_ORIGIN + value * EU_COORD_SCALE;
  };

  for (int ring = 0; ring < EU_RING_COUNT; ++ring) {
    const uint16_t first = EU_RING_OFFSETS[ring];
    const uint16_t last = EU_RING_OFFSETS[ring + 1];
    if (last - first < 2) continue;

    // Obálka celého prstence: když mine okno, přeskočí se rovnou celý stát.
    // Právě tohle drží kreslení levné - při rozsahu 25 km takhle odpadne
    // skoro všechno.
    uint16_t minX = 0xffff;
    uint16_t maxX = 0;
    uint16_t minY = 0xffff;
    uint16_t maxY = 0;
    for (uint16_t index = first; index < last; ++index) {
      const uint16_t x = EU_BORDER_PTS[index][0];
      const uint16_t y = EU_BORDER_PTS[index][1];
      if (x < minX) minX = x;
      if (x > maxX) maxX = x;
      if (y < minY) minY = y;
      if (y > maxY) maxY = y;
    }
    if (pointLongitude(maxX) < westLongitude ||
        pointLongitude(minX) > eastLongitude)
      continue;
    if (pointLatitude(maxY) < southLatitude ||
        pointLatitude(minY) > northLatitude)
      continue;

    // Úsečka se kreslí, jakmile je v okně kterýkoli z jejích konců. Kdyby se
    // vyžadovaly oba, hranice by u kraje displeje končila utnutá.
    int previousX = 0;
    int previousY = 0;
    bool previousInside = false;
    bool firstPoint = true;
    for (uint16_t index = first; index < last; ++index) {
      const float longitude = pointLongitude(EU_BORDER_PTS[index][0]);
      const float latitude = pointLatitude(EU_BORDER_PTS[index][1]);
      const bool inside =
          latitude >= southLatitude && latitude <= northLatitude &&
          longitude >= westLongitude && longitude <= eastLongitude;
      int x = 0;
      int y = 0;
      projectRadarPoint(projection, latitude, longitude, x, y);
      if (!firstPoint && (inside || previousInside))
        drawMapStroke(buffer, previousX, previousY, x, y, borderColor,
                      opacity);
      previousX = x;
      previousY = y;
      previousInside = inside;
      firstPoint = false;
    }
  }

  // Čím dál je pohled, tím méně měst se vejde, aby zůstal čitelný.
  const uint8_t maxTier = radiusKm > 0 && radiusKm <= 50    ? 3
                          : radiusKm > 0 && radiusKm <= 100 ? 2
                                                            : 1;
  const bool showFullNames = LAYERED_VIEW || (radiusKm > 0 && radiusKm <= 50);
  for (uint8_t tier = 1; tier <= maxTier; ++tier) {
    for (const EuCity &city : EU_CITIES) {
      if (city.tier != tier) continue;
      if (city.lat < southLatitude || city.lat > northLatitude ||
          city.lon < westLongitude || city.lon > eastLongitude)
        continue;
      // Česká města kreslíme z vlastního seznamu - jsou to táž místa, ale se
      // zkratkami, které lidé znají (PHA místo PRAH).
      if (haveCzechCity(city.lat, city.lon)) continue;
      drawMapCity(buffer, projection, placer, city.lat, city.lon,
                  showFullNames ? city.name : city.abbr, cityColor, opacity);
    }
    if (tier > 2) continue;
    for (const CzechMapCity &city : CZECH_MAP_CITIES) {
      if (city.tier != tier) continue;
      drawMapCity(buffer, projection, placer, city.latitude, city.longitude,
                  showFullNames ? city.name : city.label, cityColor, opacity);
    }
  }
}

template <typename Pixel>
void drawMapOverlay(Pixel *buffer, float markerLatitude,
                    float markerLongitude, uint16_t radiusKm,
                    const RadarProjection &projection, uint8_t opacity) {
  const MapCanvasSize canvasSize(VIEW_WIDTH, VIEW_HEIGHT);
  if (opacity == 0) return;
  const uint16_t borderColor = mapTint(0xbdf7);
  const uint16_t cityColor = mapTint(0x07ff);

  // Stupnice vysvětluje barvy srážek; bez nich by jen zabírala místo.
  portENTER_CRITICAL(&stateMux);
  const bool showLegend = legendEnabled && precipitationEnabled;
  portEXIT_CRITICAL(&stateMux);

  // Stupnice zabírá kus levé strany, proto do seznamu obsazených míst vstupuje
  // jako první; bez ní se ta plocha uvolní zpět popiskům měst.
  MapLabelPlacer placer;
  if (showLegend) {
    placer.claim(MapLabelBox{LEGEND_X - 2, LEGEND_Y - 2, LEGEND_WIDTH,
                             LEGEND_HEIGHT});
  }

  if (projection.rainViewer) {
    drawEuropeMapLayer(buffer, projection, placer, radiusKm, borderColor,
                       cityColor, opacity);
  } else {
    drawCzechMapLayer(buffer, projection, placer, radiusKm, borderColor,
                      cityColor, opacity);
  }

  int markerX = 0;
  int markerY = 0;
  projectRadarPoint(projection, markerLatitude, markerLongitude, markerX,
                    markerY);
  const uint16_t white = mapTint(0xffff);
  const int markerDeltaX = markerX - VIEW_WIDTH / 2;
  const int markerDeltaY = markerY - VIEW_HEIGHT / 2;
  if (mapInsideView(markerDeltaX, markerDeltaY, 225)) {
    // Na 7" kříž o dva pixely tlustý a delší, jinak by se v plném rozlišení
    // ztrácel.
    const int arm = LAYERED_VIEW ? 12 : 9;
    for (int offset = -arm; offset <= arm; ++offset)
      for (int width = 0; width < CHMI_RADAR_ZOOM; ++width) {
        setMapPixel(buffer, markerX + offset, markerY + width, white, opacity);
        setMapPixel(buffer, markerX + width, markerY + offset, white, opacity);
      }
  }

  // Na 7" je stupnice ve sloupci vedle mapy, i se slovy.
  if (showLegend && !LAYERED_VIEW) drawIntensityLegend(buffer, projection.rainViewer);
}

template <typename Pixel>
void drawDisplayRing(Pixel *buffer) {
  // Obdélníkový 7" žádný kruh nemá.
  if (!SCREEN_ROUND) return;
  const int centerX = CHMI_RADAR_WIDTH / 2;
  const int centerY = CHMI_RADAR_HEIGHT / 2;
  constexpr uint16_t gray = 0x4208;
  for (int degree = 0; degree < 360; ++degree) {
    const float angle = degree * 0.017453292519943295f;
    const int x = centerX + lroundf(cosf(angle) * 238.0f);
    const int y = centerY + lroundf(sinf(angle) * 238.0f);
    if (x >= 0 && x < CHMI_RADAR_WIDTH && y >= 0 && y < CHMI_RADAR_HEIGHT)
      storeRadarPixel(buffer[y * CHMI_RADAR_WIDTH + x], gray);
  }
}

// --- Blesky -------------------------------------------------------------------
constexpr size_t OVERLAY_STROKE_CAPACITY = 2048;
// Hranice stáří barev: čerstvý úder bílý, pak žlutá, oranžová a červená.
constexpr uint32_t STROKE_WHITE_SECONDS = 2 * 60;
constexpr uint32_t STROKE_YELLOW_SECONDS = 5 * 60;
constexpr uint32_t STROKE_ORANGE_SECONDS = 10 * 60;
constexpr uint32_t STROKE_RED_SECONDS = 20 * 60;
// Snímek, který se nehýbe (pauza na konci animace nebo jediný snímek), se
// kvůli stárnutí úderů překreslí aspoň takhle často.
constexpr unsigned long OVERLAY_REFRESH_MS = 30000;
constexpr int DISPLAY_RADIUS_PX = 236;

// V noční paletě by údery prošly převodem srážek a splynuly by s červeným
// deštěm do tmavé skvrny. Dostanou proto vlastní světle červené odstíny: jas
// zůstane v pořadí podle stáří, jen se posune k bílé, aby byl úder vidět
// i přes nejsilnější srážky.
uint16_t overlayColor(uint16_t color, bool nightVisual) {
  if (!nightVisual) return color;
  const int red = (color >> 11) * 255 / 31;
  const int green = ((color >> 5) & 0x3F) * 255 / 63;
  const int blue = (color & 0x1F) * 255 / 31;
  const int luminance = (red * 3 + green * 6 + blue) / 10;
  const int tint = luminance / 2;
  return static_cast<uint16_t>((0x1F << 11) | ((tint * 63 / 255) << 5) |
                               (tint * 31 / 255));
}

// Poloha v pixelech displeje s desetinnou přesností. Celočíselná projekce
// map stačí, ale při rozsahu 25 km je jeden zdrojový pixel ČHMÚ přes deset
// pixelů displeje a údery by se skládaly do mřížky.
bool projectStroke(const RadarProjection &projection, float latitude,
                   float longitude, int &x, int &y) {
  if (projection.rainViewer) {
    rainViewerProject(latitude, longitude, x, y);
    x *= CHMI_RADAR_ZOOM;
    y *= CHMI_RADAR_ZOOM;
  } else {
    const float sourceX = (longitude - LON_LEFT) * (imageWidth - 1) /
                          (LON_RIGHT - LON_LEFT);
    const float top = mercatorY(LAT_TOP);
    const float bottom = mercatorY(LAT_BOTTOM);
    const float sourceY =
        (top - mercatorY(latitude)) * (imageHeight - 1) / (top - bottom);
    x = lroundf((sourceX - projection.cropX1) * VIEW_WIDTH /
                (projection.cropX2 - projection.cropX1 + 1));
    y = lroundf((sourceY - projection.cropY1) * VIEW_HEIGHT /
                (projection.cropY2 - projection.cropY1 + 1));
  }
  const int dx = x - VIEW_WIDTH / 2;
  const int dy = y - VIEW_HEIGHT / 2;
  return mapInsideView(dx, dy, DISPLAY_RADIUS_PX);
}

void drawStroke(uint16_t *buffer, int x, int y, uint32_t ageSeconds,
                bool nightVisual) {
  constexpr uint16_t shadow = 0x0000;
  if (ageSeconds <= STROKE_WHITE_SECONDS) {
    // Čerstvý úder jako malý blesk se stínem, aby byl vidět i přes žlutou
    // a červenou srážku. Je jen devět pixelů vysoký: husté bouřkové buňky by
    // jinak splynuly do svislých pruhů.
    // Na 7" se kreslí v plném rozlišení, a tak dvakrát větší a s dvojitou
    // čarou, aby měl na displeji stejnou velikost jako dřív.
    const uint16_t color = overlayColor(0xFFFF, nightVisual);
    constexpr int s = CHMI_RADAR_ZOOM;
    const auto bolt = [&](int x0, int y0, int x1, int y1, uint16_t lineColor) {
      for (int width = 0; width < s; ++width)
        drawMapLine(buffer, x + x0 * s + width, y + y0 * s, x + x1 * s + width,
                    y + y1 * s, lineColor, 100);
    };
    bolt(3, -4, 0, -1, shadow);
    bolt(0, -1, 2, -1, shadow);
    bolt(2, -1, -1, 5, shadow);
    bolt(2, -5, -1, -2, color);
    bolt(-1, -2, 1, -2, color);
    bolt(1, -2, -2, 4, color);
    return;
  }
  // Starší údery jsou jen křížky: blesk opakovaný stokrát by z bouřkové linie
  // udělal umělé čárkované sloupce. Velikost s věkem ubývá.
  const uint16_t color = overlayColor(
      ageSeconds <= STROKE_YELLOW_SECONDS   ? 0xFF00
      : ageSeconds <= STROKE_ORANGE_SECONDS ? 0xFC00
                                            : 0xF945,
      nightVisual);
  constexpr int s = CHMI_RADAR_ZOOM;
  const int arm = (ageSeconds <= STROKE_ORANGE_SECONDS ? 2 : 1) * s;
  fillMapRect(buffer, x + s, y + s, s, s, shadow, 100);
  for (int offset = -arm; offset <= arm + s - 1; ++offset)
    for (int width = 0; width < s; ++width) {
      setMapPixel(buffer, x + offset, y + width, color, 100);
      setMapPixel(buffer, x + width, y + offset, color, 100);
    }
}

// Kreslí se až po mapě a srážkách. Obrys displeje už ve snímku je; údery se
// ořezávají pár pixelů před ním, aby přes něj nepřečuhovaly.
void drawLightningOverlay(uint16_t *buffer, const RadarProjection &projection,
                          bool nightVisual) {
  const MapCanvasSize canvasSize(VIEW_WIDTH, VIEW_HEIGHT);
  portENTER_CRITICAL(&stateMux);
  const bool enabled = lightningOverlayEnabled;
  const float alarmLatitude = lightningAlarmLatitude;
  const float alarmLongitude = lightningAlarmLongitude;
  const uint8_t alarmRadiusKm = lightningAlarmRadiusKm;
  const uint8_t alarmMinutes = lightningAlarmMinutes;
  portEXIT_CRITICAL(&stateMux);
  overlayDrawnAt = millis();
  overlayGeneration = lightningServiceGeneration();
  const time_t now = time(nullptr);
  if (!enabled || now < VALID_TIME_THRESHOLD) return;
  if (overlayStrokes == nullptr) {
    overlayStrokes = static_cast<LightningStroke *>(heap_caps_malloc(
        OVERLAY_STROKE_CAPACITY * sizeof(LightningStroke),
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (overlayStrokes == nullptr) return;
  }
  const uint32_t nowSeconds = static_cast<uint32_t>(now);
  const size_t count = lightningServiceCopyStrokes(
      overlayStrokes, OVERLAY_STROKE_CAPACITY, nowSeconds - STROKE_RED_SECONDS);

  // Kruh výstrahy jen tehdy, když v něm opravdu blýská. Stálý kruh by na
  // mapě jen překážel a na celé republice by měl pár pixelů.
  LightningProximity proximity;
  if (lightningServiceProximity(alarmLatitude, alarmLongitude, alarmRadiusKm,
                                alarmMinutes * 60U, proximity) &&
      proximity.count > 0) {
    int centerX = 0;
    int centerY = 0;
    int edgeX = 0;
    int edgeY = 0;
    projectStroke(projection, alarmLatitude, alarmLongitude, centerX, centerY);
    projectStroke(projection, alarmLatitude + alarmRadiusKm / 111.32f,
                  alarmLongitude, edgeX, edgeY);
    const int radius = abs(edgeY - centerY);
    const uint16_t red = overlayColor(0xF800, nightVisual);
    if (radius >= 3) {
      drawMapCircle(buffer, centerX, centerY, radius, red, 100);
      drawMapCircle(buffer, centerX, centerY, radius + 1, red, 60);
    }
  }

  // Od nejstarších k nejnovějším, aby čerstvý úder ležel navrch.
  constexpr uint32_t bands[] = {STROKE_RED_SECONDS, STROKE_ORANGE_SECONDS,
                                STROKE_YELLOW_SECONDS, STROKE_WHITE_SECONDS};
  for (size_t band = 0; band < 4; ++band) {
    const uint32_t upper = bands[band];
    const uint32_t lower = band + 1 < 4 ? bands[band + 1] : 0;
    for (size_t index = 0; index < count; ++index) {
      const LightningStroke &stroke = overlayStrokes[index];
      const uint32_t age = stroke.epochSeconds >= nowSeconds
                               ? 0
                               : nowSeconds - stroke.epochSeconds;
      if (age > upper || (lower > 0 && age <= lower)) continue;
      int x = 0;
      int y = 0;
      if (!projectStroke(projection, stroke.latitude, stroke.longitude, x, y))
        continue;
      drawStroke(buffer, x, y, age, nightVisual);
    }
  }
}

void radarProjectionBounds(float latitude, float longitude, uint16_t radiusKm,
                           int &cropX1, int &cropX2, int &cropY1,
                           int &cropY2) {
  const uint16_t projectionRadiusKm =
      radiusKm == 0 ? WHOLE_COUNTRY_RADIUS_KM : radiusKm;
  if (radiusKm == 0) {
    latitude = WHOLE_COUNTRY_LATITUDE;
    longitude = WHOLE_COUNTRY_LONGITUDE;
  }
  const float latitudeSpan = projectionRadiusKm / 111.32f;
  // Obrázek může být širší než vysoký (7"); pixely zůstanou čtvercové.
  const float longitudeSpan =
      projectionRadiusKm /
      (111.32f * cosf(latitude * 0.017453292519943295f)) *
      CHMI_RADAR_WIDTH / CHMI_RADAR_HEIGHT;
  cropX1 = longitudeToX(longitude - longitudeSpan);
  cropX2 = longitudeToX(longitude + longitudeSpan);
  cropY1 = latitudeToY(latitude + latitudeSpan);
  cropY2 = latitudeToY(latitude - latitudeSpan);
}

// Projekce podle právě zvoleného zdroje. RainViewer si přiblížení určuje sám,
// takže se mu jen nastaví pohled; ČHMÚ potřebuje spočítat výřez kompozice.
RadarProjection currentProjection(float latitude, float longitude,
                                  uint16_t radiusKm) {
  RadarProjection projection;
  portENTER_CRITICAL(&stateMux);
  projection.rainViewer = radarSource == CLOCK_RADAR_SOURCE_RAINVIEWER;
  portEXIT_CRITICAL(&stateMux);
  if (projection.rainViewer) {
    rainViewerSetView(latitude, longitude, radiusKm);
    return projection;
  }
  radarProjectionBounds(latitude, longitude, radiusKm, projection.cropX1,
                        projection.cropX2, projection.cropY1,
                        projection.cropY2);
  return projection;
}

// --- Obraz 7" -------------------------------------------------------------
// Zápůjčka sdílených snímků, pod kterou vznikl obraz v activeDisplayBuffer.
// Když si pár mezitím vzala jiná obrazovka, obraz už neplatí.
uint32_t displayLease = 0;

uint16_t rgb332ToRgb565(uint8_t color);

// Stupně ČHMÚ ze snímku dvakrát zvětšené do obrazu. Pixel obrazu leží mezi
// čtyřmi pixely snímku a bere je s váhami 9 : 3 : 3 : 1 (dvojnásobné
// bilineární zvětšení); vyhlazuje se stupeň, takže hranice mezi barvami
// zůstávají ostré, jen bez schodů.
// Řádky stupňů: uložený snímek z ČHMÚ PNG, nebo snímek ze serveru rozbalovaný
// po řádcích. Ukazatel ze streamu platí jen do dalšího nového řádku.
struct LevelRows {
  const uint8_t *frame = nullptr;
  RadarBundleRows *stream = nullptr;
  const uint8_t *row(int y) {
    return stream != nullptr ? stream->row(y) : frame + y * CHMI_RADAR_WIDTH;
  }
};

bool composeLevels(uint16_t *target, LevelRows &source, bool night) {
  static_assert(CHMI_RADAR_ZOOM == 2 || !LAYERED_VIEW,
                "Vyhlazené zvětšení počítá s dvojnásobkem");
  uint16_t colors[16];
  for (size_t level = 0; level < 16; ++level)
    colors[level] = night ? nightRadarColor(rgb565ToRgb332(
                                CHMI_LEVEL_COLORS[level]))
                          : CHMI_LEVEL_COLORS[level];
  colors[0] = 0;
  const uint16_t noData =
      night ? nightRadarColor(rgb565ToRgb332(CHMI_NO_DATA_COLOR))
            : CHMI_NO_DATA_COLOR;
  const auto rain = [](uint8_t value) -> uint32_t {
    return value == LEVEL_NO_DATA ? 0 : value;
  };
  for (int y = 0; y < VIEW_HEIGHT; ++y) {
    const int nearY = y >> 1;
    const int farY = constrain((y & 1) ? nearY + 1 : nearY - 1, 0,
                               CHMI_RADAR_HEIGHT - 1);
    // Nejdřív vyšší z obou řádků: další rozbalení by starší ukazatel
    // zneplatnilo.
    if (source.row(max(nearY, farY)) == nullptr) return false;
    const uint8_t *nearRow = source.row(nearY);
    const uint8_t *farRow = source.row(farY);
    if (nearRow == nullptr || farRow == nullptr) return false;
    uint16_t *output = target + y * VIEW_WIDTH;
    for (int x = 0; x < VIEW_WIDTH; ++x) {
      const int nearX = x >> 1;
      const int farX = constrain((x & 1) ? nearX + 1 : nearX - 1, 0,
                                 CHMI_RADAR_WIDTH - 1);
      const uint8_t nearest = nearRow[nearX];
      const uint32_t value =
          (rain(nearest) * 9 + rain(nearRow[farX]) * 3 +
           rain(farRow[nearX]) * 3 + rain(farRow[farX])) >> 4;
      const uint32_t level = (value + LEVEL_STEP / 2) / LEVEL_STEP;
      output[x] = level == 0 && nearest == LEVEL_NO_DATA
                      ? noData
                      : colors[level > 15 ? 15 : level];
    }
  }
  return true;
}

// Snímek RainVieweru (RGB332, hotové barvy) dvakrát zvětšený. Stupně tu
// nejsou, takže se vyhlazuje barva, se stejnými vahami 9 : 3 : 3 : 1 jako
// u ČHMÚ. Černá je průhledná: barva je průměr jen barevných sousedů a pixel
// se vybarví, když na ně připadne aspoň polovina váhy. Okraj srážek tak leží
// na půl cesty jako u ČHMÚ a netáhne se za ním tmavý lem.
//
// Dlaždice RainVieweru mají poloprůhledné okraje. Po složení na černou
// a převodu do RGB332 z nich zbudou tmavé olivové a hnědé pixely, které by
// vyhlazení rozmazalo do špinavého lemu; všechny barvy srážek jsou světlé,
// takže se tmavé pixely počítají za prázdné.
void composeColors(uint16_t *target, const uint8_t *source, bool night) {
  uint16_t palette[256];
  for (size_t color = 0; color < 256; ++color) {
    const uint16_t day = rgb332ToRgb565(static_cast<uint8_t>(color));
    const uint8_t brightest =
        max(max((day >> 11) << 3, ((day >> 5) & 0x3f) << 2), (day & 0x1f) << 3);
    palette[color] =
        brightest < 64 ? 0
        : night        ? nightRadarColor(static_cast<uint8_t>(color))
                       : day;
  }
  for (int y = 0; y < VIEW_HEIGHT; ++y) {
    const int nearY = y >> 1;
    const int farY = constrain((y & 1) ? nearY + 1 : nearY - 1, 0,
                               CHMI_RADAR_HEIGHT - 1);
    const uint8_t *nearRow = source + nearY * CHMI_RADAR_WIDTH;
    const uint8_t *farRow = source + farY * CHMI_RADAR_WIDTH;
    uint16_t *output = target + y * VIEW_WIDTH;
    for (int x = 0; x < VIEW_WIDTH; ++x) {
      const int nearX = x >> 1;
      const int farX = constrain((x & 1) ? nearX + 1 : nearX - 1, 0,
                                 CHMI_RADAR_WIDTH - 1);
      const uint8_t samples[4] = {nearRow[nearX], nearRow[farX],
                                  farRow[nearX], farRow[farX]};
      // Nejčastější případ - všude stejně (i všude prázdno) - bez počítání.
      if (samples[0] == samples[1] && samples[0] == samples[2] &&
          samples[0] == samples[3]) {
        output[x] = palette[samples[0]];
        continue;
      }
      static constexpr uint32_t weights[4] = {9, 3, 3, 1};
      uint32_t coverage = 0;
      uint32_t red = 0;
      uint32_t green = 0;
      uint32_t blue = 0;
      for (size_t sample = 0; sample < 4; ++sample) {
        const uint16_t color = palette[samples[sample]];
        if (color == 0) continue;
        const uint32_t weight = weights[sample];
        coverage += weight;
        red += (color >> 11) * weight;
        green += ((color >> 5) & 0x3f) * weight;
        blue += (color & 0x1f) * weight;
      }
      if (coverage < 8) {
        output[x] = 0;
        continue;
      }
      output[x] = static_cast<uint16_t>(((red / coverage) << 11) |
                                        ((green / coverage) << 5) |
                                        (blue / coverage));
    }
  }
}

// Složí obraz 7" do sdíleného snímku targetBuffer: srážky (bez snímku jen
// černé pozadí), přes ně mapa a blesky. False, když pár zrovna patří jiné
// obrazovce nebo si ho během skládání vzala.
// Snímek ze serveru přijde jako serverRows (frame je pak nullptr) a rozbaluje
// se po řádcích rovnou do obrazu.
bool composeView(uint8_t targetBuffer, const uint8_t *frame,
                 RadarBundleRows *serverRows, bool nightVisual,
                 float latitude, float longitude, uint16_t radiusKm,
                 uint8_t mapOpacityValue, bool overlay, uint32_t &lease) {
  if (!sharedFramesReserve()) return false;
  lease = sharedFramesBeginRender(SharedFrameUser::Radar);
  if (lease == 0) return false;
  uint16_t *target = sharedFrame(targetBuffer);
  portENTER_CRITICAL(&stateMux);
  const bool rainViewer = radarSource == CLOCK_RADAR_SOURCE_RAINVIEWER;
  portEXIT_CRITICAL(&stateMux);
  if (serverRows != nullptr) {
    LevelRows rows;
    rows.stream = serverRows;
    if (!composeLevels(target, rows, nightVisual) || !serverRows->finish()) {
      // Poškozený snímek se nezobrazí; obraz zůstane na předchozím.
      sharedFramesEndRender(SharedFrameUser::Radar);
      return false;
    }
  } else if (frame == nullptr) {
    memset(target, 0, VIEW_PIXEL_COUNT * sizeof(uint16_t));
  } else if (rainViewer) {
    composeColors(target, frame, nightVisual);
  } else {
    LevelRows rows;
    rows.frame = frame;
    composeLevels(target, rows, nightVisual);
  }
  // Rozměr kompozice se nastavuje při dekódování; snímek z cache ho zná.
  if (imageWidth <= 0 || imageHeight <= 0) {
    imageWidth = RADAR_SOURCE_WIDTH;
    imageHeight = RADAR_SOURCE_HEIGHT;
  }
  const RadarProjection projection =
      currentProjection(latitude, longitude, radiusKm);
  mapNight = nightVisual;
  drawMapOverlay(target, latitude, longitude, radiusKm, projection,
                 mapOpacityValue);
  mapNight = false;
  if (overlay) drawLightningOverlay(target, projection, nightVisual);
  sharedFramesEndRender(SharedFrameUser::Radar);
  return sharedFramesLeaseValid(SharedFrameUser::Radar, lease);
}

// Snímek kulatého ze stupňů odrazivosti od serveru: barvy srážek, přes ně mapa
// a prstenec (dekódování z PNG je pekla rovnou do snímku), noční paleta a blesky
// stejným pořadím jako u snímků z ČHMÚ.
// Stupně se rozbalují po řádcích rovnou sem; false, když je snímek poškozený.
bool composeRoundFrame(uint16_t *target, RadarBundleRows &levels, bool nightVisual,
                       float latitude, float longitude, uint16_t radiusKm,
                       uint8_t mapOpacityValue, bool overlay) {
  for (int y = 0; y < CHMI_RADAR_HEIGHT; ++y) {
    const uint8_t *row = levels.row(y);
    if (row == nullptr) return false;
    uint16_t *output = target + y * CHMI_RADAR_WIDTH;
    for (int x = 0; x < CHMI_RADAR_WIDTH; ++x) {
      const uint8_t value = row[x];
      const uint32_t level =
          (static_cast<uint32_t>(value) + LEVEL_STEP / 2) / LEVEL_STEP;
      output[x] = value == LEVEL_NO_DATA ? CHMI_NO_DATA_COLOR
                                         : CHMI_LEVEL_COLORS[level > 15 ? 15 : level];
    }
  }
  if (!levels.finish()) return false;
  if (imageWidth <= 0 || imageHeight <= 0) {
    imageWidth = RADAR_SOURCE_WIDTH;
    imageHeight = RADAR_SOURCE_HEIGHT;
  }
  const RadarProjection projection =
      currentProjection(latitude, longitude, radiusKm);
  drawMapOverlay(target, latitude, longitude, radiusKm, projection,
                 mapOpacityValue);
  drawDisplayRing(target);
  if (nightVisual) applyNightRadarPalette(target);
  if (overlay) drawLightningOverlay(target, projection, nightVisual);
  return true;
}

bool showBaseMap(float latitude, float longitude, uint16_t radiusKm,
                 uint8_t mapOpacityValue, uint32_t revision) {
  // Jen obraz: PNG buffer a rezervní snímek (na 7" 200 kB) potřebuje až
  // stahování z ČHMÚ, a se serverem radaru vůbec. Dřív se alokovaly už tady,
  // při každém otevření radaru, a krátce ležely vedle balíků ze serveru.
  if (!ensureDisplayBuffers()) return false;
  imageWidth = RADAR_SOURCE_WIDTH;
  imageHeight = RADAR_SOURCE_HEIGHT;
  const uint8_t targetBuffer = 1 - activeDisplayBuffer;
  portENTER_CRITICAL(&stateMux);
  const bool nightVisual = redNightMode;
  portEXIT_CRITICAL(&stateMux);
  uint32_t lease = 0;
  if (LAYERED_VIEW) {
    if (!composeView(targetBuffer, nullptr, nullptr, nightVisual, latitude,
                     longitude,
                     radiusKm, mapOpacityValue, true, lease))
      return false;
  } else {
    const RadarProjection projection =
        currentProjection(latitude, longitude, radiusKm);
    uint16_t *target = displayBuffers[targetBuffer];
    memset(target, 0, RADAR_PIXEL_COUNT * sizeof(uint16_t));
    drawMapOverlay(target, latitude, longitude, radiusKm, projection,
                   mapOpacityValue);
    drawDisplayRing(target);
    // Denními barvami: noční paleta se na celý snímek použije až potom.
    drawLightningOverlay(target, projection, false);
    if (nightVisual) applyNightRadarPalette(target);
  }
  portENTER_CRITICAL(&stateMux);
  if (!active || revision != requestRevision) {
    portEXIT_CRITICAL(&stateMux);
    return false;
  }
  activeDisplayBuffer = targetBuffer;
  displayLease = lease;
  activeRadiusKm = radiusKm;
  displayedFrame = -2;
  ready = false;
  frameTime[0] = '\0';
  ++generation;
  portEXIT_CRITICAL(&stateMux);
  return true;
}

bool decodeRadar(const uint8_t *pngData, size_t pngSize, float latitude,
                 float longitude, uint16_t radiusKm, uint8_t mapOpacityValue,
                 uint8_t *target) {
  if (pngData == nullptr || target == nullptr || !ensurePngDecoder() ||
      pngDecoder->openRAM(const_cast<uint8_t *>(pngData),
                          static_cast<int>(pngSize), drawDecodedLine) !=
      PNG_SUCCESS)
    return false;
  imageWidth = pngDecoder->getWidth();
  imageHeight = pngDecoder->getHeight();
  if (imageWidth <= 0 || imageHeight <= 0 || imageWidth > 2048) {
    pngDecoder->close();
    return false;
  }
  if (lineCapacity < static_cast<size_t>(imageWidth)) {
    if (lineBuffer != nullptr) heap_caps_free(lineBuffer);
    lineBuffer = static_cast<uint16_t *>(heap_caps_malloc(
        imageWidth * sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    for (uint8_t *&levels : levelLines) {
      if (levels != nullptr) heap_caps_free(levels);
      levels = LAYERED_VIEW ? static_cast<uint8_t *>(heap_caps_malloc(
                                  imageWidth, MALLOC_CAP_SPIRAM |
                                                  MALLOC_CAP_8BIT))
                            : nullptr;
    }
    const bool levelsReady =
        !LAYERED_VIEW || (levelLines[0] != nullptr && levelLines[1] != nullptr);
    lineCapacity = lineBuffer == nullptr || !levelsReady ? 0 : imageWidth;
  }
  if (lineBuffer == nullptr || lineCapacity == 0) {
    pngDecoder->close();
    return false;
  }

  const float markerLatitude = latitude;
  const float markerLongitude = longitude;
  int cropX1 = 0;
  int cropX2 = 0;
  int cropY1 = 0;
  int cropY2 = 0;
  radarProjectionBounds(latitude, longitude, radiusKm, cropX1, cropX2, cropY1,
                        cropY2);
  for (int x = 0; x < CHMI_RADAR_WIDTH; ++x) {
    sourceX[x] = cropX1 + static_cast<int64_t>(x) * (cropX2 - cropX1 + 1) /
                              CHMI_RADAR_WIDTH;
  }
  for (int y = 0; y < CHMI_RADAR_HEIGHT; ++y) {
    sourceY[y] = cropY1 + static_cast<int64_t>(y) * (cropY2 - cropY1 + 1) /
                              CHMI_RADAR_HEIGHT;
  }
  for (int x = 0; x < CHMI_RADAR_WIDTH; ++x) {
    sourceXFixed[x] = cropX1 * 256 - 128 +
                      static_cast<int32_t>((2LL * x + 1) * (cropX2 - cropX1 + 1) *
                                           128 / CHMI_RADAR_WIDTH);
  }
  for (int y = 0; y < CHMI_RADAR_HEIGHT; ++y) {
    sourceYFixed[y] = cropY1 * 256 - 128 +
                      static_cast<int32_t>((2LL * y + 1) * (cropY2 - cropY1 + 1) *
                                           128 / CHMI_RADAR_HEIGHT);
  }
  decodeTargetHoldsLevels = LAYERED_VIEW;
  dataX1 = longitudeToX(LON_DATA_RIGHT);
  dataY0 = latitudeToY(LAT_DATA_TOP);
  memset(target, 0, RADAR_PIXEL_COUNT);
  decodedLineCount = 0;
  decodedLinesSequential = true;
  decodeTarget = target;
  const int result = pngDecoder->decode(nullptr, 0);
  decodeTarget = nullptr;
  pngDecoder->close();
  const bool completeImage =
      decodedLinesSequential && decodedLineCount == imageHeight;
  portENTER_CRITICAL(&stateMux);
  lastDecodeResult = result;
  lastDecodedLineCount = decodedLineCount;
  acceptedCompleteDecodeError = result != PNG_SUCCESS && completeImage;
  portEXIT_CRITICAL(&stateMux);
  // Některé validní PNG soubory ČHMÚ vrátí v PNGdec chybu až po předání
  // posledního řádku. Přijmeme je pouze tehdy, když dekodér postupně předal
  // přesně celý neprokládaný obraz; částečný nebo neuspořádaný výstup dál
  // odmítáme.
  if (result != PNG_SUCCESS && !completeImage) return false;
  // Na 7" se mapa kreslí až do obrazu, ostře a přes zvětšené srážky.
  if (LAYERED_VIEW) return true;
  RadarProjection projection;
  projection.cropX1 = cropX1;
  projection.cropX2 = cropX2;
  projection.cropY1 = cropY1;
  projection.cropY2 = cropY2;
  drawMapOverlay(target, markerLatitude, markerLongitude, radiusKm, projection,
                 mapOpacityValue);
  drawDisplayRing(target);
  return true;
}

void frameTimeFromName(const char *fileName, char *output) {
  const char *timestamp = strstr(fileName, FILE_PREFIX);
  if (timestamp == nullptr) {
    output[0] = '\0';
    return;
  }
  timestamp += strlen(FILE_PREFIX);
  if (strlen(timestamp) < 13 || timestamp[8] != '.') {
    output[0] = '\0';
    return;
  }
  char number[5] = {};
  memcpy(number, timestamp, 4);
  const int year = atoi(number);
  memcpy(number, timestamp + 4, 2);
  number[2] = '\0';
  const int month = atoi(number);
  memcpy(number, timestamp + 6, 2);
  const int day = atoi(number);
  memcpy(number, timestamp + 9, 2);
  const int hour = atoi(number);
  memcpy(number, timestamp + 11, 2);
  const int minute = atoi(number);
  const time_t epoch =
      static_cast<time_t>(daysFromCivil(year, month, day)) * 86400L +
      hour * 3600L + minute * 60L;
  struct tm localTime = {};
  localtime_r(&epoch, &localTime);
  snprintf(output, 6, "%02d:%02d", localTime.tm_hour, localTime.tm_min);
}

bool currentRequest(float &latitude, float &longitude, uint16_t &radiusKm,
                    uint8_t &wantedFrameCount, uint8_t &mapOpacityValue,
                    uint32_t &revision) {
  portENTER_CRITICAL(&stateMux);
  const bool requested = active;
  latitude = centerLatitude;
  longitude = centerLongitude;
  radiusKm = centerRadiusKm;
  wantedFrameCount = requestedFrameCount;
  mapOpacityValue = mapOpacity;
  revision = requestRevision;
  portEXIT_CRITICAL(&stateMux);
  return requested;
}

// Převody žijí v MapCanvas.h, aby je sdílelo dekódování, mapa i RainViewer.
uint8_t rgb565ToRgb332(uint16_t color) { return mapRgb565ToRgb332(color); }

uint16_t rgb332ToRgb565(uint8_t color) { return mapRgb332ToRgb565(color); }

uint16_t nightRadarColor(uint8_t color) {
  uint8_t level = 0;
  switch (color) {
    case 0x00:
      return 0;
    // Stupně odrazivosti ČHMÚ od nejsilnějších po nejslabší. Po převodu
    // zdrojové palety do RGB332 zachováme jejich pořadí pomocí jasu červené.
    case 0xa0: level = 255; break;
    case 0xe0: level = 248; break;
    case 0xe8: level = 236; break;
    case 0xf0: level = 224; break;
    case 0xf4: level = 210; break;
    case 0xf8: level = 196; break;
    case 0x98: level = 180; break;
    case 0x38: level = 165; break;
    case 0x14: level = 150; break;
    case 0x0f: level = 132; break;
    case 0x03: level = 114; break;
    case 0x22: level = 96; break;
    case 0x21: level = 82; break;
    // Vlastní mapová vrstva a doplňkové barvy zdrojového PNG.
    case 0xff: level = 255; break;  // poloha a nejsilnější odraz
    case 0x1f: level = 210; break;  // města
    case 0xb6: level = 82; break;   // hranice ČR
    case 0x49: level = 48; break;   // okraj displeje
    case 0xdb: level = 64; break;   // pomocná kresba v PNG ČHMÚ
    default: {
      const uint8_t red = static_cast<uint8_t>(((color >> 5) & 0x07) * 255 / 7);
      const uint8_t green =
          static_cast<uint8_t>(((color >> 2) & 0x07) * 255 / 7);
      const uint8_t blue = static_cast<uint8_t>((color & 0x03) * 255 / 3);
      const uint16_t luminance =
          (static_cast<uint16_t>(red) * 54 +
           static_cast<uint16_t>(green) * 183 +
           static_cast<uint16_t>(blue) * 19) >> 8;
      level = constrain(static_cast<int>(luminance), 48, 170);
      break;
    }
  }
  // Maximum odpovídá stejné červené RGB(255,72,72), jakou používá noční UI.
  const uint8_t accent =
      static_cast<uint8_t>((static_cast<uint16_t>(level) * 72) / 255);
  return static_cast<uint16_t>(((level >> 3) << 11) |
                               ((accent >> 2) << 5) | (accent >> 3));
}

void applyNightRadarPalette(uint16_t *buffer) {
  for (size_t pixel = 0; pixel < RADAR_PIXEL_COUNT; ++pixel)
    buffer[pixel] = nightRadarColor(rgb565ToRgb332(buffer[pixel]));
}

bool ensurePendingFrame(size_t slot) {
  if (slot >= MAX_PENDING_REFRESH_FRAMES) return false;
  if (pendingPreparedFrames[slot] == nullptr) {
    pendingPreparedFrames[slot] = static_cast<uint8_t *>(heap_caps_malloc(
        RADAR_PIXEL_COUNT, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  }
  return pendingPreparedFrames[slot] != nullptr;
}

// Snímek animace připravený k zápisu: dekóduje se přímo do něj, takže ho
// přehrávač nesmí použít, dokud není hotový - ani když dekódování selže nebo
// se mezitím změní revize požadavku.
bool beginPreparedFrame(size_t index) {
  if (!ensurePreparedFrame(index)) return false;
  portENTER_CRITICAL(&stateMux);
  preparedFrameReady[index] = false;
  portEXIT_CRITICAL(&stateMux);
  return true;
}

bool cachePendingPng(size_t slot, size_t size) {
  if (slot >= MAX_PENDING_REFRESH_FRAMES || size == 0 || size > PNG_CAPACITY)
    return false;
  if (!CACHE_PNG) {
    pendingPngSizes[slot] = size;
    return true;
  }
  if (pendingPngCapacities[slot] < size) {
    uint8_t *replacement = static_cast<uint8_t *>(heap_caps_malloc(
        size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (replacement == nullptr) return false;
    if (pendingPngFrames[slot] != nullptr)
      heap_caps_free(pendingPngFrames[slot]);
    pendingPngFrames[slot] = replacement;
    pendingPngCapacities[slot] = size;
  }
  memcpy(pendingPngFrames[slot], pngBuffer, size);
  pendingPngSizes[slot] = size;
  return true;
}

bool prepareFrame(size_t index, const uint8_t *pngData, size_t pngSize,
                  const char *fileName, float latitude, float longitude,
                  uint16_t radiusKm, uint8_t mapOpacityValue,
                  uint32_t revision) {
  if (!requestMatches(revision) || !beginPreparedFrame(index) ||
      !decodeRadar(pngData, pngSize, latitude, longitude, radiusKm,
                   mapOpacityValue, preparedFrames[index]) ||
      !requestMatches(revision)) {
    return false;
  }
  char decodedTime[6] = "";
  frameTimeFromName(fileName, decodedTime);
  portENTER_CRITICAL(&stateMux);
  preparedFrameReady[index] = true;
  preparedFrameRevisions[index] = revision;
  strlcpy(preparedFrameTimes[index], decodedTime,
          sizeof(preparedFrameTimes[index]));
  strlcpy(preparedFrameNames[index], fileName,
          sizeof(preparedFrameNames[index]));
  portEXIT_CRITICAL(&stateMux);
  return true;
}

void beginProgressivePreparation(size_t count) {
  // Snímky se přepisují; na předchozí snímky RainVieweru už navázat nejde.
  rainViewerFramesView.valid = false;
  portENTER_CRITICAL(&stateMux);
  animationFrameCount = count;
  pendingRefreshCount = 0;
  preparationInProgress = true;
  animationPause = false;
  lastProgressiveFrameShownAt = 0;
  memset(preparedFrameReady, 0, sizeof(preparedFrameReady));
  portEXIT_CRITICAL(&stateMux);
}

bool showProgressivelyPreparedFrame(size_t index, uint16_t radiusKm,
                                    uint32_t revision) {
  portENTER_CRITICAL(&stateMux);
  const bool valid = active && revision == requestRevision;
  const bool shouldDisplay = visible && !restartAnimationRequested;
  if (valid) {
    ready = true;
    activeRadiusKm = radiusKm;
  }
  portEXIT_CRITICAL(&stateMux);
  if (!valid) return false;
  if (!shouldDisplay) return true;
  if (index > 0) {
    while (requestMatches(revision)) {
      portENTER_CRITICAL(&stateMux);
      const unsigned long previousShownAt = lastProgressiveFrameShownAt;
      portEXIT_CRITICAL(&stateMux);
      const unsigned long elapsed = millis() - previousShownAt;
      if (previousShownAt == 0 || elapsed >= PREPARATION_FRAME_MIN_MS) break;
      delay(min(10UL, PREPARATION_FRAME_MIN_MS - elapsed));
    }
  }
  const bool shown = showPreparedFrame(index, millis());
  if (shown) {
    portENTER_CRITICAL(&stateMux);
    lastProgressiveFrameShownAt = millis();
    portEXIT_CRITICAL(&stateMux);
  }
  return shown;
}

void finishProgressivePreparation(uint32_t revision) {
  const unsigned long now = millis();
  portENTER_CRITICAL(&stateMux);
  if (revision == requestRevision) {
    preparationInProgress = false;
    fullPreparationInProgress = false;
    animationPause = true;
    animationPauseStartedAt = now;
    lastAnimationStepAt = now;
    ++generation;
  }
  portEXIT_CRITICAL(&stateMux);
}

void releaseUnusedFrames(size_t usedCount) {
  for (size_t index = usedCount; index < MAX_ANIMATION_FRAME_COUNT; ++index) {
    if (preparedFrames[index] != nullptr) {
      heap_caps_free(preparedFrames[index]);
      preparedFrames[index] = nullptr;
    }
    preparedFrameReady[index] = false;
    preparedFrameRevisions[index] = 0;
    preparedFrameTimes[index][0] = '\0';
    preparedFrameNames[index][0] = '\0';
    preparedFrameStamps[index] = 0;
    if (cachedPngFrames[index] != nullptr) {
      heap_caps_free(cachedPngFrames[index]);
      cachedPngFrames[index] = nullptr;
    }
    cachedPngSizes[index] = 0;
    cachedPngCapacities[index] = 0;
    cachedPngNames[index][0] = '\0';
  }
}

bool rebuildAnimationFromCache(float latitude, float longitude,
                               uint16_t radiusKm, uint8_t wantedFrameCount,
                               uint8_t mapOpacityValue, uint32_t revision) {
  // Bez kopií PNG se nemá z čeho přepočítat; volající pak snímky stáhne znovu.
  if (!CACHE_PNG) return false;
  if (!ensureBuffers()) {
    setStatus(false, "Nedostatek pameti pro radar");
    return false;
  }
  const size_t availableCount = min(
      cachedPngCount, static_cast<size_t>(wantedFrameCount));
  if (availableCount == 0) return false;
  setStatus(true, "Menim rozsah radaru...");
  beginProgressivePreparation(availableCount);
  for (size_t index = 0; index < availableCount; ++index) {
    if (!prepareFrame(index, cachedPngFrames[index], cachedPngSizes[index],
                      cachedPngNames[index], latitude, longitude, radiusKm,
                      mapOpacityValue, revision) ||
        !showProgressivelyPreparedFrame(index, radiusKm, revision)) {
      setStatus(false, "Snimek CHMU se nepodarilo pripravit");
      portENTER_CRITICAL(&stateMux);
      if (revision == requestRevision) preparationInProgress = false;
      portEXIT_CRITICAL(&stateMux);
      return false;
    }
  }
  setStatus(false, "");
  finishProgressivePreparation(revision);
  return requestMatches(revision);
}

bool loadAnimation(float latitude, float longitude, uint16_t radiusKm,
                   uint8_t wantedFrameCount, uint8_t mapOpacityValue,
                   uint32_t revision) {
  if (WiFi.status() != WL_CONNECTED) {
    setStatus(false, "Wi-Fi neni pripojena");
    return false;
  }
  if (!ensureBuffers()) {
    setStatus(false, "Nedostatek pameti pro radar");
    return false;
  }
  portENTER_CRITICAL(&stateMux);
  // Snímky ze serveru tu končí; animaci od teď skládají snímky z ČHMÚ.
  serverFramesActive = false;
  fullPreparationInProgress = true;
  ++generation;
  portEXIT_CRITICAL(&stateMux);
  setStatus(true, "Obnovuji radar CHMU...");
  char latestNames[MAX_ANIMATION_FRAME_COUNT][FILE_NAME_CAPACITY] = {};
  size_t latestCount = 0;
  if (!latestFileNames(latestNames, latestCount, revision)) {
    setStatus(false, "Seznam CHMU se nepodarilo nacist");
    portENTER_CRITICAL(&stateMux);
    if (revision == requestRevision) fullPreparationInProgress = false;
    portEXIT_CRITICAL(&stateMux);
    return false;
  }
  const size_t selectedCount =
      min(latestCount, static_cast<size_t>(wantedFrameCount));
  const size_t selectedStart = latestCount - selectedCount;
  if (selectedCount == 0) {
    portENTER_CRITICAL(&stateMux);
    if (revision == requestRevision) fullPreparationInProgress = false;
    portEXIT_CRITICAL(&stateMux);
    return false;
  }

  size_t loadedCount = 0;
  bool canResume = animationFrameCount == selectedCount &&
                   cachedPngCount > 0 && cachedPngCount < selectedCount;
  if (canResume) {
    for (size_t index = 0; index < selectedCount; ++index) {
      if (!preparedFrameReady[index]) continue;
      if (strcmp(latestNames[selectedStart + index], cachedPngNames[index]) !=
              0 ||
          strcmp(cachedPngNames[index], preparedFrameNames[index]) != 0) {
        canResume = false;
        break;
      }
      ++loadedCount;
    }
    if (loadedCount != cachedPngCount) canResume = false;
  }
  if (canResume) {
    portENTER_CRITICAL(&stateMux);
    preparationInProgress = true;
    animationPause = false;
    lastProgressiveFrameShownAt = 0;
    portEXIT_CRITICAL(&stateMux);
  } else {
    beginProgressivePreparation(selectedCount);
    portENTER_CRITICAL(&stateMux);
    cachedPngCount = 0;
    portEXIT_CRITICAL(&stateMux);
    loadedCount = 0;
  }

  // Jedno spojení a jeden zámek sítě na celou dávku snímků. Sáhnout si pro
  // zámek u každého snímku zvlášť by mezi ně pustilo jinou službu a s ní
  // druhou TLS relaci - a otevřená relace drží pořádný kus interní paměti,
  // které je tu málo. Takhle je otevřená vždycky jen jedna a snímky za ní
  // chodí bez dalšího handshaku, přesně jako dlaždice RainVieweru.
  NetworkOperationGuard networkGuard(15000);
  if (!networkGuard) {
    setStatus(false, "Sit je zaneprazdnena");
    portENTER_CRITICAL(&stateMux);
    if (revision == requestRevision) fullPreparationInProgress = false;
    portEXIT_CRITICAL(&stateMux);
    return false;
  }
  frameClient.setCACert(CHMI_ROOT_CA);
  frameClient.setHandshakeTimeout(NETWORK_TLS_HANDSHAKE_TIMEOUT_S);
  HTTPClient http;
  // Bez useHTTP10(): ta v jádře ESP32 vypíná i keep-alive, kvůli kterému to
  // celé je.
  http.setReuse(true);
  http.setConnectTimeout(6000);
  http.setTimeout(15000);

  const auto prepareMissingFrame = [&](size_t index) {
    const char *fileName = latestNames[selectedStart + index];
    if (preparedFrameReady[index] &&
        preparedFrameRevisions[index] == revision)
      return true;

    // Rychlé zavření radaru zneplatní rozpracovanou revizi, ale již stažené
    // PNG ponecháváme v cache. Po návratu je musíme znovu promítnout do
    // aktuálního výřezu a označit novou revizí; jinak showPreparedFrame()
    // starý snímek odmítne a na displeji zůstane pouze podkladová mapa.
    if (index < cachedPngCount && cachedPngFrames[index] != nullptr &&
        cachedPngSizes[index] > 0 &&
        strcmp(cachedPngNames[index], fileName) == 0) {
      if (!prepareFrame(index, cachedPngFrames[index], cachedPngSizes[index],
                        cachedPngNames[index], latitude, longitude, radiusKm,
                        mapOpacityValue, revision)) {
        setStatus(false, "Snimek CHMU se nepodarilo pripravit");
        return false;
      }
      return true;
    }

    size_t pngSize = 0;
    if (!downloadPngWithRetry(http, fileName, pngSize, revision)) {
      setStatus(false, "Snimek CHMU se nepodarilo stahnout");
      return false;
    }
    if (!cacheDownloadedPng(index, pngSize, fileName)) {
      setStatus(false, "Nedostatek pameti pro radar");
      return false;
    }
    if (!prepareFrame(index, CACHE_PNG ? cachedPngFrames[index] : pngBuffer, cachedPngSizes[index],
                      cachedPngNames[index], latitude, longitude, radiusKm,
                      mapOpacityValue, revision)) {
      setStatus(false, "Snimek CHMU se nepodarilo pripravit");
      return false;
    }
    ++loadedCount;
    portENTER_CRITICAL(&stateMux);
    cachedPngCount = loadedCount;
    ready = true;
    activeRadiusKm = radiusKm;
    portEXIT_CRITICAL(&stateMux);
    return true;
  };

  for (size_t index = 0; index < selectedCount; ++index) {
    if (!prepareMissingFrame(index)) {
      portENTER_CRITICAL(&stateMux);
      if (revision == requestRevision) fullPreparationInProgress = false;
      portEXIT_CRITICAL(&stateMux);
      return false;
    }
    if (!showProgressivelyPreparedFrame(index, radiusKm, revision)) {
      setStatus(false, "Snímek CHMU se nepodařilo zobrazit");
      portENTER_CRITICAL(&stateMux);
      if (revision == requestRevision) fullPreparationInProgress = false;
      portEXIT_CRITICAL(&stateMux);
      return false;
    }
  }

  if (!requestMatches(revision)) {
    setStatus(false, "");
    return false;
  }
  finishProgressivePreparation(revision);
  if (loadedCount == selectedCount) {
    releaseUnusedFrames(selectedCount);
    setStatus(false, "");
    return true;
  }
  return false;
}

// Popisek snímku RainVieweru v místním čase ("HH:MM").
void rainViewerFrameLabel(int64_t time, char *label, size_t capacity) {
  const time_t stamp = static_cast<time_t>(time);
  struct tm frameLocalTime = {};
  localtime_r(&stamp, &frameLocalTime);
  snprintf(label, capacity, "%02d:%02d", frameLocalTime.tm_hour,
           frameLocalTime.tm_min);
}

// Stáhne jeden snímek RainVieweru rovnou do snímku animace target (RGB332)
// a na kulatém do něj zapeče mapu a prstenec.
bool buildRainViewerFrame(const RainViewerFrame &frame, uint8_t *target,
                          float latitude, float longitude, uint16_t radiusKm,
                          uint8_t mapOpacityValue, uint32_t revision) {
  if (target == nullptr || !rainViewerBuildFrame(frame, target, revision))
    return false;
  if (!LAYERED_VIEW) {
    RadarProjection projection;
    projection.rainViewer = true;
    drawMapOverlay(target, latitude, longitude, radiusKm, projection,
                   mapOpacityValue);
    drawDisplayRing(target);
  }
  return true;
}

// Stažení a příprava animace z RainVieweru. Proti ČHMÚ tu odpadá cache PNG:
// jiný rozsah znamená jiné přiblížení a tedy úplně jiné dlaždice, takže se
// výřez z ničeho přepočítat nedá a snímky se stahují znovu. Pravidelnou
// obnovu se stejným pohledem obstarává refreshRainViewerAnimation, která
// stáhne jen nové snímky; sem přejde, když na držené snímky navázat nejde,
// a předá už stažený index (indexFetched).
// Kolik snímků RainVieweru se naposled vešlo do PSRAM; víc jich obnova nechce.
size_t rainViewerFittedCount = RAIN_VIEWER_MAX_FRAMES;
// Tolik PSRAM musí po alokaci snímků zbýt pro TLS, dlaždice a ostatní zdroje.
constexpr size_t RAIN_VIEWER_PSRAM_RESERVE = 200 * 1024;
// Na 7" má snímek 190 kB. Rezerva sama nestačí: radar otevřený hned po startu
// vidí paměť, kterou si ostatní zdroje teprve vezmou, a šest snímků jim
// nechalo 4 kB (předpověď, historie a škola se pak nestáhly).
constexpr size_t RAIN_VIEWER_FRAME_LIMIT =
    LAYERED_VIEW ? 2 : RAIN_VIEWER_MAX_FRAMES;

// Nechá v seznamu nejnovějších count snímků (řadí se od nejstaršího).
void rainViewerKeepNewest(RainViewerIndex &index, size_t count) {
  if (count >= index.frameCount) return;
  memmove(index.frames, index.frames + (index.frameCount - count),
          count * sizeof(index.frames[0]));
  index.frameCount = count;
}

// Alokuje snímky předem a vrátí, kolik se jich vešlo. Dřív načítání na 7"
// skončilo chybou uprostřed a zůstaly jen nejstarší snímky.
size_t fitPreparedFrames(size_t wanted) {
  size_t fitted = 0;
  while (fitted < wanted && fitted < MAX_ANIMATION_FRAME_COUNT) {
    const bool held = preparedFrames[fitted] != nullptr;
    if (!ensurePreparedFrame(fitted)) break;
    if (!held && fitted > 0 &&
        heap_caps_get_free_size(MALLOC_CAP_SPIRAM) < RAIN_VIEWER_PSRAM_RESERVE) {
      heap_caps_free(preparedFrames[fitted]);
      preparedFrames[fitted] = nullptr;
      break;
    }
    ++fitted;
  }
  return fitted;
}

bool loadRainViewerAnimation(float latitude, float longitude,
                             uint16_t radiusKm, uint8_t wantedFrameCount,
                             uint8_t mapOpacityValue, uint32_t revision,
                             bool indexFetched = false) {
  if (WiFi.status() != WL_CONNECTED) {
    setStatus(false, "Wi-Fi neni pripojena");
    return false;
  }
  if (!ensureBuffers()) {
    setStatus(false, "Nedostatek pameti pro radar");
    return false;
  }
  portENTER_CRITICAL(&stateMux);
  fullPreparationInProgress = true;
  ++generation;
  portEXIT_CRITICAL(&stateMux);
  setStatus(true, "Obnovuji radar RainViewer...");

  const auto giveUp = [&](const char *message) {
    setStatus(false, message);
    portENTER_CRITICAL(&stateMux);
    if (revision == requestRevision) fullPreparationInProgress = false;
    portEXIT_CRITICAL(&stateMux);
    return false;
  };

  RainViewerIndex &index = rainViewerIndex;
  if (!indexFetched &&
      !rainViewerFetchIndex(wantedFrameCount, index, revision)) {
    return giveUp("Seznam RainVieweru se nepodarilo nacist");
  }
  rainViewerFittedCount = fitPreparedFrames(
      min(static_cast<size_t>(index.frameCount), RAIN_VIEWER_FRAME_LIMIT));
  if (rainViewerFittedCount == 0) return giveUp("Nedostatek pameti pro radar");
  rainViewerKeepNewest(index, rainViewerFittedCount);
  const size_t frameCount = index.frameCount;

  rainViewerSetView(latitude, longitude, radiusKm);

  beginProgressivePreparation(frameCount);
  portENTER_CRITICAL(&stateMux);
  // Dlaždice se necachují, takže ani seznam stažených PNG nedává smysl.
  cachedPngCount = 0;
  portEXIT_CRITICAL(&stateMux);

  for (size_t frameIndex = 0; frameIndex < frameCount; ++frameIndex) {
    const RainViewerFrame &frame = index.frames[frameIndex];
    if (!beginPreparedFrame(frameIndex))
      return giveUp("Snimek RainVieweru se nepodarilo pripravit");
    if (!buildRainViewerFrame(frame, preparedFrames[frameIndex], latitude,
                              longitude, radiusKm, mapOpacityValue, revision))
      return giveUp("Snimek RainVieweru se nepodarilo stahnout");
    if (!requestMatches(revision))
      return giveUp("Snimek RainVieweru se nepodarilo pripravit");

    char label[6] = "";
    rainViewerFrameLabel(frame.time, label, sizeof(label));
    portENTER_CRITICAL(&stateMux);
    preparedFrameReady[frameIndex] = true;
    preparedFrameRevisions[frameIndex] = revision;
    strlcpy(preparedFrameTimes[frameIndex], label,
            sizeof(preparedFrameTimes[frameIndex]));
    // Cesta k dlaždicím a čas snímku: podle nich obnova pozná snímky, které
    // už drží a nemusí je stahovat znovu.
    strlcpy(preparedFrameNames[frameIndex], frame.path,
            sizeof(preparedFrameNames[frameIndex]));
    preparedFrameStamps[frameIndex] = frame.time;
    ready = true;
    activeRadiusKm = radiusKm;
    portEXIT_CRITICAL(&stateMux);

    if (!showProgressivelyPreparedFrame(frameIndex, radiusKm, revision))
      return giveUp("Snimek RainVieweru se nepodarilo zobrazit");
  }

  if (!requestMatches(revision)) {
    setStatus(false, "");
    return false;
  }
  finishProgressivePreparation(revision);
  releaseUnusedFrames(frameCount);
  rainViewerFramesView.latitude = latitude;
  rainViewerFramesView.longitude = longitude;
  rainViewerFramesView.radiusKm = radiusKm;
  rainViewerFramesView.mapOpacity = mapOpacityValue;
  rainViewerFramesView.valid = true;
  setStatus(false, "");
  return true;
}

void commitPendingRefresh() {
  const size_t shift = pendingRefreshCount;
  if (shift == 0 || shift > animationFrameCount ||
      shift > MAX_PENDING_REFRESH_FRAMES)
    return;
  uint8_t *releasedPrepared[MAX_PENDING_REFRESH_FRAMES] = {};
  uint8_t *releasedPng[MAX_PENDING_REFRESH_FRAMES] = {};
  size_t releasedPngCapacities[MAX_PENDING_REFRESH_FRAMES] = {};
  for (size_t index = 0; index < shift; ++index) {
    releasedPrepared[index] = preparedFrames[index];
    releasedPng[index] = cachedPngFrames[index];
    releasedPngCapacities[index] = cachedPngCapacities[index];
  }
  for (size_t index = 0; index + shift < animationFrameCount; ++index) {
    preparedFrames[index] = preparedFrames[index + shift];
    preparedFrameReady[index] = preparedFrameReady[index + shift];
    preparedFrameRevisions[index] = preparedFrameRevisions[index + shift];
    strlcpy(preparedFrameTimes[index], preparedFrameTimes[index + shift],
            sizeof(preparedFrameTimes[index]));
    strlcpy(preparedFrameNames[index], preparedFrameNames[index + shift],
            sizeof(preparedFrameNames[index]));
    preparedFrameStamps[index] = preparedFrameStamps[index + shift];
    cachedPngFrames[index] = cachedPngFrames[index + shift];
    cachedPngSizes[index] = cachedPngSizes[index + shift];
    cachedPngCapacities[index] = cachedPngCapacities[index + shift];
    strlcpy(cachedPngNames[index], cachedPngNames[index + shift],
            sizeof(cachedPngNames[index]));
  }
  const size_t firstPending = animationFrameCount - shift;
  for (size_t slot = 0; slot < shift; ++slot) {
    const size_t target = firstPending + slot;
    preparedFrames[target] = pendingPreparedFrames[slot];
    preparedFrameReady[target] = true;
    preparedFrameRevisions[target] = pendingFrameRevisions[slot];
    strlcpy(preparedFrameTimes[target], pendingFrameTimes[slot],
            sizeof(preparedFrameTimes[target]));
    strlcpy(preparedFrameNames[target], pendingFrameNames[slot],
            sizeof(preparedFrameNames[target]));
    preparedFrameStamps[target] = pendingFrameStamps[slot];
    cachedPngFrames[target] = pendingPngFrames[slot];
    cachedPngSizes[target] = pendingPngSizes[slot];
    cachedPngCapacities[target] = pendingPngCapacities[slot];
    strlcpy(cachedPngNames[target], pendingFrameNames[slot],
            sizeof(cachedPngNames[target]));
    pendingPreparedFrames[slot] = releasedPrepared[slot];
    pendingPngFrames[slot] = releasedPng[slot];
    pendingPngSizes[slot] = 0;
    pendingPngCapacities[slot] = releasedPngCapacities[slot];
    pendingFrameNames[slot][0] = '\0';
    pendingFrameTimes[slot][0] = '\0';
    pendingFrameRevisions[slot] = 0;
    pendingFrameStamps[slot] = 0;
  }
  pendingRefreshCount = 0;
}

// Nové snímky čekají v pending slotech. Animace je převezme na konci průchodu
// (advanceAnimation), aby neposkočila uprostřed; stojí-li už na konci, nebo
// není-li vidět, převezmou se hned.
bool schedulePendingRefresh() {
  portENTER_CRITICAL(&stateMux);
  const bool atBoundary = animationPause &&
                          displayedFrame + 1 ==
                              static_cast<int>(animationFrameCount);
  const bool refreshInBackground = !visible;
  portEXIT_CRITICAL(&stateMux);
  if (animationFrameCount == 1) {
    commitPendingRefresh();
    return showPreparedFrame(0, millis());
  }
  if (atBoundary || refreshInBackground) commitPendingRefresh();
  return true;
}

bool refreshLatestFrame(float latitude, float longitude, uint16_t radiusKm,
                        uint8_t wantedFrameCount, uint8_t mapOpacityValue,
                        uint32_t revision) {
  if (WiFi.status() != WL_CONNECTED || !ensureBuffers()) return false;
  setStatus(true, "Obnovuji radar CHMU...");
  char latestNames[MAX_ANIMATION_FRAME_COUNT][FILE_NAME_CAPACITY] = {};
  size_t latestCount = 0;
  if (!latestFileNames(latestNames, latestCount, revision)) {
    setStatus(false, "Seznam CHMU se nepodarilo nacist");
    return false;
  }
  const size_t selectedCount =
      min(latestCount, static_cast<size_t>(wantedFrameCount));
  const size_t selectedStart = latestCount - selectedCount;
  if (selectedCount != animationFrameCount || selectedCount != cachedPngCount ||
      selectedCount == 0) {
    return loadAnimation(latitude, longitude, radiusKm, wantedFrameCount,
                         mapOpacityValue, revision);
  }
  bool unchanged = true;
  for (size_t index = 0; index < selectedCount; ++index) {
    if (strcmp(latestNames[selectedStart + index], preparedFrameNames[index]) !=
        0) {
      unchanged = false;
      break;
    }
  }
  if (unchanged) {
    setStatus(false, "");
    return true;
  }
  size_t shift = 0;
  for (size_t candidate = 1;
       candidate < selectedCount && candidate <= MAX_REFRESH_SHIFT;
       ++candidate) {
    bool overlapMatches = true;
    for (size_t index = 0; index + candidate < selectedCount; ++index) {
      if (strcmp(latestNames[selectedStart + index],
                 preparedFrameNames[index + candidate]) != 0) {
        overlapMatches = false;
        break;
      }
    }
    if (overlapMatches) {
      shift = candidate;
      break;
    }
  }
  if (shift == 0) {
    return loadAnimation(latitude, longitude, radiusKm, wantedFrameCount,
                         mapOpacityValue, revision);
  }

  // Jedno spojení a jeden zámek sítě na celou dávku snímků. Sáhnout si pro
  // zámek u každého snímku zvlášť by mezi ně pustilo jinou službu a s ní
  // druhou TLS relaci - a otevřená relace drží pořádný kus interní paměti,
  // které je tu málo. Takhle je otevřená vždycky jen jedna a snímky za ní
  // chodí bez dalšího handshaku, přesně jako dlaždice RainVieweru.
  //
  // Celé načtení po nedostatku paměti (loadAnimation) si bere zámek sítě
  // samo, takže se volá až za tímhle blokem. Dřív se volalo zevnitř: zámek
  // není rekurzivní, úloha radaru čekala 15 s sama na sebe a FreeRTOS pak
  // spadl na assertu ve vTaskPriorityDisinheritAfterTimeout (pracovna,
  // úloha chmi-radar, 66 pádů do 6. 11. 2026).
  bool fullReload = false;
  {
  NetworkOperationGuard networkGuard(15000);
  if (!networkGuard) {
    setStatus(false, "Sit je zaneprazdnena");
    return false;
  }
  frameClient.setCACert(CHMI_ROOT_CA);
  frameClient.setHandshakeTimeout(NETWORK_TLS_HANDSHAKE_TIMEOUT_S);
  HTTPClient http;
  // Bez useHTTP10(): ta v jádře ESP32 vypíná i keep-alive, kvůli kterému to
  // celé je.
  http.setReuse(true);
  http.setConnectTimeout(6000);
  http.setTimeout(15000);

  pendingRefreshCount = 0;
  const size_t firstNew = selectedCount - shift;
  for (size_t slot = 0; slot < shift; ++slot) {
    const char *fileName = latestNames[selectedStart + firstNew + slot];
    size_t pngSize = 0;
    // Paměť pro nový snímek (kopie PNG, buffer snímku) se v rozdrobené PSRAM
    // nemusí najít. Pak radši celé načtení do stávajících snímků než viset na
    // starých; při chybě sítě ne - to by jen stáhlo šest snímků místo jednoho.
    bool outOfMemory = false;
    bool prepared = downloadPngWithRetry(http, fileName, pngSize, revision);
    if (prepared && !cachePendingPng(slot, pngSize)) {
      prepared = false;
      outOfMemory = true;
    }
    if (prepared && !ensurePendingFrame(slot)) {
      prepared = false;
      outOfMemory = true;
    }
    if (prepared && !decodeRadar(pngBuffer, pngSize, latitude, longitude,
                                 radiusKm, mapOpacityValue,
                                 pendingPreparedFrames[slot]))
      prepared = false;
    if (!prepared || !requestMatches(revision)) {
      setStatus(false, "Nove snimky CHMU se nepodarilo pripravit");
      pendingRefreshCount = 0;
      if (!outOfMemory || !requestMatches(revision)) return false;
      fullReload = true;
      break;
    }
    strlcpy(pendingFrameNames[slot], fileName,
            sizeof(pendingFrameNames[slot]));
    frameTimeFromName(fileName, pendingFrameTimes[slot]);
    pendingFrameRevisions[slot] = revision;
  }
  if (fullReload) {
    // Spojení se zavře ještě pod zámkem; loadAnimation si otevře vlastní.
    http.end();
    frameClient.stop();
  }
  }  // zámek sítě uvolněn
  if (fullReload)
    return loadAnimation(latitude, longitude, radiusKm, wantedFrameCount,
                         mapOpacityValue, revision);
  pendingRefreshCount = shift;
  setStatus(false, "");
  return schedulePendingRefresh();
}

// Porovná držené snímky RainVieweru s právě staženým indexem. Navázat se dá
// jen na snímky, které jsou všechny hotové, pro tuhle revizi a pro stejný
// pohled; rozpracované celé načtení (některý snímek chybí) se načte znovu
// celé. Zvlášť kvůli zásobníku: kopie držených snímků (~1 kB) nemá ležet na
// zásobníku po celou dobu stahování.
__attribute__((noinline)) RainViewerRefreshPlan planRainViewerRefresh(
    float latitude, float longitude, uint16_t radiusKm,
    uint8_t mapOpacityValue, uint32_t revision) {
  RainViewerFrame held[MAX_ANIMATION_FRAME_COUNT];
  size_t heldCount = 0;
  const bool sameView = rainViewerFramesView.valid &&
                        rainViewerFramesView.latitude == latitude &&
                        rainViewerFramesView.longitude == longitude &&
                        rainViewerFramesView.radiusKm == radiusKm &&
                        rainViewerFramesView.mapOpacity == mapOpacityValue;
  if (sameView) {
    heldCount = min(animationFrameCount, MAX_ANIMATION_FRAME_COUNT);
    for (size_t frame = 0; frame < heldCount; ++frame) {
      if (!preparedFrameReady[frame] || preparedFrames[frame] == nullptr ||
          preparedFrameRevisions[frame] != revision) {
        heldCount = 0;
        break;
      }
      strlcpy(held[frame].path, preparedFrameNames[frame],
              sizeof(held[frame].path));
      held[frame].time = preparedFrameStamps[frame];
    }
  }
  return rainViewerPlanRefresh(held, heldCount, rainViewerIndex,
                               RAIN_VIEWER_REFRESH_SHIFT);
}

// Pravidelná obnova animace z RainVieweru. Minulé snímky se v RainVieweru
// nemění, takže se jako u ČHMÚ stáhnou jen nové (podle cesty a času z indexu)
// a animace se o ně posune; ostatní snímky zůstanou, jak jsou. Nový snímek se
// skládá rovnou do vyhrazeného pending slotu, který si při
// převzetí vymění buffer s nejstarším snímkem - žádná nová velká alokace.
// Nejde-li navázat (jiný pohled, jiný počet, víc nových snímků, než kolik
// smí posun doplnit), načte se celá animace jako dřív.
bool refreshRainViewerAnimation(float latitude, float longitude,
                                uint16_t radiusKm, uint8_t wantedFrameCount,
                                uint8_t mapOpacityValue, uint32_t revision) {
  if (WiFi.status() != WL_CONNECTED) {
    setStatus(false, "Wi-Fi neni pripojena");
    return false;
  }
  if (!ensureBuffers()) {
    setStatus(false, "Nedostatek pameti pro radar");
    return false;
  }
  setStatus(true, "Obnovuji radar RainViewer...");
  RainViewerIndex &index = rainViewerIndex;
  if (!rainViewerFetchIndex(wantedFrameCount, index, revision)) {
    setStatus(false, "Seznam RainVieweru se nepodarilo nacist");
    return false;
  }
  rainViewerKeepNewest(index, rainViewerFittedCount);

  const RainViewerRefreshPlan plan = planRainViewerRefresh(
      latitude, longitude, radiusKm, mapOpacityValue, revision);
  if (plan.kind == RainViewerRefreshKind::Unchanged) {
    setStatus(false, "");
    return true;
  }
  if (plan.kind == RainViewerRefreshKind::Reload) {
    return loadRainViewerAnimation(latitude, longitude, radiusKm,
                                   wantedFrameCount, mapOpacityValue, revision,
                                   true);
  }

  rainViewerSetView(latitude, longitude, radiusKm);
  pendingRefreshCount = 0;
  const size_t firstNew = index.frameCount - plan.shift;
  for (size_t slot = 0; slot < plan.shift; ++slot) {
    const RainViewerFrame &frame = index.frames[firstNew + slot];
    // Bez paměti pro nový snímek radši celé načtení do stávajících snímků
    // než viset na starých; při chybě sítě ne - to by jen stáhlo všechny
    // snímky místo jednoho.
    bool outOfMemory = false;
    bool prepared = true;
    if (!ensurePendingFrame(slot)) {
      prepared = false;
      outOfMemory = true;
    }
    if (prepared)
      prepared = buildRainViewerFrame(frame, pendingPreparedFrames[slot],
                                      latitude, longitude, radiusKm,
                                      mapOpacityValue, revision);
    if (!prepared || !requestMatches(revision)) {
      setStatus(false, "Nove snimky RainVieweru se nepodarilo pripravit");
      pendingRefreshCount = 0;
      if (outOfMemory && requestMatches(revision))
        return loadRainViewerAnimation(latitude, longitude, radiusKm,
                                       wantedFrameCount, mapOpacityValue,
                                       revision, true);
      return false;
    }
    // Dlaždice se necachují; převzetí posouvá i seznam PNG, ten ale zůstane
    // prázdný.
    pendingPngSizes[slot] = 0;
    strlcpy(pendingFrameNames[slot], frame.path,
            sizeof(pendingFrameNames[slot]));
    rainViewerFrameLabel(frame.time, pendingFrameTimes[slot],
                         sizeof(pendingFrameTimes[slot]));
    pendingFrameStamps[slot] = frame.time;
    pendingFrameRevisions[slot] = revision;
  }
  pendingRefreshCount = plan.shift;
  setStatus(false, "");
  return schedulePendingRefresh();
}

int firstPreparedFrame() {
  for (size_t index = 0; index < animationFrameCount; ++index)
    if (preparedFrameReady[index] &&
        preparedFrameRevisions[index] == requestRevision)
      return static_cast<int>(index);
  return -1;
}

bool showPreparedFrame(size_t index, unsigned long now) {
  portENTER_CRITICAL(&stateMux);
  const bool fromServer = serverFramesActive;
  const bool valid = active && index < animationFrameCount &&
                     preparedFrameReady[index] &&
                     (fromServer ? index < serverBundle.count
                                 : preparedFrames[index] != nullptr) &&
                     preparedFrameRevisions[index] == requestRevision;
  const bool nightVisual = redNightMode;
  const float latitude = centerLatitude;
  const float longitude = centerLongitude;
  const uint16_t radiusKm = centerRadiusKm;
  const bool overlay = lightningOverlayEnabled;
  const uint8_t mapOpacityValue = mapOpacity;
  portEXIT_CRITICAL(&stateMux);
  if (!valid) return false;
  const uint8_t targetBuffer = 1 - activeDisplayBuffer;
  // Snímek ze serveru se rozbaluje po řádcích při každém kroku znovu; celý
  // rozbalený se nikde nedrží.
  RadarBundleRows serverRows;
  if (fromServer && !beginServerFrame(index, serverRows)) return false;
  const uint8_t *source = fromServer ? nullptr : preparedFrames[index];
  uint32_t lease = 0;
  if (LAYERED_VIEW) {
    if (!composeView(targetBuffer, source, fromServer ? &serverRows : nullptr,
                     nightVisual, latitude, longitude, radiusKm,
                     mapOpacityValue, overlay, lease))
      return false;
  } else if (fromServer) {
    if (!composeRoundFrame(displayBuffers[targetBuffer], serverRows, nightVisual,
                           latitude, longitude, radiusKm, mapOpacityValue,
                           overlay))
      return false;
  } else {
    uint16_t *target = displayBuffers[targetBuffer];
    for (size_t pixel = 0; pixel < RADAR_PIXEL_COUNT; ++pixel)
      target[pixel] = nightVisual ? nightRadarColor(source[pixel])
                                  : rgb332ToRgb565(source[pixel]);
    if (overlay) {
      // Rozměr kompozice se nastavuje při dekódování; snímek z cache ho zná.
      if (imageWidth <= 0 || imageHeight <= 0) {
        imageWidth = RADAR_SOURCE_WIDTH;
        imageHeight = RADAR_SOURCE_HEIGHT;
      }
      drawLightningOverlay(
          target, currentProjection(latitude, longitude, radiusKm),
          nightVisual);
    }
  }
  portENTER_CRITICAL(&stateMux);
  if (!active || index >= animationFrameCount || !preparedFrameReady[index] ||
      preparedFrameRevisions[index] != requestRevision) {
    portEXIT_CRITICAL(&stateMux);
    return false;
  }
  activeDisplayBuffer = targetBuffer;
  displayLease = lease;
  displayedFrame = static_cast<int>(index);
  strlcpy(frameTime, preparedFrameTimes[index], sizeof(frameTime));
  ++generation;
  lastAnimationStepAt = now;
  portEXIT_CRITICAL(&stateMux);
  return true;
}

void advanceAnimation(unsigned long now) {
  portENTER_CRITICAL(&stateMux);
  const bool isVisible = visible;
  const bool canAnimate = ready && animationFrameCount > 1 &&
                          displayedFrame >= 0;
  const bool paused = animationPause;
  const bool preparing = preparationInProgress;
  const unsigned long pauseStarted = animationPauseStartedAt;
  const unsigned long pauseDuration =
      static_cast<unsigned long>(pauseSeconds) * 1000UL;
  const unsigned long lastStep = lastAnimationStepAt;
  const int currentFrame = displayedFrame;
  portEXIT_CRITICAL(&stateMux);
  if (!isVisible || !canAnimate || preparing) return;
  if (paused) {
    if (now - pauseStarted >= pauseDuration) {
      const int first = firstPreparedFrame();
      if (first >= 0 && first != currentFrame &&
          showPreparedFrame(static_cast<size_t>(first), now)) {
        portENTER_CRITICAL(&stateMux);
        animationPause = false;
        ++completedAnimationCycles;
        portEXIT_CRITICAL(&stateMux);
      }
    }
    return;
  }
  if (now - lastStep < ANIMATION_STEP_MS) return;
  const int nextFrame = currentFrame + 1;
  if (nextFrame < static_cast<int>(animationFrameCount) &&
      preparedFrameReady[nextFrame]) {
    if (showPreparedFrame(static_cast<size_t>(nextFrame), now) &&
        nextFrame + 1 >= static_cast<int>(animationFrameCount)) {
      commitPendingRefresh();
      portENTER_CRITICAL(&stateMux);
      animationPause = true;
      animationPauseStartedAt = now;
      portEXIT_CRITICAL(&stateMux);
    }
  } else if (currentFrame + 1 >= static_cast<int>(animationFrameCount)) {
    commitPendingRefresh();
    portENTER_CRITICAL(&stateMux);
    animationPause = true;
    animationPauseStartedAt = now;
    portEXIT_CRITICAL(&stateMux);
  }
}

// Snímek, který právě stojí - pauza na konci animace nebo jediný snímek -,
// by nové údery ani jejich stárnutí neukázal, dokud se animace nerozběhne.
void refreshLightningOverlay(unsigned long now) {
  portENTER_CRITICAL(&stateMux);
  const bool standing = visible && ready && lightningOverlayEnabled &&
                        displayedFrame >= 0 &&
                        (animationPause || animationFrameCount <= 1);
  const int frame = displayedFrame;
  portEXIT_CRITICAL(&stateMux);
  if (!standing) return;
  if (lightningServiceGeneration() == overlayGeneration &&
      now - overlayDrawnAt < OVERLAY_REFRESH_MS)
    return;
  showPreparedFrame(static_cast<size_t>(frame), now);
}

// Začne rozbalovat snímek ze serveru po řádcích.
bool beginServerFrame(size_t index, RadarBundleRows &rows) {
  if (index >= serverBundle.count || serverBundles[activeServerBundle] == nullptr)
    return false;
  const RadarBundleFrame &frame = serverBundle.frames[index];
  return rows.begin(serverBundles[activeServerBundle] + frame.offset, frame.size,
                    CHMI_RADAR_WIDTH, CHMI_RADAR_HEIGHT);
}

// Uvolní, co potřebuje jen stahování z ČHMÚ: rozbalené snímky, PNG a jeho
// dekodér. Okno RadarBundleRows zůstává - rozbalují se přes něj snímky ze
// serveru.
void releaseDirectFrameBuffers() {
  releaseUnusedFrames(0);
  for (uint8_t *&frame : pendingPreparedFrames) {
    if (frame != nullptr) heap_caps_free(frame);
    frame = nullptr;
  }
  cachedPngCount = 0;
  if (pngBuffer != nullptr) heap_caps_free(pngBuffer);
  pngBuffer = nullptr;
  if (pngDecoder != nullptr) {
    pngDecoder->~PNG();
    heap_caps_free(pngDecoder);
    pngDecoder = nullptr;
  }
}

void releaseServerBundles() {
  portENTER_CRITICAL(&stateMux);
  serverFramesActive = false;
  ready = false;
  for (bool &frameReady : preparedFrameReady) frameReady = false;
  portEXIT_CRITICAL(&stateMux);
  for (uint8_t *&bundle : serverBundles) {
    if (bundle != nullptr) heap_caps_free(bundle);
    bundle = nullptr;
  }
  // Snímky z ČHMÚ PNG i RainVieweru se dekódují rovnou do svých snímků.
  releaseInflatedLevels();
  serverBundle = RadarBundle{};
  serverEtag[0] = '\0';
}

class BundleSink : public Print {
 public:
  BundleSink(uint8_t *buffer, size_t capacity)
      : buffer_(buffer), capacity_(capacity) {}
  size_t write(uint8_t value) override { return write(&value, 1); }
  size_t write(const uint8_t *data, size_t size) override {
    const size_t accepted = min(size, capacity_ - length_);
    memcpy(buffer_ + length_, data, accepted);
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

// Chce se teď stahovat ze serveru? Po jeho chybě až za SERVER_RETRY_MS.
bool serverFramesWanted(unsigned long now) {
  if (!SERVER_FRAMES) return false;
  portENTER_CRITICAL(&stateMux);
  const bool configured = serverUrl[0] != '\0';
  portEXIT_CRITICAL(&stateMux);
  return configured && (!serverFailed || now - serverFailedAt >= SERVER_RETRY_MS);
}

// Celá animace ze serveru. Stáhne se do volného bufferu a teprve hotová
// a zkontrolovaná nahradí tu, která se právě přehrává.
bool loadServerAnimation(float latitude, float longitude, uint16_t radiusKm,
                         uint8_t wantedFrameCount, uint32_t revision) {
  if (WiFi.status() != WL_CONNECTED) {
    setStatus(false, "Wi-Fi neni pripojena");
    return false;
  }
  char base[CLOCK_RAIN_URL_LENGTH];
  portENTER_CRITICAL(&stateMux);
  strlcpy(base, serverUrl, sizeof(base));
  portEXIT_CRITICAL(&stateMux);
  if (base[0] == '\0') return false;
  const auto allocateBundles = [] {
    for (uint8_t *&bundle : serverBundles) {
      if (bundle == nullptr)
        bundle = static_cast<uint8_t *>(heap_caps_malloc(
            SERVER_BUNDLE_CAPACITY, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    }
    return serverBundles[0] != nullptr && serverBundles[1] != nullptr;
  };
  // Návrat ze snímků z ČHMÚ (po výpadku serveru): ty zabírají skoro celou
  // PSRAM, takže na buffery serveru se místo najde až po jejich uvolnění.
  // Když pak server neodpoví, načte se z ČHMÚ celá animace znovu.
  if (!allocateBundles() && !serverFramesActive) {
    releaseDirectFrameBuffers();
    allocateBundles();
  }
  // Kulatý skládá každý krok animace do vlastních obrazových bufferů.
  bool displayReady = true;
  for (uint16_t *&buffer : displayBuffers) {
    if (LAYERED_VIEW) break;
    if (buffer == nullptr)
      buffer = static_cast<uint16_t *>(heap_caps_malloc(
          RADAR_PIXEL_COUNT * sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    displayReady = displayReady && buffer != nullptr;
  }
  if (serverBundles[0] == nullptr || serverBundles[1] == nullptr ||
      !displayReady || !radarBundleRowsReserve(CHMI_RADAR_WIDTH)) {
    setStatus(false, "Nedostatek pameti pro radar");
    return false;
  }
  // Celou republiku server nezná; dostane její střed a poloměr.
  if (radiusKm == 0) {
    latitude = WHOLE_COUNTRY_LATITUDE;
    longitude = WHOLE_COUNTRY_LONGITUDE;
  }
  const uint16_t viewRadiusKm = radiusKm == 0 ? WHOLE_COUNTRY_RADIUS_KM : radiusKm;
  char url[CLOCK_RAIN_URL_LENGTH + 160];
  snprintf(url, sizeof(url),
           "%s?lat=%.4f&lon=%.4f&r=%u&w=%u&h=%u&shape=%s&n=%u&max=%u%s", base,
           latitude, longitude, static_cast<unsigned>(viewRadiusKm),
           static_cast<unsigned>(CHMI_RADAR_WIDTH),
           static_cast<unsigned>(CHMI_RADAR_HEIGHT),
           SCREEN_ROUND ? "round" : "rect",
           static_cast<unsigned>(wantedFrameCount),
           static_cast<unsigned>(SERVER_BUNDLE_CAPACITY),
           radarSource == CLOCK_RADAR_SOURCE_CHMI_MASKED ? "&src=masked" : "");

  setStatus(true, "Obnovuji radar...");
  const uint8_t target = 1 - activeServerBundle;
  int status = 0;
  size_t length = 0;
  bool overflowed = false;
  char etag[sizeof(serverEtag)] = "";
  {
    NetworkOperationGuard networkGuard(15000);
    if (!networkGuard) {
      setStatus(false, "Sit je zaneprazdnena");
      return false;
    }
    const bool secure = strncmp(url, "https://", 8) == 0;
    WiFiClientSecure secureClient;
    WiFiClient plainClient;
    if (secure) {
      tlsUseCertificateBundle(secureClient);
      secureClient.setHandshakeTimeout(NETWORK_TLS_HANDSHAKE_TIMEOUT_S);
    }
    WiFiClient &client = secure ? static_cast<WiFiClient &>(secureClient)
                                : plainClient;
    HTTPClient http;
    http.setConnectTimeout(6000);
    http.setTimeout(15000);
    http.setReuse(false);
    httpDownloadPrepare(http);
    static const char *headerKeys[] = {"ETag"};
    http.collectHeaders(headerKeys, 1);
    if (http.begin(client, url)) {
      // Stejný pohled a nic nového: server odpoví 304 bez těla.
      if (serverFramesActive && serverEtag[0] != '\0')
        http.addHeader("If-None-Match", serverEtag);
      status = http.GET();
      if (status == HTTP_CODE_OK) {
        BundleSink sink(serverBundles[target], SERVER_BUNDLE_CAPACITY);
        const int read =
            httpDownloadBody(http, sink, 15000, DOWNLOAD_RADAR_BUDGET_MS);
        length = read >= 0 ? sink.length() : 0;
        overflowed = sink.overflowed();
        strlcpy(etag, http.header("ETag").c_str(), sizeof(etag));
      }
      http.end();
    }
    client.stop();
  }
  portENTER_CRITICAL(&stateMux);
  serverHttpStatus = status;
  lastHttpStatus = status;
  portEXIT_CRITICAL(&stateMux);
  if (!requestMatches(revision)) return false;
  if (status == HTTP_CODE_NOT_MODIFIED && serverFramesActive) {
    // Po návratu na radar nebo změně pohledu tam a zpět je na displeji holá
    // mapa a ready je false. Snímky v paměti ale platí dál: bez jejich
    // vrácení by radar zůstal bez srážek a ptal se serveru pořád dokola.
    const unsigned long now = millis();
    portENTER_CRITICAL(&stateMux);
    if (!active || revision != requestRevision) {
      portEXIT_CRITICAL(&stateMux);
      return false;
    }
    const bool restore = !ready && serverBundle.count > 0;
    if (restore) {
      for (size_t index = 0; index < serverBundle.count; ++index) {
        preparedFrameReady[index] = true;
        preparedFrameRevisions[index] = revision;
      }
      preparationInProgress = false;
      fullPreparationInProgress = false;
      ready = true;
      activeRadiusKm = radiusKm;
      animationPause = true;
      animationPauseStartedAt = now;
      lastAnimationStepAt = now;
      ++generation;
    }
    const size_t newest = serverBundle.count - 1;
    const bool shouldDisplay = restore && visible;
    portEXIT_CRITICAL(&stateMux);
    serverFailed = false;
    if (shouldDisplay) showPreparedFrame(newest, now);
    setStatus(false, "");
    return true;
  }
  RadarBundle parsed;
  if (status != HTTP_CODE_OK || overflowed ||
      !radarBundleParse(serverBundles[target], length, CHMI_RADAR_WIDTH,
                        CHMI_RADAR_HEIGHT, parsed)) {
    setStatus(false, "Server radaru neodpovida");
    return false;
  }

  // Poprvé ze serveru: snímky z ČHMÚ už nikdo nepotřebuje.
  if (!serverFramesActive) releaseDirectFrameBuffers();
  char names[RADAR_BUNDLE_MAX_FRAMES][FILE_NAME_CAPACITY] = {};
  char times[RADAR_BUNDLE_MAX_FRAMES][6] = {};
  for (uint8_t index = 0; index < parsed.count; ++index) {
    chmiFrameName(static_cast<time_t>(parsed.frames[index].slot), names[index],
                  FILE_NAME_CAPACITY);
    frameTimeFromName(names[index], times[index]);
  }
  const unsigned long now = millis();
  portENTER_CRITICAL(&stateMux);
  if (!active || revision != requestRevision) {
    portEXIT_CRITICAL(&stateMux);
    return false;
  }
  activeServerBundle = target;
  serverBundle = parsed;
  serverFramesActive = true;
  ++serverBundleGeneration;
  serverBundleBytes = static_cast<uint32_t>(length);
  strlcpy(serverEtag, etag, sizeof(serverEtag));
  animationFrameCount = parsed.count;
  for (size_t index = 0; index < MAX_ANIMATION_FRAME_COUNT; ++index) {
    const bool present = index < parsed.count;
    preparedFrameReady[index] = present;
    preparedFrameRevisions[index] = present ? revision : 0;
    strlcpy(preparedFrameTimes[index], present ? times[index] : "",
            sizeof(preparedFrameTimes[index]));
    strlcpy(preparedFrameNames[index], present ? names[index] : "",
            sizeof(preparedFrameNames[index]));
  }
  strlcpy(latestIndexFile, names[parsed.count - 1], sizeof(latestIndexFile));
  pendingRefreshCount = 0;
  preparationInProgress = false;
  fullPreparationInProgress = false;
  ready = true;
  activeRadiusKm = radiusKm;
  // Nová animace začne nejnovějším snímkem a po pauze jede od nejstaršího.
  animationPause = true;
  animationPauseStartedAt = now;
  lastAnimationStepAt = now;
  ++generation;
  const bool shouldDisplay = visible;
  portEXIT_CRITICAL(&stateMux);
  serverFailed = false;
  if (shouldDisplay) showPreparedFrame(parsed.count - 1, now);
  setStatus(false, "");
  return true;
}

void radarTask(void *) {
  while (true) {
    ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(50));
    float latitude = 0;
    float longitude = 0;
    uint16_t radiusKm = 50;
    uint8_t wantedFrameCount = 6;
    uint8_t mapOpacityValue = 100;
    uint32_t revision = 0;
    if (!currentRequest(latitude, longitude, radiusKm, wantedFrameCount,
                        mapOpacityValue, revision))
      continue;
    const unsigned long now = millis();
    bool haveFrames = false;
    bool rebuildRequested = false;
    bool reloadNow = false;
    bool showBase = false;
    bool restartAnimation = false;
    bool redrawNightVisual = false;
    int frameToRedraw = -1;
    portENTER_CRITICAL(&stateMux);
    // Při přípravě na pozadí zůstává displayedFrame == -1, dokud se radar
    // poprvé nezobrazí. Hotovou animaci proto určujeme podle připravených
    // snímků, jinak by ji worker do prvního zobrazení načítal stále dokola.
    haveFrames = ready && animationFrameCount > 0;
    rebuildRequested = rebuildFromCacheRequested;
    reloadNow = reloadRequested;
    showBase = showBaseMapRequested;
    restartAnimation = restartAnimationRequested;
    redrawNightVisual = nightVisualRedrawRequested;
    frameToRedraw = displayedFrame;
    const bool mapOnly = !precipitationEnabled;
    const bool isVisible = visible;
    const bool overlay = lightningOverlayEnabled;
    if (mapOnly) {
      // Požadavky na stažení a animaci se jen zahodí; zapnutí srážek zvýší
      // revizi a naplánuje nové stažení samo.
      reloadRequested = false;
      rebuildFromCacheRequested = false;
      restartAnimationRequested = false;
    }
    portEXIT_CRITICAL(&stateMux);
    if (mapOnly) {
      // Mapa bez srážek stojí, takže se překreslí jednou po vypnutí srážek
      // (i skrytá, aby ji rotace našla hotovou) a pak jen kvůli novým úderům
      // nebo jejich stárnutí, a to jen když je radar vidět.
      const bool overlayStale =
          overlay && (lightningServiceGeneration() != overlayGeneration ||
                      now - overlayDrawnAt >= OVERLAY_REFRESH_MS);
      if (showBase || redrawNightVisual || frameToRedraw != -2 ||
          (isVisible && overlayStale)) {
        const bool shown = showBaseMap(latitude, longitude, radiusKm,
                                       mapOpacityValue, revision);
        portENTER_CRITICAL(&stateMux);
        if (revision == requestRevision) {
          showBaseMapRequested = false;
          nightVisualRedrawRequested = false;
        }
        portEXIT_CRITICAL(&stateMux);
        if (shown) setStatus(false, "Srážky vypnuté");
      }
      continue;
    }
    if (showBase) {
      showBaseMap(latitude, longitude, radiusKm, mapOpacityValue, revision);
      portENTER_CRITICAL(&stateMux);
      if (revision == requestRevision) {
        showBaseMapRequested = false;
        nightVisualRedrawRequested = false;
      }
      portEXIT_CRITICAL(&stateMux);
      haveFrames = false;
    }
    if (redrawNightVisual && !showBase) {
      bool redrawn = false;
      if (frameToRedraw >= 0)
        redrawn = showPreparedFrame(static_cast<size_t>(frameToRedraw), now);
      else if (frameToRedraw == -2)
        redrawn = showBaseMap(latitude, longitude, radiusKm, mapOpacityValue,
                              revision);
      portENTER_CRITICAL(&stateMux);
      if (revision == requestRevision) nightVisualRedrawRequested = false;
      portEXIT_CRITICAL(&stateMux);
      if (redrawn) continue;
    }
    if (restartAnimation) {
      const int first = firstPreparedFrame();
      if (first >= 0 &&
          showPreparedFrame(static_cast<size_t>(first), millis())) {
        portENTER_CRITICAL(&stateMux);
        if (revision == requestRevision) {
          restartAnimationRequested = false;
          animationPause = false;
        }
        portEXIT_CRITICAL(&stateMux);
      }
      continue;
    }
    if (rebuildRequested) {
      const bool success = rebuildAnimationFromCache(
          latitude, longitude, radiusKm, wantedFrameCount, mapOpacityValue,
          revision);
      const unsigned long scheduledNextAttemptAt =
          millis() + (success ? millisecondsUntilNextRefreshSlot() : 0);
      portENTER_CRITICAL(&stateMux);
      if (revision == requestRevision) {
        rebuildFromCacheRequested = false;
        if (success) {
          // Přepočet jiného výřezu nemění stáří zdrojových dat. Další dotaz
          // na ČHMÚ proto naplánujeme podle posledního skutečného stažení.
          nextAttemptAt = scheduledNextAttemptAt;
        } else {
          reloadRequested = true;
          nextAttemptAt = millis();
        }
      }
      portEXIT_CRITICAL(&stateMux);
      continue;
    }
    if (reloadNow || !haveFrames ||
        static_cast<long>(now - nextAttemptAt) >= 0) {
      bool fullPreparation = reloadNow || !haveFrames;
      portENTER_CRITICAL(&stateMux);
      const bool rainViewer = radarSource == CLOCK_RADAR_SOURCE_RAINVIEWER;
      portEXIT_CRITICAL(&stateMux);
      // RainViewer jde vždy přímo (server kreslí jen ČHMÚ). Pravidelná obnova
      // u něj stejně jako u ČHMÚ stáhne jen nové snímky a animaci o ně posune
      // (refreshRainViewerAnimation); celé načtení jen po změně pohledu,
      // rozsahu nebo zdroje, nebo když na držené snímky navázat nejde.
      bool success = false;
      bool direct = true;
      if (!rainViewer && serverFramesWanted(now)) {
        success = loadServerAnimation(latitude, longitude, radiusKm,
                                      wantedFrameCount, revision);
        // Server nejde: čtvrt hodiny rovnou z ČHMÚ.
        direct = !success && requestMatches(revision);
        if (direct) {
          serverFailed = true;
          serverFailedAt = millis();
        }
      }
      if (direct && serverFramesActive) {
        // Buffery serveru se uvolní, aby měly snímky z ČHMÚ (nebo RainVieweru)
        // stejně místa jako dřív, a animace se načte celá znovu.
        releaseServerBundles();
        fullPreparation = true;
      } else if (direct) {
        // Neúspěšný pokus o server si mohl vzít buffer na rozbalený snímek;
        // snímky z ČHMÚ ani RainVieweru ho nepotřebují.
        releaseInflatedLevels();
      }
      if (direct)
        success =
            rainViewer
                ? (fullPreparation
                       ? loadRainViewerAnimation(latitude, longitude, radiusKm,
                                                 wantedFrameCount,
                                                 mapOpacityValue, revision)
                       : refreshRainViewerAnimation(
                             latitude, longitude, radiusKm, wantedFrameCount,
                             mapOpacityValue, revision))
                : (fullPreparation
                       ? loadAnimation(latitude, longitude, radiusKm,
                                       wantedFrameCount, mapOpacityValue,
                                       revision)
                       : refreshLatestFrame(latitude, longitude, radiusKm,
                                            wantedFrameCount, mapOpacityValue,
                                            revision));
      portENTER_CRITICAL(&stateMux);
      const bool requestChanged = revision != requestRevision;
      if (!requestChanged) reloadRequested = false;
      portEXIT_CRITICAL(&stateMux);
      if (success)
        consecutiveFailures = 0;
      else if (consecutiveFailures < UINT8_MAX)
        ++consecutiveFailures;
      const unsigned long retryMs =
          !haveFrames && consecutiveFailures <= FAST_RETRIES
              ? FIRST_RETRY_MS << (consecutiveFailures - 1)
              : RETRY_INTERVAL_MS;
      nextAttemptAt = requestChanged
                          ? millis()
                          : millis() + (success ? millisecondsUntilNextRefreshSlot()
                                                : retryMs);
      if (success && !requestChanged) lastSuccessfulRefreshAt = millis();
      // Změněný pohled se stáhne hned znovu; jeho výsledek o zdroji nic neříká.
      if (!requestChanged)
        sourceHealthRecord(ClockSource::Radar, success,
                           success ? millisecondsUntilNextRefreshSlot()
                                   : retryMs);
      continue;
    }
    advanceAnimation(now);
    refreshLightningOverlay(now);
  }
}
}  // namespace

namespace {
void rainViewerPoll() {
  advanceAnimation(millis());
}

bool rainViewerRevisionValid(uint32_t revision) {
  return requestMatches(revision);
}
}  // namespace

void chmiRadarServiceBegin() {
  if (taskHandle != nullptr) return;
  rainViewerSetPollCallback(rainViewerPoll);
  rainViewerSetRevisionCheck(rainViewerRevisionValid);
  xTaskCreatePinnedToCoreWithCaps(
      radarTask, "chmi-radar", 12288, nullptr, 1, &taskHandle, 0,
      MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

void chmiRadarServicePrepareForFirmwareUpdate() {
  portENTER_CRITICAL(&stateMux);
  active = false;
  visible = false;
  ++requestRevision;
  portEXIT_CRITICAL(&stateMux);

  // OTA drzi sitovy koordinator, radar tedy v tuto chvili nemuze byt uvnitr
  // HTTP/TLS operace. Ukoncenim tasku zastavime i pripadny dekodovaci cyklus,
  // nez uvolnime jeho pracovni a zobrazovaci buffery.
  if (taskHandle != nullptr) {
    vTaskDeleteWithCaps(taskHandle);
    taskHandle = nullptr;
  }
  if (pngDecoder != nullptr) pngDecoder->close();
  rainViewerRelease();
  for (uint16_t *&buffer : displayBuffers) {
    if (buffer != nullptr) heap_caps_free(buffer);
    buffer = nullptr;
  }
  releaseInflatedLevels();
  if (pngBuffer != nullptr) heap_caps_free(pngBuffer);
  pngBuffer = nullptr;
  if (lineBuffer != nullptr) heap_caps_free(lineBuffer);
  lineBuffer = nullptr;
  for (uint8_t *&levels : levelLines) {
    if (levels != nullptr) heap_caps_free(levels);
    levels = nullptr;
  }
  lineCapacity = 0;
  for (size_t index = 0; index < MAX_ANIMATION_FRAME_COUNT; ++index) {
    if (preparedFrames[index] != nullptr) heap_caps_free(preparedFrames[index]);
    preparedFrames[index] = nullptr;
    if (cachedPngFrames[index] != nullptr) heap_caps_free(cachedPngFrames[index]);
    cachedPngFrames[index] = nullptr;
    cachedPngSizes[index] = 0;
    cachedPngCapacities[index] = 0;
    preparedFrameReady[index] = false;
  }
  for (size_t index = 0; index < MAX_PENDING_REFRESH_FRAMES; ++index) {
    if (pendingPreparedFrames[index] != nullptr)
      heap_caps_free(pendingPreparedFrames[index]);
    pendingPreparedFrames[index] = nullptr;
    if (pendingPngFrames[index] != nullptr) heap_caps_free(pendingPngFrames[index]);
    pendingPngFrames[index] = nullptr;
    pendingPngSizes[index] = 0;
    pendingPngCapacities[index] = 0;
  }
  decodeTarget = nullptr;
  cachedPngCount = 0;
  pendingRefreshCount = 0;
  releaseServerBundles();
  animationFrameCount = 0;
  displayedFrame = -1;
  ready = false;
  loading = false;
  preparationInProgress = false;
  fullPreparationInProgress = false;
}

void chmiRadarServiceSetFrameServer(const char *rainUrl) {
  char url[CLOCK_RAIN_URL_LENGTH] = "";
  if (SERVER_FRAMES) radarBundleUrlFromRainUrl(rainUrl, url, sizeof(url));
  portENTER_CRITICAL(&stateMux);
  if (strcmp(url, serverUrl) != 0) {
    strlcpy(serverUrl, url, sizeof(serverUrl));
    // Nový zdroj (nebo žádný): animace se načte znovu odjinud.
    serverFailed = false;
    reloadRequested = true;
  }
  portEXIT_CRITICAL(&stateMux);
}

void chmiRadarServiceSetActive(bool requestedVisible, bool backgroundRefresh,
                               float latitude, float longitude,
                               uint16_t radiusKm, uint8_t frameCount,
                               uint8_t mapOpacityValue,
                               uint8_t pauseSecondsValue, bool showLegend,
                               bool showPrecipitation, uint8_t source) {
  frameCount = constrain(frameCount, static_cast<uint8_t>(1),
                         static_cast<uint8_t>(MAX_ANIMATION_FRAME_COUNT));
  mapOpacityValue = constrain(mapOpacityValue, static_cast<uint8_t>(0),
                              static_cast<uint8_t>(100));
  pauseSecondsValue = constrain(pauseSecondsValue, static_cast<uint8_t>(0),
                                static_cast<uint8_t>(30));
  portENTER_CRITICAL(&stateMux);
  const bool wasEnabled = active;
  const bool wasVisible = visible;
  const bool requestedEnabled = requestedVisible || backgroundRefresh;
  const bool projectionChanged =
      fabsf(centerLatitude - latitude) > 0.00001f ||
      fabsf(centerLongitude - longitude) > 0.00001f ||
      centerRadiusKm != radiusKm || mapOpacity != mapOpacityValue ||
      legendEnabled != showLegend || radarSource != source ||
      precipitationEnabled != showPrecipitation;
  // Změna zdroje zahazuje i stažená PNG: kompozice ČHMÚ a dlaždice
  // RainVieweru spolu nemají nic společného.
  const bool sourceChanged = radarSource != source;
  const bool frameCountChanged = requestedFrameCount != frameCount;
  // RainViewer si zdrojová PNG neschovává - dlaždice patří k jednomu
  // přiblížení a při jiném rozsahu jsou stejně k ničemu. Hotovou animaci ale
  // znovu stahovat nechceme, takže se u něj vystačí s připravenými snímky.
  const bool rainViewer = source == CLOCK_RADAR_SOURCE_RAINVIEWER;
  bool completePngCache =
      !rainViewer && cachedPngCount == requestedFrameCount;
  if (completePngCache) {
    for (size_t index = 0; index < cachedPngCount; ++index)
      if (cachedPngFrames[index] == nullptr || cachedPngSizes[index] == 0 ||
          cachedPngNames[index][0] == '\0') {
        completePngCache = false;
        break;
      }
  }
  bool completePreparedCache =
      ready && !sourceChanged &&
      (rainViewer ? animationFrameCount > 0
                  : completePngCache &&
                        animationFrameCount == requestedFrameCount);
  if (completePreparedCache) {
    for (size_t index = 0; index < animationFrameCount; ++index)
      if (!preparedFrameReady[index]) {
        completePreparedCache = false;
        break;
      }
  }
  const bool freshCache = lastSuccessfulRefreshAt != 0 &&
                          millis() - lastSuccessfulRefreshAt <
                              REFRESH_INTERVAL_MS;
  active = requestedEnabled;
  visible = requestedVisible;
  centerLatitude = latitude;
  centerLongitude = longitude;
  centerRadiusKm = radiusKm;
  requestedFrameCount = frameCount;
  mapOpacity = mapOpacityValue;
  pauseSeconds = pauseSecondsValue;
  legendEnabled = showLegend;
  precipitationEnabled = showPrecipitation;
  radarSource = source;
  if (sourceChanged) cachedPngCount = 0;
  if (!requestedEnabled && wasEnabled) {
    ++requestRevision;
    rebuildFromCacheRequested = false;
    reloadRequested = false;
    showBaseMapRequested = false;
    restartAnimationRequested = false;
    preparationInProgress = false;
    fullPreparationInProgress = false;
  } else if (requestedEnabled && (projectionChanged || frameCountChanged)) {
    ++requestRevision;
    showBaseMapRequested = requestedVisible;
    restartAnimationRequested = false;
    rebuildFromCacheRequested = projectionChanged && !frameCountChanged &&
                                completePngCache;
    reloadRequested = !rebuildFromCacheRequested;
    nextAttemptAt = millis();
  } else if (requestedEnabled && !wasEnabled) {
    if (completePreparedCache) {
      for (size_t index = 0; index < animationFrameCount; ++index)
        if (preparedFrameReady[index])
          preparedFrameRevisions[index] = requestRevision;
      restartAnimationRequested = requestedVisible;
      showBaseMapRequested = false;
      rebuildFromCacheRequested = false;
      reloadRequested = false;
      if (!freshCache) nextAttemptAt = millis();
    } else {
      ++requestRevision;
      showBaseMapRequested = requestedVisible;
      restartAnimationRequested = false;
      rebuildFromCacheRequested = completePngCache;
      reloadRequested = !completePngCache;
      nextAttemptAt = millis();
    }

  } else if (requestedEnabled && requestedVisible && !wasVisible) {
    // Cache mohla být během zobrazení hodin doplněna. Při návratu vždy
    // začínáme od jejího nejstaršího připraveného snímku.
    restartAnimationRequested = completePreparedCache ||
                                preparationInProgress || ready;
    showBaseMapRequested = !ready && !preparationInProgress;
  } else if (requestedEnabled && !requestedVisible && wasVisible) {
    restartAnimationRequested = false;
  }
  portEXIT_CRITICAL(&stateMux);
  // Sdílené snímky patří obrazovce, která je vidět.
  if (LAYERED_VIEW && requestedVisible && !wasVisible)
    sharedFramesClaim(SharedFrameUser::Radar);
  if (requestedEnabled && taskHandle != nullptr) xTaskNotifyGive(taskHandle);
}

void chmiRadarServiceSetLightning(bool overlay, float alarmLatitude,
                                  float alarmLongitude, uint8_t alarmRadiusKm,
                                  uint8_t alarmMinutes) {
  portENTER_CRITICAL(&stateMux);
  lightningOverlayEnabled = overlay;
  lightningAlarmLatitude = alarmLatitude;
  lightningAlarmLongitude = alarmLongitude;
  lightningAlarmRadiusKm = alarmRadiusKm;
  lightningAlarmMinutes = alarmMinutes;
  portEXIT_CRITICAL(&stateMux);
}

void chmiRadarViewCircle(float latitude, float longitude, uint16_t radiusKm,
                         float &centerLatitude, float &centerLongitude,
                         float &viewRadiusKm) {
  if (radiusKm == 0) {
    centerLatitude = WHOLE_COUNTRY_LATITUDE;
    centerLongitude = WHOLE_COUNTRY_LONGITUDE;
    viewRadiusKm = WHOLE_COUNTRY_RADIUS_KM;
    return;
  }
  centerLatitude = latitude;
  centerLongitude = longitude;
  // RainViewer volí přiblížení po mocninách dvou a ukáže až o polovinu víc,
  // než kolik je nastaveno.
  viewRadiusKm = radiusKm * 1.5f;
}

void chmiRadarServiceSetRedNightMode(bool enabled) {
  portENTER_CRITICAL(&stateMux);
  if (redNightMode == enabled) {
    portEXIT_CRITICAL(&stateMux);
    return;
  }
  redNightMode = enabled;
  nightVisualRedrawRequested = visible && displayedFrame != -1;
  const bool notify = nightVisualRedrawRequested;
  portEXIT_CRITICAL(&stateMux);
  if (notify && taskHandle != nullptr) xTaskNotifyGive(taskHandle);
}

void chmiRadarServiceSnapshot(ChmiRadarSnapshot &snapshot) {
  portENTER_CRITICAL(&stateMux);
  const bool haveDisplay = displayedFrame != -1;
  const uint8_t displayIndex = activeDisplayBuffer;
  const uint32_t lease = displayLease;
  snapshot.pixels = haveDisplay && !LAYERED_VIEW ? displayBuffers[displayIndex]
                                                 : nullptr;
  snapshot.generation = generation;
  snapshot.completedAnimationCycles = completedAnimationCycles;
  // Podkladová mapa se ukáže dřív, než úloha stahování vůbec rozjede, takže
  // se za načítání počítá i požadavek, který na ni teprve čeká. Jinak by pod
  // mapou na okamžik stálo, že radar nemá snímek.
  snapshot.loading = loading || (active && (reloadRequested ||
                                            rebuildFromCacheRequested));
  snapshot.ready = ready;
  snapshot.fullPreparationInProgress = fullPreparationInProgress;
  snapshot.latestFrame =
      ready && displayedFrame >= 0 &&
      displayedFrame + 1 == static_cast<int>(animationFrameCount);
  snapshot.currentFrameNumber =
      displayedFrame >= 0 ? static_cast<uint8_t>(displayedFrame + 1) : 0;
  snapshot.animationFrameCount = static_cast<uint8_t>(animationFrameCount);
  snapshot.radiusKm = activeRadiusKm;
  snapshot.rainViewerSource = radarSource == CLOCK_RADAR_SOURCE_RAINVIEWER;
  strlcpy(snapshot.frameTime, frameTime, sizeof(snapshot.frameTime));
  strlcpy(snapshot.message, statusMessage, sizeof(snapshot.message));
  snapshot.mapOnly = !precipitationEnabled;
  if (snapshot.mapOnly) {
    // Staré snímky i rozběhnuté stahování s mapou nemají nic společného.
    snapshot.loading = false;
    snapshot.fullPreparationInProgress = false;
    snapshot.ready = displayedFrame == -2;
    snapshot.latestFrame = false;
    snapshot.currentFrameNumber = 0;
    snapshot.animationFrameCount = 0;
    snapshot.frameTime[0] = '\0';
  }
  portEXIT_CRITICAL(&stateMux);
  // Sdílený snímek, který si mezitím vzala jiná obrazovka, ukazuje její obraz.
  // Radar ho po návratu složí znovu; do té doby obraz nemá.
  if (LAYERED_VIEW && haveDisplay &&
      sharedFramesLeaseValid(SharedFrameUser::Radar, lease))
    snapshot.pixels = sharedFrame(displayIndex);
  // Efektivní poloměr si drží modul RainVieweru; čte se mimo kritickou sekci,
  // protože ho zapisuje jen úloha radaru při přepočtu mřížky.
  snapshot.effectiveRadiusKm = snapshot.rainViewerSource && snapshot.radiusKm > 0
                                   ? rainViewerEffectiveRadiusKm()
                                   : snapshot.radiusKm;
}

void chmiRadarServiceDiagnostics(ChmiRadarDiagnostics &diagnostics) {
  const unsigned long now = millis();
  portENTER_CRITICAL(&stateMux);
  diagnostics.active = visible;
  diagnostics.loading = loading;
  diagnostics.ready = ready;
  diagnostics.preparationInProgress = preparationInProgress;
  diagnostics.lastSuccessfulRefreshAvailable = lastSuccessfulRefreshAt != 0;
  diagnostics.requestedFrameCount = requestedFrameCount;
  diagnostics.animationFrameCount = static_cast<uint8_t>(animationFrameCount);
  diagnostics.pendingRefreshCount =
      static_cast<uint8_t>(pendingRefreshCount);
  diagnostics.radiusKm = centerRadiusKm;
  diagnostics.lastSuccessfulRefreshAgeMs =
      lastSuccessfulRefreshAt == 0 ? 0 : now - lastSuccessfulRefreshAt;
  diagnostics.nextRefreshInMs =
      nextAttemptAt != 0 && static_cast<long>(nextAttemptAt - now) > 0
          ? nextAttemptAt - now
          : 0;
  diagnostics.preparedFrameCount = 0;
  diagnostics.oldestFrameTime[0] = '\0';
  diagnostics.newestFrameTime[0] = '\0';
  for (size_t index = 0; index < animationFrameCount; ++index) {
    if (!preparedFrameReady[index]) continue;
    if (diagnostics.oldestFrameTime[0] == '\0')
      strlcpy(diagnostics.oldestFrameTime, preparedFrameTimes[index],
              sizeof(diagnostics.oldestFrameTime));
    strlcpy(diagnostics.newestFrameTime, preparedFrameTimes[index],
            sizeof(diagnostics.newestFrameTime));
    ++diagnostics.preparedFrameCount;
  }
  diagnostics.lastHttpStatus = lastHttpStatus;
  diagnostics.serverFrames = serverFramesActive;
  diagnostics.serverFailed = serverFailed;
  diagnostics.serverBundleBytes = serverBundleBytes;
  diagnostics.serverHttpStatus = serverHttpStatus;
  diagnostics.lastDownloadedBytes = lastDownloadedBytes;
  diagnostics.lastDecodeResult = lastDecodeResult;
  diagnostics.lastDecodedLineCount = lastDecodedLineCount;
  diagnostics.acceptedCompleteDecodeError = acceptedCompleteDecodeError;
  strlcpy(diagnostics.latestIndexFile, latestIndexFile,
          sizeof(diagnostics.latestIndexFile));
  strlcpy(diagnostics.currentFile, currentFile,
          sizeof(diagnostics.currentFile));
  strlcpy(diagnostics.message, statusMessage, sizeof(diagnostics.message));
  portEXIT_CRITICAL(&stateMux);
}
