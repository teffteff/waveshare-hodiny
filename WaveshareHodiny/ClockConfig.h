#pragma once

#include <Arduino.h>

constexpr size_t CLOCK_ROOM_NAME_LENGTH = 32;
constexpr size_t CLOCK_HA_URL_LENGTH = 192;
constexpr size_t CLOCK_HA_TOKEN_LENGTH = 256;
constexpr size_t CLOCK_ENTITY_ID_LENGTH = 128;
constexpr size_t CLOCK_METRIC_NAME_LENGTH = 24;
constexpr size_t CLOCK_METRIC_SUFFIX_LENGTH = 16;
constexpr size_t CLOCK_ROOM_ICON_LENGTH = 16;
constexpr size_t CLOCK_OPEN_METEO_CITY_LENGTH = 64;
constexpr size_t CLOCK_OPEN_METEO_VALUE_LENGTH = 32;
constexpr size_t CLOCK_TMEP_EXPORT_KEY_LENGTH = 128;
constexpr size_t CLOCK_TMEP_EXPORT_ID_LENGTH = 16;
constexpr size_t CLOCK_TMEP_SENSOR_ID_LENGTH = 16;
constexpr size_t CLOCK_TMEP_FIELD_LENGTH = 16;
constexpr size_t CLOCK_TMEP_UNIT_LENGTH = 16;
constexpr size_t CLOCK_METRIC_COLOR_POINT_COUNT = 10;
// Počet hodnot na obrazovce CLOCK_STYLE_VALUES: mřížka 2 sloupce × 4 řádky
// a devátá hodnota na středu pod mřížkou, kde kruhový displej nechává volné
// místo zrcadlící okraj nad časem.
constexpr size_t CLOCK_VALUE_GRID_SLOT_COUNT = 8;
constexpr size_t CLOCK_VALUE_PAGE_SLOT_COUNT = CLOCK_VALUE_GRID_SLOT_COUNT + 1;
constexpr size_t CLOCK_VALUE_SLOT_COUNT = 2 * CLOCK_VALUE_PAGE_SLOT_COUNT;
// Pod touhle hodnotou baterie čidla se u názvu slotu HODNOT kreslí prázdná
// baterie. Netatmo hlásí mrtvý modul jako 0 %, ale v posledních dnech před
// tím klesá rychle, proto rezerva, ať je čas baterie vyměnit.
// Modul Domeček 15. 12. 2026 umřel při 10 %, dva dny po poklesu pod 20 %.
constexpr uint8_t CLOCK_LOW_BATTERY_PERCENT = 20;
// Na této hodnotě a pod ní je čidlo mrtvé: Home Assistant drží poslední
// naměřenou hodnotu dál, takže by hodiny ukazovaly zdánlivě živou teplotu.
// Místo hodnoty se proto kreslí pomlčky, ikona baterie zůstává.
constexpr uint8_t CLOCK_DEAD_BATTERY_PERCENT = 0;
constexpr size_t CLOCK_RSS_URL_LENGTH = 192;
// Stejný strop jako u kanálu se zprávami: adresa míří na vlastní server, ne na
// cizí službu s dlouhými parametry.
constexpr size_t CLOCK_AGENDA_URL_LENGTH = 192;
// Adresa vlastního zdroje letadel. Stejně dlouhá jako ostatní adresy, protože
// se do ní vejde i jméno a heslo (https://uzivatel:heslo@host/planes.json).
constexpr size_t CLOCK_PLANES_FEED_URL_LENGTH = 192;
// Kolik zpráv smí obrazovka kanálu ukázat. Kruhový displej pobere pět zpráv
// po dvou řádcích titulku; při šesti zbývá na titulek řádek jediný.
constexpr uint8_t CLOCK_RSS_MIN_ITEMS = 3;
constexpr uint8_t CLOCK_RSS_MAX_ITEMS = 6;
// Agenda kreslí jeden řádek na událost plus hlavičku dne a plní pás mezi
// hlavičkou a legendou, dokud je místo. Do 345 px se vejde nejvýš čtrnáct
// událostí pod jedinou hlavičkou; strop o dvě víc drží v zásobě událost, podle
// které rozvržení pozná, jestli poslední zobrazený den pokračuje.
constexpr uint8_t CLOCK_AGENDA_MIN_ITEMS = 3;
constexpr uint8_t CLOCK_AGENDA_MAX_ITEMS = 16;
// Heslo k soukromým kalendářům. Hodiny ho posílají v HTTP hlavičce, takže jen
// tisknutelné ASCII, nejvýš 63 znaků.
constexpr size_t CLOCK_AGENDA_PRIVATE_KEY_LENGTH = 64;
// Adresa serveru blesků i se jménem a heslem pro basic_auth.
constexpr size_t CLOCK_LIGHTNING_URL_LENGTH = 192;
// Adresa serveru s rozvrhem i se jménem a heslem pro basic_auth.
constexpr size_t CLOCK_SCHOOL_URL_LENGTH = 192;
// Adresa serveru družic i se jménem a heslem pro basic_auth.
constexpr size_t CLOCK_SATELLITES_URL_LENGTH = 192;
// Adresa serveru se srážkovou předpovědí i se jménem a heslem pro basic_auth.
constexpr size_t CLOCK_RAIN_URL_LENGTH = 192;
// Adresa serveru s výstrahami ČHMÚ i se jménem a heslem pro basic_auth.
constexpr size_t CLOCK_WARNINGS_URL_LENGTH = 192;
// Adresa serveru upozornění na telefon i se jménem a heslem pro basic_auth.
constexpr size_t CLOCK_PUSH_URL_LENGTH = 192;
constexpr size_t CLOCK_HISTORY_URL_LENGTH = 192;
// Adresa dopravy (toulky /api/doprava?for=hodiny) i se jménem a heslem.
constexpr size_t CLOCK_TRAFFIC_URL_LENGTH = 192;
// Skupiny družic jako bity. Pořadí bitů je pořadí skupin na serveru
// (SatelliteFeed.h), takže se nesmí měnit.
constexpr uint8_t CLOCK_SATELLITE_GROUP_STATIONS = 0x01;
constexpr uint8_t CLOCK_SATELLITE_GROUP_VISUAL = 0x02;
constexpr uint8_t CLOCK_SATELLITE_GROUP_WEATHER = 0x04;
constexpr uint8_t CLOCK_SATELLITE_GROUP_GNSS = 0x08;
constexpr uint8_t CLOCK_SATELLITE_GROUP_AMATEUR = 0x10;
constexpr uint8_t CLOCK_SATELLITE_GROUP_STARLINK = 0x20;
// Jediná družice, ne skupina: SATGUS fotí nad Zemí snímky nahrané z domova.
constexpr uint8_t CLOCK_SATELLITE_GROUP_SATGUS = 0x40;
constexpr uint8_t CLOCK_SATELLITE_GROUP_ALL = 0x7F;
// Nejmenší výška nad obzorem. Nad šedesát stupňů by zbyl kruh bez družic.
constexpr uint8_t CLOCK_SATELLITES_MAX_MIN_ELEVATION = 60;
// Server posílá dráhu na tři minuty dopředu. Obnova po dvou minutách nechá
// rezervu na jedno nepovedené stažení, častější dotaz nic nepřinese.
constexpr uint8_t CLOCK_SATELLITES_MIN_REFRESH_SECONDS = 30;
constexpr uint8_t CLOCK_SATELLITES_MAX_REFRESH_SECONDS = 120;
// Kruh výstrahy. Pod kilometr to nemá smysl kvůli přesnosti lokalizace
// úderu, nad padesát už to není "bouřka u nás".
constexpr uint8_t CLOCK_LIGHTNING_MIN_ALARM_KM = 1;
constexpr uint8_t CLOCK_LIGHTNING_MAX_ALARM_KM = 50;
// Okno výstrahy v minutách; server drží údery půl hodiny.
constexpr uint8_t CLOCK_LIGHTNING_MIN_ALARM_MINUTES = 5;
constexpr uint8_t CLOCK_LIGHTNING_MAX_ALARM_MINUTES = 30;
// Schema 20 is the public 1.5.5 baseline. Schema 24 added CHMI radar settings
// plus automatic clock/radar rotation. Schema 25 added the persistent UI
// language; schema 26 distinguishes an as-yet unselected language and uses
// the remaining byte for CHMI radar country availability.
// Intermediate development schemas were never released.
// Schema 27 adds optional TMEP credentials parsed from an export URL and a
// TMEP source descriptor for each of the four Open-Meteo dashboard positions.
// Schema 28 appends generic formatting and color scales for the two top Home
// Assistant values. The complete schema 27 prefix stays byte-for-byte
// unchanged so existing temperature-only configuration can be migrated safely.
// Schema 29 appends eight independent value slots for the CLOCK_STYLE_VALUES
// screen. The schema 28 prefix again stays byte-for-byte unchanged; the first
// four slots are seeded from leftSide/rightSide/metricA/metricB during
// migration, so an existing dashboard keeps showing exactly what it did.
// Schema 30 appends the RSS news screen. The schema 29 prefix stays
// byte-for-byte unchanged and the screen starts disabled, so an upgrade never
// pushes an unconfigured screen into the rotation.
// Schema 31 appends the ninth value slot drawn below the 2 x 4 grid. It sits
// after rss rather than inside slots[] so the schema 30 prefix again stays
// byte-for-byte unchanged; the slot starts disabled, so an upgrade never adds
// a value the owner did not ask for.
// Schema 33 appends the radar status line - the clock plus the outside
// temperature drawn under the screen dots - together with the Home Assistant
// entity that feeds that temperature. Open-Meteo reads temperature_2m from the
// response it already fetches, so the entity matters only for the Home
// Assistant source. The schema 32 prefix stays byte-for-byte unchanged.
// Schema 34 appends the weather forecast screen. The schema 33 prefix stays
// byte-for-byte unchanged and the screen starts disabled, so an upgrade never
// pushes another screen into the rotation.
// Schema 35 appends the aircraft radar screen ported from MeteoPlaneRadar. The
// schema 34 prefix stays byte-for-byte unchanged and the screen starts
// disabled, so an upgrade never starts polling adsb.fi on its own.
// Schema 36 appends the order the screens rotate in. The schema 35 prefix stays
// byte-for-byte unchanged and the order starts at the built-in one, so an
// upgrade keeps showing the screens exactly where they were.
// Schema 37 appends the calendar agenda screen and widens the screen order from
// five entries to a fixed eight. The schema 36 prefix stays byte-for-byte
// unchanged: the order array only grows at its tail, so the five bytes an older
// record holds land exactly where they belong and the new tail arrives zeroed,
// which normalization then repairs. The screen starts disabled, so an upgrade
// never puts another screen into the rotation on its own.
// Schema 38 appends the address of the aircraft feed. The schema 37 prefix
// stays byte-for-byte unchanged and the address starts empty, which means the
// clock keeps asking adsb.fi directly - an upgrade never redirects the radar to
// a server the owner has not named.
// Schema 39 appends nine independent slots for the swipe-only second values page.
// Schema 40 appends what the aircraft radar writes under each aircraft. The
// schema 39 prefix stays byte-for-byte unchanged and the label starts at the
// aircraft type name.
// Schema 41 appends which agenda calendars the owner hid and the key that
// unlocks private calendars on the agenda server. The schema 40 prefix stays
// byte-for-byte unchanged; nothing is hidden and no key is stored on upgrade,
// so the agenda keeps showing exactly the calendars it showed before.
// Schema 42 appends realtime lightning from the owner's server and the sun and
// moon screen, the seventh entry of the screen order. The schema 41 prefix
// stays byte-for-byte unchanged; lightning starts off without an address and
// the screen starts disabled, so an upgrade neither contacts a new server nor
// adds a screen to the rotation.
// Schema 43 appends a switch for the precipitation layer of the radar. It lands
// in the trailing padding of schema 42, so both records have the same size and
// only the schema number tells them apart; the layer starts on after upgrade.
// Schema 44 appends the school screen (timetable and homework from the owner's
// server) and fills the eighth, reserved entry of the screen order. The schema
// 43 record stays an exact prefix; the screen starts disabled without an
// address, so an upgrade neither contacts a new server nor adds a screen.
// Schema 45 appends the satellite screen (sky view from the owner's server) and
// a second block of eight screen-order entries after it, because the original
// array sits in the middle of the record and its reserve ran out with schema
// 44. The schema 44 record stays an exact prefix; the screen starts disabled
// without an address and lands at the end of the rotation order.
// Schema 46 appends the startup screen and the screen schedule (time windows
// that hold a screen on the display). The schema 45 record stays an exact
// prefix; the startup screen is the clock face and every rule starts off, so
// an upgrade behaves exactly as before.
// Schema 47 appends the rain alert (the radar takes over the display when rain
// is on its way). The schema 46 record stays an exact prefix; the alert starts
// off without an address, so an upgrade neither contacts a new server nor
// switches a screen on its own.
// Schema 48 appends the hour at which the school screen swaps today's lunch for
// tomorrow's. It lands in the trailing padding of the school block, so the
// record keeps the size of schema 47 and only the schema number tells the two
// apart; the padding of an older record holds anything, so the hour is set
// outright while migrating.
// Schema 49 adds SATGUS to the satellite groups. The bit lands in the group
// mask of schema 48, so the record keeps its size and only the schema number
// tells the two apart; the bit was always zero there, so migrating switches the
// satellite on outright - it is the household's own satellite, and a clock that
// shows the sky should announce its passes without anyone ticking a box.
// Schema 50 appends the ČHMÚ weather warnings (a banner on the radar, and the
// radar takes over the display for severe ones) and the night sky page next to
// the satellites, with its aurora alert. The schema 49 record stays an exact
// prefix; both start off and warnings have no address, so an upgrade neither
// contacts a new server nor switches a screen on its own.
// Schema 51 appends the phone alerts (rain on its way, military, rare and low
// aircraft), which the clock only hands to its own server (infra/alerts); the
// server watches and pushes through ntfy even while every clock is off. The
// schema 50 record stays an exact prefix and the alerts start off without an
// address.
// Schema 52 appends what happens around an automatic switch to the radar:
// lightning in the alarm circle can switch too (off after migration), and
// after any alert the clock returns to the screen it left, keeping the radar
// while it rains within a wider circle. The schema 51 record stays an exact
// prefix.
// Schema 53 appends the address of the measured last 24 hours (stanice's
// /api/clock behind history.json), which the forecast screen draws as its own
// page and left of "now" in the forecast chart. Empty after migration: the
// chart keeps the model's values and the page stays off. The schema 52 record
// stays an exact prefix.
// Schema 54 appends the traffic screen (Doprava: the drives to Prague and
// Benešov, the D1 both ways and the buses, already projected to display pixels
// by the owner's server) and its tenth entry in the screen order, which lands
// in the second order block. The schema 53 record stays an exact prefix; the
// screen starts disabled without an address and goes to the end of the order.
// Schema 55 appends a battery entity for each of the 18 value slots. When the
// entity reports under CLOCK_LOW_BATTERY_PERCENT, the VALUES face draws an
// empty battery next to the slot name. The schema 54 record stays an exact
// prefix; the entities start empty, so nothing is fetched or drawn.
// Schema 56 appends the controls screen (Ovládání: buttons for Home Assistant
// switches and lights carrying one HA label) and its eleventh entry in the
// screen order. The schema 55 record stays an exact prefix; the screen starts
// disabled and goes to the end of the order.
// Schema 57 appends more aircraft radar options (weather balloons on the
// radar, on by default) with spare bytes for later ones. The schema 56 record
// stays an exact prefix.
// Schema 58 appends more display options (backlight off at night, woken by
// a touch or an alert) with spare bytes for later ones. The schema 57 record
// stays an exact prefix; the option starts off.
// Schema 59 appends the clock faces block (ClockFacesConfig): the Retro LCD
// face and the 24 h forecast ring around the dial. The schema 58 record stays
// an exact prefix; the Retro LCD face is only picked through the appearance
// style and the ring starts off, so an upgrade looks exactly as before.
// Schema 60 appends the family news screen (Rodokmen: news from the family
// tree sites, opened automatically when something new arrives) and its twelfth
// entry in the screen order. The schema 59 record stays an exact prefix; the
// screen starts disabled without an address and goes to the end of the order.
constexpr uint32_t CLOCK_CONFIG_SCHEMA_VERSION = 60;

