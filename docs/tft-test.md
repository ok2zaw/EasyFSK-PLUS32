# Samostatný test TFT ST7789 na Impero32

Test je určený pro SPI modul s řadičem ST7789, předpokládaným rozlišením
240 × 320 bodů a logikou 3,3 V. Výchozí orientace je na šířku, 320 × 240.
U neznámého modulu nejprve zkontroluj popisky vývodů; pořadí pinů není
standardizované. Tento návod se nevztahuje na paralelní TFT moduly.

## Propojení testovací destičky

Čísla kontaktů jsou převzatá z uložené reference pro KiCad projekt
`impero_ver.2.0` (`Rotyman/impero32-gpio-reference.md` v sousedním
repozitáři). Fyzickou orientaci konektoru určuj podle označení pinu 1
na své desce, nikoli podle směru pohledu na tuto tabulku.

| Vývod TFT (možné popisky) | Připojit na Impero32 / J1 | Funkce |
|---|---|---|
| VCC / VDD / 3V3 | J1/1 — 3V3, pokud modul podporuje napájení 3,3 V | Napájení |
| GND | J1/2 nebo J1/19 — GND | Společná zem |
| SCL / SCK / CLK | J1/13 — CLK / GPIO14 | SPI hodiny |
| SDA / DIN / MOSI | J1/9 — SDA / GPIO32 | SPI data z ESP do TFT |
| DC / D-C / A0 / RS | J1/10 — SCL / GPIO33 | Volba příkaz / data |
| RES / RST / RESET | J1/14 — CS / GPIO15 | Reset TFT, aktivní LOW |
| CS / TFT_CS, pokud existuje | J1/2 nebo J1/19 — GND | TFT trvale vybrané na samostatné SPI sběrnici |
| BL / BLK / LED, pokud jde o aktivní-HIGH vstup nebo anodu podsvícení | Pro první pokus 3V3 přes sériový odpor 220 Ω | Konzervativní zkouška podsvícení, může být velmi slabé |
| SDO / MISO, pokud existuje | Nezapojovat | Test nečte zpět z displeje |

**J1 CS zde vede na RESET displeje; TFT CS vede na GND.** Názvy J1 SDA/SCL
zde také neznamenají I²C: firmware přesměruje tyto GPIO na SPI data a D/C.
Moduly bez vyvedeného CS jsou pro toto zapojení také vhodné, pokud jsou
určené pro tento způsob SPI komunikace.

Podsvícení není u neznámého modulu možné určit jen podle názvu BL/LED.
Uvedené připojení je pro aktivní-HIGH ovládání nebo kladný LED vývod.
Samostatnou katodu LED připoj podle zapojení modulu; nezaměň ji s anodou.
Pokud je na modulu předřadný odpor nebo budič, po ověření jeho zapojení lze
odpor na testovací destičce upravit. Podsvícení nenapájej z GPIO.
Na neověřený modul nepřipojuj 5 V; u modulu s vlastním stabilizátorem
nemusí být napájení 3,3 V dostačující, což je potřeba ověřit na jeho desce.

Na destičku přidej 100 nF a přibližně 10 µF mezi VCC a GND u konektoru
displeje. Propojky nech krátké, ideálně do přibližně 10 cm. Pro TFT CS
udělej rozpojitelnou propojku na GND, aby šlo výběr později přepojit.

## Co musí být při testu odpojené

Je to **samostatný test**, nikoli nové finální rozdělení pinů EasyFSK.
Na GPIO32/33 nesmí během testu zůstat připojený I²C LCD, MCP23017,
digipoty ani I²C pull-upy. GPIO14 nesmí být zatížené enkodérem a GPIO15
nesmí být připojené k druhému sériovému adaptéru. GPIO15 je strapping pin;
resetový vstup TFT k němu nesmí přivádět napětí nad 3,3 V.

Pro první zkoušku připoj jen Impero32, TFT a USB pro napájení/programování.
Rádio a PA nech odpojené. Test drží GPIO16 (PTT), GPIO13 (PTT PA), GPIO5
(FSK) a GPIO12 (CW) LOW od začátku `setup()`, ale nemůže ovlivnit úrovně
během resetu a ROM bootloaderu. GPIO12 není k TFT vůbec připojené.

## Překlad a nahrání

```sh
pio run -e impero32_tft_test
pio run -e impero32_tft_test -t upload
pio device monitor -b 115200
```

Při nahrávání lze port doplnit pomocí `--upload-port /dev/cu.…`; monitor
vybereš pomocí `pio device monitor -p /dev/cu.… -b 115200`.

