# SUCKBOXX — suunnitteludokumentti

> Tila: **firmware-toteutus käynnissä simulaattori edellä** (roadmap §11). Mikään ei ole lukittu
> ennen kuin se on merkitty päätöslokiin (§5) tunnuksella ja päivämäärällä. Kaikki päätökset ovat
> kiinni. Kohdemoottori on Honda BF50A (D6); ennen letkuadapterien tilausta on vielä
> varmistettava synkronointitulppien kierre.
>
> | dokumentti | sisältö |
> |-----|-----|
> | tämä | päätökset, perustelut, käytösmatriisi, vaiheistus |
> | [docs/kayttoohje.md](docs/kayttoohje.md) | **käyttöohje mekaanikolle:** turvallisuus, kytkentä, näytön tilat, kalibrointi, huoltosivu |
> | [docs/rauta.md](docs/rauta.md) | anturivalinta, kytkentä, mitoitus, pinnijako, PCB |
> | [docs/hankinnat.md](docs/hankinnat.md) | osaluettelo, tilauskoodit, mitä *ei* kannata ostaa |
> | [docs/firmware.md](docs/firmware.md) | firmware-arkkitehtuuri, moduulit, rajapinnat, web-API |
> | [docs/jatko.md](docs/jatko.md) | M1/M2:n tila ja avoimet katselmointihavainnot (jatko pöytäkoneella) |
> | [docs/ideat.md](docs/ideat.md) | Aivoriihi: mihin laite voisi pystyä (ideat ryhmiteltynä, TOP 7, vaatimukset roadmapille) |
> | [Suckboxx.md](Suckboxx.md) | lähtöaineisto: vapaamuotoinen spec + Geminin luonnos |
> | [tools/](tools/) | mitoituslaskennat — kaikki luvut näissä dokumenteissa tulevat näistä |

---

## 1. Mikä tämä on

Kolmen alipaineanturin mittalaite, joka kertoo mekaanikolle **(a)** ovatko kolmisylinterisen
nelitahtiperämoottorin kaasuttimet/kaasuläpät synkronissa ja **(b)** millä kierrosluvulla moottori käy —
ilman erillistä rpm-anturia.

Yhden lauseen missio, johon jokainen ominaisuus pitää pystyä perustelemaan:

> **Mekaanikko näkee yhdellä silmäyksellä, mitä ruuvia pitää kääntää ja mihin suuntaan.**

Kaikki muu (dataloggaus, NMEA 2000, EFI-esikäsittely) on pivot, ei MVP. Ne eivät saa vaikuttaa
MVP:n rakenteeseen muuten kuin siten, ettei niitä suljeta pois.

---

## 2. Vahvistetut fysikaaliset reunaehdot

Laskettu `tools/mitoitus.py`:llä, ei arvattu. Kaikki luvut 3-sylinteriselle nelitahtimoottorille.

### 2.1 Signaalin taajuus

Yksi sylinteri imaisee kerran kahta kampiakselin kierrosta kohti → **f_kanava = rpm / 120**.

| rpm | kanavan pulssitaajuus | jakso | imusarjan yhteistaajuus |
|-----|-----|-----|-----|
| 500 (kylmä joutokäynti) | 4,2 Hz | 240 ms | 12,5 Hz |
| **800–900 (tavoite)** | **6,7–7,5 Hz** | **133–150 ms** | **20,0–22,5 Hz** |
| 3000 | 25 Hz | 40 ms | 75 Hz |
| 6000 (täysi kaasu) | 50 Hz | 20 ms | 150 Hz |

### 2.2 Näytteenottovaatimus

Aaltomuodon rekonstruktioon tarvitaan ≥ 20 näytettä/jakso, ei pelkkää Nyquistia:

- joutokäynnillä (6,7 Hz) riittäisi **~135 SPS/kanava**
- täydellä kaasulla (50 Hz) tarvitaan **~1000 SPS/kanava**

### 2.3 Putkiresonanssi — se "urkupilli"

Letku + anturin kuollut tilavuus muodostaa resonaattorin. 3 mm sisähalkaisijan letkulla:

| letku | ¼-aaltoresonanssi | Helmholtz |
|-----|-----|-----|
| 0,5 m | 180 Hz | 215 Hz |
| 1,0 m | 90 Hz | 152 Hz |
| 2,0 m | 45 Hz | 108 Hz |

**Hyvä uutinen:** joutokäynnin hyötysignaali (6,7 Hz) ja resonanssi (90–215 Hz) ovat 10–30-kertaa
erillään taajuudessa. Suodatus on siis helppoa — *kunhan resonanssia ei päästetä aliasoitumaan*.

**Huono uutinen:** resonanssitaajuus riippuu letkun pituudesta. 10 cm pituusero 1 m letkussa siirtää
resonanssia 9 %. Jos kanavien letkut eroavat, kanavat eivät ole vertailukelpoisia — ja koko laitteen
ainoa tehtävä on vertailla kanavia. → **Vaatimus R1** (§6).

### 2.4 Mitta-alue

| tila | absoluuttinen | gauge |
|-----|-----|-----|
| moottori sammuksissa | 101 kPa | 0 |
| joutokäynti, keskiarvo | ~46 kPa | −55 kPa |
| joutokäynti, pulssin pohja | ~26 kPa | −75 kPa |
| täysi kaasu | ~93 kPa | −8 kPa |
| pulssin huippu (paluuaalto) | ~106 kPa | +5 kPa |

Tarve: **20–110 kPa absoluuttista**.

---

## 3. Kriittiset löydökset — asiat jotka lähtöaineistossa ovat pielessä

### 3.1 🔴 HX710B ei kelpaa tähän. Kahdesta erillisestä syystä.

**Syy 1 — mitta-alue on väärä.** Moduuli on 0–40 kPa. Mittaamme aluetta 20–110 kPa absoluuttista
eli −80…+9 kPa gauge. Anturi ei kata mitään osaa tarvittavasta alueesta. Se on suunniteltu
vesipatsaan korkeuden mittaamiseen (0–4 m vettä), ei imusarjan alipaineeseen.

**Syy 2 — näytteenotto on 1–2 kertaluokkaa liian hidas.** HX710B on HX711-sukuinen 24-bit
ΔΣ-mittausvahvistin, jonka ulostulo on 10 SPS tai 40 SPS:

| | 800 rpm (6,7 Hz) | 6000 rpm (50 Hz) |
|---|---|---|
| 10 SPS | **aliasoituu** | **aliasoituu** |
| 40 SPS | 6 näytettä/jakso (liian karkea) | **aliasoituu** |

24 bittiä resoluutiota on tässä täysin hyödytöntä — meiltä ei lopu resoluutio kesken, meiltä loppuu
*aika*. Tämä on klassinen vaihtokauppa väärään suuntaan.

> **Kysymys sinulle:** onko näitä jo ostettu? Ne eivät mene hukkaan — HX710B on erinomainen
> esim. vesisäiliön pinnankorkeuteen. Mutta tähän tarvitaan toinen anturi.