// Obrazovky, které se dají poskládat do vlastního pořadí. Nastavení mezi ně
// nepatří: v cyklu zůstává poslední, aby se z něj vždycky odcházelo stejně.
constexpr size_t CLOCK_SCREEN_ORDER_COUNT = 12;

// Kolik bajtů pořadí zabírá v konfiguraci. Schválně víc, než kolik je dnes
// obrazovek: pole leží na konci schématu 37, takže dokud se do rezervy vejde
// další obrazovka, stačí povýšit COUNT a migrace zůstane pouhým zkopírováním
// bajtů. Bez rezervy by každá další obrazovka posouvala všechno za polem.
// Schéma 44 rezervu vyčerpalo obrazovkou Škola. Schéma 45 proto přidalo za
// konec záznamu druhý blok osmi bajtů (screenOrderTail); pořadí se čte jako
// jedno pole přes clockConfigScreenOrderSlot() a dalších sedm obrazovek se do
// něj zase vejde bez posouvání záznamu.
constexpr size_t CLOCK_SCREEN_ORDER_HEAD_CAPACITY = 8;
constexpr size_t CLOCK_SCREEN_ORDER_TAIL_CAPACITY = 8;
constexpr size_t CLOCK_SCREEN_ORDER_CAPACITY =
    CLOCK_SCREEN_ORDER_HEAD_CAPACITY + CLOCK_SCREEN_ORDER_TAIL_CAPACITY;

// Výplň v nevyužitých slotech pořadí. Nula by byla platná obrazovka (hodiny),
// takže by po migraci vypadala jako druhý záznam ciferníku.
constexpr uint8_t CLOCK_SCREEN_ORDER_UNUSED = 0xFF;

enum ClockOrderedScreen : uint8_t {
  CLOCK_SCREEN_CLOCK = 0,
  CLOCK_SCREEN_RADAR = 1,
  CLOCK_SCREEN_RSS = 2,
  CLOCK_SCREEN_FORECAST = 3,
  CLOCK_SCREEN_PLANES = 4,
  CLOCK_SCREEN_AGENDA = 5,
  CLOCK_SCREEN_SKY = 6,
  CLOCK_SCREEN_SCHOOL = 7,
  CLOCK_SCREEN_SATELLITES = 8,
  CLOCK_SCREEN_TRAFFIC = 9,
  CLOCK_SCREEN_CONTROLS = 10,
  CLOCK_SCREEN_FAMILY_NEWS = 11,
};

enum ClockLanguage : uint8_t {
  CLOCK_LANGUAGE_UNSET = 0,
  CLOCK_LANGUAGE_CZECH = 1,
  CLOCK_LANGUAGE_ENGLISH = 2,
};

enum ClockDataSource : uint8_t {
  CLOCK_DATA_SOURCE_OPEN_METEO = 0,
  CLOCK_DATA_SOURCE_HOME_ASSISTANT = 1,
};

enum ClockLocationCountry : uint8_t {
  CLOCK_LOCATION_COUNTRY_UNKNOWN = 0,
  CLOCK_LOCATION_COUNTRY_CZECHIA = 1,
  CLOCK_LOCATION_COUNTRY_OTHER = 2,
};

enum ClockSecondEffect : uint8_t {
  CLOCK_SECOND_EFFECT_DOTS = 0,
  CLOCK_SECOND_EFFECT_LINE = 1,
  CLOCK_SECOND_EFFECT_COMET = 2,
};

enum ClockTimeColonEffect : uint8_t {
  CLOCK_TIME_COLON_STEADY = 0,
  CLOCK_TIME_COLON_BLINK = 1,
  CLOCK_TIME_COLON_FADE = 2,
};

enum ClockWeatherIconStyle : uint8_t {
  CLOCK_WEATHER_ICON_STYLE_MONOCHROME = 0,
  CLOCK_WEATHER_ICON_STYLE_FLAT = 1,
  CLOCK_WEATHER_ICON_STYLE_LINE = 2,
};

enum ClockRadarSource : uint8_t {
  // ČHMÚ je jediná celostátní kompozice pro ČR; RainViewer je dlaždicová
  // služba, která pokrývá i zbytek Evropy.
  CLOCK_RADAR_SOURCE_CHMI = 0,
  CLOCK_RADAR_SOURCE_RAINVIEWER = 1,
  // Kompozice ČHMÚ s maskou (maxz/png_masked): srážky, které podle ČHMÚ
  // pravděpodobně nedopadají na zem, mají v paletě vlastní bledé barvy mimo
  // stupnici, takže se nekreslí. Jinak je to stejný ČHMÚ - všude, kde se ptá
  // jen na RainViewer, se chová jako CLOCK_RADAR_SOURCE_CHMI. Starší firmware
  // hodnotu 2 při normalizaci vrátí na 0, schéma se proto nemění.
  CLOCK_RADAR_SOURCE_CHMI_MASKED = 2,
};

enum ClockNightVisualMode : uint8_t {
  CLOCK_NIGHT_VISUAL_RED = 0,
  CLOCK_NIGHT_VISUAL_BRIGHTNESS_ONLY = 1,
};

enum ClockTimeFont : uint8_t {
  CLOCK_TIME_FONT_BARLOW = 0,
  CLOCK_TIME_FONT_LIBERATION_SANS = 1,
  CLOCK_TIME_FONT_LCD = 2,
  CLOCK_TIME_FONT_DOTO = 3,
};

enum ClockDateFormat : uint8_t {
  CLOCK_DATE_FORMAT_WEEKDAY_DAY_MONTH = 0,
  CLOCK_DATE_FORMAT_NUMERIC = 1,
  CLOCK_DATE_FORMAT_DAY_MONTH_YEAR = 2,
  CLOCK_DATE_FORMAT_WEEKDAY_DAY_MONTH_YEAR = 3,
  CLOCK_DATE_FORMAT_HIDDEN = 4,
  CLOCK_DATE_FORMAT_DAY_MONTH = 5,
};

enum ClockStyle : uint8_t {
  CLOCK_STYLE_DIGITAL = 0,
  CLOCK_STYLE_ANALOG = 1,
  // Malý čas nahoře a osm hodnot v mřížce 2 × 4 pod ním.
  CLOCK_STYLE_VALUES = 2,
  // Segmentový LCD displej (ClockFacesConfig, RetroLcd.cpp). Na čísle záleží
  // jen tady: upstream má retro LCD pod dvojkou, ta je u nás hodnot.
  CLOCK_STYLE_RETRO_LCD = 3,
};
constexpr uint8_t CLOCK_STYLE_LAST = CLOCK_STYLE_RETRO_LCD;

struct ClockAppearanceConfig {
  uint8_t style = CLOCK_STYLE_DIGITAL;
  uint32_t analogToneColor = 0x00D6FF;
  uint32_t analogHandToneColor = 0x00D6FF;
  uint32_t analogCardinalAccentColor = 0xFFAB00;
  bool analogCardinalAccentsEnabled = true;
  bool analogOutlineHandsEnabled = false;
  // Barevná výplň: bílé jádro značek ciferníku a plných ručiček dostane
  // světlejší odstín tónu ciferníku, resp. barvy ručiček.
  bool analogTintedDialEnabled = false;
  bool analogTintedHandsEnabled = false;
  bool analogMonochromeValuesEnabled = false;
  bool analogValuesAboveHandsEnabled = false;
  uint8_t analogDateFormat = CLOCK_DATE_FORMAT_WEEKDAY_DAY_MONTH;
  uint32_t analogDateColor = 0xB5B5B5;
  uint32_t monochromeWeatherIconColor = 0xFFFFFF;
};

struct ClockMetricConfig {
  bool custom = false;
  char preset[16] = "co2";
  char name[CLOCK_METRIC_NAME_LENGTH] = "CO₂";
  char entityId[CLOCK_ENTITY_ID_LENGTH] = "";
  char suffix[CLOCK_METRIC_SUFFIX_LENGTH] = "ppm";
  uint8_t decimals = 0;
};

struct ClockSideConfig {
  char name[CLOCK_ROOM_NAME_LENGTH] = "MÍSTNOST";
  char temperatureEntityId[CLOCK_ENTITY_ID_LENGTH] = "";
  char icon[CLOCK_ROOM_ICON_LENGTH] = "home";
  uint32_t color = 0xFFFFFF;
};

struct ClockSideValueConfig {
  bool custom = false;
  char preset[16] = "temperature";
  char suffix[CLOCK_METRIC_SUFFIX_LENGTH] = "°C";
  uint8_t decimals = 1;
};

struct ClockMetricColorPoint {
  float value = 0.0f;
  uint32_t color = 0xFFFFFF;
};

struct ClockMetricColorScale {
  uint8_t count = 1;
  ClockMetricColorPoint points[CLOCK_METRIC_COLOR_POINT_COUNT];
};

struct ClockOpenMeteoSlotConfig {
  char value[CLOCK_OPEN_METEO_VALUE_LENGTH] = "temperature_2m";
  char name[CLOCK_METRIC_NAME_LENGTH] = "TEPLOTA";
  uint32_t color = 0xFFFFFF;
};