Testovací prostředí kompiluje `src/TftSmokeTest.cpp` a `src/TftSpectrumDemo.cpp`. Nespouští
Ethernet, I²C, ADC, sériové protokoly keyeru ani časovače FSK/CW. Nemountuje
a nepřepisuje LittleFS. Výchozí `pio run` stále sestavuje běžný firmware.
Nahrání testu běžnou aplikaci v ESP nahradí; před opětovným nahráním
`pio run -e impero32 -t upload` TFT odpoj a obnov původní zapojení.
Pro test nenahrávej filesystem a neprováděj erase-flash.

## Co má být vidět

Po resetu se nyní spustí **demo spektra a vodopádu** popsané níže.
Původní testovací vzor vyvoláš klávesou `t`. Klávesou `c` se vystřídají
červená, zelená, modrá, bílá a černá obrazovka s názvem barvy.
Potom se zobrazí dva rámečky až k okrajům, šest barevných
polí s popisky R/G/B/C/M/Y, tři barevné přechody, údaje o nastavení
a pohyblivý zelený proužek s počítadlem. Rámečky a označení spodních rohů
pomohou odhalit posunutý nebo oříznutý obraz. Animace ověřuje přepisování
části displeje; tento základní vzor není měřením audia.

## Demo spektra, ladění a vodopádu

Zobrazení je pro orientaci 1 (320 × 240 bodů). Aktuálně se zkouší rychlejší
SPI 4 MHz / mode 3; poslední uživatelem potvrzená rychlost byla 1 MHz.
Po návratu do dema (`d`) se tato orientace obnoví.

| Oblast obrazovky | Obsah |
|---|---|
| Horní řádky, y=0–52 | EasyFSK, RTTY/CW, viditelný štítek DEMO, cílové tóny, vstupní úroveň a odchylka ladění |
| Spektrum, y=57–123 | Vyplněná křivka, stupnice 0 až −60 dBFS, azurová čára Mark/CW a oranžová Space |
| Osa, y=130 | Frekvence v Hz; RTTY 1500–3000 Hz, CW 400–1200 Hz |
| Vodopád, y=145–220 | Nové řádky nahoře, starší dole, barevná intenzita a přerušované ladicí čáry |
| Spodní řádek, y=230 | SIMULATED AUDIO, režim a naměřený čas výpočtu/vykreslení |

Tabulka popisuje původní rozložení s vyšším vodopádem (`l`). Výchozí je
nyní **tmavý motiv s RX textem**: vodopád má 60 řádků (y=145–204) a spodních
30 pixelů je vyhrazených pro text. `n` přepíná černý noční motiv se
ztlumenou paletou a světlý denní motiv. `l` přepíná textový řádek / vyšší
vodopád. Změna motivu mění barvy, nikoli hardwarovou inverzi (`i`) nebo
elektrické řízení podsvícení BLK.

Po hlášení světlého pozadí při logicky černém motivu je nyní výchozí
inverze panelu vypnutá (`INVOFF`, `inversion off`). Uživatel následně
potvrdil správný vzhled této varianty při SPI 4 MHz / mode 3.

Spektrum má výškový přechod **modrá → zelená → žlutá** (slabší až silnější
úrovně), včetně barevné obrysové křivky. Stejnou posloupnost intenzit
používá vodopád. Noční motiv zůstává tlumený, světlý motiv má světlejší
výplň a tmavší obrys pro kontrast. Barvy ladicích čar se tím nemění.

Spodní řádek má označení RX nebo TX, štítek SIM a posledních 23 znaků ve
větším písmu. Delší zpráva se posouvá doleva. `b` přepne RX/TX text,
každý směr má vlastní buffer. Text je v demu **generovaná ukázka**, nikoli
výsledek dekodéru nebo skutečné vysílání. Přepnutí RX/TX neovládá PTT.
Pauza zmrazí spektrum, vodopád i automatické přidávání textu. Motiv,
rozložení a vybraný směr textu lze měnit také během pauzy.

Pro budoucí napojení znaků jsou připravené `setDemoText(false)`,
`appendRxChar()` a `appendTxChar()` v `TftSpectrumDemo.h`. Volají se z UI
úlohy; producent z jiné úlohy musí znaky předat přes frontu. Řádek přijímá
tisknutelné ASCII, CR/LF oddělí slova mezerou, ostatní řídicí znaky ignoruje.
Aktuální dekodér ani vysílací úloha sem zatím připojené nejsou.

Jde o **skutečnou 1024bodovou FFT generovaného audia**, nikoli o živý
signál z přijímače. Generátor vytváří přepínané RTTY tóny nebo přerušovaný
CW tón, šum a slabší rušivý tón. Používá 10 kHz, odstranění DC a Hannovo
okno; rozestup FFT bodů je přibližně 9,77 Hz. Údaj dBFS se vztahuje
k syntetickým vzorkům, nikoli k napětí na ADC nebo kalibrovanému vstupu.
GPIO34 se v tomto programu nevzorkuje.