**Mitä tilalle:** ratiometrinen analoginen MAP-anturi, esim. **MPX4115A / MPXH6115A**
(15–115 kPa abs, 0,2–4,8 V, vasteaika ~1 ms) tai auton 1-bar MAP (GM/Bosch — halvempi, kestää
öljysumua, mutta isompi ja vaatii oman liittimen). Analoginen ulostulo → näytteenottotaajuuden
päätämme *me*, ei anturi.

### 3.2 🟡 Anti-alias-suodatin puuttuu luonnoksesta kokonaan

Tämä on koko projektin tärkein yksittäinen rautadetalji. Resonanssi soi 90–215 Hz:ssä. Jos
näytteistämme ilman analogista alipäästösuodinta, resonanssi taittuu hyötykaistalle ja on sen
jälkeen **poistamattomissa millään digitaalisella suodattimella** — data on jo pilalla.

Korjaus on triviaali: RC-alipäästö jokaiseen kanavaan ennen ADC:tä. Yksi vastus + yksi kondensaattori.
Se on myös sama komponentti kuin jännitteenjaon alaosa, jos anturi on 5 V. Käytännössä ilmainen.

Perinteinen mekaaninen synkronointimittari tekee saman asian pneumaattisesti neulaventtiilillä
(kuristus + tilavuus = alipäästö). Me emme saa kuristaa letkua, koska tarvitsemme pulssin muodon
rpm-laskentaan — joten sama suodatus tehdään sähköisesti, pulssin *jälkeen*.

### 3.3 🟡 Luonnos vertailee "alipainearvoja" määrittelemättä mitä se tarkoittaa

Tämä on se PlantMeister-ansa. Luonnoksessa lukee "kolme pystypalkkia" ja "kun yläreunat ovat samalla
tasolla, kaasuttimet ovat synkronoitu". Mutta **minkä luvun** korkeutta palkki näyttää?

Keskiarvo, minimi, maksimi, huippu–huippu ja integraali ovat viisi eri lukua, jotka voivat olla
keskenään eri mieltä siitä, mikä kanava on "matalin". Jos tätä ei päätetä nyt, se päätetään
vahingossa ensimmäisessä koodirivissä ja perutaan kuukauden päästä. → **D1** (§5).

### 3.4 🟡 Absoluuttisten arvojen näyttäminen on käytettävyysansa

Kun mekaanikko kääntää yhtä kaasutinta, moottorin **kierrosluku muuttuu**. Alipaine riippuu
kierrosluvusta. Siis *kaikki kolme palkkia liikkuvat*, vaikka vain yhtä säädettiin. Säätäjä ei
näe tekemänsä muutoksen vaikutusta, koska yhteismuotoinen liike hukuttaa sen.

Tämä on todennäköisesti se, mikä ratkaisee onko laite parempi vai huonompi kuin 50 € mekaaninen
mittari. → **D3** (§5).

### 3.5 🟢 Mitä luonnoksessa on oikein

ESP32 + Wi-Fi AP + web-UI on hyvä valinta: ei sovellusasennusta, ei näyttöä laitteeseen, halpa.
Pivot-analyysi on realistinen ja pivotit ovat aidosti saavutettavissa samalla raudalla. RPM-johto
alipainepulsseista on oikein laskettu (2 kierrosta / imutahti).

---

## 4. Mielipide: mikä tässä on helppoa ja mikä vaikeaa

Olet oikeassa siinä, ettei mittari ole monimutkainen — **mutta vaikeus ei ole siellä missä sitä
yleensä etsitään.**

| osa-alue | vaikeus | miksi |
|-----|-----|-----|
| Elektroniikka | **helppo** | 3 analogista anturia, jakaja, RC, buck. Ei mitään uutta. |
| Firmware / DSP | **helppo** | Signaali ja häiriö ovat kaukana toisistaan taajuudessa. ESP32 on 10× ylimitoitettu tähän. |
| Verkko / UI | **helppo** | Ratkaistu ongelma, kirjastot olemassa. |
| **Mekaniikka (letkut, liitokset, tiiveys)** | **vaikea** | Määrää mittauksen pätevyyden. Ei korjattavissa ohjelmistolla. |
| **Määrittely: mitä "synkronissa" tarkoittaa** | **vaikein** | Ei ole teknistä oikeaa vastausta — se on tuotepäätös. Ja se on juuri se, mikä PlantMeisterissä jäi tekemättä. |

Toisin sanoen: riski ei ole se, ettei laite toimisi. Riski on, että laite toimii täydellisesti ja
näyttää numeroita, joista ei osaa säätää mitään.

---

## 5. Päätösloki

Jokainen päätös saa tunnuksen, perustelun ja päivämäärän. Tämä taulukko on projektin tärkein
tiedosto: jos jokin käytös on epäselvä myöhemmin, vastaus on täällä tai sitä ei ole päätetty.

### D1 — Kanavan "lukema" ✅ PÄÄTETTY 9.8.2026

**Säätöluku on keskiarvo yli syklin.** Minimi (syvin pohja) ja huippu–huippu lasketaan ja
näytetään **diagnostiikkana**, mutta ne eivät ohjaa säätöä.

*Perustelu:* keskiarvo mittaa sylinterin läpi kulkevaa ilmamassaa (virtaus ∝ paine-ero kaasuläpän
yli) eli sitä suuretta, jota kaasuttimien synkronoinnilla oikeasti tasataan. Se on myös se, mitä
mekaaniset mittarit näyttävät vaimennettuna — vuosikymmenten mekaanikkokokemus on kertynyt
tulkitsemaan tätä lukua. Minimi on herkempi sylinterikohtaisille eroille, mutta se mittaa
sylinterin *kuntoa* (venttiilit, tiiviys, puristus), ei kaasuläpän asentoa; sen nostaminen
säätöluvuksi houkuttelisi korjaamaan kaasuttimella jotain, joka ei ole kaasuttimessa.

*Seuraus:* kolme lukua per kanava on halpaa laskea. Yksi **säätöohje** — se on kallis, ja niitä on
tasan yksi.

### D2 — Toleranssi ✅ PÄÄTETTY 9.8.2026

**Absoluuttinen kynnys `spread` = max(Δ) − min(Δ) -luvulle:**

| spread | tila |
|-----|-----|
| ≤ **1,5 kPa** | 🟢 synkronoitu |
| ≤ **3,0 kPa** | 🟡 lähellä, säätöä varaa |
| > 3,0 kPa | 🔴 ei synkronissa |

*Perustelu:* vastaa yleistä synkronointiohjeistusta (±1–2 cmHg ≈ 1,3–2,7 kPa). Absoluuttinen
kPa-kynnys suhteellisen sijaan, koska synkronointi tehdään joutokäynnillä eikä alipaine ehdi
muuttua merkittävästi, ja koska kPa-luku on vertailukelpoinen muihin mittareihin ja
valmistajan huolto-ohjeisiin.