struct ClockTmepSlotConfig {
  bool enabled = false;
  char sensorId[CLOCK_TMEP_SENSOR_ID_LENGTH] = "";
  char field[CLOCK_TMEP_FIELD_LENGTH] = "";
  char unit[CLOCK_TMEP_UNIT_LENGTH] = "";
  uint8_t decimals = 1;
};

// Jedna hodnota na obrazovce CLOCK_STYLE_VALUES. Slučuje to, co starší schéma
// drželo zvlášť v ClockSideConfig, ClockSideValueConfig a ClockMetricConfig,
// aby všech osm pozic mělo stejné možnosti: název, ikonu, jednotku i škálu.
struct ClockValueSlotConfig {
  bool enabled = false;
  bool custom = false;
  uint8_t decimals = 1;
  char preset[16] = "temperature";
  char name[CLOCK_METRIC_NAME_LENGTH] = "";
  char entityId[CLOCK_ENTITY_ID_LENGTH] = "";
  char suffix[CLOCK_METRIC_SUFFIX_LENGTH] = "°C";
  char icon[CLOCK_ROOM_ICON_LENGTH] = "none";
  uint32_t color = 0xFFFFFF;
  ClockMetricColorScale colorScale;
};

// Obrazovka se zprávami. Adresa je volitelná, takže se do rotace zapojí až
// tehdy, když ji uživatel vyplní; enabled sám o sobě nestačí.
struct ClockRssConfig {
  bool enabled = false;
  // Zapojení do automatické rotace. Nezávislé na radaru, aby šlo mít jen
  // jedno z toho. Stejně jako u radaru je střídání ve výchozím stavu vypnuté;
  // ručně otevřená obrazovka tak nezmizí dřív, než se dočte.
  bool automaticRotation = false;
  uint8_t itemCount = 5;
  uint8_t refreshMinutes = 10;
  uint16_t displaySeconds = 20;
  char url[CLOCK_RSS_URL_LENGTH] = "";
};

// Obrazovka předpovědi: graf příštích 24 hodin a na druhé stránce týden
// dopředu s kvalitou ovzduší. Obsah se nenastavuje, jen zapnutí, rotace a
// obnovování.

struct ClockForecastConfig {
  bool enabled = false;
  // Zapojení do automatické rotace, stejně jako u radaru a zpráv. Ve výchozím
  // stavu vypnuté, aby ručně otevřená obrazovka nezmizela dřív, než se dočte.
  bool automaticRotation = false;
  // Do verze 2.3.7 přepínač kvality ovzduší a počet dní. Od té doby ukazuje
  // druhá stránka vždy týden s kvalitou ovzduší; bajty zůstávají, aby se
  // nepohnulo uložené schéma.
  bool reservedAirQuality = true;
  uint8_t reservedDayCount = 3;
  uint8_t refreshMinutes = 30;
  uint16_t displaySeconds = 20;
};

// Obrazovka radaru letadel. Data vozí adsb.fi, trasu vybraného letu adsb.lol.
// Převzato z projektu MeteoPlaneRadar (viz THIRD_PARTY_NOTICES.md).
//
// Dosahy jsou pevné, protože je pevná i mřížka teček pod mapou a poloměr kruhu
// se na ně přepočítává; ukládá se proto index, ne kilometry.
constexpr uint8_t CLOCK_PLANE_RANGE_COUNT = 4;
inline constexpr uint16_t CLOCK_PLANE_RANGES_KM[CLOCK_PLANE_RANGE_COUNT] = {
    10, 25, 50, 100};
// Callsign má nejvýš osm znaků, ICAO adresa sedm; šestnáct bajtů pokryje obojí
// i s rezervou, protože se hlídaný let zadává ručně.
constexpr size_t CLOCK_PLANE_CALLSIGN_LENGTH = 16;
// Nad tuhle výšku už nic nelétá, takže horní mez filtru znamená "vypnuto".
constexpr uint16_t CLOCK_PLANE_ALTITUDE_CEILING_FT = 60000;

// Popisek pod ikonou letadla na mapě. Nula je název typu, takže ho dostane i
// záznam, jehož nové pole přišlo vynulované.
enum ClockPlaneMapLabel : uint8_t {
  // "CESSNA 152" - typ vypsaný slovy, bez něj zkratka typu.
  CLOCK_PLANE_MAP_LABEL_TYPE_NAME = 0,
  // "OKSCT", "ROT225P" - volací značka, bez ní ICAO adresa.
  CLOCK_PLANE_MAP_LABEL_CALLSIGN = 1,
};

// Obrazovka s agendou z kalendáře. Hodiny do Googlu nechodí: čtou malý JSON
// z vlastního serveru, který kalendáře přečte, sloučí a předžvýká - viz
// infra/agenda/. Proto tu není ani token, ani ID kalendáře, jen adresa.
struct ClockAgendaConfig {
  bool enabled = false;
  // Zapojení do automatické rotace, stejně jako u radaru, zpráv a předpovědi.
  bool automaticRotation = false;
  // Kolik událostí se vejde na displej. Server jich posílá víc, obrazovka si
  // vezme prvních tolik, kolik jich má nastaveno.
  uint8_t itemCount = 8;
  // Server agendu přepočítává po čtvrthodině, takže častější dotaz jen zbytečně
  // budí Wi-Fi a nic nového nepřinese.
  uint8_t refreshMinutes = 15;
  uint16_t displaySeconds = 20;
  char url[CLOCK_AGENDA_URL_LENGTH] = "";
};

// Výběr kalendářů agendy. Leží mimo ClockAgendaConfig ze stejného důvodu jako
// planesFeedUrl: ta je uprostřed záznamu a cokoli v ní by posunulo zbytek.
struct ClockAgendaCalendarsConfig {
  // Bit n = kalendář s indexem n na serveru se nezobrazí. Maska schovaných,
  // ne zobrazených, aby nula po migraci znamenala "všechny jako dosud" a nový
  // kalendář přidaný na serveru se objevil bez zásahu v hodinách.
  uint32_t hiddenMask = 0;
  // Heslo k soukromým kalendářům. Ověřuje ho server, hodiny ho jen posílají;
  // bez něj server soukromé kalendáře vynechá. Web ho nikdy nevrací a záloha
  // ho nese jen s tajemstvími.
  char privateKey[CLOCK_AGENDA_PRIVATE_KEY_LENGTH] = "";
};

// Obrazovka Škola: rozvrh a domácí úkoly jednoho dítěte. Hodiny se do Školy
// OnLine nepřihlašují - čtou hotové řádky z vlastního serveru (infra/school),
// který drží přihlášení a stahuje sám. Proto tu je jen adresa, žádné heslo do
// školního systému.
//
// Zarovnání na čtyři bajty je schválně: struktura se připojuje za záznam
// schématu 43, který končí koncovou výplní ClockConfig. Se zarovnáním na dva
// bajty by začala uvnitř té výplně a nejistý bajt by dopadl do jejích polí.
struct alignas(4) ClockSchoolConfig {
  bool enabled = false;
  bool automaticRotation = false;
  // Úkoly pod rozvrhem. Vypnuté dají celou obrazovku rozvrhu.
  bool showHomework = true;
  // Server se Školy OnLine ptá po třech hodinách, častější dotaz hodin nic
  // nového nepřinese.
  uint8_t refreshMinutes = 20;
  uint16_t displaySeconds = 20;
  char url[CLOCK_SCHOOL_URL_LENGTH] = "";
  // Od které hodiny ustoupí dnešní oběd zítřejšímu. Odpoledne už je dnešní
  // snědený a večer se balí taška na zítřek, takže má smysl ukázat zítřek
  // dřív než o půlnoci. Nula znamená nepřepínat; přepnutí o půlnoci by bylo
  // totéž, den se tam mění sám. Bajt leží v koncové výplni struktury, takže
  // záznam nemění velikost.
  uint8_t mealNextDayHour = 16;
};

static_assert(sizeof(ClockSchoolConfig) == 200,
              "The school block keeps the size it had in schema 44.");

// Obrazovka družic: obloha nad hodinami s družicemi a jejich dráhou. Polohu
// počítá vlastní server (infra/satellites) z drah CelesTraku, hodiny jen
// kreslí a mezi dotazy dráhu dopočítávají.
//
// Zarovnání na čtyři bajty staví strukturu přesně na konec záznamu schématu 44,
// který končí koncovou výplní ClockConfig.
struct alignas(4) ClockSatellitesConfig {
  bool enabled = false;
  bool automaticRotation = false;
  // Budoucí dráha na další dvě minuty jako slabá čára za družicí.
  bool showTracks = true;
  // Bity CLOCK_SATELLITE_GROUP_*. Starlink je ve výchozím stavu vypnutý: jeho
  // stovky teček by zakryly všechno ostatní.
  uint8_t groups = CLOCK_SATELLITE_GROUP_STATIONS | CLOCK_SATELLITE_GROUP_VISUAL |
                   CLOCK_SATELLITE_GROUP_WEATHER | CLOCK_SATELLITE_GROUP_SATGUS;
  // Pod touhle výškou se družice nekreslí. Deset stupňů schová to, co stejně
  // zakryjí domy a stromy.
  uint8_t minElevationDeg = 10;
  uint8_t refreshSeconds = 60;
  // Azimut, který je nahoře - stejně jako u radaru letadel.
  uint16_t topBearingDeg = 0;
  uint16_t displaySeconds = 20;
  char url[CLOCK_SATELLITES_URL_LENGTH] = "";
};

// Realtime blesky. Hodiny s LightningMaps nemluví samy: trvalé spojení drží
// vlastní server z infra/lightning a hodiny se ho jen ptají. Bez adresy proto
// funkce nejde zapnout.
struct ClockLightningConfig {
  bool enabled = false;
  // Údery na meteoradaru, obarvené podle stáří.
  bool radarOverlay = true;
  // Upozornění na ciferníku, když blýská v kruhu výstrahy.
  bool clockAlert = true;
  uint8_t alarmRadiusKm = 10;
  uint8_t alarmMinutes = 10;
  char url[CLOCK_LIGHTNING_URL_LENGTH] = "";
};

// Obrazovka se Sluncem a Měsícem. Počítá se na zařízení z polohy, takže nemá
// adresu ani interval stahování.
struct ClockSkyConfig {
  bool enabled = false;
  // Zapojení do automatické rotace, stejně jako u ostatních obrazovek.
  bool automaticRotation = false;
  uint16_t displaySeconds = 20;
};

struct ClockPlanesConfig {
  bool enabled = false;
  // Zapojení do automatické rotace, stejně jako u radaru, zpráv a předpovědi.
  bool automaticRotation = false;
  // Emergency squawky 7500/7600/7700 zvýrazní letadlo kroužkem a přeberou řádek
  // s počtem letadel. Ve výchozím stavu zapnuté - je to jediné, co obrazovka
  // hlásí sama od sebe.
  bool squawkAlert = true;
  // Letadla bez callsignu (TIS-B, MLAT, vojenské a soukromé stroje) se dají
  // schovat, protože o nich stejně není co ukázat.
  bool onlyWithCallsign = false;
  // Metry a km/h proti stopám a uzlům v detailu letadla.
  bool metricUnits = true;
  uint8_t rangeIndex = 1;
  // Nejkratší perioda dotazu. Větší dosahy si k ní přidají svoje minimum, aby
  // se z hodin nestal nezdvořilý uživatel API zdarma.
  uint8_t refreshSeconds = 5;
  // Azimut, který je nahoře na displeji - tedy směr, kterým se člověk dívá z
  // okna. Otáčí se projekce, ne displej.
  uint16_t topBearingDeg = 0;
  uint16_t displaySeconds = 20;
  // Výškový filtr ve stopách. Netýká se počtu letadel ani hlídaného letu, aby
  // nastavená výška nemohla schovat nouzový stav.
  uint16_t altitudeMinFt = 0;
  uint16_t altitudeMaxFt = CLOCK_PLANE_ALTITUDE_CEILING_FT;
  // Hlídaný let. Porovnává se s callsignem i s ICAO adresou, protože lidé
  // citují to, co zrovna mají.
  char watchCallsign[CLOCK_PLANE_CALLSIGN_LENGTH] = "";
};

// Plán obrazovek: okno od události do události, po které hodiny drží jednu
// obrazovku. Událost je pevný čas, nebo východ, západ, občanské svítání či
// soumrak s posunem v minutách. Okno může přes půlnoc (od soumraku do
// svítání). Pravidla se čtou shora, první platné vyhrává.
constexpr size_t CLOCK_SCREEN_SCHEDULE_COUNT = 4;