RTTY vodítka mají výchozí frekvence 2125 a 2295 Hz (shift 170 Hz), CW
700 Hz. Signál se pomalu rozlaďuje kolem vodítek. Příkaz `a` zastaví
rozlaďování a vrátí generovaný signál na nominální frekvence. Klávesami
`+`/`-` se naopak posouvají vodítka po 10 Hz, nejvýše o ±200 Hz.
Vodopád je při startu předvyplněný historií ze stejného FFT výpočtu.
Pauza zmrazí spektrum i vodopád.

Cílový interval je 100 ms; skutečná rychlost závisí na SPI a zobrazuje se
časem vykreslení i ve výpisu přes USB. Vodopád používá 142×76 hodnot
v paletovém bufferu, spektrum přenáší jen změněné části. Celá obrazovka
se při každém snímku nemaže. Paměť se alokuje staticky, bez framebufferu
celého displeje a bez potřeby PSRAM. Přepnutí `v` mění scénu RTTY/CW.

Softwarové náhledy vykreslené stejným kódem (nejsou to fotografie TFT):

![RTTY demo](tft-demo-rtty.png)

![CW demo](tft-demo-cw-centered.png)

Nové varianty pro porovnání:

![Tmavý motiv s RX textem](tft-demo-dark-rx.png)

![Světlý motiv s TX textem](tft-demo-light-tx.png)

![Tmavý motiv s vyšším vodopádem](tft-demo-dark-full.png)

Monitor je na **115200 baud**, bez zvláštních požadavků na zakončení řádku:

| Klávesa | Akce |
|---|---|
| `r` | Další ze čtyř orientací |
| `i` | Přepnutí inverze panelu |
| `m` | Přepnutí SPI mode 0 / 3 a nová inicializace |
| `s` | Přepnutí rychlosti 0,5 / 1 / 4 / 8 / 16 MHz a nová inicializace |
| `1` | Přímý návrat na ověřené SPI 1 MHz |
| `4` | Přímá volba testovacího SPI 4 MHz |
| `c` | Opakování celoplošného barevného testu, čas přenosu do monitoru |
| `t` | Překreslení vzoru |
| `x` | Hardwarový reset TFT a nová inicializace |
| `d` | Demo spektra a vodopádu, orientace na šířku |
| `v` | Přepnutí dema RTTY / CW |
| `p` | Pozastavení / obnovení dema |
| `a` | Automatické rozlaďování / přesně vystředěný signál |
| `n` | Tmavý / světlý motiv |
| `l` | Spodní textový řádek / vyšší vodopád |
| `b` | Ukázka RX / TX textu |
| `+` / `-` | Posun ladicích vodítek o 10 Hz |
| `0` | Návrat ladicích vodítek na výchozí frekvence |
| `?` | Nápověda a aktuální nastavení |

Výchozí SPI je nyní 4 MHz, mode 3 (uživatel potvrdil funkční zobrazení
původního testu při 500 kHz i 1 MHz v mode 3). Rychlost je omezená i při
inicializaci, nikoli pouze při následném kreslení. Pomocí `s` lze postupně
zvolit 8 a 16 MHz, potom 500 kHz, 1 MHz a opět 4 MHz. Při nestabilním obrazu
použij pomalejší rychlost a kratší vodiče.
Nastavení přes terminál se neukládá a po resetu
se vrátí na výchozí hodnoty; otevření/zavření USB monitoru může desku resetovat.
Při nesprávném kontrastu/barevném negativu zkus `i`. Při záměně červené
a modré si poznamenej pořadí barev; RGB/BGR je třeba upravit v ovladači.
U prázdného obrazu zkontroluj podsvícení, napájení, reset a záměnu CS/RST;
pak zkus `m` a pomalejší SPI.

Pro diagnostiku občasného šedého obrazu je před prvním resetem 750 ms
prodleva a po opětovném příkazu pro probuzení panelu dalších 150 ms.
Zapnutí zobrazení má dalších 150 ms na ustálení. Je to zkouška, nikoli
potvrzení příčiny potíží. Sériový výstup také zaznamenává důvod resetu ESP.
Při 500 kHz může barevná sekvence (`c`) trvat přibližně 25 sekund.

Rozlišení je explicitní předpoklad, nikoli zjištěný údaj. Pokud se ukáže
jiné rozlišení, uprav `TFT_TEST_WIDTH` / `TFT_TEST_HEIGHT` v testovacím
prostředí v `platformio.ini` (v orientaci 0). Vzor je navržený pro panely
240 × 320 a 240 × 240. Jiný řadič nebo neobvyklé posuny panelu mohou
vyžadovat jinou inicializaci. Protože MISO není zapojené, program **neumí
potvrdit přítomnost displeje ani automaticky určit řadič**.

