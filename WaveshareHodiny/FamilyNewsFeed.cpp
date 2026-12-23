#include "FamilyNewsFeed.h"

#include <stdio.h>
#include <string.h>

#include "JsonScan.h"

namespace {

constexpr int64_t MIN_EPOCH = 1500000000;
constexpr int64_t MAX_EPOCH = 4102444800;  // rok 2100

// Unixový čas se čte jako celé číslo: float by ho zaokrouhlil o minuty.
int64_t readInteger(const char *begin, const char *end, const char *key) {
  const JsonValue value = jsonFindMember(begin, end, key);
  if (!value.valid() || value.isString) return 0;
  int64_t result = 0;
  for (const char *cursor = value.begin; cursor < value.end; ++cursor) {
    if (*cursor < '0' || *cursor > '9' || result > MAX_EPOCH) return 0;
    result = result * 10 + (*cursor - '0');
  }
  return result;
}

int64_t readEpoch(const char *begin, const char *end, const char *key) {
  const int64_t value = readInteger(begin, end, key);
  return value >= MIN_EPOCH && value <= MAX_EPOCH ? value : 0;
}

// jsonCopyText řeže po bajtech; rozseknutý znak UTF-8 na konci by LVGL
// nakreslil jako smetí.
void dropPartialCharacter(char *text, size_t capacity) {
  const size_t length = strlen(text);
  if (length + 1 < capacity) return;
  size_t start = length;
  while (start > 0 && (static_cast<uint8_t>(text[start - 1]) & 0xC0) == 0x80)
    --start;
  if (start == 0) return;
  const uint8_t lead = static_cast<uint8_t>(text[start - 1]);
  const size_t expected = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 1;
  if (length - (start - 1) < expected) text[start - 1] = '\0';
}

void readText(const char *begin, const char *end, const char *key, char *target,
              size_t capacity) {
  jsonCopyTextMember(begin, end, key, target, capacity);
  dropPartialCharacter(target, capacity);
}

uint8_t readTree(const char *begin, const char *end, const char *key) {
  const int64_t tree = readInteger(begin, end, key);
  return tree >= 1 && tree <= static_cast<int64_t>(FAMILY_NEWS_MAX_TREES)
             ? static_cast<uint8_t>(tree)
             : 0;
}

}  // namespace

bool familyNewsParse(const char *text, size_t length, FamilyNewsData &data) {
  if (text == nullptr || length == 0) return false;
  const char *begin = jsonSkipWhitespace(text, text + length);
  const char *end = jsonValueEnd(begin, text + length);
  if (end == nullptr || begin >= end || *begin != '{') return false;
  JsonArrayCursor news = jsonOpenArray(jsonFindMember(begin, end, "news"));
  if (!news.valid()) return false;

  data.day = static_cast<int32_t>(readInteger(begin, end, "day"));
  data.treeCount = 0;
  for (auto &name : data.trees) name[0] = '\0';
  JsonArrayCursor trees = jsonOpenArray(jsonFindMember(begin, end, "trees"));
  while (trees.valid() && jsonNextItem(trees)) {
    const uint8_t tree = readTree(trees.itemBegin, trees.itemEnd, "id");
    if (tree == 0) continue;
    readText(trees.itemBegin, trees.itemEnd, "name", data.trees[tree - 1],
             sizeof(data.trees[0]));
    if (tree > data.treeCount) data.treeCount = tree;
  }

  data.itemCount = 0;
  while (data.itemCount < FAMILY_NEWS_MAX_ITEMS && jsonNextItem(news)) {
    FamilyNewsItem &item = data.items[data.itemCount];
    item.tree = readTree(news.itemBegin, news.itemEnd, "tree");
    item.at = readEpoch(news.itemBegin, news.itemEnd, "at");
    item.seen = readEpoch(news.itemBegin, news.itemEnd, "seen");
    item.important = jsonReadBoolMember(news.itemBegin, news.itemEnd, "important");
    readText(news.itemBegin, news.itemEnd, "title", item.title,
             sizeof(item.title));
    readText(news.itemBegin, news.itemEnd, "text", item.text, sizeof(item.text));
    if (item.tree != 0 && item.at != 0 && item.title[0] != '\0')
      ++data.itemCount;
  }

  data.eventCount = 0;
  JsonArrayCursor today = jsonOpenArray(jsonFindMember(begin, end, "today"));
  while (today.valid() && data.eventCount < FAMILY_NEWS_MAX_EVENTS &&
         jsonNextItem(today)) {
    FamilyNewsEvent &event = data.events[data.eventCount];
    char kind[4];
    readText(today.itemBegin, today.itemEnd, "k", kind, sizeof(kind));
    event.kind = kind[0];
    event.tree = readTree(today.itemBegin, today.itemEnd, "tree");
    event.living = jsonReadBoolMember(today.itemBegin, today.itemEnd, "living");
    const int64_t year = readInteger(today.itemBegin, today.itemEnd, "y");
    const int64_t years = readInteger(today.itemBegin, today.itemEnd, "years");
    event.year = year < 3000 ? static_cast<int16_t>(year) : 0;
    event.years = years < 3000 ? static_cast<int16_t>(years) : 0;
    readText(today.itemBegin, today.itemEnd, "name", event.name,
             sizeof(event.name));
    if (event.tree != 0 && event.name[0] != '\0' && kind[1] == '\0' &&
        strchr("bcmd", event.kind) != nullptr && event.kind != '\0' &&
        (event.living || event.years > 0))
      ++data.eventCount;
  }
  return true;
}