enum ClockScheduleEvent : uint8_t {
  // Hodnota je minuta dne 0-1439 místního času.
  CLOCK_SCHEDULE_TIME = 0,
  // Hodnota je posun od události v minutách, záporný dřív.
  CLOCK_SCHEDULE_SUNRISE = 1,
  CLOCK_SCHEDULE_SUNSET = 2,
  CLOCK_SCHEDULE_CIVIL_DAWN = 3,
  CLOCK_SCHEDULE_CIVIL_DUSK = 4,
  CLOCK_SCHEDULE_EVENT_COUNT = 5,
};

constexpr int16_t CLOCK_SCHEDULE_MAX_OFFSET_MINUTES = 180;
constexpr int16_t CLOCK_SCHEDULE_MINUTES_PER_DAY = 1440;

struct ClockScreenScheduleRule {
  // ClockOrderedScreen, nebo CLOCK_SCREEN_ORDER_UNUSED pro vypnuté pravidlo.
  uint8_t screen = CLOCK_SCREEN_ORDER_UNUSED;
  uint8_t startEvent = CLOCK_SCHEDULE_TIME;
  uint8_t endEvent = CLOCK_SCHEDULE_TIME;
  uint8_t reserved = 0;
  int16_t startValue = 0;
  int16_t endValue = 0;
};

struct ClockScreenScheduleConfig {
  // Obrazovka po startu hodin a po konci okna plánu.
  uint8_t startupScreen = CLOCK_SCREEN_CLOCK;
  uint8_t reserved[3] = {};
  ClockScreenScheduleRule rules[CLOCK_SCREEN_SCHEDULE_COUNT];
};

static_assert(sizeof(ClockScreenScheduleRule) == 8 &&
                  sizeof(ClockScreenScheduleConfig) == 36,
              "The screen schedule is part of the stored record.");

// Přepnutí na radar, když se blíží déšť. Předpověď počítá ČHMÚ a vozí ji
// vlastní server (infra/rain); hodiny z ní čtou odrazivost v dBZ na dnešek
// a na +10 až +60 minut a rozhodují se samy - stejně jako u blesků, kde server
// vozí údery a poplach vyhlašuje ciferník. Bez adresy proto funkce nejde
// zapnout.
//
// Zarovnání na čtyři bajty staví strukturu přesně na konec záznamu schématu
// 46, který končí plánem obrazovek bez koncové výplně.
struct alignas(4) ClockRainAlertConfig {
  bool enabled = false;
  // Jak daleko dopředu se kouká. ČHMÚ dál než hodinu nevidí.
  uint8_t horizonMinutes = 30;
  // Od jaké odrazivosti se to počítá za déšť. Spodek stupnice je většinou
  // odraz ve výšce, který na zem nedopadne, proto ne nejnižší pásmo.
  uint8_t minimumDbz = 28;
  // Jak dlouho radar po spuštění drží obrazovku.
  uint8_t holdMinutes = 10;
  // Nejkratší odstup dvou spuštění, aby jedna fronta nepřepínala pořád dokola.
  uint8_t cooldownMinutes = 30;
  // Jak často se server ptá. Krok publikace ČHMÚ je pět minut, častěji nemá
  // co nového říct.
  uint8_t refreshMinutes = 5;
  // Okolí polohy, ze kterého se bere nejsilnější odraz. Menší odpovídá na
  // "prší na mě", větší varuje dřív, ale častěji zbytečně.
  uint8_t radiusKm = 5;
  // V noci nepřepínat. Kdo spí, radar nepotřebuje.
  bool quietAtNight = false;
  char url[CLOCK_RAIN_URL_LENGTH] = "";
};

static_assert(sizeof(ClockRainAlertConfig) == 200,
              "The rain alert is part of the stored record.");

// Meze, ve kterých smí nastavení ležet. Stejné hodnoty hlídá web i normalizace.
constexpr uint8_t CLOCK_RAIN_HORIZON_MIN_MINUTES = 10;
constexpr uint8_t CLOCK_RAIN_HORIZON_MAX_MINUTES = 60;
constexpr uint8_t CLOCK_RAIN_DBZ_MIN = 4;
constexpr uint8_t CLOCK_RAIN_DBZ_MAX = 60;
constexpr uint8_t CLOCK_RAIN_HOLD_MIN_MINUTES = 1;
constexpr uint8_t CLOCK_RAIN_HOLD_MAX_MINUTES = 120;
constexpr uint8_t CLOCK_RAIN_COOLDOWN_MAX_MINUTES = 240;
constexpr uint8_t CLOCK_RAIN_REFRESH_MIN_MINUTES = 5;
constexpr uint8_t CLOCK_RAIN_REFRESH_MAX_MINUTES = 60;
constexpr uint8_t CLOCK_RAIN_RADIUS_MIN_KM = 1;
constexpr uint8_t CLOCK_RAIN_RADIUS_MAX_KM = 30;

// Výstrahy ČHMÚ pro ORP, ve které hodiny stojí. CAP soubor s výstrahami má dva
// megabajty, takže ho stahuje vlastní server (infra/warnings), převede polohu
// hodin na ORP a pošle jen výstrahy, které se jí týkají. Na meteoradaru se
// ukáže barevný řádek s tou nejvážnější; hodiny se na radar přepnou samy
// jen jednou pro každou novou výstrahu nastaveného stupně.
//
// Upozornění na déšť má 200 bajtů a zarovnání čtyři, takže výstrahy začínají
// přesně na konci záznamu schématu 49.
struct alignas(4) ClockWarningsConfig {
  bool enabled = false;
  // Od jakého stupně se výstraha na radaru ukáže: 2 žlutá, 3 oranžová,
  // 4 červená. Stejné číslo jako awareness_level v CAP.
  uint8_t minimumLevel = 2;
  // Od jakého stupně se hodiny samy přepnou na radar; 0 nepřepínat.
  uint8_t switchLevel = 3;
  // Jak dlouho radar po přepnutí drží obrazovku.
  uint8_t holdMinutes = 10;
  // Jak často se server ptá. ČHMÚ vydává výstrahy nejvýš po desítkách minut.
  uint8_t refreshMinutes = 10;
  // V noci nepřepínat; řádek na radaru se ukáže i tak.
  bool quietAtNight = false;
  uint8_t reserved[2] = {};
  char url[CLOCK_WARNINGS_URL_LENGTH] = "";
};

static_assert(sizeof(ClockWarningsConfig) == 200,
              "The weather warnings are part of the stored record.");

constexpr uint8_t CLOCK_WARNINGS_LEVEL_MIN = 2;
constexpr uint8_t CLOCK_WARNINGS_LEVEL_MAX = 4;
constexpr uint8_t CLOCK_WARNINGS_HOLD_MIN_MINUTES = 1;
constexpr uint8_t CLOCK_WARNINGS_HOLD_MAX_MINUTES = 120;
constexpr uint8_t CLOCK_WARNINGS_REFRESH_MIN_MINUTES = 5;
constexpr uint8_t CLOCK_WARNINGS_REFRESH_MAX_MINUTES = 60;

// Noční obloha: druhá stránka obrazovky družic, na kterou se přejde tažením
// prstu. Planety, Měsíc a hvězdy ve stejném kruhu jako družice, pod nimi
// nejbližší úkazy a nahoře index Kp. Data vozí týž server jako družice
// (infra/satellites, parametr view=sky), takže stránka potřebuje zapnuté
// družice a vlastní adresu nemá.
//
// Výstrahy mají 200 bajtů, takže obloha začíná na násobku čtyř.
struct alignas(4) ClockNightSkyConfig {
  bool enabled = false;
  // Přepnout na oblohu, když index Kp dosáhne prahu a je tma: polární záře
  // bývá od Kp 6 vidět nízko nad severním obzorem i ze střední Evropy.
  bool auroraAlert = true;
  uint8_t auroraKp = 6;
  // Jak dlouho obloha po přepnutí drží obrazovku.
  uint8_t holdMinutes = 10;
  // Nejkratší odstup dvou přepnutí. Geomagnetická bouře trvá hodiny, takže
  // bez prodlevy by hodiny na oblohu skákaly celou noc.
  uint8_t cooldownMinutes = 120;
  // Bez řádků úkazů pod oblohou. Nula znamená ukázat, takže záznamy uložené
  // před touhle volbou (rezerva byla nulová) je ukazují dál.
  bool hideEvents = false;
  uint8_t reserved[2] = {};
};

static_assert(sizeof(ClockNightSkyConfig) == 8,
              "The night sky is part of the stored record.");

constexpr uint8_t CLOCK_AURORA_KP_MIN = 5;
constexpr uint8_t CLOCK_AURORA_KP_MAX = 9;
constexpr uint8_t CLOCK_AURORA_HOLD_MIN_MINUTES = 1;
constexpr uint8_t CLOCK_AURORA_HOLD_MAX_MINUTES = 120;
constexpr uint8_t CLOCK_AURORA_COOLDOWN_MAX_MINUTES = 240;

// Upozornění na telefon. Hodiny samy nic nehlídají ani neposílají: hlídá
// vlastní server (majnr infra/alerts) podle nastavení celé domácnosti, které
// se mění na jeho webu, a posílá push přes ntfy. Hodiny znají jen adresu
// serveru a nastavení si z něj čtou (PushAlertsService).
//
// Do verze 2.3.1 posílaly hodiny serveru každé své nastavení. Ta pole
// (rain až lowHeightM) zůstávají kvůli tvaru uloženého záznamu a staršímu
// firmwaru, novější je nečte; enabled znamená "adresa je vyplněná".
//
// Noční obloha má osm bajtů, takže upozornění začínají na násobku čtyř.
struct alignas(4) ClockPushAlertsConfig {
  bool enabled = false;
  // Déšť do nastavené doby, z předpovědi ČHMÚ po deseti minutách.
  bool rain = true;
  uint8_t rainLeadMinutes = 20;
  uint8_t rainMinimumDbz = 28;
  uint8_t rainRadiusKm = 5;
  // Letadla v okruhu watchRadiusKm: vojenská a vzácné typy.
  bool military = true;
  bool rare = true;
  uint8_t watchRadiusKm = 30;
  // Nízký přelet: projde blíž než lowRadiusM a níž než lowHeightM nad zemí.
  bool low = true;
  // Nerušit od-do, celé hodiny místního času; stejné číslo znamená nikdy.
  uint8_t quietFromHour = 22;
  uint8_t quietToHour = 7;
  uint8_t reserved = 0;
  uint16_t lowRadiusM = 1500;
  uint16_t lowHeightM = 500;
  char url[CLOCK_PUSH_URL_LENGTH] = "";
};

static_assert(sizeof(ClockPushAlertsConfig) == 208,
              "The phone alerts are part of the stored record.");

// Meze, ve kterých smí nastavení ležet. Stejné hodnoty hlídá web, normalizace
// i server (infra/alerts/serve.py, parse_config).
constexpr uint8_t CLOCK_PUSH_RAIN_LEAD_MIN_MINUTES = 10;
constexpr uint8_t CLOCK_PUSH_RAIN_LEAD_MAX_MINUTES = 60;
constexpr uint8_t CLOCK_PUSH_WATCH_RADIUS_MIN_KM = 5;
constexpr uint8_t CLOCK_PUSH_WATCH_RADIUS_MAX_KM = 100;
constexpr uint16_t CLOCK_PUSH_LOW_RADIUS_MIN_M = 300;
constexpr uint16_t CLOCK_PUSH_LOW_RADIUS_MAX_M = 10000;
constexpr uint16_t CLOCK_PUSH_LOW_HEIGHT_MIN_M = 100;
constexpr uint16_t CLOCK_PUSH_LOW_HEIGHT_MAX_M = 3000;

// Přepnutí na radar kvůli počasí: blesky v okruhu výstrahy a co se děje po
// každém takovém přepnutí (déšť, výstraha ČHMÚ, blesky).
//
// Upozornění na telefon mají 208 bajtů, takže tohle začíná na násobku čtyř.
struct alignas(4) ClockRadarAlertsConfig {
  // Přepnout na radar, když v okruhu výstrahy blesků blýská. Po migraci
  // vypnuté: aktualizace sama od sebe obrazovky nepřepíná.
  bool lightningSwitch = false;
  uint8_t lightningHoldMinutes = 10;
  // Nejkratší odstup dvou přepnutí; bouřka nad hlavou by jinak přepínala
  // pokaždé, když se radar pustí.
  uint8_t lightningCooldownMinutes = 30;
  bool lightningQuietAtNight = false;
  // Po skončení držení se vrátit na obrazovku, ze které upozornění přeplo
  // (nebo na obrazovku plánu). Vypnuté: radar zůstane, dokud ho nevystřídá
  // střídání, plán nebo prst - jako dřív.
  bool returnToPrevious = true;
  // Držet radar i po nastavené době, dokud do tolika kilometrů prší nebo
  // podle předpovědi bude. 0 = nedržet. Potřebuje server srážek.
  uint8_t keepWhileRainKm = 100;
  uint8_t reserved[2] = {};
};

