#pragma once

#include <Arduino.h>

#include "FamilyNewsFeed.h"

// Novinky z rodokmenu z vlastního serveru (/rodokmen.json). Stahují se ve
// společném pracovníkovi (NetPoll.h) každých deset minut, i když obrazovka není
// vidět: jen tak hodiny poznají, že přišlo něco nového. Po chybě se čeká déle,
// poslední platná data zůstávají.

struct FamilyNewsStatus {
  uint32_t generation = 0;  // roste s každou změnou dat i hlášky
  bool ready = false;       // dorazila aspoň jedna platná odpověď
  char message[64] = "";    // chyba posledního stažení, jinak prázdné
};

void familyNewsServiceBegin();
void familyNewsServicePrepareForFirmwareUpdate();
void familyNewsServiceSetActive(bool enabled, const char *url);
// Obrazovka se otevřela: starší data než dvě minuty se stáhnou znovu.
void familyNewsServiceRefreshIfOld();
void familyNewsServiceStatus(FamilyNewsStatus &status);

// Návštěvník dostane data pod zámkem služby; ukazatele platí jen po dobu
// volání. Vrací false, když data nejsou nebo zámek nebyl volný.
using FamilyNewsVisitor = void (*)(const FamilyNewsData &data, void *context);
bool familyNewsServiceVisit(FamilyNewsVisitor visitor, void *context);