*Mittaustekninen kate:* resoluutio keskiarvolla N=16 on 0,046 kPa, eli 30× kynnystä tarkempi.
Kynnys ei ole mittauksen rajoittama. **Mutta:** anturin oma tarkkuus on ±2 kPa, joten
kalibroimaton laite ei voi täyttää tätä kynnystä lainkaan → R4.

*Nämä ovat lähtöarvoja.* S5a:n mukaan molemmat kynnykset ovat ajonaikaisesti säädettäviä, ja
lopulliset luvut asetetaan vaiheessa 4 nauhoitetun datan perusteella.

*Hondan raja (D16, 31.10.2026):* BF40A/BF50A:n synkronoinnin raja on 20 mmHg ≈ 2,67 kPa (B,
[docs/bf50a-huoltotiedot.md](docs/bf50a-huoltotiedot.md)). Se osuu keltaiselle kaistalle
(1,5–3,0 kPa), joten D2:n rajoja ei muuteta: vihreä on tiukempi kuin Hondan vaatimus ja täyttää
sen aina, keltainen vain, jos spread on alle 2,67 kPa.

### D3 — Näyttötapa ✅ PÄÄTETTY 9.8.2026

**Poikkeama valitusta master-kanavasta.** Nolla = master. Muut kaksi kanavaa näytetään
poikkeamana siitä, etumerkillä, ja UI kertoo säätösuunnan sanallisesti.

*Perustelu:* vastaa fyysistä säätötyötä — kaasutinsäädössä yhtä läppää ei yleensä voi säätää, ja
muut tuodaan siihen. Kumoaa myös §3.4:n ansan: kun kierrosluku ajautuu säädön aikana, yhteismuotoinen
liike katoaa erotuksesta ja mekaanikko näkee vain oman muutoksensa vaikutuksen.

*Seuraus:* master on valittava UI:sta → ks. **D7**.

### D4 — Anturi ✅ PÄÄTETTY 9.8.2026

**`XGZP6847A100KPGN33`** (CFSensor): analoginen, gauge −100…0 kPa, **3,3 V**, DIP6, letkunipalla.
Kolme kappaletta samasta erästä. HX710B:t (jo ostetut) siirtyvät muuhun käyttöön.

*Perustelu:* kolme ratkaisevaa etua, ks. [docs/rauta.md](docs/rauta.md) §1.1.
Lyhyesti: **3,3 V natiivi** poistaa jännitteenjaon kokonaan (ulostulo 0,2–2,7 V menee suoraan
ESP32:n ADC:hen); **gauge-alue** ei tuhlaa mitta-aluetta ilmanpaineen offsettiin, jolloin
herkkyydeksi tulee 25 mV/kPa; ja **saatavuus** on nykytuotantoa toisin kuin MPX4115AP:n, joka on
Motorola-aikainen osa ja ainakin yhdellä jälleenmyyjällä lopetetuksi merkitty.

*Tunnustettu rajoitus:* `GN`-versio saturoituu 0 kPa:ssa, eli positiivinen paluuaaltohuippu
leikkautuu. Hyväksytty, koska leikkautuminen on sama kaikissa kanavissa (D3:n erotus säilyy
pätevänä), joutokäynnillä painetta ei ole nollan yläpuolella, ja saturaatio on havaittavissa →
UI voi varoittaa. Vaihto-osa `XGZP6847A100KPGPN33` (−100…+100 kPa) on **pinnikompatibeli**, joten
tämä ei lukitse PCB:tä. → **H1**.

### D8 — Ohjainkortti ✅ PÄÄTETTY 9.8.2026

**ESP32-WROOM-32 (classic), ei S3.** Valinta tehdään ADC:n takia: classicin ADC1 on tähän
käyttöön paremmin tunnettu, ja siinä on I²S-DMA-reitti ajastettuun näytteenottoon varalla, jos
`analogRead`-pohjainen 1 kHz osoittautuu jitteriseksi.

*Pakotettu seuraus:* **ADC2 ei toimi Wi-Fin ollessa päällä**, ja MVP on Wi-Fi AP → kaikkien
kolmen kanavan on oltava ADC1:ssä. Pinnit GPIO34/35/36 (+ GPIO39 kiskomonitorille), kaikki
input-only. Ks. [docs/rauta.md](docs/rauta.md) §2.2.

### D5 — MVP:n rajaus ✅ PÄÄTETTY 9.8.2026

**Suoraan synkronointinäyttö.** Rauta → Wi-Fi AP → web-UI. Erillistä nauhoitinvaihetta ei tehdä.

*Perustelu:* käyttäjän päätös. Nopein tie näkyvään tulokseen ja todelliseen käyttöön.

*Tunnustettu vaihtokauppa:* suodatuksen ja kynnysten ensimmäinen versio perustuu laskettuun
oletukseen signaalin muodosta (§2), ei mitattuun. Se on hyvin perusteltu oletus, mutta oletus silti.

*Kaksi seurausta, jotka tämä pakottaa arkkitehtuuriin:*

- **S5a — Kaikki kynnykset ja suodatinvakiot ajonaikaisesti säädettäviä.** Ei `#define`-vakioita
  koodissa. Ne *tullaan* säätämään ensimmäisen moottorikäynnin aikana, ja jokainen uudelleenkäännös
  laiturilla on kallis. Web-UI:hin huoltosivu, arvot NVS:ään.
- **S5b — Raakadatan rengaspuskuri alusta asti** (R3). Firmware pitää muistissa viimeiset ~10 s
  raakanäytteitä (toteutus ~8,2 s: 8192 näytettä × 8 tavua = 64 kt staattista DRAMia, johon
  rengas on mitoitettu, [docs/firmware.md](docs/firmware.md) §4.5); UI:ssa on "Tallenna" → CSV. Maksaa muutaman kilotavun RAM:ia ja yhden
  reitin, mutta säilyttää mahdollisuuden analysoida oikeaa dataa jälkikäteen — eli sen ainoan
  hyödyn, joka erillisestä nauhoitinvaiheesta olisi saatu. **Ilman tätä ensimmäinen moottorikäynti
  ei tuota mitään pysyvää tietoa signaalista.**

### D6 — Kohdemoottori ✅ PÄÄTETTY 30.10.2026 (kierre varmistettava)

**Honda BF50A, n. 2004.** Kolme erillistä kaasutinta, imusarjassa valmiit synkronointitulpat:
**5 × 10 mm:n ristipääruuvi ja 5 mm:n tiiviste** (B, D16). Kierteen nousu on *varmistettava
ennen adapterien tilausta* (oletus M5 × 0,8, ks. alla). Alkuperäinen arvio 30.10.2026 oli
"todennäköisesti M6".

Lähteet ja luotettavuusluokat (A = Honda, B = huoltolähde, C = foorumi):
[docs/bf50a-huoltotiedot.md](docs/bf50a-huoltotiedot.md) (verkosta 31.10.2026, ei korvaa
Hondan korjaamokäsikirjaa).

*Seuraukset:*