static_assert(sizeof(ClockRadarAlertsConfig) == 8,
              "The radar alerts are part of the stored record.");

constexpr uint8_t CLOCK_LIGHTNING_HOLD_MIN_MINUTES = 1;
constexpr uint8_t CLOCK_LIGHTNING_HOLD_MAX_MINUTES = 120;
constexpr uint8_t CLOCK_LIGHTNING_COOLDOWN_MAX_MINUTES = 240;
// Server srážek vrací široké okolí nejvýš do 150 km (infra/rain MAX_WIDE_KM).
constexpr uint8_t CLOCK_RADAR_KEEP_RAIN_MAX_KM = 150;

// Obrazovka Doprava: cesty do Prahy a do Benešova, D1 oběma směry
// a odjezdy. Všechno počítá server (toulky /api/doprava?for=hodiny) včetně
// promítnutí do pixelů displeje; hodiny jen stahují a kreslí.
//
// Adresa naměřené historie má 192 bajtů a končí záznam schématu 53 bez
// výplně, takže doprava začíná přesně na jeho konci.
struct alignas(4) ClockTrafficConfig {
  bool enabled = false;
  bool automaticRotation = false;
  uint16_t displaySeconds = 20;
  char url[CLOCK_TRAFFIC_URL_LENGTH] = "";
  // Rezerva pro další volby bez nového schématu; zatím nuly.
  uint8_t reserved[4] = {};
};

static_assert(sizeof(ClockTrafficConfig) == 200,
              "The traffic block is part of the stored record.");

// Obrazovka Ovládání: tlačítka pro vypínače a světla z Home Assistanta.
// Které entity to jsou, neurčují hodiny, ale štítek v HA (label, výchozí
// "hodiny"): hodiny si seznam stahují z /api/template, takže nové zařízení
// stačí označit v HA. Adresa a token jsou ty z připojení k HA.
constexpr size_t CLOCK_CONTROLS_LABEL_LENGTH = 32;

struct alignas(4) ClockControlsConfig {
  bool enabled = false;
  bool automaticRotation = false;
  uint16_t displaySeconds = 20;
  char label[CLOCK_CONTROLS_LABEL_LENGTH] = "hodiny";
  // Rezerva pro další volby bez nového schématu; zatím nuly.
  uint8_t reserved[28] = {};
};

static_assert(sizeof(ClockControlsConfig) == 64,
              "The controls block is part of the stored record.");

// Další volby radaru letadel. ClockPlanesConfig leží uprostřed záznamu a nedá
// se zvětšit, takže nové volby přibývají sem; rezerva je na další bez nového
// schématu.
struct alignas(4) ClockPlanesExtrasConfig {
  // Meteosondy z vlastního serveru (infra/planes s ?sondes=1). Bez vlastního
  // zdroje letadel nejsou odkud, takže volba pak nic nemění.
  bool showSondes = true;
  // Letadlo poblíž: přiblíží-li se letadlo k domovu, hodiny samy přepnou na
  // radar, otevřou jeho detail a po chvíli se vrátí (PlaneNearby.h). Uložené
  // záznamy tu mají nuly, takže je po aktualizaci vypnuté; nulové a jinak
  // neplatné hodnoty ostatních voleb srovná normalizeConfig na výchozí.
  bool nearbyEnabled = false;
  uint8_t nearbyRadiusKm = 5;
  uint8_t nearbyHoldSeconds = 15;
  // Přepínat i v nočním režimu. Uložené obráceně (false = v noci ticho), aby
  // nula ze staršího záznamu znamenala výchozí "v noci nepřepínat".
  bool nearbyAtNight = false;
  // Výhled z okna: výsek, ve kterém letadlo vyhraje i nad bližším a stačí mu
  // být do dohledu okna. Směr 0..7 po 45 stupních, 0 = sever.
  bool windowEnabled = false;
  uint8_t windowDirection = 0;
  uint8_t windowWidthDeg = 90;
  uint8_t windowRangeKm = 15;
  // Jak upozornění letadlo ukáže: PlaneNearbyAlertMode (0 hned detail,
  // 1 nejdřív mapa a pak detail, 2 jen mapa). Nula ze staršího záznamu je
  // dosavadní chování.
  uint8_t nearbyAlertMode = 0;
  // Rezerva pro další volby bez nového schématu; zatím nuly.
  uint8_t reserved[6] = {};
};

static_assert(sizeof(ClockPlanesExtrasConfig) == 16,
              "The aircraft extras block is part of the stored record.");

// Letadlo poblíž a výhled z okna (ClockPlanesExtrasConfig).
constexpr uint8_t CLOCK_PLANE_NEARBY_DEFAULT_RADIUS_KM = 5;
constexpr uint8_t CLOCK_PLANE_NEARBY_MIN_RADIUS_KM = 1;
constexpr uint8_t CLOCK_PLANE_NEARBY_MAX_RADIUS_KM = 50;
constexpr uint8_t CLOCK_PLANE_NEARBY_DEFAULT_HOLD_SECONDS = 15;
constexpr uint8_t CLOCK_PLANE_NEARBY_MIN_HOLD_SECONDS = 5;
constexpr uint8_t CLOCK_PLANE_NEARBY_MAX_HOLD_SECONDS = 120;
constexpr uint8_t CLOCK_PLANE_WINDOW_DIRECTION_COUNT = 8;
constexpr uint8_t CLOCK_PLANE_WINDOW_DEFAULT_WIDTH_DEG = 90;
constexpr uint8_t CLOCK_PLANE_WINDOW_MIN_WIDTH_DEG = 20;
constexpr uint8_t CLOCK_PLANE_WINDOW_MAX_WIDTH_DEG = 180;
constexpr uint8_t CLOCK_PLANE_WINDOW_DEFAULT_RANGE_KM = 15;
constexpr uint8_t CLOCK_PLANE_WINDOW_MIN_RANGE_KM = 1;
constexpr uint8_t CLOCK_PLANE_WINDOW_MAX_RANGE_KM = 50;
// Počet režimů ClockPlanesExtrasConfig::nearbyAlertMode (PlaneNearbyAlertMode).
constexpr uint8_t CLOCK_PLANE_NEARBY_ALERT_MODE_COUNT = 3;

// --- Schéma 58: další volby displeje ---------------------------------------
// Displej v noci úplně zhasne (ClockDisplayExtrasConfig). Blok leží na konci
// záznamu; rezerva je na další volby displeje bez nového schématu.
constexpr uint8_t CLOCK_NIGHT_WAKE_DEFAULT_SECONDS = 30;
constexpr uint8_t CLOCK_NIGHT_WAKE_MIN_SECONDS = 10;
constexpr uint8_t CLOCK_NIGHT_WAKE_MAX_SECONDS = 120;

struct alignas(4) ClockDisplayExtrasConfig {
  // V nočním režimu (automatickém i ručním) podsvícení úplně zhasne. Dotyk
  // ho rozsvítí na nightWakeSeconds a nic jiného neudělá; upozornění, které
  // přepíná obrazovky, ho rozsvítí na dobu svého držení. Vypnuté.
  bool nightDisplayOff = false;
  // Jak dlouho svítí po dotyku. Nula ze staršího záznamu i hodnota mimo meze
  // znamená výchozích 30 s (normalizeConfig).
  uint8_t nightWakeSeconds = CLOCK_NIGHT_WAKE_DEFAULT_SECONDS;
  // Rezerva pro další volby displeje bez nového schématu; zatím nuly.
  uint8_t reserved[14] = {};
};

static_assert(sizeof(ClockDisplayExtrasConfig) == 16,
              "The display extras block is part of the stored record.");
// --- konec schématu 58 ------------------------------------------------------

// ---- Schéma 59: ciferníky -------------------------------------------------
// Retro LCD (segmentový displej podle CooLajz/waveshare-hodiny) a prstenec
// předpovědi na 24 hodin kolem ciferníku. Blok leží celý na konci záznamu, aby
// šel při sloučení s jiným schématem jen přečíslovat.
//
// Zdroj hodnoty retro LCD: index slotu hodnot (0..CLOCK_VALUE_SLOT_COUNT-1,
// sloty 0-3 jsou čtyři hodnoty ciferníku), nebo ikona počasí.
constexpr uint8_t CLOCK_RETRO_SOURCE_WEATHER = 0xFE;
// Segmentový ukazatel bez zdroje se nekreslí.
constexpr uint8_t CLOCK_RETRO_SOURCE_NONE = 0xFF;
constexpr uint8_t CLOCK_RETRO_MAX_GHOST_PERCENT = 50;
constexpr uint8_t CLOCK_RETRO_DEFAULT_GHOST_PERCENT = 5;
constexpr uint8_t CLOCK_RETRO_MIN_DIGITS = 1;
constexpr uint8_t CLOCK_RETRO_MAX_DIGITS = 4;
constexpr uint8_t CLOCK_RETRO_MIN_SEGMENTS = 5;
constexpr uint8_t CLOCK_RETRO_MAX_SEGMENTS = 50;
constexpr uint8_t CLOCK_RETRO_DEFAULT_SEGMENTS = 10;
// 0-6: den/měsíc/rok v různém pořadí a s různým oddělovačem, 7-13 totéž bez
// úvodních nul (RetroLcdFormat.h).
constexpr uint8_t CLOCK_RETRO_DATE_FORMAT_COUNT = 14;
constexpr uint32_t CLOCK_RETRO_DEFAULT_BACKGROUND = 0xB7C1A5;
constexpr uint32_t CLOCK_RETRO_DEFAULT_FOREGROUND = 0x20261C;

struct ClockFacesConfig {
  uint32_t retroBackgroundColor = CLOCK_RETRO_DEFAULT_BACKGROUND;
  uint32_t retroForegroundColor = CLOCK_RETRO_DEFAULT_FOREGROUND;
  // Rozsah segmentového ukazatele v jednotkách jeho hodnoty.
  float retroBarMin = 0.0f;
  float retroBarMax = 100.0f;
  // Neaktivní ("duchové") segmenty, 0-50 % barvy segmentu.
  uint8_t retroGhostPercent = CLOCK_RETRO_DEFAULT_GHOST_PERCENT;
  uint8_t retroLeftSource = 0;
  uint8_t retroRightSource = 1;
  uint8_t retroBarSource = CLOCK_RETRO_SOURCE_NONE;
  // Počet míst před desetinnou čárkou; desetinná místa bere ze slotu.
  uint8_t retroLeftDigits = 2;
  uint8_t retroRightDigits = 2;
  uint8_t retroBarSegments = CLOCK_RETRO_DEFAULT_SEGMENTS;
  uint8_t retroDateFormat = 0;
  // Den v týdnu na pevných pozicích (jako skutečný LCD), jinak na střed.
  bool retroFixedWeekday = false;
  bool retroSeconds = true;
  // Prstenec předpovědi kolem ciferníku (na 7" pás pod hodinami).
  bool forecastFanEnabled = false;
  // 12 = každá hodina na své pozici ciferníku (sedí s hodinovou ručičkou),
  // 24 = celý den dokola, půlnoc nahoře.
  uint8_t forecastFanHours = 12;
  // Rezerva pro další volby ciferníků bez nového schématu; zatím nuly.
  uint8_t reserved[8] = {};
};

static_assert(sizeof(ClockFacesConfig) == 36,
              "The clock faces block is part of the stored record.");

// ---- Schéma 60: novinky z rodokmenu ----------------------------------------
constexpr size_t CLOCK_FAMILY_NEWS_URL_LENGTH = 192;
// Bit 0 = první strom serveru, bit 1 = druhý.
constexpr uint8_t CLOCK_FAMILY_NEWS_ALL_TREES = 0x03;
// Kdy se obrazovka sama otevře: brzy po příchodu novinky, nebo jednou denně.
constexpr uint8_t CLOCK_FAMILY_NEWS_OPEN_SOON = 0;
constexpr uint8_t CLOCK_FAMILY_NEWS_OPEN_DAILY = 1;
constexpr uint8_t CLOCK_FAMILY_NEWS_MAX_INTERVAL_HOURS = 24;
constexpr uint16_t CLOCK_FAMILY_NEWS_MIN_HOLD_SECONDS = 10;
constexpr uint16_t CLOCK_FAMILY_NEWS_MAX_HOLD_SECONDS = 3600;

