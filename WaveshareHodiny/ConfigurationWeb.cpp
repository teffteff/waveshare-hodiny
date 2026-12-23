#include "ConfigurationWeb.h"
#include "MemoryCensus.h"
#include "MemTrace.h"

#include "ConfigurationForm.h"
#include "FamilyNewsService.h"

#include <HTTPClient.h>
#include <WebServer.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <Preferences.h>
#include <esp_heap_caps.h>
#include <esp_system.h>
#include <mbedtls/md.h>
#include <mbedtls/pkcs5.h>
#include <lwip/sockets.h>

#include <cmath>
#include <cctype>
#include <cerrno>
#include <cstring>
#include <new>
#include <time.h>

#include "CompressedPages.h"
#include "AgendaService.h"
#include "SchoolService.h"
#include "SatelliteService.h"
#include "RssService.h"
#include "ChmiRadarService.h"
#include "PlaneRadarService.h"
#include "LightningService.h"
#include "TlsMemory.h"
#include "ClockDashboard.h"
#include "DisplayNotification.h"
#include "CrashLog.h"
#include "BoardDisplay.h"
#include "FirmwareBuild.h"
#include "FirmwareHubCa.h"
#include "FirmwareUpdateService.h"
#include "HomeAssistantConnectionPolicy.h"
#include "HttpDownload.h"
#include "JsonScan.h"
#include "NetworkCoordinator.h"
#include "NetPoll.h"
#include "NetworkDiagnostics.h"
#include "DeviceName.h"
#include "SettingsBackup.h"
#include "SourceHealth.h"
#include "SettingsBackupCrypto.h"
#include "TmepService.h"
#include "WeatherWarningService.h"
#include "PushAlertsService.h"
#include "RemoteConfigService.h"

namespace {
// Nastavení se dvěma sadami po devíti hodnotách, s plnými barevnými škálami a
// dlouhými entitami má přes 19 kB. Buffery leží v PSRAM, takže dvojnásobná
// rezerva nic nestojí.
constexpr size_t MAX_POST_BODY_BYTES = 32 * 1024;
constexpr size_t MAX_POST_KEY_BYTES = 64;
constexpr size_t MAX_POST_VALUE_BYTES = 1024;
// Skutečný strop je mnohem níž: formulář nastavení posílá i se všemi
// barevnými škálami kolem 900 polí, záloha nejvýš 128 částí. Index pro
// teoretických 11 000 polí stál 87 kB PSRAM; 2048 polí stojí 16 kB.
constexpr size_t MAX_POST_FIELD_COUNT = 2048;

// Pole těla formuláře: dekódované jméno leží v postKeys_, hodnota zůstává
// zakódovaná v postBody_. Tělo je nejvýš 32 kB, takže offsety se vejdou do
// šestnácti bitů.
struct RawField {
  uint16_t keyOffset;
  uint16_t keyLength;
  uint16_t valueStart;
  uint16_t valueLength;
};
static_assert(MAX_POST_BODY_BYTES <= UINT16_MAX,
              "RawField offsets are 16-bit; widen them before raising the limit.");

class BoundedWebServer : public WebServer {
 public:
  using WebServer::WebServer;
  using WebServer::arg;
  using WebServer::hasArg;

