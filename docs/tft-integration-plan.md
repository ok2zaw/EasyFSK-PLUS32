# Plán integrace TFT, MCP23017 a společného výstupu FSK/CW

Datum dohody: 30. 11. 2026. Stav: plán cílové desky a firmwaru.

**1. 12. 2026 – firmware 0.2.0-dev (větev `feature/tft-display`)** používá
cílové zapojení z této kapitoly; `include/Pins.h` ho popisuje. Na novém
zapojení zatím nebyl ověřen. Větev `main` (0.1.x) má LCD 16×2 a samostatný
CW výstup na GPIO12. Samostatné TFT demo (`impero32_tft_test`) má stále
provizorní piny. Stav jednotlivých kroků je v kapitole 7.

## 1. Dohodnuté změny

- TFT ST7789 nahradí znakový LCD a fyzický devítisegmentový LED bar.
- Na TFT budou spektrum, vodopád, ladicí čáry, úroveň/přebuzení a RX/TX text.
- Zůstanou oba motivy a rozložení s textem nebo vyšším vodopádem.
- Reset TFT, enkodér A/B a jeho tlačítko budou na MCP23017.
- FSK/CW budou sdílet GPIO5; směrovací obvod je rozdělí do dvou budičů.
- PTT rádia a PTT PA zůstanou přímé GPIO. Zachovají se oba UARTy,
  RX audio, INHIBIT a externí PTT/RTS.
- Dosavadní RX LED a tři LED volby funkce enkodéru zatím ponecháme.

Uživatel potvrdil funkční TFT při SPI 4 MHz / mode 3 a vypnuté inverzi
panelu. Po změně datových pinů se toto nastavení ověří znovu; první
integrace nebude zároveň zvyšovat SPI nad 4 MHz.
Doplněno 2026-12-02: po integraci ověřeno 20 MHz na demo zapojení
(obraz bez chyb, 9,5 snímku/s proti 4,1 při 4 MHz), nyní výchozí
`TFT_SPI_HZ`. Na cílových pinech (DIN GPIO12, D/C GPIO2) ověřit znovu.

## 2. Cílové přiřazení J1

| Kontakt J1 | Popisek desky | GPIO | Cílové použití |
|---:|---|---:|---|
| 1 | +3.3V | — | Napájení logiky TFT, MCP a směrovacího obvodu |
| 2 | GND | — | Zem |
| 3 | RXD | 1 | Hlavní UART: TX z ESP |
| 4 | TXD | 3 | Hlavní UART: RX do ESP |
| 5 | EN | — | Reset ESP; není volné GPIO |
| 6 | OUT1 | 2 | TFT D/C |
| 7 | OUT2 | 5 | `KEY_DATA`: společná data FSK/CW |
| 8 | OUT3 | 16 | PTT rádia |
| 9 | SDA | 32 | I²C SDA pro MCP a případné digipoty |
| 10 | SCL | 33 | I²C SCL |
| 11 | MISO | 12 | TFT DIN/MOSI; popisek MISO zde neurčuje funkci |
| 12 | MOSI | 13 | PTT zesilovače |
| 13 | CLK | 14 | TFT SCK |
| 14 | CS | 15 | UART2 TX, uvolněný přesunem resetu TFT na MCP |
| 15 | ADC1 | 34 | RX audio ADC |
| 16 | ADC2 | 35 | INHIBIT, aktivní LOW |
| 17 | GPIO36_ADC3 | 36 | UART2 RX |
| 18 | ADC4_PTT | 39 | Externí PTT/RTS, aktivní LOW |
| 19 | GND | — | Další zem pro signálové propojení |
| 20 | +5V | — | Napájení; nevede přímo na logiku 3,3 V |

**Rozpočet:** TFT 3 + I²C 2 + UARTy 4 + PTT 2 + KEY_DATA 1 +
audio/INHIBIT/RTS 3 = **15/15 signálových GPIO J1**. Ethernet zůstává
na vnitřním zapojení Impero32. Napájení a EN nejsou další GPIO.

### Změny proti dnešnímu TFT testu

