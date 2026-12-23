#include "FamilyNewsService.h"

#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <esp_heap_caps.h>
#include <freertos/semphr.h>

#include <cstring>
#include <new>

#include "ClockConfig.h"
#include "HttpDownload.h"
#include "NetPoll.h"
#include "NetworkCoordinator.h"
#include "SourceHealth.h"
#include "TlsBundle.h"

namespace {
constexpr char USER_AGENT[] = "WaveshareHodiny";
constexpr uint32_t CONNECT_TIMEOUT_MS = 6000;
constexpr uint32_t RESPONSE_TIMEOUT_MS = 8000;
constexpr uint32_t NETWORK_GUARD_MS = 10000;
// Dvacet čtyři novinek má kolem 17 kB; přes strop se odpověď zahodí celá.
constexpr size_t MAX_RESPONSE_BYTES = 48 * 1024;
constexpr uint32_t PERIOD_MS = 10UL * 60UL * 1000UL;
constexpr uint32_t REFRESH_AGE_MS = 2UL * 60UL * 1000UL;
constexpr uint32_t MAX_BACKOFF_MS = 60UL * 60UL * 1000UL;
// Síť držela jiná služba; o serveru to nic neříká.
constexpr uint32_t BUSY_RETRY_MS = 15000;
constexpr uint32_t TICK_MS = 1000;
constexpr TickType_t LOCK_WAIT = pdMS_TO_TICKS(20);

class BoundedBufferStream : public Stream {
 public:
  BoundedBufferStream(uint8_t *buffer, size_t capacity)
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
  uint8_t *buffer_ = nullptr;
  size_t capacity_ = 0;
  size_t length_ = 0;
  bool overflowed_ = false;
};

int pollJob = -1;
// Požadavek a stav pod stateMux, vlastní data (27 kB v PSRAM) pod dataMutex.
portMUX_TYPE stateMux = portMUX_INITIALIZER_UNLOCKED;
StaticSemaphore_t dataMutexStorage;
SemaphoreHandle_t dataMutex = nullptr;
FamilyNewsData *liveData = nullptr;

bool enabled = false;
bool suspended = false;
char requestUrl[CLOCK_FAMILY_NEWS_URL_LENGTH] = "";
uint32_t requestRevision = 0;
bool refreshRequested = false;

bool ready = false;
uint32_t generation = 0;
uint32_t lastSuccessAt = 0;
char statusMessage[64] = "";

// Jen pracovník.
uint32_t lastRevision = UINT32_MAX;
uint32_t failures = 0;
uint32_t nextFetchAt = 0;
bool networkBusy = false;

void setMessage(const char *message) {
  portENTER_CRITICAL(&stateMux);
  if (strcmp(statusMessage, message) != 0) {
    strlcpy(statusMessage, message, sizeof(statusMessage));
    ++generation;
  }
  portEXIT_CRITICAL(&stateMux);
}

void *allocatePsram(size_t size) {
  return heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

void replaceLive(FamilyNewsData *next) {
  xSemaphoreTake(dataMutex, portMAX_DELAY);
  FamilyNewsData *previous = liveData;
  liveData = next;
  xSemaphoreGive(dataMutex);
  if (previous != nullptr) heap_caps_free(previous);
  portENTER_CRITICAL(&stateMux);
  ready = next != nullptr;
  if (next != nullptr) lastSuccessAt = millis();
  ++generation;
  portEXIT_CRITICAL(&stateMux);
}

long download(const char *url, uint8_t *buffer, int &httpStatus) {
  long result = -1;
  httpStatus = 0;
  const bool secure = strncmp(url, "https://", 8) == 0;
  WiFiClientSecure secureClient;
  WiFiClient plainClient;
  if (secure) {
    // Adresu zadává majitel, takže se ověřuje proti svazku kořenů Mozilly.
    tlsUseCertificateBundle(secureClient);
    secureClient.setHandshakeTimeout(NETWORK_TLS_HANDSHAKE_TIMEOUT_S);
  }
  WiFiClient &client =
      secure ? static_cast<WiFiClient &>(secureClient) : plainClient;
  HTTPClient http;
  http.setConnectTimeout(CONNECT_TIMEOUT_MS);
  http.setTimeout(RESPONSE_TIMEOUT_MS);
  // Bez tohoto by si HTTPClient spojení i s kontexty TLS nechal navždy.
  http.setReuse(false);
  // Adresa nese heslo; přesměrování by ho mohlo odnést jinam.
  http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
  http.setUserAgent(USER_AGENT);
  httpDownloadPrepare(http);
  if (http.begin(client, url)) {
    http.addHeader("Accept", "application/json");
    httpStatus = http.GET();
    if (httpStatus == HTTP_CODE_OK) {
      BoundedBufferStream response(buffer, MAX_RESPONSE_BYTES);
      const int bytesRead = httpDownloadBody(http, response, RESPONSE_TIMEOUT_MS);
      if (!response.overflowed() && bytesRead >= 0)
        result = static_cast<long>(response.length());
    }
    http.end();
  }
  client.stop();
  return result;
}

bool fetchNews(const char *url) {
  // Buffer odpovědi i nová data se berou jen na dobu stažení: na 7" je volné
  // PSRAM málo a mezi dotazy je deset minut.
  uint8_t *buffer = static_cast<uint8_t *>(allocatePsram(MAX_RESPONSE_BYTES));
  if (buffer == nullptr) {
    setMessage("Na novinky není dostatek PSRAM");
    return false;
  }
  int httpStatus = 0;
  long length = -1;
  {
    NetworkOperationGuard guard(NETWORK_GUARD_MS);
    networkBusy = !guard;
    if (guard) length = download(url, buffer, httpStatus);
  }
  if (length < 0) {
    heap_caps_free(buffer);
    if (networkBusy) return false;
    setMessage(httpStatus == 401   ? "Server rodokmenu odmítl heslo"
               : httpStatus == 404 ? "Na zadané adrese novinky nejsou"
               : httpStatus > 0    ? "Server rodokmenu odpověděl chybou"
                                   : "Server rodokmenu není dostupný");
    return false;
  }
  void *memory = allocatePsram(sizeof(FamilyNewsData));
  FamilyNewsData *parsed =
      memory != nullptr ? new (memory) FamilyNewsData() : nullptr;
  const bool ok =
      parsed != nullptr && familyNewsParse(reinterpret_cast<const char *>(buffer),
                                           static_cast<size_t>(length), *parsed);
  heap_caps_free(buffer);
  if (!ok) {
    if (parsed != nullptr) heap_caps_free(parsed);
    setMessage(parsed != nullptr ? "Neočekávaná odpověď serveru rodokmenu"
                                 : "Na novinky není dostatek PSRAM");
    return false;
  }
  Serial.printf("[rodokmen] OK, %ld B, novinek %u, vyroci %u\n", length,
                parsed->itemCount, parsed->eventCount);
  replaceLive(parsed);
  setMessage("");
  return true;
}

uint32_t familyNewsStep(bool) {
  char url[CLOCK_FAMILY_NEWS_URL_LENGTH];
  portENTER_CRITICAL(&stateMux);
  strlcpy(url, requestUrl, sizeof(url));
  const bool wanted = enabled && !suspended && url[0] != '\0';
  const uint32_t revision = requestRevision;
  const bool refresh = refreshRequested;
  refreshRequested = false;
  const bool haveData = ready;
  portEXIT_CRITICAL(&stateMux);

  if (!wanted) {
    if (haveData) replaceLive(nullptr);
    lastRevision = UINT32_MAX;
    // Ven odsud vede jen změna nastavení, a ta úlohu probudí.
    return NET_POLL_IDLE;
  }
  if (revision != lastRevision) {
    // Jiná adresa: staré novinky neplatí a na další dotaz se nečeká.
    if (haveData) replaceLive(nullptr);
    lastRevision = revision;
    failures = 0;
    nextFetchAt = 0;
  }
  if (refresh && failures == 0) nextFetchAt = 0;
  if (WiFi.status() != WL_CONNECTED) return TICK_MS;
  const long untilDue = static_cast<long>(nextFetchAt - millis());
  if (nextFetchAt != 0 && untilDue > 0)
    return netPollWithin(static_cast<uint32_t>(untilDue), TICK_MS);

  const bool ok = fetchNews(url);
  uint32_t wait = PERIOD_MS;
  if (ok) {
    failures = 0;
  } else if (networkBusy) {
    wait = BUSY_RETRY_MS;
  } else {
    // 1, 2, 4... minuty, nejvýš hodina.
    wait = 60000UL << (failures < 6 ? failures : 6);
    if (wait > MAX_BACKOFF_MS) wait = MAX_BACKOFF_MS;
    ++failures;
  }
  if (ok || !networkBusy) sourceHealthRecord(ClockSource::FamilyNews, ok, wait);
  nextFetchAt = millis() + wait;
  if (nextFetchAt == 0) nextFetchAt = 1;
  return TICK_MS;
}

}  // namespace

void familyNewsServiceBegin() {
  portENTER_CRITICAL(&stateMux);
  suspended = false;
  portEXIT_CRITICAL(&stateMux);
  if (pollJob >= 0) {
    netPollWake(pollJob);
    return;
  }
  dataMutex = xSemaphoreCreateMutexStatic(&dataMutexStorage);
  pollJob = netPollRegister(NetPollWorker::Text, "family-news", familyNewsStep);
}

void familyNewsServicePrepareForFirmwareUpdate() {
  portENTER_CRITICAL(&stateMux);
  suspended = true;
  portEXIT_CRITICAL(&stateMux);
  netPollWake(pollJob);
}

void familyNewsServiceSetActive(bool nowEnabled, const char *url) {
  const char *wanted = url != nullptr ? url : "";
  portENTER_CRITICAL(&stateMux);
  const bool changed = enabled != nowEnabled || strcmp(requestUrl, wanted) != 0;
  if (changed) {
    enabled = nowEnabled;
    strlcpy(requestUrl, wanted, sizeof(requestUrl));
    ++requestRevision;
    statusMessage[0] = '\0';
  }
  portEXIT_CRITICAL(&stateMux);
  if (!changed) return;
  sourceHealthReset(ClockSource::FamilyNews);
  netPollWake(pollJob);
}

void familyNewsServiceRefreshIfOld() {
  portENTER_CRITICAL(&stateMux);
  const bool old = enabled && (!ready || millis() - lastSuccessAt >= REFRESH_AGE_MS);
  if (old) refreshRequested = true;
  portEXIT_CRITICAL(&stateMux);
  if (old) netPollWake(pollJob);
}

void familyNewsServiceStatus(FamilyNewsStatus &status) {
  portENTER_CRITICAL(&stateMux);
  status.generation = generation;
  status.ready = ready;
  strlcpy(status.message, statusMessage, sizeof(status.message));
  portEXIT_CRITICAL(&stateMux);
}

bool familyNewsServiceVisit(FamilyNewsVisitor visitor, void *context) {
  if (visitor == nullptr || dataMutex == nullptr ||
      xSemaphoreTake(dataMutex, LOCK_WAIT) != pdTRUE)
    return false;
  const bool have = liveData != nullptr;
  if (have) visitor(*liveData, context);
  xSemaphoreGive(dataMutex);
  return have;
}