  void beginBoundedPostSupport() {
    if (postBody_ == nullptr) {
      postBody_ = static_cast<char *>(heap_caps_malloc(
          MAX_POST_BODY_BYTES + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    }
    if (postKeys_ == nullptr) {
      postKeys_ = static_cast<char *>(heap_caps_malloc(
          MAX_POST_BODY_BYTES + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    }
    if (postFields_ == nullptr) {
      postFields_ = static_cast<RawField *>(heap_caps_malloc(
          MAX_POST_FIELD_COUNT * sizeof(RawField),
          MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    }
  }

  // allowJson: tělo s Content-Type application/json se nerozkládá na pole
  // formuláře a handler si ho přečte celé (rawPostBody). Jen ovládací API
  // (notifikace); ostatní POSTy dál přijímají jen formulář.
  void captureRawPost(HTTPRaw &raw, bool allowJson = false) {
    if (raw.status == RAW_START) {
      postBodyJson_ =
          allowJson && header("Content-Type").startsWith("application/json");
      // WebServer čte každý raw blok do celé velikosti HTTP_RAW_BUFLEN a u
      // posledního kratšího bloku by jinak čekal výchozích pět sekund.
      // Lokální prohlížeč už v této fázi tělo odesílá, krátký timeout proto
      // odstraní prodlevu a současně omezuje pomalé POST požadavky.
      client().setTimeout(100);
      rawPostActive_ = true;
      postBodyLength_ = 0;
      postBodyReady_ = false;
      postBodyTooLarge_ = clientContentLength() > MAX_POST_BODY_BYTES;
      postBodyMalformed_ = false;
      postFieldCount_ = 0;
      if (postBody_ != nullptr) postBody_[0] = '\0';
      return;
    }
    if (raw.status == RAW_WRITE) {
      if (postBodyTooLarge_ || postBody_ == nullptr) return;
      if (raw.currentSize > MAX_POST_BODY_BYTES - postBodyLength_) {
        postBodyTooLarge_ = true;
        return;
      }
      memcpy(postBody_ + postBodyLength_, raw.buf, raw.currentSize);
      postBodyLength_ += raw.currentSize;
      return;
    }
    if (raw.status == RAW_END) {
      if (!postBodyTooLarge_ && postBody_ != nullptr) {
        postBody_[postBodyLength_] = '\0';
        if (postBodyJson_) {
          postFieldCount_ = 0;
          postBodyMalformed_ = false;
          postBodyReady_ = true;
          return;
        }
        postBodyMalformed_ = !validRawBodyShape() || !indexRawFields();
        postBodyReady_ = !postBodyMalformed_;
      }
      return;
    }
    postBodyReady_ = false;
  }

  bool postBodyAccepted() const {
    return rawPostActive_ && postBodyReady_ && !postBodyTooLarge_;
  }

  bool postBodyTooLarge() const { return postBodyTooLarge_; }
  bool postBodyIsJson() const { return rawPostActive_ && postBodyJson_; }
  const char *rawPostBody() const { return postBody_; }
  size_t rawPostLength() const { return postBodyLength_; }
  bool postBodyMalformed() const { return postBodyMalformed_; }

  String arg(const String &name) {
    if (!rawPostActive_) return WebServer::arg(name);
    const RawField *field = findRawField(name);
    if (field == nullptr) return String();
    return WebServer::urlDecode(
        String(postBody_ + field->valueStart, field->valueLength));
  }

  bool hasArg(const String &name) {
    if (!rawPostActive_) return WebServer::hasArg(name);
    return findRawField(name) != nullptr;
  }

 protected:
  // Odpověď odchází po jednotlivých TCP segmentech a mezi nimi se krmí hlídací
  // pes smyčky. WebServer jinak předá celou stránku jedinému write(), které si
  // po každém odeslaném kousku obnoví počet pokusů - u pomalého klienta se
  // tedy nevrátí ani po minutách a dvacetisekundový task watchdog hodiny
  // restartuje zpátky na ciferník.
  size_t _currentClientWrite(const char *data, size_t length) override {
    return writeResponseInSlices(data, length);
  }

  size_t _currentClientWrite_P(PGM_P data, size_t length) override {
    return writeResponseInSlices(data, length);
  }

 private:
  // Jeden segment ethernetu; větší kus stejně stack TCP rozdělí sám.
  static constexpr size_t RESPONSE_SLICE_BYTES = 1460;
  // Poslední pojistka proti klientovi, který si odpověď nikdy nevyzvedne.
  // Displej po tu dobu stojí, useknutá odpověď je ale pořád lepší než restart.
  // Patnáct sekund pokryje i telefon na okraji dosahu - zabalená stránka
  // potřebuje necelé 4 kB/s - a zároveň zůstane pod dvacetisekundovým
  // watchdogem.
  static constexpr unsigned long RESPONSE_DEADLINE_MS = 15UL * 1000UL;

  // Na zápis se čeká vlastním selectem, protože NetworkClient::write si uvnitř
  // vybere až deset sekund a o lhůtu níže by se tím nedalo opřít.
  bool socketAcceptsMoreData() {
    const int descriptor = client().fd();
    if (descriptor < 0) return false;
    fd_set writable;
    FD_ZERO(&writable);
    FD_SET(descriptor, &writable);
    timeval wait = {0, 200 * 1000};
    return lwip_select(descriptor + 1, nullptr, &writable, nullptr, &wait) > 0 &&
           FD_ISSET(descriptor, &writable);
  }

  size_t writeResponseInSlices(const char *data, size_t length) {
    const unsigned long startedAt = millis();
    size_t sent = 0;
    while (sent < length) {
      feedLoopWDT();
      if (millis() - startedAt >= RESPONSE_DEADLINE_MS) {
        client().stop();
        break;
      }
      if (!client().connected()) break;
      // Zavřené okno klienta se za chvíli otevře; vzdát se po prvním zadrhnutí
      // by znamenalo useknutou stránku, čekat na něj ve write() zase restart.
      if (!socketAcceptsMoreData()) continue;
      const size_t slice = length - sent < RESPONSE_SLICE_BYTES
                               ? length - sent
                               : RESPONSE_SLICE_BYTES;
      sent += client().write(reinterpret_cast<const uint8_t *>(data + sent),
                             slice);
    }
    return sent;
  }

  bool validRawBodyShape() const {
    size_t fieldStart = 0;
    while (fieldStart < postBodyLength_) {
      size_t fieldEnd = fieldStart;
      while (fieldEnd < postBodyLength_ && postBody_[fieldEnd] != '&')
        ++fieldEnd;
      size_t equalsAt = fieldStart;
      while (equalsAt < fieldEnd && postBody_[equalsAt] != '=') ++equalsAt;
      if (equalsAt == fieldEnd || equalsAt - fieldStart > MAX_POST_KEY_BYTES ||
          fieldEnd - equalsAt - 1 > MAX_POST_VALUE_BYTES) {
        return false;
      }
      fieldStart = fieldEnd + 1;
    }
    return true;
  }

  // Jméno pole je v těle jednou, dotazů na něj ale ukládání nastavení položí
  // stovky. Dřív každý dotaz prošel celé tělo a každé jméno cestou znovu
  // dekódoval do nového Stringu - znak po znaku, s realokací. Čas tak rostl
  // se čtvercem velikosti formuláře: 5,4 kB se ukládalo 1,9 s, 7,2 kB se
  // dvěma sadami hodnot už 3,3 s a plný formulář by se blížil
  // dvacetisekundovému watchdogu. Jména se proto dekódují jednou do indexu a
  // dotaz už jen porovnává bajty.
  bool indexRawFields() {
    if (postKeys_ == nullptr || postFields_ == nullptr) return false;
    size_t keyBytes = 0;
    size_t fieldStart = 0;
    while (fieldStart < postBodyLength_) {
      size_t fieldEnd = fieldStart;
      while (fieldEnd < postBodyLength_ && postBody_[fieldEnd] != '&')
        ++fieldEnd;
      size_t equalsAt = fieldStart;
      while (equalsAt < fieldEnd && postBody_[equalsAt] != '=') ++equalsAt;
      if (equalsAt < fieldEnd) {
        if (postFieldCount_ >= MAX_POST_FIELD_COUNT) return false;
        RawField &field = postFields_[postFieldCount_++];
        field.keyOffset = static_cast<uint16_t>(keyBytes);
        keyBytes += urlDecodeInto(postBody_ + fieldStart, equalsAt - fieldStart,
                                  postKeys_ + keyBytes);
        field.keyLength = static_cast<uint16_t>(keyBytes - field.keyOffset);
        field.valueStart = static_cast<uint16_t>(equalsAt + 1);
        field.valueLength = static_cast<uint16_t>(fieldEnd - equalsAt - 1);
      }
      fieldStart = fieldEnd + 1;
    }
    return true;
  }

  // Stejná pravidla jako WebServer::urlDecode: '+' je mezera a %XX bajt.
  // Dekódované jméno je vždycky nejvýš tak dlouhé jako zakódované, takže se
  // všechna vejdou do bufferu velikosti těla.
  static size_t urlDecodeInto(const char *text, size_t length, char *out) {
    size_t written = 0;
    size_t index = 0;
    while (index < length) {
      const char encoded = text[index++];
      if (encoded == '%' && index + 1 < length) {
        const char hex[] = {text[index], text[index + 1], '\0'};
        index += 2;
        out[written++] = static_cast<char>(strtol(hex, nullptr, 16));
      } else {
        out[written++] = encoded == '+' ? ' ' : encoded;
      }
    }
    return written;
  }

  // První výskyt vyhrává, stejně jako dřív.
  const RawField *findRawField(const String &name) const {
    if (!postBodyAccepted() || postFields_ == nullptr) return nullptr;
    const size_t length = name.length();
    for (size_t index = 0; index < postFieldCount_; ++index) {
      const RawField &field = postFields_[index];
      if (field.keyLength == length &&
          memcmp(postKeys_ + field.keyOffset, name.c_str(), length) == 0) {
        return &field;
      }
    }
    return nullptr;
  }

  char *postBody_ = nullptr;
  char *postKeys_ = nullptr;
  RawField *postFields_ = nullptr;
  size_t postFieldCount_ = 0;
  size_t postBodyLength_ = 0;
  bool rawPostActive_ = false;
  bool postBodyReady_ = false;
  bool postBodyTooLarge_ = false;
  bool postBodyMalformed_ = false;
  bool postBodyJson_ = false;
};

BoundedWebServer server(80);
ClockConfigLoadCallback configLoadCallback = nullptr;
ClockConfigSaveCallback configSaveCallback = nullptr;
ConfigurationWebStatusCallback webStatusCallback = nullptr;
SunTransitionTimesCallback sunTransitionTimesCallback = nullptr;
HomeAssistantRefreshCallback homeAssistantRefreshCallback = nullptr;
DayNightStatusCallback currentDayNightStatusCallback = nullptr;
DisplayPowerCallback currentDisplayPowerCallback = nullptr;
DisplayPowerStatusCallback currentDisplayPowerStatusCallback = nullptr;
RadarRangeStateCallback currentRadarRangeStateCallback = nullptr;
RadarRangePreviewCallback currentRadarRangePreviewCallback = nullptr;
ClockAppearanceStateCallback currentAppearanceStateCallback = nullptr;
ClockAppearanceChangeCallback currentAppearancePreviewCallback = nullptr;
ClockAppearanceChangeCallback currentAppearanceSaveCallback = nullptr;
ClockConfig &configBuffer = clockConfigAllocate();
TaskHandle_t homeAssistantTaskForDiagnostics = nullptr;
TaskHandle_t rssTaskForDiagnostics = nullptr;
RssProbeCallback rssProbeCallback = nullptr;
TaskHandle_t agendaTaskForDiagnostics = nullptr;
AgendaProbeCallback agendaProbeCallback = nullptr;
TaskHandle_t schoolTaskForDiagnostics = nullptr;
SchoolProbeCallback schoolProbeCallback = nullptr;
ScreenShowCallback screenShowCallback = nullptr;
NotificationShowCallback notificationShowCallback = nullptr;
NotificationDismissCallback notificationDismissCallback = nullptr;
CurrentScreenCallback currentScreenCallback = nullptr;
SatellitesProbeCallback satellitesProbeCallback = nullptr;
SettingsShareCallback settingsShareCallback = nullptr;
BackgroundWorkCallback backgroundWorkCallback = nullptr;
DeviceNameChangedCallback deviceNameChangedCallback = nullptr;
char deviceName[DEVICE_NAME_LENGTH] = "";
constexpr unsigned long WEB_AVAILABILITY_MS = 10UL * 60UL * 1000UL;
bool webActive = false;
unsigned long webAvailableUntil = 0;
ConfigurationWebMode selectedWebMode = CONFIGURATION_WEB_ALWAYS;
constexpr char WEB_PREFS_NAMESPACE[] = "web-mode";
constexpr char WEB_PREFS_KEY[] = "mode";
constexpr char CONTROL_PREFS_NAMESPACE[] = "control-api";
constexpr char SETTINGS_SHARE_PREFS_NAMESPACE[] = "settings-share";
constexpr char SETTINGS_SHARE_PREFS_KEY[] = "url";
// Adresa serveru pro sdílení zálohy. Leží mimo ClockConfig, aby nemusela
// vzniknout další migrace schématu; do zálohy se přidává jako vlastní oddíl.
char settingsShareUrl[SETTINGS_SHARE_URL_LENGTH] = "";
constexpr char CONTROL_PREFS_KEY[] = "secret";
constexpr size_t CONTROL_SECRET_LENGTH = 32;
String controlSecret;
constexpr size_t SAVE_CONFIRMATION_ID_LENGTH = 16;
String lastSaveConfirmationId;
constexpr char WEB_AUTH_PREFS_NAMESPACE[] = "web-auth";
constexpr char WEB_AUTH_PREFS_KEY[] = "credential";
constexpr uint32_t WEB_PASSWORD_MAGIC = 0x57485058;
constexpr size_t WEB_PASSWORD_SALT_SIZE = 16;
constexpr size_t WEB_PASSWORD_HASH_SIZE = 32;
constexpr unsigned int WEB_PASSWORD_ITERATIONS = 5000;
constexpr size_t WEB_SESSION_COUNT = 4;
constexpr unsigned long WEB_SESSION_LIFETIME_MS = 8UL * 60UL * 60UL * 1000UL;
constexpr char WEB_SESSION_COOKIE[] = "wh_session";

struct WebPasswordRecord {
  uint32_t magic = 0;
  uint8_t salt[WEB_PASSWORD_SALT_SIZE] = {};
  uint8_t hash[WEB_PASSWORD_HASH_SIZE] = {};
  uint32_t checksum = 0;
};
// Záloha nese záznam hesla jako neprůhledný blok pevné délky.
static_assert(sizeof(WebPasswordRecord) == SETTINGS_BACKUP_WEB_PASSWORD_SIZE,
              "The backup section must match the stored web password record.");

struct WebSession {
  String token;
  unsigned long expiresAt = 0;
};

WebPasswordRecord webPasswordRecord;
bool webPasswordEnabled = false;
WebSession webSessions[WEB_SESSION_COUNT];
size_t nextWebSessionSlot = 0;
uint8_t failedLoginAttempts = 0;
unsigned long loginBlockedUntil = 0;

uint32_t bytesChecksum(const uint8_t *bytes, size_t size) {
  uint32_t hash = 2166136261u;
  for (size_t index = 0; index < size; ++index) {
    hash ^= bytes[index];
    hash *= 16777619u;
  }
  return hash;
}

uint32_t webPasswordChecksum(const WebPasswordRecord &record) {
  return bytesChecksum(reinterpret_cast<const uint8_t *>(&record),
                       offsetof(WebPasswordRecord, checksum));
}

bool constantTimeEqual(const uint8_t *left, const uint8_t *right,
                       size_t length) {
  uint8_t difference = 0;
  for (size_t index = 0; index < length; ++index)
    difference |= left[index] ^ right[index];
  return difference == 0;
}

// Nové heslo webu má stejná pravidla jako heslo zálohy (8 až 64 znaků).
// Přihlášení ale přijme i kratší heslo nastavené dřív, aby se nikdo nezamkl.
bool validNewWebPassword(const String &password) {
  return settingsBackupPasswordValid(password.c_str(), password.length());
}

bool comparableWebPassword(const String &password) {
  return !password.isEmpty() &&
         password.length() <= SETTINGS_BACKUP_PASSWORD_MAX_BYTES;
}

bool validSaveConfirmationId(const String &value) {
  if (value.length() != SAVE_CONFIRMATION_ID_LENGTH) return false;
  for (size_t index = 0; index < value.length(); ++index) {
    const char character = value[index];
    if (!((character >= '0' && character <= '9') ||
          (character >= 'a' && character <= 'f'))) {
      return false;
    }
  }
  return true;
}

bool deriveWebPassword(const String &password, const uint8_t *salt,
                       uint8_t *output) {
  return mbedtls_pkcs5_pbkdf2_hmac_ext(
             MBEDTLS_MD_SHA256,
             reinterpret_cast<const unsigned char *>(password.c_str()),
             password.length(), salt, WEB_PASSWORD_SALT_SIZE,
             WEB_PASSWORD_ITERATIONS, WEB_PASSWORD_HASH_SIZE, output) == 0;
}

void initializeWebPassword() {
  webPasswordRecord = WebPasswordRecord{};
  webPasswordEnabled = false;
  Preferences preferences;
  if (!preferences.begin(WEB_AUTH_PREFS_NAMESPACE, true, "clockcfg")) return;
  const size_t storedSize = preferences.getBytesLength(WEB_AUTH_PREFS_KEY);
  const bool loaded =
      storedSize == sizeof(webPasswordRecord) &&
      preferences.getBytes(WEB_AUTH_PREFS_KEY, &webPasswordRecord,
                           sizeof(webPasswordRecord)) == sizeof(webPasswordRecord);
  preferences.end();
  webPasswordEnabled =
      loaded && webPasswordRecord.magic == WEB_PASSWORD_MAGIC &&
      webPasswordRecord.checksum == webPasswordChecksum(webPasswordRecord);
  if (!webPasswordEnabled) webPasswordRecord = WebPasswordRecord{};
}

bool validWebPasswordRecord(const WebPasswordRecord &record) {
  return record.magic == WEB_PASSWORD_MAGIC &&
         record.checksum == webPasswordChecksum(record);
}

bool persistWebPasswordRecord(const WebPasswordRecord &candidate) {
  Preferences preferences;
  if (!preferences.begin(WEB_AUTH_PREFS_NAMESPACE, false, "clockcfg"))
    return false;
  const bool saved =
      preferences.putBytes(WEB_AUTH_PREFS_KEY, &candidate, sizeof(candidate)) ==
      sizeof(candidate);
  preferences.end();
  if (!saved) return false;
  webPasswordRecord = candidate;
  webPasswordEnabled = true;
  return true;
}

bool persistWebPassword(const String &password) {
  WebPasswordRecord candidate;
  candidate.magic = WEB_PASSWORD_MAGIC;
  esp_fill_random(candidate.salt, sizeof(candidate.salt));
  if (!deriveWebPassword(password, candidate.salt, candidate.hash)) return false;
  candidate.checksum = webPasswordChecksum(candidate);
  return persistWebPasswordRecord(candidate);
}

bool eraseWebPassword() {
  Preferences preferences;
  if (!preferences.begin(WEB_AUTH_PREFS_NAMESPACE, false, "clockcfg"))
    return false;
  const bool removed = preferences.remove(WEB_AUTH_PREFS_KEY);
  preferences.end();
  if (!removed) return false;
  webPasswordRecord = WebPasswordRecord{};
  webPasswordEnabled = false;
  return true;
}

bool webPasswordMatches(const String &password) {
  if (!webPasswordEnabled || !comparableWebPassword(password)) return false;
  uint8_t candidate[WEB_PASSWORD_HASH_SIZE];
  if (!deriveWebPassword(password, webPasswordRecord.salt, candidate))
    return false;
  return constantTimeEqual(candidate, webPasswordRecord.hash,
                           sizeof(candidate));
}

String randomHex(size_t byteCount) {
  static constexpr char HEX_DIGITS[] = "0123456789abcdef";
  String result;
  result.reserve(byteCount * 2);
  for (size_t index = 0; index < byteCount; ++index) {
    const uint8_t value = static_cast<uint8_t>(esp_random());
    result += HEX_DIGITS[value >> 4];
    result += HEX_DIGITS[value & 0x0F];
  }
  return result;
}

bool deadlinePending(unsigned long deadline) {
  return deadline != 0 && static_cast<long>(deadline - millis()) > 0;
}

String requestCookie(const char *name) {
  const String cookies = server.header("Cookie");
  const String prefix = String(name) + '=';
  int start = 0;
  while (start < static_cast<int>(cookies.length())) {
    while (start < static_cast<int>(cookies.length()) &&
           (cookies[start] == ' ' || cookies[start] == ';')) ++start;
    const int end = cookies.indexOf(';', start);
    const int itemEnd = end < 0 ? cookies.length() : end;
    if (cookies.substring(start, start + prefix.length()) == prefix)
      return cookies.substring(start + prefix.length(), itemEnd);
    if (end < 0) break;
    start = end + 1;
  }
  return String();
}

// Požadavky vzdáleného nastavení (RemoteConfigService) přicházejí z úlohy v týchž
// hodinách přes loopback a nesou klíč, který se vygeneruje při každém startu
// a nikdy neopustí RAM. Kdo je poslal, se přihlásil na serveru heslem a TOTP;
// heslo webu hodin se po nich proto nechce. Zvenku se na 127.0.0.1 nedostane
// nikdo, klíč je pojistka navíc.
char loopbackKey[33] = "";

bool relayedRequest() {
  if (loopbackKey[0] == '\0' ||
      server.client().remoteIP() != IPAddress(127, 0, 0, 1))
    return false;
  const String key = server.header("X-Remote-Config");
  return key.length() == 32 &&
         constantTimeEqual(reinterpret_cast<const uint8_t *>(key.c_str()),
                           reinterpret_cast<const uint8_t *>(loopbackKey), 32);
}

bool webSessionAuthenticated() {
  if (!webPasswordEnabled) return true;
  if (relayedRequest()) return true;
  const String token = requestCookie(WEB_SESSION_COOKIE);
  if (token.length() != 64) return false;
  for (WebSession &session : webSessions) {
    if (!deadlinePending(session.expiresAt)) {
      session.token = "";
      session.expiresAt = 0;
      continue;
    }
    if (session.token.length() == token.length() &&
        constantTimeEqual(
            reinterpret_cast<const uint8_t *>(session.token.c_str()),
            reinterpret_cast<const uint8_t *>(token.c_str()), token.length()))
      return true;
  }
  return false;
}

void clearWebSessions() {
  for (WebSession &session : webSessions) session = WebSession{};
  nextWebSessionSlot = 0;
}

void issueWebSession() {
  WebSession &session = webSessions[nextWebSessionSlot];
  nextWebSessionSlot = (nextWebSessionSlot + 1) % WEB_SESSION_COUNT;
  session.token = randomHex(32);
  session.expiresAt = millis() + WEB_SESSION_LIFETIME_MS;
  String cookie = String(WEB_SESSION_COOKIE) + '=' + session.token +
                  F("; Path=/; HttpOnly; SameSite=Strict; Max-Age=28800");
  server.sendHeader(F("Set-Cookie"), cookie);
}

void expireWebSessionCookie() {
  server.sendHeader(F("Set-Cookie"),
                    String(WEB_SESSION_COOKIE) +
                        F("=; Path=/; HttpOnly; SameSite=Strict; Max-Age=0"));
}

bool validControlSecret(const String &value) {
  if (value.length() != CONTROL_SECRET_LENGTH) return false;
  for (size_t i = 0; i < value.length(); ++i) {
    const char character = value[i];
    if (!((character >= '0' && character <= '9') ||
          (character >= 'a' && character <= 'f'))) return false;
  }
  return true;
}

String generateControlSecret() {
  static constexpr char HEX_DIGITS[] = "0123456789abcdef";
  String result;
  result.reserve(CONTROL_SECRET_LENGTH);
  for (size_t i = 0; i < CONTROL_SECRET_LENGTH / 8; ++i) {
    const uint32_t randomValue = esp_random();
    for (int shift = 28; shift >= 0; shift -= 4) {
      result += HEX_DIGITS[(randomValue >> shift) & 0x0F];
    }
  }
  return result;
}

void initializeControlSecret() {
  Preferences preferences;
  if (!preferences.begin(CONTROL_PREFS_NAMESPACE, false, "clockcfg")) return;
  controlSecret = preferences.getString(CONTROL_PREFS_KEY, "");
  if (!validControlSecret(controlSecret)) {
    controlSecret = generateControlSecret();
    if (preferences.putString(CONTROL_PREFS_KEY, controlSecret) !=
        controlSecret.length()) controlSecret = "";
  }
  preferences.end();
}

bool controlSecretMatches(const String &candidate) {
  if (controlSecret.isEmpty() || candidate.length() != controlSecret.length())
    return false;
  uint8_t difference = 0;
  for (size_t i = 0; i < controlSecret.length(); ++i) {
    difference |= static_cast<uint8_t>(candidate[i] ^ controlSecret[i]);
  }
  return difference == 0;
}

void notifyWebStatus() {
  if (webStatusCallback != nullptr) webStatusCallback(webActive);
}

void extendWebAvailability() {
  if (!webActive) return;
  if (selectedWebMode == CONFIGURATION_WEB_ALWAYS) {
    webAvailableUntil = ULONG_MAX;
    return;
  }
  webAvailableUntil = millis() + WEB_AVAILABILITY_MS;
}

void unlockConfiguration(bool resetDeadline) {
  if (!webActive) {
    webActive = true;
    notifyWebStatus();
  }
  if (resetDeadline) extendWebAvailability();
}

void lockConfiguration() {
  if (!webActive) return;
  webActive = false;
  webAvailableUntil = 0;
  notifyWebStatus();
}

bool persistWebMode(ConfigurationWebMode mode) {
  Preferences preferences;
  if (!preferences.begin(WEB_PREFS_NAMESPACE, false, "clockcfg")) return false;
  const bool saved = preferences.putUChar(WEB_PREFS_KEY, mode) == 1;
  preferences.end();
  return saved;
}

void applyWebMode(ConfigurationWebMode mode) {
  selectedWebMode = mode;
  if (mode == CONFIGURATION_WEB_DISABLED) lockConfiguration();
  else unlockConfiguration(true);
}

// Skupiny družic jako text "stations,visual" - stejná jména, jaká čte server.
String satelliteGroupsText(uint8_t mask) {
  String text;
  for (uint8_t group = 0; group < SATELLITE_GROUP_COUNT; ++group) {
    if ((mask & (1U << group)) == 0) continue;
    if (!text.isEmpty()) text += ',';
    text += satelliteGroupName(group);
  }
  return text;
}

// Opak: neznámé jméno odmítne celý seznam, aby překlep tiše nevypnul skupinu.
bool parseSatelliteGroups(const String &text, uint8_t &mask) {
  mask = 0;
  int start = 0;
  while (start <= static_cast<int>(text.length())) {
    int end = text.indexOf(',', start);
    if (end < 0) end = text.length();
    String name = text.substring(start, end);
    name.trim();
    if (!name.isEmpty()) {
      bool known = false;
      for (uint8_t group = 0; group < SATELLITE_GROUP_COUNT; ++group) {
        if (name == satelliteGroupName(group)) {
          mask |= static_cast<uint8_t>(1U << group);
          known = true;
          break;
        }
      }
      if (!known) return false;
    }
    start = end + 1;
  }
  return true;
}

// Adresa, skupiny a nejmenší výška družic z požadavku; definice u zkoušky.
bool readSatellitesRequest(String &url, uint8_t &groups, int &minElevation,
                           String &error);

String jsonEscape(const char *value) {
  String result;
  if (value == nullptr) return result;
  result.reserve(strlen(value) + 8);
  for (const char *cursor = value; *cursor != '\0'; ++cursor) {
    switch (*cursor) {
      case '\\': result += F("\\\\"); break;
      case '"': result += F("\\\""); break;
      case '\n': result += F("\\n"); break;
      case '\r': result += F("\\r"); break;
      case '\t': result += F("\\t"); break;
      default:
        if (static_cast<uint8_t>(*cursor) >= 0x20) result += *cursor;
    }
  }
  return result;
}

String metricJson(const ClockMetricConfig &metric) {
  String result = F("{\"custom\":");
  result += metric.custom ? F("true") : F("false");
  result += F(",\"preset\":\"");
  result += jsonEscape(metric.preset);
  result += F("\",\"name\":\"");
  result += jsonEscape(metric.name);
  result += F("\",\"entityId\":\"");
  result += jsonEscape(metric.entityId);
  result += F("\",\"suffix\":\"");
  result += jsonEscape(metric.suffix);
  result += F("\",\"decimals\":");
  result += metric.decimals;
  result += '}';
  return result;
}

String htmlColor(uint32_t value) {
  char color[8];
  snprintf(color, sizeof(color), "#%06lX",
           static_cast<unsigned long>(value & 0xFFFFFF));
  return String(color);
}

// Styl hodin putuje do webu jako text, aby starší stránky nemusely znát
// číselné hodnoty. Neznámý styl padá zpět na digitální.
const char *clockStyleSlug(uint8_t style) {
  if (style == CLOCK_STYLE_ANALOG) return "analog";
  if (style == CLOCK_STYLE_VALUES) return "values";
  if (style == CLOCK_STYLE_RETRO_LCD) return "retro";
  return "digital";
}

// Zdroj hodnoty retro LCD na stránce: číslo slotu, "weather" nebo "off".
String retroSourceName(uint8_t source) {
  if (source == CLOCK_RETRO_SOURCE_WEATHER) return F("weather");
  if (source >= CLOCK_VALUE_SLOT_COUNT) return F("off");
  return String(source);
}

bool parseRetroSource(const String &value, bool allowWeather, bool allowOff,
                      uint8_t &source) {
  if (value == "weather" && allowWeather) {
    source = CLOCK_RETRO_SOURCE_WEATHER;
    return true;
  }
  if (value == "off" && allowOff) {
    source = CLOCK_RETRO_SOURCE_NONE;
    return true;
  }
  if (value.isEmpty()) return false;
  for (size_t i = 0; i < value.length(); ++i)
    if (!isDigit(value[i])) return false;
  const long slot = value.toInt();
  if (slot < 0 || slot >= static_cast<long>(CLOCK_VALUE_SLOT_COUNT)) return false;
  source = static_cast<uint8_t>(slot);
  return true;
}

// Ciferníky (schéma 59) jako vnořený objekt "faces".
String facesJson(const ClockFacesConfig &faces) {
  String result = F(",\"faces\":{\"retroBackgroundColor\":\"");
  result += htmlColor(faces.retroBackgroundColor);
  result += F("\",\"retroForegroundColor\":\"");
  result += htmlColor(faces.retroForegroundColor);
  result += F("\",\"retroGhostPercent\":");
  result += faces.retroGhostPercent;
  result += F(",\"retroLeftSource\":\"");
  result += retroSourceName(faces.retroLeftSource);
  result += F("\",\"retroRightSource\":\"");
  result += retroSourceName(faces.retroRightSource);
  result += F("\",\"retroBarSource\":\"");
  result += retroSourceName(faces.retroBarSource);
  result += F("\",\"retroLeftDigits\":");
  result += faces.retroLeftDigits;
  result += F(",\"retroRightDigits\":");
  result += faces.retroRightDigits;
  result += F(",\"retroBarSegments\":");
  result += faces.retroBarSegments;
  result += F(",\"retroBarMin\":");
  result += String(faces.retroBarMin, 1);
  result += F(",\"retroBarMax\":");
  result += String(faces.retroBarMax, 1);
  result += F(",\"retroDateFormat\":");
  result += faces.retroDateFormat;
  result += F(",\"retroFixedWeekday\":");
  result += faces.retroFixedWeekday ? F("true") : F("false");
  result += F(",\"retroSeconds\":");
  result += faces.retroSeconds ? F("true") : F("false");
  result += F(",\"forecastFanEnabled\":");
  result += faces.forecastFanEnabled ? F("true") : F("false");
  result += F(",\"forecastFanHours\":");
  result += faces.forecastFanHours;
  result += '}';
  return result;
}

String sideJson(const ClockSideConfig &side,
                const ClockSideValueConfig &valueConfig) {
  String result = F("{\"name\":\"");
  result += jsonEscape(side.name);
  result += F("\",\"entityId\":\"");
  result += jsonEscape(side.temperatureEntityId);
  result += F("\",\"temperatureEntityId\":\"");
  result += jsonEscape(side.temperatureEntityId);
  result += F("\",\"icon\":\"");
  result += jsonEscape(side.icon);
  result += F("\",\"color\":\"");
  result += htmlColor(side.color);
  result += F("\",\"custom\":");
  result += valueConfig.custom ? F("true") : F("false");
  result += F(",\"preset\":\"");
  result += jsonEscape(valueConfig.preset);
  result += F("\",\"suffix\":\"");
  result += jsonEscape(valueConfig.suffix);
  result += F("\",\"decimals\":");
  result += valueConfig.decimals;
  result += '}';
  return result;
}

String openMeteoSlotJson(const ClockOpenMeteoSlotConfig &slot,
                         const ClockTmepSlotConfig &tmepSlot) {
  String result = F("{\"value\":\"");
  result += jsonEscape(slot.value);
  result += F("\",\"name\":\"");
  result += jsonEscape(slot.name);
  result += F("\",\"color\":\"");
  result += htmlColor(slot.color);
  result += F("\",\"source\":\"");
  result += tmepSlot.enabled ? F("tmep") : F("open-meteo");
  result += F("\",\"tmepSensorId\":\"");
  result += jsonEscape(tmepSlot.sensorId);
  result += F("\",\"tmepField\":\"");
  result += jsonEscape(tmepSlot.field);
  result += F("\",\"unit\":\"");
  result += jsonEscape(tmepSlot.unit);
  result += F("\",\"decimals\":");
  result += tmepSlot.decimals;
  result += '}';
  return result;
}

bool validOpenMeteoValue(const String &value) {
  static const char *values[] = {
      "temperature_2m",       "apparent_temperature",
      "relative_humidity_2m", "pressure_msl",
      "surface_pressure",     "wind_speed_10m",
      "wind_gusts_10m",       "wind_direction_10m",
      "precipitation",        "rain",
      "showers",              "snowfall",
      "cloud_cover",          "uv_index",
  };
  for (const char *candidate : values) {
    if (value == candidate) return true;
  }
  return false;
}

bool validTmepSensorId(const String &sensorId) {
  if (sensorId.isEmpty() || sensorId.length() >= CLOCK_TMEP_SENSOR_ID_LENGTH)
    return false;
  for (size_t index = 0; index < sensorId.length(); ++index) {
    if (!std::isdigit(static_cast<unsigned char>(sensorId[index])))
      return false;
  }
  return true;
}

bool validTmepUnit(const String &unit) {
  if (unit.isEmpty() || unit.length() >= CLOCK_TMEP_UNIT_LENGTH) return false;
  for (size_t index = 0; index < unit.length(); ++index) {
    if (static_cast<uint8_t>(unit[index]) < 0x20) return false;
  }
  return true;
}

int hexDigit(char character) {
  if (character >= '0' && character <= '9') return character - '0';
  if (character >= 'a' && character <= 'f') return character - 'a' + 10;
  if (character >= 'A' && character <= 'F') return character - 'A' + 10;
  return -1;
}

bool decodeQueryValue(const String &input, String &output) {
  output = "";
  output.reserve(input.length());
  for (size_t index = 0; index < input.length(); ++index) {
    const char character = input[index];
    if (character == '+') {
      output += ' ';
      continue;
    }
    if (character != '%') {
      output += character;
      continue;
    }
    if (index + 2 >= input.length()) return false;
    const int high = hexDigit(input[index + 1]);
    const int low = hexDigit(input[index + 2]);
    if (high < 0 || low < 0) return false;
    output += static_cast<char>((high << 4) | low);
    index += 2;
  }
  return true;
}

bool parseTmepExportUrl(const String &url, String &exportId,
                        String &exportKey) {
  String normalized = url;
  normalized.trim();
  static const char TMEP_PREFIX[] = "https://tmep.cz/";
  static const char TMEP_WWW_PREFIX[] = "https://www.tmep.cz/";
  if ((!normalized.startsWith(TMEP_PREFIX) &&
       !normalized.startsWith(TMEP_WWW_PREFIX)) ||
      normalized.indexOf('#') >= 0)
    return false;
  const int queryStart = normalized.indexOf('?');
  if (queryStart < 0) return false;
  exportId = "";
  exportKey = "";
  const String query = normalized.substring(queryStart + 1);
  int position = 0;
  while (position <= static_cast<int>(query.length())) {
    int end = query.indexOf('&', position);
    if (end < 0) end = query.length();
    const String item = query.substring(position, end);
    const int separator = item.indexOf('=');
    if (separator > 0) {
      String name;
      String value;
      if (!decodeQueryValue(item.substring(0, separator), name) ||
          !decodeQueryValue(item.substring(separator + 1), value))
        return false;
      if (name == "id") exportId = value;
      if (name == "export_key") exportKey = value;
    }
    if (end >= static_cast<int>(query.length())) break;
    position = end + 1;
  }
  if (!validTmepSensorId(exportId) || exportKey.isEmpty() ||
      exportKey.length() >= CLOCK_TMEP_EXPORT_KEY_LENGTH)
    return false;
  for (size_t index = 0; index < exportKey.length(); ++index) {
    if (static_cast<uint8_t>(exportKey[index]) < 0x20) return false;
  }
  return true;
}

String urlEncode(const String &value) {
  static constexpr char HEX_DIGITS[] = "0123456789ABCDEF";
  String result;
  result.reserve(value.length() * 2);
  for (size_t index = 0; index < value.length(); ++index) {
    const uint8_t character = static_cast<uint8_t>(value[index]);
    if ((character >= 'a' && character <= 'z') ||
        (character >= 'A' && character <= 'Z') ||
        (character >= '0' && character <= '9') || character == '-' ||
        character == '_' || character == '.') {
      result += static_cast<char>(character);
    } else {
      result += '%';
      result += HEX_DIGITS[character >> 4];
      result += HEX_DIGITS[character & 0x0F];
    }
  }
  return result;
}

String colorScaleJson(const ClockMetricColorScale &scale) {
  String result = F("[");
  for (uint8_t index = 0; index < scale.count; ++index) {
    if (index > 0) result += ',';
    result += F("{\"value\":");
    result += String(scale.points[index].value, 3);
    result += F(",\"color\":\"");
    result += htmlColor(scale.points[index].color);
    result += F("\"}");
  }
  result += ']';
  return result;
}

String valueSlotJson(const ClockValueSlotConfig &slot,
                     const char *batteryEntityId) {
  String result = F("{\"enabled\":");
  result += slot.enabled ? F("true") : F("false");
  result += F(",\"custom\":");
  result += slot.custom ? F("true") : F("false");
  result += F(",\"preset\":\"");
  result += jsonEscape(slot.preset);
  result += F("\",\"name\":\"");
  result += jsonEscape(slot.name);
  result += F("\",\"entityId\":\"");
  result += jsonEscape(slot.entityId);
  result += F("\",\"suffix\":\"");
  result += jsonEscape(slot.suffix);
  result += F("\",\"batteryEntityId\":\"");
  result += jsonEscape(batteryEntityId);
  result += F("\",\"decimals\":");
  result += slot.decimals;
  result += F(",\"colorScale\":");
  result += colorScaleJson(slot.colorScale);
  result += '}';
  return result;
}

void addSecurityHeaders() {
  server.sendHeader(F("Connection"), F("close"));
  server.sendHeader(F("Cache-Control"), F("no-store"));
  server.sendHeader(F("X-Content-Type-Options"), F("nosniff"));
  server.sendHeader(F("X-Frame-Options"), F("DENY"));
  server.sendHeader(
      F("Content-Security-Policy"),
      F("default-src 'self'; img-src 'self' data:; style-src 'unsafe-inline'; script-src "
        "'self' 'unsafe-inline'; connect-src 'self'; form-action 'self'; "
        "frame-ancestors 'none'"));
}

// Stránky jsou ve firmwaru jen zabalené gzipem: ušetří to kolem 180 kB flash
// a hlavně zkrátí dobu, po kterou smyčka drží odesílání. Accept-Encoding se
// nezkoumá, protože nezabalenou podobu firmware ani nemá a prohlížeč bez gzipu
// by si stejně neporadil ani se zbytkem rozhraní.
void sendCompressedPage(PGM_P contentType, const uint8_t *payload,
                        size_t size) {
  server.sendHeader(F("Content-Encoding"), F("gzip"));
  server.send_P(200, contentType, reinterpret_cast<PGM_P>(payload), size);
}

void sendJson(int status, const String &payload) {
  addSecurityHeaders();
  server.send(status, F("application/json; charset=utf-8"), payload);
}

void sendError(int status, const __FlashStringHelper *message) {
  String payload = F("{\"ok\":false,\"message\":\"");
  payload += message;
  payload += F("\"}");
  sendJson(status, payload);
}

void sendError(int status, const String &message) {
  String payload = F("{\"ok\":false,\"message\":\"");
  payload += jsonEscape(message.c_str());
  payload += F("\"}");
  sendJson(status, payload);
}

ClockConfig &currentConfig() {
  if (configLoadCallback != nullptr) configLoadCallback(configBuffer);
  return configBuffer;
}

uint8_t browserLanguage() {
  String language = server.header("Accept-Language");
  language.trim();
  const int comma = language.indexOf(',');
  if (comma >= 0) language.remove(comma);
  const int quality = language.indexOf(';');
  if (quality >= 0) language.remove(quality);
  language.trim();
  language.toLowerCase();
  const bool czechOrSlovak =
      language == "cs" || language.startsWith("cs-") ||
      language.startsWith("cs_") || language == "sk" ||
      language.startsWith("sk-") || language.startsWith("sk_");
  return czechOrSlovak ? CLOCK_LANGUAGE_CZECH : CLOCK_LANGUAGE_ENGLISH;
}

void persistBrowserLanguageIfUnset() {
  ClockConfig &config = currentConfig();
  if (config.language != CLOCK_LANGUAGE_UNSET) return;
  config.language = browserLanguage();
  config.schemaVersion = CLOCK_CONFIG_SCHEMA_VERSION;
  if (configSaveCallback == nullptr || !configSaveCallback(config, false)) {
    config.language = CLOCK_LANGUAGE_UNSET;
  }
}

bool validRadarRadius(int radiusKm) {
  return radiusKm == 0 || radiusKm == 25 || radiusKm == 50 ||
         radiusKm == 100 || radiusKm == 200;
}

bool parseDateFormat(const String &value, uint8_t &format) {
  if (value == "weekday-day-month")
    format = CLOCK_DATE_FORMAT_WEEKDAY_DAY_MONTH;
  else if (value == "numeric")
    format = CLOCK_DATE_FORMAT_NUMERIC;
  else if (value == "day-month-year")
    format = CLOCK_DATE_FORMAT_DAY_MONTH_YEAR;
  else if (value == "weekday-day-month-year")
    format = CLOCK_DATE_FORMAT_WEEKDAY_DAY_MONTH_YEAR;
  else if (value == "day-month")
    format = CLOCK_DATE_FORMAT_DAY_MONTH;
  else if (value == "hidden")
    format = CLOCK_DATE_FORMAT_HIDDEN;
  else
    return false;
  return true;
}

const __FlashStringHelper *dateFormatName(uint8_t format) {
  if (format == CLOCK_DATE_FORMAT_NUMERIC) return F("numeric");
  if (format == CLOCK_DATE_FORMAT_DAY_MONTH_YEAR)
    return F("day-month-year");
  if (format == CLOCK_DATE_FORMAT_WEEKDAY_DAY_MONTH_YEAR)
    return F("weekday-day-month-year");
  if (format == CLOCK_DATE_FORMAT_DAY_MONTH) return F("day-month");
  if (format == CLOCK_DATE_FORMAT_HIDDEN) return F("hidden");
  return F("weekday-day-month");
}

void radarRangeState(uint16_t &savedRadiusKm, uint16_t &activeRadiusKm) {
  savedRadiusKm = currentConfig().radarRadiusKm;
  activeRadiusKm = savedRadiusKm;
  if (currentRadarRangeStateCallback != nullptr)
    currentRadarRangeStateCallback(savedRadiusKm, activeRadiusKm);
}

bool readAppearanceFromRequest(ClockAppearanceConfig &appearance) {
  const String style = server.arg("clockStyle");
  if (style == "digital")
    appearance.style = CLOCK_STYLE_DIGITAL;
  else if (style == "analog")
    appearance.style = CLOCK_STYLE_ANALOG;
  else if (style == "values")
    appearance.style = CLOCK_STYLE_VALUES;
  else if (style == "retro")
    appearance.style = CLOCK_STYLE_RETRO_LCD;
  else
    return false;
  if (!parseHtmlColor(server.arg("analogToneColor"),
                      appearance.analogToneColor))
    return false;
  if (server.hasArg("analogHandToneColor")) {
    if (!parseHtmlColor(server.arg("analogHandToneColor"),
                        appearance.analogHandToneColor))
      return false;
  } else if (currentAppearanceStateCallback != nullptr) {
    ClockAppearanceConfig saved;
    ClockAppearanceConfig active;
    currentAppearanceStateCallback(saved, active);
    appearance.analogHandToneColor = active.analogHandToneColor;
  } else {
    appearance.analogHandToneColor = appearance.analogToneColor;
  }
  if (server.hasArg("analogCardinalAccentColor")) {
    if (!parseHtmlColor(server.arg("analogCardinalAccentColor"),
                        appearance.analogCardinalAccentColor))
      return false;
  } else if (currentAppearanceStateCallback != nullptr) {
    ClockAppearanceConfig saved;
    ClockAppearanceConfig active;
    currentAppearanceStateCallback(saved, active);
    appearance.analogCardinalAccentColor =
        active.analogCardinalAccentColor;
  }
  const String accents = server.arg("analogCardinalAccentsEnabled");
  if (accents != "0" && accents != "1") return false;
  appearance.analogCardinalAccentsEnabled = accents == "1";
  if (server.hasArg("analogOutlineHandsEnabled")) {
    const String outlineHands = server.arg("analogOutlineHandsEnabled");
    if (outlineHands != "0" && outlineHands != "1") return false;
    appearance.analogOutlineHandsEnabled = outlineHands == "1";
  } else if (currentAppearanceStateCallback != nullptr) {
    ClockAppearanceConfig saved;
    ClockAppearanceConfig active;
    currentAppearanceStateCallback(saved, active);
    appearance.analogOutlineHandsEnabled =
        active.analogOutlineHandsEnabled;
  }
  // Barevná výplň ciferníku a ručiček; starší stránka pole neposílá.
  struct TintedField {
    const char *name;
    bool ClockAppearanceConfig::*field;
  };
  static const TintedField TINTED_FIELDS[] = {
      {"analogTintedDialEnabled", &ClockAppearanceConfig::analogTintedDialEnabled},
      {"analogTintedHandsEnabled", &ClockAppearanceConfig::analogTintedHandsEnabled},
  };
  for (const TintedField &tinted : TINTED_FIELDS) {
    if (server.hasArg(tinted.name)) {
      const String value = server.arg(tinted.name);
      if (value != "0" && value != "1") return false;
      appearance.*tinted.field = value == "1";
    } else if (currentAppearanceStateCallback != nullptr) {
      ClockAppearanceConfig saved;
      ClockAppearanceConfig active;
      currentAppearanceStateCallback(saved, active);
      appearance.*tinted.field = active.*tinted.field;
    }
  }
  if (server.hasArg("analogMonochromeValuesEnabled")) {
    const String monochromeValues =
        server.arg("analogMonochromeValuesEnabled");
    if (monochromeValues != "0" && monochromeValues != "1") return false;
    appearance.analogMonochromeValuesEnabled = monochromeValues == "1";
  } else if (currentAppearanceStateCallback != nullptr) {
    ClockAppearanceConfig saved;
    ClockAppearanceConfig active;
    currentAppearanceStateCallback(saved, active);
    appearance.analogMonochromeValuesEnabled =
        active.analogMonochromeValuesEnabled;
  }
  if (server.hasArg("analogValuesAboveHandsEnabled")) {
    const String valuesAboveHands =
        server.arg("analogValuesAboveHandsEnabled");
    if (valuesAboveHands != "0" && valuesAboveHands != "1") return false;
    appearance.analogValuesAboveHandsEnabled = valuesAboveHands == "1";
  } else if (currentAppearanceStateCallback != nullptr) {
    ClockAppearanceConfig saved;
    ClockAppearanceConfig active;
    currentAppearanceStateCallback(saved, active);
    appearance.analogValuesAboveHandsEnabled =
        active.analogValuesAboveHandsEnabled;
  }
  if (server.hasArg("analogDateFormat")) {
    if (!parseDateFormat(server.arg("analogDateFormat"),
                         appearance.analogDateFormat))
      return false;
  } else if (currentAppearanceStateCallback != nullptr) {
    ClockAppearanceConfig saved;
    ClockAppearanceConfig active;
    currentAppearanceStateCallback(saved, active);
    appearance.analogDateFormat = active.analogDateFormat;
  }
  if (server.hasArg("analogDateColor")) {
    if (!parseHtmlColor(server.arg("analogDateColor"),
                        appearance.analogDateColor))
      return false;
  } else if (currentAppearanceStateCallback != nullptr) {
    ClockAppearanceConfig saved;
    ClockAppearanceConfig active;
    currentAppearanceStateCallback(saved, active);
    appearance.analogDateColor = active.analogDateColor;
  }
  if (server.hasArg("monochromeWeatherIconColor")) {
    if (!parseHtmlColor(server.arg("monochromeWeatherIconColor"),
                        appearance.monochromeWeatherIconColor))
      return false;
  } else if (currentAppearanceStateCallback != nullptr) {
    ClockAppearanceConfig saved;
    ClockAppearanceConfig active;
    currentAppearanceStateCallback(saved, active);
    appearance.monochromeWeatherIconColor =
        active.monochromeWeatherIconColor;
  }
  return true;
}

void appearanceState(ClockAppearanceConfig &saved,
                     ClockAppearanceConfig &active) {
  saved = ClockAppearanceConfig{};
  active = saved;
  if (currentAppearanceStateCallback != nullptr)
    currentAppearanceStateCallback(saved, active);
}

String normalizedUrl(String url) {
  url.trim();
  while (url.endsWith("/")) url.remove(url.length() - 1);
  return url;
}

// Kalendáře, které agenda zná, pro výběr na webu: [{"name":"…","private":true}].
void appendAgendaCalendarsJson(String &result,
                               const AgendaAvailableCalendars &calendars) {
  result += '[';
  for (size_t index = 0; index < calendars.count; ++index) {
    if (index > 0) result += ',';
    result += F("{\"name\":\"");
    result += jsonEscape(calendars.names[index]);
    result += F("\",\"private\":");
    result += calendars.isPrivate[index] ? F("true") : F("false");
    result += '}';
  }
  result += ']';
}

// Maska schovaných kalendářů z formuláře. Prázdná nebo neplatná hodnota
// vrací false a volající nechá uloženou masku beze změny.
bool parseAgendaHiddenMask(const String &value, uint32_t &mask) {
  if (value.isEmpty() || value.length() > 10) return false;
  uint64_t parsed = 0;
  for (size_t index = 0; index < value.length(); ++index) {
    const char digit = value[index];
    if (digit < '0' || digit > '9') return false;
    parsed = parsed * 10 + static_cast<uint64_t>(digit - '0');
  }
  if (parsed > UINT32_MAX) return false;
  mask = static_cast<uint32_t>(parsed);
  return true;
}

const char *normalizedRoomIcon(const String &icon) {
  static const char *icons[] = {"weather", "home", "living-room", "bedroom",
                                "kitchen", "none"};
  for (const char *candidate : icons) {
    if (icon == candidate) return candidate;
  }
  return "home";
}

bool validHomeAssistantUrl(const String &url) {
  return url.length() == 0 || url.startsWith("http://") ||
         url.startsWith("https://");
}


bool serverFormHas(void *, const String &name) { return server.hasArg(name); }
String serverFormGet(void *, const String &name) { return server.arg(name); }

ConfigurationFormSource serverFormSource() {
  return ConfigurationFormSource{serverFormHas, serverFormGet, nullptr};
}

bool readColorScaleFromForm(const String &fieldPrefix,
                            ClockMetricColorScale &scale) {
  const ConfigurationFormSource source = serverFormSource();
  return readColorScaleFromSource(source, fieldPrefix, scale);
}


void readMetricFromForm(const char *prefix, ClockMetricConfig &metric) {
  const String fieldPrefix(prefix);
  metric.custom = server.arg(fieldPrefix + "Mode") == "custom";
  clockConfigCopy(metric.entityId, sizeof(metric.entityId),
                  server.arg(fieldPrefix + "Entity"));
  if (metric.custom) {
    clockConfigCopy(metric.preset, sizeof(metric.preset), "custom");
    clockConfigCopy(metric.name, sizeof(metric.name),
                    server.arg(fieldPrefix + "Name"));
    clockConfigCopy(metric.suffix, sizeof(metric.suffix),
                    server.arg(fieldPrefix + "Suffix"));
  } else {
    applyMetricPreset(metric, server.arg(fieldPrefix + "Preset"));
  }
  metric.decimals =
      constrain(server.arg(fieldPrefix + "Decimals").toInt(), 0, 2);
}

bool readValueSlotFromForm(size_t index, ClockValueSlotConfig &slot) {
  const ConfigurationFormSource source = serverFormSource();
  return readValueSlotFromSource(source, index, slot) !=
         ValueSlotFormResult::InvalidColorScale;
}

void readValueSlotBatteryFromForm(size_t index, char *entityId,
                                  size_t capacity) {
  const ConfigurationFormSource source = serverFormSource();
  readValueSlotBatteryFromSource(source, index, entityId, capacity);
}

void readSideFromForm(const char *prefix, ClockSideConfig &side,
                      ClockSideValueConfig &valueConfig) {
  const String fieldPrefix(prefix);
  valueConfig.custom = server.arg(fieldPrefix + "Mode") == "custom";
  clockConfigCopy(side.temperatureEntityId,
                  sizeof(side.temperatureEntityId),
                  server.arg(fieldPrefix + "Entity"));
  if (valueConfig.custom) {
    clockConfigCopy(valueConfig.preset, sizeof(valueConfig.preset), "custom");
    clockConfigCopy(side.name, sizeof(side.name),
                    server.arg(fieldPrefix + "Name"));
    clockConfigCopy(valueConfig.suffix, sizeof(valueConfig.suffix),
                    server.arg(fieldPrefix + "Suffix"));
  } else {
    ClockMetricConfig presetConfig;
    applyMetricPreset(presetConfig, server.arg(fieldPrefix + "Preset"));
    clockConfigCopy(valueConfig.preset, sizeof(valueConfig.preset),
                    presetConfig.preset);
    clockConfigCopy(side.name, sizeof(side.name), presetConfig.name);
    clockConfigCopy(valueConfig.suffix, sizeof(valueConfig.suffix),
                    presetConfig.suffix);
  }
  if (side.name[0] == '\0') {
    clockConfigCopy(side.name, sizeof(side.name), "HODNOTA");
  }
  valueConfig.decimals =
      constrain(server.arg(fieldPrefix + "Decimals").toInt(), 0, 2);
  clockConfigCopy(side.icon, sizeof(side.icon),
                  normalizedRoomIcon(server.arg(fieldPrefix + "Icon")));
}

template <typename Client>
bool beginHomeAssistantRequest(HTTPClient &http, Client &client,
                               const String &url, const String &path,
                               const String &token) {
  http.setConnectTimeout(4000);
  http.setTimeout(8000);
  if (!http.begin(client, normalizedUrl(url) + path)) return false;
  http.addHeader(F("Authorization"), String(F("Bearer ")) + token);
  http.addHeader(F("Accept"), F("application/json"));
  return true;
}

template <typename Client>
int testHomeAssistant(Client &client, const String &url, const String &token,
                      const String &entityId) {
  HTTPClient http;
  const String path = entityId.isEmpty()
                          ? String(F("/api/"))
                          : String(F("/api/states/")) + entityId;
  if (!beginHomeAssistantRequest(http, client, url, path, token)) {
    return HTTPC_ERROR_CONNECTION_REFUSED;
  }
  const int status = http.GET();
  http.end();
  return status;
}

void resolveConnectionInput(String &url, String &token) {
  const ClockConfig &config = currentConfig();
  url = normalizedUrl(server.arg("haUrl"));
  token = server.arg("haToken");
  const String storedUrl = normalizedUrl(config.homeAssistantUrl);
  if (token.isEmpty() &&
      homeAssistantMayReuseStoredToken(url.c_str(), storedUrl.c_str())) {
    token = config.homeAssistantToken;
  }
  if (url.isEmpty()) url = storedUrl;
}

void handleRoot() {
  persistBrowserLanguageIfUnset();
  addSecurityHeaders();
  if (webActive) {
    extendWebAvailability();
    const bool locked = webPasswordEnabled && !webSessionAuthenticated();
    sendCompressedPage(PSTR("text/html; charset=utf-8"),
                       locked ? LOGIN_PAGE_GZIP : CONFIGURATION_PAGE_GZIP,
                       locked ? sizeof(LOGIN_PAGE_GZIP)
                              : sizeof(CONFIGURATION_PAGE_GZIP));
  } else {
    sendCompressedPage(PSTR("text/html; charset=utf-8"), DIAGNOSTIC_PAGE_GZIP,
                       sizeof(DIAGNOSTIC_PAGE_GZIP));
  }
}

void handleDiagnosticPage() {
  persistBrowserLanguageIfUnset();
  addSecurityHeaders();
  sendCompressedPage(PSTR("text/html; charset=utf-8"), DIAGNOSTIC_PAGE_GZIP,
                     sizeof(DIAGNOSTIC_PAGE_GZIP));
}

bool requestOriginAllowed() {
  const String origin = server.header("Origin");
  if (origin.isEmpty()) return true;
  return origin == String(F("http://")) + server.hostHeader();
}

bool requireConfigurationAccess() {
  if (!webActive) {
    sendError(423, F("Konfigurace je zamčená. Aktivuj ji na displeji hodin."));
    return false;
  }
  if (server.method() != HTTP_GET && !requestOriginAllowed()) {
    sendError(403, F("Požadavek z cizí webové stránky byl odmítnut."));
    return false;
  }
  if (webPasswordEnabled && !webSessionAuthenticated()) {
    sendError(401, F("Nastavení je chráněné heslem. Přihlas se znovu."));
    return false;
  }
  extendWebAvailability();
  return true;
}

// Každý špatný pokus o heslo prodlouží čekání, ať jde o přihlášení, změnu
// hesla, nebo zálohu - jinak by se heslo dalo hádat přes jinou cestu.
void registerFailedPasswordAttempt() {
  if (failedLoginAttempts < 8) ++failedLoginAttempts;
  const uint8_t exponent = failedLoginAttempts > 5
                               ? 4
                               : failedLoginAttempts - 1;
  loginBlockedUntil = millis() + (1000UL << exponent);
}

// Ověří heslo webu z pole formuláře. Přihlášení samo nestačí na změnu ani
// vypnutí hesla: jinak by si kdokoli u opuštěného prohlížeče heslo přepsal.
// Při chybě odešle odpověď a vrátí false.
bool verifyWebPassword(const String &password) {
  if (!webPasswordEnabled) {
    sendError(409, F("Hodiny zatím nemají heslo. Nastav ho v záložce Systém."));
    return false;
  }
  if (deadlinePending(loginBlockedUntil)) {
    sendError(429, F("Příliš mnoho pokusů. Zkus to za chvíli znovu."));
    return false;
  }
  if (!webPasswordMatches(password)) {
    registerFailedPasswordAttempt();
    sendError(401, F("Heslo webu není správné."));
    return false;
  }
  failedLoginAttempts = 0;
  loginBlockedUntil = 0;
  return true;
}

void handleWebLogin() {
  if (!webActive) {
    sendError(423, F("Konfigurace je zamčená. Aktivuj ji na displeji hodin."));
    return;
  }
  if (!requestOriginAllowed()) {
    sendError(403, F("Požadavek z cizí webové stránky byl odmítnut."));
    return;
  }
  extendWebAvailability();
  if (!verifyWebPassword(server.arg("password"))) return;
  issueWebSession();
  sendJson(200, F("{\"ok\":true}"));
}

void handleWebPassword() {
  if (relayedRequest()) {
    sendError(403, F("Heslo webu jde změnit jen v domácí síti přímo na hodinách."));
    return;
  }
  const String action = server.arg("action");
  const bool expectedAction =
      (!webPasswordEnabled && action == "set") ||
      (webPasswordEnabled && (action == "change" || action == "clear"));
  if (!expectedAction) {
    sendError(409, webPasswordEnabled
                       ? F("Heslo už je nastavené. Použij Změnit.")
                       : F("Heslo zatím není nastavené. Použij Nastavit."));
    return;
  }
  if (webPasswordEnabled &&
      !verifyWebPassword(server.arg("currentPassword")))
    return;

  if (action == "clear") {
    if (!eraseWebPassword()) {
      sendError(500, F("Heslo se nepodařilo vymazat z paměti."));
      return;
    }
    clearWebSessions();
    expireWebSessionCookie();
    sendJson(200, F("{\"ok\":true,\"configured\":false}"));
    return;
  }

  const String password = server.arg("password");
  if (!validNewWebPassword(password)) {
    sendError(400, F("Heslo musí mít 8 až 64 znaků."));
    return;
  }
  if (!persistWebPassword(password)) {
    sendError(500, F("Heslo se nepodařilo uložit do paměti."));
    return;
  }
  clearWebSessions();
  issueWebSession();
  sendJson(200, F("{\"ok\":true,\"configured\":true}"));
}

// Deska a její schopnosti (BOARD_PROFILE). Stránka podle nich schová nebo
// přepíše pole, která na téhle desce nic nedělají; uložené hodnoty se dál
// posílají beze změny, aby záloha přenesená na druhou desku nic neztratila.
void appendBoardJson(String &result) {
  result += F(",\"board\":{\"id\":\"");
  result += BOARD_PROFILE.id;
  result += F("\",\"name\":\"");
  result += BOARD_NAME;
  result += F("\",\"caps\":{\"roundScreen\":");
  result += BOARD_PROFILE.roundScreen ? F("true") : F("false");
  result += F(",\"backlightDimmable\":");
  result += BOARD_PROFILE.backlightDimmable ? F("true") : F("false");
  result += F(",\"skyScreen\":");
  result += BOARD_PROFILE.skyScreen ? F("true") : F("false");
  result += F(",\"rssItemCount\":");
  result += BOARD_PROFILE.rssItemCountHonoured ? F("true") : F("false");
  result += F(",\"roundClockFace\":");
  result += BOARD_PROFILE.roundClockFace ? F("true") : F("false");
  result += F(",\"forecastHours\":");
  result += BOARD_PROFILE.forecastAheadHours;
  result += F(",\"radarRanges\":[");
  for (uint8_t index = 0; index < BOARD_PROFILE.radarRangeCount; ++index) {
    if (index > 0) result += ',';
    result += BOARD_PROFILE.radarRanges[index];
  }
  result += F("]}}");
}

void handleGetConfig() {
  extendWebAvailability();
  const ClockConfig &config = currentConfig();
  uint16_t savedRadarRadiusKm = config.radarRadiusKm;
  uint16_t activeRadarRadiusKm = config.radarRadiusKm;
  radarRangeState(savedRadarRadiusKm, activeRadarRadiusKm);
  ClockAppearanceConfig savedAppearance;
  ClockAppearanceConfig activeAppearance;
  appearanceState(savedAppearance, activeAppearance);
  String result;
  // Naměřená odpověď má přes 5,5 kB a s delšími názvy entit, jmény devíti
  // hodnot a barevnými škálami ještě roste. Rezervace 5000 B ji nepokryla,
  // takže se řetězec uprostřed skládání realokoval - a na roztříštěné vnitřní
  // haldě (při běžícím radaru klesá největší volný blok pod 12 kB) realokace
  // selže. String pak tiše přestane přijímat další text, prohlížeč dostane
  // useknutý JSON a zůstane viset na „Načítám konfiguraci“.
  if (!result.reserve(8192)) {
    sendError(503, F("Na odpověď s konfigurací nezbyla paměť. Zkus to znovu."));
    return;
  }
  result = F("{\"ok\":true,\"homeAssistantUrl\":\"");
  result += jsonEscape(config.homeAssistantUrl);
  result += F("\",\"saveConfirmationId\":\"");
  result += lastSaveConfirmationId;
  result += F("\",\"tokenConfigured\":");
  result += config.homeAssistantToken[0] == '\0' ? F("false") : F("true");
  result += F(",\"tmepKeyConfigured\":");
  result += config.tmepExportId[0] == '\0' || config.tmepExportKey[0] == '\0'
                ? F("false")
                : F("true");
  result += F(",\"webPasswordConfigured\":");
  result += webPasswordEnabled ? F("true") : F("false");
  // Adresa serveru pro zálohy nese heslo, takže se na web vrací jen bez něj.
  result += F(",\"settingsShareConfigured\":");
  result += settingsShareUrl[0] != '\0' ? F("true") : F("false");
  result += F(",\"settingsShareUrl\":\"");
  result += jsonEscape(settingsShareDisplayUrl(settingsShareUrl).c_str());
  result += '"';
  result += F(",\"dataSource\":\"");
  result += config.dataSource == CLOCK_DATA_SOURCE_HOME_ASSISTANT
                ? F("home-assistant")
                : F("open-meteo");
  result += F("\",\"language\":\"");
  result += config.language == CLOCK_LANGUAGE_ENGLISH ? F("en") : F("cs");
  result += F("\",\"openMeteoCity\":\"");
  result += jsonEscape(config.openMeteoCity);
  result += F("\",\"openMeteoLatitude\":");
  result += String(config.openMeteoLatitude, 5);
  result += F(",\"openMeteoLongitude\":");
  result += String(config.openMeteoLongitude, 5);
  result += F(",\"openMeteoCountry\":\"");
  result += clockConfigRadarAvailable(config) ? F("CZ") : F("OTHER");
  result += F("\",\"radarAvailable\":");
  result += clockConfigRadarAvailable(config) ? F("true") : F("false");
  appendBoardJson(result);
  result += F(",\"radarRadiusKm\":");
  result += savedRadarRadiusKm;
  result += F(",\"radarActiveRadiusKm\":");
  result += activeRadarRadiusKm;
  result += F(",\"radarFrameCount\":");
  result += config.radarFrameCount;
  result += F(",\"radarMapOpacity\":");
  result += config.radarMapOpacity;
  result += F(",\"radarPauseSeconds\":");
  result += config.radarPauseSeconds;
  result += F(",\"radarLegend\":");
  result += config.radarLegend ? F("true") : F("false");
  result += F(",\"radarPrecipitation\":");
  result += config.radarPrecipitation ? F("true") : F("false");
  result += F(",\"radarSource\":\"");
  result += config.radarSource == CLOCK_RADAR_SOURCE_RAINVIEWER
                ? F("rainviewer")
                : config.radarSource == CLOCK_RADAR_SOURCE_CHMI_MASKED
                      ? F("chmi-masked")
                      : F("chmi");
  result += F("\"");
  result += F(",\"radarStatusLine\":");
  result += config.radarStatusLine ? F("true") : F("false");
  result += F(",\"radarStatusTemperatureEntityId\":\"");
  result += jsonEscape(config.radarStatusTemperatureEntityId);
  result += F("\"");
  result += F(",\"automaticRadarRotation\":");
  result += config.automaticRadarRotation ? F("true") : F("false");
  result += F(",\"clockDisplaySeconds\":");
  result += config.clockDisplaySeconds;
  result += F(",\"radarDisplaySeconds\":");
  result += config.radarDisplaySeconds;
  result += F(",\"rssEnabled\":");
  result += config.rss.enabled ? F("true") : F("false");
  result += F(",\"rssUrl\":\"");
  result += jsonEscape(config.rss.url);
  result += F("\",\"rssItemCount\":");
  result += config.rss.itemCount;
  result += F(",\"rssRefreshMinutes\":");
  result += config.rss.refreshMinutes;
  result += F(",\"rssDisplaySeconds\":");
  result += config.rss.displaySeconds;
  result += F(",\"rssAutomaticRotation\":");
  result += config.rss.automaticRotation ? F("true") : F("false");
  result += F(",\"agendaEnabled\":");
  result += config.agenda.enabled ? F("true") : F("false");
  result += F(",\"agendaUrl\":\"");
  result += jsonEscape(config.agenda.url);
  result += F("\",\"agendaRefreshMinutes\":");
  result += config.agenda.refreshMinutes;
  result += F(",\"agendaDisplaySeconds\":");
  result += config.agenda.displaySeconds;
  result += F(",\"agendaAutomaticRotation\":");
  result += config.agenda.automaticRotation ? F("true") : F("false");
  result += F(",\"lightningEnabled\":");
  result += config.lightning.enabled ? F("true") : F("false");
  result += F(",\"lightningUrl\":\"");
  result += jsonEscape(config.lightning.url);
  result += F("\",\"lightningRadarOverlay\":");
  result += config.lightning.radarOverlay ? F("true") : F("false");
  result += F(",\"lightningClockAlert\":");
  result += config.lightning.clockAlert ? F("true") : F("false");
  result += F(",\"lightningAlarmRadiusKm\":");
  result += config.lightning.alarmRadiusKm;
  result += F(",\"lightningAlarmMinutes\":");
  result += config.lightning.alarmMinutes;
  result += F(",\"lightningSwitchToRadar\":");
  result += config.radarAlerts.lightningSwitch ? F("true") : F("false");
  result += F(",\"lightningHoldMinutes\":");
  result += config.radarAlerts.lightningHoldMinutes;
  result += F(",\"lightningCooldownMinutes\":");
  result += config.radarAlerts.lightningCooldownMinutes;
  result += F(",\"lightningQuietAtNight\":");
  result += config.radarAlerts.lightningQuietAtNight ? F("true") : F("false");
  result += F(",\"radarAlertReturn\":");
  result += config.radarAlerts.returnToPrevious ? F("true") : F("false");
  result += F(",\"radarAlertKeepRainKm\":");
  result += config.radarAlerts.keepWhileRainKm;
  result += F(",\"rainAlertEnabled\":");
  result += config.rainAlert.enabled ? F("true") : F("false");
  result += F(",\"rainAlertUrl\":\"");
  result += jsonEscape(config.rainAlert.url);
  result += F("\",\"rainAlertHorizonMinutes\":");
  result += config.rainAlert.horizonMinutes;
  result += F(",\"rainAlertMinimumDbz\":");
  result += config.rainAlert.minimumDbz;
  result += F(",\"rainAlertRadiusKm\":");
  result += config.rainAlert.radiusKm;
  result += F(",\"rainAlertHoldMinutes\":");
  result += config.rainAlert.holdMinutes;
  result += F(",\"rainAlertCooldownMinutes\":");
  result += config.rainAlert.cooldownMinutes;
  result += F(",\"rainAlertRefreshMinutes\":");
  result += config.rainAlert.refreshMinutes;
  result += F(",\"rainAlertQuietAtNight\":");
  result += config.rainAlert.quietAtNight ? F("true") : F("false");
  result += F(",\"warningsEnabled\":");
  result += config.warnings.enabled ? F("true") : F("false");
  result += F(",\"warningsUrl\":\"");
  result += jsonEscape(config.warnings.url);
  result += F("\",\"warningsMinimumLevel\":");
  result += config.warnings.minimumLevel;
  result += F(",\"warningsSwitchLevel\":");
  result += config.warnings.switchLevel;
  result += F(",\"warningsHoldMinutes\":");
  result += config.warnings.holdMinutes;
  result += F(",\"warningsRefreshMinutes\":");
  result += config.warnings.refreshMinutes;
  result += F(",\"warningsQuietAtNight\":");
  result += config.warnings.quietAtNight ? F("true") : F("false");
  {
    // Co hodiny naposledy slyšely od serveru výstrah: web podle toho ukáže
    // ORP a počet výstrah, takže je vidět, že adresa i poloha sedí. Stav nese
    // seznam výstrah (kolem 700 bajtů), proto na haldě v PSRAM.
    void *memory = heap_caps_calloc(1, sizeof(WeatherWarningStatus),
                                    MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (memory != nullptr) {
      WeatherWarningStatus *status = new (memory) WeatherWarningStatus();
      weatherWarningServiceStatus(*status);
      result += F(",\"warningsMessage\":\"");
      result += jsonEscape(status->message);
      result += F("\",\"warningsArea\":\"");
      if (status->ready) result += jsonEscape(status->feed.area);
      result += F("\",\"warningsCount\":");
      uint8_t count = 0;
      const time_t now = time(nullptr);
      for (size_t index = 0; status->ready && index < status->feed.count; ++index)
        if (weatherWarningRelevant(status->feed.items[index], now)) ++count;
      result += count;
      status->~WeatherWarningStatus();
      heap_caps_free(memory);
    }
  }
  result += F(",\"nightSkyEnabled\":");
  result += config.nightSky.enabled ? F("true") : F("false");
  result += F(",\"nightSkyAuroraAlert\":");
  result += config.nightSky.auroraAlert ? F("true") : F("false");
  result += F(",\"nightSkyAuroraKp\":");
  result += config.nightSky.auroraKp;
  result += F(",\"nightSkyHideEvents\":");
  result += config.nightSky.hideEvents ? F("true") : F("false");
  result += F(",\"nightSkyHoldMinutes\":");
  result += config.nightSky.holdMinutes;
  result += F(",\"nightSkyCooldownMinutes\":");
  result += config.nightSky.cooldownMinutes;
  result += F(",\"pushAlertsUrl\":\"");
  result += jsonEscape(config.pushAlerts.url);
  result += '"';
  {
    // Nastavení domácnosti tak, jak ho hodiny naposledy přečetly ze serveru.
    // Otevřená stránka si řekne o čerstvé; přijde s dalším načtením.
    pushAlertsServiceRefresh();
    char message[80];
    pushAlertsServiceMessage(message, sizeof(message));
    result += F(",\"pushAlertsMessage\":\"");
    result += jsonEscape(message);
    result += '"';
    PushAlertsServerSettings alerts;
    pushAlertsServiceSettings(alerts);
    const auto flag = [](bool value) { return value ? F("true") : F("false"); };
    result += F(",\"pushAlertsServer\":{\"known\":");
    result += flag(alerts.known);
    result += F(",\"portal\":\"");
    result += jsonEscape(alerts.portal);
    result += F("\",\"rain\":");
    result += flag(alerts.rain);
    result += F(",\"rainLead\":");
    result += alerts.rainLeadMinutes;
    result += F(",\"rainDbz\":");
    result += alerts.rainMinimumDbz;
    result += F(",\"rainRadius\":");
    result += alerts.rainRadiusKm;
    result += F(",\"military\":");
    result += flag(alerts.military);
    result += F(",\"militaryRadius\":");
    result += alerts.militaryRadiusKm;
    result += F(",\"rare\":");
    result += flag(alerts.rare);
    result += F(",\"rareRadius\":");
    result += alerts.rareRadiusKm;
    result += F(",\"low\":");
    result += flag(alerts.low);
    result += F(",\"lowDistance\":");
    result += alerts.lowDistanceM;
    result += F(",\"lowHeight\":");
    result += alerts.lowHeightM;
    result += F(",\"circling\":");
    result += flag(alerts.circling);
    result += F(",\"circlingRadius\":");
    result += alerts.circlingRadiusKm;
    result += F(",\"warnings\":");
    result += flag(alerts.warnings);
    result += F(",\"warningsLevel\":");
    result += alerts.warningsLevel;
    result += F(",\"quietFrom\":");
    result += alerts.quietFromHour;
    result += F(",\"quietTo\":");
    result += alerts.quietToHour;
    result += '}';
  }
  result += F(",\"skyEnabled\":");
  result += config.sky.enabled ? F("true") : F("false");
  result += F(",\"skyAutomaticRotation\":");
  result += config.sky.automaticRotation ? F("true") : F("false");
  result += F(",\"skyDisplaySeconds\":");
  result += config.sky.displaySeconds;
  result += F(",\"schoolEnabled\":");
  result += config.school.enabled ? F("true") : F("false");
  result += F(",\"schoolUrl\":\"");
  result += jsonEscape(config.school.url);
  result += F("\",\"schoolShowHomework\":");
  result += config.school.showHomework ? F("true") : F("false");
  result += F(",\"schoolMealNextDayHour\":");
  result += config.school.mealNextDayHour;
  result += F(",\"schoolRefreshMinutes\":");
  result += config.school.refreshMinutes;
  result += F(",\"schoolDisplaySeconds\":");
  result += config.school.displaySeconds;
  result += F(",\"schoolAutomaticRotation\":");
  result += config.school.automaticRotation ? F("true") : F("false");
  result += F(",\"satellitesEnabled\":");
  result += config.satellites.enabled ? F("true") : F("false");
  result += F(",\"satellitesUrl\":\"");
  result += jsonEscape(config.satellites.url);
  result += F("\",\"satellitesGroups\":\"");
  result += satelliteGroupsText(config.satellites.groups);
  result += F("\",\"satellitesMinElevation\":");
  result += config.satellites.minElevationDeg;
  result += F(",\"satellitesRefreshSeconds\":");
  result += config.satellites.refreshSeconds;
  result += F(",\"satellitesTopBearing\":");
  result += config.satellites.topBearingDeg;
  result += F(",\"satellitesShowTracks\":");
  result += config.satellites.showTracks ? F("true") : F("false");
  result += F(",\"satellitesDisplaySeconds\":");
  result += config.satellites.displaySeconds;
  result += F(",\"satellitesAutomaticRotation\":");
  result += config.satellites.automaticRotation ? F("true") : F("false");
  result += F(",\"trafficEnabled\":");
  result += config.traffic.enabled ? F("true") : F("false");
  result += F(",\"trafficUrl\":\"");
  result += jsonEscape(config.traffic.url);
  result += F("\",\"trafficDisplaySeconds\":");
  result += config.traffic.displaySeconds;
  result += F(",\"trafficAutomaticRotation\":");
  result += config.traffic.automaticRotation ? F("true") : F("false");
  result += F(",\"controlsEnabled\":");
  result += config.controls.enabled ? F("true") : F("false");
  result += F(",\"controlsLabel\":\"");
  result += jsonEscape(config.controls.label);
  result += F("\",\"controlsDisplaySeconds\":");
  result += config.controls.displaySeconds;
  result += F(",\"controlsAutomaticRotation\":");
  result += config.controls.automaticRotation ? F("true") : F("false");
  const ClockFamilyNewsConfig &family = config.familyNews;
  result += F(",\"familyEnabled\":");
  result += family.enabled ? F("true") : F("false");
  result += F(",\"familyUrl\":\"");
  result += jsonEscape(family.url);
  result += F("\",\"familyDisplaySeconds\":");
  result += family.displaySeconds;
  result += F(",\"familyAutomaticRotation\":");
  result += family.automaticRotation ? F("true") : F("false");
  result += F(",\"familyTrees\":");
  result += family.trees;
  // Jména stromů zná server; dokud se nestáhla, pole je prázdné.
  result += F(",\"familyTreeNames\":[");
  familyNewsServiceVisit(
      [](const FamilyNewsData &data, void *context) {
        String &output = *static_cast<String *>(context);
        for (uint8_t index = 0; index < data.treeCount; ++index) {
          if (index > 0) output += ',';
          output += '"';
          output += jsonEscape(data.trees[index]);
          output += '"';
        }
      },
      &result);
  result += F("],\"familyAutoOpen\":");
  result += family.autoOpen ? F("true") : F("false");
  result += F(",\"familyOpenMode\":");
  result += family.openMode;
  result += F(",\"familyMinIntervalHours\":");
  result += family.minIntervalHours;
  result += F(",\"familyDailyMinute\":");
  result += family.dailyMinute;
  result += F(",\"familyHoldSeconds\":");
  result += family.holdSeconds;
  result += F(",\"familyQuietAtNight\":");
  result += family.quietAtNight ? F("true") : F("false");
  result += F(",\"familyImportantOnly\":");
  result += family.importantOnly ? F("true") : F("false");
  result += F(",\"agendaHiddenCalendars\":");
  result += config.agendaCalendars.hiddenMask;
  // Heslo samo se nevrací nikdy, stejně jako token Home Assistantu.
  result += F(",\"agendaPrivateKeyConfigured\":");
  result += config.agendaCalendars.privateKey[0] == '\0' ? F("false")
                                                         : F("true");
  {
    AgendaAvailableCalendars calendars;
    agendaServiceAvailableCalendars(calendars);
    result += F(",\"agendaCalendars\":");
    appendAgendaCalendarsJson(result, calendars);
  }
  result += F(",\"historyUrl\":\"");
  result += jsonEscape(config.historyUrl);
  result += F("\"");
  result += F(",\"forecastEnabled\":");
  result += config.forecast.enabled ? F("true") : F("false");
  result += F(",\"forecastRefreshMinutes\":");
  result += config.forecast.refreshMinutes;
  result += F(",\"forecastDisplaySeconds\":");
  result += config.forecast.displaySeconds;
  result += F(",\"forecastAutomaticRotation\":");
  result += config.forecast.automaticRotation ? F("true") : F("false");
  result += F(",\"planesEnabled\":");
  result += config.planes.enabled ? F("true") : F("false");
  result += F(",\"planesRange\":");
  result += config.planes.rangeIndex;
  result += F(",\"planesRefreshSeconds\":");
  result += config.planes.refreshSeconds;
  result += F(",\"planesTopBearing\":");
  result += config.planes.topBearingDeg;
  result += F(",\"planesAltitudeMinFt\":");
  result += config.planes.altitudeMinFt;
  result += F(",\"planesAltitudeMaxFt\":");
  result += config.planes.altitudeMaxFt;
  result += F(",\"planesOnlyWithCallsign\":");
  result += config.planes.onlyWithCallsign ? F("true") : F("false");
  result += F(",\"planesSquawkAlert\":");
  result += config.planes.squawkAlert ? F("true") : F("false");
  result += F(",\"planesShowSondes\":");
  result += config.planesExtras.showSondes ? F("true") : F("false");
  result += F(",\"planesNearbyEnabled\":");
  result += config.planesExtras.nearbyEnabled ? F("true") : F("false");
  result += F(",\"planesNearbyRadiusKm\":");
  result += config.planesExtras.nearbyRadiusKm;
  result += F(",\"planesNearbyHoldSeconds\":");
  result += config.planesExtras.nearbyHoldSeconds;
  // Uložené obráceně (nearbyAtNight), na stránce jako "v noci nepřepínat".
  result += F(",\"planesNearbyQuietAtNight\":");
  result += config.planesExtras.nearbyAtNight ? F("false") : F("true");
  result += F(",\"planesNearbyAlertMode\":");
  result += config.planesExtras.nearbyAlertMode;
  result += F(",\"planesWindowEnabled\":");
  result += config.planesExtras.windowEnabled ? F("true") : F("false");
  result += F(",\"planesWindowDirection\":");
  result += config.planesExtras.windowDirection;
  result += F(",\"planesWindowWidth\":");
  result += config.planesExtras.windowWidthDeg;
  result += F(",\"planesWindowRangeKm\":");
  result += config.planesExtras.windowRangeKm;
  result += F(",\"planesMetricUnits\":");
  result += config.planes.metricUnits ? F("true") : F("false");
  result += F(",\"planesMapLabel\":\"");
  result += config.planesMapLabel == CLOCK_PLANE_MAP_LABEL_CALLSIGN
                ? F("callsign")
                : F("type");
  result += F("\"");
  result += F(",\"planesWatchCallsign\":\"");
  result += jsonEscape(config.planes.watchCallsign);
  result += F("\"");
  result += F(",\"planesFeedUrl\":\"");
  result += jsonEscape(config.planesFeedUrl);
  result += F("\"");
  result += F(",\"planesDisplaySeconds\":");
  result += config.planes.displaySeconds;
  result += F(",\"planesAutomaticRotation\":");
  result += config.planes.automaticRotation ? F("true") : F("false");
  // Pořadí obrazovek jde na web jako jména, ne čísla: pořadí v ClockConfig se
  // dá rozšířit, aniž by se rozešlo s tím, co si stránka pamatuje.
  result += F(",\"screenOrder\":[");
  for (size_t index = 0; index < CLOCK_SCREEN_ORDER_COUNT; ++index) {
    if (index > 0) result += ',';
    result += '"';
    result += clockScreenName(clockConfigScreenOrderSlot(config, index));
    result += '"';
  }
  result += ']';
  // Výchozí obrazovka a plán, obrazovky zase jménem. Vypnuté pravidlo nese
  // prázdné jméno.
  result += F(",\"startupScreen\":\"");
  result += clockScreenName(config.screenSchedule.startupScreen);
  result += F("\",\"screenSchedule\":[");
  for (size_t index = 0; index < CLOCK_SCREEN_SCHEDULE_COUNT; ++index) {
    const ClockScreenScheduleRule &rule = config.screenSchedule.rules[index];
    if (index > 0) result += ',';
    result += F("{\"screen\":\"");
    if (rule.screen < CLOCK_SCREEN_ORDER_COUNT)
      result += clockScreenName(rule.screen);
    result += F("\",\"startEvent\":\"");
    result += clockScheduleEventName(rule.startEvent);
    result += F("\",\"startValue\":");
    result += rule.startValue;
    result += F(",\"endEvent\":\"");
    result += clockScheduleEventName(rule.endEvent);
    result += F("\",\"endValue\":");
    result += rule.endValue;
    result += '}';
  }
  result += ']';
  // Co je na displeji právě teď; "settings", když je otevřené nastavení.
  if (currentScreenCallback != nullptr) {
    const uint8_t current = currentScreenCallback();
    result += F(",\"currentScreen\":\"");
    result += current < CLOCK_SCREEN_ORDER_COUNT ? clockScreenName(current)
                                                 : "settings";
    result += '"';
  }
  result += F(",\"clockStyle\":\"");
  result += clockStyleSlug(savedAppearance.style);
  result += F("\",\"activeClockStyle\":\"");
  result += clockStyleSlug(activeAppearance.style);
  result += F("\",\"analogToneColor\":\"");
  result += htmlColor(savedAppearance.analogToneColor);
  result += F("\",\"activeAnalogToneColor\":\"");
  result += htmlColor(activeAppearance.analogToneColor);
  result += F("\",\"analogHandToneColor\":\"");
  result += htmlColor(savedAppearance.analogHandToneColor);
  result += F("\",\"activeAnalogHandToneColor\":\"");
  result += htmlColor(activeAppearance.analogHandToneColor);
  result += F("\",\"analogCardinalAccentColor\":\"");
  result += htmlColor(savedAppearance.analogCardinalAccentColor);
  result += F("\",\"activeAnalogCardinalAccentColor\":\"");
  result += htmlColor(activeAppearance.analogCardinalAccentColor);
  result += F("\",\"analogDateFormat\":\"");
  result += dateFormatName(savedAppearance.analogDateFormat);
  result += F("\",\"activeAnalogDateFormat\":\"");
  result += dateFormatName(activeAppearance.analogDateFormat);
  result += F("\",\"analogDateColor\":\"");
  result += htmlColor(savedAppearance.analogDateColor);
  result += F("\",\"activeAnalogDateColor\":\"");
  result += htmlColor(activeAppearance.analogDateColor);
  result += F("\",\"analogCardinalAccentsEnabled\":");
  result += savedAppearance.analogCardinalAccentsEnabled ? F("true")
                                                         : F("false");
  result += F(",\"activeAnalogCardinalAccentsEnabled\":");
  result += activeAppearance.analogCardinalAccentsEnabled ? F("true")
                                                          : F("false");
  result += F(",\"analogOutlineHandsEnabled\":");
  result += savedAppearance.analogOutlineHandsEnabled ? F("true")
                                                       : F("false");
  result += F(",\"activeAnalogOutlineHandsEnabled\":");
  result += activeAppearance.analogOutlineHandsEnabled ? F("true")
                                                        : F("false");
  result += F(",\"analogTintedDialEnabled\":");
  result += savedAppearance.analogTintedDialEnabled ? F("true") : F("false");
  result += F(",\"activeAnalogTintedDialEnabled\":");
  result += activeAppearance.analogTintedDialEnabled ? F("true") : F("false");
  result += F(",\"analogTintedHandsEnabled\":");
  result += savedAppearance.analogTintedHandsEnabled ? F("true") : F("false");
  result += F(",\"activeAnalogTintedHandsEnabled\":");
  result += activeAppearance.analogTintedHandsEnabled ? F("true") : F("false");
  result += F(",\"analogMonochromeValuesEnabled\":");
  result += savedAppearance.analogMonochromeValuesEnabled ? F("true")
                                                           : F("false");
  result += F(",\"activeAnalogMonochromeValuesEnabled\":");
  result += activeAppearance.analogMonochromeValuesEnabled ? F("true")
                                                            : F("false");
  result += F(",\"analogValuesAboveHandsEnabled\":");
  result += savedAppearance.analogValuesAboveHandsEnabled ? F("true")
                                                           : F("false");
  result += F(",\"activeAnalogValuesAboveHandsEnabled\":");
  result += activeAppearance.analogValuesAboveHandsEnabled ? F("true")
                                                            : F("false");
  result += F(",\"monochromeWeatherIconColor\":\"");
  result += htmlColor(savedAppearance.monochromeWeatherIconColor);
  result += F("\",\"activeMonochromeWeatherIconColor\":\"");
  result += htmlColor(activeAppearance.monochromeWeatherIconColor);
  result += '"';
  result += F(",\"openMeteoSlots\":[");
  for (size_t index = 0; index < 4; ++index) {
    if (index > 0) result += ',';
    result += openMeteoSlotJson(config.openMeteoSlots[index],
                                config.tmepSlots[index]);
  }
  result += ']';
  result += F(",\"controlSecret\":\"");
  result += jsonEscape(controlSecret.c_str());
  result += F("\"");
  result += F(",\"weatherEntityId\":\"");
  result += jsonEscape(config.weatherEntityId);
  result += F("\",\"sunEntityId\":\"");
  result += jsonEscape(config.sunEntityId);
  result += F("\",\"dayNightLightEntityId\":\"");
  result += jsonEscape(config.dayNightLightEntityId);
  result += F("\",\"sunriseOffsetMinutes\":");
  result += static_cast<int>(config.sunriseOffsetMinutes);
  result += F(",\"sunsetOffsetMinutes\":");
  result += static_cast<int>(config.sunsetOffsetMinutes);
  uint64_t nextSunriseTimestamp = 0;
  uint64_t nextSunsetTimestamp = 0;
  if (sunTransitionTimesCallback != nullptr) {
    sunTransitionTimesCallback(nextSunriseTimestamp, nextSunsetTimestamp);
  }
  result += F(",\"nextSunriseTimestamp\":");
  result += static_cast<unsigned long>(nextSunriseTimestamp);
  result += F(",\"nextSunsetTimestamp\":");
  result += static_cast<unsigned long>(nextSunsetTimestamp);
  result += F(",\"animatedWeatherIcons\":");
  result += config.animatedWeatherIcons ? F("true") : F("false");
  result += F(",\"weatherIconStyle\":\"");
  if (config.weatherIconStyle == CLOCK_WEATHER_ICON_STYLE_FLAT) {
    result += F("flat");
  } else if (config.weatherIconStyle == CLOCK_WEATHER_ICON_STYLE_LINE) {
    result += F("line");
  } else {
    result += F("monochrome");
  }
  result += '"';
  result += F(",\"leftSide\":");
  result += sideJson(config.leftSide, config.leftValue);
  result += F(",\"rightSide\":");
  result += sideJson(config.rightSide, config.rightValue);
  result += F(",\"metricA\":");
  result += metricJson(config.metricA);
  result += F(",\"metricB\":");
  result += metricJson(config.metricB);
  result += F(",\"metricAColorScale\":");
  result += colorScaleJson(config.metricAColorScale);
  result += F(",\"metricBColorScale\":");
  result += colorScaleJson(config.metricBColorScale);
  result += F(",\"leftValueColorScale\":");
  result += colorScaleJson(config.leftValueColorScale);
  result += F(",\"rightValueColorScale\":");
  result += colorScaleJson(config.rightValueColorScale);
  result += F(",\"valueSlots\":[");
  for (size_t index = 0; index < CLOCK_VALUE_SLOT_COUNT; ++index) {
    if (index > 0) result += ',';
    result += valueSlotJson(clockConfigValueSlot(config, index),
                            clockConfigValueSlotBatteryEntityId(config, index));
  }
  result += ']';
  result += F(",\"dayBrightness\":");
  result += config.dayBrightness;
  result += F(",\"nightBrightness\":");
  result += config.nightBrightness;
  result += F(",\"automaticDayNight\":");
  result += config.automaticDayNight ? F("true") : F("false");
  result += F(",\"nightDisplayOff\":");
  result += config.displayExtras.nightDisplayOff ? F("true") : F("false");
  result += F(",\"nightWakeSeconds\":");
  result += config.displayExtras.nightWakeSeconds;
  result += F(",\"nightVisualMode\":\"");
  result += config.nightVisualMode == CLOCK_NIGHT_VISUAL_BRIGHTNESS_ONLY
                ? F("brightness")
                : F("red");
  result += '"';
  result += F(",\"automaticFirmwareUpdate\":");
  result += config.automaticFirmwareUpdate ? F("true") : F("false");
  result += F(",\"webMode\":\"");
  if (selectedWebMode == CONFIGURATION_WEB_ALWAYS)
    result += F("always");
  else if (selectedWebMode == CONFIGURATION_WEB_DISABLED)
    result += F("disabled");
  else
    result += F("timed");
  result += '"';
  // Název projde jen s písmeny, číslicemi a pomlčkou, escapovat není co.
  result += F(",\"deviceName\":\"");
  result += deviceName;
  result += F("\",\"defaultDeviceName\":\"");
  result += DEVICE_NAME_DEFAULT;
  result += '"';
  result += F(",\"timeColor\":\"");
  result += htmlColor(config.timeColor);
  result += F("\",\"timeColonEffect\":\"");
  if (config.timeColonEffect == CLOCK_TIME_COLON_FADE)
    result += F("fade");
  else if (config.timeColonEffect == CLOCK_TIME_COLON_BLINK)
    result += F("blink");
  else
    result += F("steady");
  result += '"';
  result += F(",\"showLeadingHourZero\":");
  result += config.showLeadingHourZero ? F("true") : F("false");
  result += F(",\"timeFont\":\"");
  if (config.timeFont == CLOCK_TIME_FONT_LIBERATION_SANS)
    result += F("liberation");
  else if (config.timeFont == CLOCK_TIME_FONT_LCD)
    result += F("lcd");
  else if (config.timeFont == CLOCK_TIME_FONT_DOTO)
    result += F("doto");
  else
    result += F("barlow");
  result += '"';
  result += facesJson(config.faces);
  result += F(",\"dateFormat\":\"");
  if (config.dateFormat == CLOCK_DATE_FORMAT_NUMERIC)
    result += F("numeric");
  else if (config.dateFormat == CLOCK_DATE_FORMAT_DAY_MONTH_YEAR)
    result += F("day-month-year");
  else if (config.dateFormat == CLOCK_DATE_FORMAT_WEEKDAY_DAY_MONTH_YEAR)
    result += F("weekday-day-month-year");
  else if (config.dateFormat == CLOCK_DATE_FORMAT_DAY_MONTH)
    result += F("day-month");
  else if (config.dateFormat == CLOCK_DATE_FORMAT_HIDDEN)
    result += F("hidden");
  else
    result += F("weekday-day-month");
  result += F("\",\"dateColor\":\"");
  result += htmlColor(config.dateColor);
  result += '"';
  result += F(",\"leftWeatherIconColor\":\"");
  result += htmlColor(config.leftWeatherIconColor);
  result += F("\",\"rightWeatherIconColor\":\"");
  result += htmlColor(config.rightWeatherIconColor);
  result += '"';
  result += F(",\"secondRingEnabled\":");
  result += config.secondRingEnabled ? F("true") : F("false");
  result += F(",\"secondEffect\":\"");
  if (config.secondEffect == CLOCK_SECOND_EFFECT_COMET)
    result += F("comet");
  else if (config.secondEffect == CLOCK_SECOND_EFFECT_LINE)
    result += F("line");
  else
    result += F("dots");
  result += '"';
  result += F(",\"secondRingBackgroundColor\":\"");
  result += htmlColor(config.secondRingBackgroundColor);
  result += '"';
  result += F(",\"secondRingBackgroundBrightness\":");
  result += config.secondRingBackgroundBrightness;
  result += F(",\"secondRingBackgroundDotSize\":");
  result += config.secondRingBackgroundDotSize;
  result += F(",\"secondDotSize\":");
  result += config.secondDotSize;
  result += F(",\"secondDotColor\":\"");
  result += htmlColor(config.secondDotColor);
  result += '"';
  result += F(",\"secondDotBrightness\":");
  result += config.secondDotBrightness;
  result += '}';
  // Kdyby přesto došla paměť, String zahodí konec bez varování. Neuzavřený
  // objekt raději nahradíme chybou, aby stránka ohlásila problém místo
  // nekonečného načítání.
  if (!result.endsWith("}")) {
    sendError(503, F("Odpověď s konfigurací se nevešla do paměti. Zkus to znovu."));
    return;
  }
  sendJson(200, result);
}

void handleSaveConfig() {
  ClockConfig &config = currentConfig();
  const String saveConfirmationId = server.arg("saveConfirmationId");
  if (!saveConfirmationId.isEmpty() &&
      !validSaveConfirmationId(saveConfirmationId)) {
    sendError(400, F("Identifikátor uložení není platný."));
    return;
  }
  const String language = server.arg("language");
  if (language == "cs")
    config.language = CLOCK_LANGUAGE_CZECH;
  else if (language == "en")
    config.language = CLOCK_LANGUAGE_ENGLISH;
  else {
    sendError(400, F("Jazyk není platný."));
    return;
  }
  const String dataSource = server.arg("dataSource");
  if (dataSource == "open-meteo")
    config.dataSource = CLOCK_DATA_SOURCE_OPEN_METEO;
  else if (dataSource == "home-assistant")
    config.dataSource = CLOCK_DATA_SOURCE_HOME_ASSISTANT;
  else {
    sendError(400, F("Zdroj dat není platný."));
    return;
  }
  String openMeteoCity = server.arg("openMeteoCity");
  openMeteoCity.trim();
  float openMeteoLatitude = 0;
  float openMeteoLongitude = 0;
  if (openMeteoCity.isEmpty() ||
      !parseFiniteFloat(server.arg("openMeteoLatitude"), openMeteoLatitude) ||
      !parseFiniteFloat(server.arg("openMeteoLongitude"), openMeteoLongitude) ||
      openMeteoLatitude < -90 || openMeteoLatitude > 90 ||
      openMeteoLongitude < -180 || openMeteoLongitude > 180) {
    sendError(400, F("Nejprve vyhledej platnou polohu zařízení."));
    return;
  }
  clockConfigCopy(config.openMeteoCity, sizeof(config.openMeteoCity),
                  openMeteoCity);
  config.openMeteoLatitude = openMeteoLatitude;
  config.openMeteoLongitude = openMeteoLongitude;
  String openMeteoCountry = server.arg("openMeteoCountry");
  openMeteoCountry.trim();
  openMeteoCountry.toUpperCase();
  if (openMeteoCountry == "CZ")
    config.openMeteoCountry = CLOCK_LOCATION_COUNTRY_CZECHIA;
  else if (openMeteoCountry == "OTHER" || openMeteoCountry.length() == 2)
    config.openMeteoCountry = CLOCK_LOCATION_COUNTRY_OTHER;
  else {
    sendError(400, F("Nejprve vyhledej platnou polohu zařízení."));
    return;
  }
  const int radarRadiusKm = server.arg("radarRadiusKm").toInt();
  if (!validRadarRadius(radarRadiusKm)) {
    sendError(400, F("Rozsah meteoradaru není platný."));
    return;
  }
  // Nula je "celá ČR" s pevným středem Česka; mimo něj by ukazovala cizí zemi.
  if (radarRadiusKm == 0 && !clockConfigWholeCountryRangeAvailable(config)) {
    sendError(400,
              F("Rozsah celé ČR je dostupný jen pro polohu v České republice."));
    return;
  }
  config.radarRadiusKm = static_cast<uint16_t>(radarRadiusKm);
  const int radarFrameCount = server.arg("radarFrameCount").toInt();
  if (radarFrameCount < 1 || radarFrameCount > 15) {
    sendError(400, F("Počet snímků meteoradaru musí být od 1 do 15."));
    return;
  }
  config.radarFrameCount = static_cast<uint8_t>(radarFrameCount);
  const int radarMapOpacity = server.arg("radarMapOpacity").toInt();
  if (radarMapOpacity < 0 || radarMapOpacity > 100) {
    sendError(400, F("Viditelnost mapy meteoradaru musí být od 0 do 100 %."));
    return;
  }
  config.radarMapOpacity = static_cast<uint8_t>(radarMapOpacity);
  const int radarPauseSeconds = server.arg("radarPauseSeconds").toInt();
  if (radarPauseSeconds < 0 || radarPauseSeconds > 30) {
    sendError(400, F("Pauza animace meteoradaru musí být od 0 do 30 sekund."));
    return;
  }
  config.radarPauseSeconds = static_cast<uint8_t>(radarPauseSeconds);
  config.radarLegend = server.arg("radarLegend") == "1";
  config.radarPrecipitation = server.arg("radarPrecipitation") == "1";
  config.radarStatusLine = server.arg("radarStatusLine") == "1";
  clockConfigCopy(config.radarStatusTemperatureEntityId,
                  sizeof(config.radarStatusTemperatureEntityId),
                  server.arg("radarStatusTemperatureEntityId"));
  const String radarSource = server.arg("radarSource");
  if (radarSource == "rainviewer") {
    config.radarSource = CLOCK_RADAR_SOURCE_RAINVIEWER;
  } else if (radarSource == "chmi-masked") {
    config.radarSource = CLOCK_RADAR_SOURCE_CHMI_MASKED;
  } else if (radarSource == "chmi" || radarSource.isEmpty()) {
    config.radarSource = CLOCK_RADAR_SOURCE_CHMI;
  } else {
    sendError(400, F("Zdroj srážkových dat není platný."));
    return;
  }
  const int clockDisplaySeconds = server.arg("clockDisplaySeconds").toInt();
  const int radarDisplaySeconds = server.arg("radarDisplaySeconds").toInt();
  if (clockDisplaySeconds < 10 || clockDisplaySeconds > 3600 ||
      radarDisplaySeconds < 10 || radarDisplaySeconds > 3600) {
    sendError(400, F("Časy automatického střídání musí být od 10 do 3600 sekund."));
    return;
  }
  config.automaticRadarRotation =
      clockConfigRadarAvailable(config) &&
      server.arg("automaticRadarRotation") == "1";
  config.clockDisplaySeconds =
      static_cast<uint16_t>(clockDisplaySeconds);
  config.radarDisplaySeconds =
      static_cast<uint16_t>(radarDisplaySeconds);

  // Stránka uložená starší verzí firmwaru pole kanálu vůbec neposílá. Takový
  // formulář nesmí uložený kanál přepsat, proto se sahá jen na to, co přišlo.
  if (server.hasArg("rssEnabled")) {
    String rssUrl = server.arg("rssUrl");
    rssUrl.trim();
    if (rssUrl.length() >= CLOCK_RSS_URL_LENGTH) {
      sendError(400, F("Adresa kanálu zpráv je příliš dlouhá."));
      return;
    }
    if (!rssUrl.isEmpty() && !rssUrl.startsWith("http://") &&
        !rssUrl.startsWith("https://")) {
      sendError(400, F("Adresa kanálu musí začínat http:// nebo https://."));
      return;
    }
    const bool rssEnabled = server.arg("rssEnabled") == "1";
    if (rssEnabled && rssUrl.isEmpty()) {
      sendError(400, F("Pro zapnutý kanál zpráv doplň jeho adresu."));
      return;
    }
    const int rssItemCount = server.arg("rssItemCount").toInt();
    if (rssItemCount < CLOCK_RSS_MIN_ITEMS ||
        rssItemCount > CLOCK_RSS_MAX_ITEMS) {
      sendError(400, F("Počet zpráv musí být od 3 do 6."));
      return;
    }
    const int rssRefreshMinutes = server.arg("rssRefreshMinutes").toInt();
    if (rssRefreshMinutes < 5 || rssRefreshMinutes > 120) {
      sendError(400, F("Obnovování kanálu musí být od 5 do 120 minut."));
      return;
    }
    const int rssDisplaySeconds = server.arg("rssDisplaySeconds").toInt();
    if (rssDisplaySeconds < 10 || rssDisplaySeconds > 3600) {
      sendError(400,
                F("Doba zobrazení zpráv musí být od 10 do 3600 sekund."));
      return;
    }
    config.rss.enabled = rssEnabled;
    clockConfigCopy(config.rss.url, sizeof(config.rss.url), rssUrl);
    config.rss.itemCount = static_cast<uint8_t>(rssItemCount);
    config.rss.refreshMinutes = static_cast<uint8_t>(rssRefreshMinutes);
    config.rss.displaySeconds = static_cast<uint16_t>(rssDisplaySeconds);
    config.rss.automaticRotation = server.arg("rssAutomaticRotation") == "1";
  }
  if (server.hasArg("agendaEnabled")) {
    String agendaUrl = server.arg("agendaUrl");
    agendaUrl.trim();
    if (agendaUrl.length() >= CLOCK_AGENDA_URL_LENGTH) {
      sendError(400, F("Adresa agendy je příliš dlouhá."));
      return;
    }
    if (!agendaUrl.isEmpty() && !agendaUrl.startsWith("http://") &&
        !agendaUrl.startsWith("https://")) {
      sendError(400, F("Adresa agendy musí začínat http:// nebo https://."));
      return;
    }
    const bool agendaEnabled = server.arg("agendaEnabled") == "1";
    if (agendaEnabled && agendaUrl.isEmpty()) {
      sendError(400, F("Pro zapnutou agendu doplň její adresu."));
      return;
    }
    const int agendaRefreshMinutes = server.arg("agendaRefreshMinutes").toInt();
    if (agendaRefreshMinutes < 5 || agendaRefreshMinutes > 120) {
      sendError(400, F("Interval obnovy agendy musí být od 5 do 120 minut."));
      return;
    }
    const int agendaDisplaySeconds = server.arg("agendaDisplaySeconds").toInt();
    if (agendaDisplaySeconds < 10 || agendaDisplaySeconds > 3600) {
      sendError(400, F("Doba zobrazení agendy musí být od 10 do 3600 sekund."));
      return;
    }
    const String agendaPrivateKey = server.arg("agendaPrivateKey");
    if (!agendaPrivateKey.isEmpty() &&
        (agendaPrivateKey.length() >= CLOCK_AGENDA_PRIVATE_KEY_LENGTH ||
         !clockConfigAgendaPrivateKeyValid(agendaPrivateKey.c_str()))) {
      sendError(400, F("Heslo k soukromým kalendářům smí mít nejvýš 63 znaků "
                       "bez diakritiky."));
      return;
    }
    uint32_t agendaHiddenMask = config.agendaCalendars.hiddenMask;
    if (server.hasArg("agendaHiddenCalendars") &&
        !parseAgendaHiddenMask(server.arg("agendaHiddenCalendars"),
                               agendaHiddenMask)) {
      sendError(400, F("Výběr kalendářů agendy není platný."));
      return;
    }
    const bool clearPrivateKey = server.arg("agendaPrivateKeyClear") == "1";
    // Uložené heslo patří serveru, kterému bylo zadané. Po změně adresy by
    // odešlo jinam, takže se zahodí, pokud s adresou nepřišlo nové.
    const bool agendaUrlChanged =
        normalizedUrl(agendaUrl) != normalizedUrl(config.agenda.url);
    const bool keepsPrivateKey =
        !clearPrivateKey && (!agendaUrlChanged || !agendaPrivateKey.isEmpty());
    const bool hasPrivateKey =
        keepsPrivateKey && (!agendaPrivateKey.isEmpty() ||
                            config.agendaCalendars.privateKey[0] != '\0');
    if (hasPrivateKey && !agendaUrl.startsWith("https://")) {
      sendError(400, F("Soukromé kalendáře vyžadují adresu agendy https://."));
      return;
    }
    config.agenda.enabled = agendaEnabled;
    clockConfigCopy(config.agenda.url, sizeof(config.agenda.url), agendaUrl);
    config.agendaCalendars.hiddenMask = agendaHiddenMask;
    if (!keepsPrivateKey) {
      memset(config.agendaCalendars.privateKey, 0,
             sizeof(config.agendaCalendars.privateKey));
    } else if (!agendaPrivateKey.isEmpty()) {
      clockConfigCopy(config.agendaCalendars.privateKey,
                      sizeof(config.agendaCalendars.privateKey),
                      agendaPrivateKey);
    }
    config.agenda.refreshMinutes = static_cast<uint8_t>(agendaRefreshMinutes);
    config.agenda.displaySeconds = static_cast<uint16_t>(agendaDisplaySeconds);
    config.agenda.automaticRotation =
        server.arg("agendaAutomaticRotation") == "1";
  }

  if (server.hasArg("lightningEnabled")) {
    String lightningUrl = server.arg("lightningUrl");
    lightningUrl.trim();
    if (lightningUrl.length() >= CLOCK_LIGHTNING_URL_LENGTH) {
      sendError(400, F("Adresa serveru blesků je příliš dlouhá."));
      return;
    }
    if (!lightningUrl.isEmpty() && !lightningUrl.startsWith("http://") &&
        !lightningUrl.startsWith("https://")) {
      sendError(400,
                F("Adresa serveru blesků musí začínat http:// nebo https://."));
      return;
    }
    const bool lightningEnabled = server.arg("lightningEnabled") == "1";
    if (lightningEnabled && lightningUrl.isEmpty()) {
      sendError(400, F("Pro zapnuté blesky doplň adresu serveru."));
      return;
    }
    const int alarmRadiusKm = server.arg("lightningAlarmRadiusKm").toInt();
    if (alarmRadiusKm < CLOCK_LIGHTNING_MIN_ALARM_KM ||
        alarmRadiusKm > CLOCK_LIGHTNING_MAX_ALARM_KM) {
      sendError(400, F("Okruh výstrahy před blesky musí být od 1 do 50 km."));
      return;
    }
    const int alarmMinutes = server.arg("lightningAlarmMinutes").toInt();
    if (alarmMinutes < CLOCK_LIGHTNING_MIN_ALARM_MINUTES ||
        alarmMinutes > CLOCK_LIGHTNING_MAX_ALARM_MINUTES) {
      sendError(400, F("Doba výstrahy před blesky musí být od 5 do 30 minut."));
      return;
    }
    // Starší stránka přepnutí na radar neposílá; pak zůstane uložené.
    const bool switchFields = server.hasArg("lightningHoldMinutes");
    const int holdMinutes = server.arg("lightningHoldMinutes").toInt();
    if (switchFields && (holdMinutes < CLOCK_LIGHTNING_HOLD_MIN_MINUTES ||
                         holdMinutes > CLOCK_LIGHTNING_HOLD_MAX_MINUTES)) {
      sendError(400, F("Držení radaru kvůli bleskům musí být od 1 do 120 minut."));
      return;
    }
    const int cooldownMinutes = server.arg("lightningCooldownMinutes").toInt();
    if (switchFields && (cooldownMinutes < 0 ||
                         cooldownMinutes > CLOCK_LIGHTNING_COOLDOWN_MAX_MINUTES)) {
      sendError(400, F("Prodleva mezi přepnutími kvůli bleskům musí být od 0 do 240 minut."));
      return;
    }
    config.lightning.enabled = lightningEnabled;
    clockConfigCopy(config.lightning.url, sizeof(config.lightning.url),
                    lightningUrl);
    config.lightning.radarOverlay = server.arg("lightningRadarOverlay") == "1";
    config.lightning.clockAlert = server.arg("lightningClockAlert") == "1";
    config.lightning.alarmRadiusKm = static_cast<uint8_t>(alarmRadiusKm);
    config.lightning.alarmMinutes = static_cast<uint8_t>(alarmMinutes);
    if (switchFields) {
      config.radarAlerts.lightningSwitch =
          server.arg("lightningSwitchToRadar") == "1";
      config.radarAlerts.lightningHoldMinutes =
          static_cast<uint8_t>(holdMinutes);
      config.radarAlerts.lightningCooldownMinutes =
          static_cast<uint8_t>(cooldownMinutes);
      config.radarAlerts.lightningQuietAtNight =
          server.arg("lightningQuietAtNight") == "1";
    }
  }

  if (server.hasArg("radarAlertKeepRainKm")) {
    const int keepKm = server.arg("radarAlertKeepRainKm").toInt();
    if (keepKm < 0 || keepKm > CLOCK_RADAR_KEEP_RAIN_MAX_KM) {
      sendError(400, F("Okruh deště, kvůli kterému radar zůstane, musí být od 0 do 150 km."));
      return;
    }
    config.radarAlerts.returnToPrevious = server.arg("radarAlertReturn") == "1";
    config.radarAlerts.keepWhileRainKm = static_cast<uint8_t>(keepKm);
  }

  if (server.hasArg("rainAlertEnabled")) {
    String rainUrl = server.arg("rainAlertUrl");
    rainUrl.trim();
    if (rainUrl.length() >= CLOCK_RAIN_URL_LENGTH) {
      sendError(400, F("Adresa serveru srážek je příliš dlouhá."));
      return;
    }
    if (!rainUrl.isEmpty() && !rainUrl.startsWith("http://") &&
        !rainUrl.startsWith("https://")) {
      sendError(400,
                F("Adresa serveru srážek musí začínat http:// nebo https://."));
      return;
    }
    const bool rainEnabled = server.arg("rainAlertEnabled") == "1";
    if (rainEnabled && rainUrl.isEmpty()) {
      sendError(400, F("Pro upozornění na déšť doplň adresu serveru."));
      return;
    }
    const int horizon = server.arg("rainAlertHorizonMinutes").toInt();
    if (horizon < CLOCK_RAIN_HORIZON_MIN_MINUTES ||
        horizon > CLOCK_RAIN_HORIZON_MAX_MINUTES) {
      sendError(400, F("Horizont upozornění na déšť musí být od 10 do 60 minut."));
      return;
    }
    const int minimumDbz = server.arg("rainAlertMinimumDbz").toInt();
    if (minimumDbz < CLOCK_RAIN_DBZ_MIN || minimumDbz > CLOCK_RAIN_DBZ_MAX) {
      sendError(400, F("Intenzita deště musí být od 4 do 60 dBZ."));
      return;
    }
    const int radiusKm = server.arg("rainAlertRadiusKm").toInt();
    if (radiusKm < CLOCK_RAIN_RADIUS_MIN_KM ||
        radiusKm > CLOCK_RAIN_RADIUS_MAX_KM) {
      sendError(400, F("Okolí polohy pro déšť musí být od 1 do 30 km."));
      return;
    }
    const int holdMinutes = server.arg("rainAlertHoldMinutes").toInt();
    if (holdMinutes < CLOCK_RAIN_HOLD_MIN_MINUTES ||
        holdMinutes > CLOCK_RAIN_HOLD_MAX_MINUTES) {
      sendError(400, F("Držení radaru musí být od 1 do 120 minut."));
      return;
    }
    const int cooldownMinutes = server.arg("rainAlertCooldownMinutes").toInt();
    if (cooldownMinutes < 0 ||
        cooldownMinutes > CLOCK_RAIN_COOLDOWN_MAX_MINUTES) {
      sendError(400, F("Prodleva mezi upozorněními musí být od 0 do 240 minut."));
      return;
    }
    const int refreshMinutes = server.arg("rainAlertRefreshMinutes").toInt();
    if (refreshMinutes < CLOCK_RAIN_REFRESH_MIN_MINUTES ||
        refreshMinutes > CLOCK_RAIN_REFRESH_MAX_MINUTES) {
      sendError(400, F("Dotaz na server srážek musí být od 5 do 60 minut."));
      return;
    }
    config.rainAlert.enabled = rainEnabled;
    clockConfigCopy(config.rainAlert.url, sizeof(config.rainAlert.url), rainUrl);
    config.rainAlert.horizonMinutes = static_cast<uint8_t>(horizon);
    config.rainAlert.minimumDbz = static_cast<uint8_t>(minimumDbz);
    config.rainAlert.radiusKm = static_cast<uint8_t>(radiusKm);
    config.rainAlert.holdMinutes = static_cast<uint8_t>(holdMinutes);
    config.rainAlert.cooldownMinutes = static_cast<uint8_t>(cooldownMinutes);
    config.rainAlert.refreshMinutes = static_cast<uint8_t>(refreshMinutes);
    config.rainAlert.quietAtNight = server.arg("rainAlertQuietAtNight") == "1";
  }

  if (server.hasArg("warningsEnabled")) {
    String warningsUrl = server.arg("warningsUrl");
    warningsUrl.trim();
    if (warningsUrl.length() >= CLOCK_WARNINGS_URL_LENGTH) {
      sendError(400, F("Adresa serveru výstrah je příliš dlouhá."));
      return;
    }
    if (!warningsUrl.isEmpty() && !warningsUrl.startsWith("http://") &&
        !warningsUrl.startsWith("https://")) {
      sendError(400,
                F("Adresa serveru výstrah musí začínat http:// nebo https://."));
      return;
    }
    // Heslo v adrese po http:// by šlo sítí čitelně, stejně jako poloha.
    if (warningsUrl.startsWith("http://") &&
        clockConfigUrlHasCredentials(warningsUrl.c_str())) {
      sendError(400, F("Adresa serveru výstrah s heslem musí začínat https://."));
      return;
    }
    const bool warningsEnabled = server.arg("warningsEnabled") == "1";
    if (warningsEnabled && warningsUrl.isEmpty()) {
      sendError(400, F("Pro výstrahy doplň adresu serveru."));
      return;
    }
    const int minimumLevel = server.arg("warningsMinimumLevel").toInt();
    if (minimumLevel < CLOCK_WARNINGS_LEVEL_MIN ||
        minimumLevel > CLOCK_WARNINGS_LEVEL_MAX) {
      sendError(400, F("Stupeň výstrah na radaru musí být žlutá až červená."));
      return;
    }
    const int switchLevel = server.arg("warningsSwitchLevel").toInt();
    if (switchLevel != 0 && (switchLevel < CLOCK_WARNINGS_LEVEL_MIN ||
                             switchLevel > CLOCK_WARNINGS_LEVEL_MAX)) {
      sendError(400, F("Stupeň výstrahy pro přepnutí na radar není v nabídce."));
      return;
    }
    const int holdMinutes = server.arg("warningsHoldMinutes").toInt();
    if (holdMinutes < CLOCK_WARNINGS_HOLD_MIN_MINUTES ||
        holdMinutes > CLOCK_WARNINGS_HOLD_MAX_MINUTES) {
      sendError(400, F("Držení radaru u výstrahy musí být od 1 do 120 minut."));
      return;
    }
    const int refreshMinutes = server.arg("warningsRefreshMinutes").toInt();
    if (refreshMinutes < CLOCK_WARNINGS_REFRESH_MIN_MINUTES ||
        refreshMinutes > CLOCK_WARNINGS_REFRESH_MAX_MINUTES) {
      sendError(400, F("Dotaz na server výstrah musí být od 5 do 60 minut."));
      return;
    }
    config.warnings.enabled = warningsEnabled;
    clockConfigCopy(config.warnings.url, sizeof(config.warnings.url), warningsUrl);
    config.warnings.minimumLevel = static_cast<uint8_t>(minimumLevel);
    config.warnings.switchLevel = static_cast<uint8_t>(switchLevel);
    config.warnings.holdMinutes = static_cast<uint8_t>(holdMinutes);
    config.warnings.refreshMinutes = static_cast<uint8_t>(refreshMinutes);
    config.warnings.quietAtNight = server.arg("warningsQuietAtNight") == "1";
  }

  if (server.hasArg("nightSkyEnabled")) {
    const int auroraKp = server.arg("nightSkyAuroraKp").toInt();
    if (auroraKp < CLOCK_AURORA_KP_MIN || auroraKp > CLOCK_AURORA_KP_MAX) {
      sendError(400, F("Práh polární záře musí být Kp 5 až 9."));
      return;
    }
    const int holdMinutes = server.arg("nightSkyHoldMinutes").toInt();
    if (holdMinutes < CLOCK_AURORA_HOLD_MIN_MINUTES ||
        holdMinutes > CLOCK_AURORA_HOLD_MAX_MINUTES) {
      sendError(400, F("Držení noční oblohy musí být od 1 do 120 minut."));
      return;
    }
    const int cooldownMinutes = server.arg("nightSkyCooldownMinutes").toInt();
    if (cooldownMinutes < 0 || cooldownMinutes > CLOCK_AURORA_COOLDOWN_MAX_MINUTES) {
      sendError(400, F("Prodleva mezi upozorněními na polární záři musí být od 0 do 240 minut."));
      return;
    }
    config.nightSky.enabled = server.arg("nightSkyEnabled") == "1";
    config.nightSky.auroraAlert = server.arg("nightSkyAuroraAlert") == "1";
    config.nightSky.hideEvents = server.arg("nightSkyHideEvents") == "1";
    config.nightSky.auroraKp = static_cast<uint8_t>(auroraKp);
    config.nightSky.holdMinutes = static_cast<uint8_t>(holdMinutes);
    config.nightSky.cooldownMinutes = static_cast<uint8_t>(cooldownMinutes);
  }

  if (server.hasArg("pushAlertsUrl")) {
    String pushUrl = server.arg("pushAlertsUrl");
    pushUrl.trim();
    if (pushUrl.length() >= CLOCK_PUSH_URL_LENGTH) {
      sendError(400, F("Adresa serveru upozornění je příliš dlouhá."));
      return;
    }
    if (!pushUrl.isEmpty() && !pushUrl.startsWith("http://") &&
        !pushUrl.startsWith("https://")) {
      sendError(400, F("Adresa serveru upozornění musí začínat http:// nebo https://."));
      return;
    }
    // Heslo v adrese po http:// by šlo sítí čitelně, stejně jako poloha.
    if (pushUrl.startsWith("http://") &&
        clockConfigUrlHasCredentials(pushUrl.c_str())) {
      sendError(400, F("Adresa serveru upozornění s heslem musí začínat https://."));
      return;
    }
    // Co a jak hlídat, se mění na webu serveru; hodiny znají jen jeho adresu.
    // Ostatní pole ClockPushAlertsConfig zůstávají kvůli tvaru uloženého
    // záznamu a nic je nečte.
    config.pushAlerts.enabled = !pushUrl.isEmpty();
    clockConfigCopy(config.pushAlerts.url, sizeof(config.pushAlerts.url),
                    pushUrl);
  }

  if (server.hasArg("schoolEnabled")) {
    String schoolUrl = server.arg("schoolUrl");
    schoolUrl.trim();
    if (schoolUrl.length() >= CLOCK_SCHOOL_URL_LENGTH) {
      sendError(400, F("Adresa rozvrhu je příliš dlouhá."));
      return;
    }
    if (!schoolUrl.isEmpty() && !schoolUrl.startsWith("http://") &&
        !schoolUrl.startsWith("https://")) {
      sendError(400, F("Adresa rozvrhu musí začínat http:// nebo https://."));
      return;
    }
    if (schoolUrl.startsWith("http://") &&
        clockConfigUrlHasCredentials(schoolUrl.c_str())) {
      sendError(400, F("Adresa rozvrhu s heslem musí začínat https://."));
      return;
    }
    const bool schoolEnabled = server.arg("schoolEnabled") == "1";
    if (schoolEnabled && schoolUrl.isEmpty()) {
      sendError(400, F("Pro zapnutou obrazovku Škola doplň adresu rozvrhu."));
      return;
    }
    const int schoolRefreshMinutes = server.arg("schoolRefreshMinutes").toInt();
    if (schoolRefreshMinutes < 5 || schoolRefreshMinutes > 120) {
      sendError(400, F("Obnova rozvrhu musí být od 5 do 120 minut."));
      return;
    }
    const int schoolDisplaySeconds = server.arg("schoolDisplaySeconds").toInt();
    if (schoolDisplaySeconds < 10 || schoolDisplaySeconds > 3600) {
      sendError(400, F("Doba zobrazení rozvrhu musí být od 10 do 3600 sekund."));
      return;
    }
    // Chybějící pole nechá hodinu, jaká je: starší formulář ji nemá a nula
    // by ji tiše vypnula.
    const int schoolMealNextDayHour =
        server.hasArg("schoolMealNextDayHour")
            ? server.arg("schoolMealNextDayHour").toInt()
            : config.school.mealNextDayHour;
    if (schoolMealNextDayHour < 0 || schoolMealNextDayHour > 23) {
      sendError(400, F("Hodina přepnutí obědů musí být od 0 do 23."));
      return;
    }
    config.school.enabled = schoolEnabled;
    clockConfigCopy(config.school.url, sizeof(config.school.url), schoolUrl);
    config.school.showHomework = server.arg("schoolShowHomework") == "1";
    config.school.mealNextDayHour =
        static_cast<uint8_t>(schoolMealNextDayHour);
    config.school.refreshMinutes = static_cast<uint8_t>(schoolRefreshMinutes);
    config.school.displaySeconds = static_cast<uint16_t>(schoolDisplaySeconds);
    config.school.automaticRotation =
        server.arg("schoolAutomaticRotation") == "1";
  }

  if (server.hasArg("satellitesEnabled")) {
    String satellitesUrl;
    uint8_t satelliteGroups = 0;
    int satellitesMinElevation = 0;
    String validationError;
    if (!readSatellitesRequest(satellitesUrl, satelliteGroups,
                               satellitesMinElevation, validationError)) {
      sendError(400, validationError);
      return;
    }
    const bool satellitesEnabled = server.arg("satellitesEnabled") == "1";
    if (satellitesEnabled && satellitesUrl.isEmpty()) {
      sendError(400, F("Pro zapnutou obrazovku družic doplň adresu serveru."));
      return;
    }
    if (satellitesEnabled && satelliteGroups == 0) {
      sendError(400, F("Vyber aspoň jednu skupinu družic."));
      return;
    }
    const int satellitesRefreshSeconds =
        server.arg("satellitesRefreshSeconds").toInt();
    if (satellitesRefreshSeconds < CLOCK_SATELLITES_MIN_REFRESH_SECONDS ||
        satellitesRefreshSeconds > CLOCK_SATELLITES_MAX_REFRESH_SECONDS) {
      sendError(400, F("Obnova družic musí být od 30 do 120 sekund."));
      return;
    }
    const String topBearingText = server.arg("satellitesTopBearing");
    const int satellitesTopBearing = topBearingText.toInt();
    if (topBearingText.isEmpty() || satellitesTopBearing < 0 ||
        satellitesTopBearing > 359) {
      sendError(400, F("Směr nahoře u družic musí být od 0 do 359 stupňů."));
      return;
    }
    const int satellitesDisplaySeconds =
        server.arg("satellitesDisplaySeconds").toInt();
    if (satellitesDisplaySeconds < 10 || satellitesDisplaySeconds > 3600) {
      sendError(400, F("Doba zobrazení družic musí být od 10 do 3600 sekund."));
      return;
    }
    config.satellites.enabled = satellitesEnabled;
    clockConfigCopy(config.satellites.url, sizeof(config.satellites.url),
                    satellitesUrl);
    // Vypnutá obrazovka si skupiny pamatuje, i prázdné; zapnout ji bez nich
    // výše neprojde.
    config.satellites.groups = satelliteGroups;
    config.satellites.minElevationDeg =
        static_cast<uint8_t>(satellitesMinElevation);
    config.satellites.refreshSeconds =
        static_cast<uint8_t>(satellitesRefreshSeconds);
    config.satellites.topBearingDeg =
        static_cast<uint16_t>(satellitesTopBearing);
    config.satellites.showTracks = server.arg("satellitesShowTracks") == "1";
    config.satellites.displaySeconds =
        static_cast<uint16_t>(satellitesDisplaySeconds);
    config.satellites.automaticRotation =
        server.arg("satellitesAutomaticRotation") == "1";
  }

  if (server.hasArg("trafficEnabled")) {
    String trafficUrl = server.arg("trafficUrl");
    trafficUrl.trim();
    if (trafficUrl.length() >= CLOCK_TRAFFIC_URL_LENGTH) {
      sendError(400, F("Adresa dopravy je příliš dlouhá."));
      return;
    }
    if (!trafficUrl.isEmpty() && !trafficUrl.startsWith("http://") &&
        !trafficUrl.startsWith("https://")) {
      sendError(400, F("Adresa dopravy musí začínat http:// nebo https://."));
      return;
    }
    if (trafficUrl.startsWith("http://") &&
        clockConfigUrlHasCredentials(trafficUrl.c_str())) {
      sendError(400, F("Adresa dopravy s heslem musí začínat https://."));
      return;
    }
    const bool trafficEnabled = server.arg("trafficEnabled") == "1";
    if (trafficEnabled && trafficUrl.isEmpty()) {
      sendError(400, F("Pro zapnutou obrazovku Doprava doplň adresu dopravy."));
      return;
    }
    const int trafficDisplaySeconds =
        server.arg("trafficDisplaySeconds").toInt();
    if (trafficDisplaySeconds < 10 || trafficDisplaySeconds > 3600) {
      sendError(400,
                F("Doba zobrazení dopravy musí být od 10 do 3600 sekund."));
      return;
    }
    config.traffic.enabled = trafficEnabled;
    clockConfigCopy(config.traffic.url, sizeof(config.traffic.url), trafficUrl);
    config.traffic.displaySeconds = static_cast<uint16_t>(trafficDisplaySeconds);
    config.traffic.automaticRotation =
        server.arg("trafficAutomaticRotation") == "1";
  }

  if (server.hasArg("controlsEnabled")) {
    String controlsLabel = server.arg("controlsLabel");
    controlsLabel.trim();
    if (controlsLabel.length() >= CLOCK_CONTROLS_LABEL_LENGTH) {
      sendError(400, F("Štítek ovládání je příliš dlouhý."));
      return;
    }
    // Štítek jde do šablony HA mezi uvozovky: jen id štítku (a-z, 0-9, _).
    for (const char c : controlsLabel) {
      if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) {
        sendError(400, F("Štítek ovládání smí obsahovat jen a-z, 0-9 a _."));
        return;
      }
    }
    const bool controlsEnabled = server.arg("controlsEnabled") == "1";
    if (controlsEnabled && controlsLabel.isEmpty()) {
      sendError(400, F("Pro zapnutou obrazovku Ovládání doplň štítek."));
      return;
    }
    const int controlsDisplaySeconds =
        server.arg("controlsDisplaySeconds").toInt();
    if (controlsDisplaySeconds < 10 || controlsDisplaySeconds > 3600) {
      sendError(400,
                F("Doba zobrazení ovládání musí být od 10 do 3600 sekund."));
      return;
    }
    config.controls.enabled = controlsEnabled;
    clockConfigCopy(config.controls.label, sizeof(config.controls.label),
                    controlsLabel);
    config.controls.displaySeconds =
        static_cast<uint16_t>(controlsDisplaySeconds);
    config.controls.automaticRotation =
        server.arg("controlsAutomaticRotation") == "1";
  }

  if (server.hasArg("familyEnabled")) {
    ClockFamilyNewsConfig family = config.familyNews;
    String familyUrl = server.arg("familyUrl");
    familyUrl.trim();
    if (familyUrl.length() >= CLOCK_FAMILY_NEWS_URL_LENGTH) {
      sendError(400, F("Adresa rodokmenu je příliš dlouhá."));
      return;
    }
    if (!familyUrl.isEmpty() && !familyUrl.startsWith("http://") &&
        !familyUrl.startsWith("https://")) {
      sendError(400, F("Adresa rodokmenu musí začínat http:// nebo https://."));
      return;
    }
    if (familyUrl.startsWith("http://") &&
        clockConfigUrlHasCredentials(familyUrl.c_str())) {
      sendError(400, F("Adresa rodokmenu s heslem musí začínat https://."));
      return;
    }
    family.enabled = server.arg("familyEnabled") == "1";
    if (family.enabled && familyUrl.isEmpty()) {
      sendError(400, F("Pro zapnutou obrazovku Rodokmen doplň adresu."));
      return;
    }
    family.trees = (server.arg("familyTree1") == "1" ? 1 : 0) |
                   (server.arg("familyTree2") == "1" ? 2 : 0);
    if (family.enabled && family.trees == 0) {
      sendError(400, F("Vyber aspoň jeden rodokmen."));
      return;
    }
    const int familyDisplaySeconds = server.arg("familyDisplaySeconds").toInt();
    if (familyDisplaySeconds < 10 || familyDisplaySeconds > 3600) {
      sendError(400,
                F("Doba zobrazení rodokmenu musí být od 10 do 3600 sekund."));
      return;
    }
    const int familyHoldSeconds = server.arg("familyHoldSeconds").toInt();
    if (familyHoldSeconds < CLOCK_FAMILY_NEWS_MIN_HOLD_SECONDS ||
        familyHoldSeconds > CLOCK_FAMILY_NEWS_MAX_HOLD_SECONDS) {
      sendError(400, F("Doba automatického otevření rodokmenu musí být od 10 "
                       "do 3600 sekund."));
      return;
    }
    const int familyInterval = server.arg("familyMinIntervalHours").toInt();
    if (familyInterval < 0 ||
        familyInterval > CLOCK_FAMILY_NEWS_MAX_INTERVAL_HOURS) {
      sendError(400, F("Odstup otevření rodokmenu musí být od 0 do 24 hodin."));
      return;
    }
    const int familyMinute = server.arg("familyDailyMinute").toInt();
    if (familyMinute < 0 || familyMinute >= 24 * 60) {
      sendError(400, F("Čas otevření rodokmenu není platný."));
      return;
    }
    clockConfigCopy(family.url, sizeof(family.url), familyUrl);
    family.displaySeconds = static_cast<uint16_t>(familyDisplaySeconds);
    family.automaticRotation = server.arg("familyAutomaticRotation") == "1";
    family.autoOpen = server.arg("familyAutoOpen") == "1";
    family.openMode = server.arg("familyOpenMode") == "1"
                          ? CLOCK_FAMILY_NEWS_OPEN_DAILY
                          : CLOCK_FAMILY_NEWS_OPEN_SOON;
    family.minIntervalHours = static_cast<uint8_t>(familyInterval);
    family.dailyMinute = static_cast<uint16_t>(familyMinute);
    family.holdSeconds = static_cast<uint16_t>(familyHoldSeconds);
    family.quietAtNight = server.arg("familyQuietAtNight") == "1";
    family.importantOnly = server.arg("familyImportantOnly") == "1";
    config.familyNews = family;
  }

  if (server.hasArg("skyEnabled")) {
    const int skyDisplaySeconds = server.arg("skyDisplaySeconds").toInt();
    if (skyDisplaySeconds < 10 || skyDisplaySeconds > 3600) {
      sendError(400, F("Doba zobrazení Slunce a Měsíce musí být od 10 do "
                       "3600 sekund."));
      return;
    }
    config.sky.enabled = server.arg("skyEnabled") == "1";
    config.sky.automaticRotation = server.arg("skyAutomaticRotation") == "1";
    config.sky.displaySeconds = static_cast<uint16_t>(skyDisplaySeconds);
  }

  if (server.hasArg("forecastEnabled")) {
    const int forecastRefreshMinutes =
        server.arg("forecastRefreshMinutes").toInt();
    if (forecastRefreshMinutes < 10 || forecastRefreshMinutes > 180) {
      sendError(400, F("Interval předpovědi musí být 10 až 180 minut."));
      return;
    }
    const int forecastDisplaySeconds =
        server.arg("forecastDisplaySeconds").toInt();
    if (forecastDisplaySeconds < 10 || forecastDisplaySeconds > 3600) {
      sendError(400,
                F("Doba zobrazení předpovědi musí být 10 až 3600 sekund."));
      return;
    }
    config.forecast.enabled = server.arg("forecastEnabled") == "1";
    config.forecast.refreshMinutes =
        static_cast<uint8_t>(forecastRefreshMinutes);
    config.forecast.displaySeconds =
        static_cast<uint16_t>(forecastDisplaySeconds);
    config.forecast.automaticRotation =
        server.arg("forecastAutomaticRotation") == "1";
    if (server.hasArg("historyUrl")) {
      String historyUrl = server.arg("historyUrl");
      historyUrl.trim();
      if (historyUrl.length() >= CLOCK_HISTORY_URL_LENGTH) {
        sendError(400, F("Adresa naměřené historie je příliš dlouhá."));
        return;
      }
      if (!historyUrl.isEmpty() && !historyUrl.startsWith("http://") &&
          !historyUrl.startsWith("https://")) {
        sendError(400, F("Adresa naměřené historie musí začínat http:// nebo "
                         "https://."));
        return;
      }
      if (historyUrl.startsWith("http://") &&
          clockConfigUrlHasCredentials(historyUrl.c_str())) {
        sendError(400, F("Adresa naměřené historie s heslem musí začínat "
                         "https://."));
        return;
      }
      clockConfigCopy(config.historyUrl, sizeof(config.historyUrl),
                      historyUrl);
    }
  }

  if (server.hasArg("planesEnabled")) {
    const int planesRange = server.arg("planesRange").toInt();
    if (planesRange < 0 || planesRange >= CLOCK_PLANE_RANGE_COUNT) {
      sendError(400, F("Dosah radaru letadel není v nabídce."));
      return;
    }
    const int planesRefreshSeconds = server.arg("planesRefreshSeconds").toInt();
    if (planesRefreshSeconds < 5 || planesRefreshSeconds > 120) {
      sendError(400, F("Interval letadel musí být 5 až 120 sekund."));
      return;
    }
    const int planesTopBearing = server.arg("planesTopBearing").toInt();
    if (planesTopBearing < 0 || planesTopBearing > 359) {
      sendError(400, F("Azimut nahoře na displeji musí být 0 až 359 stupňů."));
      return;
    }
    const int planesAltitudeMinFt = server.arg("planesAltitudeMinFt").toInt();
    const int planesAltitudeMaxFt = server.arg("planesAltitudeMaxFt").toInt();
    if (planesAltitudeMinFt < 0 ||
        planesAltitudeMinFt > CLOCK_PLANE_ALTITUDE_CEILING_FT ||
        planesAltitudeMaxFt < 0 ||
        planesAltitudeMaxFt > CLOCK_PLANE_ALTITUDE_CEILING_FT) {
      sendError(400, F("Filtr výšky musí být 0 až 60000 stop."));
      return;
    }
    // Nula v horní mezi znamená totéž co strop; musí se převést dřív, než se
    // meze porovnají, jinak by se "od 5000 do bez omezení" odmítlo jako chyba.
    const int planesCeilingFt =
        planesAltitudeMaxFt == 0 ? CLOCK_PLANE_ALTITUDE_CEILING_FT
                                 : planesAltitudeMaxFt;
    if (planesAltitudeMinFt > planesCeilingFt) {
      sendError(400, F("Dolní mez výšky nesmí být větší než horní."));
      return;
    }
    const int planesDisplaySeconds = server.arg("planesDisplaySeconds").toInt();
    if (planesDisplaySeconds < 10 || planesDisplaySeconds > 3600) {
      sendError(400, F("Doba zobrazení letadel musí být 10 až 3600 sekund."));
      return;
    }
    // Letadlo poblíž a výhled z okna. Stránka ze starší verze pole neposílá;
    // uložené volby pak zůstanou.
    const bool nearbyFields = server.hasArg("planesNearbyRadiusKm");
    const int nearbyRadiusKm = server.arg("planesNearbyRadiusKm").toInt();
    if (nearbyFields && (nearbyRadiusKm < CLOCK_PLANE_NEARBY_MIN_RADIUS_KM ||
                         nearbyRadiusKm > CLOCK_PLANE_NEARBY_MAX_RADIUS_KM)) {
      sendError(400, F("Okruh letadla poblíž musí být 1 až 50 km."));
      return;
    }
    const int nearbyHoldSeconds = server.arg("planesNearbyHoldSeconds").toInt();
    if (nearbyFields &&
        (nearbyHoldSeconds < CLOCK_PLANE_NEARBY_MIN_HOLD_SECONDS ||
         nearbyHoldSeconds > CLOCK_PLANE_NEARBY_MAX_HOLD_SECONDS)) {
      sendError(400, F("Doba ukázání letadla poblíž musí být 5 až 120 sekund."));
      return;
    }
    const int windowDirection = server.arg("planesWindowDirection").toInt();
    if (nearbyFields &&
        (windowDirection < 0 ||
         windowDirection >= CLOCK_PLANE_WINDOW_DIRECTION_COUNT)) {
      sendError(400, F("Směr výhledu z okna není v nabídce."));
      return;
    }
    const int windowWidth = server.arg("planesWindowWidth").toInt();
    if (nearbyFields && (windowWidth < CLOCK_PLANE_WINDOW_MIN_WIDTH_DEG ||
                         windowWidth > CLOCK_PLANE_WINDOW_MAX_WIDTH_DEG)) {
      sendError(400, F("Šířka výhledu z okna musí být 20 až 180 stupňů."));
      return;
    }
    const int windowRangeKm = server.arg("planesWindowRangeKm").toInt();
    if (nearbyFields && (windowRangeKm < CLOCK_PLANE_WINDOW_MIN_RANGE_KM ||
                         windowRangeKm > CLOCK_PLANE_WINDOW_MAX_RANGE_KM)) {
      sendError(400, F("Dohled z okna musí být 1 až 50 km."));
      return;
    }
    // Režim ukázání přibyl později; stránka bez něj ho nechá, jak je.
    const bool alertModeField = server.hasArg("planesNearbyAlertMode");
    const int nearbyAlertMode = server.arg("planesNearbyAlertMode").toInt();
    if (alertModeField &&
        (nearbyAlertMode < 0 ||
         nearbyAlertMode >= CLOCK_PLANE_NEARBY_ALERT_MODE_COUNT)) {
      sendError(400, F("Způsob ukázání letadla poblíž není v nabídce."));
      return;
    }
    String planesFeedUrl = server.arg("planesFeedUrl");
    planesFeedUrl.trim();
    if (planesFeedUrl.length() >= CLOCK_PLANES_FEED_URL_LENGTH) {
      sendError(400, F("Adresa zdroje letadel je příliš dlouhá."));
      return;
    }
    if (!planesFeedUrl.isEmpty() && !planesFeedUrl.startsWith("http://") &&
        !planesFeedUrl.startsWith("https://")) {
      sendError(400,
                F("Adresa zdroje letadel musí začínat http:// nebo https://."));
      return;
    }
    config.planes.enabled = server.arg("planesEnabled") == "1";
    // Prázdné pole není chyba: znamená "ptej se adsb.fi přímo".
    clockConfigCopy(config.planesFeedUrl, sizeof(config.planesFeedUrl),
                    planesFeedUrl);
    config.planes.rangeIndex = static_cast<uint8_t>(planesRange);
    config.planes.refreshSeconds = static_cast<uint8_t>(planesRefreshSeconds);
    config.planes.topBearingDeg = static_cast<uint16_t>(planesTopBearing);
    config.planes.altitudeMinFt = static_cast<uint16_t>(planesAltitudeMinFt);
    // Srovnaná mez se ukládá rovnou: clockConfigSave() upravuje jen svou
    // vlastní kopii, takže by běžící konfigurace držela nulu až do restartu
    // a filtr by do té doby schovával každé letadlo, které výšku hlásí.
    config.planes.altitudeMaxFt = static_cast<uint16_t>(planesCeilingFt);
    config.planes.onlyWithCallsign =
        server.arg("planesOnlyWithCallsign") == "1";
    config.planes.squawkAlert = server.arg("planesSquawkAlert") == "1";
    // Stránka ze starší verze pole neposílá; uložená volba pak zůstane.
    if (server.hasArg("planesShowSondes"))
      config.planesExtras.showSondes = server.arg("planesShowSondes") == "1";
    if (nearbyFields) {
      ClockPlanesExtrasConfig &extras = config.planesExtras;
      extras.nearbyEnabled = server.arg("planesNearbyEnabled") == "1";
      extras.nearbyRadiusKm = static_cast<uint8_t>(nearbyRadiusKm);
      extras.nearbyHoldSeconds = static_cast<uint8_t>(nearbyHoldSeconds);
      extras.nearbyAtNight = server.arg("planesNearbyQuietAtNight") != "1";
      extras.windowEnabled = server.arg("planesWindowEnabled") == "1";
      extras.windowDirection = static_cast<uint8_t>(windowDirection);
      extras.windowWidthDeg = static_cast<uint8_t>(windowWidth);
      extras.windowRangeKm = static_cast<uint8_t>(windowRangeKm);
    }
    if (alertModeField)
      config.planesExtras.nearbyAlertMode =
          static_cast<uint8_t>(nearbyAlertMode);
    config.planes.metricUnits = server.arg("planesMetricUnits") == "1";
    // Stránka uložená ze starší verze pole neposílá; uložený popisek zůstane.
    const String planesMapLabel = server.arg("planesMapLabel");
    if (planesMapLabel == "callsign") {
      config.planesMapLabel = CLOCK_PLANE_MAP_LABEL_CALLSIGN;
    } else if (planesMapLabel == "type") {
      config.planesMapLabel = CLOCK_PLANE_MAP_LABEL_TYPE_NAME;
    }
    clockConfigCopy(config.planes.watchCallsign,
                    sizeof(config.planes.watchCallsign),
                    server.arg("planesWatchCallsign"));
    config.planes.displaySeconds =
        static_cast<uint16_t>(planesDisplaySeconds);
    config.planes.automaticRotation =
        server.arg("planesAutomaticRotation") == "1";
  }

  // Stránka uložená ze starší verze pole vůbec neposílá; uložené pořadí se
  // tím nesmí přepsat.
  if (server.hasArg("screenOrder")) {
    uint8_t screenOrder[CLOCK_SCREEN_ORDER_CAPACITY];
    if (!parseScreenOrder(server.arg("screenOrder"), screenOrder)) {
      sendError(400, F("Pořadí obrazovek není platné."));
      return;
    }
    // Pořadí leží ve dvou blocích záznamu; zapsat se musí oba.
    clockConfigWriteScreenOrder(config, screenOrder);
  }
  {
    String scheduleError;
    if (readScreenScheduleFromSource(serverFormSource(), config.screenSchedule,
                                     scheduleError) ==
        ScreenScheduleFormResult::Invalid) {
      sendError(400, scheduleError);
      return;
    }
  }

  const String submittedTmepUrl = server.arg("tmepExportUrl");
  if (!submittedTmepUrl.isEmpty()) {
    String exportId;
    String exportKey;
    if (!parseTmepExportUrl(submittedTmepUrl, exportId, exportKey)) {
      sendError(400, F("Exportní URL TMEP není platná."));
      return;
    }
    clockConfigCopy(config.tmepExportKey, sizeof(config.tmepExportKey),
                    exportKey);
    clockConfigCopy(config.tmepExportId, sizeof(config.tmepExportId),
                    exportId);
  }
  for (size_t index = 0; index < 4; ++index) {
    const String prefix = String(F("openMeteoSlot")) + index;
    const String value = server.arg(prefix + F("Value"));
    const String decimalsText = server.arg(prefix + F("Decimals"));
    if (decimalsText != F("0") && decimalsText != F("1") &&
        decimalsText != F("2")) {
      sendError(400, F("Počet desetinných míst musí být od 0 do 2."));
      return;
    }
    const uint8_t decimals = static_cast<uint8_t>(decimalsText.toInt());
    if (!parseHtmlColor(server.arg(prefix + F("Color")),
                        config.openMeteoSlots[index].color)) {
      sendError(400, F("Nastavení pozice Open-Meteo není platné."));
      return;
    }
    if (value.startsWith("tmep:")) {
      const int separator = value.indexOf(':', 5);
      const String sensorId =
          separator > 5 ? value.substring(5, separator) : String();
      const String field =
          separator > 5 ? value.substring(separator + 1) : String();
      const String unit = server.arg(prefix + F("Unit"));
      if (config.tmepExportId[0] == '\0' || config.tmepExportKey[0] == '\0' ||
          !validTmepSensorId(sensorId) ||
          !tmepFieldSupported(field.c_str()) || !validTmepUnit(unit)) {
        sendError(400, F("Nastavení hodnoty TMEP není platné."));
        return;
      }
      ClockTmepSlotConfig &tmepSlot = config.tmepSlots[index];
      tmepSlot.enabled = true;
      clockConfigCopy(tmepSlot.sensorId, sizeof(tmepSlot.sensorId), sensorId);
      clockConfigCopy(tmepSlot.field, sizeof(tmepSlot.field), field);
      clockConfigCopy(tmepSlot.unit, sizeof(tmepSlot.unit), unit);
      tmepSlot.decimals = decimals;
    } else {
      if (!validOpenMeteoValue(value)) {
        sendError(400, F("Nastavení pozice Open-Meteo není platné."));
        return;
      }
      clockConfigCopy(config.openMeteoSlots[index].value,
                      sizeof(config.openMeteoSlots[index].value), value);
      config.tmepSlots[index] = ClockTmepSlotConfig{};
      config.tmepSlots[index].decimals = decimals;
    }
    clockConfigCopy(config.openMeteoSlots[index].name,
                    sizeof(config.openMeteoSlots[index].name),
                    server.arg(prefix + F("Name")));
  }
  const String webModeValue = server.arg("webMode");
  ConfigurationWebMode requestedWebMode = CONFIGURATION_WEB_TIMED;
  if (webModeValue == "always")
    requestedWebMode = CONFIGURATION_WEB_ALWAYS;
  else if (webModeValue == "disabled")
    requestedWebMode = CONFIGURATION_WEB_DISABLED;
  else if (webModeValue != "timed") {
    sendError(400, F("Režim webového serveru není platný."));
    return;
  }
  // Starší stránka pole neposílá; pak název zůstává. Prázdné pole znamená
  // výchozí název.
  char requestedDeviceName[DEVICE_NAME_LENGTH];
  clockConfigCopy(requestedDeviceName, sizeof(requestedDeviceName), deviceName);
  if (server.hasArg("deviceName")) {
    String submittedName = server.arg("deviceName");
    submittedName.trim();
    submittedName.toLowerCase();
    if (submittedName.isEmpty()) submittedName = DEVICE_NAME_DEFAULT;
    if (!deviceNameValid(submittedName.c_str())) {
      sendError(400, F("Název zařízení smí mít 1 až 32 malých písmen bez "
                       "diakritiky, číslic a pomlček a nesmí pomlčkou začínat "
                       "ani končit."));
      return;
    }
    clockConfigCopy(requestedDeviceName, sizeof(requestedDeviceName),
                    submittedName);
  }
  const bool deviceNameChanged = strcmp(requestedDeviceName, deviceName) != 0;
  const String url = normalizedUrl(server.arg("haUrl"));
  if (!validHomeAssistantUrl(url)) {
    sendError(400, F("Adresa Home Assistantu musí začínat http:// nebo https://."));
    return;
  }
  const bool automaticDayNight = server.arg("automaticDayNight") == "1";
  String sunEntity = server.arg("sunEntity");
  sunEntity.trim();
  if (config.dataSource == CLOCK_DATA_SOURCE_HOME_ASSISTANT &&
      automaticDayNight && sunEntity.isEmpty()) {
    sendError(400,
              F("Pro automatický režim DEN/NOC musí být vyplněna SUN entita."));
    return;
  }
  clockConfigCopy(config.homeAssistantUrl, sizeof(config.homeAssistantUrl), url);
  const String submittedToken = server.arg("haToken");
  if (!submittedToken.isEmpty()) {
    clockConfigCopy(config.homeAssistantToken,
                    sizeof(config.homeAssistantToken), submittedToken);
  }
  clockConfigCopy(config.weatherEntityId, sizeof(config.weatherEntityId),
                  server.arg("weatherEntity"));
  clockConfigCopy(config.sunEntityId, sizeof(config.sunEntityId),
                  sunEntity);
  String dayNightLightEntity = server.arg("dayNightLightEntity");
  dayNightLightEntity.trim();
  clockConfigCopy(config.dayNightLightEntityId,
                  sizeof(config.dayNightLightEntityId), dayNightLightEntity);
  const int sunriseOffsetMinutes = server.arg("sunriseOffsetMinutes").toInt();
  const int sunsetOffsetMinutes = server.arg("sunsetOffsetMinutes").toInt();
  if (sunriseOffsetMinutes < -60 || sunriseOffsetMinutes > 60 ||
      sunriseOffsetMinutes % 15 != 0 || sunsetOffsetMinutes < -60 ||
      sunsetOffsetMinutes > 60 || sunsetOffsetMinutes % 15 != 0) {
    sendError(400,
              F("Posuny SUN musí být od -60 do +60 minut po 15 minutách."));
    return;
  }
  config.sunriseOffsetMinutes = static_cast<int8_t>(sunriseOffsetMinutes);
  config.sunsetOffsetMinutes = static_cast<int8_t>(sunsetOffsetMinutes);
  config.animatedWeatherIcons = server.arg("animatedWeatherIcons") == "1";
  const String weatherIconStyle = server.arg("weatherIconStyle");
  if (weatherIconStyle.isEmpty() && !config.animatedWeatherIcons) {
    // Disabled HTML controls are omitted from form submissions. Preserve the
    // stored style so older configuration pages can still disable animations.
  } else if (weatherIconStyle == "monochrome") {
    config.weatherIconStyle = CLOCK_WEATHER_ICON_STYLE_MONOCHROME;
  } else if (weatherIconStyle == "flat") {
    config.weatherIconStyle = CLOCK_WEATHER_ICON_STYLE_FLAT;
  } else if (weatherIconStyle == "line") {
    config.weatherIconStyle = CLOCK_WEATHER_ICON_STYLE_LINE;
  } else {
    sendError(400, F("Styl animovaných ikon počasí není platný."));
    return;
  }
  readSideFromForm("left", config.leftSide, config.leftValue);
  readSideFromForm("right", config.rightSide, config.rightValue);
  readMetricFromForm("metricA", config.metricA);
  readMetricFromForm("metricB", config.metricB);
  if (!readColorScaleFromForm("leftValueColor",
                              config.leftValueColorScale) ||
      !readColorScaleFromForm("rightValueColor",
                              config.rightValueColorScale) ||
      !readColorScaleFromForm("metricAColor", config.metricAColorScale) ||
      !readColorScaleFromForm("metricBColor", config.metricBColorScale)) {
    sendError(400, F("Barevná škála musí obsahovat 1 až 10 platných bodů bez duplicitních hodnot."));
    return;
  }
  config.leftSide.color = config.leftValueColorScale.points[0].color;
  config.rightSide.color = config.rightValueColorScale.points[0].color;
  for (size_t index = 0; index < CLOCK_VALUE_SLOT_COUNT; ++index) {
    if (!readValueSlotFromForm(index, clockConfigValueSlot(config, index))) {
      sendError(400,
                F("Barevná škála hodnoty musí obsahovat 1 až 10 platných bodů "
                  "bez duplicitních hodnot."));
      return;
    }
    readValueSlotBatteryFromForm(
        index, clockConfigValueSlotBatteryEntityId(config, index),
        CLOCK_ENTITY_ID_LENGTH);
  }
  config.dayBrightness =
      constrain(server.arg("dayBrightness").toInt(), 1, 100);
  config.nightBrightness =
      constrain(server.arg("nightBrightness").toInt(), 1, 100);
  config.automaticDayNight = automaticDayNight;
  // Zhasnutí v noci (schéma 58). Stránka ze starší verze pole neposílá;
  // uložené volby pak zůstanou.
  if (server.hasArg("nightDisplayOff"))
    config.displayExtras.nightDisplayOff = server.arg("nightDisplayOff") == "1";
  if (server.hasArg("nightWakeSeconds")) {
    const long wakeSeconds = server.arg("nightWakeSeconds").toInt();
    if (wakeSeconds < CLOCK_NIGHT_WAKE_MIN_SECONDS ||
        wakeSeconds > CLOCK_NIGHT_WAKE_MAX_SECONDS) {
      sendError(400, F("Doba rozsvícení po dotyku musí být 10 až 120 s."));
      return;
    }
    config.displayExtras.nightWakeSeconds = static_cast<uint8_t>(wakeSeconds);
  }
  const String nightVisualMode = server.arg("nightVisualMode");
  if (nightVisualMode == "red") {
    config.nightVisualMode = CLOCK_NIGHT_VISUAL_RED;
  } else if (nightVisualMode == "brightness") {
    config.nightVisualMode = CLOCK_NIGHT_VISUAL_BRIGHTNESS_ONLY;
  } else {
    sendError(400, F("Vzhled nočního režimu není platný."));
    return;
  }
  config.automaticFirmwareUpdate =
      server.arg("automaticFirmwareUpdate") == "1";
  const String timeColonEffect = server.arg("timeColonEffect");
  if (timeColonEffect == "steady")
    config.timeColonEffect = CLOCK_TIME_COLON_STEADY;
  else if (timeColonEffect == "blink")
    config.timeColonEffect = CLOCK_TIME_COLON_BLINK;
  else if (timeColonEffect == "fade")
    config.timeColonEffect = CLOCK_TIME_COLON_FADE;
  else {
    sendError(400, F("Efekt dvojtečky hodin není platný."));
    return;
  }
  // Ciferníky (schéma 59). Stránka ze starší verze pole neposílá; uložené
  // volby pak zůstanou.
  if (server.hasArg("retroGhostPercent")) {
    ClockFacesConfig faces = config.faces;
    if (!parseHtmlColor(server.arg("retroBackgroundColor"),
                        faces.retroBackgroundColor) ||
        !parseHtmlColor(server.arg("retroForegroundColor"),
                        faces.retroForegroundColor)) {
      sendError(400, F("Barva retro LCD není platná."));
      return;
    }
    const int ghost = server.arg("retroGhostPercent").toInt();
    if (ghost < 0 || ghost > CLOCK_RETRO_MAX_GHOST_PERCENT) {
      sendError(400, F("Neaktivní segmenty retro LCD musí být 0 až 50 %."));
      return;
    }
    faces.retroGhostPercent = static_cast<uint8_t>(ghost);
    if (!parseRetroSource(server.arg("retroLeftSource"), true, false,
                          faces.retroLeftSource) ||
        !parseRetroSource(server.arg("retroRightSource"), true, false,
                          faces.retroRightSource) ||
        !parseRetroSource(server.arg("retroBarSource"), false, true,
                          faces.retroBarSource)) {
      sendError(400, F("Hodnota retro LCD není v nabídce."));
      return;
    }
    const int leftDigits = server.arg("retroLeftDigits").toInt();
    const int rightDigits = server.arg("retroRightDigits").toInt();
    if (leftDigits < CLOCK_RETRO_MIN_DIGITS || leftDigits > CLOCK_RETRO_MAX_DIGITS ||
        rightDigits < CLOCK_RETRO_MIN_DIGITS || rightDigits > CLOCK_RETRO_MAX_DIGITS) {
      sendError(400, F("Počet číslic retro LCD musí být 1 až 4."));
      return;
    }
    faces.retroLeftDigits = static_cast<uint8_t>(leftDigits);
    faces.retroRightDigits = static_cast<uint8_t>(rightDigits);
    const int segments = server.arg("retroBarSegments").toInt();
    if (segments < CLOCK_RETRO_MIN_SEGMENTS || segments > CLOCK_RETRO_MAX_SEGMENTS) {
      sendError(400, F("Ukazatel retro LCD musí mít 5 až 50 segmentů."));
      return;
    }
    faces.retroBarSegments = static_cast<uint8_t>(segments);
    const float barMin = server.arg("retroBarMin").toFloat();
    const float barMax = server.arg("retroBarMax").toFloat();
    if (!std::isfinite(barMin) || !std::isfinite(barMax) || barMin >= barMax) {
      sendError(400, F("Začátek ukazatele retro LCD musí být menší než konec."));
      return;
    }
    faces.retroBarMin = barMin;
    faces.retroBarMax = barMax;
    const int retroDate = server.arg("retroDateFormat").toInt();
    if (retroDate < 0 || retroDate >= CLOCK_RETRO_DATE_FORMAT_COUNT) {
      sendError(400, F("Formát data retro LCD není v nabídce."));
      return;
    }
    faces.retroDateFormat = static_cast<uint8_t>(retroDate);
    faces.retroFixedWeekday = server.arg("retroFixedWeekday") == "1";
    faces.retroSeconds = server.arg("retroSeconds") == "1";
    faces.forecastFanEnabled = server.arg("forecastFanEnabled") == "1";
    const int fanHours = server.arg("forecastFanHours").toInt();
    if (fanHours != 12 && fanHours != 24) {
      sendError(400, F("Prstenec předpovědi umí 12 nebo 24 hodin."));
      return;
    }
    faces.forecastFanHours = static_cast<uint8_t>(fanHours);
    config.faces = faces;
  }
  config.showLeadingHourZero = server.arg("showLeadingHourZero") == "1";
  const String timeFont = server.arg("timeFont");
  if (timeFont == "barlow")
    config.timeFont = CLOCK_TIME_FONT_BARLOW;
  else if (timeFont == "liberation")
    config.timeFont = CLOCK_TIME_FONT_LIBERATION_SANS;
  else if (timeFont == "lcd")
    config.timeFont = CLOCK_TIME_FONT_LCD;
  else if (timeFont == "doto")
    config.timeFont = CLOCK_TIME_FONT_DOTO;
  else {
    sendError(400, F("Font hodin není platný."));
    return;
  }
  const String dateFormat = server.arg("dateFormat");
  if (dateFormat == "weekday-day-month")
    config.dateFormat = CLOCK_DATE_FORMAT_WEEKDAY_DAY_MONTH;
  else if (dateFormat == "numeric")
    config.dateFormat = CLOCK_DATE_FORMAT_NUMERIC;
  else if (dateFormat == "day-month-year")
    config.dateFormat = CLOCK_DATE_FORMAT_DAY_MONTH_YEAR;
  else if (dateFormat == "weekday-day-month-year")
    config.dateFormat = CLOCK_DATE_FORMAT_WEEKDAY_DAY_MONTH_YEAR;
  else if (dateFormat == "day-month")
    config.dateFormat = CLOCK_DATE_FORMAT_DAY_MONTH;
  else if (dateFormat == "hidden")
    config.dateFormat = CLOCK_DATE_FORMAT_HIDDEN;
  else {
    sendError(400, F("Formát data není platný."));
    return;
  }
  if (!parseHtmlColor(server.arg("timeColor"), config.timeColor) ||
      !parseHtmlColor(server.arg("dateColor"), config.dateColor) ||
      !parseHtmlColor(server.arg("leftWeatherIconColor"),
                      config.leftWeatherIconColor) ||
      !parseHtmlColor(server.arg("rightWeatherIconColor"),
                      config.rightWeatherIconColor)) {
    sendError(400, F("Barva hodin, data nebo ikon není platná."));
    return;
  }
  const String secondEffect = server.arg("secondEffect");
  if (secondEffect != "off" && secondEffect != "dots" && secondEffect != "line" &&
      secondEffect != "comet") {
    sendError(400, F("Efekt zobrazení vteřin není platný."));
    return;
  }
  config.secondRingEnabled = secondEffect != "off";
  if (secondEffect != "off" && server.hasArg("secondRingEnabled")) {
    // Kompatibilita se starší webovou stránkou se samostatným přepínačem.
    config.secondRingEnabled = server.arg("secondRingEnabled") == "1";
  }
  if (secondEffect == "comet")
    config.secondEffect = CLOCK_SECOND_EFFECT_COMET;
  else if (secondEffect == "line")
    config.secondEffect = CLOCK_SECOND_EFFECT_LINE;
  else
    config.secondEffect = CLOCK_SECOND_EFFECT_DOTS;
  uint32_t secondRingBackgroundColor;
  if (!parseHtmlColor(server.arg("secondRingBackgroundColor"),
                      secondRingBackgroundColor)) {
    sendError(400, F("Barva pozadí vteřin není platná."));
    return;
  }
  config.secondRingBackgroundColor = secondRingBackgroundColor;
  config.secondRingBackgroundBrightness = constrain(
      server.arg("secondRingBackgroundBrightness").toInt(), 0, 255);
  config.secondRingBackgroundDotSize =
      constrain(server.arg("secondRingBackgroundDotSize").toInt(), 1, 10);
  config.secondDotSize =
      constrain(server.arg("secondDotSize").toInt(), 1, 10);
  uint32_t secondDotColor;
  if (!parseHtmlColor(server.arg("secondDotColor"), secondDotColor)) {
    sendError(400, F("Barva aktivních vteřin není platná."));
    return;
  }
  config.secondDotColor = secondDotColor;
  config.secondDotBrightness =
      constrain(server.arg("secondDotBrightness").toInt(), 0, 255);
  config.schemaVersion = CLOCK_CONFIG_SCHEMA_VERSION;

  ClockAppearanceConfig appearance;
  if (!readAppearanceFromRequest(appearance)) {
    sendError(400, F("Typ nebo tón hodin není platný."));
    return;
  }

  if (configSaveCallback == nullptr ||
      !configSaveCallback(config, !submittedToken.isEmpty())) {
    sendError(500, F("Nastavení se nepodařilo uložit do paměti."));
    return;
  }
  if (currentAppearanceSaveCallback == nullptr ||
      !currentAppearanceSaveCallback(appearance)) {
    sendError(500, F("Vzhled hodin se nepodařilo uložit do paměti."));
    return;
  }
  if (!persistWebMode(requestedWebMode)) {
    sendError(500, F("Režim webového serveru se nepodařilo uložit."));
    return;
  }
  if (deviceNameChanged) {
    if (!deviceNamePersist(requestedDeviceName)) {
      sendError(500, F("Název zařízení se nepodařilo uložit."));
      return;
    }
    clockConfigCopy(deviceName, sizeof(deviceName), requestedDeviceName);
  }
  lastSaveConfirmationId = saveConfirmationId;
  extendWebAvailability();
  sendJson(200, F("{\"ok\":true}"));
  applyWebMode(requestedWebMode);
  if (deviceNameChanged && deviceNameChangedCallback != nullptr)
    deviceNameChangedCallback(deviceName);
}

// Zkouška kanálu zpráv z prohlížeče. Stahuje adresu z formuláře, ne uloženou,
// takže se dá ověřit ještě před uložením. Samotné stažení dělá úloha kanálu:
// ověření proti svazku kořenů Mozilly potřebuje víc zásobníku, než má smyčka,
// ve které běží tenhle web server. Výsledek se ukládá stranou od mezipaměti
// obrazovky, takže zkoušená adresa nepřepíše zprávy, které hodiny ukazují.
void handleRssTest() {
  ClockRssConfig probe;
  String url = server.arg("rssUrl");
  url.trim();
  if (url.isEmpty()) url = currentConfig().rss.url;
  if (url.isEmpty()) {
    sendError(400, F("Doplň adresu kanálu zpráv."));
    return;
  }
  if (url.length() >= CLOCK_RSS_URL_LENGTH) {
    sendError(400, F("Adresa kanálu zpráv je příliš dlouhá."));
    return;
  }
  if (rssProbeCallback == nullptr) {
    sendError(503, F("Zkouška kanálu zpráv nyní není dostupná."));
    return;
  }
  clockConfigCopy(probe.url, sizeof(probe.url), url);
  const int requestedCount = server.arg("rssItemCount").toInt();
  probe.itemCount = static_cast<uint8_t>(
      requestedCount >= CLOCK_RSS_MIN_ITEMS && requestedCount <= CLOCK_RSS_MAX_ITEMS
          ? requestedCount
          : 5);
  int httpStatus = 0;
  String error;
  if (!rssProbeCallback(probe, httpStatus, error)) {
    sendError(502, error.isEmpty() ? String(F("Kanál se nepodařilo načíst."))
                                   : error);
    return;
  }
  RssProbeStatus status;
  rssServiceProbeStatus(status);
  String result;
  result.reserve(1024);
  result = F("{\"ok\":true,\"channel\":\"");
  result += jsonEscape(status.channelTitle);
  result += F("\",\"items\":[");
  struct ItemContext {
    String *result;
    bool first;
  } context{&result, true};
  rssServiceVisitProbeItems(
      [](size_t, const RssDisplayItem &item, void *rawContext) {
        ItemContext &target = *static_cast<ItemContext *>(rawContext);
        if (!target.first) *target.result += ',';
        target.first = false;
        *target.result += F("{\"time\":\"");
        *target.result += jsonEscape(item.time);
        *target.result += F("\",\"title\":\"");
        *target.result += jsonEscape(item.title);
        *target.result += F("\"}");
      },
      &context);
  result += F("]}");
  sendJson(200, result);
}

// Náhled rozvrhu pro web: stejné řádky, jaké dostane displej.
void appendSchoolFeedJson(String &result, const SchoolFeed &feed) {
  result += F("{\"ok\":true,\"student\":\"");
  result += jsonEscape(feed.student);
  result += F("\",\"days\":[");
  for (size_t dayIndex = 0; dayIndex < feed.dayCount; ++dayIndex) {
    const SchoolDay &day = feed.days[dayIndex];
    if (dayIndex > 0) result += ',';
    result += F("{\"day\":\"");
    result += jsonEscape(day.day);
    result += F("\",\"weekday\":\"");
    result += jsonEscape(day.weekday);
    result += F("\",\"end\":\"");
    result += jsonEscape(day.end);
    result += F("\",\"lessons\":[");
    for (size_t index = 0; index < day.lessonCount; ++index) {
      const SchoolLesson &lesson = day.lessons[index];
      if (index > 0) result += ',';
      result += F("{\"hour\":\"");
      result += jsonEscape(lesson.hour);
      result += F("\",\"subject\":\"");
      result += jsonEscape(lesson.subject);
      result += F("\",\"note\":\"");
      result += jsonEscape(lesson.note);
      result += F("\",\"state\":");
      result += static_cast<unsigned>(lesson.state);
      result += '}';
    }
    result += F("]}");
  }
  result += ']';
  // Server s vypnutými úkoly klíč neposílá; náhled pak nepíše "Žádné úkoly".
  if (feed.hasHomework) result += F(",\"homework\":[");
  for (size_t index = 0; feed.hasHomework && index < feed.homeworkCount;
       ++index) {
    const SchoolHomework &task = feed.homework[index];
    if (index > 0) result += ',';
    result += F("{\"due\":\"");
    result += jsonEscape(task.due);
    result += F("\",\"subject\":\"");
    result += jsonEscape(task.subject);
    result += F("\",\"title\":\"");
    result += jsonEscape(task.title);
    result += F("\"}");
  }
  if (feed.hasHomework) result += ']';
  if (feed.hasMessages) {
    result += F(",\"messageCount\":");
    result += static_cast<unsigned>(feed.messageTotal);
    result += F(",\"messages\":[");
    for (size_t index = 0; index < feed.messageCount; ++index) {
      const SchoolMessage &message = feed.messages[index];
      if (index > 0) result += ',';
      result += F("{\"when\":\"");
      result += jsonEscape(message.when);
      result += F("\",\"sender\":\"");
      result += jsonEscape(message.sender);
      result += F("\",\"title\":\"");
      result += jsonEscape(message.title);
      result += F("\"}");
    }
    result += ']';
  }
  if (feed.hasMarks) {
    result += F(",\"markCount\":");
    result += static_cast<unsigned>(feed.markTotal);
    result += F(",\"marks\":[");
    for (size_t index = 0; index < feed.markCount; ++index) {
      const SchoolMark &mark = feed.marks[index];
      if (index > 0) result += ',';
      result += F("{\"when\":\"");
      result += jsonEscape(mark.when);
      result += F("\",\"subject\":\"");
      result += jsonEscape(mark.subject);
      result += F("\",\"abbrev\":\"");
      result += jsonEscape(mark.abbrev);
      result += F("\",\"mark\":\"");
      result += jsonEscape(mark.mark);
      result += F("\",\"theme\":\"");
      result += jsonEscape(mark.theme);
      result += F("\"}");
    }
    result += ']';
  }
  if (feed.hasTests) {
    result += F(",\"testCount\":");
    result += static_cast<unsigned>(feed.testTotal);
    result += F(",\"tests\":[");
    for (size_t index = 0; index < feed.testCount; ++index) {
      const SchoolTest &test = feed.tests[index];
      if (index > 0) result += ',';
      result += F("{\"when\":\"");
      result += jsonEscape(test.when);
      result += F("\",\"subject\":\"");
      result += jsonEscape(test.subject);
      result += F("\",\"abbrev\":\"");
      result += jsonEscape(test.abbrev);
      result += F("\",\"theme\":\"");
      result += jsonEscape(test.theme);
      result += test.done ? F("\",\"done\":true}") : F("\"}");
    }
    result += ']';
  }
  if (feed.hasMeals) {
    result += F(",\"meals\":[");
    for (size_t index = 0; index < feed.mealCount; ++index) {
      const SchoolMeal &meal = feed.meals[index];
      if (index > 0) result += ',';
      result += F("{\"when\":\"");
      result += jsonEscape(meal.when);
      result += F("\",\"who\":\"");
      result += jsonEscape(meal.who);
      result += F("\",\"text\":\"");
      result += jsonEscape(meal.text);
      result += F("\"}");
    }
    result += ']';
  }
  if (feed.hasNotices) {
    result += F(",\"noticeCount\":");
    result += static_cast<unsigned>(feed.noticeTotal);
    result += F(",\"notices\":[");
    for (size_t index = 0; index < feed.noticeCount; ++index) {
      const SchoolNotice &notice = feed.notices[index];
      if (index > 0) result += ',';
      result += F("{\"when\":\"");
      result += jsonEscape(notice.when);
      result += F("\",\"title\":\"");
      result += jsonEscape(notice.title);
      result += F("\",\"text\":\"");
      result += jsonEscape(notice.text);
      result += F("\"}");
    }
    result += ']';
  }
  if (feed.hasFamily) {
    result += F(",\"familyCount\":");
    result += static_cast<unsigned>(feed.familyTotal);
    result += F(",\"family\":[");
    for (size_t index = 0; index < feed.familyCount; ++index) {
      const SchoolNotice &line = feed.family[index];
      if (index > 0) result += ',';
      result += F("{\"when\":\"");
      result += jsonEscape(line.when);
      result += F("\",\"title\":\"");
      result += jsonEscape(line.title);
      result += F("\",\"text\":\"");
      result += jsonEscape(line.text);
      result += F("\"}");
    }
    result += ']';
  }
  result += '}';
}

// Adresa, skupiny a nejmenší výška družic z požadavku. Totéž kontroluje uložení
// i zkouška, aby zkouška nepustila adresu, kterou by uložení odmítlo.
bool readSatellitesRequest(String &url, uint8_t &groups, int &minElevation,
                           String &error) {
  url = server.arg("satellitesUrl");
  url.trim();
  if (url.length() >= CLOCK_SATELLITES_URL_LENGTH) {
    error = F("Adresa serveru družic je příliš dlouhá.");
    return false;
  }
  if (!url.isEmpty() && !url.startsWith("http://") &&
      !url.startsWith("https://")) {
    error = F("Adresa serveru družic musí začínat http:// nebo https://.");
    return false;
  }
  // Heslo po http:// by šlo sítí čitelně, stejně jako poloha hodin.
  if (url.startsWith("http://") && clockConfigUrlHasCredentials(url.c_str())) {
    error = F("Adresa serveru družic s heslem musí začínat https://.");
    return false;
  }
  if (!parseSatelliteGroups(server.arg("satellitesGroups"), groups)) {
    error = F("Neznámá skupina družic.");
    return false;
  }
  const String minText = server.arg("satellitesMinElevation");
  minElevation = minText.toInt();
  if (minText.isEmpty() || minElevation < 0 ||
      minElevation > CLOCK_SATELLITES_MAX_MIN_ELEVATION) {
    error = F("Nejmenší výška družic musí být od 0 do 60 stupňů.");
    return false;
  }
  return true;
}

void handleSatellitesTest() {
  String url;
  uint8_t groups = 0;
  int minElevation = 0;
  String error;
  if (!readSatellitesRequest(url, groups, minElevation, error)) {
    sendError(400, error);
    return;
  }
  if (url.isEmpty()) {
    sendError(400, F("Doplň adresu serveru družic."));
    return;
  }
  if (groups == 0) {
    sendError(400, F("Vyber aspoň jednu skupinu družic."));
    return;
  }
  if (satellitesProbeCallback == nullptr) {
    sendError(503, F("Zkouška družic nyní není dostupná."));
    return;
  }
  ClockSatellitesConfig probe;
  clockConfigCopy(probe.url, sizeof(probe.url), url);
  probe.groups = groups;
  probe.minElevationDeg = static_cast<uint8_t>(minElevation);
  // Výsledek má přes kilobajt; na zásobníku smyčky, ne v interní .bss.
  SatelliteProbeResult probeResult;
  if (!satellitesProbeCallback(probe, probeResult)) {
    sendError(502, probeResult.error[0] != '\0'
                       ? String(probeResult.error)
                       : String(F("Družice se nepodařilo načíst.")));
    return;
  }
  String result;
  result.reserve(1536);
  result += F("{\"ok\":true,\"count\":");
  result += probeResult.count;
  result += F(",\"total\":");
  result += probeResult.serverTotal;
  result += F(",\"ageHours\":");
  result += probeResult.elementAgeHours;
  result += F(",\"dark\":");
  result += probeResult.observerDark ? F("true") : F("false");
  result += F(",\"pending\":");
  result += probeResult.pending ? F("true") : F("false");
  result += F(",\"problem\":\"");
  result += jsonEscape(probeResult.problem);
  result += '"';
  result += F(",\"passes\":[");
  uint8_t writtenPasses = 0;
  for (uint8_t index = 0; index < probeResult.passCount; ++index) {
    const SatellitePass &pass = probeResult.passes[index];
    if (!pass.valid) continue;
    if (writtenPasses++ > 0) result += ',';
    result += F("{\"name\":\"");
    result += jsonEscape(pass.name);
    result += F("\",\"rise\":");
    result += String(static_cast<unsigned long>(pass.rise));
    result += F(",\"set\":");
    result += String(static_cast<unsigned long>(pass.set));
    result += F(",\"max\":");
    result += pass.maxElevationDeg;
    result += F(",\"visible\":");
    result += pass.visible ? F("true") : F("false");
    result += '}';
  }
  result += ']';
  result += F(",\"satellites\":[");
  for (uint8_t index = 0; index < probeResult.entryCount; ++index) {
    const SatelliteProbeEntry &entry = probeResult.entries[index];
    if (index > 0) result += ',';
    result += F("{\"name\":\"");
    result += jsonEscape(entry.name);
    result += F("\",\"group\":\"");
    result += satelliteGroupName(entry.group);
    result += F("\",\"elevation\":");
    result += static_cast<int>(std::lround(entry.elevationDeg));
    result += F(",\"azimuth\":");
    result += static_cast<int>(std::lround(entry.azimuthDeg)) % 360;
    result += F(",\"sunlit\":");
    result += entry.sunlit ? F("true") : F("false");
    result += '}';
  }
  result += F("]}");
  sendJson(200, result);
}

void handleSchoolTest() {
  ClockSchoolConfig probe;
  String url = server.arg("schoolUrl");
  url.trim();
  if (url.isEmpty()) url = currentConfig().school.url;
  if (url.isEmpty()) {
    sendError(400, F("Doplň adresu rozvrhu."));
    return;
  }
  if (url.length() >= CLOCK_SCHOOL_URL_LENGTH) {
    sendError(400, F("Adresa rozvrhu je příliš dlouhá."));
    return;
  }
  if (url.startsWith("http://") && clockConfigUrlHasCredentials(url.c_str())) {
    sendError(400, F("Adresa rozvrhu s heslem musí začínat https://."));
    return;
  }
  if (schoolProbeCallback == nullptr) {
    sendError(503, F("Zkouška rozvrhu nyní není dostupná."));
    return;
  }
  clockConfigCopy(probe.url, sizeof(probe.url), url);
  int httpStatus = 0;
  String error;
  if (!schoolProbeCallback(probe, httpStatus, error)) {
    sendError(502, error.isEmpty() ? String(F("Rozvrh se nepodařilo načíst."))
                                   : error);
    return;
  }
  String result;
  result.reserve(3072);
  if (!schoolServiceVisitProbe(
          [](const SchoolFeed &feed, void *context) {
            appendSchoolFeedJson(*static_cast<String *>(context), feed);
          },
          &result)) {
    sendError(503, F("Náhled rozvrhu nyní není dostupný."));
    return;
  }
  sendJson(200, result);
}

void handleAgendaTest() {
  ClockAgendaConfig probe;
  String url = server.arg("agendaUrl");
  url.trim();
  if (url.isEmpty()) url = currentConfig().agenda.url;
  if (url.isEmpty()) {
    sendError(400, F("Doplň adresu agendy."));
    return;
  }
  if (url.length() >= CLOCK_AGENDA_URL_LENGTH) {
    sendError(400, F("Adresa agendy je příliš dlouhá."));
    return;
  }
  if (agendaProbeCallback == nullptr) {
    sendError(503, F("Zkouška agendy nyní není dostupná."));
    return;
  }
  clockConfigCopy(probe.url, sizeof(probe.url), url);
  ClockAgendaCalendarsConfig calendars;
  if (server.hasArg("agendaHiddenCalendars") &&
      !parseAgendaHiddenMask(server.arg("agendaHiddenCalendars"),
                             calendars.hiddenMask)) {
    sendError(400, F("Výběr kalendářů agendy není platný."));
    return;
  }
  const String typedKey = server.arg("agendaPrivateKey");
  if (!typedKey.isEmpty()) {
    if (typedKey.length() >= CLOCK_AGENDA_PRIVATE_KEY_LENGTH ||
        !clockConfigAgendaPrivateKeyValid(typedKey.c_str())) {
      sendError(400, F("Heslo k soukromým kalendářům smí mít nejvýš 63 znaků "
                       "bez diakritiky."));
      return;
    }
    clockConfigCopy(calendars.privateKey, sizeof(calendars.privateKey),
                    typedKey);
  } else if (server.arg("agendaPrivateKeyClear") != "1") {
    // Uložené heslo jen na tutéž adresu, na kterou bylo zadané - zkouška cizí
    // adresy ho nesmí vynést ven.
    const ClockConfig &stored = currentConfig();
    if (normalizedUrl(url) == normalizedUrl(stored.agenda.url)) {
      clockConfigCopy(calendars.privateKey, sizeof(calendars.privateKey),
                      stored.agendaCalendars.privateKey);
    }
  }
  int httpStatus = 0;
  String error;
  if (!agendaProbeCallback(probe, calendars, httpStatus, error)) {
    sendError(502, error.isEmpty() ? String(F("Agendu se nepodařilo načíst."))
                                   : error);
    return;
  }
  AgendaProbeStatus status;
  agendaServiceProbeStatus(status);
  String result;
  result.reserve(1024);
  // Prázdná agenda je platná odpověď, ne chyba: web ukáže nula událostí a
  // majitel z toho pozná, že adresa i sdílení kalendáře fungují.
  result = F("{\"ok\":true,\"count\":");
  result += status.count;
  result += F(",\"calendars\":");
  appendAgendaCalendarsJson(result, status.calendars);
  result += F(",\"items\":[");
  struct ItemContext {
    String *result;
    bool first;
  } context{&result, true};
  agendaServiceVisitProbeItems(
      [](size_t, const AgendaDisplayItem &item, void *rawContext) {
        ItemContext &target = *static_cast<ItemContext *>(rawContext);
        if (!target.first) *target.result += ',';
        target.first = false;
        *target.result += F("{\"day\":\"");
        *target.result += jsonEscape(item.day);
        *target.result += F("\",\"time\":\"");
        *target.result += jsonEscape(item.time);
        *target.result += F("\",\"title\":\"");
        *target.result += jsonEscape(item.title);
        *target.result += F("\",\"calendar\":");
        *target.result += item.calendar;
        *target.result += '}';
      },
      &context);
  result += F("]}");
  sendJson(200, result);
}

void appendTmepValueJson(String &result, const char *field,
                         const TmepValue &value, bool &first) {
  if (!value.available || value.unit[0] == '\0') return;
  if (!first) result += ',';
  first = false;
  result += F("{\"field\":\"");
  result += field;
  result += F("\",\"value\":");
  result += String(value.value, static_cast<unsigned int>(value.decimals));
  result += F(",\"unit\":\"");
  result += jsonEscape(value.unit);
  result += F("\",\"decimals\":");
  result += value.decimals;
  result += '}';
}

void appendTmepCatalogJson(const TmepCatalog &catalog, void *rawResult) {
  String &result = *static_cast<String *>(rawResult);
  result.reserve(8192);
  result = F("{\"ok\":true,\"truncated\":");
  result += catalog.truncated ? F("true") : F("false");
  result += F(",\"sensors\":[");
  for (size_t index = 0; index < catalog.count; ++index) {
    if (index > 0) result += ',';
    const TmepSensor &sensor = catalog.sensors[index];
    result += F("{\"id\":\"");
    result += jsonEscape(sensor.id);
    result += F("\",\"title\":\"");
    result += jsonEscape(sensor.title);
    result += F("\",\"domain\":\"");
    result += jsonEscape(sensor.domain);
    result += F("\",\"location\":\"");
    result += jsonEscape(sensor.location);
    result += F("\",\"measuredAt\":\"");
    result += jsonEscape(sensor.measuredAt);
    result += F("\",\"values\":[");
    bool first = true;
    appendTmepValueJson(result, "teplota", sensor.temperature, first);
    appendTmepValueJson(result, "vlhkost", sensor.humidity, first);
    appendTmepValueJson(result, "tlak", sensor.pressure, first);
    appendTmepValueJson(result, "rssi", sensor.rssi, first);
    appendTmepValueJson(result, "napeti", sensor.voltage, first);
    result += F("]}");
  }
  result += F("]}");
}

void handleTmepTest() {
  const ClockConfig &config = currentConfig();
  String exportId = config.tmepExportId;
  String exportKey = config.tmepExportKey;

  const String submittedTmepUrl = server.arg("tmepExportUrl");
  if (!submittedTmepUrl.isEmpty() &&
      !parseTmepExportUrl(submittedTmepUrl, exportId, exportKey)) {
    sendError(400, F("Exportní URL TMEP není platná."));
    return;
  }
  if (exportId.isEmpty() || exportKey.isEmpty()) {
    sendError(400, F("Zadej exportní URL TMEP."));
    return;
  }
  int status = HTTPC_ERROR_CONNECTION_REFUSED;
  String error;
  String result;
  const bool useCache = server.arg("cachedOnly") == "1" &&
                        submittedTmepUrl.isEmpty() &&
                        tmepVisitCachedCatalog(
                            exportId.c_str(), exportKey.c_str(),
                            appendTmepCatalogJson, &result);
  if (!useCache && server.arg("cachedOnly") == "1") {
    sendError(409, F("Hodnoty TMEP zatím nejsou načtené."));
    return;
  }
  if (!useCache &&
      !tmepFetchCatalog(exportId.c_str(), exportKey.c_str(),
                        appendTmepCatalogJson, &result,
                        NetworkDiagnosticKind::TmepTest, status, error)) {
    sendError(status == HTTP_CODE_OK ? 401 : 502, error);
    return;
  }

  sendJson(200, result);
}

void handleTmepRemove() {
  ClockConfig &config = currentConfig();
  if (config.tmepExportId[0] == '\0' && config.tmepExportKey[0] == '\0') {
    sendError(409, F("TMEP.cz už není nastavené."));
    return;
  }
  NetworkOperationGuard networkGuard(8000);
  if (!networkGuard) {
    sendError(503, F("Síť je právě vytížená jinou operací."));
    return;
  }

  static const char *fallbackValues[] = {
      "temperature_2m", "apparent_temperature", "relative_humidity_2m",
      "pressure_msl"};
  static const char *fallbackNames[] = {"TEPLOTA", "POCITOVÁ", "VLHKOST",
                                        "TLAK"};
  config.tmepExportId[0] = '\0';
  config.tmepExportKey[0] = '\0';
  for (size_t index = 0; index < 4; ++index) {
    if (config.tmepSlots[index].enabled) {
      clockConfigCopy(config.openMeteoSlots[index].value,
                      sizeof(config.openMeteoSlots[index].value),
                      fallbackValues[index]);
      clockConfigCopy(config.openMeteoSlots[index].name,
                      sizeof(config.openMeteoSlots[index].name),
                      fallbackNames[index]);
    }
    config.tmepSlots[index] = ClockTmepSlotConfig{};
  }
  config.schemaVersion = CLOCK_CONFIG_SCHEMA_VERSION;
  if (configSaveCallback == nullptr || !configSaveCallback(config, false)) {
    sendError(500, F("TMEP.cz se nepodařilo odebrat z paměti."));
    return;
  }
  tmepClearCachedCatalog();
  networkDiagnosticsReset(NetworkDiagnosticKind::TmepRuntime);
  networkDiagnosticsReset(NetworkDiagnosticKind::TmepTest);
  extendWebAvailability();
  sendJson(200, F("{\"ok\":true}"));
}

void handleSaveLanguage() {
  ClockConfig &config = currentConfig();
  const String language = server.arg("language");
  if (language == "cs")
    config.language = CLOCK_LANGUAGE_CZECH;
  else if (language == "en")
    config.language = CLOCK_LANGUAGE_ENGLISH;
  else {
    sendError(400, F("Jazyk není platný."));
    return;
  }
  config.schemaVersion = CLOCK_CONFIG_SCHEMA_VERSION;
  if (configSaveCallback == nullptr || !configSaveCallback(config, false)) {
    sendError(500, F("Nastavení se nepodařilo uložit do paměti."));
    return;
  }
  extendWebAvailability();
  sendJson(200, F("{\"ok\":true}"));
}

void handleRadarRangeState() {
  extendWebAvailability();
  uint16_t savedRadiusKm = 0;
  uint16_t activeRadiusKm = 0;
  radarRangeState(savedRadiusKm, activeRadiusKm);
  String result = F("{\"ok\":true,\"savedRadiusKm\":");
  result += savedRadiusKm;
  result += F(",\"activeRadiusKm\":");
  result += activeRadiusKm;
  result += F(",\"available\":");
  result += clockConfigRadarAvailable(currentConfig()) ? F("true")
                                                        : F("false");
  result += '}';
  sendJson(200, result);
}

void handleRadarRangePreview() {
  extendWebAvailability();
  if (!clockConfigRadarAvailable(currentConfig())) {
    sendError(409, F("Meteoradar ČHMÚ je dostupný pouze pro lokality v České republice."));
    return;
  }
  const int radiusKm = server.arg("radiusKm").toInt();
  if (!validRadarRadius(radiusKm)) {
    sendError(400, F("Rozsah meteoradaru není platný."));
    return;
  }
  if (radiusKm == 0 &&
      !clockConfigWholeCountryRangeAvailable(currentConfig())) {
    sendError(409,
              F("Rozsah celé ČR je dostupný jen pro polohu v České republice."));
    return;
  }
  if (currentRadarRangePreviewCallback == nullptr ||
      !currentRadarRangePreviewCallback(static_cast<uint16_t>(radiusKm))) {
    sendError(503, F("Rozsah meteoradaru se nepodařilo změnit."));
    return;
  }
  handleRadarRangeState();
}

void handleClockAppearancePreview() {
  extendWebAvailability();
  ClockAppearanceConfig appearance;
  if (!readAppearanceFromRequest(appearance)) {
    sendError(400, F("Typ nebo tón hodin není platný."));
    return;
  }
  if (currentAppearancePreviewCallback == nullptr ||
      !currentAppearancePreviewCallback(appearance)) {
    sendError(503, F("Náhled vzhledu hodin se nepodařilo změnit."));
    return;
  }
  ClockAppearanceConfig saved;
  ClockAppearanceConfig active;
  appearanceState(saved, active);
  String result = F("{\"ok\":true,\"clockStyle\":\"");
  result += clockStyleSlug(saved.style);
  result += F("\",\"activeClockStyle\":\"");
  result += clockStyleSlug(active.style);
  result += F("\",\"analogToneColor\":\"");
  result += htmlColor(saved.analogToneColor);
  result += F("\",\"activeAnalogToneColor\":\"");
  result += htmlColor(active.analogToneColor);
  result += F("\",\"analogHandToneColor\":\"");
  result += htmlColor(saved.analogHandToneColor);
  result += F("\",\"activeAnalogHandToneColor\":\"");
  result += htmlColor(active.analogHandToneColor);
  result += F("\",\"analogCardinalAccentColor\":\"");
  result += htmlColor(saved.analogCardinalAccentColor);
  result += F("\",\"activeAnalogCardinalAccentColor\":\"");
  result += htmlColor(active.analogCardinalAccentColor);
  result += F("\",\"analogDateFormat\":\"");
  result += dateFormatName(saved.analogDateFormat);
  result += F("\",\"activeAnalogDateFormat\":\"");
  result += dateFormatName(active.analogDateFormat);
  result += F("\",\"analogDateColor\":\"");
  result += htmlColor(saved.analogDateColor);
  result += F("\",\"activeAnalogDateColor\":\"");
  result += htmlColor(active.analogDateColor);
  result += F("\",\"analogCardinalAccentsEnabled\":");
  result += saved.analogCardinalAccentsEnabled ? F("true") : F("false");
  result += F(",\"activeAnalogCardinalAccentsEnabled\":");
  result += active.analogCardinalAccentsEnabled ? F("true") : F("false");
  result += F(",\"analogOutlineHandsEnabled\":");
  result += saved.analogOutlineHandsEnabled ? F("true") : F("false");
  result += F(",\"activeAnalogOutlineHandsEnabled\":");
  result += active.analogOutlineHandsEnabled ? F("true") : F("false");
  result += F(",\"analogTintedDialEnabled\":");
  result += saved.analogTintedDialEnabled ? F("true") : F("false");
  result += F(",\"activeAnalogTintedDialEnabled\":");
  result += active.analogTintedDialEnabled ? F("true") : F("false");
  result += F(",\"analogTintedHandsEnabled\":");
  result += saved.analogTintedHandsEnabled ? F("true") : F("false");
  result += F(",\"activeAnalogTintedHandsEnabled\":");
  result += active.analogTintedHandsEnabled ? F("true") : F("false");
  result += F(",\"analogMonochromeValuesEnabled\":");
  result += saved.analogMonochromeValuesEnabled ? F("true") : F("false");
  result += F(",\"activeAnalogMonochromeValuesEnabled\":");
  result += active.analogMonochromeValuesEnabled ? F("true") : F("false");
  result += F(",\"analogValuesAboveHandsEnabled\":");
  result += saved.analogValuesAboveHandsEnabled ? F("true") : F("false");
  result += F(",\"activeAnalogValuesAboveHandsEnabled\":");
  result += active.analogValuesAboveHandsEnabled ? F("true") : F("false");
  result += F(",\"monochromeWeatherIconColor\":\"");
  result += htmlColor(saved.monochromeWeatherIconColor);
  result += F("\",\"activeMonochromeWeatherIconColor\":\"");
  result += htmlColor(active.monochromeWeatherIconColor);
  result += '"';
  result += F("}");
  sendJson(200, result);
}

void handleOpenMeteoLocation() {
  String city = server.arg("city");
  city.trim();
  if (city.length() < 2) {
    sendError(400, F("Zadej název města."));
    return;
  }
  networkDiagnosticsBegin(NetworkDiagnosticKind::OpenMeteoTest);
  NetworkOperationGuard networkGuard(8000);
  if (!networkGuard) {
    networkDiagnosticsEnd(NetworkDiagnosticKind::OpenMeteoTest, false,
                          HTTPC_ERROR_CONNECTION_REFUSED);
    sendError(503, F("Síť je právě vytížená jinou operací."));
    return;
  }
  WiFiClientSecure client;
  client.setCACert(FIRMWARE_RELEASE_ROOT_CA);
  client.setHandshakeTimeout(NETWORK_TLS_HANDSHAKE_TIMEOUT_S);
  HTTPClient http;
  http.setConnectTimeout(5000);
  http.setTimeout(8000);
  const bool englishLanguage =
      currentConfig().language == CLOCK_LANGUAGE_ENGLISH;
  const String url =
      String(F("https://geocoding-api.open-meteo.com/v1/search?count=10&language=")) +
      (englishLanguage ? F("en") : F("cs")) + F("&format=json&name=") +
      urlEncode(city);
  int status = HTTPC_ERROR_CONNECTION_REFUSED;
  String payload;
  if (http.begin(client, url)) {
    status = http.GET();
    if (status == HTTP_CODE_OK) payload = http.getString();
    http.end();
  }
  const bool ok = status == HTTP_CODE_OK && payload.indexOf(F("\"results\"")) >= 0;
  networkDiagnosticsEnd(NetworkDiagnosticKind::OpenMeteoTest, ok, status);
  if (!ok) {
    sendError(502, status == HTTP_CODE_OK
                       ? F("Město nebylo nalezeno.")
                       : F("Geokódovací služba nyní není dostupná."));
    return;
  }
  sendJson(200, payload);
}

void handleTestConnection() {
  String url;
  String token;
  resolveConnectionInput(url, token);
  if (!validHomeAssistantUrl(url) || url.isEmpty() || token.isEmpty()) {
    sendError(400, F("Doplň adresu Home Assistantu a token."));
    return;
  }
  int status;
  String entityId = server.arg("haEntity");
  entityId.trim();
  if (entityId.isEmpty()) entityId = currentConfig().weatherEntityId;
  networkDiagnosticsBegin(NetworkDiagnosticKind::HomeAssistantTest);
  NetworkOperationGuard networkGuard(8000);
  if (!networkGuard) {
    networkDiagnosticsEnd(NetworkDiagnosticKind::HomeAssistantTest, false,
                          HTTPC_ERROR_CONNECTION_REFUSED);
    sendError(503, F("Síť je právě vytížená jinou operací."));
    return;
  }
  if (url.startsWith("https://")) {
    WiFiClientSecure client;
    client.setInsecure();
    client.setHandshakeTimeout(NETWORK_TLS_HANDSHAKE_TIMEOUT_S);
    status = testHomeAssistant(client, url, token, entityId);
  } else {
    WiFiClient client;
    status = testHomeAssistant(client, url, token, entityId);
  }
  networkDiagnosticsEnd(NetworkDiagnosticKind::HomeAssistantTest,
                        status == HTTP_CODE_OK, status);
  if (status == HTTP_CODE_OK) {
    sendJson(200, F("{\"ok\":true}"));
  } else if (status == HTTP_CODE_UNAUTHORIZED) {
    sendError(401, F("Home Assistant odmítl token."));
  } else {
    sendError(502, F("Home Assistant není dostupný na zadané adrese."));
  }
}

// Nabídka entit pro políčka s ID entity. Seznam si vyrenderuje Home Assistant
// sám přes /api/template, takže se sem nestahuje /api/states: ten posílá
// všechny atributy všech entit a u větší instalace jde o megabajty, které se
// do zařízení nevejdou. Šablona vrátí jen čtveřici id, název, jednotka a stav.
//
// V šabloně nesmí být uvozovka ani zpětné lomítko: vkládá se do JSON těla
// požadavku bez escapování, proto Jinja všude používá apostrofy. Výstup
// escapuje filtr to_json, takže apostrof ani uvozovka v názvu entity nevadí.
const char HOME_ASSISTANT_ENTITY_TEMPLATE[] PROGMEM =
    "{% set d = ['sensor','binary_sensor','number','input_number','weather',"
    "'sun','light','switch','input_boolean'] %}"
    "[{% for s in states if s.domain in d %}{% if not loop.first %},{% endif %}"
    "{{ [s.entity_id, s.name, s.attributes.unit_of_measurement or '', "
    "s.state[:24]] | to_json }}{% endfor %}]";

// Zhruba 85 bajtů na entitu, tedy přes tisíc entit. Buffer je v PSRAM a po
// odeslání odpovědi se hned uvolní, aby ho zařízení nedrželo mezi požadavky.
constexpr size_t HOME_ASSISTANT_ENTITY_MAX_BYTES = 96 * 1024;
// Stejný strop jako u testu spojení: obsluha běží v hlavní smyčce, která
// zároveň překresluje displej, takže delší čekání znamená delší zamrznutí
// hodin. Vyrenderovat šablonu a stáhnout desítky kilobajtů po LAN se do toho
// vejde s rezervou.
constexpr uint32_t HOME_ASSISTANT_ENTITY_TIMEOUT_MS = 8000;

// Přijímá tělo odpovědi do bufferu v PSRAM. Nad strop přestane přijímat a
// nahlásí přetečení, aby se useknutý seznam nevydával za úplný.
class BoundedPsramStream : public Stream {
 public:
  BoundedPsramStream(uint8_t *buffer, size_t capacity)
      : buffer_(buffer), capacity_(capacity) {}

  using Print::write;

  size_t write(uint8_t value) override { return write(&value, 1); }

  size_t write(const uint8_t *data, size_t size) override {
    if (data == nullptr || size == 0) return 0;
    const size_t remaining = capacity_ - length_;
    const size_t accepted = size < remaining ? size : remaining;
    if (accepted > 0) memcpy(buffer_ + length_, data, accepted);
    length_ += accepted;
    if (accepted != size) {
      overflowed_ = true;
      setWriteError();
    }
    return accepted;
  }

  int available() override { return 0; }
  int read() override { return -1; }
  int peek() override { return -1; }
  void flush() override {}

  size_t length() const { return length_; }
  bool overflowed() const { return overflowed_; }

 private:
  uint8_t *buffer_;
  size_t capacity_;
  size_t length_ = 0;
  bool overflowed_ = false;
};

template <typename Client>
int requestHomeAssistantEntities(Client &client, const String &url,
                                 const String &token,
                                 BoundedPsramStream &sink) {
  HTTPClient http;
  if (!beginHomeAssistantRequest(http, client, url,
                                 String(F("/api/template")), token)) {
    return HTTPC_ERROR_CONNECTION_REFUSED;
  }
  http.setTimeout(HOME_ASSISTANT_ENTITY_TIMEOUT_MS);
  // Bez tohoto si HTTPClient spojení schová k dalšímu použití a nezavolá na
  // klientovi stop(). Kontexty mbedTLS včetně dvou šestnáctikilobajtových
  // bufferů pak zůstanou alokované. Stejný důvod jako u čtečky RSS.
  http.setReuse(false);
  httpDownloadPrepare(http);
  http.addHeader(F("Content-Type"), F("application/json"));
  String body = F("{\"template\":\"");
  body += FPSTR(HOME_ASSISTANT_ENTITY_TEMPLATE);
  body += F("\"}");
  const int status = http.POST(body);
  if (status == HTTP_CODE_OK) {
    // Ne writeToStream(): u chunked odpovědi se nemusí nikdy vrátit a nechá
    // viset TLS relaci i s interní RAM.
    httpDownloadBody(http, sink, HOME_ASSISTANT_ENTITY_TIMEOUT_MS);
  }
  http.end();
  return status;
}

// Seznam entit se počítá do statistiky testu spojení: je to stejný dotaz na
// stejnou adresu se stejným tokenem, jen s jiným koncovým bodem.
void handleHomeAssistantEntities() {
  String url;
  String token;
  resolveConnectionInput(url, token);
  if (!validHomeAssistantUrl(url) || url.isEmpty() || token.isEmpty()) {
    sendError(400, F("Doplň adresu Home Assistantu a token."));
    return;
  }
  uint8_t *buffer = static_cast<uint8_t *>(heap_caps_malloc(
      HOME_ASSISTANT_ENTITY_MAX_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (buffer == nullptr) {
    sendError(507, F("Na seznam entit nezbyla paměť."));
    return;
  }
  BoundedPsramStream sink(buffer, HOME_ASSISTANT_ENTITY_MAX_BYTES);
  networkDiagnosticsBegin(NetworkDiagnosticKind::HomeAssistantTest);
  int status;
  {
    NetworkOperationGuard networkGuard(HOME_ASSISTANT_ENTITY_TIMEOUT_MS);
    if (!networkGuard) {
      networkDiagnosticsEnd(NetworkDiagnosticKind::HomeAssistantTest, false,
                            HTTPC_ERROR_CONNECTION_REFUSED);
      heap_caps_free(buffer);
      sendError(503, F("Síť je právě vytížená jinou operací."));
      return;
    }
    if (url.startsWith("https://")) {
      WiFiClientSecure client;
      client.setInsecure();
      client.setHandshakeTimeout(NETWORK_TLS_HANDSHAKE_TIMEOUT_S);
      status = requestHomeAssistantEntities(client, url, token, sink);
      // Uvolnění TLS kontextů se nesmí spoléhat na destruktor, který ho nedělá.
      client.stop();
    } else {
      WiFiClient client;
      status = requestHomeAssistantEntities(client, url, token, sink);
      client.stop();
    }
  }
  const size_t length = sink.length();
  const bool complete = !sink.overflowed() && length >= 2 &&
                        buffer[0] == '[' && buffer[length - 1] == ']';
  networkDiagnosticsEnd(NetworkDiagnosticKind::HomeAssistantTest,
                        status == HTTP_CODE_OK && complete, status);
  if (status == HTTP_CODE_OK && complete) {
    static const char prefix[] = "{\"ok\":true,\"entities\":";
    constexpr size_t prefixLength = sizeof(prefix) - 1;
    addSecurityHeaders();
    server.setContentLength(prefixLength + length + 1);
    server.send(200, F("application/json; charset=utf-8"), "");
    server.sendContent(prefix, prefixLength);
    server.sendContent(reinterpret_cast<const char *>(buffer), length);
    server.sendContent("}", 1);
  } else if (status == HTTP_CODE_UNAUTHORIZED) {
    sendError(401, F("Home Assistant odmítl token."));
  } else if (status == HTTP_CODE_NOT_FOUND ||
             status == HTTP_CODE_METHOD_NOT_ALLOWED) {
    sendError(502, F("Home Assistant neposkytuje šablony, entitu zadej ručně."));
  } else if (sink.overflowed()) {
    sendError(502, F("Entit je příliš mnoho, entitu zadej ručně."));
  } else if (status == HTTP_CODE_BAD_REQUEST || status == HTTP_CODE_OK) {
    // Odpověď dorazila, ale není to pole: Home Assistant vrátil chybu
    // renderování, nebo se přenos přerušil uprostřed seznamu.
    sendError(502, F("Home Assistant nevrátil použitelný seznam entit."));
  } else {
    sendError(502, F("Home Assistant není dostupný na zadané adrese."));
  }
  heap_caps_free(buffer);
}

void appendMemoryJson(String &result, const NetworkMemorySnapshot &memory) {
  result += F("{\"internalFree\":");
  result += memory.internalFree;
  result += F(",\"internalLargest\":");
  result += memory.internalLargest;
  result += F(",\"psramFree\":");
  result += memory.psramFree;
  result += F(",\"psramLargest\":");
  result += memory.psramLargest;
  result += '}';
}

void appendDiagnosticJson(String &result,
                          const NetworkDiagnosticSnapshot &snapshot) {
  result += F("{\"attempts\":");
  result += snapshot.attempts;
  result += F(",\"successes\":");
  result += snapshot.successes;
  result += F(",\"failures\":");
  result += snapshot.failures;
  result += F(",\"lastResult\":");
  result += snapshot.lastResult;
  result += F(",\"lastSuccess\":");
  result += snapshot.lastSuccess ? F("true") : F("false");
  result += F(",\"lastStartedAt\":");
  result += snapshot.lastStartedAt;
  result += F(",\"lastFinishedAt\":");
  result += snapshot.lastFinishedAt;
  result += F(",\"before\":");
  appendMemoryJson(result, snapshot.before);
  result += F(",\"after\":");
  appendMemoryJson(result, snapshot.after);
  result += F(",\"detail\":\"");
  result += jsonEscape(snapshot.detail);
  result += '"';
  result += '}';
}

void handleDiagnostics() {
  const FirmwareUpdateSnapshot firmware = firmwareUpdateServiceSnapshot();
  ChmiRadarDiagnostics radar;
  chmiRadarServiceDiagnostics(radar);
  PlaneRadarDiagnostics planes;
  planeRadarServiceDiagnostics(planes);
  LightningDiagnostics lightning;
  lightningServiceDiagnostics(lightning);
  const ClockConfig &config = currentConfig();
  bool sunAvailable = false;
  bool sunIsDay = true;
  bool lightAvailable = false;
  bool lightOn = false;
  bool nightMode = false;
  if (currentDayNightStatusCallback != nullptr) {
    currentDayNightStatusCallback(sunAvailable, sunIsDay, lightAvailable,
                                  lightOn, nightMode);
  }
  String result;
  // Odpověď má kolem 7 kB. Rezerva nad 4 kB jde rovnou do PSRAM, kdežto
  // postupné zvětšování by prošlo menšími kusy vnitřní RAM.
  result.reserve(8192);
  result = F("{\"ok\":true,\"configurationAvailable\":");
  result += webActive ? F("true") : F("false");
  result += F(",\"webMode\":\"");
  if (selectedWebMode == CONFIGURATION_WEB_ALWAYS)
    result += F("always");
  else if (selectedWebMode == CONFIGURATION_WEB_DISABLED)
    result += F("disabled");
  else
    result += F("timed");
  result += F("\",\"language\":\"");
  result += config.language == CLOCK_LANGUAGE_ENGLISH ? F("en") : F("cs");
  result += F("\",\"firmwareVersion\":\"");
  result += jsonEscape(FIRMWARE_VERSION);
  result += F("\",\"chipModel\":\"");
  result += jsonEscape(ESP.getChipModel());
  result += F("\",\"chipRevision\":");
  result += ESP.getChipRevision();
  result += F(",\"cpuFrequencyMHz\":");
  result += ESP.getCpuFreqMHz();
  result += F(",\"displayPixelClockHz\":");
  result += LCD_GetPixelClock();
  result += F(",\"displaySyncRepairs\":");
  result += LCD_SyncRepairCount();
  result += F(",\"displayPhaseGlitches\":");
  result += LCD_PhaseGlitchCount();
  result += F(",\"displayLateVsyncs\":");
  result += LCD_LateVsyncCount();
  {
    uint32_t times[16];
    const size_t repairs = LCD_RecentRepairTimes(times, 16);
    result += F(",\"displayRepairTimes\":[");
    for (size_t index = 0; index < repairs; ++index) {
      if (index > 0) result += ',';
      result += times[index];
    }
    uint8_t codes[16];
    const size_t events = clockDashboardRecentEvents(times, codes, 16);
    result += F("],\"screenEvents\":[");
    for (size_t index = 0; index < events; ++index) {
      if (index > 0) result += ',';
      result += '[';
      result += times[index];
      result += ',';
      result += codes[index];
      result += ']';
    }
    result += ']';
  }
  result += F(",\"resetReason\":");
  result += static_cast<int>(esp_reset_reason());
  result += F(",\"crashes\":");
  result += crashLogJson();
  result += F(",\"flashSize\":");
  result += ESP.getFlashChipSize();
  result += F(",\"psramSize\":");
  result += ESP.getPsramSize();
  result += F(",\"wifiConnected\":");
  result += WiFi.status() == WL_CONNECTED ? F("true") : F("false");
  result += F(",\"wifiRssi\":");
  result += WiFi.status() == WL_CONNECTED ? WiFi.RSSI() : 0;
  result += F(",\"ipAddress\":\"");
  result += WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString() : F("");
  // Síť a přístupový bod: slabý signál jedněch hodin bývá tím, že se chytily
  // vzdálenějšího bodu, a to jinde než tady vidět není.
  result += F("\",\"wifiSsid\":\"");
  if (WiFi.status() == WL_CONNECTED) result += jsonEscape(WiFi.SSID().c_str());
  result += F("\",\"wifiBssid\":\"");
  if (WiFi.status() == WL_CONNECTED) result += WiFi.BSSIDstr();
  result += F("\",\"wifiChannel\":");
  result += WiFi.status() == WL_CONNECTED ? WiFi.channel() : 0;
  result += F(",\"firmwareState\":\"");
  result += firmwareUpdateStateName(firmware.state);
  result += F("\",\"firmwareMessage\":\"");
  result += jsonEscape(firmware.message);
  result += F("\",\"sunStateAvailable\":");
  result += sunAvailable ? F("true") : F("false");
  result += F(",\"sunIsDay\":");
  result += sunIsDay ? F("true") : F("false");
  result += F(",\"dayNightLightStateAvailable\":");
  result += lightAvailable ? F("true") : F("false");
  result += F(",\"dayNightLightOn\":");
  result += lightOn ? F("true") : F("false");
  result += F(",\"nightMode\":");
  result += nightMode ? F("true") : F("false");
  result += F(",\"displayForcedOff\":");
  result += currentDisplayPowerStatusCallback != nullptr &&
                    currentDisplayPowerStatusCallback()
                ? F("true")
                : F("false");
  result += F(",\"uptimeMs\":");
  result += millis();
  result += F(",\"currentMemory\":");
  // Největší volný blok PSRAM se hledá průchodem haldou se zakázanými
  // přerušeními (kolem 2 ms), a to 7" posune obraz. Stránka diagnostiky se
  // ptá každých 5 s a stránka nastavení při každém otevření, takže se hodnota
  // drží minutu a přes vzdálené nastavení se nehledá vůbec: tam teče stránka
  // smyčkou přes PSRAM a posun by se přidal k jejímu provozu.
  static size_t psramLargest = 0;
  static uint32_t psramLargestAt = 0;
  static bool psramLargestKnown = false;
  constexpr uint32_t PSRAM_LARGEST_MAX_AGE_MS = 60000;
  bool walkedPsram = false;
  if (!relayedRequest() &&
      (!psramLargestKnown || millis() - psramLargestAt >= PSRAM_LARGEST_MAX_AGE_MS)) {
    psramLargest = networkDiagnosticsCurrentMemory(true).psramLargest;
    psramLargestAt = millis();
    psramLargestKnown = true;
    walkedPsram = true;
  }
  NetworkMemorySnapshot memory = networkDiagnosticsCurrentMemory(false);
  memory.psramLargest = psramLargest;
  appendMemoryJson(result, memory);
  // Průchod haldou PSRAM mohl posunout obraz; srovnáme panel hned.
  if (walkedPsram) LCD_Resync();
  result += F(",\"taskStacks\":{\"loop\":");
  result += static_cast<uint32_t>(uxTaskGetStackHighWaterMark(nullptr));
  result += F(",\"homeAssistant\":");
  result += homeAssistantTaskForDiagnostics == nullptr
                ? 0
                : static_cast<uint32_t>(uxTaskGetStackHighWaterMark(
                      homeAssistantTaskForDiagnostics));
  result += F(",\"rss\":");
  result += rssTaskForDiagnostics == nullptr
                ? 0
                : static_cast<uint32_t>(
                      uxTaskGetStackHighWaterMark(rssTaskForDiagnostics));
  result += F(",\"agenda\":");
  result += agendaTaskForDiagnostics == nullptr
                ? 0
                : static_cast<uint32_t>(
                      uxTaskGetStackHighWaterMark(agendaTaskForDiagnostics));
  result += F(",\"school\":");
  result += schoolTaskForDiagnostics == nullptr
                ? 0
                : static_cast<uint32_t>(
                      uxTaskGetStackHighWaterMark(schoolTaskForDiagnostics));
  // Zprávy, agenda a rozvrh sdílí pracovníka net-text, takže výše vychází
  // totéž číslo; výstrahy, déšť, blesky a upozornění běží v net-poll.
  {
    const TaskHandle_t alertsWorker = netPollWorkerTask(NetPollWorker::Alerts);
    result += F(",\"netPoll\":");
    result += alertsWorker == nullptr
                  ? 0
                  : static_cast<uint32_t>(
                        uxTaskGetStackHighWaterMark(alertsWorker));
  }
  result += F("},");
  netPollAppendDiagnosticsJson(result);
  // Stav zdrojů dat (SourceHealth.h): totéž, podle čeho obrazovky píšou
  // "Zdroj nedostupný". Zdroje, na které se hodiny ještě neptaly, chybí.
  result += F(",\"sources\":[");
  {
    const uint32_t now = millis();
    bool first = true;
    for (size_t index = 0; index < CLOCK_SOURCE_COUNT; ++index) {
      const ClockSource source = static_cast<ClockSource>(index);
      const SourceHealth health = sourceHealthGet(source);
      if (!health.tried) continue;
      if (!first) result += ',';
      first = false;
      result += F("{\"name\":\"");
      result += sourceHealthName(source);
      result += F("\",\"down\":");
      result += health.down() ? F("true") : F("false");
      result += F(",\"failures\":");
      result += health.failures;
      result += F(",\"okAgeMs\":");
      if (health.everOk)
        result += health.ageMs(now);
      else
        result += F("null");
      result += F(",\"nextInMs\":");
      result += health.nextInMs(now);
      result += '}';
    }
  }
  result += ']';
  result += F(",\"memoryCensus\":{\"lvglPsram\":");
  {
    uint32_t lvglPsram = 0;
    uint32_t lvglInternal = 0;
    memoryCensusLvgl(lvglPsram, lvglInternal);
    result += lvglPsram;
    result += F(",\"lvglInternal\":");
    result += lvglInternal;
    result += F(",\"checkpoints\":[");
    const MemoryCheckpoint *checkpoints = nullptr;
    const size_t count = memoryCensusCheckpoints(checkpoints);
    for (size_t index = 0; index < count; ++index) {
      if (index > 0) result += ',';
      result += F("{\"name\":\"");
      result += checkpoints[index].name;
      result += F("\",\"atMs\":");
      result += checkpoints[index].atMs;
      result += F(",\"psramFree\":");
      result += checkpoints[index].psramFree;
      result += F(",\"internalFree\":");
      result += checkpoints[index].internalFree;
      result += '}';
    }
    result += ']';
#if HODINY_MEMTRACE
    static MemTraceEntry traced[MEMTRACE_CAPACITY];
    uint32_t dropped = 0;
    const size_t tracedCount = memTraceSnapshot(traced, MEMTRACE_CAPACITY, dropped);
    result += F(",\"traceDropped\":");
    result += dropped;
    result += F(",\"trace\":[");
    for (size_t index = 0; index < tracedCount; ++index) {
      if (index > 0) result += ',';
      result += F("{\"size\":");
      result += static_cast<uint32_t>(traced[index].size);
      result += F(",\"psram\":");
      result += traced[index].psram ? F("true") : F("false");
      result += F(",\"pc\":[");
      for (int depth = 0; depth < MEMTRACE_DEPTH; ++depth) {
        if (depth > 0) result += ',';
        result += traced[index].pcs[depth];
      }
      result += F("]}");
    }
    result += ']';
#endif
  }
  result += F("},\"minimumMemory\":{\"internalFree\":");
  result += static_cast<unsigned long>(heap_caps_get_minimum_free_size(
      MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
  result += F(",\"psramFree\":");
  result += static_cast<unsigned long>(
      heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  result += '}';
  result += F(",\"chmiRadar\":{\"active\":");
  result += radar.active ? F("true") : F("false");
  result += F(",\"loading\":");
  result += radar.loading ? F("true") : F("false");
  result += F(",\"ready\":");
  result += radar.ready ? F("true") : F("false");
  result += F(",\"preparationInProgress\":");
  result += radar.preparationInProgress ? F("true") : F("false");
  result += F(",\"available\":");
  result += clockConfigRadarAvailable(config) ? F("true") : F("false");
  result += F(",\"location\":\"");
  result += jsonEscape(config.openMeteoCity);
  // Diagnostika je dostupná bez hesla, takže poloha jen na obec (~1 km):
  // na kontrolu středu radaru to stačí, adresu domu to neprozradí.
  result += F("\",\"latitude\":");
  result += String(config.openMeteoLatitude, 2);
  result += F(",\"longitude\":");
  result += String(config.openMeteoLongitude, 2);
  result += F(",\"radiusKm\":");
  result += radar.radiusKm;
  result += F(",\"requestedFrameCount\":");
  result += radar.requestedFrameCount;
  result += F(",\"preparedFrameCount\":");
  result += radar.preparedFrameCount;
  result += F(",\"animationFrameCount\":");
  result += radar.animationFrameCount;
  result += F(",\"pendingRefreshCount\":");
  result += radar.pendingRefreshCount;
  result += F(",\"serverFrames\":");
  result += radar.serverFrames ? F("true") : F("false");
  result += F(",\"serverFailed\":");
  result += radar.serverFailed ? F("true") : F("false");
  result += F(",\"serverBundleBytes\":");
  result += radar.serverBundleBytes;
  result += F(",\"serverHttpStatus\":");
  result += radar.serverHttpStatus;
  result += F(",\"lastSuccessfulRefreshAvailable\":");
  result += radar.lastSuccessfulRefreshAvailable ? F("true") : F("false");
  result += F(",\"lastSuccessfulRefreshAgeMs\":");
  result += radar.lastSuccessfulRefreshAgeMs;
  result += F(",\"nextRefreshInMs\":");
  result += radar.nextRefreshInMs;
  result += F(",\"lastHttpStatus\":");
  result += radar.lastHttpStatus;
  result += F(",\"lastDownloadedBytes\":");
  result += static_cast<unsigned long>(radar.lastDownloadedBytes);
  result += F(",\"lastDecodeResult\":");
  result += radar.lastDecodeResult;
  result += F(",\"lastDecodedLineCount\":");
  result += radar.lastDecodedLineCount;
  result += F(",\"acceptedCompleteDecodeError\":");
  result += radar.acceptedCompleteDecodeError ? F("true") : F("false");
  result += F(",\"latestIndexFile\":\"");
  result += jsonEscape(radar.latestIndexFile);
  result += F("\",\"currentFile\":\"");
  result += jsonEscape(radar.currentFile);
  result += F("\",\"oldestFrameTime\":\"");
  result += jsonEscape(radar.oldestFrameTime);
  result += F("\",\"newestFrameTime\":\"");
  result += jsonEscape(radar.newestFrameTime);
  result += F("\",\"message\":\"");
  result += jsonEscape(radar.message);
  result += F("\"}");
  result += F(",\"lightning\":{\"enabled\":");
  result += lightning.enabled ? F("true") : F("false");
  result += F(",\"live\":");
  result += lightning.live ? F("true") : F("false");
  result += F(",\"attempts\":");
  result += lightning.attempts;
  result += F(",\"successes\":");
  result += lightning.successes;
  result += F(",\"lastHttpStatus\":");
  result += lightning.lastHttpStatus;
  result += F(",\"lastDownloadedBytes\":");
  result += lightning.lastDownloadedBytes;
  result += F(",\"lastSuccessAgeMs\":");
  result += lightning.lastSuccessAgeMs;
  result += F(",\"nextFetchInMs\":");
  result += lightning.nextFetchInMs;
  result += F(",\"strokesReceived\":");
  result += lightning.strokesReceived;
  result += F(",\"bufferedStrokes\":");
  result += lightning.bufferedStrokes;
  result += F(",\"requestRadiusKm\":");
  result += String(lightning.requestRadiusKm, 0);
  result += F(",\"message\":\"");
  result += jsonEscape(lightning.message);
  // Kolikrát musel handshake do vnitřní SRAM, protože PSRAM nestačila.
  result += F("\"},\"tlsInternalFallbacks\":");
  result += tlsMemoryInternalFallbackCount();
  result += F(",\"planes\":{\"available\":");
  result += planes.available ? F("true") : F("false");
  result += F(",\"active\":");
  result += planes.active ? F("true") : F("false");
  result += F(",\"visible\":");
  result += planes.visible ? F("true") : F("false");
  result += F(",\"loading\":");
  result += planes.loading ? F("true") : F("false");
  result += F(",\"ready\":");
  result += planes.ready ? F("true") : F("false");
  result += F(",\"aircraftCount\":");
  result += planes.aircraftCount;
  result += F(",\"radiusKm\":");
  result += planes.rangeKm;
  result += F(",\"lastSuccessfulRefreshAgeMs\":");
  result += planes.lastSuccessfulRefreshAgeMs;
  result += F(",\"nextRefreshInMs\":");
  result += planes.nextRefreshInMs;
  result += F(",\"lastHttpStatus\":");
  result += planes.lastHttpStatus;
  result += F(",\"lastDownloadedBytes\":");
  result += static_cast<unsigned long>(planes.lastDownloadedBytes);
  result += F(",\"lastRouteHttpStatus\":");
  result += planes.lastRouteHttpStatus;
  result += F(",\"serverMessage\":\"");
  result += jsonEscape(planes.serverMessage);
  result += F("\",\"message\":\"");
  result += jsonEscape(planes.message);
  result += F("\"}");
  {
    SatelliteDiagnostics satellites;
    satelliteServiceDiagnostics(satellites);
    result += F(",\"satellites\":{\"available\":");
    result += satellites.available ? F("true") : F("false");
    result += F(",\"active\":");
    result += satellites.active ? F("true") : F("false");
    result += F(",\"visible\":");
    result += satellites.visible ? F("true") : F("false");
    result += F(",\"loading\":");
    result += satellites.loading ? F("true") : F("false");
    result += F(",\"haveData\":");
    result += satellites.haveData ? F("true") : F("false");
    result += F(",\"trackCount\":");
    result += satellites.trackCount;
    result += F(",\"serverTotal\":");
    result += satellites.serverTotal;
    result += F(",\"elementAgeHours\":");
    result += satellites.elementAgeHours;
    result += F(",\"lastSuccessfulRefreshAgeMs\":");
    result += satellites.lastSuccessfulRefreshAgeMs;
    result += F(",\"nextRefreshInMs\":");
    result += satellites.nextRefreshInMs;
    result += F(",\"lastHttpStatus\":");
    result += satellites.lastHttpStatus;
    result += F(",\"lastDownloadedBytes\":");
    result += static_cast<unsigned long>(satellites.lastDownloadedBytes);
    result += F(",\"serverProblem\":\"");
    result += jsonEscape(satellites.serverProblem);
    result += F("\",\"message\":\"");
    result += jsonEscape(satellites.message);
    result += F("\"}");
  }
  result += F(",\"homeAssistantRuntime\":");
  appendDiagnosticJson(
      result, networkDiagnosticsSnapshot(
                  NetworkDiagnosticKind::HomeAssistantRuntime));
  result += F(",\"homeAssistantTest\":");
  appendDiagnosticJson(
      result,
      networkDiagnosticsSnapshot(NetworkDiagnosticKind::HomeAssistantTest));
  result += F(",\"weatherAnimation\":");
  appendDiagnosticJson(
      result,
      networkDiagnosticsSnapshot(NetworkDiagnosticKind::WeatherAnimation));
  result += F(",\"openMeteoRuntime\":");
  appendDiagnosticJson(
      result,
      networkDiagnosticsSnapshot(NetworkDiagnosticKind::OpenMeteoRuntime));
  result += F(",\"openMeteoTest\":");
  appendDiagnosticJson(
      result, networkDiagnosticsSnapshot(NetworkDiagnosticKind::OpenMeteoTest));
  result += F(",\"tmepRuntime\":");
  appendDiagnosticJson(
      result, networkDiagnosticsSnapshot(NetworkDiagnosticKind::TmepRuntime));
  result += F(",\"tmepTest\":");
  appendDiagnosticJson(
      result, networkDiagnosticsSnapshot(NetworkDiagnosticKind::TmepTest));
  result += F(",\"rssRuntime\":");
  appendDiagnosticJson(
      result, networkDiagnosticsSnapshot(NetworkDiagnosticKind::RssRuntime));
  result += F(",\"rssTest\":");
  appendDiagnosticJson(
      result, networkDiagnosticsSnapshot(NetworkDiagnosticKind::RssTest));
  result += F(",\"forecastRuntime\":");
  appendDiagnosticJson(
      result,
      networkDiagnosticsSnapshot(NetworkDiagnosticKind::ForecastRuntime));
  result += F(",\"agendaRuntime\":");
  appendDiagnosticJson(
      result, networkDiagnosticsSnapshot(NetworkDiagnosticKind::AgendaRuntime));
  result += F(",\"agendaTest\":");
  appendDiagnosticJson(
      result, networkDiagnosticsSnapshot(NetworkDiagnosticKind::AgendaTest));
  result += F(",\"schoolRuntime\":");
  appendDiagnosticJson(
      result, networkDiagnosticsSnapshot(NetworkDiagnosticKind::SchoolRuntime));
  result += F(",\"schoolTest\":");
  appendDiagnosticJson(
      result, networkDiagnosticsSnapshot(NetworkDiagnosticKind::SchoolTest));
  result += '}';
  sendJson(200, result);
}

// Přepne obrazovku hned. Rotace i plán pak pokračují po svém: plán se po
// pěti minutách vrátí ke své obrazovce stejně jako po přetažení prstem.
bool showScreenByName(const String &name, int &status, String &message) {
  uint8_t screen = 0;
  if (!clockScreenFromName(name, screen)) {
    status = 400;
    message = F("Neznámá obrazovka.");
    return false;
  }
  if (screenShowCallback == nullptr || !screenShowCallback(screen)) {
    status = 409;
    message = F("Obrazovka je vypnutá, nebo se teď přepnout nedá.");
    return false;
  }
  status = 200;
  message = F("{\"ok\":true,\"screen\":\"");
  message += clockScreenName(screen);
  message += F("\"}");
  return true;
}

void handleShowScreen() {
  int status = 0;
  String message;
  if (showScreenByName(server.arg("screen"), status, message)) {
    sendJson(status, message);
  } else {
    sendError(status, message);
  }
}

void handleDayNightRefresh() {
  if (homeAssistantRefreshCallback == nullptr ||
      !homeAssistantRefreshCallback()) {
    sendError(503, F("Home Assistant refresh není nyní dostupný."));
    return;
  }
  sendJson(202,
           F("{\"ok\":true,\"message\":\"Okamžitý refresh byl spuštěn.\"}"));
}

// POST .../notification: JSON (application/json) nebo formulář se stejnými
// poli, viz DisplayNotification.h. POST .../notification/clear ji zavře.
void handleNotificationRequest() {
  if (notificationShowCallback == nullptr) {
    sendError(503, F("Notifikace teď zobrazit nejde."));
    return;
  }
  // Notifikace a pracovní buffery mají 2,6 kB; interní RAM patří TLS, takže
  // leží v PSRAM, alokované při první notifikaci.
  struct NotificationWork {
    DisplayNotification notification;
    NotificationScratch scratch;
  };
  static NotificationWork *work = nullptr;
  if (work == nullptr) {
    void *memory = heap_caps_malloc(sizeof(NotificationWork),
                                    MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (memory == nullptr) {
      sendError(503, F("Pro notifikaci není dost paměti."));
      return;
    }
    work = new (memory) NotificationWork();
  }
  DisplayNotification &notification = work->notification;
  const char *error = nullptr;
  if (server.postBodyIsJson()) {
    error = notificationFromJson(server.rawPostBody(), server.rawPostLength(),
                                 notification, work->scratch);
  } else {
    // Formulář: arg() vrací String, buffery drží text po dobu čtení.
    const String title = server.arg("title");
    const String message = server.arg("message");
    const String duration = server.arg("durationSeconds");
    const String beep = server.arg("beep");
    const String textColor = server.arg("textColor");
    const String backgroundColor = server.arg("backgroundColor");
    NotificationFields fields;
    if (server.hasArg("title")) fields.title = title.c_str();
    if (server.hasArg("message")) fields.message = message.c_str();
    if (server.hasArg("durationSeconds")) fields.durationSeconds = duration.c_str();
    if (server.hasArg("beep")) fields.beep = beep.c_str();
    if (server.hasArg("textColor")) fields.textColor = textColor.c_str();
    if (server.hasArg("backgroundColor"))
      fields.backgroundColor = backgroundColor.c_str();
    error = notificationFromFields(fields, notification);
  }
  if (error != nullptr) {
    sendError(400, error);
    return;
  }
  bool beeped = false;
  if (!notificationShowCallback(notification, beeped)) {
    sendError(409, F("Notifikace teď zobrazit nejde (probíhá aktualizace firmwaru)."));
    return;
  }
  String result = F("{\"ok\":true,\"durationSeconds\":");
  result += notification.durationSeconds;
  result += F(",\"beep\":");
  result += beeped ? F("true") : F("false");
  result += '}';
  sendJson(200, result);
}

void handleControlRequest() {
  const String uri = server.uri();
  constexpr char PREFIX[] = "/api/control/";
  if (!uri.startsWith(PREFIX)) {
    sendError(404, F("Stránka nebyla nalezena."));
    return;
  }
  if (server.method() != HTTP_POST) {
    sendError(405, F("Tento příkaz vyžaduje metodu POST."));
    return;
  }
  const int secretStart = strlen(PREFIX);
  const int secretEnd = uri.indexOf('/', secretStart);
  if (secretEnd < 0 ||
      !controlSecretMatches(uri.substring(secretStart, secretEnd))) {
    sendError(401, F("Neplatný secret ovládacího API."));
    return;
  }
  const String command = uri.substring(secretEnd);
  if (command == "/display/off" || command == "/display/on") {
    if (currentDisplayPowerCallback == nullptr) {
      sendError(503, F("Ovládání displeje není nyní dostupné."));
      return;
    }
    const bool forcedOff = command.endsWith("/off");
    currentDisplayPowerCallback(forcedOff);
    sendJson(200, forcedOff
                      ? F("{\"ok\":true,\"display\":\"off\"}")
                      : F("{\"ok\":true,\"display\":\"on\"}"));
    return;
  }
  if (command == "/day-night/refresh") {
    handleDayNightRefresh();
    return;
  }
  if (command == "/notification") {
    handleNotificationRequest();
    return;
  }
  if (command == "/notification/clear") {
    const bool closed =
        notificationDismissCallback != nullptr && notificationDismissCallback();
    sendJson(200, closed ? F("{\"ok\":true,\"closed\":true}")
                         : F("{\"ok\":true,\"closed\":false}"));
    return;
  }
  constexpr char SCREEN_COMMAND[] = "/screen/";
  if (command.startsWith(SCREEN_COMMAND)) {
    int status = 0;
    String message;
    if (showScreenByName(command.substring(strlen(SCREEN_COMMAND)), status,
                         message)) {
      sendJson(status, message);
    } else {
      sendError(status, message);
    }
    return;
  }
  sendError(404, F("Příkaz ovládacího API neexistuje."));
}

void handleRestart() {
  sendJson(200, F("{\"ok\":true}"));
  delay(250);
  // Restart z jádra 1 resetuje periferie i pod úlohami na jádře 0. Dokud je
  // síť zamčená tady, žádná z nich není uprostřed TLS (hardwarové SHA/AES).
  // Když se zámek do pěti sekund neuvolní, restartuje se i tak.
  NetworkOperationGuard networkGuard(5000);
  ESP.restart();
}

void handleFirmwareStatus() {
  extendWebAvailability();
  const FirmwareUpdateSnapshot snapshot = firmwareUpdateServiceSnapshot();
  String result;
  result.reserve(600);
  result = F("{\"ok\":true,\"state\":\"");
  result += firmwareUpdateStateName(snapshot.state);
  result += F("\",\"currentVersion\":\"");
  result += jsonEscape(snapshot.currentVersion);
  result += F("\",\"serverVersion\":\"");
  result += jsonEscape(snapshot.serverVersion);
  result += F("\",\"message\":\"");
  result += jsonEscape(snapshot.message);
  result += F("\",\"downloadedBytes\":");
  result += snapshot.downloadedBytes;
  result += F(",\"totalBytes\":");
  result += snapshot.totalBytes;
  result += F(",\"updateAvailable\":");
  result += snapshot.updateAvailable ? F("true") : F("false");
  result += F(",\"busy\":");
  result += snapshot.busy ? F("true") : F("false");
  result += F(",\"installationSupported\":");
  result += snapshot.installationSupported ? F("true") : F("false");
  result += '}';
  sendJson(200, result);
}

void handleFirmwareCheck() {
  if (!firmwareUpdateServiceRequestCheck(false)) {
    sendError(409, F("Kontrola nebo aktualizace už probíhá."));
    return;
  }
  sendJson(202, F("{\"ok\":true,\"message\":\"Kontrola byla spuštěna.\"}"));
}

void handleFirmwareInstall() {
  const FirmwareUpdateSnapshot snapshot = firmwareUpdateServiceSnapshot();
  if (!snapshot.installationSupported) {
    sendError(409, F("Development build se aktualizuje pouze přes USB."));
    return;
  }
  if (!firmwareUpdateServiceRequestCheck(true)) {
    sendError(409, F("Kontrola nebo aktualizace už probíhá."));
    return;
  }
  sendJson(202,
           F("{\"ok\":true,\"message\":\"Kontrola a aktualizace byly spuštěny.\"}"));
}

// --- Záloha nastavení ------------------------------------------------------
//
// Zálohu skládá firmware, ne prohlížeč: jen tak nese opravdu všechno, co je
// uložené, včetně polí, která web neukazuje, a vždy i s tajemstvími (token
// Home Assistantu, exportní klíč TMEP, hash hesla webu a adresa serveru pro
// zálohy). Ta se jinak z hodin ven nedostanou vůbec - token se na web nikdy
// nevrací.
//
// Hodiny bez hesla webu proto zálohu nevytvoří: jinak by tajemství vytáhl
// kdokoli v síti, třeba tak, že by si zálohu poslal na vlastní server. S heslem
// webu stačí přihlášení. Soubor pak chrání samostatné heslo zálohy
// (SettingsBackupCrypto.h), které hodiny nikam neukládají a bez kterého zálohu
// neotevřou ani samy; překlep v něm hlídá stránka dvojím zadáním.

constexpr char BACKUP_FORMAT[] = "waveshare-hodiny-settings";
constexpr size_t BACKUP_MAX_SEALED_BYTES =
    SETTINGS_BACKUP_MAX_BYTES + SETTINGS_BACKUP_TAG_SIZE;
// Celá obálka: base64 zapečetěných dat a popis kolem nich.
constexpr size_t BACKUP_MAX_ENVELOPE_BYTES =
    (BACKUP_MAX_SEALED_BYTES + 2) / 3 * 4 + 1024;
// Soubor zálohy putuje z prohlížeče po kouscích, protože jedno pole formuláře
// smí mít nejvýš MAX_POST_VALUE_BYTES. Stránka kousky krájí podle délky po
// zakódování, takže každý nese aspoň třetinu toho; strop počtu jen omezuje
// smyčku skládání.
constexpr size_t BACKUP_IMPORT_MAX_PARTS = 128;
constexpr size_t BACKUP_LIST_MAX_ITEMS = 64;

ClockConfig &backupConfigBuffer = clockConfigAllocate();
// Otevřená záloha i s tokeny. Po každém použití se maže.
uint8_t *backupBytes = nullptr;
uint8_t *backupSealed = nullptr;
// Text obálky: base64 při exportu, složený soubor při importu.
char *backupText = nullptr;

bool ensureBackupBuffers() {
  if (backupBytes == nullptr) {
    backupBytes = static_cast<uint8_t *>(heap_caps_malloc(
        SETTINGS_BACKUP_MAX_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  }
  if (backupSealed == nullptr) {
    backupSealed = static_cast<uint8_t *>(heap_caps_malloc(
        BACKUP_MAX_SEALED_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  }
  if (backupText == nullptr) {
    backupText = static_cast<char *>(heap_caps_malloc(
        BACKUP_MAX_ENVELOPE_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  }
  return backupBytes != nullptr && backupSealed != nullptr &&
         backupText != nullptr;
}

void wipeBackupBuffers() {
  settingsBackupZeroize(backupBytes, SETTINGS_BACKUP_MAX_BYTES);
  settingsBackupZeroize(backupSealed, BACKUP_MAX_SEALED_BYTES);
  settingsBackupZeroize(backupText, BACKUP_MAX_ENVELOPE_BYTES);
  settingsBackupZeroize(&backupConfigBuffer, sizeof(backupConfigBuffer));
}

// Heslo zálohy z formuláře, ověřené a zkopírované mimo String.
struct BackupPassword {
  char text[SETTINGS_BACKUP_PASSWORD_MAX_BYTES + 1] = "";
  size_t length = 0;
  ~BackupPassword() { settingsBackupZeroize(text, sizeof(text)); }
};

// Nová záloha jen na hodinách s heslem webu. Při chybě odešle odpověď
// a vrátí false.
bool requireWebPasswordForBackup() {
  if (webPasswordEnabled) return true;
  sendError(409, F("Zálohy nesou tokeny, proto jdou vytvořit jen s nastaveným "
                   "heslem webu. Nastav ho v záložce Systém."));
  return false;
}

// Při chybě odešle odpověď a vrátí false.
bool readBackupPassword(BackupPassword &password) {
  String value = server.arg("backupPassword");
  const bool ok = settingsBackupPasswordValid(value.c_str(), value.length());
  if (!ok) sendError(400, F("Zadej heslo zálohy: 8 až 64 znaků."));
  if (ok) {
    memcpy(password.text, value.c_str(), value.length());
    password.length = value.length();
    password.text[password.length] = '\0';
  }
  if (value.length() > 0)
    settingsBackupZeroize(const_cast<char *>(value.c_str()), value.length());
  return ok;
}

struct BackupKeyJob {
  const BackupPassword *password = nullptr;
  const uint8_t *salt = nullptr;
  uint32_t iterations = 0;
  uint8_t key[SETTINGS_BACKUP_KEY_SIZE] = {};
  bool ok = false;
  ~BackupKeyJob() { settingsBackupZeroize(key, sizeof(key)); }
};

void deriveBackupKey(void *context) {
  auto *job = static_cast<BackupKeyJob *>(context);
  job->ok = settingsBackupDeriveKey(job->password->text, job->password->length,
                                    job->salt, job->iterations, job->key);
}

// Odvození trvá sekundy, proto běží mimo smyčku, když to skeč umí.
bool runBackupKeyJob(BackupKeyJob &job) {
  if (backgroundWorkCallback == nullptr ||
      !backgroundWorkCallback(deriveBackupKey, &job))
    deriveBackupKey(&job);
  return job.ok;
}

void initializeSettingsShareUrl() {
  settingsShareUrl[0] = '\0';
  Preferences preferences;
  if (!preferences.begin(SETTINGS_SHARE_PREFS_NAMESPACE, true, "clockcfg"))
    return;
  const String stored = preferences.getString(SETTINGS_SHARE_PREFS_KEY, "");
  preferences.end();
  if (settingsShareValidUrl(stored.c_str()))
    clockConfigCopy(settingsShareUrl, sizeof(settingsShareUrl), stored);
}

bool persistSettingsShareUrl(const char *url) {
  if (strcmp(url, settingsShareUrl) == 0) return true;
  Preferences preferences;
  if (!preferences.begin(SETTINGS_SHARE_PREFS_NAMESPACE, false, "clockcfg"))
    return false;
  const bool saved =
      url[0] == '\0'
          ? preferences.remove(SETTINGS_SHARE_PREFS_KEY) ||
                !preferences.isKey(SETTINGS_SHARE_PREFS_KEY)
          : preferences.putString(SETTINGS_SHARE_PREFS_KEY, url) == strlen(url);
  preferences.end();
  if (saved) clockConfigCopy(settingsShareUrl, sizeof(settingsShareUrl), url);
  return saved;
}

String backupTimestamp() {
  const time_t now = time(nullptr);
  // Před synchronizací času by se do zálohy zapsal rok 1970.
  if (now < 1700000000) return String();
  tm utc;
  gmtime_r(&now, &utc);
  char text[24];
  strftime(text, sizeof(text), "%Y-%m-%dT%H:%M:%SZ", &utc);
  return String(text);
}

// Poskládá šifrovanou obálku zálohy (SettingsBackupCrypto.h). Popis je
// čitelný pro seznam na serveru, ale autentizovaný spolu s daty.
bool buildBackupEnvelopeUnwiped(const BackupPassword &password,
                                String &envelope, String &error) {
  if (!ensureBackupBuffers()) {
    error = F("Pro zálohu není dostatek PSRAM.");
    return false;
  }
  // Z NVS, ne z běhové kopie: vývojový build do ní doplňuje adresy z .env,
  // které v nastavení uložené nejsou.
  if (!clockConfigLoad(backupConfigBuffer)) {
    error = F("Nastavení se nepodařilo přečíst z paměti.");
    return false;
  }
  SettingsBackupContent content;
  content.secrets = true;
  ClockAppearanceConfig activeAppearance;
  appearanceState(content.appearance, activeAppearance);
  content.webMode = static_cast<uint8_t>(selectedWebMode);
  content.webPasswordPresent = true;
  memcpy(content.webPassword, &webPasswordRecord, sizeof(content.webPassword));
  clockConfigCopy(content.shareUrl, sizeof(content.shareUrl), settingsShareUrl);
  const size_t size = settingsBackupEncode(backupConfigBuffer, content,
                                           backupBytes,
                                           SETTINGS_BACKUP_MAX_BYTES);
  if (size == 0) {
    error = F("Záloha se nevešla do paměti.");
    return false;
  }

  SettingsBackupEnvelope header;
  header.version = SETTINGS_BACKUP_ENVELOPE_ENCRYPTED;
  settingsBackupCopyLabel(header.firmware, sizeof(header.firmware),
                          FIRMWARE_VERSION);
  header.schema = CLOCK_CONFIG_SCHEMA_VERSION;
  header.secrets = true;
  settingsBackupCopyLabel(header.exportedAt, sizeof(header.exportedAt),
                          backupTimestamp().c_str());
  header.iterations = SETTINGS_BACKUP_KDF_ITERATIONS;
  esp_fill_random(header.salt, sizeof(header.salt));
  esp_fill_random(header.nonce, sizeof(header.nonce));
  char associatedData[SETTINGS_BACKUP_ASSOCIATED_DATA_LENGTH];
  const size_t associatedLength = settingsBackupAssociatedData(
      header, associatedData, sizeof(associatedData));
  BackupKeyJob job;
  job.password = &password;
  job.salt = header.salt;
  job.iterations = header.iterations;
  const size_t sealedSize =
      associatedLength > 0 && runBackupKeyJob(job)
          ? settingsBackupSeal(job.key, header.nonce, associatedData,
                               associatedLength, backupBytes, size,
                               backupSealed, BACKUP_MAX_SEALED_BYTES)
          : 0;
  if (sealedSize == 0) {
    error = F("Zálohu se nepodařilo zašifrovat.");
    return false;
  }
  if (settingsBackupBase64Encode(backupSealed, sealedSize, backupText,
                                 BACKUP_MAX_ENVELOPE_BYTES) == 0) {
    error = F("Záloha se nevešla do paměti.");
    return false;
  }
  if (!envelope.reserve(strlen(backupText) + 512)) {
    error = F("Na zálohu nezbyla paměť. Zkus to znovu.");
    return false;
  }
  char salt[SETTINGS_BACKUP_SALT_SIZE * 2 + 1];
  char nonce[SETTINGS_BACKUP_NONCE_SIZE * 2 + 1];
  settingsBackupHexEncode(header.salt, sizeof(header.salt), salt, sizeof(salt));
  settingsBackupHexEncode(header.nonce, sizeof(header.nonce), nonce,
                          sizeof(nonce));
  // Pole v přesně tomhle tvaru čte settingsBackupParseEnvelope; firmware
  // a čas smí mít jen znaky, které JSON neescapuje.
  envelope = F("{\"format\":\"");
  envelope += BACKUP_FORMAT;
  envelope += F("\",\"version\":");
  envelope += header.version;
  envelope += F(",\"firmware\":\"");
  envelope += header.firmware;
  envelope += F("\",\"schema\":");
  envelope += header.schema;
  envelope += F(",\"secrets\":true");
  if (header.exportedAt[0] != '\0') {
    envelope += F(",\"exportedAt\":\"");
    envelope += header.exportedAt;
    envelope += '"';
  }
  envelope += F(",\"cipher\":\"AES-256-GCM\",\"kdf\":\"PBKDF2-SHA256\","
                "\"iterations\":");
  envelope += header.iterations;
  envelope += F(",\"salt\":\"");
  envelope += salt;
  envelope += F("\",\"nonce\":\"");
  envelope += nonce;
  envelope += F("\",\"data\":\"");
  envelope += backupText;
  envelope += F("\"}");
  if (!envelope.endsWith("\"}")) {
    error = F("Na zálohu nezbyla paměť. Zkus to znovu.");
    return false;
  }
  return true;
}

bool buildBackupEnvelope(const BackupPassword &password, String &envelope,
                         String &error) {
  const bool built = buildBackupEnvelopeUnwiped(password, envelope, error);
  wipeBackupBuffers();
  return built;
}

struct BackupApplyOutcome {
  bool partial = false;
  bool webPasswordChanged = false;
  ConfigurationWebMode webMode = CONFIGURATION_WEB_ALWAYS;
};

// Části zálohy, které má obnova převzít (SettingsBackupPart). Bez parametru
// všechno, jako dřív. Při chybě odešle odpověď a vrátí false.
bool readBackupParts(uint8_t &parts) {
  if (settingsBackupParseParts(server.arg("include").c_str(), parts))
    return true;
  sendError(400, F("Vyber, co se má ze zálohy obnovit."));
  return false;
}

// Otevře obálku zálohy do backupBytes heslem zálohy z formuláře. Při chybě
// odešle odpověď a vrátí false.
bool openBackupEnvelope(const char *begin, const char *end,
                        SettingsBackupEnvelope &envelope, size_t &size) {
  size = 0;
  switch (settingsBackupParseEnvelope(begin, end, envelope)) {
    case SettingsBackupEnvelopeStatus::Ok:
      break;
    case SettingsBackupEnvelopeStatus::UnsupportedVersion:
      sendError(409, F("Záloha pochází z novějšího firmwaru. Nejdřív "
                       "aktualizuj tyto hodiny."));
      return false;
    case SettingsBackupEnvelopeStatus::Malformed:
    default:
      sendError(400, F("Soubor není platná záloha Waveshare Hodiny."));
      return false;
  }
  BackupPassword password;
  if (!readBackupPassword(password)) return false;
  size_t sealedSize = 0;
  char associatedData[SETTINGS_BACKUP_ASSOCIATED_DATA_LENGTH];
  const size_t associatedLength = settingsBackupAssociatedData(
      envelope, associatedData, sizeof(associatedData));
  if (associatedLength == 0 ||
      !settingsBackupBase64Decode(envelope.data, envelope.dataLength,
                                  backupSealed, BACKUP_MAX_SEALED_BYTES,
                                  sealedSize)) {
    sendError(400, F("Soubor není platná záloha Waveshare Hodiny."));
    return false;
  }
  BackupKeyJob job;
  job.password = &password;
  job.salt = envelope.salt;
  job.iterations = envelope.iterations;
  if (!runBackupKeyJob(job)) {
    sendError(503, F("Zálohu se nepodařilo dešifrovat."));
    return false;
  }
  if (!settingsBackupOpen(job.key, envelope.nonce, associatedData,
                          associatedLength, backupSealed, sealedSize,
                          backupBytes, SETTINGS_BACKUP_MAX_BYTES, size)) {
    sendError(401, F("Heslo zálohy není správné, nebo je soubor poškozený."));
    return false;
  }
  return true;
}

// Obnoví nastavení z textu obálky zálohy. Převezme jen části v `parts`,
// zbytek nechá, jak ho mají tyto hodiny. Při chybě odešle odpověď a vrátí
// false; při úspěchu odpověď nechává volajícímu.
bool applyBackupEnvelopeUnwiped(const char *begin, const char *end,
                                uint8_t parts, BackupApplyOutcome &outcome) {
  if (!ensureBackupBuffers()) {
    sendError(503, F("Pro zálohu není dostatek PSRAM."));
    return false;
  }
  SettingsBackupEnvelope envelope;
  size_t size = 0;
  if (!openBackupEnvelope(begin, end, envelope, size)) return false;
  ClockConfig &incoming = backupConfigBuffer;
  SettingsBackupContent content;
  switch (settingsBackupDecode(backupBytes, size, incoming, content)) {
    case SettingsBackupStatus::Ok:
      // Popis obálky je autentizovaný; nesouhlas s vnitřkem by znamenal chybu
      // při jejím skládání, ne cizí zásah.
      if (envelope.secrets != content.secrets) {
        sendError(400, F("Záloha je poškozená."));
        return false;
      }
      break;
    case SettingsBackupStatus::Corrupted:
      sendError(400, F("Záloha je poškozená."));
      return false;
    case SettingsBackupStatus::NewerFirmware:
      sendError(409, F("Záloha pochází z novějšího firmwaru. Nejdřív "
                       "aktualizuj tyto hodiny."));
      return false;
    case SettingsBackupStatus::Malformed:
    default:
      sendError(400, F("Soubor není platná záloha Waveshare Hodiny."));
      return false;
  }
  // Hodiny zálohují vždy i s tajemstvími a s heslem webu, bez kterého zálohu
  // nevytvoří. Záloha bez nich by obnovou tokeny smazala.
  if (content.webMode > CONFIGURATION_WEB_DISABLED || !content.secrets ||
      !content.webPasswordPresent) {
    sendError(400, F("Soubor není platná záloha Waveshare Hodiny."));
    return false;
  }
  WebPasswordRecord importedPassword;
  memcpy(&importedPassword, content.webPassword, sizeof(importedPassword));
  if (!validWebPasswordRecord(importedPassword)) {
    sendError(400, F("Záloha je poškozená."));
    return false;
  }

  const ClockConfig &current = currentConfig();
  // Nevybrané části zůstanou tyto - včetně tokenu a hesla agendy, které k nim
  // patří, takže je výběr nepřenese k cizí adrese.
  settingsBackupKeepCurrentParts(incoming, current, parts);
  const bool restoreDisplay = (parts & SETTINGS_BACKUP_PART_DISPLAY) != 0;
  const bool restoreSystem = (parts & SETTINGS_BACKUP_PART_SYSTEM) != 0;

  if (configSaveCallback == nullptr || !configSaveCallback(incoming, true)) {
    sendError(500, F("Nastavení se nepodařilo uložit do paměti."));
    return false;
  }
  if (restoreDisplay && (currentAppearanceSaveCallback == nullptr ||
                         !currentAppearanceSaveCallback(content.appearance))) {
    sendError(500, F("Vzhled hodin se nepodařilo uložit do paměti."));
    return false;
  }
  outcome.partial =
      (parts & SETTINGS_BACKUP_PARTS_ALL) != SETTINGS_BACKUP_PARTS_ALL;
  outcome.webMode = selectedWebMode;
  if (restoreSystem) {
    outcome.webMode = static_cast<ConfigurationWebMode>(content.webMode);
    if (!persistWebMode(outcome.webMode)) {
      sendError(500, F("Režim webového serveru se nepodařilo uložit."));
      return false;
    }
  }
  if (restoreSystem) {
    // Hodiny převezmou heslo webu hodin, ze kterých záloha pochází.
    if (!webPasswordEnabled ||
        memcmp(&importedPassword, &webPasswordRecord,
               sizeof(importedPassword)) != 0) {
      if (!persistWebPasswordRecord(importedPassword)) {
        sendError(500, F("Heslo se nepodařilo uložit do paměti."));
        return false;
      }
      outcome.webPasswordChanged = true;
    }
    if (content.shareUrl[0] != '\0' &&
        !persistSettingsShareUrl(content.shareUrl)) {
      sendError(500, F("Adresu serveru pro zálohy se nepodařilo uložit."));
      return false;
    }
  }
  return true;
}

bool applyBackupEnvelope(const char *begin, const char *end, uint8_t parts,
                         BackupApplyOutcome &outcome) {
  const bool applied = applyBackupEnvelopeUnwiped(begin, end, parts, outcome);
  wipeBackupBuffers();
  return applied;
}

void finishBackupApply(const BackupApplyOutcome &outcome) {
  if (outcome.webPasswordChanged) {
    // Staré relace patřily k jinému heslu. Tomu, kdo obnovu právě provedl,
    // se vydá nová, aby ho stránka hned neodhlásila.
    clearWebSessions();
    issueWebSession();
  }
  String payload = F("{\"ok\":true,\"partial\":");
  payload += outcome.partial ? F("true") : F("false");
  payload += F(",\"webPasswordChanged\":");
  payload += outcome.webPasswordChanged ? F("true") : F("false");
  payload += '}';
  extendWebAvailability();
  sendJson(200, payload);
  applyWebMode(outcome.webMode);
}

void handleBackupExport() {
  BackupPassword password;
  if (!requireWebPasswordForBackup() || !readBackupPassword(password)) return;
  String envelope;
  String error;
  if (!buildBackupEnvelope(password, envelope, error)) {
    sendError(503, error);
    return;
  }
  String payload;
  if (!payload.reserve(envelope.length() + 64)) {
    sendError(503, F("Na zálohu nezbyla paměť. Zkus to znovu."));
    return;
  }
  payload = F("{\"ok\":true,\"backup\":");
  payload += envelope;
  payload += '}';
  sendJson(200, payload);
}

void handleBackupImport() {
  uint8_t include = 0;
  if (!readBackupParts(include)) return;
  const long parts = server.arg("parts").toInt();
  if (parts <= 0 || parts > static_cast<long>(BACKUP_IMPORT_MAX_PARTS) ||
      !ensureBackupBuffers()) {
    sendError(400, F("Soubor není platná záloha Waveshare Hodiny."));
    return;
  }
  // Celý soubor zálohy se skládá do bufferu v PSRAM; String by rostl po
  // kouscích.
  size_t length = 0;
  for (long index = 0; index < parts; ++index) {
    const String part = server.arg(String(F("part")) + String(index));
    if (part.isEmpty() ||
        part.length() >= BACKUP_MAX_ENVELOPE_BYTES - length) {
      sendError(400, F("Soubor není platná záloha Waveshare Hodiny."));
      return;
    }
    memcpy(backupText + length, part.c_str(), part.length());
    length += part.length();
  }
  backupText[length] = '\0';
  BackupApplyOutcome outcome;
  if (applyBackupEnvelope(backupText, backupText + length, include, outcome))
    finishBackupApply(outcome);
}

// Adresa serveru z formuláře, nebo uložená. Nová se uloží až po úspěšném
// přenosu, aby se do hodin nedostala adresa s překlepem v hesle.
bool resolveShareUrl(char *url, size_t capacity) {
  String requested = server.arg("shareUrl");
  requested.trim();
  if (requested.isEmpty()) requested = settingsShareUrl;
  if (requested.isEmpty()) {
    sendError(400, F("Doplň adresu serveru pro zálohy."));
    return false;
  }
  if (!settingsShareValidUrl(requested.c_str())) {
    sendError(400, F("Adresa serveru musí začínat https:// a nesmí obsahovat "
                     "dotaz ani mezery."));
    return false;
  }
  clockConfigCopy(url, capacity, requested);
  return true;
}

bool runSettingsShare(const SettingsShareRequest &request,
                      SettingsShareResult &result) {
  if (settingsShareCallback == nullptr) {
    sendError(503, F("Sdílení zálohy nyní není dostupné."));
    return false;
  }
  if (!settingsShareCallback(request, result)) {
    sendError(502, result.error[0] != '\0'
                       ? String(result.error)
                       : String(F("Server se nepodařilo kontaktovat.")));
    return false;
  }
  return true;
}

bool readBackupName(char *name, size_t capacity) {
  String requested = server.arg("name");
  requested.trim();
  requested.toLowerCase();
  if (!settingsBackupValidName(requested.c_str())) {
    sendError(400, F("Název zálohy smí mít 1 až 32 malých písmen bez "
                     "diakritiky, číslic a pomlček."));
    return false;
  }
  clockConfigCopy(name, capacity, requested);
  return true;
}

void rememberShareUrl(const char *url) {
  // Neuložená adresa přenos nezkazí; jen ji bude potřeba zadat znovu.
  persistSettingsShareUrl(url);
}

void handleSettingsShareList() {
  SettingsShareRequest request;
  request.operation = SettingsShareOperation::List;
  if (!resolveShareUrl(request.url, sizeof(request.url))) return;
  SettingsShareResult result;
  if (!runSettingsShare(request, result)) return;

  const char *begin = jsonSkipWhitespace(result.body,
                                         result.body + result.bodyLength);
  const char *end = result.body + result.bodyLength;
  const JsonValue backups = jsonFindMember(begin, end, "backups");
  if (!backups.isArray()) {
    sendError(502, F("Na zadané adrese server pro zálohy není."));
    return;
  }
  rememberShareUrl(request.url);
  String payload;
  payload.reserve(4096);
  payload = F("{\"ok\":true,\"url\":\"");
  payload += jsonEscape(settingsShareDisplayUrl(request.url).c_str());
  payload += F("\",\"backups\":[");
  // Položky se skládají znovu, ne přeposílají: do stránky nesmí projít nic,
  // co server přidá navíc nebo co by nebylo platné jméno.
  JsonArrayCursor cursor = jsonOpenArray(backups);
  size_t count = 0;
  while (count < BACKUP_LIST_MAX_ITEMS && jsonNextItem(cursor)) {
    char name[SETTINGS_BACKUP_NAME_LENGTH];
    char modified[32];
    char firmware[32];
    jsonCopyTextMember(cursor.itemBegin, cursor.itemEnd, "name", name,
                       sizeof(name));
    if (!settingsBackupValidName(name)) continue;
    jsonCopyTextMember(cursor.itemBegin, cursor.itemEnd, "modified", modified,
                       sizeof(modified));
    jsonCopyTextMember(cursor.itemBegin, cursor.itemEnd, "firmware", firmware,
                       sizeof(firmware));
    if (count++ > 0) payload += ',';
    payload += F("{\"name\":\"");
    payload += name;
    payload += F("\",\"modified\":\"");
    payload += jsonEscape(modified);
    payload += F("\",\"firmware\":\"");
    payload += jsonEscape(firmware);
    payload += F("\"}");
  }
  payload += F("]}");
  sendJson(200, payload);
}

void handleSettingsShareUpload() {
  SettingsShareRequest request;
  request.operation = SettingsShareOperation::Upload;
  if (!resolveShareUrl(request.url, sizeof(request.url)) ||
      !readBackupName(request.name, sizeof(request.name)))
    return;
  BackupPassword password;
  if (!requireWebPasswordForBackup() || !readBackupPassword(password)) return;
  // Záloha nese i adresu serveru. Nová adresa z formuláře v ní musí být už
  // teď, jinak by hodiny, které ji stáhnou, dostaly tu starou.
  char previousUrl[SETTINGS_SHARE_URL_LENGTH];
  clockConfigCopy(previousUrl, sizeof(previousUrl), settingsShareUrl);
  clockConfigCopy(settingsShareUrl, sizeof(settingsShareUrl), request.url);
  String envelope;
  String error;
  const bool built = buildBackupEnvelope(password, envelope, error);
  clockConfigCopy(settingsShareUrl, sizeof(settingsShareUrl), previousUrl);
  if (!built) {
    sendError(503, error);
    return;
  }
  request.body = envelope.c_str();
  request.bodyLength = envelope.length();
  SettingsShareResult result;
  if (!runSettingsShare(request, result)) return;
  rememberShareUrl(request.url);
  String payload = F("{\"ok\":true,\"name\":\"");
  payload += request.name;
  payload += F("\",\"url\":\"");
  payload += jsonEscape(settingsShareDisplayUrl(request.url).c_str());
  payload += F("\"}");
  sendJson(200, payload);
}

void handleSettingsShareDownload() {
  SettingsShareRequest request;
  request.operation = SettingsShareOperation::Download;
  uint8_t include = 0;
  if (!resolveShareUrl(request.url, sizeof(request.url)) ||
      !readBackupName(request.name, sizeof(request.name)) ||
      !readBackupParts(include))
    return;
  SettingsShareResult result;
  if (!runSettingsShare(request, result)) return;

  const char *end = result.body + result.bodyLength;
  const char *begin = jsonSkipWhitespace(result.body, end);
  if (!jsonTextMemberEquals(begin, end, "format", BACKUP_FORMAT)) {
    sendError(502, F("Server nevrátil zálohu Waveshare Hodiny."));
    return;
  }
  // Adresa se pamatuje dřív než obnova: záloha s tajemstvími ji může přepsat
  // svou, a ta pak má přednost.
  rememberShareUrl(request.url);
  BackupApplyOutcome outcome;
  if (!applyBackupEnvelope(begin, end, include, outcome)) return;
  finishBackupApply(outcome);
}

void handleSettingsShareDelete() {
  SettingsShareRequest request;
  request.operation = SettingsShareOperation::Delete;
  if (!resolveShareUrl(request.url, sizeof(request.url)) ||
      !readBackupName(request.name, sizeof(request.name)))
    return;
  SettingsShareResult result;
  if (!runSettingsShare(request, result)) return;
  rememberShareUrl(request.url);
  String payload = F("{\"ok\":true,\"name\":\"");
  payload += request.name;
  payload += F("\"}");
  sendJson(200, payload);
}

void sendRemoteConfigState() {
  RemoteConfigSettings settings;
  remoteConfigServiceSettings(settings);
  RemoteConfigStatus status;
  remoteConfigServiceStatus(status);
  String payload = F("{\"ok\":true,\"enabled\":");
  payload += settings.enabled ? F("true") : F("false");
  payload += F(",\"url\":\"");
  payload += jsonEscape(settings.url);
  payload += F("\",\"tokenSet\":");
  payload += settings.tokenSet ? F("true") : F("false");
  payload += F(",\"connected\":");
  payload += status.connected ? F("true") : F("false");
  payload += F(",\"status\":\"");
  payload += jsonEscape(status.message);
  payload += F("\",\"secondsSinceContact\":");
  if (status.secondsSinceContact == UINT32_MAX)
    payload += F("null");
  else
    payload += status.secondsSinceContact;
  payload += F(",\"requestsServed\":");
  payload += status.requestsServed;
  // Stránka otevřená přes server vzdálené nastavení jen ukáže.
  payload += F(",\"viaServer\":");
  payload += relayedRequest() ? F("true") : F("false");
  payload += '}';
  sendJson(200, payload);
}

void handleRemoteConfigSave() {
  if (relayedRequest()) {
    sendError(403, F("Vzdálené nastavení jde měnit jen v domácí síti přímo na hodinách."));
    return;
  }
  if (server.arg("action") == "forget") {
    if (!remoteConfigServiceForget()) {
      sendError(500, F("Adresu serveru a token se nepodařilo smazat."));
      return;
    }
    sendRemoteConfigState();
    return;
  }
  const String url = server.arg("url");
  const String token = server.arg("token");
  switch (remoteConfigServiceSave(server.arg("enabled") == "1", url.c_str(),
                                 token.c_str())) {
    case RemoteConfigSaveResult::Ok:
      sendRemoteConfigState();
      return;
    case RemoteConfigSaveResult::InvalidUrl:
      sendError(400, F("Adresa serveru musí začínat https:// a nesmí obsahovat jméno, heslo, dotaz ani mezery."));
      return;
    case RemoteConfigSaveResult::InvalidToken:
      sendError(400, F("Token není platný. Opiš ho celý z výpisu serve.py add-device."));
      return;
    case RemoteConfigSaveResult::MissingToken:
      sendError(400, F("Pro zapnutí vzdáleného nastavení doplň připojovací token."));
      return;
    case RemoteConfigSaveResult::StorageFailed:
      sendError(500, F("Vzdálené nastavení se nepodařilo uložit."));
      return;
  }
}

void handleSettingsShareForget() {
  if (!persistSettingsShareUrl("")) {
    sendError(500, F("Adresu serveru pro zálohy se nepodařilo smazat."));
    return;
  }
  sendJson(200, F("{\"ok\":true}"));
}

bool requireAcceptedPostBody() {
  if (server.header("Content-Type").startsWith("multipart/")) {
    sendError(415, F("Formát multipart není podporovaný."));
    return false;
  }
  if (server.postBodyAccepted()) return true;
  if (server.postBodyTooLarge()) {
    sendError(413, F("Požadavek je příliš velký."));
  } else if (server.postBodyMalformed()) {
    sendError(400, F("Formulář obsahuje příliš dlouhé nebo neplatné pole."));
  } else {
    sendError(503, F("Pro zpracování požadavku není dost paměti."));
  }
  return false;
}

class BoundedPostRequestHandler final : public RequestHandler {
 public:
  BoundedPostRequestHandler(const char *uri,
                            WebServer::THandlerFunction handler)
      : uri_(uri), handler_(handler) {}

  bool canHandle(WebServer &, HTTPMethod method, const String &uri) override {
    return method == HTTP_POST && uri == uri_;
  }

  bool canRaw(WebServer &, const String &uri) override { return uri == uri_; }

  bool handle(WebServer &, HTTPMethod, const String &) override {
    if (requireAcceptedPostBody()) handler_();
    return true;
  }

  void raw(WebServer &, const String &, HTTPRaw &raw) override {
    server.captureRawPost(raw);
  }

 private:
  String uri_;
  WebServer::THandlerFunction handler_;
};

void registerBoundedPost(const char *uri,
                         WebServer::THandlerFunction handler) {
  server.addHandler(new BoundedPostRequestHandler(uri, handler));
}

class ControlRequestHandler final : public RequestHandler {
 public:
  bool canHandle(WebServer &, HTTPMethod method, const String &uri) override {
    return method == HTTP_POST && uri.startsWith("/api/control/");
  }

  bool canRaw(WebServer &, const String &uri) override {
    return uri.startsWith("/api/control/");
  }

  bool handle(WebServer &, HTTPMethod, const String &) override {
    if (requireAcceptedPostBody()) handleControlRequest();
    return true;
  }

  void raw(WebServer &, const String &, HTTPRaw &raw) override {
    server.captureRawPost(raw, true);
  }
};
}  // namespace

void configurationWebBegin(ClockConfigLoadCallback loadCallback,
                           ClockConfigSaveCallback saveCallback,
                           ConfigurationWebStatusCallback statusCallback,
                           SunTransitionTimesCallback sunTimesCallback,
                           HomeAssistantRefreshCallback refreshCallback,
                           DayNightStatusCallback dayNightStatusCallback,
                           DisplayPowerCallback displayPowerCallback,
                           DisplayPowerStatusCallback displayPowerStatusCallback,
                           RadarRangeStateCallback radarRangeStateCallback,
                           RadarRangePreviewCallback radarRangePreviewCallback,
                           ClockAppearanceStateCallback appearanceStateCallback,
                           ClockAppearanceChangeCallback appearancePreviewCallback,
                           ClockAppearanceChangeCallback appearanceSaveCallback) {
  configLoadCallback = loadCallback;
  configSaveCallback = saveCallback;
  webStatusCallback = statusCallback;
  sunTransitionTimesCallback = sunTimesCallback;
  homeAssistantRefreshCallback = refreshCallback;
  currentDayNightStatusCallback = dayNightStatusCallback;
  currentDisplayPowerCallback = displayPowerCallback;
  currentDisplayPowerStatusCallback = displayPowerStatusCallback;
  currentRadarRangeStateCallback = radarRangeStateCallback;
  currentRadarRangePreviewCallback = radarRangePreviewCallback;
  currentAppearanceStateCallback = appearanceStateCallback;
  currentAppearancePreviewCallback = appearancePreviewCallback;
  currentAppearanceSaveCallback = appearanceSaveCallback;
  initializeControlSecret();
  initializeWebPassword();
  initializeSettingsShareUrl();
  deviceNameLoad(deviceName, sizeof(deviceName));
  server.beginBoundedPostSupport();
  Preferences preferences;
  if (preferences.begin(WEB_PREFS_NAMESPACE, true, "clockcfg")) {
    selectedWebMode = static_cast<ConfigurationWebMode>(constrain(
        preferences.getUChar(WEB_PREFS_KEY, CONFIGURATION_WEB_ALWAYS),
        static_cast<uint8_t>(CONFIGURATION_WEB_TIMED),
        static_cast<uint8_t>(CONFIGURATION_WEB_DISABLED)));
    preferences.end();
  }
  {
    uint8_t random[16];
    esp_fill_random(random, sizeof(random));
    static constexpr char HEX_DIGITS[] = "0123456789abcdef";
    for (size_t i = 0; i < sizeof(random); ++i) {
      loopbackKey[i * 2] = HEX_DIGITS[random[i] >> 4];
      loopbackKey[i * 2 + 1] = HEX_DIGITS[random[i] & 0x0F];
    }
    loopbackKey[32] = '\0';
  }
  const char *collectedHeaders[] = {"Cookie", "Origin", "Content-Type",
                                    "Accept-Language", "X-Remote-Config"};
  server.collectHeaders(collectedHeaders, 5);
  server.on("/", HTTP_GET, handleRoot);
  server.on("/ui-language.js", HTTP_GET, []() {
    addSecurityHeaders();
    sendCompressedPage(PSTR("text/javascript; charset=utf-8"),
                       CONFIGURATION_LOCALIZATION_JS_GZIP,
                       sizeof(CONFIGURATION_LOCALIZATION_JS_GZIP));
  });
  server.on("/diagnostics", HTTP_GET, handleDiagnosticPage);
  registerBoundedPost("/api/auth/login", handleWebLogin);
  registerBoundedPost("/api/web-password", []() {
    if (requireConfigurationAccess()) handleWebPassword();
  });
  server.on("/api/config", HTTP_GET, []() {
    if (requireConfigurationAccess()) handleGetConfig();
  });
  registerBoundedPost("/api/config", []() {
    if (requireConfigurationAccess()) handleSaveConfig();
  });
  registerBoundedPost("/api/language", []() {
    if (requireConfigurationAccess()) handleSaveLanguage();
  });
  registerBoundedPost("/api/ha/test", []() {
    if (requireConfigurationAccess()) handleTestConnection();
  });
  registerBoundedPost("/api/ha/entities", []() {
    if (requireConfigurationAccess()) handleHomeAssistantEntities();
  });
  registerBoundedPost("/api/open-meteo/location", []() {
    if (requireConfigurationAccess()) handleOpenMeteoLocation();
  });
  registerBoundedPost("/api/tmep/test", []() {
    if (requireConfigurationAccess()) handleTmepTest();
  });
  registerBoundedPost("/api/school/test", []() {
    if (requireConfigurationAccess()) handleSchoolTest();
  });
  registerBoundedPost("/api/satellites/test", []() {
    if (requireConfigurationAccess()) handleSatellitesTest();
  });
  registerBoundedPost("/api/agenda/test", []() {
    if (requireConfigurationAccess()) handleAgendaTest();
  });
  registerBoundedPost("/api/rss/test", []() {
    if (requireConfigurationAccess()) handleRssTest();
  });
  registerBoundedPost("/api/backup/export", []() {
    if (requireConfigurationAccess()) handleBackupExport();
  });
  registerBoundedPost("/api/backup/import", []() {
    if (requireConfigurationAccess()) handleBackupImport();
  });
  registerBoundedPost("/api/backup/share/list", []() {
    if (requireConfigurationAccess()) handleSettingsShareList();
  });
  registerBoundedPost("/api/backup/share/upload", []() {
    if (requireConfigurationAccess()) handleSettingsShareUpload();
  });
  registerBoundedPost("/api/backup/share/download", []() {
    if (requireConfigurationAccess()) handleSettingsShareDownload();
  });
  registerBoundedPost("/api/backup/share/delete", []() {
    if (requireConfigurationAccess()) handleSettingsShareDelete();
  });
  registerBoundedPost("/api/backup/share/forget", []() {
    if (requireConfigurationAccess()) handleSettingsShareForget();
  });
  server.on("/api/remote-config", HTTP_GET, []() {
    if (requireConfigurationAccess()) sendRemoteConfigState();
  });
  registerBoundedPost("/api/remote-config", []() {
    if (requireConfigurationAccess()) handleRemoteConfigSave();
  });
  registerBoundedPost("/api/tmep/remove", []() {
    if (requireConfigurationAccess()) handleTmepRemove();
  });
  server.on("/api/radar/state", HTTP_GET, []() {
    if (requireConfigurationAccess()) handleRadarRangeState();
  });
  registerBoundedPost("/api/radar/preview", []() {
    if (requireConfigurationAccess()) handleRadarRangePreview();
  });
  registerBoundedPost("/api/clock-appearance/preview", []() {
    if (requireConfigurationAccess()) handleClockAppearancePreview();
  });
  registerBoundedPost("/api/screen/show", []() {
    if (requireConfigurationAccess()) handleShowScreen();
  });
  registerBoundedPost("/api/restart", []() {
    if (requireConfigurationAccess()) handleRestart();
  });
  server.on("/api/firmware", HTTP_GET, []() {
    if (requireConfigurationAccess()) handleFirmwareStatus();
  });
  registerBoundedPost("/api/firmware/check", []() {
    if (requireConfigurationAccess()) handleFirmwareCheck();
  });
  registerBoundedPost("/api/firmware/install", []() {
    if (requireConfigurationAccess()) handleFirmwareInstall();
  });
  server.on("/api/update-status", HTTP_GET, []() {
    if (requireConfigurationAccess()) handleFirmwareStatus();
  });
  registerBoundedPost("/api/check-update", []() {
    if (requireConfigurationAccess()) handleFirmwareCheck();
  });
  registerBoundedPost("/api/install-update", []() {
    if (requireConfigurationAccess()) handleFirmwareInstall();
  });
  server.on("/api/diagnostics", HTTP_GET, handleDiagnostics);
  server.on("/api/status", HTTP_GET, handleDiagnostics);
  server.on("/api/runtime", HTTP_GET, handleDiagnostics);
  server.addHandler(new ControlRequestHandler());
  server.onNotFound(handleControlRequest);
  server.begin();
  if (selectedWebMode != CONFIGURATION_WEB_DISABLED) {
    unlockConfiguration(true);
  } else {
    notifyWebStatus();
  }
}

void configurationWebSetHomeAssistantTask(TaskHandle_t task) {
  homeAssistantTaskForDiagnostics = task;
}

void configurationWebSetRssProbe(RssProbeCallback callback) {
  rssProbeCallback = callback;
}

void configurationWebSetRssTask(TaskHandle_t task) {
  rssTaskForDiagnostics = task;
}

void configurationWebSetAgendaTask(TaskHandle_t task) {
  agendaTaskForDiagnostics = task;
}

void configurationWebSetSchoolTask(TaskHandle_t task) {
  schoolTaskForDiagnostics = task;
}

void configurationWebSetSchoolProbe(SchoolProbeCallback callback) {
  schoolProbeCallback = callback;
}

void configurationWebSetSatellitesProbe(SatellitesProbeCallback callback) {
  satellitesProbeCallback = callback;
}

void configurationWebSetAgendaProbe(AgendaProbeCallback callback) {
  agendaProbeCallback = callback;
}

void configurationWebSetSettingsShare(SettingsShareCallback callback) {
  settingsShareCallback = callback;
}

void configurationWebSetScreenControl(ScreenShowCallback show,
                                      CurrentScreenCallback current) {
  screenShowCallback = show;
  currentScreenCallback = current;
}

void configurationWebSetNotificationControl(NotificationShowCallback show,
                                            NotificationDismissCallback dismiss) {
  notificationShowCallback = show;
  notificationDismissCallback = dismiss;
}

void configurationWebSetBackgroundWork(BackgroundWorkCallback callback) {
  backgroundWorkCallback = callback;
}

void configurationWebSetDeviceNameChanged(DeviceNameChangedCallback callback) {
  deviceNameChangedCallback = callback;
}

void configurationWebLoop() {
  // NetworkClient::connected() v jádře 3.0.7 volá recv() s nulovou délkou,
  // které u zdravého spojení vrátí 0 a errno nenastaví, a pak se podle errno
  // rozhoduje. Zůstane-li v něm ENOTCONN nebo ECONNRESET po předchozím
  // spojení a další požadavek už čeká ve frontě, accept() uspěje, errno
  // nepřepíše a čerstvé spojení se zahodí nepřečtené - prohlížeč dostane RST.
  // Stávalo se to u zhruba každého pátého požadavku odeslaného hned po
  // předchozím. Skutečné odpojení nastaví errno znovu, takže nula nic neskryje.
  errno = 0;
  server.handleClient();
  if (selectedWebMode == CONFIGURATION_WEB_TIMED &&
      webActive && static_cast<long>(millis() - webAvailableUntil) >= 0) {
    lockConfiguration();
  }
}

void configurationWebEnsureActive() {
  if (selectedWebMode != CONFIGURATION_WEB_DISABLED && !webActive)
    unlockConfiguration(true);
}

void configurationWebExtendAvailability() {
  if (selectedWebMode != CONFIGURATION_WEB_DISABLED)
    unlockConfiguration(true);
}

ConfigurationWebMode configurationWebMode() { return selectedWebMode; }

bool configurationWebSetMode(ConfigurationWebMode mode) {
  if (mode > CONFIGURATION_WEB_DISABLED) return false;
  if (!persistWebMode(mode)) return false;
  applyWebMode(mode);
  return true;
}

bool configurationWebPasswordConfigured() { return webPasswordEnabled; }

bool configurationWebClearPassword() {
  if (webPasswordEnabled && !eraseWebPassword()) return false;
  clearWebSessions();
  failedLoginAttempts = 0;
  loginBlockedUntil = 0;
  return true;
}

void configurationWebLockForTest() { lockConfiguration(); }

const char *configurationWebLoopbackKey() { return loopbackKey; }

void configurationWebUnlockForTest() {
  if (selectedWebMode != CONFIGURATION_WEB_DISABLED)
    unlockConfiguration(true);
}
