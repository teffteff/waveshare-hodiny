// Novinky z rodokmenu: rozbor odpovědi serveru, výběr stromů, věty o výročích
// a rozhodnutí, kdy obrazovku otevřít. Jména jsou vymyšlená.
#include <assert.h>
#include <string.h>

#include <memory>
#include <string>

#include "FamilyNewsFeed.h"

namespace {

const std::string FEED = R"({"v":1,"time":1798020000,"day":20261223,
"trees":[{"id":1,"name":"Novákovi"},{"id":2,"name":"Malí"},{"id":7,"name":"Cizí"}],
"news":[
{"tree":1,"at":1798000000,"seen":1798010000,"important":true,"title":"Jan se narodil ve Lhotě","text":"První \"věta\". Druhá."},
{"tree":2,"at":1797900000,"seen":1798015000,"important":false,"title":"Zápis zatím není","text":"Nic."},
{"tree":7,"at":1797900000,"seen":1798019000,"important":true,"title":"Neznámý strom","text":""},
{"tree":2,"at":1797800000,"seen":1797800000,"important":true,"title":"Eva se vdala","text":""},
{"tree":1,"at":1797700000,"seen":1797700000,"important":true,"title":"","text":"bez titulku"}],
"today":[{"k":"b","name":"Petr Živý","living":true,"tree":1},
{"k":"m","y":1826,"years":200,"name":"Jan Novák a Eva Malá","tree":1},
{"k":"d","y":2025,"years":1,"name":"Josef Malý","tree":2},
{"k":"x","y":1900,"years":126,"name":"Neznámý druh","tree":2},
{"k":"d","y":1900,"name":"Bez let","tree":2}]})";

std::unique_ptr<FamilyNewsData> parse(const std::string &text) {
  auto data = std::make_unique<FamilyNewsData>();
  assert(familyNewsParse(text.c_str(), text.size(), *data));
  return data;
}

void testParse() {
  const auto data = parse(FEED);
  assert(data->day == 20261223);
  assert(data->treeCount == 2);
  assert(strcmp(data->trees[0], "Novákovi") == 0);
  assert(strcmp(data->trees[1], "Malí") == 0);
  // Neznámý strom a položka bez titulku se přeskočí.
  assert(data->itemCount == 3);
  assert(data->items[0].at == 1798000000 && data->items[0].seen == 1798010000);
  assert(strcmp(data->items[0].text, "První \"věta\". Druhá.") == 0);
  assert(data->items[0].important && !data->items[1].important);
  assert(strcmp(data->items[2].title, "Eva se vdala") == 0);
  // Neznámý druh výročí a výročí bez let taky.
  assert(data->eventCount == 3);
}

void testBrokenAnswers() {
  auto data = std::make_unique<FamilyNewsData>();
  assert(!familyNewsParse(nullptr, 0, *data));
  for (const char *text : {"", "<html>", "[]", "{}", "{\"news\":1}", "{\"news\":[{\"tree\":1"})
    assert(!familyNewsParse(text, strlen(text), *data));
  // Useknutá odpověď v kterémkoli místě nesmí projít ani číst za konec.
  for (size_t length = 0; length < FEED.size(); ++length) {
    const std::unique_ptr<char[]> copy(new char[length > 0 ? length : 1]);
    memcpy(copy.get(), FEED.data(), length);
    assert(!familyNewsParse(copy.get(), length, *data));
  }
  assert(familyNewsParse("{\"news\":[]}", 11, *data));
  assert(data->itemCount == 0 && data->eventCount == 0 && data->treeCount == 0);
}

void testLimits() {
  std::string text = "{\"news\":[";
  std::string title = "x";
  while (title.size() < FAMILY_NEWS_TITLE_LENGTH + 40) title += "ř";
  for (int index = 0; index < 40; ++index) {
    if (index > 0) text += ",";
    text += "{\"tree\":1,\"at\":1798000000,\"seen\":1798000000,\"important\":true,\"title\":\"" +
            title + "\",\"text\":\"\"}";
  }
  text += "]}";
  const auto data = parse(text);
  assert(data->itemCount == FAMILY_NEWS_MAX_ITEMS);
  // Dlouhý titulek končí celým znakem: x a dvoubajtová ř.
  const char *cut = data->items[0].title;
  assert(strlen(cut) % 2 == 1);
  assert(strlen(cut) >= FAMILY_NEWS_TITLE_LENGTH - 3);
  assert(title.compare(0, strlen(cut), cut) == 0);
}

void testSelection() {
  const auto data = parse(FEED);
  assert(familyNewsNewestSeen(*data, 3, true) == 1798010000);
  assert(familyNewsNewestSeen(*data, 3, false) == 1798015000);
  assert(familyNewsNewestSeen(*data, 2, true) == 1797800000);
  assert(familyNewsNewestSeen(*data, 0, false) == 0);
  assert(familyNewsHasFresh(*data, 1, 1798010000 + FAMILY_NEWS_FRESH_SECONDS - 1));
  assert(!familyNewsHasFresh(*data, 1, 1798010000 + FAMILY_NEWS_FRESH_SECONDS));
  assert(familyNewsEventCount(*data, 3, 20261223) == 3);
  assert(familyNewsEventCount(*data, 2, 20261223) == 1);
  assert(familyNewsEventCount(*data, 3, 20261224) == 0);
}

void testEventTexts() {
  const auto data = parse(FEED);
  char text[FAMILY_NEWS_NAME_LENGTH + 48];
  familyNewsEventText(data->events[0], false, text, sizeof(text));
  assert(strcmp(text, "Narozeniny: Petr Živý") == 0);
  familyNewsEventText(data->events[1], false, text, sizeof(text));
  assert(strcmp(text, "Svatba před 200 lety (1826): Jan Novák a Eva Malá") == 0);
  familyNewsEventText(data->events[2], false, text, sizeof(text));
  assert(strcmp(text, "Úmrtí před 1 rokem (2025): Josef Malý") == 0);
  familyNewsEventText(data->events[1], true, text, sizeof(text));
  assert(strcmp(text, "Wedding 200 years ago (1826): Jan Novák a Eva Malá") == 0);
}

void testShouldOpen() {
  FamilyNewsOpenCheck check;
  check.now = 1798020000;
  assert(!familyNewsShouldOpen(check));  // žádné novinky
  check.newestSeen = 1798010000;
  check.announcedSeen = 1798010000;
  assert(!familyNewsShouldOpen(check));  // už ukázané
  check.announcedSeen = 1798000000;
  assert(familyNewsShouldOpen(check));  // nikdy neotevřeno
  check.openedAt = check.now - 3 * 3600 + 1;
  assert(!familyNewsShouldOpen(check));
  check.openedAt = check.now - 3 * 3600;
  assert(familyNewsShouldOpen(check));
  check.openedAt = check.now + 500;  // špatný čas při minulém otevření
  assert(familyNewsShouldOpen(check));
  check.openedAt = check.now;
  check.minIntervalHours = 0;
  assert(familyNewsShouldOpen(check));

  check.daily = true;
  check.dailyMinute = 18 * 60;
  check.minuteOfDay = 18 * 60 - 1;
  assert(!familyNewsShouldOpen(check));
  check.minuteOfDay = 18 * 60;
  assert(familyNewsShouldOpen(check));
  check.openedToday = true;
  assert(!familyNewsShouldOpen(check));
}

}  // namespace

int main() {
  testParse();
  testBrokenAnswers();
  testLimits();
  testSelection();
  testEventTexts();
  testShouldOpen();
  return 0;
}
