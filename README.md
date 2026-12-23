# Waveshare Hodiny

🇬🇧 **[English documentation](README.en.md)**

Český informační dashboard pro kulatý dotykový displej
[Waveshare ESP32-S3-Touch-LCD-2.1](https://www.waveshare.com/esp32-s3-touch-lcd-2.1.htm)
s rozlišením 480 × 480 px. Zobrazuje čas, datum, počasí, teploty, další
měřené hodnoty a srážkový radar ČHMÚ. Jako zdroj hodnot lze použít Open-Meteo
bez účtu, volitelně doplněné vlastními čidly TMEP.cz, nebo Home Assistant.
Vzhled, zdroje dat, poloha, radar, jas, animace i aktualizace se nastavují
z webového rozhraní bez úpravy zdrojového kódu.

<p align="center">
  <a href="https://teffteff.github.io/waveshare-hodiny/">
    <img src="https://img.shields.io/badge/Nainstalovat_firmware_z_prohl%C3%AD%C5%BEe%C4%8De-00BBD4?style=for-the-badge&amp;logo=googlechrome&amp;logoColor=white" alt="Nainstalovat firmware z prohlížeče" height="46">
  </a>
</p>

<p align="center">
  <strong>Jednoduchá instalace přes USB bez stahování souborů.</strong><br>
  Otevřete instalační stránku v desktopovém Chromu nebo Edge, připojte displej a pokračujte podle průvodce.
</p>

---

<p align="center">
  <img src="screenshots/dashboard.png" alt="Hlavní obrazovka Waveshare Hodiny v denním režimu" width="46%">
  <img src="screenshots/dashboard-analog.png" alt="Analogový ciferník Waveshare Hodiny v denním režimu" width="46%">
</p>

<p align="center">
  <img src="screenshots/dashboard-values.png" alt="Ciferník HODNOTY s mřížkou osmi hodnot a devátou pod ní" width="30%">
  <img src="screenshots/dashboard-night.png" alt="Hlavní obrazovka Waveshare Hodiny v červeném nočním režimu" width="30%">
  <img src="screenshots/dashboard-analog-night.png" alt="Analogový ciferník Waveshare Hodiny v červeném nočním režimu" width="30%">
</p>

<p align="center">
  <img src="screenshots/dashboard-radar.png" alt="Meteoradar ČHMÚ na displeji Waveshare Hodiny" width="30%">
</p>

V denním režimu mají jednotlivé hodnoty vlastní barvy. Volitelný červený
noční vzhled sjednotí dashboard i meteoradar do odstínů červené a sníží jas,
aby displej v noci nerušil. Vedle klasického digitálního rozložení lze zvolit
také analogový ciferník s vlastním barevným tónem a volitelnými akcenty na
pozicích 12, 3, 6 a 9 hodin, nebo ciferník HODNOTY: malý čas a datum nahoře
a pod nimi mřížka až osmi nezávislých hodnot s devátou na středu pod nimi.

## Co firmware umí

- digitální hodiny s fonty Barlow, Liberation Sans, LCD DSEG nebo Doto,
  analogový ciferník s nastavitelným tónem a volitelnými hlavními akcenty,
  nebo ciferník HODNOTY s mřížkou až osmi hodnot a devátou pod nimi,
- české nebo anglické datum v několika formátech a volitelný vteřinový prstenec,
- jmeniny pro dnešní den pod datem, počítané přímo na zařízení bez sítě,
- synchronizaci času přes NTP a české časové pásmo včetně letního času,
- dvě univerzální horní hodnoty s vlastním názvem, jednotkou, přesností,
  ikonou a plynulou barevnou škálou,
- animované i statické ikony počasí založené na Meteocons,
- srážkový radar ČHMÚ s mapou České republiky, městy a 1 až 15 snímky,
- druhý zdroj srážek RainViewer s obrysy evropských států a městy, takže radar
  funguje i mimo Českou republiku,
- volitelnou stupnici intenzity srážek v dBZ a mm/h podle zvoleného zdroje,
- rozsahy 25, 50, 100 a 200 km nebo celou ČR ovládané přetažením prstu,
- červenou noční paletu radaru se zachováním rozlišení intenzity srážek,
- volitelné automatické střídání hodin, radaru, zpráv, předpovědi, letadel,
  agendy, rozvrhu, družic, dopravy a rodokmenu se samostatnou dobou zobrazení a vlastním pořadím
  obrazovek,
- obrazovku se zprávami z libovolného kanálu RSS nebo Atom,
- obrazovku s agendou z Google Kalendáře, sloučenou z několika kalendářů
  a obarvenou podle toho, ze kterého z nich událost je,
- obrazovku s rozvrhem, obědy ze školní jídelny a školky a domácími úkoly ze
  Školy OnLine přes vlastní server,
- výchozí obrazovku po startu, přepnutí obrazovky z webu či Home Assistantu
  a plán obrazovek podle času nebo Slunce (třeba družice od soumraku),
  se suplováním, odpadlými hodinami a zvýrazněnou právě probíhající hodinou,
- volitelné přepnutí na meteoradar, když se do nastaveného času blíží déšť:
  předpověď na hodinu dopředu počítá ČHMÚ a vozí ji vlastní server, hodiny
  z ní podle vlastního prahu rozhodnou samy a napíšou na radar, za jak dlouho
  déšť dorazí (jen v Česku),
- upozornění na telefon přes ntfy: déšť nejpozději za nastavený čas,
  neobvyklá letadla — vojenská, vzácné typy, kroužící vrtulníky a nízké
  přelety předpovězené z polohy, kurzu a rychlosti — a výstrahy ČHMÚ; hlídá
  vlastní server, takže chodí i s vypnutými hodinami, nastavení je jedno pro
  celou domácnost a mění se na webu serveru, hodiny ho jen ukazují,
- výstrahy ČHMÚ pro obec s rozšířenou působností, ve které hodiny stojí:
  barevný řádek s nejvážnější výstrahou nad rozsahem meteoradaru a u oranžové
  či červené jednou přepnutí na radar; dvoumegabajtový CAP soubor ČHMÚ čte
  vlastní server a hodinám posílá jen jejich výstrahy (jen v Česku),
- obrazovku předpovědi z Open-Meteo: graf příštích 24 hodin s teplotou,
  srážkami a větrem, tažením týden dopředu s kvalitou ovzduší a pylem a na
  druhou stranu naměřených posledních 24 hodin z vlastního serveru,
- radar letadel z veřejného API adsb.fi: mapa okolí s letadly obarvenými podle
  výšky a s ikonou podle typu (dopravní, širokotrupé, čtyřmotorové, regionální,
  business jet, turbovrtulové, malá, vrtulník, kluzák, balon, dron; podle
  MeteoPlaneRadar a schématu ADS-B Radar), dosahy 10 až 100 km, filtr výšky, upozornění na nouzový squawk,
  hlídaný let a detail letadla i s trasou letu z adsb.lol,
- realtime blesky ze sítě Blitzortung (LightningMaps.org) přes vlastní server:
  údery na meteoradaru obarvené podle stáří a výstraha na ciferníku, když
  blýská v nastaveném okruhu kolem polohy, volitelně i s přepnutím na radar
  (nastavuje se na serveru); po každém automatickém přepnutí na radar (déšť,
  výstraha, blesky) se hodiny vrátí na předchozí obrazovku, až v okolí
  přestane pršet,
- obrazovku s družicemi nad hodinami: obloha jako kruh se zenitem uprostřed,
  ISS, jasné, meteorologické, navigační, radioamatérské družice i Starlink
  s dráhou na dvě minuty dopředu, vyznačením, co jde právě vidět okem,
  a časem příštího přeletu ISS nebo domácí družice SATGUS; dráhy počítá
  vlastní server z dat CelesTrak,
- obrazovku Doprava: cesty do Prahy a do Benešova a D1 oběma směry obarvené
  podle provozu, doba jízdy tam i zpět s tím, kudy jet, výstrahy a odjezdy
  z vlastního serveru,
- obrazovku Rodokmen: novinky z rodinných stromů a dnešní výročí v rodině
  z vlastního serveru; když přijde něco nového, na chvíli se otevře sama
  (hned, nebo jednou denně v daný čas), zavře ji tlačítko OK a hodiny se vrátí
  na předchozí obrazovku,
- noční oblohu na druhé stránce družic (tažením prstu): planety, Měsíc s fází
  a dráhou celého jeho přechodu oblohou až k západu (v noci po východu Slunce tlumeně), ve dne celou dráhu
  Slunce od východu do západu, jasné hvězdy, obrazce souhvězdí se jmény, ekliptiku a kolem
  maxima roje jeho radiant ve stejném kruhu; klepnutím na planetu nebo
  hvězdu se ukáže detail. Nahoře kdy je astronomická tma (ve dne místo ní
  východ a západ Slunce) a kdy je nahoře Měsíc, index Kp jen když se blíží prahu upozornění na polární záři, dole
  nejbližší úkazy — roje, přiblížení Měsíce a planet, opozice a zatmění
  viditelná z místa hodin (zatmění měsíc předem, velké tři měsíce); počítá je
  týž server jako dráhy,
- obrazovku se Sluncem a Měsícem: východ a západ obou, občanské svítání
  a soumrak, délka dne, fáze a osvětlení Měsíce a data příštího úplňku a novu,
  počítané přímo na zařízení; když Měsíc vyšel a je nahoře, ukazuje místo
  ranního západu ten, kterým zapadne (případně „západ zítra“),
- dvě další měřené veličiny, například CO₂, VOC, vlhkost, tlak nebo baterii,
- devět nezávislých hodnot ciferníku HODNOTY, každou s vlastním názvem,
  entitou Home Assistantu, jednotkou, přesností a barevnou škálou,
- prázdnou baterii vedle názvu hodnoty, když baterie jejího čidla klesne
  pod 10 %, a pomlčky místo hodnoty, když je vybitá,
- vlastní čidla TMEP.cz jako volitelný doplněk hodnot Open-Meteo,
- vlastní jednotky, počet desetinných míst a plynulé barevné škály,
- denní a noční jas s ručním přepínáním nebo automatikou podle východu a západu
  Slunce spočítaného na zařízení pro zvolené město (se zdrojem Open-Meteo, přepne
  na minutu přesně i bez sítě) či podle entity slunce z Home Assistantu,
- tři efekty vteřin: klasické tečky, plynulou čáru a kometu,
- webovou konfiguraci s volitelným heslem, export a import zálohy a bezpečný restart,
- samostatnou živou diagnostiku hardwaru, paměti, sítě, Home Assistantu a radaru,
- prvotní nastavení Wi-Fi přes Improv Serial,
- A/B OTA aktualizace se zachováním Wi-Fi a konfigurace,
- ovládací API pro Home Assistant chráněné náhodným secretem,
- základní nastavení také přímo na dotykovém displeji.

## Potřebný hardware

Firmware je určený výhradně pro **Waveshare ESP32-S3-Touch-LCD-2.1** s
480 × 480 px displejem a 16MiB flash. Konfigurace pinů, displeje ST7701,
dotyku CST820, PSRAM a partition table odpovídá této konkrétní desce.

Desku můžete zakoupit u českých prodejců:

<p align="center">
  <a href="https://pajenicko.cz/waveshare-esp32-s3-touch-lcd-2.1-s-kulatym-ips-lcd-dotykovym-displejem"><img src="docs/assets/retailers/pajenicko.png" alt="Koupit podporovanou desku na Pájeníčko.cz" height="60"></a>&nbsp;&nbsp;&nbsp;&nbsp;
  <a href="https://www.laskakit.cz/waveshare-esp32-s3-round-2-1--480--480-ips-touch-wifi-modul/"><img src="docs/assets/retailers/laskakit.png" alt="Koupit podporovanou desku na LaskaKit" height="60"></a>
</p>

Nepoužívejte tento binární obraz na jiném modelu jen proto, že také obsahuje
ESP32-S3. Odlišný pinout nebo flash layout může zabránit startu zařízení.

## Instalace pro běžného uživatele

### Instalace z prohlížeče

Veřejná [instalační stránka na GitHub Pages](https://teffteff.github.io/waveshare-hodiny/)
umožňuje nahrát stabilní release přímo z desktopového Chromu nebo Edge přes
USB. Instalační tlačítko se zpřístupní, jakmile je na GitHubu dostupný veřejný
stabilní release se zkontrolovaným čtyřdílným factory balíčkem.

Do té doby lze použít release balíček s manifestem v
[ESP Web Tools](https://web.esphome.io/) nebo firmware sestavit ze zdrojů
podle kapitoly [Sestavení ze zdrojů](#sestavení-ze-zdrojů). Factory instalace
vyžaduje všechny části a přesné offsety uvedené v release `manifest.json`;
samostatný aplikační `.ota.bin` není factory obraz.

### Nastavení Wi-Fi

Veřejný release neobsahuje přednastavené Wi-Fi údaje. Síť lze při instalaci
nastavit přes Improv Serial z kteréhokoliv USB-C konektoru. Pokud se tento krok
přeskočí nebo se uloženou síť nepodaří při startu připojit, hodiny zobrazí QR
kód a spustí vlastní zabezpečenou Wi-Fi s captive portálem. V telefonu stačí
QR kód naskenovat, vybrat nalezenou 2,4GHz síť a zadat její heslo.

Nové údaje se nejprve uloží jako čekající a hodiny se restartují. Teprve po
úspěšném připojení při dalším startu nahradí poslední ověřenou Wi-Fi. Při
neúspěchu se znovu otevře onboarding a původní funkční údaje zůstanou
zachované.

Dokud je portál otevřený a není k němu připojený žádný telefon, hodiny jednou
za minutu zkusí uložené sítě, střídavě novou a předchozí. Router, který po
výpadku proudu naběhne pomaleji než hodiny, je tak v onboardingu nezasekne.
Připojí-li se dřív předchozí síť, neověřené nové údaje se zahodí.

Deska má USB–UART konektor přes CH343P a nativní USB konektor ESP32-S3.
Produkční firmware obsluhuje Improv Serial na obou konektorech.

## První spuštění

1. Nainstaluj firmware a nastav Wi-Fi přes Improv Serial, nebo tento krok
   přeskoč a použij QR onboarding přímo na displeji hodin.
2. Počkej na připojení; na displeji se zobrazí IP adresa a stavové ikony.
3. Otevři `http://waveshare-hodiny.local/`. Pokud mDNS v síti nefunguje,
   použij IP adresu z nastavení na displeji. Máš-li v jedné síti víc hodin,
   dej každým vlastní název v záložce **Systém → Název zařízení v síti**;
   hodiny pak najdeš na `http://<název>.local/`.
4. V záložce **Obecné** vyber Open-Meteo s TMEP.cz nebo Home Assistant
   a vyhledej město. Poloha je společná pro počasí Open-Meteo i meteoradar.
5. Při použití Home Assistantu zadej jeho adresu a long-lived access token a
   tlačítkem **Otestovat připojení** ověř spojení.
6. Uprav vzhled, radar a jas a zvol **Uložit změny**.

Nová konfigurace používá Open-Meteo, polohu Ondřejov (Praha-východ) a pohled meteoradaru na celou
Českou republiku. Home Assistant není pro základní provoz povinný.

## Zdroje dat

### Open-Meteo

Open-Meteo je výchozí zdroj a nevyžaduje účet ani token. Poskytuje aktuální
počasí a čtyři konfigurovatelné hodnoty. Vybrané město a jeho GPS souřadnice
současně určují střed lokálních pohledů meteoradaru ČHMÚ. U každé ze čtyř
pozic lze samostatně nastavit 0 až 2 desetinná místa; stejné nastavení platí
i při výběru hodnoty TMEP.cz.

Místo vyhledaného města jde v sekci **Poloha zařízení** zadat **Přesné
souřadnice**, třeba domu. Pole vezme desetinné stupně (i s desetinnou čárkou),
tvar `49°54'14.2"N 14°46'15.8"E` se světovými stranami v libovolném pořadí
i celý odkaz z Map Google nebo Mapy.cz. Název v poli **Město** pak slouží jen
jako popisek; jeho přepsání souřadnice smaže, takže popisek se mění dřív než
souřadnice. Na přesném místě záleží hlavně u upozornění na nízký přelet
a u středu obrazovky letadel.

### TMEP.cz jako doplněk Open-Meteo

K režimu Open-Meteo lze přidat vlastní čidla z TMEP.cz. Vlož celou URL ze sekce
**Rozšířený JSON – se všemi čidly**, zvol **Ověřit a načíst čidla** a hodnoty až
32 čidel se přidají přímo do stejných čtyř výběrů pod skupinu TMEP.cz. Firmware
používá jednotku vrácenou exportem, takže podporuje i vlastní veličiny.

Je-li vybraná alespoň jedna hodnota TMEP, celý export se načítá jedním HTTPS
požadavkem každou minutu. Bez vybrané hodnoty se katalog načte jednou po startu
a dál se pravidelně neobnovuje. Otevření webové konfigurace nejprve zobrazí
uložený katalog a nejvýše jednou za načtení stránky jej aktualizuje přímo
z TMEP.cz. Open-Meteo se nezávisle obnovuje jednou za 10 minut.

Firmware si z vložené URL bezpečně vybere ID a exportní klíč a požadavek vždy
skládá s `extended=1&all=1`. Citlivé údaje zůstávají uložené v zařízení a API
ani záloha je nevracejí. Volbou **Odebrat TMEP.cz** se smaže URL, katalog,
diagnostický stav i přiřazení TMEP; dotčené pozice se vrátí na výchozí hodnoty
Open-Meteo.

Příklad exportní URL:
`https://tmep.cz/vystup-json.php?id=11746&export_key=XXXXXXXXsd&extended=1&all=1`

### Home Assistant

Firmware čte entity přes REST API Home Assistantu. Nepotřebuje MQTT ani
vlastní integraci.

Všechny entity se jednou za minutu načtou jediným dotazem na šablonu
(`POST /api/template`). Home Assistant ale šablony dovolí jen tokenu
administrátora; s tokenem běžného uživatele odpoví 401 a hodiny pak čtou
entity po jedné (`GET /api/states/<entita>`, až desítky dotazů za minutu)
a šablonu zkusí znovu za hodinu nebo po změně adresy či tokenu. Hodiny
fungují s oběma tokeny, s administrátorským jen méně zatěžují síť i HA.
Nabídka entit ve webovém nastavení šablonu potřebuje vždy.

### Vytvoření tokenu

V Home Assistantu otevři svůj uživatelský profil, sekci **Long-lived access
tokens**, vytvoř nový token pro hodiny a vlož jej do webové konfigurace.
Použij účet pouze s oprávněními, která zařízení skutečně potřebuje.

Token se po uložení už do webové stránky neposílá a nelze jej z ní přečíst;
lze jej pouze nahradit. Při testu se uložený token znovu použije jen pro přesně
stejnou uloženou adresu Home Assistantu. Pokud adresu změníš, musíš zadat také
nový token.

Firmware podporuje lokální HTTP i HTTPS servery s vlastním nebo neplatným
certifikátem. U HTTPS spojení s Home Assistantem proto v současnosti neověřuje
certifikát serveru. Tato volba usnadňuje domácí instalace, ale nechrání token
před aktivním útočníkem v síti. Používej firmware pouze v důvěryhodné LAN.

### Doporučené entity

| Údaj | Příklad entity | Poznámka |
| --- | --- | --- |
| Počasí | `weather.domov` | Textový stav HA nebo podporovaný číselný kód |
| Slunce | `sun.sun` | Řídí automatický denní/noční režim |
| Hodnota vlevo | `sensor.venkovni_teplota` | Teplota, CO₂, PM, tlak nebo jiný číselný senzor |
| Hodnota vpravo | `sensor.obyvak_co2` | Teplota, CO₂, PM, tlak nebo jiný číselný senzor |
| Hodnota A/B | `sensor.obyvak_co2` | CO₂, VOC, PM, vlhkost, tlak a další |

ID entit se zadávají ručně. Nedostupná nebo neplatná hodnota se na displeji
zobrazí jako `--`.

## Webová konfigurace

<p align="center">
  <img src="screenshots/web-configuration.png" alt="Webová konfigurace Home Assistantu a entit" width="920">
</p>

Web umožňuje nastavit:

- jazyk zařízení; dokud není uložená volba, displej používá češtinu a při
  prvním otevření webu se uloží čeština pro prohlížeče `cs`/`sk`, jinak
  angličtina; další návštěvy už respektují uložené nastavení zařízení a jazyk
  lze kdykoli přepnout vlajkami v pevném horním pruhu webu,
- zdroj dat Open-Meteo nebo Home Assistant a společnou polohu zařízení,
- Home Assistant URL, token, entitu počasí a entitu slunce,
- levou a pravou horní hodnotu včetně typu, názvu, jednotky, přesnosti, ikony
  a barevné škály,
- styl animovaných ikon `Monochrome`, `Flat` nebo `Line`,
- meteoradar ČHMÚ s obrysem ČR, městy, pohledy 25, 50, 100, 200 km nebo celá ČR a volbou 1 až 15 snímků,
- radar letadel z adsb.fi: dosah 10 až 100 km, interval dotazů, azimut nahoře
  na displeji, filtr výšky, hlídaný let, upozornění na nouzový squawk
  a jednotky detailu,
- měřené hodnoty A a B, jednotky, přesnost a barevné škály,
- devět hodnot ciferníku HODNOTY, každou zvlášť zapínatelnou, s vlastní entitou,
  názvem, jednotkou, přesností a barevnou škálou; sekce se zobrazí jen se
  zdrojem dat Home Assistant, protože sloty čtou entity,
- volitelnou entitu baterie ke každé hodnotě; pod 10 % se vedle názvu ukáže
  prázdná baterie,
- pořadí devíti hodnot přetažením za úchyt v záhlaví nebo tlačítky ↑ a ↓;
  pořadí odpovídá mřížce na displeji a stěhuje se celé nastavení slotu
  včetně barevné škály,
- výběr entit Home Assistantu ve všech políčkách s ID entity; šipka v poli
  rozbalí seznam, psaní ho filtruje bez ohledu na diakritiku a ručně zadané ID
  zůstává platné. Seznam si vyžádá firmware přes `/api/template` při prvním
  otevření nabídky, tlačítko Načíst entity ho jen obnoví,
- barvu hodin, data a obou částí vteřinového efektu,
- denní/noční jas, ruční nebo automatický režim a automatické střídání hodin s radarem,
- pořadí obrazovek v záložce **Obrazovky**: přetažením nebo šipkami,
- automatické OTA aktualizace a režim webového serveru,
- volitelné heslo webového nastavení,
- zálohu celého nastavení do souboru i sdílení mezi hodinami přes vlastní server, restart, ovládání podsvícení a živou diagnostiku.

### Meteoradar ČHMÚ

Radar používá výhradně otevřená data radarového kompozitu MAX_Z Českého
hydrometeorologického ústavu. Nabízí pohledy 25, 50, 100 a 200 km kolem
uložené GPS polohy a přehled celé České republiky. Mapový podklad obsahuje
obrys státu a města přizpůsobená jednotlivým rozsahům.

### Zdroj srážkových dat

Radar má dva zdroje a přepínají se v nastavení webu.

Kompozice **ČHMÚ** je nad Českem ostřejší a zůstává výchozí, ale za hranicemi
nemá co ukázat. Proto je dostupná pouze pro polohy, které vyhledávání
Open-Meteo označí kódem země `CZ`. U lokality mimo Českou republiku firmware
radar ČHMÚ nespouští, nestahuje jeho data na pozadí, nereaguje na radarová
gesta a automatické střídání obrazovek vypne. Počasí Open-Meteo i Home
Assistant zůstávají bez tohoto omezení.

**RainViewer** pokrývá Evropu i svět, je zdarma a nepotřebuje klíč, jen je
hrubší. Po jeho zapnutí je radar dostupný i mimo ČR a mapový podklad se
přepne na obrysy evropských států a evropská města; česká města si přitom
ponechají zkratky, na které jsi zvyklý. RainViewer servíruje dlaždice Web
Mercatoru a jeho přiblížení jde po mocninách dvou, takže vyjde nejbližší
dostupný rozsah, a ne přesně číslo z nastavení; popisek nahoře proto ukazuje
poloměr, který opravdu vyšel. Dlaždice se necachují, takže změna rozsahu
znamená stažení animace znovu. Pravidelná obnova po pěti minutách ale stáhne
jen snímky, které hodiny ještě nemají (RainViewer vydává jeden za deset minut),
a animaci o ně posune stejně jako u ČHMÚ.

Automatické střídání s radarem zůstává se zapnutým RainViewerem dostupné
i v cizině - vypíná ho až nedostupný radar, ne samotná zahraniční poloha.
Rozsah **celá ČR** je ale výjimka: má pevný střed uprostřed Česka, takže by
mimo republiku ukazoval cizí zemi. U zahraniční polohy proto z nabídky mizí
(v nastavení i na řadě teček pod mapou) a řada rozsahů končí u 200 km, které
se počítají z uložené polohy. Uložený rozsah "celá ČR" se při změně polohy do
ciziny sám změní na 200 km.

### Vrstvy na mapě

Záložka Meteoradar má tři vypínače vrstev: **Srážky**, **Blesky** a
**Stupnice intenzity**. Bez srážek hodiny radar vůbec nestahují a obrazovka
ukazuje jen podkladovou mapu, případně s údery blesků; stupnice se pak
nekreslí, protože nemá co vysvětlovat. Vypínač blesků na mapě jde přepnout jen
se zapnutými blesky v sekci Blesky pod ním.

### Stupnice intenzity

Volitelná stupnice u levého okraje ukazuje šest odstínů s odrazivostí v dBZ a
odpovídajícími srážkami v mm/h; převod je Marshallův-Palmerův vztah
(Z = 200 R^1,6). Paleta i popisky se mění se zvoleným zdrojem, protože stejná
žlutá znamená na jedné stupnici 40 dBZ a na druhé 35; kterou právě čteš, říkají
její vlastní čísla. Zabírá kus mapy, takže ji lze vypnout; místo se pak vrátí
popiskům měst.

### Rozvržení radarové obrazovky

Obrazovka má nad mapou i pod ní pevné pásy, aby stejná informace byla vždy na
stejném řádku:

1. **ukazatel obrazovek** úplně nahoře (společný všem obrazovkám, viz níže),
2. **čas a venkovní teplota** — jde se tak na radar podívat, aniž by ses musel
   přepínat zpátky na hodiny,
3. **řada teček snímků**, jedna na snímek animace,
4. **čas snímku** — nejaktuálnější snímek se jmenuje `NYNÍ` a je v denním
   režimu jasně zelený, starší nesou svoje stáří ve tvaru `-25 min 14:10`,
5. dole **rozsah** (`50 km`, nebo `CELÁ ČR`) a pod ním **řada teček rozsahů**.
   Zdroj dat se na obrazovce nejmenuje — ani u rozsahu, ani v hlavičce
   stupnice. Vybírá se v nastavení a mění se nanejvýš jednou za život hodin,
   takže by na každém snímku jen ubíral místo; ověřit ho jde na záložce
   Meteoradar i na stránce diagnostiky.

Řádek s časem a teplotou se dá v nastavení vypnout. Teplotu bere firmware ze
zdroje, který má nastavený: u Open-Meteo z předpovědi pro uložené město, u Home
Assistantu z entity, kterou vybereš v poli **Entita venkovní teploty** na
záložce Meteoradar. Bez vyplněné entity zůstane v řádku jen čas. Teplota se
zaokrouhluje na celé stupně — desetina je u venkovní teploty šum a dva znaky
navíc rozhodují o tom, jestli se řádek do kruhu vejde.

Dokud není připravený ani jeden snímek, zůstane uprostřed prázdné obrazovky
hláška o stavu stahování a ostatní popisky se schovají.

Počet snímků lze nastavit od 1 do 15. Jeden snímek znamená statický radar;
vyšší počet vytvoří animaci od nejstaršího snímku k nejnovějšímu. Po posledním
snímku následuje nastavitelná pauza 0 až 30 sekund; výchozí hodnota je 5 sekund.
Rozsvícená tečka ukazuje, kde v animaci právě jsi, a během kompletní přípravy
prázdné cache je červená. Nová data se kontrolují v pevných pětiminutových
slotech přibližně minutu po čase publikace ČHMÚ.

Snímky jedné obnovy chodí po **jednom spojení**. Dřív si každý platil vlastní
TLS handshake, což je na ESP32 zhruba vteřina; u šesti snímků to byla polovina
čekání na první obrázek. Studený start radaru se tím zkrátil ze 16 až 17 sekund
na 10 až 11. Dlaždice RainVieweru to takhle dělaly odjakživa, ČHMÚ se to jen
naučilo později.

Jména snímků si hodiny **dopočítají z vlastního času**, protože ČHMÚ je
pojmenovává slotem v UTC (`pacz2gmaps3.z_max3d.20260909.1740.0.png`). Dřív se
kvůli nim stahoval výpis adresáře, jenže ten má přes 300 kB — server v něm drží
týden snímků po pěti minutách — a hodiny z něj potřebovaly jediný údaj: kde
seznam končí. Ze sítě proto zbyl jediný dotaz metodou HEAD, jestli je nejnovější
slot už publikovaný; když ještě ne, ustoupí se až o čtyři sloty zpět. Za obnovu
to ušetří těch 300 kB a hlavně čas, po který stahování drželo zámek sítě
ostatním obrazovkám.

### Ukazatel obrazovek

Nahoře na **každé** obrazovce je řada teček, jedna na obrazovku zapojenou do
střídání, ve stejném pořadí, jaké je nastavené v záložce Obrazovky. Plná tečka
je ta, na kterou se právě
díváš. Vypnutá obrazovka svoji tečku nemá, takže řada vždycky odpovídá tomu,
kam se dá gestem přepnout. Při jediné dostupné obrazovce se ukazatel nekreslí,
protože jedna tečka o ničem nevypovídá; v nastavení a při aktualizaci firmwaru
je také skrytý.

Při červeném nočním vzhledu se mapový podklad, města, poloha, čas i jednotlivé
stupně odrazivosti převedou do odstínů červené. Jas jednotlivých stupňů dál
vyjadřuje intenzitu srážek a nejslabší odrazy mají zachované čitelné minimum.
Čas nejaktuálnějšího snímku má stejnou červenou jako ostatní text. Převod
probíhá z připravené cache, takže přepnutí vzhledu nevyvolá nové stahování ani
přípravu animace.

Tlačítka rozsahů na webu mění právě zobrazený pohled okamžitě. Modrá označuje
aktuální rozsah na hodinách a žlutá uložený výchozí rozsah. Do trvalé
konfigurace se změna zapíše až tlačítkem **Uložit změny**. Rozsah zvolený
dotykem na displeji zůstává pouze do restartu; po něm se obnoví hodnota
naposledy uložená přes web.

Automatické střídání je ve výchozím stavu vypnuté. Každá obrazovka se do něj
zapojuje přepínačem ve své záložce, kde má i vlastní dobu zobrazení; společnou
dobu zobrazení hodin nastavíš v záložce **Obrazovky**. Do střídání se zapojí jen
ty obrazovky, které jsou zapnuté, a ručně otevřená obrazovka zůstane až do dalšího
gesta. Nastavený čas radaru je minimální: rozběhnutý animační cyklus se vždy
dokončí včetně závěrečné pauzy, takže přechod zpět na hodiny nepřeruší animaci
uprostřed. Po restartu
se příprava cache spustí na pozadí až po připojení Wi-Fi a synchronizaci času.
První automatický přechod na radar počká na kompletní animaci; další přechody
ji proto zobrazí okamžitě od nejstaršího snímku. Je-li automatické střídání
vypnuté, firmware radar na pozadí nestahuje a načítání začne až při ručním
otevření.

### Jmeniny

Pod datem se u českého jazyka ukazují jmeniny pro dnešní den, například
`ADAM, EVA`. Tabulka je součástí firmwaru, takže se nikam nechodí pro data:
jmeniny fungují i bez sítě a bez Home Assistanta. Kreslí se na všech třech
cifernících — digitálním, analogovém i HODNOTY.

Jména jsou psaná velkými písmeny, protože font `clock_czech` obsahuje z české
diakritiky jen velké znaky. Dny bez jmenin (1. ledna, 24. prosince a několik
dalších) zůstanou prázdné. Anglické datum jmeniny neukazuje, protože jde
o český zvyk, a se skrytým datem mizí i ony — samotné jméno bez data by na
ciferníku viselo bez souvislosti.

### Zprávy z RSS

Samostatná obrazovka umí zobrazit poslední zprávy z libovolného kanálu RSS 2.0
nebo Atom. Adresu kanálu zadáš v záložce **Zprávy** webového nastavení,
například `https://www.irozhlas.cz/rss/irozhlas`. Tlačítko **Vyzkoušet kanál**
adresu stáhne ještě před uložením a rovnou ukáže, jak budou zprávy vypadat na
displeji. Certifikát serveru se ověřuje proti kořenům Mozilly zabudovaným ve
firmwaru, takže funguje libovolná adresa `https://`.

Nahoře je čas a venkovní teplota, stejně jako na předpovědi a v agendě — celý
displej totiž zabírá seznam zpráv a ciferník pod ním vidět není. Seznam stojí
na středu obrazovky; jen když by při plném počtu sahal až pod hlavičku, posune
se o pár pixelů dolů.

Zobrazit lze 3 až 6 zpráv; výchozí je 5. U tří až pěti zpráv má titulek tři
řádky, což u běžné české zpravodajské věty stačí na celý titulek. Šestá zpráva
se vejde jen za cenu dvou řádků na titulek, takže se delší titulky utnou třemi
tečkami. Vlevo od titulku je čas
vydání převedený do místního času; kanál bez data se zobrazí bez času a řadí
se za zprávy s datem. Zprávy se řadí od nejnovější, kromě kanálu, který
v hlavičce nese `<hodiny:order>importance</hodiny:order>` (výběr zpráv dne ze
serveru): ten zůstane v pořadí kanálu, nejdůležitější nahoře, a z delšího
kanálu se vezmou první zprávy.

Titulky se přepisují do ASCII: z `Ř` se stane `R` a z `ř` pak `r`. Přepis
pokrývá celé bloky Latin-1 Supplement a Latin Extended-A, takže projdou i
slovenská, polská nebo německá jména, a typografické uvozovky a pomlčky se
nahradí jejich ASCII obdobou. Není to omezení písma — `ClockCzechFont*.c` mají
celou českou abecedu včetně malých písmen a jmeniny pod datem ji používají.
Kanál ale může přijít v jakémkoli jazyce, takže se sráží všechno; obrazovka
s agendou, která čte jen vlastní server, si diakritiku nechává.

Kanál se stahuje v intervalu 5 až 120 minut, výchozí je 10 minut, a to i když
je obrazovka zpráv zavřená. Otevření obrazovky gestem nebo automatickým
střídáním navíc stažení vyvolá hned, pokud jsou zprávy v mezipaměti starší než
pět minut; čerstvější se znovu nestahují, aby průlety rotace kanál nezatěžovaly.
Po neúspěchu firmware zkusí stažení znovu za dvě minuty a na displeji nechá
poslední úspěšně načtené zprávy; hláška o chybě se ukáže jen tehdy, když se
kanál nepodařilo načíst ani jednou. Vypnutá obrazovka se nestahuje vůbec a
neobjeví se ani gestem.

### Agenda z kalendáře

Samostatná obrazovka ukazuje, co je v kalendáři na nejbližší dny. Časy stojí
v jednom sloupci pod sebou a názvy událostí v druhém, takže se seznam čte jako
tabulka, ne jako text natvarovaný do kruhu. Nad prvním řádkem každého dne je
popisek `DNES`, `ZÍTRA` nebo třeba `PÁ 11.9.`; celodenní událost má místo času
pomlčku a stojí na začátku svého dne.

Nahoře jsou hodiny a venkovní teplota, stejná řádka jako na předpovědi
a radaru. Dole je legenda: jméno každého kalendáře ve své barvě. Tou barvou je
obarvený i čas u události, takže se pozná, ze kterého kalendáře je, bez popisku
u každého řádku. V červené noční paletě se barvy slévají do jedné a rozlišuje
jen legenda — jiná barva než červená by rozbila noční vidění. Když se celá
jména kalendářů do legendy nevejdou, zkrátí se všechna na čtyři znaky a `..`.

**Do Googlu chodí server, ne hodiny.** Hodiny čtou hotový seznam z adresy, kterou
zadáš v záložce **Agenda** — typicky `https://tvuj-server.example.net/agenda.json`.
Server kalendáře přečte přes servisní účet, sloučí je, rozbalí opakované
události a složí i popisky dnů, takže ve firmwaru nezůstala žádná datumová
aritmetika a v hodinách žádný token. Které kalendáře server čte, se nastavuje
na serveru, jehož kód je v samostatném soukromém repozitáři.

**Které z nich hodiny ukážou, vybereš v záložce Agenda.** Seznam kalendářů
se objeví po prvním načtení agendy nebo po tlačítku **Vyzkoušet agendu**.
Schovaný kalendář server do odpovědi vůbec nepošle a ostatní si podrží svou
barvu. **Soukromý kalendář** jde zapnout jen s heslem: ověřuje ho server,
hodiny ho posílají v hlavičce `X-Agenda-Key` a bez něj soukromé události
nedostanou — ani do náhledu na webu. Heslo v adrese agendy na to nestačí,
protože adresu vidí každý, kdo otevře nastavení hodin. Uložené heslo web
nikdy neukáže, do zálohy se dostane jen s tajemstvími a po změně adresy agendy
se zahodí, aby neodešlo na jiný server.

**Adresa smí nést i heslo.** Agenda je na rozdíl od zpráv soukromá, takže
u referenčního serveru stojí za HTTP basic auth a do hodin se zadává ve tvaru
`https://uzivatel:heslo@tvuj-server.example.net/agenda.json`. Firmware kvůli
tomu nedělá nic zvláštního: přihlášení si z adresy vytáhne `HTTPClient` a
přiloží ho k požadavku sám. Adresa pak ale musí být `https://` — na `http://`
by heslo šlo po drátě otevřeně.

Agenda ukáže tolik událostí, kolik se na displej vejde. Seznam začíná pod
hlavičkou a roste dolů; každý den si vezme navíc řádek na svou hlavičku. Když
poslední zobrazený den pokračuje za okrajem, jeho poslední řádek nahradí tři
tečky. Den, ze kterého by zbyla jen hlavička, se nezobrazí vůbec. Tlačítko
**Vyzkoušet agendu** adresu stáhne ještě před uložením a ukáže, co se objeví na
displeji.

Agenda se stahuje v intervalu 5 až 120 minut, výchozí je 15 minut, a to i když
je obrazovka zavřená. Server ji stejně přepočítává po čtvrthodině, takže
častější dotaz nemá co přinést. Prázdný kalendář **není chyba**: obrazovka
řekne `Nic naplánovaného` a automatické střídání ji přeskočí, protože rotovat
na stránku, která hlásí jen prázdno, nemá cenu — podržením prstu se na ni
dostaneš pořád. Po neúspěchu firmware zkusí stažení znovu za dvě minuty a na
displeji nechá poslední úspěšně načtené události.

### Obrazovka na displeji a plán obrazovek

V záložce **Obrazovky** jde displej přepnout hned (**Zobrazit teď**), bez
ukládání; automatické střídání pak pokračuje po svém. **Výchozí obrazovka** se
ukáže po zapnutí hodin a na konci okna z plánu.

**Plán obrazovek** má čtyři řádky. Každý drží jednu obrazovku v okně „od–do“,
kde hranice je pevný čas, nebo východ či západ Slunce, občanské svítání či
soumrak s posunem v minutách. Okno může přes půlnoc, například družice od
občanského soumraku do svítání a letadla od svítání do soumraku. Slunce se
počítá přímo v hodinách pro polohu nastavenou u počasí. V okně automatické
střídání stojí; přepnout jde dál prstem i z webu, a po pěti minutách bez
dalšího přepnutí se hodiny k obrazovce z plánu vrátí. Když se okna překrývají,
platí vyšší řádek. Pravidlo pro vypnutou obrazovku se přeskočí.

### Rozvrh a úkoly ze Školy OnLine

Obrazovka **Škola** ukazuje rozvrh jednoho dítěte na dva školní dny vedle
sebe a jeho domácí úkoly. Levý sloupec je dnešek, dokud neskončí poslední
hodina, potom příští den, kdy se učí; pravý sloupec je školní den po něm —
večer se tak balí taška podle toho, co je na hodinách, a v pátek odpoledne
svítí pondělí a úterý. Každý sloupec má popisek dne (`DNES`, `ZÍTRA`,
`PO 21.9.`) a vpravo od něj konec vyučování (`do 12:20`). Řádky mají jen pořadí
hodiny a předmět; předmět, který se do sloupce nevejde, nahradí zkratka ze
Školy OnLine. Když je v dohledu jen jeden školní den, dostane celou šířku.

Barvy nesou stav: právě probíhající nebo nejbližší hodina dnešního rozvrhu má
zelené pořadí i předmět, suplování a školní akce mají předmět oranžově a
odpadlá hodina je celá tlumená a za předmětem má `odpadá`. Pod rozvrhem jsou **úkoly**
s termínem od dneška na dva týdny, kolik se jich vejde; když se všechny
nevejdou, poslední řádek nahradí tři tečky. Když žádné nejsou, stojí pod
rozvrhem `ŽÁDNÉ ÚKOLY`. Úkoly jdou v záložce vypnout; server, který je
nestahuje (`SCHOOL_HOMEWORK=0`), je hodinám vůbec nepošle a neukáže se ani
hlavička.

Mezi rozvrhem a úkoly jsou **obědy** na nejbližší dva dny, kdy se vaří: hlavní chod ze školní
jídelny (`ZŠ`) a ze školky (`MŠ`), bez polévky, alergenů a nápojů. Den stojí
na vlastním řádku nad jídly, která pod něj patří, a název jídla má pak celý
řádek od levého okraje rozvrhu; vedle dne se delší jídelníček nevešel a končil
třemi tečkami. Jídelníčky stahuje server, hodiny jen opisují hotové řádky;
server bez nastavených jídelníčků sekci nepošle.

Obvykle to je dnes a zítra, ale zítřek nemusí být den, kdy se vaří: v pátek
pod rozvrhem stojí pátek a `PO 21.9.`, a když je pondělí svátek, `ÚT 22.9.`.
Den, kdy se nevaří, se přeskočí - i ten, kde jídelníček místo jídla píše
`Státní svátek` - a hledá se až týden dopředu. Prázdné místo by o zítřku
řeklo míň než jídelníček na pondělí.

Odpoledne je dnešní oběd dávno snědený, a tak od hodiny nastavené v záložce
**Škola** (výchozí 16, `0` = nepřepínat) dnešek z obědů zmizí a zůstane jen
ten příští - stejně jako rozvrh, který se po poslední hodině posune na další
školní den. V pátek odpoledne tak pod rozvrhem svítí pondělní oběd. Kdy
přepnout, ví každé hodiny samy; server posílá oba dny a u každého jídla jen
to, jestli je dnešní.

Tažením prstu do strany se obrazovka přepne na druhou stránku (stejně jako
druhá sada hodnot na ciferníku HODNOTY): **ohlášené testy** a **známky** za
poslední dva týdny. Test učitel zapíše mezi známky s datem testu a pomlčkou
místo hodnocení; po opravení se přesune mezi známky. Napsaný a ještě
neopravený test má tlumený den. Dalším tažením přijde třetí stránka:
**nepřečtené zprávy** a **nástěnka školky**, a pak zase rozvrh. Stránka, pro
kterou server nic neposílá, se přeskočí. U zprávy je jen den, příjmení
odesílatele a titulek; obsah zprávy do hodin nejde. Obrazovka se vždycky
otevírá na rozvrhu.
Když server zapisuje školní akce do kalendáře (referenční server, `schoolcal.py`),
svítí den u zprávy, u oznámení z nástěnky školky i u testu **zeleně**, pokud
z nich akci zapsal, a **modře**, pokud je má zkontrolovat člověk na jeho stránce; ostatní
zůstávají oranžové.

**Do Školy OnLine chodí server, ne hodiny.** Škola OnLine nemá veřejné API,
mobilní aplikace ale mluví s JSON API, které zmapovaly neoficiální projekty.
Přihlašuje se vlastní server:
drží token, stahuje rozvrh a úkoly a hodinám posílá jen hotové řádky. Jméno
a heslo dítěte proto v hodinách ani v záloze nastavení není. Když Škola OnLine
své API změní, opravuje se server a firmware zůstane.

Do hodin se v záložce **Škola** zadává adresa ve tvaru
`https://uzivatel:heslo@tvuj-server.example.net/school.json` — rozvrh nese
jméno dítěte, takže u referenčního serveru stojí za heslem stejně jako
agenda. Adresa s heslem musí začínat `https://`, jinak by heslo i úkoly šly
sítí čitelně. Tlačítko **Vyzkoušet rozvrh** adresu stáhne ještě před uložením.
Rozvrh se stahuje po 5 až 120 minutách, výchozí je 20 minut. Když server
tři hodiny neodpovídá, nebo sám nemá čerstvá data, obrazovka starý rozvrh
zahodí a řekne proč — popisky DNES a ZÍTRA by už neseděly. O prázdninách
bez úkolů obrazovka řekne `Žádné vyučování` a automatické střídání ji
přeskočí; podržením prstu se na ni dostaneš pořád.

Sedmipalcová deska si k adrese sama přidá `?days=5` a rozvrh kreslí jako
týdenní mřížku pondělí až pátek: pět školních dnů od dneška, každý ve sloupci
svého dne v týdnu (ve středu odpoledne tak pondělí a úterý patří příštímu
týdnu a mají tlumenou hlavičku), řádky podle čísla hodiny, probíhající hodina
zvýrazněná, suplování oranžově a odpadlé hodiny přeškrtnuté. Starší server
parametr přeskočí a pošle dva dny; kulatý displej adresu nemění.

### Předpověď počasí

Samostatná obrazovka ukazuje předpověď z Open-Meteo pro město uložené v záložce
**Obecné**. Nezáleží na tom, odkud ciferník bere své hodnoty: souřadnice má
konfigurace i tehdy, když hodnoty čte z Home Assistantu, takže obrazovka
funguje v obou režimech. Zapíná se v záložce **Počasí**; ve výchozím stavu je
vypnutá, takže se po aktualizaci firmwaru sama neobjeví.

Nahoře je čas a venkovní teplota, stejně jako ve stavovém řádku radaru — celý
displej totiž zabírá předpověď a ciferník pod ní vidět není. Obrazovka má tři
stránky, mezi kterými se přechází tažením prstu:

- **Graf příštích 24 hodin** (výchozí): teplota čarou obarvenou podle teplotní
  škály, srážky sloupci odspodu, noc tmavším pozadím, ikony a hodiny po třech
  hodinách, pod nimi rychlost větru v km/h a vlevo teplotní osa po 1, 2, 5 nebo
  10 stupních. Graf začíná tři hodiny zpátky; čárkovaná čára ukazuje současný
  čas a tečka na ní venkovní teplotu ze stavového řádku.
- **Tažením doleva** týden dopředu: denní řádky se zkratkou dne, ikonou,
  maximem s minimem, srážkami a větrem, pod nimi evropský index kvality
  ovzduší, PM2.5 a pyl trav (barvy podle pásem Evropské agentury pro životní
  prostředí; pyl počítá jen evropská doména CAMS).
- **Tažením doprava** naměřených posledních 24 hodin ve stejném grafu: teplota
  po deseti minutách, srážky, vítr a ikona slunce nebo mraků podle osvitu (v
  noci ikona chybí, mraky není podle čeho poznat).

<p align="center">
  <img src="screenshots/forecast-history.png" alt="Naměřených posledních 24 hodin" width="31%">
  <img src="screenshots/forecast-chart.png" alt="Graf příštích hodin s naměřenou minulostí a čárou současného času" width="31%">
  <img src="screenshots/forecast-days.png" alt="Týden dopředu s kvalitou ovzduší" width="31%">
</p>

**Naměřená minulost** přichází z vlastního serveru (pole *Adresa naměřené
historie*, server viz `~/stanice`, endpoint `/api/clock`, na hodinách
`history.json`). Server čte čidla, která už sbírá, a hodinám pošle kolem 1 kB:
teplotu po deseti minutách a vítr, srážky a ikonu po hodinách. Vlevo od čárkované
čáry pak graf předpovědi kreslí naměřenou teplotu místo odhadu modelu — ten se
od skutečnosti klidně liší o dva tři stupně. Teplotu bere server z téhož čidla,
které ukazuje stavový řádek (hodiny mu pošlou jeho entitu), takže se změna
čidla projeví všude; parametry `wind`, `rain` a `sun` v adrese vybírají stanici
pro vítr, srážky a slunce. Bez adresy graf kreslí uplynulé hodiny podle modelu
a stránka minulosti se tažením neotevře.

Předpověď se stahuje v intervalu 10 až 180 minut, výchozí je 30 minut, a to
i když je obrazovka zavřená. Otevření obrazovky gestem nebo automatickým
střídáním navíc stažení vyvolá hned, pokud jsou data v mezipaměti starší než
čtvrt hodiny. Po neúspěchu firmware zkusí stažení znovu za dvě minuty a na
displeji nechá poslední úspěšně načtenou předpověď; hláška o chybě se ukáže jen
tehdy, když se předpověď nepodařilo načíst ani jednou. Kvalita ovzduší je
doplněk: když se nestáhne, předpověď se ukáže bez spodní sekce. Vypnutá
obrazovka se nestahuje vůbec a neobjeví se ani gestem.

### Radar letadel

Obrazovka ukazuje letadla v okolí na stejné mapě, jakou používá meteoradar.
Polohy vozí veřejné API [adsb.fi](https://opendata.adsb.fi/), trasu vybraného
letu [adsb.lol](https://api.adsb.lol/); obojí je bez klíče a bez registrace.
Poloha se bere ze stejného města jako počasí, takže se nikde nenastavuje znovu.

Volitelně se dá mezi hodiny a adsb.fi postavit **vlastní zdroj** — pole *Vlastní
zdroj letadel* na záložce Letadla, obsluhuje ho vlastní server.
Odpověď adsb.fi má při dosahu 100 km přes 50 kB, z toho ale firmware čte dvanáct
klíčů ze zhruba padesáti; server zahodí zbytek i letadla na zemi a ze stejného
vzorku zbude kolem 13 kB. Tvar odpovědi zůstává stejný, takže je to opravdu jen
kratší cesta k témuž. Táž adresa obstará i trasu vybraného letu, takže hodiny
mluví s jediným serverem místo se dvěma; server si trasu navíc na deset minut
pamatuje, takže druhé klepnutí na totéž letadlo je okamžité. Prázdné pole
znamená ptát se adsb.fi a adsb.lol přímo, a přesně tak to zůstane i po povýšení
firmwaru — obrazovka funguje bez serveru dál.

Barva letadla nese jeho výšku — pod 2 km červená, 2 až 6 km oranžová, 6 až
10 km žlutá a od 10 km modrá; letadlo, které výšku nehlásí, je šedé. Stupnice
s hranicemi pásem je nakreslená pod počtem letadel, takže barvu není třeba si
pamatovat. Ikona je otočená po traťovém úhlu, a když letadlo směr nevysílá,
nakreslí se místo šipky kolečko.

Dosah se přepíná přetažením prstu po displeji mezi 10, 25, 50 a 100 km, stejně
jako u meteoradaru; tečky pod popiskem ukazují, kolik kroků ještě zbývá. Dotyk
na displeji platí do restartu, po něm se obnoví hodnota uložená přes web.

V nastavení se dá zvolit **azimut, který je nahoře na displeji** — tedy směr,
kterým se z okna díváš. Otočí se celá projekce včetně mapy a měst, takže co je
na displeji nahoře, je před tebou. Neotáčí se přitom displej, jen projekce, aby
zůstalo sedět ovládání dotykem.

**Filtr výšky** nechá na mapě jen letadla v zadaném rozsahu, aby nad rušnou
oblohou bylo vidět to zajímavé. Číslo na řádku s počtem letadel říká, kolik jich
je vidět, takže se s filtrem sníží; kolik jich server poslal celkem, ukazuje
diagnostika. Hlídaného letu ani nouzových stavů se filtr netýká — ty se hledají
před ním, takže schovat nouzi kvůli nastavené výšce nejde. Letadla, která výšku
vůbec nehlásí, filtr propouští: není podle čeho je zařadit. Letadla bez volací
značky se dají skrýt zvlášť.

**Nouzový squawk** 7500 (únos), 7600 (porucha rádia) a 7700 (nouze) obtáhne
letadlo červeně a přebere řádek s počtem letadel. **Hlídaný let** zadaný volací
značkou nebo ICAO adresou dostane zelený kroužek a projde i filtrem výšky.

Klepnutím na letadlo se otevře detail s výškou, rychlostí, traťovým úhlem,
stoupáním, typem, registrací a trasou letu. Typ se píše slovy — místo „C152“
tedy *CESSNA 152* —, protože zkratky zná nazpaměť málokdo, a registrace stojí
na řádku pod ním. Jméno typu veze táž odpověď jako polohu, takže se kvůli němu
nic navíc nestahuje; asi dvacetina letadel ho nemá, protože je server ve své
databázi letadel nenajde, a pak zůstane stát zkratka. Stejné jméno se píše i
pod ikonu letadla na mapě; v nastavení se dá místo něj zvolit volací značka
(*OKSCT*, *ROT225P*). Dlouhá jména se na mapě zkrátí na celá slova. Popisek se
zkouší pod ikonou, nad ní, vpravo a vlevo; když se jméno nevejde nikam, zkusí
se zkratka typu. Letadlo bez známého typu dostane volací značku. Jednotky se
přepínají mezi metrickými a leteckými. Zavírá ho další klepnutí kamkoli. Výběr
se drží podle ICAO adresy letadla, ne podle pozice v seznamu: ten se staví při
každém stažení znovu a jeho pořadí není zaručené, takže by panel ukazoval jiné
letadlo. Když letadlo z dat na chvíli zmizí, panel zůstane otevřený s
posledními známými hodnotami a přizná to poznámkou *signál ztracen*; zavře se
až po třech stahováních bez něj.

**Letadlo poblíž** (volba na záložce Letadla, ve výchozím stavu vypnutá): když
se letadlo přiblíží k domovu na nastavený okruh (výchozí 5 km), hodiny samy
přepnou na letadla, dočasně zvolí nejmenší dosah, do kterého se letadlo vejde,
otevřou jeho detail a po nastavené době (výchozí 15 s) se vrátí na předchozí
obrazovku i s původním dosahem. Klepnutí během ukázání návrat zruší. Každé
letadlo se ukáže nejvýš jednou za 15 minut, filtr výšky a volací značky platí,
sondy a letadla bez výšky se nepočítají a ze starých dat (přes půl minuty) se
nepřepíná. Funguje i bez automatického střídání; čeká, když je otevřené
nastavení, notifikace, aktualizace, vypnutý displej nebo jiné upozornění —
déšť, výstraha a blesky mají přednost. V nočním režimu ve výchozím stavu
nepřepíná. Se schovanou obrazovkou se hodiny ptají každých 10 sekund jen na
malý okruh kolem domova; po otevření obrazovky se letadla načtou znovu v plném
dosahu. **Výhled z okna** k tomu přidá výsek (směr po osminách, šířka 20 až
180°, dohled v km): letadlo v něm vyhraje i nad bližším a stačí mu být do
dohledu okna. Na mapě ho vyznačí dvě tenké čáry a slabý oblouk. Obojí podle
MeteoPlaneRadar 0.8.0.
Volba *Jak letadlo ukázat* vybírá mezi hned detailem (výchozí), *nejdřív
mapa, pak detail* (mapa čtvrtinu doby ukázání, 5 až 15 s a nejvýš polovinu;
trasa se zjišťuje už během mapy) a *jen mapou*. Letadlo z upozornění obtáhne
na mapě tyrkysový dvojitý kroužek, dokud je vidět mapa upozornění nebo jím
otevřený detail (podle MeteoPlaneRadar 0.9.8 a 0.9.9).

Na kulatém displeji ukazuje detail vedle údajů velkou ikonu letadla podle typu,
natočenou stejně jako na mapě a v barvě výšky, šedou se ztraceným signálem nebo
starými daty (podle MeteoPlaneRadar 0.9.9). Detail na 7" ji nemá.

Trasa se hledá jen pro jedno vybrané letadlo, nikdy pro celý seznam, a odpověď
se drží. Spolu s volací značkou se posílá i poloha letadla a server podle ní
posoudí, jestli trasa k poloze sedí — bez toho se letadlu nad Prahou ukazovala
trasa Atény – Istanbul, protože se volací značky mezi rotacemi recyklují.
Spousta letů žádnou trasu nemá (všeobecné letectví, vojenské stroje,
vrtulníky); je to normální stav, ne chyba, a detail napíše *Trasa neznámá*.
Totéž řekne u letadla bez volací značky, na kterou se dá zeptat jen s ní.
Dokud odpověď nedorazila, stojí na tom místě *Zjišťuji trasu…* — po chybě sítě
taky, protože se pokus za dvě vteřiny zopakuje (nejvýš třikrát). Posledních
osm tras si hodiny pamatují podle volací značky (nalezenou 20 minut, „trasa
není“ minutu), takže přepínání mezi letadly se znovu neptá.

Dotazovat se dá jednou za 5 až 120 sekund. Větší dosahy si k nastavené hodnotě
přidají vlastní minimum — 10 sekund od 50 km a 15 sekund od 100 km — protože
vracejí víc dat a o vteřinu tam nejde; adsb.fi je API zdarma a firmware se k
němu chová jako slušný host. Stahuje se jen tehdy, když je obrazovka vidět nebo
zapojená do automatického střídání — a je-li jen ve střídání a zrovna schovaná,
ptá se nejvýš jednou za pět minut. Stačí totiž, aby měl radar snímek po ruce, až
na něj přijde řada; otevření obrazovky si stažení vynutí samo. Po neúspěchu se čeká dvojnásobek intervalu
a na displeji zůstane poslední povedený snímek: prázdná obloha po jednom
nepovedeném stažení vypadá jako pravda, ale není. Vypnutá obrazovka se
nestahuje vůbec a neobjeví se ani gestem.

### Družice nad hodinami

Obrazovka **Družice** ukazuje oblohu nad hodinami jako kruh: uprostřed je
zenit, na okraji obzor, kružnice v 30 a 60 stupních a světové strany. Stejně
jako u radaru letadel se dá zvolit, který směr je nahoře; obloha je nakreslená
jako mapa, tedy východ vpravo od severu. Poloha se bere ze stejného města jako
počasí.

**Dráhy počítá vlastní server, ne hodiny.** Server
stahuje veřejné dráhy z [CelesTraku](https://celestrak.org/) (formát OMM,
nástupce TLE, který nová katalogová čísla nad 99999 neumí), každou skupinu
nejvýš jednou za šest hodin, a z nich knihovnou SGP4 počítá, kde družice na
obloze jsou. Hodiny se ho ptají jednou za 30 až 120 sekund (výchozí minuta)
a dostanou pro každou družici nad obzorem azimut a výšku po patnácti vteřinách
na tři minuty dopředu. Mezi body si polohu dopočítávají samy a obrazovku
překreslují každou vteřinu, takže se družice hýbou plynule a nepovedené
stažení nic nerozhodí: dráha vydrží ještě dvě minuty. Adresa ve tvaru
`https://hodiny:heslo@tvuj-server.example.net/satellites.json` se zadává
v záložce **Družice**; s heslem musí začínat `https://`. Tlačítko
**Vyzkoušet družice** se serveru zeptá ještě před uložením a ukáže, co je
právě nad obzorem.

**Skupiny.** SATGUS (bíle), vesmírné stanice (žlutě), jasné družice viditelné
okem (modře), meteorologické (zeleně), navigační GPS, Galileo, GLONASS a BeiDou
(fialově), radioamatérské (oranžově) a Starlink (šedě). Výchozí jsou první
čtyři. SATGUS (NORAD 62713) je naše družice, která nad Zemí fotí snímky nahrané
z domova; v žádné skupině CelesTraku není, takže si ji server stahuje podle
katalogového čísla zvlášť. Starlink
je schválně vypnutý: nad obzorem jich bývají stovky, takže se kreslí jen jako
drobné tečky bez popisků a drah a dostanou jen místo, které zbude po ostatních
skupinách (strop je 150 družic). Družice ve dvou skupinách se ukáže jednou.

**Značky.** Plná tečka se svatozáří znamená, že družice je na Slunci a obloha
je tmavá (Slunce aspoň 6° pod obzorem) — tedy že ji jde vidět pouhým okem.
Plná tečka bez svatozáře je na Slunci, ale obloha je ještě světlá, prázdný
kroužek je ve stínu Země. Pod nastavenou nejmenší výškou (výchozí 10°,
na displeji tečkovaná kružnice) se družice nekreslí. Slabá čára ukazuje, kam
družice za dvě minuty doletí. Řádek pod časem říká, kolik družic je vidět,
za tmy i kolik z nich okem. Dole je **příští přelet** nad 10°: jméno družice,
čas, nejvyšší výška a jestli bude viditelný. Řádek je jeden a patří tomu
přeletu, který začíná dřív; SATGUS na něm vyhraje i tehdy, když začíná až půl
hodiny po ISS — domácí družice je zajímavější. Probíhající přelet má přednost
vždycky. Přelet se hlásí jen u zapnuté skupiny, takže vypnutá SATGUS nebo
vesmírné stanice řádek neukážou.

Klepnutím na družici se otevře detail: výška nad obzorem, azimut se světovou
stranou, výška dráhy, vzdálenost, skupina, katalogové číslo NORAD a jestli je
vidět okem. Další klepnutí ho zavře. Když družice zapadne pod nastavenou výšku,
detail zůstane s posledními čísly a přizná to.

Stahuje se jen tehdy, když je obrazovka vidět, nebo zapojená do automatického
střídání — pak zhruba každé dvě a půl minuty i se schovanou obrazovkou, aby
měla dráhy po ruce, až na ni přijde řada. Střídání ji otevře jen s dráhami,
které pokrývají aktuální chvíli; prázdná obloha nad nastavenou výškou je platný
stav.

### Doprava

Obrazovka **Doprava** ukazuje cestu z Ondřejova do Prahy (Tomíčkova) a do
Benešova, dálnici D1 mezi sjezdy 15 a 56 oběma směry a objížďku po II/113 přes
Ondřejov. Všechno počítá vlastní server
(toulky, `/api/doprava?for=hodiny`) a posílá to už promítnuté do pixelů
displeje, takže hodiny jen stahují a kreslí; odpověď má dva až tři kilobajty.
Sedmipalcová deska si přidá `&w=440&h=438&shape=rect` a dostane mapu
promítnutou rovnou do svého obdélníku (potvrzenou v `"map"`); u staršího
serveru, který posílá jen kruh 480 × 480, ho přepočítá sama.

**Mapa** (první stránka): silnice jsou zelené a úseky, kde se jede pomalu,
stojí kolona (40 km/h a méně) nebo se stojí (15 km/h a méně), se přebarví
žlutě, oranžově a červeně; uzavírka je tmavě červená čárkovaná. D1 má oba
směry vedle sebe, každý po své pravé straně (do Prahy na severovýchodní,
na Brno na jihozápadní), objížďka je tenčí. Sjezdy D1 jsou kroužky s číslem,
místa bílé tečky s českými jmény. (Autobusy by byly modré kruhy s číslem linky;
server je hodinám od 7. 10. 2026 neposílá.) Nahoře je
stavový řádek jako na radarech a nadpis s časem vzorku provozu (u dat starších
než 25 minut s upozorněním **stará data**), dole legenda barev. Když server
neodpoví, zůstanou na displeji poslední data a dole se objeví důvod; bez
jakýchkoli dat hláška **Doprava teď není k dispozici**.

**Tažením prstu** (do strany i nahoru a dolů) se přepíná na druhou stránku
s dobou jízdy: **Do Prahy**, **Z Prahy**, **Do Benešova** a **Z Benešova**,
každá s řádkem, kudy jet a za kolik ta druhá cesta (do Prahy po D1 od
Mirošovic, nebo přes Mnichovice a Strančice k exitu 15; do Benešova po E55,
nebo přes Chocerady, Vranov a Soběhrdy), obvyklou dobou a tím, co cestu
zdržuje. Doba jízdy je od pěti minut navíc oranžově, od deseti červeně; řádek
je modře, když se jedna cesta vyplatí o dvě minuty a víc („líp přes Vranov
(E55 34)“). Pod cestami texty o D1 oběma směry, pokud se vejdou. (Starší
server posílal dvě cesty s obvyklou dobou a cestou zpět; i ty hodiny ukážou.) Třetí stránka ukazuje výstrahy (nejvýš tři, oranžově)
a nejbližší odjezdy autobusů; bez výstrah i odjezdů se přeskočí. Dalším
tažením se vrací mapa. Stránka zůstává, jak ji majitel nechal, i přes
automatické střídání.

Adresa ve tvaru `https://hodiny:heslo@tvuj-server.example.net/doprava.json`
se zadává v záložce **Doprava**; s heslem musí začínat `https://`. Obrazovka
je k dispozici jen zapnutá a s vyplněnou adresou. Vývojové sestavení ji umí
předvyplnit: řádek `DOPRAVA_URL=https://hodiny:heslo@host/doprava.json`
v `.env` (mimo git) zapíše `tools/generate_secrets.py` do
`local/secrets.h`, a hodiny s prázdnou adresou ji při startu převezmou a
obrazovku zapnou; ručně zadanou adresu nepřepíšou. Sériová linka hlásí každé
stažení řádkem `[doprava] …` (OK s velikostí, nebo chyba). Screenshot
stránky: `./capture-screenshot.sh --doprava-page 1` (2 cesty, 3 výstrahy a
odjezdy); přes USB jdou i příkazy `TRAFFICSHOW` a `TRAFFICSWIPE`. Viditelná se ptá serveru
jednou za minutu, schovaná jen tehdy, když je zapojená do automatického
střídání, a to jednou za pět minut. Po chybě se čeká dvakrát déle než minule,
nejvýš patnáct minut. Mapa se kreslí do stejného páru snímků v PSRAM jako
letadla a družice, takže nestojí žádnou paměť navíc.

### Barevné prahy měřených hodnot

Každá měřená hodnota může mít až deset dvojic **hodnota → barva**. Firmware
mezi sousedními body plynule interpoluje, takže změna barvy na displeji není
omezena jen na několik tvrdých stavů. Škály jsou nezávislé: například VOC může
používat jiné hranice než CO₂.

<p align="center">
  <img src="screenshots/web-color-scales.png" alt="Nastavení barevných prahů VOC" width="49%">
  <img src="screenshots/web-color-scales-b.png" alt="Nastavení barevných prahů CO2" width="49%">
</p>

### Jas, denní/noční režim a vteřiny

Denní i noční jas se nastavují samostatně. Automatika používá východ a západ
slunce s volitelným ranním a večerním offsetem. Volitelná entita světla může v
nočním čase dočasně aktivovat denní vzhled. Volba **Vzhled nočního režimu** je
dostupná i při vypnuté automatice, protože stejný červený vzhled lze zapnout
ručně krátkým dotykem na hodinách i meteoradaru. Samostatně lze nastavit také
barvu hodin, data, typ vteřinového efektu, velikost a jas jeho aktivní i
neaktivní části.

<p align="center">
  <img src="screenshots/web-display-settings.png" alt="Nastavení jasu, denního a nočního režimu a vteřin" width="920">
</p>

Konfigurační web je ve výchozím režimu **Vždy zapnutý**. Lze jej přepnout na
deset minut po startu nebo aktivaci z displeje, případně jej úplně vypnout.
Provozuj jej jen v důvěryhodné síti; aktivní web signalizuje ikona ozubeného
kola na dashboardu.

Webové nastavení chrání **heslo webu** o délce 8 až 64 znaků. Bez něj nejdou
vytvořit zálohy, protože nesou tokeny. Stav bez hesla je v záložce **Systém**
označený červeně, nastavené heslo zeleně. Heslo je uložené v zařízení
jako odvozený hash a nelze je zpětně zobrazit. Změna i vypnutí ochrany chtějí
současné heslo. Zapomenuté heslo smažeš jen na displeji hodin: v nastavení na
stránce 5 klepni na **Smazat heslo** a do pěti sekund klepnutí potvrď.

### Diagnostika

V záložce **Systém** je odkaz na samostatnou stránku `/diagnostics`, která se
otevře v novém panelu. Bez dalších měření na pozadí zobrazuje aktuální a
minimální volnou interní RAM a PSRAM, nejmenší volné místo v zásobníku úlohy
loop a datové úlohy, procesor, velikost flash, důvod restartu,
Wi-Fi, IP adresu a skutečnou frekvenci pixel clocku displeje. Dále ukazuje stav
Home Assistantu, Open-Meteo a TMEP.cz a u radaru vybrané město, GPS, rozsah, počet
připravených snímků, jejich časové rozpětí, poslední úspěšnou aktualizaci,
další plánovanou kontrolu, HTTP stav a právě zpracovávaný soubor.

### Záloha a sdílení nastavení

Zálohu skládají přímo hodiny z toho, co mají uložené, takže obsahuje **celé
nastavení**: všechny hodnoty obou stránek, vzhled, pořadí obrazovek, adresy
služeb, režim webu, token Home Assistantu, exportní klíč TMEP.cz, heslo agendy,
hash hesla webu a adresu serveru pro zálohy. Neobsahuje jen Wi-Fi, název
v síti a secret ovládacího API – ty si každé hodiny drží vlastní.

Každá záloha je **zašifrovaná heslem zálohy** (8–64 znaků, AES-256-GCM, klíč
z PBKDF2-SHA256), které se zadává dvakrát, aby překlep nevyrobil zálohu, kterou
nikdo neotevře. Hodiny si ho nepamatují a když ho zapomeneš, záloha je ztracená.
Hodiny bez hesla webu zálohu nevytvoří – jinak by tokeny vytáhl kdokoli ze
stejné sítě. Soubor `.whbackup` ani záloha na serveru bez hesla zálohy nejdou
přečíst, a to ani s přístupem k serveru. Popis zálohy (verze
firmwaru, čas) zůstává čitelný kvůli seznamu na serveru, ale je chráněný spolu
s daty, takže ho nejde nepozorovaně změnit. Zálohu jde ověřit a otevřít i bez
hodin: `BACKUP_PASSWORD='…' node tools/decrypt_settings_backup.mjs zaloha.whbackup`.

V sekci **Vytvořit zálohu** zadej dvakrát heslo zálohy a zvol **Stáhnout do souboru**,
nebo název zálohy a **Uložit na server** (bez názvu se použije název hodin
v síti). V sekci **Obnovit zálohu** vyber soubor, nebo zálohu ze serveru; hodiny
ukážou, odkud a z jakého firmwaru je, a zeptají se na heslo zálohy a na části,
které se mají převzít. Obnovená část **Systém a přístup** převezme i heslo webu
hodin, ze kterých záloha pochází. Server se zadává v sekci
**Server pro sdílení** jako `https://hodiny:heslo@server/settings`. Zálohu
vybranou v seznamu odstraní ze serveru **Smazat ze serveru**.
Adresa musí být `https://` a hodiny si ji zapamatují po prvním úspěšném spojení.
Serverová část je v soukromém repozitáři serveru. Starší nešifrované zálohy (verze 2 a 3)
hodiny neotevřou. Restart zařízení uložené nastavení nemaže.

## Nastavení na displeji

Obrazovky přepíná podržení prstu na místě, zhruba půl sekundy. Záleží na tom,
kde prst leží: v levé polovině displeje se jde o obrazovku zpět, v pravé
vpřed. Výchozí pořadí je hodiny, meteoradar, zprávy, předpověď, letadla,
nastavení a zase zpět na hodiny, takže nastavení je z hodin na jedno podržení
v levé polovině. Prvních pět obrazovek si můžeš přeskládat v záložce
**Obrazovky** webového nastavení; nastavení zůstává v cyklu poslední, aby se
z něj odcházelo pokaždé stejně. Nedostupná obrazovka se přeskočí, ale své místo
si drží; nastavení vypnout nejde, aby hodiny bez radaru, zpráv i předpovědi
neztratily cestu k webové adrese.

Z nastavení se odchází stejným podržením. Neuložené změny se přitom zahodí,
uloží je jen tlačítko Uložit.

Na radaru přetažení prstu nahoru nebo doprava pohled přiblíží, dolů nebo doleva
jej oddálí. Změna provedená na displeji je dočasná a nezapisuje se do flash.

| Obrazovka a gesto | Výsledek |
| --- | --- |
| Kterákoliv: podržení prstu v levé polovině | Přepne na předchozí dostupnou obrazovku |
| Kterákoliv: podržení prstu v pravé polovině | Přepne na další dostupnou obrazovku |
| Kterákoliv: dvojklepnutí při vypnuté automatice den/noc | Přepne denní a noční režim |
| Letadla: krátký dotyk | Vybere letadlo pod prstem, nebo zavře jeho detail |
| Meteoradar: přetažení nahoru nebo doprava | Přiblíží rozsah |
| Meteoradar: přetažení dolů nebo doleva | Oddálí rozsah |

Gesta se rozpoznávají v software z hrubých souřadnic dotyku, ne z gestového
registru řadiče CST820. Vyhodnocují se až po zvednutí prstu, takže krátké tahy
po zaobleném displeji nepropadnou a jedno gesto se nezopakuje dvakrát.

Nastavení má pět stránek. Velká tlačítka se šipkami je přepínají; přetažení
prstu se uvnitř nastavení nepoužívá.

<p align="center">
  <img src="screenshots/device-settings.png" alt="První stránka nastavení denního a nočního jasu" width="31%">
  <img src="screenshots/device-settings-2.png" alt="Druhá stránka nastavení vteřin a animovaných ikon" width="31%">
  <img src="screenshots/device-settings-3.png" alt="Třetí stránka nastavení webu a OTA" width="31%">
</p>

První stránka vybírá typ hodin, druhá denní a noční jas a automatický režim,
třetí vteřiny a animované ikony. Čtvrtá řídí režim webového serveru a ruční
kontrolu OTA. Pátá ukazuje, jestli mají hodiny heslo, a umí zapomenuté heslo
smazat: první klepnutí na **Smazat heslo** tlačítko zčervená, druhé do pěti
sekund heslo smaže. IP adresa je na veřejném snímku záměrně skrytá.
Dvojklepnutí kamkoliv při vypnuté automatice přepíná denní a noční režim;
jedno klepnutí ho nepřepíná, protože se pletlo s podržením prstu.

## Animované Meteocons

Statické monochromatické ikony jsou uložené přímo ve firmware. Volitelné
animované ikony veřejného buildu se stahují z GitHub Pages a ukládají do
lokální cache. V nočním režimu se vždy použije monochromatický styl, aby ikony
respektovaly červené noční zobrazení.

V `docs/assets/weather-icons/` je pouze 45 GIFů používaných firmwarovým
allowlistem: 15 stavů pro každý ze stylů Monochrome, Flat a Line. Každý veřejný
manifest obsahuje skutečnou velikost a SHA-256 souboru; kompletní pracovní
mirror 1557 ikon v repozitáři není. Postup reprodukovatelného vytvoření je v
[`METEOCONS_ASSET_PIPELINE.md`](METEOCONS_ASSET_PIPELINE.md).

## OTA aktualizace

Release firmware používá A/B layout se dvěma stejně velkými 6MiB aplikačními
oddíly. Veřejný build čte statická metadata a OTA obraz pouze z GitHub Pages;
interní vývojový profil může dál používat Firmware Hub. Nová aplikace se
zapisuje do neaktivního slotu. Před aktivací se ověří:

- HTTPS spojení a povolený release origin,
- HTTP status a deklarovaná velikost,
- skutečný počet přijatých bajtů,
- SHA-256 obrazu,
- rodina čipu ESP32-S3,
- kapacita neaktivního aplikačního oddílu.

Při chybě zůstane aktivní stávající firmware. Wi-Fi a konfigurace v NVS a
`clockcfg` se při běžné OTA aktualizaci zachovají. Factory instalace nebo
vymazání celé flash je jiná operace a může uživatelská data odstranit.

Verze 1.6.0 podporuje jedinou historickou migraci konfigurace z veřejné verze
1.5.5. Zachová dosavadní zdroj dat, Home Assistant, entity, vzhled a další
uložené hodnoty a doplní nové radarové volby. U migrovaného zařízení se radar
nastaví na celou ČR, 6 snímků a automatické střídání zůstane vypnuté. Starší
vývojové meziverze nejsou samostatně podporované migračními kroky. Přechod z
1.5.5 na 1.6.0 byl ověřen skutečnou A/B OTA aktualizací včetně zachování
uložené konfigurace.

Automatické OTA aktualizace jsou po čisté instalaci vypnuté. Po zapnutí ve
webu firmware nejvýše jednou denně po 4:10 lokálního času zkontroluje novou
SemVer a případně ji nainstaluje. Stejnou cestu používá ruční aktualizace.

## Ovládací API pro Home Assistant

Web zobrazuje URL ovládacího endpointu obsahující náhodný 128bitový secret.
Pomocí REST příkazů lze aktualizovat data, zapnout či vypnout podsvícení nebo
vyvolat další podporované akce. URL považuj za přihlašovací údaj: nevkládej ji
do screenshotů, veřejných logů ani Git repozitáře.

Obrazovku přepne `POST …/api/control/<secret>/screen/<jméno>`, kde jméno je
`clock`, `radar`, `rss`, `forecast`, `planes`, `agenda`, `sky`, `school`,
`satellites` nebo `traffic`; vypnutá obrazovka vrátí 409. Hodí se do automatizací, třeba
radar při dešti.

Notifikaci přes celou obrazovku zobrazí `POST …/api/control/<secret>/notification`
s JSONem (`Content-Type: application/json`) nebo formulářem se stejnými poli:

| Pole | Význam |
| --- | --- |
| `title` | Povinný nadpis, 1–96 bajtů UTF-8, jeden řádek (nejvýš dva zalomené). |
| `message` | Povinná zpráva, 1–768 bajtů UTF-8, `\n` zalomí řádek; co se nevejde, skončí třemi tečkami. |
| `durationSeconds` | 0–86400. Vynechané nebo 0 = zůstane, dokud ji nezavře klepnutí nebo další požadavek. |
| `beep` | Délka pípnutí v ms, 0–5000. Pípá jen kulatý 2,1"; 7" bzučák nemá a odpověď vrátí `"beep":false`. |
| `textColor`, `backgroundColor` | `#RRGGBB`, výchozí bílý text na černé. V červeném nočním režimu je text červený na černé. |

```bash
curl -X POST 'http://IP_HODIN/api/control/SECRET/notification' \
  -H 'Content-Type: application/json' \
  -d '{"title":"Pračka doprala","message":"Prádlo už můžeš pověsit.","durationSeconds":15,"beep":150,"backgroundColor":"#124734"}'
```

Notifikace leží nad každou obrazovkou; klepnutí (i podržení nebo tažení) ji
zavře a pod ní nic nepřepne. Nová nahradí předchozí, fronta ani uložení přes
restart nejsou. `POST …/notification/clear` ji zavře z automatizace. Během
aktualizace firmwaru vrátí 409. Delší českou zprávu posílej jako JSON:
formulář má na jedno pole limit 1 kB včetně kódování (`č` = `%C4%8D`).
Vyzkoušet jde v nastavení Systém → Ovládací API.

Secret je uložený v zařízení, ověřuje se konstantním časem a není součástí
zálohy – každé hodiny mají vlastní. Přesný tvar endpointů a příklady požadavků jsou zobrazené
přímo v aktuálním webovém rozhraní firmware.

## Sestavení ze zdrojů

### Závislosti

Ověřený toolchain používá:

- Arduino CLI,
- Arduino ESP32 core `3.0.7`,
- LVGL `8.3.10`,
- PNGdec `1.0.1`,
- Python 3 pro generátory a release balíček.

Na macOS lze závislosti nainstalovat například takto:

```sh
arduino-cli core install esp32:esp32@3.0.7 --config-file arduino-cli.yaml
arduino-cli lib install lvgl@8.3.10 --config-file arduino-cli.yaml
arduino-cli lib install PNGdec@1.0.1 --config-file arduino-cli.yaml
```

Přenositelná konfigurace Arduino CLI je v `arduino-cli.yaml`. Lokální
ignorovaný soubor `WaveshareHodiny/local/arduino-cli.yaml` ji může přepsat.

### Vývojový build

```sh
./build.sh
./upload.sh
```

`./build.sh` používá výchozí domácí údaje `WIFI_SSID` a `WIFI_PASSWORD`.
Pracovní profil sestavíš pomocí `./build.sh work`; ten použije samostatné
hodnoty `WIFI_WORK_SSID` a `WIFI_WORK_PASSWORD`. Volitelná záložní síť
`WIFI_FALLBACK_SSID` a `WIFI_FALLBACK_PASSWORD` platí pro oba profily: když se
hodiny k hlavní síti nepřipojí, střídají ji se záložní každých 15 sekund, dokud
se jedna z nich nepřipojí. `WIFI_STATIC_IP` s `WIFI_STATIC_GATEWAY` (volitelně
`WIFI_STATIC_SUBNET`, výchozí 255.255.255.0, a `WIFI_STATIC_DNS`, výchozí brána)
přidělí domácí hlavní síti pevnou adresu místo DHCP; záložní a pracovní síť
zůstávají na DHCP. Hodí se, když v síti odpovídá cizí DHCP server a přebije
router. Po připojení vypíše sériová linka síť, BSSID, adresu, bránu a DNS.

**Vývoj na Beelinku, hodiny u Macu.** Dlouhé sezení s Claude Code běží na
Beelinku (`~/waveshare-hodiny`, tmux), kde se upravuje kód a pouštějí
`tools/run_host_tests.sh` (Linux: `apt install zlib1g-dev libmbedtls-dev`,
LVGL 8.3.10 v `~/Documents/Arduino/libraries/lvgl`). Hodiny visí na USB u Macu
a překládá Mac: `tools/flash-from-beelink.sh` stáhne pracovní strom z Beelinku
i s necommitnutými změnami, sestaví ho v `~/waveshare/hodiny-beelink` a nahraje
(`lcd21`, `lcd7`, bez argumentu obě; `--no-upload` jen sestaví). Porty desek
jsou v ignorovaném `WaveshareHodiny/local/devices.env` (`LCD21_PORT`,
`LCD7_PORT`). Beelink nemá `.env` ani `local/`, takže sám sestavit neumí.

**Hodiny mají podivnou adresu a nejdou na internet.** Když hodiny ukazují
adresu mimo domácí rozsah (v nastavení, strana 4) a nesynchronizují čas, bývá
v síti druhý DHCP server, který odpovídá rychleji než router; ESP32 vezme první
nabídku. V září 2026 to byla meteostanice (MAC `70:ee:50:90:70:ee`) zaseknutá
v režimu nastavení s otevřenou sítí `Weather Station-9070ee`: pracovní deska
dostávala 192.168.0.16 s bránou 192.168.0.11, ostatní hodiny ne, protože
stanice odpovídala jen adresám, které znala. Pomohl restart stanice.
Postup: sériový výpis `Wi-Fi … bssid=… gw=…` ukáže přístupový bod a bránu;
DHCP DISCOVER z Macu s MAC adresou hodin vypíše všechny servery, které
odpovídají. Do vyřešení příčiny pomůže vývojovému buildu `WIFI_STATIC_IP`.

Volitelný port lze předat explicitně:

```sh
./upload.sh /dev/cu.usbmodemXXXXXXXX
```

Vývojový build se ukládá do `build/waveshare-hodiny-develop/`, podporuje USB
diagnostiku a screenshoty a úmyslně neinstaluje OTA release. Bez `.env` se
stále sestaví, pouze nemá vývojové výchozí Wi-Fi a HA hodnoty.

### Webové rozhraní

Stránky nastavení se upravují přímo jako HTML v `ConfigurationPage.h`,
`ConfigurationLocalization.h`, `LoginPage.h` a `DiagnosticPage.h`. Do firmwaru
se ale nepřekládají v této podobě: `build.sh` i `build-release.sh` je nejdřív
zabalí gzipem do generované hlavičky `WaveshareHodiny/CompressedPages.h`, kterou
Git ignoruje. Konfigurační stránka má zabalená zhruba třetinu velikosti, takže
se na telefon se slabým signálem odešle dřív, než by stačila zaseknout hodiny.

Kdo překládá sketch přímo přes `arduino-cli compile` nebo Arduino IDE, musí
hlavičku napřed vygenerovat:

```sh
python3 tools/generate_compressed_pages.py
```

Zařízení posílá stránky vždy zabalené, proto je `curl` potřeba volat s
přepínačem `--compressed`. Rychlý náhled bez hodin nabízí
`python3 tools/preview_web_ui.py`.

### Volitelná lokální `.env`

`.env` je celý ignorovaný Gitem a není pro sestavení povinný. Generátor
podporuje tyto lokální proměnné:

```dotenv
WIFI_SSID=
WIFI_PASSWORD=
WIFI_WORK_SSID=
WIFI_WORK_PASSWORD=
WIFI_FALLBACK_SSID=
WIFI_FALLBACK_PASSWORD=
WIFI_STATIC_IP=
WIFI_STATIC_GATEWAY=
WIFI_STATIC_SUBNET=
WIFI_STATIC_DNS=
HOME_ASSISTANT_URL=
HOME_ASSISTANT_TOKEN=
HA_ENTITY_WEATHER_CODE=
HA_ENTITY_OUTSIDE_TEMPERATURE=
HA_ENTITY_ROOM_TEMPERATURE=
HA_ENTITY_ROOM_CO2=
HA_ENTITY_ROOM_HUMIDITY=
HA_ENTITY_SUN=
FIRMWARE_SERVER_URL=
FIRMWARE_PROJECT_SLUG=
```

Skutečné hodnoty nikdy necommituj. Generované headery se ukládají pouze do
ignorovaného adresáře `WaveshareHodiny/local/`.

### Release build

Verzi zvol jako platný SemVer 2.0.0:

```sh
./build-release.sh 1.0.0
```

Výsledek je v `build/waveshare-hodiny-release/1.0.0/`. Adresář `package/`
obsahuje instalační části pro ESP Web Tools a právě jeden samostatný
`.ota.bin`. Release build neobsahuje lokální Wi-Fi ani Home Assistant údaje.

Tento výchozí příkaz zachovává interní profil z lokální `.env`. Veřejný profil
pro GitHub Pages lze lokálně pouze sestavit takto:

```sh
RELEASE_CHANNEL=public ./build-release.sh 1.0.0
```

Jeho výsledek je v `build/waveshare-hodiny-release/1.0.0-public/` a kromě
factory částí obsahuje také statická `ota.json` metadata. Nepoužívá `.env`,
lokální Wi-Fi, Home Assistant údaje ani klíč Firmware Hubu.

Žádný lokální build nic nepublikuje. Ruční GitHub Actions workflow **Public
firmware release** vyžaduje konkrétní stabilní SemVer a má samostatný přepínač
pro vytvoření neměnného GitHub Release. Bez něj pouze sestaví a zkontroluje
dočasný artifact. Pages z nejnovějšího stabilního GitHub Release přebírá čtyři
factory části, instalační manifest, samostatný OTA obraz a jeho metadata.

## Screenshot displeje přes USB

Vývojový firmware umí odeslat RGB565 framebuffer příkazem `SCREENSHOT`.
Pomocný nástroj jej převede na transparentní kruhové PNG 480 × 480 px:

```sh
./capture-screenshot.sh --output screenshots/latest.png
./capture-screenshot.sh --settings --output screenshots/settings.png
./capture-screenshot.sh --settings-page 2 --output screenshots/settings-2.png
./capture-screenshot.sh --night --output screenshots/night.png
```

Pokud je připojeno více zařízení, předej `--port`. Nástroj používá pyserial
3.5 z lokálního ignorovaného adresáře `.arduino/python`.

## Struktura repozitáře

```text
WaveshareHodiny/        Arduino sketch a firmware
assets/                 Zdrojové assety použité generátory
docs/assets/            Jen veřejně používané animované GIFy a manifesty
screenshots/            Veřejné obrázky dokumentace
tools/                  Build, test a asset utility
WaveshareHodiny/partitions.csv
                        Vlastní 16MiB A/B partition table
build.sh                Vývojový build
build-release.sh        Oddělený release build
upload.sh               USB upload vývojového buildu
```

Zprávy, agenda, letadla, blesky, srážky, výstrahy, družice, škola, zálohy
nastavení, upozornění na telefon i hodnoty z Home Assistanta chodí přes vlastní
server. Jeho kód, nasazení, zálohy a obnova jsou od 27. 9. 2026 v samostatném
soukromém repozitáři; komentáře ve firmwaru, které zmiňují `infra/<služba>`,
odkazují na cesty v něm. Poruchy server hlásí sám pushem na telefon.

## Řešení problémů

### `waveshare-hodiny.local` se neotevře

- ověř ikonu Wi-Fi na displeji,
- použij IP adresu z nastavení zařízení,
- pokud je zvolený časově omezený nebo vypnutý režim webu, otevři nastavení
  dlouhým stiskem kdekoliv na hodinách nebo meteoradaru,
- zkontroluj, že klient i zařízení jsou ve stejné dosažitelné síti,
- víc hodin se stejným názvem se o adresu přetahuje a pozdější dostane
  `waveshare-hodiny-2.local`; pojmenuj je v **Systém → Název zařízení v síti**.

Samostatná stránka `http://<IP-adresa>/diagnostics` zůstává dostupná i při
zamčeném konfiguračním webu.

### Home Assistant test selže

- URL musí obsahovat `http://` nebo `https://`,
- ověř token a přesná ID entit,
- při změně URL zadej také nový token,
- zkontroluj firewall mezi IoT sítí a Home Assistantem.

### Hodnota zůstává `--`

Otevři v Home Assistantu **Vývojářské nástroje → Stavy** a ověř, že entita
existuje a její stav je číselný nebo podporovaný stav počasí.

### OTA aktualizace není dostupná

Vývojový build OTA neinstaluje. U release buildu ověř připojení k internetu,
synchronizovaný čas a dostupnost nakonfigurovaného HTTPS release serveru.
Veřejný build používá `https://teffteff.github.io/waveshare-hodiny/firmware/`;
interní profil může používat jiný server z lokální `.env`.

### Zařízení se neobjeví na USB

Vyzkoušej oba USB-C konektory a datový kabel. Pro první factory instalaci může
být nutné uvést ESP32-S3 do bootloaderu podle dokumentace Waveshare.

## Bezpečnost a soukromí

- žádné Wi-Fi heslo ani HA token není součástí veřejného release,
- secrets, lokální buildy a generované headery jsou ignorované Gitem,
- HA token se po uložení neposílá zpět do prohlížeče,
- konfigurační web lze chránit heslem; bez nastaveného hesla patří pouze do
  důvěryhodné LAN,
- veřejná diagnostika nezobrazuje hesla, tokeny ani secret ovládacího API,
- adresa rozvrhu i serveru družic s heslem musí začínat `https://`, jinak ji
  web neuloží,
- HA HTTPS aktuálně toleruje neověřený/self-signed certifikát,
- OTA používá samostatná přísnější ověření TLS, originu, velikosti a SHA-256,
- ovládací API URL obsahuje secret a nesmí se zveřejňovat.

Před nahlášením bezpečnostního problému nezveřejňuj funkční token, Wi-Fi heslo
ani ovládací URL v issue.

## Poděkování

Při implementaci meteoradaru jsem využil a pro potřeby tohoto firmware
přizpůsobil část kódu z open-source projektu
[MeteoPlaneRadar](https://github.com/petus/MeteoPlaneRadar), který vyvíjí
Petr z [Chiptron.cz](https://chiptron.cz/). Děkuji za zveřejnění projektu,
praktickou ukázku práce s radarovými daty ČHMÚ a mapové podklady, na kterých
jsem mohl tuto integraci postavit.

## Licence

Původní kód projektu je dostupný pod [MIT licencí](LICENSE). Firmware používá
knihovny, fonty a grafické assety s vlastními licencemi; jejich autoři,
licence a zdrojové odkazy jsou uvedené v
[`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md). MIT licence projektu jejich
původní licenční podmínky nenahrazuje.

### Druhá obrazovka HODNOTY

S Home Assistantem a ciferníkem HODNOTY přepneš tažením prstu mezi dvěma sadami po devíti hodnotách. Tečka nahoře zůstává stejná; podržení dál přepíná ostatní stránky. Na webu otevři Hodnoty: první obrazovka používá pozice 1–9, druhá 10–18. Každá pozice má vlastní entitu, název, jednotku, desetinná místa, zapnutí a barevnou škálu. Nové pozice jsou po aktualizaci vypnuté. Původní konfigurace a zálohy zůstávají kompatibilní; nové zálohy obsahují všech 18 hodnot.

### Slabá baterie čidla

Home Assistant podrží poslední naměřenou hodnotu i po tom, co čidlu dojde baterie, takže hodiny by dál ukazovaly zdánlivě živou teplotu. U každé hodnoty jde proto vyplnit **Entita baterie čidla** (nabídka ukáže entity s baterií v názvu, jinak všechna čidla v procentech). Při výběru entity hodnoty se baterie doplní sama podle ID: k `sensor.loznice_adam_teplota` patří `sensor.loznice_adam_baterie`; základna bez baterie žádnou nedostane. Tlačítko **Doplnit entity baterií** udělá totéž pro všechny hodnoty najednou a ručně vyplněná pole nechá být. Když entita hlásí méně než 10 %, nakreslí se vedle názvu hodnoty červená prázdná baterie; při 0 % je modul mrtvý a místo poslední hodnoty, kterou Home Assistant dál drží, se ukážou pomlčky. Baterie se čtou jednou za deset minut, hned po startu a po uložení nastavení; bez vyplněné entity se nic nestahuje.

Když Home Assistant u entity hlásí `unavailable` nebo `unknown` (třeba po výpadku integrace), ukážou se místo hodnoty pomlčky; dřív zůstávala viset poslední platná. Když je takových aspoň čtvrtina entit hodin, svítí ikona Home Assistantu oranžově (na 7" se domeček objeví v liště potíží) a v diagnostice je počet nedostupných entit. Červená ikona dál znamená, že Home Assistant vůbec neodpovídá.