int64_t familyNewsNewestSeen(const FamilyNewsData &data, uint8_t treeMask,
                             bool importantOnly) {
  int64_t newest = 0;
  for (uint8_t index = 0; index < data.itemCount; ++index) {
    const FamilyNewsItem &item = data.items[index];
    if (!familyNewsTreeWanted(treeMask, item.tree) ||
        (importantOnly && !item.important))
      continue;
    if (item.seen > newest) newest = item.seen;
  }
  return newest;
}

bool familyNewsHasFresh(const FamilyNewsData &data, uint8_t treeMask,
                        int64_t now) {
  const int64_t newest = familyNewsNewestSeen(data, treeMask, false);
  return newest != 0 && now - newest < FAMILY_NEWS_FRESH_SECONDS;
}

size_t familyNewsEventCount(const FamilyNewsData &data, uint8_t treeMask,
                            int32_t today) {
  // Včerejší výročí z odpovědi stažené před půlnocí už neplatí.
  if (data.day != today) return 0;
  size_t count = 0;
  for (uint8_t index = 0; index < data.eventCount; ++index)
    if (familyNewsTreeWanted(treeMask, data.events[index].tree)) ++count;
  return count;
}

void familyNewsEventText(const FamilyNewsEvent &event, bool english, char *text,
                         size_t capacity) {
  if (event.living) {
    snprintf(text, capacity, "%s: %s", english ? "Birthday" : "Narozeniny",
             event.name);
    return;
  }
  const char *kind = "";
  switch (event.kind) {
    case 'b': kind = english ? "Birth" : "Narození"; break;
    case 'c': kind = english ? "Baptism" : "Křest"; break;
    case 'm': kind = english ? "Wedding" : "Svatba"; break;
    default: kind = english ? "Death" : "Úmrtí"; break;
  }
  if (english)
    snprintf(text, capacity, "%s %d %s ago (%d): %s", kind, event.years,
             event.years == 1 ? "year" : "years", event.year, event.name);
  else
    snprintf(text, capacity, "%s před %d %s (%d): %s", kind, event.years,
             event.years == 1 ? "rokem" : "lety", event.year, event.name);
}

bool familyNewsShouldOpen(const FamilyNewsOpenCheck &check) {
  if (check.newestSeen <= 0 || check.newestSeen <= check.announcedSeen)
    return false;
  if (check.daily)
    return check.minuteOfDay >= check.dailyMinute && !check.openedToday;
  const int64_t elapsed = check.now - check.openedAt;
  // Otevření v budoucnosti znamená, že hodiny měly špatný čas; nepočítá se.
  return check.openedAt <= 0 || elapsed < 0 ||
         elapsed >= static_cast<int64_t>(check.minIntervalHours) * 3600;
}