struct alignas(4) ClockFamilyNewsConfig {
  bool enabled = false;
  bool automaticRotation = false;
  uint16_t displaySeconds = 20;
  // Adresa nese heslo stejně jako adresa dopravy.
  char url[CLOCK_FAMILY_NEWS_URL_LENGTH] = "";
  uint8_t trees = CLOCK_FAMILY_NEWS_ALL_TREES;
  // Otevřít samo, když přijde něco nového; zavře se samo nebo tlačítkem OK.
  bool autoOpen = true;
  uint8_t openMode = CLOCK_FAMILY_NEWS_OPEN_SOON;
  // Nejmenší odstup dvou otevření u OPEN_SOON; víc novinek otevře jednou.
  uint8_t minIntervalHours = 3;
  // Minuta dne u OPEN_DAILY.
  uint16_t dailyMinute = 18 * 60;
  uint16_t holdSeconds = 60;
  bool quietAtNight = true;
  // Zprávy, že se nic nenašlo, jen vypsat a kvůli nim neotevírat.
  bool importantOnly = true;
  uint8_t reserved[6] = {};
};

static_assert(sizeof(ClockFamilyNewsConfig) == 212,
              "The family news block is part of the stored record.");
// --- konec schématu 60 -------------------------------------------------------

struct ClockConfig {
  uint32_t schemaVersion = CLOCK_CONFIG_SCHEMA_VERSION;
  char homeAssistantUrl[CLOCK_HA_URL_LENGTH] = "";
  char homeAssistantToken[CLOCK_HA_TOKEN_LENGTH] = "";
  char weatherEntityId[CLOCK_ENTITY_ID_LENGTH] = "";
  char sunEntityId[CLOCK_ENTITY_ID_LENGTH] = "sun.sun";
  ClockSideConfig leftSide;
  ClockSideConfig rightSide;
  ClockMetricConfig metricA;
  ClockMetricConfig metricB;
  ClockMetricColorScale metricAColorScale;
  ClockMetricColorScale metricBColorScale;
  uint32_t timeColor = 0xF6F6F6;
  uint32_t dateColor = 0xB5B5B5;
  uint32_t leftWeatherIconColor = 0xFFFFFF;
  uint32_t rightWeatherIconColor = 0xFFFFFF;
  bool animatedWeatherIcons = true;
  uint8_t weatherIconStyle = CLOCK_WEATHER_ICON_STYLE_MONOCHROME;
  uint8_t dayBrightness = 35;
  uint8_t nightBrightness = 10;
  bool automaticDayNight = false;
  int8_t sunsetOffsetMinutes = 0;
  bool automaticFirmwareUpdate = false;
  bool secondRingEnabled = true;
  uint8_t secondEffect = CLOCK_SECOND_EFFECT_DOTS;
  int8_t sunriseOffsetMinutes = 0;
  uint32_t secondRingBackgroundColor = 0xFFFFFF;
  uint8_t secondRingBackgroundBrightness = 0;
  uint8_t secondRingBackgroundDotSize = 3;
  uint8_t secondDotSize = 3;
  uint32_t secondDotColor = 0xFFFFFF;
  uint8_t secondDotBrightness = 175;
  char dayNightLightEntityId[CLOCK_ENTITY_ID_LENGTH] = "";
  uint8_t nightVisualMode = CLOCK_NIGHT_VISUAL_RED;
  uint8_t timeFont = CLOCK_TIME_FONT_BARLOW;
  uint8_t dataSource = CLOCK_DATA_SOURCE_OPEN_METEO;
  char openMeteoCity[CLOCK_OPEN_METEO_CITY_LENGTH] = "Ondřejov · Praha-východ · Středočeský kraj · Česko";
  float openMeteoLatitude = 49.90461f;
  float openMeteoLongitude = 14.7842f;
  ClockOpenMeteoSlotConfig openMeteoSlots[4];
  uint8_t timeColonEffect = CLOCK_TIME_COLON_STEADY;
  bool showLeadingHourZero = true;
  uint8_t dateFormat = CLOCK_DATE_FORMAT_WEEKDAY_DAY_MONTH;
  uint16_t radarRadiusKm = 0;
  uint8_t radarFrameCount = 6;
  bool automaticRadarRotation = false;
  uint16_t clockDisplaySeconds = 120;
  uint16_t radarDisplaySeconds = 20;
  uint8_t radarMapOpacity = 100;
  uint8_t radarPauseSeconds = 5;
  uint8_t language = CLOCK_LANGUAGE_UNSET;
  uint8_t openMeteoCountry = CLOCK_LOCATION_COUNTRY_CZECHIA;
  char tmepExportKey[CLOCK_TMEP_EXPORT_KEY_LENGTH] = "";
  char tmepExportId[CLOCK_TMEP_EXPORT_ID_LENGTH] = "";
  ClockTmepSlotConfig tmepSlots[4];
  ClockSideValueConfig leftValue;
  ClockSideValueConfig rightValue;
  ClockMetricColorScale leftValueColorScale;
  ClockMetricColorScale rightValueColorScale;
  ClockValueSlotConfig slots[CLOCK_VALUE_GRID_SLOT_COUNT];
  ClockRssConfig rss;
  // Devátý slot leží až za rss, aby schéma 30 zůstalo přesnou předponou
  // schématu 31 a migrace zůstala prostým zkopírováním bajtů. Zbytek firmwaru
  // ho vidí jako index 8 přes clockConfigValueSlot().
  ClockValueSlotConfig bottomSlot;
  // Pole schématu 32 leží až za bottomSlot, aby schéma 31 zůstalo přesnou
  // předponou a migrace byla opět jen zkopírováním bajtů.
  uint8_t radarSource = CLOCK_RADAR_SOURCE_CHMI;
  bool radarLegend = true;
  // Pole schématu 33 leží až za radarLegend, aby schéma 32 zůstalo přesnou
  // předponou a migrace byla opět jen zkopírováním bajtů.
  bool radarStatusLine = true;
  // Venkovní teplota do stavového řádku radaru. Open-Meteo si ji vezme
  // z odpovědi, kterou stahuje tak jako tak; s Home Assistantem se musí říct,
  // která entita ji nese.
  char radarStatusTemperatureEntityId[CLOCK_ENTITY_ID_LENGTH] = "";
  // Pole schématu 34 leží až za radarStatusTemperatureEntityId, aby schéma 33
  // zůstalo přesnou předponou a migrace byla opět jen zkopírováním bajtů.
  ClockForecastConfig forecast;
  // Pole schématu 35 leží až za předpovědí, aby schéma 34 zůstalo přesnou
  // předponou a migrace byla opět jen zkopírováním bajtů.
  ClockPlanesConfig planes;
  // Pole schématu 36 leží až za radarem letadel, aby schéma 35 zůstalo přesnou
  // předponou a migrace byla opět jen zkopírováním bajtů. Drží pořadí, ve
  // kterém se obrazovky střídají - prvních CLOCK_SCREEN_ORDER_COUNT hodnot jsou
  // ClockOrderedScreen, každá právě jednou, zbytek je CLOCK_SCREEN_ORDER_UNUSED.
  //
  // Schéma 37 pole rozšířilo z pěti bajtů na osm. Roste jen na konci, takže
  // prvních pět bajtů staršího záznamu dopadne přesně tam, kam patří.
  // Pokračuje v screenOrderTail na konci záznamu; číst obojí jako celek.
  uint8_t screenOrder[CLOCK_SCREEN_ORDER_HEAD_CAPACITY] = {
      CLOCK_SCREEN_CLOCK,  CLOCK_SCREEN_RADAR,
      CLOCK_SCREEN_RSS,    CLOCK_SCREEN_FORECAST,
      CLOCK_SCREEN_PLANES, CLOCK_SCREEN_AGENDA,
      CLOCK_SCREEN_SKY,    CLOCK_SCREEN_SCHOOL};
  // Pole schématu 37 leží až za pořadím obrazovek, aby schéma 36 zůstalo
  // přesnou předponou.
  ClockAgendaConfig agenda;
  // Pole schématu 38 leží až za agendou, aby schéma 37 zůstalo přesnou
  // předponou. Patří k radaru letadel, jenže do ClockPlanesConfig se přidat
  // nedá: ta leží uprostřed záznamu a cokoli v ní by posunulo všechno za sebou,
  // takže by uložená konfigurace po povýšení firmwaru přestala sedět.
  //
  // Prázdná adresa znamená "ptej se adsb.fi přímo", tedy chování bez serveru.
  // Vyplněná ukazuje na vlastní zdroj z infra/planes, který tutéž odpověď
  // ořeže na to, co firmware opravdu čte.
  char planesFeedUrl[CLOCK_PLANES_FEED_URL_LENGTH] = "";
  // Appended after the complete schema 38 prefix; disabled on upgrade.
  ClockValueSlotConfig secondPageSlots[CLOCK_VALUE_PAGE_SLOT_COUNT];
  // Pole schématu 40 leží až za druhou stránkou hodnot, aby schéma 39 zůstalo
  // přesnou předponou. Patří k radaru letadel, ale do ClockPlanesConfig se ze
  // stejného důvodu jako planesFeedUrl přidat nedá. Drží ClockPlaneMapLabel.
  uint8_t planesMapLabel = CLOCK_PLANE_MAP_LABEL_TYPE_NAME;
  // Pole schématu 41. Struktura je zarovnaná na čtyři bajty, takže začíná
  // přesně za koncovou výplní schématu 40 a žádný nejistý bajt výplně na ni
  // nedopadne.
  ClockAgendaCalendarsConfig agendaCalendars;
  // Pole schématu 42. Výběr kalendářů je zarovnaný na čtyři bajty a jeho
  // velikost je jejich násobkem, takže blesky začínají přesně na konci
  // uloženého záznamu schématu 41.
  ClockLightningConfig lightning;
  ClockSkyConfig sky;
  // Pole schématu 43. Srážková vrstva meteoradaru; bez ní radar nic nestahuje
  // a ukazuje jen mapu, případně s blesky. Leží v koncové výplni schématu 42,
  // takže migrace ho po zkopírování bajtů musí nastavit sama.
  bool radarPrecipitation = true;
  // Pole schématu 44. Zarovnání na čtyři bajty ji staví přesně na konec
  // uloženého záznamu schématu 43.
  ClockSchoolConfig school;
  // Pole schématu 45. Družice začínají přesně na konci záznamu schématu 44.
  ClockSatellitesConfig satellites;
  // Pozice 8 až 15 pořadí obrazovek. Výchozí stav je prázdný i u nové
  // konfigurace: družice na konec cyklu doplní normalizace, stejně jako každou
  // obrazovku, která ve starším záznamu chybí. Kdyby tu družice stály předem,
  // předběhly by u záznamu schématu 36 agendu, Slunce i školu.
  uint8_t screenOrderTail[CLOCK_SCREEN_ORDER_TAIL_CAPACITY] = {
      CLOCK_SCREEN_ORDER_UNUSED, CLOCK_SCREEN_ORDER_UNUSED,
      CLOCK_SCREEN_ORDER_UNUSED, CLOCK_SCREEN_ORDER_UNUSED,
      CLOCK_SCREEN_ORDER_UNUSED, CLOCK_SCREEN_ORDER_UNUSED,
      CLOCK_SCREEN_ORDER_UNUSED, CLOCK_SCREEN_ORDER_UNUSED};
  // Pole schématu 46. Blok pořadí má osm bajtů a končil záznam bez výplně,
  // takže výchozí obrazovka a plán začínají přesně na jeho konci.
  ClockScreenScheduleConfig screenSchedule;
  // Pole schématu 47. Plán obrazovek má 36 bajtů, tedy násobek čtyř, takže
  // upozornění na déšť začíná přesně na konci záznamu schématu 46.
  ClockRainAlertConfig rainAlert;
  // Pole schématu 50. Obě struktury mají velikost i zarovnání po čtyřech, takže
  // leží přesně za koncem záznamu schématu 49 a za nimi žádná výplň není.
  ClockWarningsConfig warnings;
  ClockNightSkyConfig nightSky;
  // Pole schématu 51. Noční obloha končí na násobku čtyř, takže upozornění na
  // telefon začínají přesně na konci záznamu schématu 50.
  ClockPushAlertsConfig pushAlerts;
  // Pole schématu 52; upozornění na telefon končí na násobku čtyř.
  ClockRadarAlertsConfig radarAlerts;
  // Pole schématu 53. Adresa naměřených 24 hodin pro obrazovku předpovědi;
  // vybírá i čidla ("?temp=pracovna&wind=obyvak..."). Prázdná = jen model.
  char historyUrl[CLOCK_HISTORY_URL_LENGTH] = "";
  // Pole schématu 54. Obrazovka Doprava; vypnutá bez adresy.
  ClockTrafficConfig traffic;
  // Pole schématu 55. Entita baterie ke každému slotu HODNOT; prázdná = slot
  // baterii nehlídá. Leží mimo ClockValueSlotConfig, protože ten má pevných
  // 292 bajtů (schéma 29) a starší záznamy by se jinak nedaly jen zkopírovat.
  char slotBatteryEntityIds[CLOCK_VALUE_SLOT_COUNT][CLOCK_ENTITY_ID_LENGTH] = {};
  // Pole schématu 56. Obrazovka Ovládání; vypnutá.
  ClockControlsConfig controls;
  // Pole schématu 57. Další volby radaru letadel; Ovládání končí na násobku
  // čtyř, takže začínají přesně na konci záznamu schématu 56.
  ClockPlanesExtrasConfig planesExtras;
  // Pole schématu 58. Další volby displeje (zhasnutí v noci); další volby
  // letadel končí na násobku čtyř, takže začínají přesně na konci záznamu
  // schématu 57.
  ClockDisplayExtrasConfig displayExtras;
  // Schéma 59.
  ClockFacesConfig faces;
  // Schéma 60.
  ClockFamilyNewsConfig familyNews;
};