| Vývod TFT | Dnešní test | Cílová deska |
|---|---|---|
| SCK | J1/13, GPIO14 | J1/13, GPIO14 |
| DIN/MOSI | J1/9, GPIO32 | J1/11, GPIO12 |
| D/C | J1/10, GPIO33 | J1/6, GPIO2 |
| RES | J1/14, GPIO15 | MCP GPA7 |
| CS | GND | GND, rozpojitelná propojka |
| VCC/GND | Ověřené napájení 3,3 V | 3,3 V / GND |
| BLK | Ověřené zapojení modulu | Zachovat; případné řízení jasu později |

TFT MISO/SDO nebude zapojené. Tato vyhrazená SPI sběrnice nebude zároveň
obsluhovat SD kartu. Starý LCD a jeho případné 5V I²C pull-upy odstranit.

### Podmínky zapojení GPIO

- GPIO12 musí být při resetu LOW pro 3,3V flash. Začít pull-down odporem
  10 kΩ a měřením ověřit, že jej modul TFT nepřetahuje do HIGH. Při
  protichůdném pull-upu upravit modul nebo oddělit vstup bufferem;
  nepředpokládat, že odporový dělič vytvoří správný strap.
- GPIO2 musí umožnit LOW pro vstup do UART bootloaderu. Ověřit nahrávání
  s připojeným TFT D/C, případně osadit pull-down 10 kΩ. GPIO14 není
  flash-voltage strap.
- PTT GPIO16/13 mají externí pull-downy. GPIO35/39 mají externí pull-upy
  na 3,3 V. GPIO34/35/36/39 jsou pouze vstupy.