## Ověření překladu

`pio run -e impero32_tft_test` s motivy, textem a barevným spektrem prošel:
299 865 B flash a 47 676 B statické RAM. Softwarové
vykreslení ověřilo RTTY/CW rozložení bez kreslení mimo displej, shodu
částečné obnovy spektra s úplným překreslením, zmrazení při pauze a polohy
FFT špiček syntetických tónů 700, 2125 a 2295 Hz.
Nové ověření navíc pokrylo oba motivy a obě rozložení, samostatné RX/TX
buffery při dlouhých zprávách, ignorování neplatných znaků a zmrazení
textu v pauze; běželo s AddressSanitizerem a UndefinedBehaviorSanitizerem.
Verze s motivy a textem byla nahraná s ověřením hashů. Přes USB se ověřilo
`n` (oba motivy), `l` (obě rozložení) a `b` (RX/TX text); na závěr byl
obnovený tmavý motiv s RX řádkem. SPI zůstává 1 MHz / mode 3. Běžný
snímek s textem trvá přibližně 0,65 s, úplná změna motivu/rozložení
přibližně 2,5–2,7 s. Sériový port je po kontrole zavřený.

Při následné kontrole barev se obsah aplikační flash porovnal s posledním
binárním souborem pomocí `esptool verify_flash`; digest se shodoval.
Diagnostika potvrzuje `theme=dark`, `bg=0000` a
`palette=blue-green-yellow`. Skutečný vzhled a polarita barev konkrétního
panelu ještě vyžadují vizuální kontrolu; `i` přepíná polaritu panelu,
zatímco `n` přepíná motiv.

Nová zkouška SPI 4 MHz / mode 3 při cílovém intervalu 100 ms naměřila
běžné snímky přibližně 0,25–0,26 s (asi 4 snímky/s), oproti přibližně
0,85–0,87 s při 1 MHz. Časy celé inicializace se do tohoto srovnání
nepočítají. Na závěr bylo obnoveno 4 MHz, tmavý motiv a RX text.
Po vypnutí inverze panelu uživatel potvrdil funkční fyzické zobrazení při
4 MHz. Příkaz `1` zůstává dostupný pro návrat na pomalejší 1 MHz.

Na připojené desce byl přes USB potvrzen běh při SPI 1 MHz / mode 3,
přepnutí RTTY/CW, stav pauzy a posun vodítek o 10 Hz. Na závěr bylo
obnovené RTTY s nulovým posunem, rozlaďováním zapnutým a pauzou vypnutou.
Běžný snímek trvá přibližně 0,68–0,72 s (asi 1,4 snímku/s); úplná
změna scény s předvýpočtem historie trvá přibližně 3 s. Port je po kontrole
zavřený. Nové grafické rozložení zatím čeká na vizuální posouzení uživatelem.

Dne 30. 11. 2026 uživatel potvrdil funkční obraz původního testu po nahrání varianty
se SPI 500 kHz, mode 3 a delším čekáním při inicializaci panelu.
Napájení je podle uživatele 3,3 V, propojovací vodiče mají přibližně 10 cm,
TFT CS je na GND a BLK je připojený (konkrétní způsob připojení BLK
nebyl upřesněný). Inverze je zapnutá, orientace 1 (320 × 240).
V mode 0 byl dříve hlášen převážně šedý obraz. Jednotlivé vlivy napájení,
BLK, rychlosti, SPI režimu a startovacích prodlev nebyly izolovaně ověřené.
První nahrání na připojené ESP32-D0WD s 16 MB flash bylo ověřeno 30. 11. 2026
přes `/dev/cu.usbserial-130`, včetně kontroly hashů a odpovědi na sériový
příkaz `?`: 320 × 240, orientace 1, SPI 8 MHz, mode 0, inverze zapnutá.
Při 921600 baud selhala komunikace; testovací prostředí proto používá
ověřenou rychlost nahrávání 115200 baud. Sériový port byl po kontrole zavřený.
Kontrolní překlad běžné aplikace `pio run -e impero32` narazil na existující
volání `adc_digi_controller_config` v `src/AdcMonitor.cpp`; nainstalované
jádro deklaruje `adc_digi_controller_configure`. ADC modul nebyl v rámci
tohoto testu měněný a samostatný TFT test ho nepoužívá.

## Podklady

- [Ovladač Adafruit ST7789](https://github.com/adafruit/Adafruit-ST7735-Library)
- [Adafruit SPITFT: CS = -1 při připojení CS na GND](https://github.com/adafruit/Adafruit-GFX-Library/blob/1.12.1/Adafruit_SPITFT.cpp)
- [ESP32 GPIO a omezení pinů](https://docs.espressif.com/projects/esp-idf/en/stable/esp32/api-reference/peripherals/gpio.html)