static_assert(offsetof(ClockConfig, language) == 2106 &&
                  offsetof(ClockConfig, openMeteoCountry) == 2107 &&
                  offsetof(ClockConfig, tmepExportKey) == 2108 &&
                  offsetof(ClockConfig, leftValue) == 2452 &&
                  sizeof(ClockTmepSlotConfig) == 50 &&
                  sizeof(ClockSideValueConfig) == 34,
              "Schema 28 must preserve the complete schema 27 prefix.");

static_assert(offsetof(ClockConfig, slots) == 2688 &&
                  sizeof(ClockValueSlotConfig) == 292,
              "Schema 29 must preserve the complete schema 28 prefix.");

static_assert(offsetof(ClockConfig, rss) == 5024 &&
                  sizeof(ClockRssConfig) == 198,
              "Schema 30 must preserve the complete schema 29 prefix.");

static_assert(offsetof(ClockConfig, bottomSlot) == 5224,
              "Schema 31 must preserve the complete schema 30 prefix.");

static_assert(offsetof(ClockConfig, radarSource) == 5516,
              "Schema 32 must preserve the complete schema 31 prefix.");

static_assert(offsetof(ClockConfig, radarStatusLine) == 5518,
              "Schema 33 must preserve the complete schema 32 prefix.");

static_assert(offsetof(ClockConfig, forecast) == 5648 &&
                  sizeof(ClockForecastConfig) == 8,
              "Schema 34 must preserve the complete schema 33 prefix.");

static_assert(offsetof(ClockConfig, planes) == 5656 &&
                  sizeof(ClockPlanesConfig) == 32,
              "Schema 35 must preserve the complete schema 34 prefix.");

static_assert(offsetof(ClockConfig, screenOrder) == 5688,
              "Schema 36 must preserve the complete schema 35 prefix.");

// Uložený záznam nese ClockConfig i s koncovým zarovnáním, ne jen po poslední
// pole. Schéma 36 končilo pěti bajty pořadí na offsetu 5688, tedy 5693 bajty
// dat, které zarovnání dorovnalo na 5696 - přesně tam, kde v schématu 37 začíná
// agenda. Migrace je proto pořád jen zkopírování bajtů.
//
// Ty tři bajty výplně dopadnou na screenOrder[5..7]. Co v nich leželo, není
// zaručené, ale nevadí to: normalizace zahodí hodnoty mimo rozsah i zdvojené,
// takže agenda skončí na konci cyklu, ne uprostřed něj.
constexpr size_t CLOCK_CONFIG_SCHEMA_36_SIZE = offsetof(ClockConfig, agenda);

static_assert(CLOCK_CONFIG_SCHEMA_36_SIZE == 5696 &&
                  offsetof(ClockConfig, screenOrder) +
                          CLOCK_SCREEN_ORDER_HEAD_CAPACITY ==
                      CLOCK_CONFIG_SCHEMA_36_SIZE,
              "Schema 37 must preserve the complete schema 36 prefix.");

// Schéma 37 končilo agendou a její poslední pole je char[192], tedy zarovnání
// jedna. Uložený záznam přesto nese celou strukturu i s koncovou výplní, kterou
// si ClockConfig vynucuje svým čtyřbajtovým zarovnáním: dva bajty za agendou.
// Offset adresy letadel proto velikosti schématu 37 NEODPOVÍDÁ - u schématu 36
// odpovídal jen náhodou, protože po něm následovala struktura zarovnaná na dva
// bajty. Kdyby se tady vzal offset, uložený záznam by měl o dva bajty víc, než
// kolik by migrace čekala, a nenačetl by se vůbec.
constexpr size_t CLOCK_CONFIG_SCHEMA_37_SIZE =
    (offsetof(ClockConfig, planesFeedUrl) + alignof(ClockConfig) - 1) /
    alignof(ClockConfig) * alignof(ClockConfig);

static_assert(CLOCK_CONFIG_SCHEMA_37_SIZE == 5896 &&
                  offsetof(ClockConfig, agenda) + sizeof(ClockAgendaConfig) ==
                      5894,
              "Schema 38 must preserve the complete schema 37 prefix.");

// Schéma 39 končilo polem slotů, které jsou zarovnané na čtyři bajty stejně
// jako celá ClockConfig, takže za nimi žádná koncová výplň nebyla a velikost
// schématu 39 je přesně offset popisku letadel.
static_assert(offsetof(ClockConfig, planesMapLabel) ==
                      offsetof(ClockConfig, secondPageSlots) +
                          sizeof(ClockValueSlotConfig) *
                              CLOCK_VALUE_PAGE_SLOT_COUNT &&
                  offsetof(ClockConfig, planesMapLabel) % alignof(ClockConfig) ==
                      0,
              "Schema 40 must preserve the complete schema 39 prefix.");

// Schéma 40 končilo jediným bajtem popisku letadel, který ClockConfig dorovnala
// na čtyři bajty. Výběr kalendářů je zarovnaný stejně, takže začíná přesně na
// konci uloženého záznamu schématu 40.
constexpr size_t CLOCK_CONFIG_SCHEMA_40_SIZE = offsetof(ClockConfig, agendaCalendars);

static_assert(CLOCK_CONFIG_SCHEMA_40_SIZE == 8720 &&
                  alignof(ClockAgendaCalendarsConfig) == alignof(ClockConfig),
              "Schema 41 must preserve the complete schema 40 prefix.");

constexpr size_t CLOCK_CONFIG_SCHEMA_41_SIZE = offsetof(ClockConfig, lightning);

static_assert(CLOCK_CONFIG_SCHEMA_41_SIZE ==
                      CLOCK_CONFIG_SCHEMA_40_SIZE +
                          sizeof(ClockAgendaCalendarsConfig) &&
                  CLOCK_CONFIG_SCHEMA_41_SIZE % alignof(ClockConfig) == 0,
              "Schema 42 must preserve the complete schema 41 prefix.");

// Schéma 42 končilo obrazovkou Slunce a Měsíce a dorovnáním na čtyři bajty.
constexpr size_t CLOCK_CONFIG_SCHEMA_42_SIZE =
    (offsetof(ClockConfig, radarPrecipitation) + alignof(ClockConfig) - 1) /
    alignof(ClockConfig) * alignof(ClockConfig);

// Schéma 43 mělo stejnou velikost jako 42: končilo vypínačem srážek a výplní.
constexpr size_t CLOCK_CONFIG_SCHEMA_43_SIZE = offsetof(ClockConfig, school);

static_assert(CLOCK_CONFIG_SCHEMA_43_SIZE == CLOCK_CONFIG_SCHEMA_42_SIZE &&
                  CLOCK_CONFIG_SCHEMA_43_SIZE % alignof(ClockConfig) == 0,
              "Schema 44 must preserve the complete schema 43 prefix.");

// Schéma 44 končilo školou, jejíž velikost je násobkem čtyř, takže za ní žádná
// koncová výplň nebyla.
constexpr size_t CLOCK_CONFIG_SCHEMA_44_SIZE = offsetof(ClockConfig, satellites);

static_assert(CLOCK_CONFIG_SCHEMA_44_SIZE ==
                      offsetof(ClockConfig, school) + sizeof(ClockSchoolConfig) &&
                  CLOCK_CONFIG_SCHEMA_44_SIZE % alignof(ClockConfig) == 0 &&
                  offsetof(ClockConfig, screenOrderTail) ==
                      offsetof(ClockConfig, satellites) +
                          sizeof(ClockSatellitesConfig) &&
                  offsetof(ClockConfig, screenOrderTail) +
                          CLOCK_SCREEN_ORDER_TAIL_CAPACITY ==
                      offsetof(ClockConfig, screenSchedule),
              "Schema 45 must preserve the complete schema 44 prefix.");

// Schéma 45 končilo druhým blokem pořadí obrazovek, bez koncové výplně.
constexpr size_t CLOCK_CONFIG_SCHEMA_45_SIZE =
    offsetof(ClockConfig, screenSchedule);

static_assert(CLOCK_CONFIG_SCHEMA_45_SIZE % alignof(ClockConfig) == 0 &&
                  CLOCK_CONFIG_SCHEMA_45_SIZE +
                          sizeof(ClockScreenScheduleConfig) ==
                      offsetof(ClockConfig, rainAlert),
              "Schema 46 must preserve the complete schema 45 prefix.");

// Schéma 46 končilo plánem obrazovek. Ten má 36 bajtů a zarovnání dvě, ale
// leží na násobku čtyř a jeho velikost je násobkem čtyř taky, takže za ním
// žádná koncová výplň nebyla.
constexpr size_t CLOCK_CONFIG_SCHEMA_46_SIZE = offsetof(ClockConfig, rainAlert);

static_assert(CLOCK_CONFIG_SCHEMA_46_SIZE % alignof(ClockConfig) == 0 &&
                  CLOCK_CONFIG_SCHEMA_46_SIZE +
                          sizeof(ClockRainAlertConfig) ==
                      offsetof(ClockConfig, warnings),
              "Schema 47 must preserve the complete schema 46 prefix.");

// Schémata 47 až 49 končila upozorněním na déšť; mají stejnou velikost a liší
// se jen obsahem dvou bajtů (viz CLOCK_CONFIG_SCHEMA_VERSION).
constexpr size_t CLOCK_CONFIG_SCHEMA_49_SIZE = offsetof(ClockConfig, warnings);

static_assert(CLOCK_CONFIG_SCHEMA_49_SIZE % alignof(ClockConfig) == 0 &&
                  CLOCK_CONFIG_SCHEMA_49_SIZE + sizeof(ClockWarningsConfig) +
                          sizeof(ClockNightSkyConfig) ==
                      offsetof(ClockConfig, pushAlerts),
              "Schema 50 must preserve the complete schema 49 prefix.");

// Schéma 50 končilo noční oblohou: osm bajtů, zarovnání čtyři, bez výplně.
constexpr size_t CLOCK_CONFIG_SCHEMA_50_SIZE = offsetof(ClockConfig, pushAlerts);

static_assert(CLOCK_CONFIG_SCHEMA_50_SIZE % alignof(ClockConfig) == 0 &&
                  CLOCK_CONFIG_SCHEMA_50_SIZE + sizeof(ClockPushAlertsConfig) ==
                      offsetof(ClockConfig, radarAlerts),
              "Schema 51 must preserve the complete schema 50 prefix.");

// Schéma 51 končilo upozorněními na telefon: 208 bajtů, bez výplně.
constexpr size_t CLOCK_CONFIG_SCHEMA_51_SIZE = offsetof(ClockConfig, radarAlerts);

static_assert(CLOCK_CONFIG_SCHEMA_51_SIZE % alignof(ClockConfig) == 0 &&
                  CLOCK_CONFIG_SCHEMA_51_SIZE + sizeof(ClockRadarAlertsConfig) ==
                      offsetof(ClockConfig, historyUrl),
              "Schema 52 must preserve the complete schema 51 prefix.");

// Schéma 52 končilo přepnutím na radar: 8 bajtů, bez výplně.
constexpr size_t CLOCK_CONFIG_SCHEMA_52_SIZE = offsetof(ClockConfig, historyUrl);

static_assert(CLOCK_CONFIG_SCHEMA_52_SIZE % alignof(ClockConfig) == 0 &&
                  CLOCK_CONFIG_SCHEMA_52_SIZE + CLOCK_HISTORY_URL_LENGTH ==
                      offsetof(ClockConfig, traffic),
              "Schema 53 must preserve the complete schema 52 prefix.");

// Schéma 53 končilo adresou historie: 192 bajtů, bez výplně.
constexpr size_t CLOCK_CONFIG_SCHEMA_53_SIZE = offsetof(ClockConfig, traffic);

static_assert(CLOCK_CONFIG_SCHEMA_53_SIZE % alignof(ClockConfig) == 0 &&
                  CLOCK_CONFIG_SCHEMA_53_SIZE + sizeof(ClockTrafficConfig) ==
                      offsetof(ClockConfig, slotBatteryEntityIds),
              "Schema 54 must preserve the complete schema 53 prefix.");