- **Tyhjäkäynti 950 ± 50 rpm vapaalla** (A, Carburetion Manual s. 7-3; D16). Omistajan tieto
  30.10.2026 oli 850–950 rpm. Synkronointi tehdään tyhjäkäynnillä, aina samoilla kierroksilla
  (A + B), ja se on D12:n arvioikkunan (500–3000 rpm) sisällä. Simulaattorin oletus 850 rpm on
  Hondan alueen (900–1000 rpm) alapuolella, ja se säilyy tarkoituksella alueen alapuolisena
  testinä. DSP:n testit kattavat 600–3000 rpm, ja lukitus 850 rpm:llä vie noin 0,45 s.
- **Letkuliitos:** tulppa auki → messinkinen letkunippa (M5 × ⌀3 mm letkulle) ja 5 mm:n
  tiiviste tilalle. T-haaraa tai porausta ei tarvita. → [docs/hankinnat.md](docs/hankinnat.md) A5.
- **Kierteen varmistus:** irrota yksi tulppa ja mittaa (kierretulkki tai M5 × 0,8 -mutteri).
  Nousua ei löytynyt mistään lähteestä; M5:n ISO-karkea nousu 0,8 mm on päätelmä. Tiiviste
  on osaluettelossa "Washer, Sealing, 5mm" (90452-323-000), materiaali ei tiedossa.
- **Kaasuttimet, ei ITB:** yksi synkronointiruuvi per säädettävä kaasutin. **Kiinteä perus on
  No. 3 = alin kaasutin** (A + B, D16), joten masterin oletus on SYL 3 (D7). Säädettävät ovat
  No. 2 ja No. 1, tässä järjestyksessä, 1/8 kierrosta kerrallaan ja kaasu auki ja kiinni
  jokaisen säädön jälkeen (A + B). Ruuvin kiertosuuntaa ei löytynyt lähteistä: se testataan
  moottorilta 1/8 kierroksella mittarista, ja säätöohje sanoo yhä vain "avaa/sulje".
- **Tasauskanavat:** kaasuttimien väliset **SE-letkut** (rikastimen letkut) puristetaan kiinni
  mittauksen ajaksi (B, D16). Muista tasauskanavista ei ole tietoa. Simulaattorin
  `xtalk`-parametri kattaa molemmat vaihtoehdot; ensimmäinen nauhoitus (M6) näyttää, onko
  vuotopulsseja.
