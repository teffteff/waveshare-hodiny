#pragma once

#include <stddef.h>
#include <stdint.h>

// Novinky z rodokmenu: rozbor odpovědi vlastního serveru (majnr,
// infra/rodokmen-news) a rozhodnutí, kdy kvůli nim otevřít obrazovku. Nic tu
// nezávisí na Arduinu, takže se to testuje na počítači
// (tools/test_family_news_feed.cpp).
//
// Server posílá pár posledních novinek z obou stromů, od nejnovější, a výročí
// dneška. "seen" je chvíle, kdy novinku server poprve uviděl: podle ní se
// pozná, co je nové, protože napsaná mohla být o hodiny dřív, než se nahrála.

constexpr size_t FAMILY_NEWS_MAX_ITEMS = 24;
constexpr size_t FAMILY_NEWS_MAX_EVENTS = 12;
constexpr size_t FAMILY_NEWS_MAX_TREES = 2;
constexpr size_t FAMILY_NEWS_TITLE_LENGTH = 220;
constexpr size_t FAMILY_NEWS_TEXT_LENGTH = 900;
constexpr size_t FAMILY_NEWS_NAME_LENGTH = 120;
constexpr size_t FAMILY_NEWS_TREE_LENGTH = 32;
// Novinka je "čerstvá" den od chvíle, kdy ji server uviděl. Dokud žádná
// čerstvá není, ukazují se nad seznamem výročí dneška.
constexpr int64_t FAMILY_NEWS_FRESH_SECONDS = 24 * 60 * 60;

struct FamilyNewsItem {
  int64_t at = 0;    // kdy byla napsána (nebo rozšířena)
  int64_t seen = 0;  // kdy se objevila na serveru
  uint8_t tree = 0;  // číslo stromu od jedné
  // Zprávy, které říkají jen, že se nic nenašlo, obrazovku neotevírají.
  bool important = true;
  char title[FAMILY_NEWS_TITLE_LENGTH] = "";
  char text[FAMILY_NEWS_TEXT_LENGTH] = "";
};

struct FamilyNewsEvent {
  uint8_t tree = 0;
  char kind = 'b';      // b narození, c křest, m svatba, d úmrtí
  bool living = false;  // u žijících jen narozeniny, bez roku
  int16_t year = 0;
  int16_t years = 0;
  char name[FAMILY_NEWS_NAME_LENGTH] = "";
};

struct FamilyNewsData {
  int32_t day = 0;  // den, kterému patří výročí, jako 20261223
  uint8_t treeCount = 0;
  char trees[FAMILY_NEWS_MAX_TREES][FAMILY_NEWS_TREE_LENGTH] = {};
  uint8_t itemCount = 0;
  FamilyNewsItem items[FAMILY_NEWS_MAX_ITEMS];
  uint8_t eventCount = 0;
  FamilyNewsEvent events[FAMILY_NEWS_MAX_EVENTS];
};

// false u odpovědi, která není JSON tohoto tvaru; `data` pak nejsou platná.
bool familyNewsParse(const char *text, size_t length, FamilyNewsData &data);

// Je strom vybraný v nastavení? Bit 0 = první strom.
inline bool familyNewsTreeWanted(uint8_t mask, uint8_t tree) {
  return tree >= 1 && tree <= 8 && (mask & (1U << (tree - 1))) != 0;
}

// Kdy přišla nejnovější novinka z vybraných stromů; 0, když žádná není.
int64_t familyNewsNewestSeen(const FamilyNewsData &data, uint8_t treeMask,
                             bool importantOnly);
bool familyNewsHasFresh(const FamilyNewsData &data, uint8_t treeMask,
                        int64_t now);
// Výročí vybraných stromů, která patří dnešku.
size_t familyNewsEventCount(const FamilyNewsData &data, uint8_t treeMask,
                            int32_t today);
// "Svatba před 200 lety (1826): Jan a Eva", "Narozeniny: Petr".
void familyNewsEventText(const FamilyNewsEvent &event, bool english, char *text,
                         size_t capacity);

struct FamilyNewsOpenCheck {
  bool daily = false;            // jednou denně v daný čas, jinak brzy po příchodu
  uint8_t minIntervalHours = 3;  // jen "brzy": nejmenší odstup dvou otevření
  uint16_t dailyMinute = 0;      // jen "denně": minuta dne
  int64_t newestSeen = 0;        // familyNewsNewestSeen()
  int64_t announcedSeen = 0;     // co už bylo ukázané
  int64_t openedAt = 0;          // poslední otevření; 0 = nikdy
  int64_t now = 0;
  uint16_t minuteOfDay = 0;
  bool openedToday = false;
};

// Je co ukázat a uplynul odstup (nebo přišla denní chvíle)?
bool familyNewsShouldOpen(const FamilyNewsOpenCheck &check);