// Schéma 54 končilo dopravou, bez výplně.
constexpr size_t CLOCK_CONFIG_SCHEMA_54_SIZE =
    offsetof(ClockConfig, slotBatteryEntityIds);

static_assert(CLOCK_CONFIG_SCHEMA_54_SIZE % alignof(ClockConfig) == 0 &&
                  CLOCK_CONFIG_SCHEMA_54_SIZE +
                          CLOCK_VALUE_SLOT_COUNT * CLOCK_ENTITY_ID_LENGTH ==
                      offsetof(ClockConfig, controls),
              "Schema 55 must preserve the complete schema 54 prefix.");

// Schéma 55 končilo entitami baterií, bez výplně.
constexpr size_t CLOCK_CONFIG_SCHEMA_55_SIZE = offsetof(ClockConfig, controls);

static_assert(CLOCK_CONFIG_SCHEMA_55_SIZE % alignof(ClockConfig) == 0 &&
                  CLOCK_CONFIG_SCHEMA_55_SIZE + sizeof(ClockControlsConfig) ==
                      offsetof(ClockConfig, planesExtras),
              "Schema 56 must preserve the complete schema 55 prefix.");

// Schéma 56 končilo Ovládáním, bez výplně.
constexpr size_t CLOCK_CONFIG_SCHEMA_56_SIZE = offsetof(ClockConfig, planesExtras);

static_assert(CLOCK_CONFIG_SCHEMA_56_SIZE % alignof(ClockConfig) == 0 &&
                  CLOCK_CONFIG_SCHEMA_56_SIZE + sizeof(ClockPlanesExtrasConfig) ==
                      offsetof(ClockConfig, displayExtras),
              "Schema 57 must preserve the complete schema 56 prefix.");

// Schéma 57 končilo dalšími volbami letadel, bez výplně.
constexpr size_t CLOCK_CONFIG_SCHEMA_57_SIZE =
    offsetof(ClockConfig, displayExtras);

static_assert(CLOCK_CONFIG_SCHEMA_57_SIZE % alignof(ClockConfig) == 0 &&
                  CLOCK_CONFIG_SCHEMA_57_SIZE +
                          sizeof(ClockDisplayExtrasConfig) ==
                      offsetof(ClockConfig, faces),
              "Schema 58 must preserve the complete schema 57 prefix.");

// Schéma 58 končilo dalšími volbami displeje, bez výplně.
constexpr size_t CLOCK_CONFIG_SCHEMA_58_SIZE = offsetof(ClockConfig, faces);

static_assert(CLOCK_CONFIG_SCHEMA_58_SIZE % alignof(ClockConfig) == 0 &&
                  CLOCK_CONFIG_SCHEMA_58_SIZE + sizeof(ClockFacesConfig) ==
                      offsetof(ClockConfig, familyNews),
              "Schema 59 must preserve the complete schema 58 prefix.");

// Schéma 59 končilo ciferníky, bez výplně.
constexpr size_t CLOCK_CONFIG_SCHEMA_59_SIZE =
    offsetof(ClockConfig, familyNews);

static_assert(CLOCK_CONFIG_SCHEMA_59_SIZE % alignof(ClockConfig) == 0 &&
                  CLOCK_CONFIG_SCHEMA_59_SIZE + sizeof(ClockFamilyNewsConfig) ==
                      sizeof(ClockConfig),
              "Schema 60 must preserve the complete schema 59 prefix.");

// Pořadí obrazovek jako jedno pole: pozice 0-7 leží ve screenOrder uprostřed
// záznamu, 8-15 ve screenOrderTail na jeho konci.
inline uint8_t &clockConfigScreenOrderSlot(ClockConfig &config, size_t index) {
  return index < CLOCK_SCREEN_ORDER_HEAD_CAPACITY
             ? config.screenOrder[index]
             : config.screenOrderTail[index - CLOCK_SCREEN_ORDER_HEAD_CAPACITY];
}

inline uint8_t clockConfigScreenOrderSlot(const ClockConfig &config,
                                          size_t index) {
  return index < CLOCK_SCREEN_ORDER_HEAD_CAPACITY
             ? config.screenOrder[index]
             : config.screenOrderTail[index - CLOCK_SCREEN_ORDER_HEAD_CAPACITY];
}

// Devět slotů obrazovky HODNOTY v jedné řadě: indexy 0-7 leží v mřížce,
// index 8 je hodnota pod ní. Díky tomu smyčky nemusí řešit, že poslední slot
// je kvůli migraci uložený zvlášť.
inline ClockValueSlotConfig &clockConfigValueSlot(ClockConfig &config,
                                                 size_t index) {
  if (index >= CLOCK_VALUE_PAGE_SLOT_COUNT)
    return config.secondPageSlots[index - CLOCK_VALUE_PAGE_SLOT_COUNT];
  return index < CLOCK_VALUE_GRID_SLOT_COUNT ? config.slots[index]
                                             : config.bottomSlot;
}

inline const ClockValueSlotConfig &clockConfigValueSlot(
    const ClockConfig &config, size_t index) {
  if (index >= CLOCK_VALUE_PAGE_SLOT_COUNT)
    return config.secondPageSlots[index - CLOCK_VALUE_PAGE_SLOT_COUNT];
  return index < CLOCK_VALUE_GRID_SLOT_COUNT ? config.slots[index]
                                             : config.bottomSlot;
}

// Entita baterie ke slotu HODNOT se stejným indexem; prázdný řetězec znamená,
// že slot baterii nehlídá.
inline char *clockConfigValueSlotBatteryEntityId(ClockConfig &config,
                                                 size_t index) {
  return config.slotBatteryEntityIds[index];
}

inline const char *clockConfigValueSlotBatteryEntityId(
    const ClockConfig &config, size_t index) {
  return config.slotBatteryEntityIds[index];
}

// Jedna ClockConfig má 5,7 kB. Statické kopie po modulech dohromady ukrajovaly
// přes 50 kB interní RAM, takže na TLS handshake (dva 16kB záznamové buffery)
// už nezbylo a HTTPS padalo napříč službami. Kopie proto leží v PSRAM a moduly
// si drží jen referenci; PSRAM je připravená dřív než globální konstruktory.
ClockConfig &clockConfigAllocate();

bool clockConfigBegin();
bool clockConfigLoad(ClockConfig &config);
bool clockConfigSave(const ClockConfig &config);
void clockConfigApplyDefaults(ClockConfig &config);

// Záloha nese konfiguraci přesně v té podobě, v jaké leží v NVS: se záhlavím,
// číslem schématu a kontrolním součtem. Tím obsahuje opravdu všechno a starší
// záznam projde stejnými migracemi jako při načtení z paměti.
size_t clockConfigRecordSize();
// Vrací počet zapsaných bajtů, nebo 0, když se záznam do výstupu nevejde.
size_t clockConfigEncodeRecord(const ClockConfig &config, uint8_t *output,
                               size_t capacity);
enum class ClockConfigRecordStatus : uint8_t {
  Ok,
  Invalid,
  // Záznam z firmwaru s vyšším schématem; starší firmware ho převést neumí.
  NewerFirmware,
};
// Při jakémkoli neúspěchu nechá v `config` výchozí hodnoty.
ClockConfigRecordStatus clockConfigDecodeRecord(const uint8_t *bytes,
                                                size_t size,
                                                ClockConfig &config);
bool clockConfigRadarAvailable(const ClockConfig &config);
// Rozsah "celá ČR" má pevný střed uprostřed Česka, ať už ho kreslí kompozice
// ČHMÚ, nebo dlaždice RainVieweru. Mimo Česko by tedy místo okolí hodin ukazoval
// cizí zemi, proto se tam vůbec nenabízí a řada rozsahů končí u 200 km.
bool clockConfigWholeCountryRangeAvailable(const ClockConfig &config);
// Obrazovka zpráv se kreslí jen se zapnutým kanálem a vyplněnou adresou.
bool clockConfigRssAvailable(const ClockConfig &config);
// Předpověď stojí na Open-Meteo, takže se kreslí jen se zapnutou obrazovkou.
// Zdroj hodnot na ciferníku na tom nezáleží: souřadnice má konfigurace i tehdy,
// když hodnoty čte z Home Assistantu.
bool clockConfigForecastAvailable(const ClockConfig &config);
// Radar letadel stojí na veřejném API adsb.fi, takže stačí zapnutá obrazovka -
// souřadnice bere ze stejného místa jako meteoradar a předpověď.
bool clockConfigPlanesAvailable(const ClockConfig &config);
// Agenda se kreslí jen se zapnutou obrazovkou a vyplněnou adresou, stejně jako
// zprávy. Které kalendáře server zná, ví hodiny až z jeho odpovědi.
bool clockConfigAgendaAvailable(const ClockConfig &config);
// Blesky potřebují zapnutí i adresu serveru, stejně jako agenda.
bool clockConfigLightningAvailable(const ClockConfig &config);
// Slunce a Měsíc se počítají z polohy, takže stačí zapnutá obrazovka.
bool clockConfigSkyAvailable(const ClockConfig &config);
// Škola potřebuje zapnutou obrazovku i adresu serveru, stejně jako agenda.
bool clockConfigSchoolAvailable(const ClockConfig &config);
// Družice potřebují zapnutou obrazovku, adresu serveru a aspoň jednu skupinu.
bool clockConfigSatellitesAvailable(const ClockConfig &config);
// Noční obloha je druhá stránka družic a ptá se téhož serveru.
bool clockConfigNightSkyAvailable(const ClockConfig &config);
// Doprava potřebuje zapnutou obrazovku i adresu serveru.
bool clockConfigTrafficAvailable(const ClockConfig &config);
// Ovládání potřebuje zapnutou obrazovku, štítek a připojení k Home Assistantu.
bool clockConfigControlsAvailable(const ClockConfig &config);
// Zapnutá obrazovka Rodokmen s adresou a aspoň jedním stromem.
bool clockConfigFamilyNewsAvailable(const ClockConfig &config);
// Výstrahy potřebují zapnutí, adresu serveru a meteoradar, na kterém se ukážou.
bool clockConfigWarningsAvailable(const ClockConfig &config);
// Adresa nese jméno a heslo ("https://user:heslo@server/..."). Po http:// by
// heslo i data za ním šla sítí čitelně, proto je volající s http:// odmítá.
bool clockConfigUrlHasCredentials(const char *url);
// Heslo k soukromým kalendářům jde do HTTP hlavičky: jen tisknutelné ASCII
// a nejvýš CLOCK_AGENDA_PRIVATE_KEY_LENGTH - 1 znaků. Prázdné je platné.
bool clockConfigAgendaPrivateKeyValid(const char *key);
// Obrazovka na dané pozici v pořadí střídání. Mimo rozsah vrací ciferník,
// který je jediná obrazovka, kterou vypnout nejde.
uint8_t clockConfigScreenAt(const ClockConfig &config, uint8_t position);
// Pozice obrazovky v pořadí střídání; neznámá obrazovka končí na nule.
uint8_t clockConfigScreenPosition(const ClockConfig &config, uint8_t screen);
// Srovná pořadí zpátky na permutaci všech obrazovek. Neznámé i zdvojené
// hodnoty se zahodí a chybějící obrazovky se doplní ve výchozím pořadí, takže
// z poškozeného pole nikdy nezmizí obrazovka, na kterou se dá přepnout.
// Nevyužitá část pole se dorovná na CLOCK_SCREEN_ORDER_UNUSED. Pole musí mít
// CLOCK_SCREEN_ORDER_CAPACITY bajtů.
void clockConfigNormalizeScreenOrder(uint8_t *order);
// Pořadí z obou bloků konfigurace do jednoho pole a zpátky. Pole má
// CLOCK_SCREEN_ORDER_CAPACITY bajtů.
void clockConfigReadScreenOrder(const ClockConfig &config, uint8_t *order);
// Srovná výchozí obrazovku a pravidla plánu do platných rozsahů. Neznámá
// obrazovka pravidlo vypne, neznámá událost se čte jako půlnoc.
void clockConfigNormalizeScreenSchedule(ClockScreenScheduleConfig &schedule);
void clockConfigWriteScreenOrder(ClockConfig &config, const uint8_t *order);
bool clockAppearanceLoad(ClockAppearanceConfig &appearance,
                         uint32_t defaultMonochromeWeatherIconColor = 0xFFFFFF,
                         uint8_t defaultAnalogDateFormat =
                             CLOCK_DATE_FORMAT_WEEKDAY_DAY_MONTH,
                         uint32_t defaultAnalogDateColor = 0xB5B5B5);
bool clockAppearanceSave(const ClockAppearanceConfig &appearance);

void clockConfigCopy(char *destination, size_t destinationSize,
                     const String &value);
void clockConfigCopy(char *destination, size_t destinationSize,
                     const char *value);