- **Koekäyttö:** huuhtelukupeilla vain tyhjäkäynti (A, Honda PCI54237: "Running the engine
  above idle speed can damage the water pump and overheat the engine."). Korotetut kierrokset
  vain testisäiliössä tai vesillä ([docs/moottoriajo.md](docs/moottoriajo.md) §2).

### D7 — Master-kanava ✅ PÄÄTETTY 9.8.2026

**Käyttäjän valittavissa UI:sta, oletus SYL 3** (D16, 31.10.2026; alun perin SYL 1). Valinta
säilyy NVS:ssä.

*Oletuksen peruste (D16):* BF50A:n kiinteä perus on alin kaasutin No. 3 (A: Honda Carburetion
Manual s. 7-13, "The bottom carburetor is the base carburetor"; B: "The No.3 carburetor is the
synchronization base carburetor"). Oletus on tarkistettu lähteistä mutta ei vielä moottorilta
([docs/bf50a-huoltotiedot.md](docs/bf50a-huoltotiedot.md) §3).

*Perustelu:* vastaa fyysistä säätötyötä — monessa moottorissa yhtä kaasuläppää ei voi säätää, ja
mekaanikko tietää kumpi se on. Nollataso pysyy paikallaan koko säädön ajan.

*Hylätty vaihtoehto ja miksi:* automaattinen "keskimmäinen kanava" olisi näyttänyt kätevältä,
mutta master vaihtuisi kesken säädön → nollataso hyppäisi ja mekaanikko menettäisi viitteen
juuri sillä hetkellä kun hän kääntää ruuvia. Sama ansa kuin §3.4:ssä, eri muodossa.

*Seuraus:* jos master itse on vialla (letku irti, anturivika), erotusnäkymä on merkityksetön →
käytösmatriisin rivi 12.


### D9 — Web-transport ✅ PÄÄTETTY 30.10.2026

**Server-Sent Events (push, 15 Hz) + REST-komennot**, kirjastona `ESPAsyncWebServer`
(esp32async 3.12.1) + `AsyncTCP` 3.5.0 (WP-13, 31.10.2026; alun perin 3.6.0 + 3.3.2).

*Perustelu:* bring-up-firmwaren 2 Hz:n kysely on liian hidas säätämiseen — ruuvin kääntäjä
tarvitsee 10–20 Hz. Data kulkee lähes pelkästään laitteelta puhelimeen, joten WebSocketin
kaksisuuntaisuutta ei tarvita; SSE yhdistää selaimessa automaattisesti uudelleen ja on
mockattavissa PC:llä pelkällä Pythonin standardikirjastolla. Asynkroninen palvelin ei pysäytä
pääsilmukkaa yhden asiakkaan ajaksi kuten Arduinon `WebServer`.

### D10 — Rivit 1 ja 8 yhdistetään ✅ PÄÄTETTY 30.10.2026

**"Moottori sammuksissa" ja "kaikki letkut irti" ovat sama tila** (`NoSignal`): *"Ei
alipainesignaalia — moottori sammuksissa tai letkut irti."*

*Perustelu:* ne ovat mittauksen kannalta erottamattomat. Irrotettu letku näkee ilmanpaineen
eikä pulssia, täsmälleen kuten sammunut moottori — laitteella ei ole muuta tietoa siitä, käykö
moottori. Automaattinen nollaus (rivi 1) on turvallinen molemmissa, koska molemmissa anturi
näkee ilmanpaineen.

*Kynnys:* `off_kpa` = **5 kPa** (ei 2 kPa), koska tila on tunnistettava myös **ennen**
nollausta, jolloin anturin oma ±2 kPa virhe on vielä mukana. Käyvä moottori on −55 kPa:ssa, joten
marginaali on reilu. Rivin 6 letkuvika käyttää omaa kynnystään `hose_off_kpa` = 2 kPa
(kalibroitu arvo) — §8:n huomautus kahdesta eri merkityksestä on näin ratkaistu.

### D11 — Kalibroinnin portitus ✅ PÄÄTETTY 30.10.2026

**Ilman tämän käynnistyksen nollausta laite ei koskaan näytä vihreää** (enintään 🟡 +
"kalibroimaton"). **Puuttuva vahvistuskalibrointi** näytetään vain varoituksena (rivi 11).

*Perustelu:* R4:n ±2 kPa:n virhe on pääosin offsetia, jonka automaattinen nollaus poistaa.
Nollauksen jälkeen jäljelle jää vahvistusero; 1 %:n gain-ero −55 kPa:ssa on 0,55 kPa, eli alle
D2:n vihreän rajan. Jos vihreä kiellettäisiin myös ilman vahvistuskalibrointia, laite olisi
käyttökelvoton ennen T-haara-kalibrointia — ja se vaatii tarvikkeita, joita laiturilla ei ole.

### D12 — Synkronointiarvion kierroslukuikkuna ✅ PÄÄTETTY 30.10.2026

**Arvio (🟢🟡🔴) annetaan välillä 500–3000 rpm**, kun käynti on ollut vakaa ≥ 3 s.

*Perustelu:* §8 määritteli rivit 3–4 välille 600–1200 rpm ja rivin 9 yli 3000 rpm:lle, jolloin
väli 1200–3000 jäi määrittelemättä. Osa huolto-ohjeista synkronoi korotetulla joutokäynnillä,
joten väliä ei kannata kieltää. Alle 500 rpm käynti on sammumassa → `Unstable`. Molemmat rajat
ovat S5a:n mukaan säädettävissä.

### D13 — MVP:n käyttötapa ja RPM ✅ PÄÄTETTY 30.10.2026

**Satunnainen huoltotyökalu, virta USB-virtapankista. RPM kuuluu MVP:hen.**

*Perustelu:* käyttäjän päätös. Pysyvä veneasennus arvioidaan uudelleen raudan kehittyessä.
Seuraukset: [docs/rauta.md](docs/rauta.md) §5:n 12 V:n suojausketju (sulake, TVS,
napaisuussuoja, buck) siirtyy pysyvän asennuksen vaiheeseen; protolevyn 5 V tulee
devkitin USB:stä, ja anturi-LDO (R6) syötetään devkitin 5 V -pinnistä. RPM lasketaan
jaksonajasta, mikä toimii yhtä hyvin 3,3 V:n ja 5 V:n anturiversiolla — rauta.md §1.6:n
perustelu "pulssin muotoa ei tarvita RPM:ää varten" pitää siis paikkansa vain siltä osin, että
jakson*aika* riittää; RPM ei ole pois MVP:stä.

### D14 — Simulaattori ensin ✅ PÄÄTETTY 30.10.2026

**Firmware rakennetaan moottorisimulaattorin varaan**, joka tuottaa samaa mV-dataa kuin oikea
rauta (pulssit, resonanssi, kohina, ristivuoto, anturivirheet, vikatilat). Laite käynnistyy
simulaattorilähteellä, kunnes XGZP-anturit on kytketty; lähde vaihdetaan huoltosivulta.

*Perustelu:* käyttäjän päätös. Koko signaalinkäsittely, käytösmatriisi, kalibrointi ja UI
voidaan toteuttaa ja testata ilman antureita ja ilman moottoria (D6). Simulaattorin totuusarvot
(todellinen keskiarvo, rpm) tekevät jokaisesta käytösmatriisin rivistä automaattisen testin.
HX710B-lähde säilyy penkkitestiin, mutta se ei tuota syklejä (10 SPS, §3.1).

### D15 — Avoimet kynnykset ja nimet ✅ PÄÄTETTY 31.10.2026 (kohdat 2 ja 5 alustavasti)

Omistaja delegoi [docs/jatko.md](docs/jatko.md):n "Avoimet 5" -kohdan päätökset
orkestroijalle, ja orkestroija päätti ne:

1. **Rivin 7 rajat 150 / 2950 mV** (`fault_lo_mv` / `fault_hi_mv`, ennen 100 / 3150).
   *Perustelu:* ADC lukee eFusen mukaan 142–3150 mV, joten vanhat rajat laukesivat vain liiman
   raw 0 / 4095 → 0 / 3300 mV -koodauksella. Uudet rajat ovat ADC:n lukualueen sisällä ja anturin
   laillisen alueen ulkopuolella: −100…0 kPa = 200…2700 mV, tarkkuus ±2 %FSS = ±50 mV
   ([docs/rauta.md](docs/rauta.md) §1.2, §1.4). Yläraja on 200 mV (8 kPa) ilmanpaineen
   pahimman lukeman (2750 mV) ja 224 mV mitatun ylipaineen (+1,2 kPa = 2726 mV) yläpuolella.
   Alaraja on 50 mV nimellisen täyden alipaineen (−100 kPa = 200 mV) alapuolella; sama raja
   osuu anturin −2 %FSS:n pahimpaan tapaukseen (150 mV, ei vielä vika). Joutokäynnin syvin
   alipaine (−88 kPa = 500 mV, `config.h`) jää 300–350 mV:n päähän. Lisäksi lukeman on pysyttävä
   rajan ulkopuolella yhtäjaksoisesti `fault_hold_s` (1 s).
   *Seuraus:* laite, jonka NVS:ssä on tallennettu konfiguraatio, pitää vanhat 100 / 3150 mV,
   kunnes asetukset palautetaan oletuksiin huoltosivulta tai rajat muutetaan käsin.
2. **WP-9:n kynnykset:** `hose_hyst_kpa` 0,2 kPa (rivi 6), `drift_tau_s` 0,5 s (rivi 5) ja
   `zero_settle_kpa` 0,1 kPa / 1 s (rivi 1 ja nollaus). §8:n riveille 1 ja 5 on lisätty
   tarkenteet. Arvot tarkistetaan ensimmäisestä moottorinauhoituksesta.
3. **Snapshotin `ch[i].cond`-nimet** hyväksytään sellaisinaan: `ok`, `sat`, `idle`,
   `no_pulse`, `hose`, `blocked`, `sensor` ([docs/firmware.md](docs/firmware.md) §5). `sat` ei
   peitä sylinterikorttia: kortti näyttää lukeman kuten `ok`-arvolla, ja leikkautuminen näkyy
   SATUROITUU-lippuna ja huoltosivun taulukossa ("pulssi · leikkautuu").
4. **HX710B-lähde säilyy penkkitestilähteenä** (D14), eikä sitä poisteta
   ([docs/roadmap.md](docs/roadmap.md) P0).
5. **Moottoriajon pöytäkirjan rajat** H1:lle, riville 9 ja D2:lle
   ([docs/moottoriajo.md](docs/moottoriajo.md) §6.1, §6.3, §6.4) hyväksytään sellaisinaan.
   Ne tarkistetaan ensimmäisestä ajosta.
6. **Kalibroimattomana annetaan ruuvineuvo** (rivit 4a/4b, nykyinen käytös WP-4:stä lähtien).
   D11 kieltää vain vihreän. *Perustelu:* nollaus on ajopöytäkirjassa ennen käynnistystä, ja
   automaattinen nollaus tekee sen sammutuksen jälkeen; neuvon piilottaminen olisi uusi
   käytös ilman laitetestiä. Riski: anturien ±2 kPa:n offsetit voivat yksinään tuottaa
   AVAA/SULJE-neuvon, kunnes nollaus on tehty (S1-katselmus, löydös 1). Lisätty 31.10.2026
   iltapäivällä.

### D16 — BF50A:n huoltotiedot lähteistä ✅ PÄÄTETTY 31.10.2026 (tarkistettava moottorilta)

Verkkotutkimus 31.10.2026 löysi BF50A:n synkronointitiedot lähteineen ja luotettavuusluokkineen
(A = Honda, B = huoltolähde, C = foorumi): [docs/bf50a-huoltotiedot.md](docs/bf50a-huoltotiedot.md).
Omistajan delegoinnin (D15) nojalla orkestroija päätti:

1. **Masterin oletus SYL 3** (D7, ennen SYL 1). *Peruste:* alin kaasutin No. 3 on synkronoinnin
   perus, eikä siinä ole synkronointiruuvia (A: Honda Carburetion Manual s. 7-13; B). Laitteen
   SYL-numerot vastaavat Hondan kaasutinnumeroita, kun letkut kytketään niin (No. 1 ylin).
   *Seuraus:* laite, jonka NVS:ssä on tallennettu konfiguraatio, pitää masterin SYL 1:ssä, kunnes
   asetukset palautetaan oletuksiin tai master vaihdetaan. Moottoriajon ja käyttöohjeen
   tarkistuslistoilla on siksi kohta "varmista, että master on SYL 3".
2. **D6:n tiedot:** tulppa 5 × 10 mm ja 5 mm:n tiiviste (B), nousu varmistettava; tyhjäkäynti
   950 ± 50 rpm vapaalla (A); SE-letkut puristetaan kiinni mittauksen ajaksi (B); huuhtelukupeilla
   vain tyhjäkäynti (A). Simulaattorin oletus 850 rpm jää Hondan alueen alapuolelle tarkoituksella.
3. **D2 ennallaan:** Hondan raja 20 mmHg ≈ 2,67 kPa (B) on keltaisella kaistalla (1,5–3,0 kPa).

*Avoinna:* ruuvien kiertosuunta (ei löytynyt), kierteen nousu, kaasutinnumeroiden ja SE-letkujen
fyysinen tarkistus sekä alkuperäinen korjaamokäsikirja (bf50a-huoltotiedot.md §3).

---

## 6. Vaatimukset (kertyvä lista)

- **R1** — Kaikkien kolmen letkun on oltava **identtiset**: sama sisähalkaisija, sama pituus ±2 cm,
  sama materiaali. Poikkeama siirtää kanavan resonanssia ja tekee kanavista vertailukelvottomia.
  Tämä on mekaaninen vaatimus, jota ohjelmisto ei voi korjata.
- **R2** — Analoginen anti-alias-suodatin jokaiseen kanavaan ennen ADC:tä. Ks. §3.2.
- **R3** — Laitteen on kyettävä nauhoittamaan raakadataa myöhempää offline-analyysiä varten.
  Perustelu: §7.
- **R4** — Kanavien keskinäinen tarkkuus on tärkeämpi kuin absoluuttinen tarkkuus. Yhteismuotoinen
  virhe (kaikki kolme lukevat 3 kPa liikaa) ei haittaa; kanavien välinen virhe pilaa mittauksen.
  → kaksipistekalibrointi kanavien *keskinäiseksi*, ks. [docs/rauta.md](docs/rauta.md) §7.
  Anturin oma tarkkuus on ±2 kPa, eli **kalibroimaton laite voisi näyttää 4 kPa eroa täysin
  synkronoidulla moottorilla** — enemmän kuin koko D2-toleranssi. Kalibrointi ei ole valinnainen.
- **R5** — Kotelo ei saa olla ilmatiivis. Gauge-anturin nollareferenssi on kotelon sisäilma
  (anturissa on tasausreikä kyljessä). Tiiviissä kotelossa lämpötilan muutos siirtää kaikkien
  kanavien nollaa **hiljaa ja yhteismuotoisesti** — juuri niin, ettei D3:n erotusnäkymä paljasta
  sitä. Tarvitaan paineentasauselementti.
- **R6** — Anturit saavat käyttöjännitteensä omasta LDO:sta, ei ESP32-devkitin kiskolta. Anturi on
  ratiometrinen, ja 50 mV:n dippi kiskossa = **2,0 kPa virhe** absoluuttiseen lukemaan. Wi-Fi-lähetys
  tuottaa juuri sen kokoluokan piikkejä. Erotusnäkymä kestää tämän, absoluuttinen lukema ei.

---

## 7. Etenemisjärjestys

> **Päivitys 30.10.2026:** toteutusjärjestys on nyt §11:n roadmap (D14: simulaattori ensin).
> Tämä luku säilyy alkuperäisenä vaiheistuksena.

D5:n mukaisesti mennään suoraan synkronointinäyttöön. Nauhoitinvaihetta ei ole, mutta S5b
(rengaspuskuri) tuo saman tiedollisen hyödyn ensimmäisestä moottorikäynnistä.

**Vaihe 0 — Päätökset ja hankinnat.** ✅ **valmis lukuun ottamatta D6:ta.** D1–D5, D7, D8
kirjattu; rautasuunnitelma ja BOM valmiit ([docs/rauta.md](docs/rauta.md),
[docs/hankinnat.md](docs/hankinnat.md)). Kaikki muu on tilattavissa, mutta **D6 (kohdemoottori)
estää letkuadapterien hankinnan** — ja siten mittaamisen.

**Vaihe 1 — Rauta protolevylle.** ✅ päätetty 9.8.2026: reikälevy, ei PCB. Johdotustaulukko on
[docs/rauta.md](docs/rauta.md) §6.6. Perustelu: §6.5 — kolme rautakysymystä (H1 anturin alue,
H2 riittääkö ADC, H3 kotelo) ratkeavat vasta ensimmäisellä moottorikäynnillä, ja ne kaikki
pakottaisivat toisen levykierroksen.

**Vaihe 2 — Firmware, alhaalta ylös.**
1. ADC-luku 1 kHz × 3 kanavaa + desimointi 16 → 62,5 Hz
2. Rengaspuskuri + `/api/raw.csv` (S5b) — **tämä ennen UI:ta**, se on ensimmäisen
   moottorikäynnin ainoa pysyvä tuotos
3. Syklintunnistus ja D1:n keskiarvo, min, huippu–huippu
4. RPM jaksonaikamittauksella + sykli-syklittäinen hajonta
5. Kalibrointi (R4) ja NVS-tallennus
6. Wi-Fi AP + web-UI, D3:n erotusnäkymä
7. Huoltosivu: kaikki kynnykset ja suodatinvakiot säädettävissä (S5a)

**Vaihe 3 — Ensimmäinen moottorikäynti.** Tavoite kaksijakoinen: (a) toimiiko mittari,
(b) **nauhoita raakadata talteen.** Ilman (b) ajokerta ei tuota mitään, mitä voi analysoida
jälkikäteen.

**Vaihe 4 — Algoritmin viritys nauhoitetulla datalla.** Python PC:llä, sitten portaus C++:aan
niin että sama nauhoitus toimii golden-vector-regressiotestinä (`pio test`, sama kuvio kuin
PlantMeisterissä). Tässä vaiheessa D2:n toleranssi saa lopulliset lukunsa.

**Vaihe 5 — PCB, kotelo, veneasennus.** Vasta kun H1–H5 ovat ratkenneet.

---

## 8. Käytösmatriisi

Tämä on §3.3:n vastalääke: jokaisen tilanteen on oltava yksikäsitteinen **ennen** kuin se
koodataan. Merkintä 🔴 = riippuu vielä avoimesta päätöksestä.

Lukema on aina D1:n **keskiarvo yli syklin**, ja näyttö on aina D3:n **poikkeama masterista**.
`Δ` = kanavan lukema − masterin lukema. `spread` = max(Δ) − min(Δ).

| # | tilanne | miten tunnistetaan | mitä UI näyttää | mitä käyttäjä tekee |
|---|-----|-----|-----|-----|
| 1 | Moottori sammuksissa | kaikki kanavat 0 ± 2 kPa gauge, ei pulssia ≥3 s ja tasot paikallaan (1 s:n vaihtelu < 0,1 kPa) | "Moottori ei käy" + **automaattinen nollakalibrointi** ajetaan | käynnistää moottorin |
| 2 | Käynnistyy / epävakaa | pulssi havaittu, mutta rpm-hajonta > 15 % | "Odota, käynti tasaantuu" + rpm harmaana, palkit piilossa | odottaa |
| 3 | Joutokäynti vakaa, **synkronissa** | rpm 600–1200 ja vakaa ≥3 s, `spread` ≤ **1,5 kPa** | 🟢 "Synkronoitu", Δ-luvut, rpm ja ±hajonta | valmis |
| 4a | Joutokäynti vakaa, **lähellä** | sama, `spread` **1,5–3,0 kPa** | 🟡 suurin poikkeama korostettuna + säätösuunta sanallisesti | hienosäätää |
| 4b | Joutokäynti vakaa, **ei synkronissa** | sama, `spread` > **3,0 kPa** | 🔴 sama näkymä, voimakkaampi korostus | säätää nimettyä sylinteriä |
| 5 | Kierrosluku ajautuu säädön aikana | rpm muuttuu > 50 rpm / 2 s (suodatettu rpm) | Δ-luvut **pysyvät näkyvissä** (yhteismuotoinen liike on jo poistettu), rpm korostuu muuttuvana | jatkaa säätöä |
| 6 | Yksi letku irti tai vuotaa | kanava 0 ± 2 kPa muiden pulssiessa | **VIKA**: "Kanava N: ei alipainetta — tarkista letku" | kytkee letkun |
| 7 | Anturi rikki tai irti | ADC-lukema kiinni ääripäässä (< 0,15 V tai > 2,95 V, D15) ≥ 1 s | **VIKA**: "Kanava N: anturivika" | vaihtaa anturin |
| 8 | Kaikki letkut irti, moottori käy | kaikki kanavat 0 ± 2 kPa, mutta rpm tuntematon | "Ei mittaussignaalia — kaikki letkut irti?" | kytkee letkut |
| 9 | Rpm liian korkea mittaukseen | rpm > 3000 | rpm näytetään, **synkronointiarvio piilotetaan** ("Säädä joutokäynnillä") | laskee kaasua |
| 10 | Signaali saturoituu | ADC ≥ 2,68 V pulssin huipulla | varoitus: "Positiivinen paine leikkautuu (H1)" | — (kirjataan, ks. H1) |
| 11 | Kalibrointi puuttuu tai vanhentunut | NVS:ssä ei kertoimia, tai anturi vaihdettu | **KELTAINEN**: "Kalibroimaton — lukemat suuntaa-antavia" | ajaa kalibroinnin |
| 12 | Master-kanava on itse vialla | master täyttää rivin 6 tai 7 ehdon | **VIKA**: "Master (SYL N) ei kelpaa viitteeksi" + master-valitsin korostettuna | valitsee toisen masterin |

**Suunnittelusääntö, joka ratkaisee ristiriidat:** vikatilat (6, 7, 8, 12) voittavat aina
säätötilat (3, 4a, 4b). Laite ei koskaan näytä vihreää, jos yksikään kanava on epäluotettava —
väärä "synkronoitu" on pahempi kuin ei tulosta lainkaan.

**Vielä tarkistettavaa:** rivi 9:n 3000 rpm on alustava raja — se vahvistetaan vaiheessa 4, kun
tiedetään mihin asti mittaus pysyy pätevänä. Rivien 1 ja 6 "±2 kPa" on sama luku kahdessa eri
merkityksessä (nollan tunnistus vs. letkuvian tunnistus); ne saattavat tarvita eri arvot.

---

## 9. Riskit

| riski | vakavuus | hallinta |
|-----|-----|-----|
| Letkujen epäsymmetria vääristää vertailua | **korkea** | R1; anturit symmetrisesti PCB:llä; tarkistus mittaamalla sammuneella moottorilla |
| Määrittely jää auki → uudelleenkirjoitus myöhemmin | **korkea** | §5 päätösloki + §8 käytösmatriisi ennen koodia |
| Kalibroimaton laite näyttää 4 kPa eroa synkatulla moottorilla | **korkea** | R4 pakollinen kaksipistekalibrointi; nollapiste automaattisesti käynnistyksessä |
| Signaali ei näytäkään oletetulta (tasauskanavat, paluuaallot) | **korkea** *(nousi, koska D5 poisti nauhoitinvaiheen)* | S5b rengaspuskuri + S5a säädettävät vakiot; ensimmäisestä ajokerrasta on saatava data talteen |
| Tiivis kotelo siirtää nollaa hiljaa | keskitaso | R5 paineentasaus; ei näy D3:n erotuksessa → ei löydy testaamalla |
| Wi-Fi-piikit kiskossa = 2 kPa virhe | keskitaso | R6 oma LDO + kiskomonitori; D3 suojaa erotusnäkymän |
| ESP32:n ADC-kanavien keskinäinen ero | keskitaso | R4-kalibrointi; varalla MCP3208 (H2) |
| Kosteus/öljysumu tukkii anturin | keskitaso | Vesilukko letkuun, laite liitäntöjä ylemmäs |
| MPX/XGZP-saatavuus muuttuu | matala | GN ja GPN ovat pinnikompatibeleja; 5 V:n versio toimii jakajalla |
| Scope creep pivoteihin ennen MVP:tä | keskitaso | §1 missiolause portinvartijana |

---

## 10. Muutosloki

| pvm | muutos |
|-----|-----|
| 9.8.2026 | Dokumentti luotu. Mitoituslaskenta tehty, HX710B hylätty, D1–D6 avattu. |
| 9.8.2026 | D1, D3, D4, D5 päätetty. D5:n seuraukset S5a/S5b kirjattu, D7 avattu. |
| 9.8.2026 | Anturi valittu (`XGZP6847A100KPGN33`) datasheetin pohjalta; D8 (ESP32 classic) päätetty. Rautasuunnitelma ja BOM laadittu. R5, R6 lisätty. §7 kirjoitettu D5:n mukaan, §8 käytösmatriisi täytetty. |
| 9.8.2026 | D2 (1,5 / 3,0 kPa) ja D7 (master valittavissa, oletus SYL 1) päätetty. Vaihe 1 = protolevy. **Kaikki päätökset kiinni paitsi D6.** |
| 18.8.2026 | Ensimmäinen firmware ([firmware/](firmware/)): ESP32-WROOM-32 (ESP32-D0WD-V3, MAC 48:9d:31:c0:1f:18, varmistettu esptoolilla COM5:stä) + 3× HX710B bittisarjaluku, Wi-Fi AP + web-UI kolmella palkilla. Tietoisesti väliaikainen: HX710B ei ole D4:n XGZP6847A, luvut ovat raakoja eikä kalibroituja. OTA, rengaspuskuri (S5b), kalibrointi (R4) ja käytösmatriisi (§8) rajattu pois — tulevat kun XGZP6847A-anturit saapuvat. |
| 30.10.2026 | D6: Honda BF50A (~2004), 3 kaasutinta, synkronointitulpat valmiina, kierre todennäköisesti M6 (varmistettava). |
| 30.10.2026 | D6: tyhjäkäynti 850–950 rpm (omistajan tieto, varmistettava huolto-ohjeesta). |
| 30.10.2026 | D9–D14 päätetty (SSE-transport, rivit 1+8 yhdistetty, kalibroinnin portitus, rpm-ikkuna 500–3000, MVP = satunnainen työkalu + RPM, simulaattori ensin). Firmware-arkkitehtuuri [docs/firmware.md](docs/firmware.md). Roadmap §11. |
| 31.10.2026 | WP-8…WP-13 haaraan `dev/integraatio` ([docs/paketit.md](docs/paketit.md)): nauhoitusten toisto ja golden-testit, käytösmatriisin jälkityöt (rivit 1, 5, 6; uudet kynnykset omistajan päätettävinä), snapshotin `act`/`cond`, CI, moottoriajon pöytäkirja ja `sim_fit.py`, web-kirjastojen nosto. Yöajon jono [docs/yoajo/](docs/yoajo/). |
| 31.10.2026 | Omistaja delegoi jatko.md:n "Avoimet 5" -kohdan päätökset orkestroijalle, ja orkestroija päätti ne (D15): rivin 7 rajat 150 / 2950 mV, WP-9:n kynnykset ja §8:n rivien 1 ja 5 tarkenteet, snapshotin `cond`-nimet, HX710B-lähteen säilytys sekä moottoriajon pöytäkirjan rajat. WP-9:n ja pöytäkirjan arvot ovat alustavia, ja ne tarkistetaan ensimmäisestä moottorinauhoituksesta. |
| 31.10.2026 | D16: BF50A:n huoltotiedot lähteistä ([docs/bf50a-huoltotiedot.md](docs/bf50a-huoltotiedot.md)). Masterin oletus SYL 1 → SYL 3 (D7), D6:een tulppa 5 × 10 mm ja 5 mm:n tiiviste, tyhjäkäynti 950 ± 50 rpm, SE-letkut kiinni mittauksen ajaksi ja huuhtelukuppien kierrosraja. D2:een Hondan raja 2,67 kPa (rajat ennallaan) ja D5:een renkaan toteutettu pituus ~8,2 s. |
| 29.11.2026 | DSP:n omistajuushaara (`arkisto/2026-11-01-wp2-omistajuus`, 3b1f5bd) yhdistetty historiaa myöten työhaaraan `wp/dsp-yhdistys`: `dsp.h` on omistajuusmalli ([docs/firmware.md](docs/firmware.md) §4.2). S2:n paluuaaltokorjauksen siirto omistajuusmalliin on kesken; tunnettu punainen välitila ja mittaukset [docs/jatko.md](docs/jatko.md):ssä. |

---

## 11. Roadmap (30.10.2026)

**Lopputulos v1.0:** mekaanikko kytkee kolme letkua, liittyy puhelimella `Suckboxx`-verkkoon
ja näkee yhdellä silmäyksellä, mitä ruuvia pitää kääntää ja mihin suuntaan.

Hyväksymiskriteerit:

- poikkeama masterista kPa:na (D3), iso RPM ± hajonta, tilaväri ja sanallinen säätöohje,
  päivitys ≥ 10 Hz (D9)
- käytösmatriisin kaikki rivit toteutettu; ei koskaan vihreää epäluotettavalla kanavalla
- automaattinen nollaus + ohjattu vahvistuskalibrointi, kertoimet NVS:ssä (R4, D11)
- raakadata CSV:nä yhdellä napilla (S5b), kaikki vakiot huoltosivulla (S5a)
- penkkitesti: kolme anturia samassa alipaineessa → `spread` < 0,3 kPa kalibroinnin jälkeen
- moottoritesti: synkronointi onnistuu ja on vähintään yhtä hyvä kuin mekaanisella mittarilla

Pivotit (dataloggeri, NMEA 2000, EFI) ovat tietoisesti ulkona.

| # | vaihe | vaatii | tila |
|---|---|---|---|
| M0 | Päätökset D9–D14, arkkitehtuuri ([docs/firmware.md](docs/firmware.md)), testiympäristö | — | ✅ |
| M1 | Simulaattori, DSP (syklit, D1-luvut, RPM), kalibrointi, konfiguraatio, rengaspuskuri, käytösmatriisi — kaikki native-testein | — | ✅ (jälkityöt WP-9 31.10.2026) |
| M2 | Web-UI + PC-mock-palvelin (sama API kuin laitteella) | — | ✅ (WP-10: `act`, `cond`, mockin pariteetti) |
| M3 | Processor + integraatiotestit simulaattorilla (jokainen §8:n rivi testinä) + ESP32-liima (1 kHz näytteenotto, NVS, SSE) | ESP32 | ✅ |
| M4 | Laitteella simulaattorilla: UI puhelimessa, suorituskyky (näytteenoton jitter, heap, Wi-Fi) | ESP32 | osittain: 1000,00 Hz ilman aukkoja; `dev/integraatio`n laitetesti tekemättä ([docs/jatko.md](docs/jatko.md)) |
| M5 | XGZP-anturit protolevylle (rauta.md §6.6), ADC-lähde, penkkitesti T-haaralla | anturit | osittain: anturit protolevyllä, penkkitesti kahdella kanavalla 31.10.2026; T-haara ja käsipumppu puuttuvat |
| M6 | Ensimmäinen moottorikäynti (Honda BF50A), raakadata talteen | adapterit (D6: kierre varmistettava) | pöytäkirja [docs/moottoriajo.md](docs/moottoriajo.md) (WP-12) |
| M7 | Viritys nauhoitetulla datalla, nauhoitukset regressiotesteiksi, D2:n lopulliset luvut | data | työkalut valmiina: toisto ja golden-testit (WP-8), `sim_fit.py` (WP-12) |
| M8 | Kotelo (R5), mahdollinen PCB, sateenkaarimaali | H1–H5 | |