Podmínky bootování: [datasheet ESP32](https://documentation.espressif.com/esp32_datasheet_en.pdf).

## 3. Doporučené rozdělení MCP23017

MCP napájet 3,3 V. Návrhová adresa **0x20**: A0/A1/A2 na GND; před
připojením dalších zařízení ověřit adresy I²C scanem. SDA/SCL mají
pull-upy na 3,3 V, výchozí návrh 4,7 kΩ se započtením odporů na modulech.

| MCP vývod | Funkce | Směr | Podmínka |
|---|---|---|---|
| GPA0 | Enkodér A | Vstup | Pull-up na 3,3 V |
| GPA1 | Enkodér B | Vstup | Pull-up na 3,3 V |
| GPA2 | Tlačítko enkodéru | Vstup | Aktivní LOW, pull-up |
| GPA3 | RX LED | Výstup | Podle skutečného stavu RX |
| GPA4 | LED volby RX úrovně | Výstup | Podle cíle enkodéru |
| GPA5 | LED volby TX úrovně | Výstup | Podle cíle enkodéru |
| GPA6 | LED volby CW rychlosti | Výstup | Podle cíle enkodéru |
| GPA7 | `TFT_RST` | Výstup | Aktivní LOW, pull-up 10 kΩ na 3,3 V |
| GPB0 | `KEY_SEL` | Výstup | 0=FSK, 1=CW; pull-down 10 kΩ |
| GPB1 | `KEY_EN` | Výstup | 0=obě větve vypnuté; pull-down 10 kΩ |
| GPB2 | Volný | — | Rezerva |
| GPB3 | Volný | — | Rezerva |
| GPB4 | Volný | — | Rezerva |
| GPB5 | Volný | — | Rezerva |
| GPB6 | Volný | — | Rezerva |
| GPB7 | Volný | — | Rezerva |

**10 použitých, 6 volných vývodů.** KEY_EN je doporučené doplnění pro
blokování klíčování při startu a změně větve. Bez něj by zůstalo 7 volných
vývodů, ale tato varianta není výchozím návrhem.

Devět vývodů LED baru se ruší; ostatní čtyři indikátory zůstávají.
Jejich proudy navrhnout přibližně na 1–2 mA podle typu LED. Volná rezerva
může později obsloužit tlačítka nebo zapínání podsvícení přes budič.

Po resetu MCP začíná se vstupy, proto KEY_EN a TFT_RST potřebují i externí
odpory. Vlastní RESET MCP přidržet na 3,3 V podle datasheetu. INTA/INTB
lze vyvést na testovací body, samostatný GPIO J1 pro ně v tomto návrhu není.
Viz [datasheet MCP23017](https://ww1.microchip.com/downloads/en/DeviceDoc/20001952C.pdf).

## 4. Společné klíčování a oddělené výstupy

GPIO5 vede na směrovací logiku, její dvě větve pokračují do samostatných
budičů/optočlenů FSK a CW. Oba konektory rádia se nepropojují přímo.
Na logické straně bude platit:

| KEY_EN | KEY_SEL | KEY_DATA | FSK větev | CW větev |
|---:|---:|---:|---:|---:|
| 0 | libovolně | libovolně | LOW | LOW |
| 1 | 0 | 0 | LOW | LOW |
| 1 | 0 | 1 | HIGH | LOW |
| 1 | 1 | 0 | LOW | LOW |
| 1 | 1 | 1 | LOW | HIGH |

Příklad realizace pro schéma: **74HC238 na 3,3 V**, A0=KEY_SEL,
A1=KEY_DATA, A2=GND, E1/E2=GND, E3=KEY_EN. Y2 je FSK větev a Y3 CW;
ostatní výstupy zůstanou nezapojené. Použít HC, nikoli 5V variantu HCT.
Funkce vychází z [datasheetu Nexperia](https://assets.nexperia.com/documents/data-sheet/74HC_HCT238.pdf).
Budiče, odpory a pouzdro se dopracují ve schématu podle skutečné zátěže.

KEY_SEL nahrazuje plánovaný MODE_SEL. Řídí ho **skutečný zdroj vysílání
v TxManageru**, nikoli pouze nastavení UART2: hlavní UART může poslat FSK
i při WinKey režimu druhého portu. RX monitor je na TX směrování nezávislý.

Sekvence změny větve:

1. Dokončit předchozí TX včetně PTT/PA tail, nebo jej bezpečně zrušit.
2. Zastavit oba generátory a přímo přes ESP nastavit KEY_DATA=LOW.
3. Přes MCP nastavit KEY_EN=0 a potvrdit úspěch komunikace.
4. Nastavit KEY_SEL, připravit jediný příslušný generátor a počáteční
   úroveň: CW key-up, nebo FSK Mark podle polarity.
5. Povolit větev a zahájit stávající PTT/PA sekvenci. Zachovat a otestovat
   režimově odlišné lead/tail časy i úroveň před prvním bitem.
6. Po dokončení vypnout generátor, stáhnout KEY_DATA LOW a větev zakázat.

I²C nebude obsluhovat jednotlivé bity ani tečky/čárky. Do GPIO5 zapisuje
pouze vlastník aktivního generátoru. Nestačí přepsat FSK_PIN a CW_KEY_PIN
na stejné číslo: upraví se inicializace, všechny hold/idle operace, abort,
underrun a přechody mezi zdroji. Kritické předání vlastnictví bude atomické.

Při INHIBIT se PTT, PA a KEY_DATA vypnou přímo, bez čekání na I²C.
KEY_EN může být zakázaný následně. Selhání přípravy směrování zabrání
spuštění nové TX relace. RTS-only PTT nepřidává klíčování: data i obě
klíčovací větve zůstanou LOW.

## 5. Enkodér přes MCP: první ověřovaný bod

GPIO2/14 potřebuje TFT, takže enkodér už nebude používat ESP PCNT.
Polling MCP nezaručí zachycení libovolně rychlých přechodů. Typ enkodéru
a počet přechodů na otáčku zatím nejsou určené.

- Pro mechanický enkodér začít společným čtením GPA0/1 v samostatné
  I/O úloze: cíl přibližně 0,5–1 ms při I²C 400 kHz, ověřený měřením.
- Snímat mimo vykreslování TFT. Změřit nejdelší mezeru mezi čteními při
  plném vodopádu, Ethernetu a vysílání.
- Použít stavový dekodér kvadratury. Tlačítko odrušit zvlášť; jeho dlouhý
  debounce nepřenášet na A/B.
- Ověřit známý počet pomalých i rychlých kroků a změny směru. Počet
  neplatných přechodů sám nestačí: celý ztracený cyklus nemusí odhalit.
- Pokud test neprojde, upravit snímání nebo použít samostatný I²C
  čítač/řadič enkodéru. Vyřešit před finálním PCB; další volné piny MCP
  nejsou náhradou čítače přechodů.

Stav 0.2.0-dev: `EncoderDecoder` (stavový dekodér kvadratury, krok se
počítá v klidové poloze A=B=1, tlačítko s debounce 20 ms, dlouhý stisk
1 s) má host testy včetně zákmitů a vynechaného vzorku. `Encoder` čte
GPA0–2 každou 1 ms v úloze na jádře 0. Dlouhý stisk přepíná motiv TFT
(tmavý/světlý). Kroky a krátké stisky se zatím jen počítají pro budoucí
menu. Na HW zatím neověřeno (MCP není osazené).

## 6. Úpravy firmwaru

- **McpIo:** jediný vlastník přístupu k MCP, cache registrů, maskované
  zápisy a čtení vstupů. Směrování má potvrzení výsledku a timeout;
  změny LED lze slučovat.
- **OutputRouter / ModeSelect:** KEY_SEL/KEY_EN podle vlastníka TX;
  konfigurace UART2 sama nepřehazuje rozpracovanou větev.
- **Společný klíčovací výstup:** přizpůsobit FskTimer/CwTimer a všechny
  přímé zápisy, aby neaktivní generátor nemohl ovlivnit GPIO5.
- **Display task:** SPI kreslení mimo TxManager, ISR, příjem UARTů a
  polling enkodéru. Poslední FFT snímek + fronta textu, žádné kreslení z ISR.
- **TFT driver:** SCK14, MOSI12, D/C2, CS=-1 a RST=-1. Hardwarový reset
  provést přes MCP před inicializací knihovny; ověřit mode 3 / 4 MHz / INVOFF.
- **StatusDisplay:** dosavadní volání převedou stav do modelu TFT.
  `liveLcdText` zatím zachovat kompatibilní jako volbu živého textu.
- **RX/TX text:** dvě fronty/buffery. TX znak přidávat při skutečném
  zahájení, nikoli jen při vložení do vysílací fronty. Pouhé pollování
  `lastChar` by při pomalém kreslení ztrácelo mezilehlé znaky. Fronta
  zobrazovacích událostí má pevnou velikost a nesmí blokovat TX.
- **DSP:** sdílet existující ADC1 DMA stream GPIO34 / 20 kHz. Nejprve
  ověřit skutečné spektrum ve webu podle původní dohody, potom stejná
  data na TFT. První živá FFT může mít 1024 bodů / 19,53 Hz. Pro 9,77 Hz
  dnešního dema otestovat 2048 bodů při 20 kHz nebo filtrovanou decimaci;
  nepřidávat druhý nezávislý sampler.

Start: PTT/PA a KEY_DATA LOW → MCP s KEY_EN=0 → reset TFT → inicializace
TFT → běžný provoz. Zobrazovací nebo I/O chyba nesmí vyvolat PTT ani CW.

## 7. Pořadí realizace

| Krok | Výsledek | Podmínka dokončení |
|---:|---|---|
| 0 | Obnovit překlad hlavního firmwaru | Opravit existující volání `adc_digi_controller_config` podle API instalovaného jádra; překlad a související kontroly |
| 1 | Samostatný test MCP a enkodéru | I²C scan, stavy po resetu, tlačítko, změřený interval čtení a správný počet kroků |
| 2 | TFT na cílových pinech s resetem přes MCP | Studený start, USB programování, EN reset, správné barvy a obraz při 4 MHz |
| 3 | Směrovací logika na stole | Pravdivostní tabulka; obě větve LOW při KEY_EN=0 a při resetu |
| 4 | Společné klíčování ve firmwaru | Testy předání vlastnictví, přechody zdrojů, měření 45,45/50/75 baud a CW |
| 5 | TFT v hlavní aplikaci | Živý stav/TX text, současný Ethernet/UARTy/enkodér, zachované bitové a PTT časování |
| 6 | Skutečné RX spektrum a text | ADC spektrum nejprve ve webu, potom TFT; RX text až s implementovaným dekodérem |
| 7 | Uzavření desky a dokumentace | Shoda schématu/PCB, J1, MCP, Pins.h a README; uložená měření |

Zachovat současné funkční TFT demo. Pro nové zapojení vytvořit zvláštní
bring-up prostředí; nepřepsat jeho provizorní piny bez označení verze.

### Stav ve firmwaru 0.2.0-dev

| Krok | Stav |
|---:|---|
| 0 | Hotovo: `adc_digi_controller_configure`, překlad a nativní testy prochází |
| 1 | Částečně: `McpIo` (ověřené zápisy, cache OLAT, odložené LED); samostatný test MCP a enkodér chybí, enkodér není implementovaný |
| 2 | Kód hotový (`StatusDisplay`, reset přes GPA7, 4 MHz / mode 3 / INVOFF), čeká na ověření na desce |
| 3 | Hardware, čeká |
| 4 | Kód hotový (`KeyRouter`, sdílený `KEY_DATA_PIN`), čekají měření analyzátorem |
| 2 | Na desce ověřeno 1. 12. 2026 se zapojením z dema (`impero32_tft_legacy`, s Ethernetem); cílové piny čekají |
| 5 | Na desce ověřeno (legacy zapojení): rozložení z dema, stav, zdroj TX, polarita, úroveň IN s CLIP, rychlost podle módu, TX text, IP |
| 6 | Částečně: spektrum a vodopád z ADC na TFT (1024 bodů, 10 kHz), RTTY dekodér (`RttyDemod`/`RxDecoder`) s RX textem a ukazatelem TUNE; dekodér ověřen na desce se skutečným RTTY signálem 1. 12. 2026; web zobrazuje stejné spektrum, vodopád, ladění a RX text (WebSocket `spectrum`/`rx`); CW dekodér (`CwDemod`) hotový a otestovaný na počítači, na desce zatím nevyzkoušený |
| 7 | Nezahájeno |

Odchylky a doplnění proti textu plánu:

- Úroveň KEY_DATA během PA lead je LOW (stejně jako dříve v klidu při
  markHigh); Mark nastaví FSK až s PTT jako dosud. Po PA tail je KEY_DATA LOW.
- Abort během vysílání a konec Tune nyní okamžitě vrátí KEY_DATA do klidu
  (CW key-up, FSK Mark), místo držení poslední úrovně po dobu PTT tail.
- Bez odpovědi MCP se každá TX relace odmítne (`KEY ERR` na TFT, UART1
  dostane `cmd:`). MCP nepřipojené při startu se za běhu znovu nehledá.
- TFT převzal design dema (tmavý motiv, textový řádek). Titulek „EasyFSK PLUS“.
  RX text plní RTTY dekodér; řádek pod záhlavím ukazuje při příjmu TUNE
  (odchylka špiček Mark/Space ve FFT, jen při otevřené šumové bráně) a při
  vysílání zdroj, polaritu a buffer.

RTTY dekodér (`RttyDemod`, nativní test `test_rtty_demod`): směšování obou
tónů do základního pásma, integrace přes jeden bit, rozhodnutí poměrem
amplitud, rámec 5N1.5 se start/stop kontrolou, Baudot s USOS. Šumová brána
porovnává výkon tónů se dvěma referenčními filtry o shift níž a výš.
Simulace (10 kHz, 45,45 Bd): bez chyb do přibližně 10 dB SNR v pásmu
3 kHz, rozladění do ±40 Hz; 60 s samotného šumu bez falešného znaku.
Na desce: úloha displeje se musí v každém průchodu uspat, jinak souvislý
proud RX znaků vyhladoví IDLE0 a watchdog ESP restartuje (opraveno).
Polarita příjmu se přepíná nastavením `rxReverse` (REV).

CW dekodér (`CwDemod`, nativní test `test_cw_demod`): tón na `cwPitchHz`
(výchozí 700 Hz, nastavení i v záložce CW webu) smíchaný do základního
pásma, okno 8 ms, obálka po 1 ms vyhlazená podle rychlosti, adaptivní práh
s hysterezí a potlačením zákmitů. Hranice tečka/čárka z posledních 12 značek,
takže se chytí i na mnohem rychlejší nebo pomalejší stanici než počáteční
odhad (`cwSpeedWpm`). Simulace: bez chyb při 15–25 WPM až po šum stejně
silný jako signál v celém pásmu 5 kHz, při 35 WPM od odhadu 20 WPM chybný
nejvýš první znak, rozladění ±60 Hz, 5 min samotného šumu nejvýš 1 falešný
znak. TFT ukazuje v CW přijímanou rychlost a ladění podle špičky tónu.

Zjištění z desky (1. 12. 2026):

- **Pořadí inicializace TFT je kritické.** S CS trvale na GND musí být SPI
  piny připojené (`SPI.begin`) **před** resetovým pulzem, jinak zůstal
  displej prázdný. Inicializace proto běží synchronně v `setup()` stejně
  jako v demu (750 ms po startu, `SPI.begin`, reset, `init`); kreslení pak
  obstarává úloha na jádře 0. Ethernet obraz neruší.
- ADC DMA na ESP32 vyžaduje `bit_width = 12`, index jednotky 0 a
  `conv_limit_en = 1`; předtím se ADC monitor vůbec nespustil.
- `LittleFS.begin()` musí uvést oddíl `littlefs`; předtím se konfigurace
  neukládala (týká se i 0.1.x).

## 8. Integrační testy

Pomůcka (2026-12-02): webová karta *Hardware check* (`/api/hwcheck`)
ukáže I²C sken (0x20 MCP23017, 0x2F MCP4017), surové úrovně A/B/tlačítka
enkodéru a čítače kroků, zapsanou vs. přečtenou polohu jezdce MCP4017,
stav směrovače, fps TFT a stav ADC. Vhodné pro body níže bez sériové
konzole.

- Studený start, EN/USB reset a programování s TFT: žádné PTT/PA/CW
  impulzy, oba klíčovací budiče ve známém stavu.
- Analyzátorem současně sledovat PTT, PA, KEY_DATA, KEY_SEL, KEY_EN
  a výstupy FSK/CW. Zkontrolovat obě FSK polarity.
- RTTY → CW a CW → RTTY, zpráva během tail, prázdná fronta, abort,
  INHIBIT a RTS-only. UART1 FSK musí fungovat i při WinKey režimu UART2.
- Výpadek/zablokování I²C během přípravy a TX: nová příprava se odmítne,
  aktivní vysílání lze ihned zastavit přímými výstupy.
- Enkodér při plném vodopádu a síťové zátěži. Aplikace musí běžet i bez
  otevřeného USB monitoru.
- Text obsahuje všechny skutečně zahájené TX znaky ve správném pořadí;
  zpomalení TFT nebo plná zobrazovací fronta neovlivní klíčování.
- Zaznamenat čas FFT a SPI, mezery čtení enkodéru, volný heap a ztracené
  ADC bloky. Prototyp měl při 4 MHz přibližně 0,25 s/snímek;
  integrovanou aplikaci změřit znovu.

## 9. Body k dopracování ve schématu

1. Typ enkodéru a požadovaná maximální rychlost otáčení.
2. Pouzdro směrovací logiky a konkrétní budiče/optočleny.
3. Pull-upy na konkrétním TFT, hlavně na DIN připojeném k GPIO12.
4. Přesné připojení/proud BLK, případná budoucí regulace jasu.
5. Digipot (upřesněno 2026-12-02): jeden I²C **MCP4017** (7 bitů,
   pevná adresa 0x2F) nastavuje úroveň audia **z TRX do zvukové karty
   PC** (větev OZ3) a ovládá se enkodérem. Zisk do ADC (GPIO34, větev
   OZ2) se nastavuje **ručně trimrem**. Uživatel musí úroveň držet
   v rozsahu podle ukazatele IN na TFT a ve webu; firmware ji neřídí.
   Ve firmwaru: `PcAudio` (zápis s ověřením zpětným čtením, uložená
   hodnota `pcAudioPct`, výchozí 50 %, opakování po 5 s, když čip chybí),
   na enkodéru podržení alespoň 3 s, ve webu posuvník. Pokud se ve
   finálním zapojení úroveň s vyšší hodnotou snižuje, nastavit
   `PC_AUDIO_WIPER_INVERT` v `Pins.h`. Na HW zatím neověřeno.

Tyto body nevyžadují další GPIO J1. Mohou změnit hodnoty součástek,
způsob obsluhy enkodéru nebo využití rezervy MCP.
