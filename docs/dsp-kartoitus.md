# DSP:n kartoitus (S16 ja tulevat DSP-muutokset)

Pysyvä mittauspenkki DSP:lle: EngineSim → anturimalli → koko `Processor`-ketju (DSP +
käytösmatriisi). "Väärä vihreä" mitataan statuksen tilasta, ei pelkästä rpm-arvion
cv:stä. Sama valjas käännetään mille tahansa `dsp.h`-versiolle, joten kahta DSP:tä voi
verrata solu solulta. Lähtötaso ajettiin 29.11.2026 kahdella DSP:llä:

- **M** = `dev/integraatio` 7fdc0cb:n `firmware/src/core/dsp.h` (raja-raja-malli, WP-2c + S2),
  blob `e05600062d3e`.
- **C** = arkistohaaran `arkisto/2026-11-01-wp2-omistajuus` (3b1f5bd) `dsp.h`
  (pulssien omistajuus -malli), blob `214dbb095dd2`.

Kaikki luvut ovat simulaattorista. Mikään tässä ei ole moottorinauhoitus.

## 1. Työkalu

```sh
SAN=0 bash tools/dsp_sweep/build.sh                       # työpuun dsp.h -> build/dsp_sweep
SAN=0 DSP_REF=3b1f5bd NAME=c bash tools/dsp_sweep/build.sh  # git-versio  -> build/dsp_sweep-c
SAN=0 DSP=polku/dsp.h NAME=x bash tools/dsp_sweep/build.sh  # tiedosto    -> build/dsp_sweep-x
S=tools/dsp_sweep/build/dsp_sweep
$S sweep --csv m.csv --md m.md          # oletusruudukko (alla), 8 siementä
$S sweep --rpm 900,1500 --xtalk 0.3 --peak 20,60 --base -30 --seeds 16 --sim jitter=0.02
$S wp2c --csv wp2c.csv                  # WP-2c-penkki, 16 siementä
$S s2 --csv s2.csv                      # S2-penkki, 16 (+ tasanne 8) siementä
$S diff m.csv c.csv --labels M,C        # solut, joissa DSP:t eroavat
$S grid m.csv                           # tiivis merkkiruudukko
```

WSL:ssä (ASan/UBSan) ilman `SAN=0`. Oletusruudukko 6 × 4 × 4 × 3 × 8 = 2304 ajoa × 8 s
kestää MinGW:llä ~9 s, S2-penkki ~7 s ja WP-2c-penkki ~1 s.

- **DSP:n vaihto.** `processor.h` sisältää `"dsp.h"`:n lainausmerkein, joten kääntäjä etsii
  sen ensin `processor.h`:n omasta hakemistosta, eikä `-I`-polku yksin riitä. Siksi
  `build.sh` kopioi `firmware/src/core/*.h`:n hakemistoon `build/overlay-NAME/core/`,
  korvaa `dsp.h`:n ja kääntää vain kopiota vasten. Muut corin otsakkeet ovat aina työpuun.
  Vaihdettavan `dsp.h`:n on toteutettava sama julkinen rajapinta (`configure`, `reset`,
  `push`, `channel`, `rpm`). Ohjelma tulostaa käytetyn `dsp.h`:n lähteen ja blobin CSV:n ja
  markdownin otsakkeeseen.
- **CSV** (`sweep --csv`): rivi per solu × siemen, `#`-otsakkeessa dsp, rajat, ajoitus ja
  simulaattorin perusparametrit (`/api/sim`-JSON). `diff` ja `grid` lukevat tätä muotoa.
- **Peili-DSP.** `Processor` ei näytä DSP:tä tickien välillä, joten valjas ajaa rinnalla
  toista `Dsp`-oliota samoilla kPa-arvoilla (`nominalKpa` + `applyCal`, ja nollaus kuten
  `Processor::commitCal`, kun kalibrointi vaihtuu). Lukitusaika ja sykliväli mitataan siitä
  näytteen tarkkuudella. Jokaisessa tickissä peilin rpm-arvio ja kanavatilat verrataan
  `Processor`in omiin bitilleen. Poikkeama on työkalun virhe (poistumiskoodi 3).
- **CI** (web-job, Python 3.14): käännös ASan/UBSanilla ja yhden solun savuajo.
  Lähtötasojen ajo ei ole CI:ssä.
- **Lähtötason CSV:t** ovat hakemistossa `tools/dsp_sweep/lahtotaso/`
  (`2026-11-29_{sweep,wp2c,s2}_{M,C,N}.csv`, MinGW g++ 15, `SAN=0`; N = paluuaaltokorjaus,
  §8). Uuden DSP:n `diff`
  ajetaan niitä vastaan. Toinen kääntäjä voi muuttaa liukulukujen viimeisiä bittejä ja sitä
  kautta yksittäisiä rajatapauksia. Vertailu on luotettavin, kun molemmat CSV:t on ajettu
  samalla koneella.

## 2. Menetelmä

- **Signaali.** EngineSim (`engine_sim.h`) oletusparametreilla (jitter 1 %, depth 20 kPa,
  resonanssi 3 kPa / 112 Hz, kohina 2 mV, ei synkronointivirhettä). Solun arvot (`rpm`,
  `xtalk`, `peak`, `base`) asetetaan `sim_api.h`:n `simSet`illä, jolloin rajaus on sama
  kuin `POST /api/sim`:ssä ja `tools/replay --sim`:ssä. Siemen = `SimParams::seed`.
- **Ketju.** `Processor::push` (mV → nimellinen kPa → kalibroitu → DSP) ja `tick`
  (käytösmatriisi). `Config()` on oletus (master SYL 3, D16).
- **Ajoitus.** `sweep` ja `s2`: kuten `tools/replay` (`recording.h` `feedFrames`: kysely
  4 ms:n välein, tick kun edellisestä ≥ 50 ms, eli 52 ms:n välein, firmware.md §6.1).
  `wp2c`: kuten `test_integration`in Bench (tick joka 50. näyte), jotta luvut ovat samassa
  tick-resoluutiossa kuin WP-2c:n testit.
- **Kalibrointi.** `sweep` ja `s2`: kuten `replay --sim`:n otsake (offset 0, gain 1,
  `zero_valid` = 1, `gain_valid` = 0), `restoreCalibration`. `wp2c`: `Processor`in oletus.
  Käynnistysskenaariot nollaavat automaattisesti 4 s:n sammutusjaksolla (rivi 1), kuten
  `zeroThenStart`.
- **Ruudukko** (tehtävänanto): rpm 600 / 900 / 1200 / 1500 / 2000 / 3000 × `xtalk` 0 /
  0,15 / 0,3 / 0,5 × `peak` 0 / 20 / 40 / 60 × `base` −10 / −30 / −55 × siemenet 1–8.
  `base` 0 jätettiin pois, koska GN-anturi leikkaa 0 kPa:ssa eikä paluuaalto silloin näy
  lainkaan. Paluuaallon huippu on noin `base` + `peak` (pulssimuodon keskiarvokorjaus on
  oletussyvyydellä ≤ 1,25 kPa), ja anturi leikkaa sen yli 0 kPa:n. Leikkautuvat solut:
  −10 ja `peak` ≥ 20, −30 ja `peak` ≥ 40 sekä −55 ja `peak` 60 (niukasti). Ristivuoto lisää
  muiden sylinterien pulssit päälle.

## 3. Mittarit ja päättäjät

Mittausikkuna on t ≥ asettumisaika (oletus 3 s) ajon alusta. "Tosi" on EngineSimin
nimellis-rpm (`trueRpm`, ilman jitteriä). Vertailu toteutuneisiin jaksoihin (test_dsp:n
tapa) jää tämän ulkopuolelle.

| Mittari | Määritelmä | Päättäjä |
|---|---|---|
| lukitusosuus | ikkunan tikit, joilla `rpm.valid` / ikkunan tikit | toteuttaja (mittari) |
| rpm/tosi min–max, virhe ka | voimassa olevista tikeistä; virhe = \|rpm/tosi − 1\| | toteuttaja (mittari) |
| lukitusaika | ensimmäinen näyte, jolla peilin `rpm().valid` (ms ajon alusta) | toteuttaja (mittari) |
| tuomiotila | `Synced`, `Near`, `OutOfSync` = `show_verdict` | status.h (`verdict_state`), §8 rivit 3/4a/4b |
| **väärä tuomio (VT)** | tuomiotila ja (rpm ei voimassa tai virhe > raja) | tehtävänanto. Raja toteuttaja |
| väärä rpm_too_high (VRH) | tila `RpmTooHigh` ja virhe > raja | toteuttaja (erotettu VT:stä, ks. kysymys 1) |
| hiljaa väärä cv (hcv) | rpm voimassa, virhe > raja ja cv ≤ `unstable_cv` | s16.cpp:n mittari. `unstable_cv` 0,15: §8 rivi 2 |
| virheraja | **5 %** | **toteuttaja, ehdotus** |
| asettumisaika | **3 s** (S2:n ikkuna t ≥ 3 s; D12:n `stable_hold_s` 3 s) | **toteuttaja, ehdotus** |
| solun kesto | **8 s** (s16.cpp, S2) | **toteuttaja, ehdotus** |
| `grid`-merkit | `-` lukitusosuus < 50 %, `~` < 95 % | **toteuttaja, ehdotus** |
| `diff`: solu eri | lukitusosuuden ero > 0,05, VT-, VRH- tai hcv-siementen määrä eroaa tai virhe > raja vain toisessa | **toteuttaja, ehdotus** |

Kaikki rajat ovat CLI:stä muutettavissa (`--err-lim`, `--settle`, `--seconds`), ja ne
tulostuvat CSV:n otsakkeeseen. Tuomio vaatii D12:n vakausajan (`stable_hold_s` 3 s), joten
tuomio tulee aikaisintaan noin lukitusaika + 3 s.

## 4. Lähtötaso 29.11.2026: oletusruudukko

| | M | C |
|---|---:|---:|
| soluja | 288 | 288 |
| väärä tuomio jossain siemenessä | **6** | 0 |
| väärä rpm_too_high | 11 | 0 |
| hiljaa väärä cv | 27 | 0 |
| rpm väärä (> 5 %) jossain siemenessä | 28 | 0 |
| lukitusosuus < 50 % | 24 | **113** |

`diff`: 111 / 288 solua eroaa.

**Ydin.** M antaa väärän rpm:n jossain siemenessä 28 solussa, kaikissa `xtalk` ≥ 0,3 ja
`peak` ≥ 20. Pahimmillaan rpm on noin 3 × tosi (2,4–3,2 ×). Väärä *tuomio* (vihreä
väärällä rpm:llä) syntyy vain `xtalk` 0,5:llä. S16:n havainto 1500 rpm / `xtalk` 0,3 /
`peak` 20–60 (2,5–2,8 × tosi) toistuu. Tuomiota se ei kuitenkaan anna: 2,5 × 1500 =
3750 rpm on yli `sync_rpm_max`in 3000, joten status näyttää rivin 9 "Säädä
joutokäynnillä" (VRH, ei VT).

C ei anna väärää rpm:ää yhdessäkään solussa, mutta jää ilman lukitusta 113 solussa.
`xtalk` 0:lla C ei lukitu missään solussa, jossa `base` on −30 tai −55 ja `peak` ≥ 20,
600–1500 rpm:ssä eikä useimmissa 3000 rpm:n `peak` 40–60 -soluissa. Ristivuoto palauttaa
lukituksen osaan soluista. `base` −10:llä, jolla anturi leikkaa paluuaallon pois, C lukittuu.
C on siis "turvallinen mutta sokea" juuri siinä tilanteessa, jonka S2 korjasi M:ään.

### Väärä tuomio -solut (M)

| rpm | xtalk | peak | base | VT-siemeniä | VT-tikit | rpm/tosi | tila |
|---:|---:|---:|---:|---:|---:|---|---|
| 600 | 0,5 | 60 | −10 | **8/8** | 85 % | 2,94–3,09 | synced |
| 600 | 0,5 | 60 | −30 | **8/8** | 85 % | 2,96–3,06 | synced |
| 900 | 0,5 | 60 | −10 | **8/8** | 89 % | 2,93–3,07 | synced |
| 900 | 0,5 | 60 | −30 | **8/8** | 87 % | 2,96–3,06 | synced |
| 2000 | 0,5 | 20 | −30 | **2/8** | 1 % | 0,99–2,36 | near / out_of_sync |
| 2000 | 0,5 | 20 | −55 | **2/8** | 1 % | 0,99–2,36 | near / out_of_sync |

VT-tikit = väärän tuomion tikit / ikkunan tikit, siementen keskiarvo. 600–900 rpm:ssä
rpm on kolminkertainen koko ikkunan ajan, ja tila on `synced`. Simulaattorissa ei ole
synkronointivirhettä, joten "synkronoitu" sattuu olemaan oikea. Väärän rpm:n syklijaosta
laskettua erotusta ei ole mitattu (työkalun jatkoehdotus: `sync_err` ruudukkoon ja
tuomion oikeellisuus totuutta vastaan). C:llä näissä soluissa rpm on oikea tai lukitusta
ei ole.

### Ruudukko M
dsp: `firmware/src/core/dsp.h (työpuu), blob e05600062d3e`. V = väärä tuomio, H = väärä rpm_too_high, x = rpm väärä (> 5 %) jossain siemenessä, - = lukitusosuus < 50 %, ~ = < 95 %, . = kunnossa (rajat: toteuttaja, ehdotus).

| xtalk | peak | base -10 | base -30 | base -55 |
|---:|---:|---|---|---|
| 0.00 | 0 | `......` | `......` | `......` |
| 0.00 | 20 | `......` | `......` | `......` |
| 0.00 | 40 | `......` | `......` | `......` |
| 0.00 | 60 | `......` | `......` | `......` |
| 0.15 | 0 | `......` | `......` | `......` |
| 0.15 | 20 | `......` | `......` | `......` |
| 0.15 | 40 | `......` | `......` | `......` |
| 0.15 | 60 | `......` | `......` | `......` |
| 0.30 | 0 | `......` | `......` | `......` |
| 0.30 | 20 | `......` | `..-H..` | `..-H..` |
| 0.30 | 40 | `......` | `..HH..` | `......` |
| 0.30 | 60 | `......` | `---H..` | `......` |
| 0.50 | 0 | `......` | `......` | `......` |
| 0.50 | 20 | `.---..` | `----V.` | `----V.` |
| 0.50 | 40 | `----..` | `-xxxx.` | `-xxxH.` |
| 0.50 | 60 | `VVHHH.` | `VVHHx.` | `.xxx..` |

Merkkijonon paikat vasemmalta: rpm 600 900 1200 1500 2000 3000.

### Ruudukko C
dsp: `git 3b1f5bd:firmware/src/core/dsp.h, blob 214dbb095dd2`. V = väärä tuomio, H = väärä rpm_too_high, x = rpm väärä (> 5 %) jossain siemenessä, - = lukitusosuus < 50 %, ~ = < 95 %, . = kunnossa (rajat: toteuttaja, ehdotus).

| xtalk | peak | base -10 | base -30 | base -55 |
|---:|---:|---|---|---|
| 0.00 | 0 | `......` | `......` | `......` |
| 0.00 | 20 | `......` | `----..` | `----..` |
| 0.00 | 40 | `......` | `----.-` | `----.-` |
| 0.00 | 60 | `-~-...` | `----.-` | `-----~` |
| 0.15 | 0 | `......` | `......` | `......` |
| 0.15 | 20 | `......` | `----..` | `----..` |
| 0.15 | 40 | `......` | `------` | `-~..--` |
| 0.15 | 60 | `......` | `------` | `--..--` |
| 0.30 | 0 | `......` | `......` | `......` |
| 0.30 | 20 | `......` | `----..` | `----..` |
| 0.30 | 40 | `......` | `------` | `.--.--` |
| 0.30 | 60 | `......` | `----.-` | `-...--` |
| 0.50 | 0 | `......` | `......` | `......` |
| 0.50 | 20 | `...-..` | `----~.` | `----~.` |
| 0.50 | 40 | `..--..` | `----..` | `----~-` |
| 0.50 | 60 | `..--..` | `----..` | `---..-` |

Merkkijonon paikat vasemmalta: rpm 600 900 1200 1500 2000 3000.

<details><summary>diff M vs C: kaikki 111 eroavaa solua</summary>

Solu on eri, jos lukitusosuuden keskiarvo eroaa > 0.05, väärän tuomion (VT), väärän rpm_too_highin (VRH) tai hiljaa väärän cv:n (hcv) siementen määrä eroaa tai rpm-virhe ylittää rajan vain toisessa (toteuttaja, ehdotus). Kummallekin: lukitusosuus ka | rpm/tosi | lukitus ms max | VT | VRH | hcv (siemeniä).

| rpm | xtalk | peak | base | M lukitus | M rpm/tosi | M ms | M VT | M VRH | M hcv | C lukitus | C rpm/tosi | C ms | C VT | C VRH | C hcv |
|---:|---:|---:|---:|---:|---|---:|---:|---:|---:|---:|---|---:|---:|---:|---:|
| 600 | 0.00 | 20 | -30 | 1.00 | 0.994–1.010 | 1921 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 600 | 0.00 | 20 | -55 | 1.00 | 0.994–1.010 | 1921 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 600 | 0.00 | 40 | -30 | 1.00 | 0.994–1.010 | 2127 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 600 | 0.00 | 40 | -55 | 1.00 | 0.994–1.010 | 2128 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 600 | 0.00 | 60 | -10 | 1.00 | 0.994–1.010 | 1920 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 600 | 0.00 | 60 | -30 | 1.00 | 0.994–1.010 | 2127 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 600 | 0.00 | 60 | -55 | 1.00 | 0.994–1.010 | 1931 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 600 | 0.15 | 20 | -30 | 1.00 | 0.994–1.010 | 1922 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 600 | 0.15 | 20 | -55 | 1.00 | 0.994–1.010 | 1922 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 600 | 0.15 | 40 | -30 | 1.00 | 0.994–1.010 | 2127 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 600 | 0.15 | 40 | -55 | 1.00 | 0.994–1.010 | 2128 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 600 | 0.15 | 60 | -30 | 1.00 | 0.994–1.010 | 1806 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 600 | 0.15 | 60 | -55 | 1.00 | 0.994–1.010 | 1931 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 600 | 0.30 | 20 | -30 | 1.00 | 0.994–1.010 | 1922 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 600 | 0.30 | 20 | -55 | 1.00 | 0.994–1.010 | 1922 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 600 | 0.30 | 40 | -30 | 1.00 | 0.994–1.010 | 1802 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 600 | 0.30 | 60 | -55 | 1.00 | 0.994–1.010 | 1804 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 600 | 0.50 | 40 | -10 | 0.00 | – | ei kaikilla | 0 | 0 | 0 | 1.00 | 0.994–1.010 | 1920 | 0 | 0 | 0 |
| 600 | 0.50 | 60 | -10 | 1.00 | 2.935–3.094 | 840 | **8** | 0 | 8 | 1.00 | 0.994–1.010 | 1921 | 0 | 0 | 0 |
| 600 | 0.50 | 60 | -30 | 1.00 | 2.955–3.057 | 730 | **8** | 0 | 8 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 600 | 0.50 | 60 | -55 | 1.00 | 0.993–1.009 | 1919 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 900 | 0.00 | 20 | -30 | 1.00 | 0.991–1.009 | 1289 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 900 | 0.00 | 20 | -55 | 1.00 | 0.991–1.009 | 1289 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 900 | 0.00 | 40 | -30 | 1.00 | 0.991–1.009 | 1290 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 900 | 0.00 | 40 | -55 | 1.00 | 0.991–1.009 | 1424 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 900 | 0.00 | 60 | -10 | 1.00 | 0.991–1.009 | 1288 | 0 | 0 | 0 | 0.60 | 0.992–1.003 | 7545 | 0 | 0 | 0 |
| 900 | 0.00 | 60 | -30 | 1.00 | 0.991–1.009 | 1424 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 900 | 0.00 | 60 | -55 | 1.00 | 0.991–1.009 | 1292 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 900 | 0.15 | 20 | -30 | 1.00 | 0.991–1.009 | 1288 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 900 | 0.15 | 20 | -55 | 1.00 | 0.991–1.009 | 1288 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 900 | 0.15 | 40 | -30 | 1.00 | 0.991–1.009 | 1423 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 900 | 0.15 | 40 | -55 | 1.00 | 0.991–1.009 | 1423 | 0 | 0 | 0 | 0.88 | 0.991–1.009 | ei kaikilla | 0 | 0 | 0 |
| 900 | 0.15 | 60 | -30 | 1.00 | 0.991–1.009 | 1423 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 900 | 0.15 | 60 | -55 | 1.00 | 0.991–1.009 | 1292 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 900 | 0.30 | 20 | -30 | 0.98 | 0.991–1.008 | 1328 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 900 | 0.30 | 20 | -55 | 0.98 | 0.991–1.008 | 1328 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 900 | 0.30 | 40 | -30 | 1.00 | 0.991–1.009 | 1204 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 900 | 0.30 | 40 | -55 | 1.00 | 0.991–1.009 | 1205 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 900 | 0.50 | 20 | -10 | 0.00 | – | ei kaikilla | 0 | 0 | 0 | 1.00 | 0.991–1.009 | 1287 | 0 | 0 | 0 |
| 900 | 0.50 | 40 | -10 | 0.00 | – | ei kaikilla | 0 | 0 | 0 | 1.00 | 0.991–1.009 | 1287 | 0 | 0 | 0 |
| 900 | 0.50 | 40 | -30 | 1.00 | 2.895–3.096 | 511 | 0 | 0 | 8 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 900 | 0.50 | 40 | -55 | 0.99 | 2.635–3.138 | 600 | 0 | 0 | 8 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 900 | 0.50 | 60 | -10 | 1.00 | 2.932–3.070 | 530 | **8** | 0 | 8 | 1.00 | 0.991–1.009 | 1369 | 0 | 0 | 0 |
| 900 | 0.50 | 60 | -30 | 1.00 | 2.959–3.058 | 489 | **8** | 0 | 8 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 900 | 0.50 | 60 | -55 | 1.00 | 2.886–3.130 | 491 | 0 | 0 | 8 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 1200 | 0.00 | 20 | -30 | 1.00 | 0.990–1.009 | 970 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 1200 | 0.00 | 20 | -55 | 1.00 | 0.990–1.009 | 970 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 1200 | 0.00 | 40 | -30 | 1.00 | 0.990–1.009 | 970 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 1200 | 0.00 | 40 | -55 | 1.00 | 0.990–1.009 | 1070 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 1200 | 0.00 | 60 | -10 | 1.00 | 0.991–1.009 | 969 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 1200 | 0.00 | 60 | -30 | 1.00 | 0.990–1.009 | 1070 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 1200 | 0.00 | 60 | -55 | 1.00 | 0.991–1.009 | 971 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 1200 | 0.15 | 20 | -30 | 1.00 | 0.990–1.009 | 970 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 1200 | 0.15 | 20 | -55 | 1.00 | 0.990–1.009 | 970 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 1200 | 0.15 | 40 | -30 | 1.00 | 0.990–1.009 | 1069 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 1200 | 0.15 | 60 | -30 | 1.00 | 0.991–1.009 | 908 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 1200 | 0.30 | 40 | -30 | 0.60 | 1.001–2.969 | 4495 | 0 | 1 | 5 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 1200 | 0.30 | 40 | -55 | 1.00 | 0.991–1.009 | 906 | 0 | 0 | 0 | 0.38 | 0.993–1.011 | ei kaikilla | 0 | 0 | 0 |
| 1200 | 0.50 | 20 | -10 | 0.00 | – | ei kaikilla | 0 | 0 | 0 | 1.00 | 0.989–1.007 | 1335 | 0 | 0 | 0 |
| 1200 | 0.50 | 40 | -30 | 1.00 | 2.896–3.090 | 388 | 0 | 0 | 8 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 1200 | 0.50 | 40 | -55 | 1.00 | 2.856–3.178 | 568 | 0 | 0 | 8 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 1200 | 0.50 | 60 | -10 | 1.00 | 2.940–3.085 | 431 | 0 | 8 | 8 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 1200 | 0.50 | 60 | -30 | 1.00 | 2.928–3.065 | 369 | 0 | 8 | 8 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 1200 | 0.50 | 60 | -55 | 1.00 | 2.870–3.131 | 453 | 0 | 0 | 8 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 1500 | 0.00 | 20 | -30 | 1.00 | 0.990–1.010 | 778 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 1500 | 0.00 | 20 | -55 | 1.00 | 0.990–1.010 | 778 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 1500 | 0.00 | 40 | -30 | 1.00 | 0.990–1.010 | 778 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 1500 | 0.00 | 40 | -55 | 1.00 | 0.990–1.010 | 858 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 1500 | 0.00 | 60 | -30 | 1.00 | 0.990–1.010 | 857 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 1500 | 0.00 | 60 | -55 | 1.00 | 0.989–1.010 | 778 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 1500 | 0.15 | 20 | -30 | 1.00 | 0.990–1.010 | 778 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 1500 | 0.15 | 20 | -55 | 1.00 | 0.990–1.010 | 778 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 1500 | 0.15 | 40 | -30 | 1.00 | 0.990–1.010 | 857 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 1500 | 0.15 | 60 | -30 | 1.00 | 0.990–1.010 | 783 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 1500 | 0.30 | 20 | -30 | 0.96 | 0.998–2.553 | 3438 | 0 | 7 | 8 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 1500 | 0.30 | 20 | -55 | 0.96 | 0.998–2.553 | 3438 | 0 | 7 | 8 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 1500 | 0.30 | 40 | -30 | 1.00 | 2.720–2.780 | 1764 | 0 | 8 | 8 | 0.38 | 0.993–1.010 | ei kaikilla | 0 | 0 | 0 |
| 1500 | 0.30 | 60 | -30 | 0.65 | 1.900–2.841 | 6470 | 0 | 1 | 8 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 1500 | 0.50 | 40 | -30 | 0.88 | 2.476–3.099 | ei kaikilla | 0 | 0 | 7 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 1500 | 0.50 | 40 | -55 | 1.00 | 2.538–3.220 | 734 | 0 | 0 | 8 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 1500 | 0.50 | 60 | -10 | 1.00 | 2.945–3.086 | 660 | 0 | 8 | 8 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 1500 | 0.50 | 60 | -30 | 1.00 | 2.907–3.067 | 316 | 0 | 8 | 8 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 1500 | 0.50 | 60 | -55 | 1.00 | 2.878–3.213 | 456 | 0 | 0 | 8 | 1.00 | 0.993–1.009 | 2033 | 0 | 0 | 0 |
| 2000 | 0.00 | 60 | -55 | 1.00 | 0.990–1.009 | 666 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 2000 | 0.15 | 40 | -30 | 1.00 | 0.990–1.009 | 606 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 2000 | 0.15 | 40 | -55 | 1.00 | 0.990–1.009 | 606 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 2000 | 0.15 | 60 | -30 | 1.00 | 0.990–1.009 | 626 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 2000 | 0.15 | 60 | -55 | 1.00 | 0.990–1.009 | 666 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 2000 | 0.30 | 40 | -30 | 1.00 | 0.990–1.009 | 588 | 0 | 0 | 0 | 0.20 | 0.990–0.996 | ei kaikilla | 0 | 0 | 0 |
| 2000 | 0.30 | 40 | -55 | 1.00 | 0.990–1.009 | 646 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 2000 | 0.30 | 60 | -55 | 1.00 | 0.990–1.009 | 648 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 2000 | 0.50 | 20 | -30 | 1.00 | 0.991–2.359 | 588 | **2** | 0 | 5 | 0.58 | 0.991–1.009 | ei kaikilla | 0 | 0 | 0 |
| 2000 | 0.50 | 20 | -55 | 1.00 | 0.991–2.359 | 588 | **2** | 0 | 5 | 0.58 | 0.991–1.009 | ei kaikilla | 0 | 0 | 0 |
| 2000 | 0.50 | 40 | -30 | 0.26 | 1.293–2.668 | ei kaikilla | 0 | 0 | 0 | 0.95 | 0.991–1.008 | 611 | 0 | 0 | 0 |
| 2000 | 0.50 | 40 | -55 | 1.00 | 0.993–2.645 | 948 | 0 | 1 | 1 | 0.90 | 0.986–1.006 | 3149 | 0 | 0 | 0 |
| 2000 | 0.50 | 60 | -10 | 1.00 | 0.991–2.845 | 608 | 0 | 6 | 6 | 1.00 | 0.991–1.008 | 608 | 0 | 0 | 0 |
| 2000 | 0.50 | 60 | -30 | 0.31 | 1.911–2.699 | ei kaikilla | 0 | 0 | 4 | 1.00 | 0.991–1.008 | 608 | 0 | 0 | 0 |
| 3000 | 0.00 | 40 | -30 | 1.00 | 0.990–1.009 | 410 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 3000 | 0.00 | 40 | -55 | 1.00 | 0.989–1.009 | 410 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 3000 | 0.00 | 60 | -30 | 1.00 | 0.989–1.008 | 410 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 3000 | 0.00 | 60 | -55 | 1.00 | 0.989–1.010 | 410 | 0 | 0 | 0 | 0.79 | 0.996–1.011 | 3661 | 0 | 0 | 0 |
| 3000 | 0.15 | 40 | -30 | 1.00 | 0.990–1.009 | 410 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 3000 | 0.15 | 40 | -55 | 1.00 | 0.990–1.009 | 410 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 3000 | 0.15 | 60 | -30 | 1.00 | 0.990–1.009 | 410 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 3000 | 0.15 | 60 | -55 | 1.00 | 0.989–1.010 | 410 | 0 | 0 | 0 | 0.07 | 0.978–1.025 | ei kaikilla | 0 | 0 | 0 |
| 3000 | 0.30 | 40 | -30 | 1.00 | 0.990–1.011 | 410 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 3000 | 0.30 | 40 | -55 | 1.00 | 0.990–1.009 | 410 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 3000 | 0.30 | 60 | -30 | 1.00 | 0.991–1.009 | 410 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 3000 | 0.30 | 60 | -55 | 1.00 | 0.988–1.009 | 410 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 3000 | 0.50 | 40 | -55 | 1.00 | 0.968–1.036 | 410 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |
| 3000 | 0.50 | 60 | -55 | 1.00 | 0.989–1.009 | 410 | 0 | 0 | 0 | 0.00 | – | ei kaikilla | 0 | 0 | 0 |

Eri soluja 111 / 288. Soluja, joissa jokin siemen: VT M 6 / C 0, VRH M 11 / C 0, hcv M 27 / C 0. Lukitusosuus < 50 %: M 24 / C 113.

</details>

## 5. WP-2c-penkki

Skenaariot ovat a529cc1:n viestistä ja docs/jatko.md:n kappaleesta "DSP
EngineSim-penkissä (16 siementä)". Ohjaus on sama kuin `test_integration`in
`test_wp2c_rpm_drop_keeps_pulse`- ja `test_wp2c_throttle_blip_tracks_rpm`-testeissä ja
rivin 9 käynnistystestissä. Alkuperäistä penkkiohjelmaa ei ole repossa, joten tämä on
rekonstruktio (toteuttaja). M:n luvut osuvat lähelle historiallisia, mutta eivät
täsmälleen.

Mittarit: *sykliväli* = pisin väli kahden hyväksytyn syklin välillä millä tahansa
kanavalla, tick-tarkkuudella kuten testien `track()` ja peilistä ms-tarkkuudella.
*Toipuminen* = muutoksen alusta viimeinen tick, jolla rpm ei ole voimassa tai virhe on
> 5 % (toteuttaja). Blippauksessa siihen sisältyy itse blippauksen kesto (1,31 s).
Käynnistyksessä *pulssit* = kaikki kanavat `has_pulse` (a529cc1:n "lukitus 147 ms"
vastaa tätä). *Tila* = odotettu tila (6000 rpm: `rpm_too_high`, 850 rpm: `synced`)
yhtäjaksoisesti 8 s:n loppuun asti, ja siihen sisältyy D12:n 3 s.

| skenaario (16 siementä) | has_pulse putosi M / C | sykliväli tick M / C (s) | sykliväli M / C (ms) | toipuminen M / C (s) | historiallinen (M) |
|---|---|---|---|---|---|
| rpm-pudotus 3000 → 850 | 0 / 0 | 0,55 / **0,25** | 501 / 261 | 1,40 / 0,35 | 0,5 s (a529cc1), 0,50 (0c2aeca) |
| rpm-pudotus 2000 → 850 | 0 / 0 | 0,55 / 0,30 | 543 / 264 | 1,45 / 0,35 | |
| rpm-pudotus 1700 → 850 | 0 / 0 | 0,55 / 0,30 | 561 / 261 | 1,50 / 0,35 | |
| kaasun katkaisu 3000/−15 → 850/−55 | 0 / 0 | 0,55 / 0,35 | 522 / 303 | 1,45 / 0,35 | 0,5 s, 0,55 |
| blippaus 850 → 2000 | 0 / 0 | 0,60 / **0,15** | 582 / 145 | 2,25 / 1,45 | 0,55 s |
| blippaus 850 → 2500 | 0 / 0 | 0,55 / 0,25 | 545 / 242 | 2,35 / 1,85 | 0,55 s |
| blippaus 850 → 3000 | 0 / 0 | 0,65 / 0,25 | 642 / 230 | 2,50 / 2,10 | 0,52 s |

Blippauksen rpm-huippu / tosi huippu (min 16 siemenestä): 2000: 0,85 / 0,99, 2500:
0,90 / 0,98, 3000: 0,96 / 0,99 (M / C).

| käynnistys (16 siementä) | pulssit max M / C (ms) | rpm voimassa mediaani / max M | C | tila max M / C (s) | historiallinen (M) |
|---|---|---|---|---|---|
| 6000 rpm, base −8, depth 6 (rivi 9) | 147 / **114** | 273 / 275 | 234 / 240 | 0,30 / 0,25 | 147 ms (a529cc1), 151 ms (0c2aeca) |
| joutokäynnille 850, base −55 | 514 / 467 | 1403 / 1413 | 1356 / 1367 | 4,45 / 4,45 | 508 ms (jatko.md) |

Joutokäynti, 10 s, ikkuna t ≥ 3 s, \|rpm/tosi − 1\| ka (max): 600 rpm M 0,288 % (1,04 %) /
C 0,287 % (1,02 %), 850 rpm M 0,268 % (0,92 %) / C 0,267 % (0,90 %). Tosi on nimellis-rpm,
joten 1 %:n jitter näkyy virheenä. Aiempi vertailu toteutuneisiin jaksoihin (M 0,026 / 0,034 %,
C 0,061 / 0,073 %) ei ole tällä mittarilla vertailukelpoinen.

## 6. S2-penkki

0c2aeca:n viestin mukaan: tools/replay-polku, 8 s, ikkuna t ≥ 3 s. Siemen on "lukittu",
jos jokaisessa ikkunan tickissä rpm on voimassa ja cv ≤ `unstable_cv`. Viesti ei kerro,
vaaditaanko jokainen tick, joten tiukempi luenta valittiin (toteuttaja). Ruudukko:
600–1200 rpm 100 rpm:n välein × `peak` 0–60 10 kPa:n välein × `base` −30 / −55 (toteuttaja:
viesti kertoo vain välit).

| | M | C | historiallinen (M, 0c2aeca) |
|---|---|---|---|
| tasanne: base −30, peak 40, 900 rpm, 8 siementä | **8/8**, cv 0,9–1,1 % | **0/8** (ei rpm:ää) | 8/8, cv 0,9 % |
| joutokäynti 98 solua × 16 siementä: solut alle 16/16 | **0** | **70** | 0 |

C:n 70 solua ovat täsmälleen kaikki `peak` ≥ 20 -solut kummallakin `base`llä, ja niissä
on 0/16 siementä. `peak` 0 ja 10 menevät läpi.

## 7. Havainnot jatkoa varten

- C:n yhdistäminen masteriin sellaisenaan rikkoisi S2:n (tasanne 0/8, joutokäynti 70 solua
  ja golden `sim_return_wave_h1`), vaikka se korjaa transientit (sykliväli 0,15–0,35 s vs.
  0,55–0,65 s) eikä anna väärää rpm:ää missään ruudukon solussa.
- M:n väärä tuomio vaatii `xtalk` 0,5:n. `xtalk` 0,3:lla väärä rpm jää VRH:ksi tai
  "hiljaa vääräksi" ilman tuomiota. Todellinen `xtalk` ratkeaa ensimmäisestä
  moottorinauhoituksesta (`tools/sim_fit.py`; D6: tasauskanavista ei ole tietoa, D16:
  SE-letkut puristetaan kiinni).
- Uuden DSP-muutoksen hyväksyntä tällä työkalulla: `sweep` + `diff` vanhaa CSV:tä vastaan,
  `wp2c` ja `s2`. VT-solujen määrä ei saa kasvaa.

## 8. Paluuaaltokorjaus omistajuusmallissa (N), 29.11.2026

**N** = haaran `wp/dsp-tasanne` `dsp.h` (omistajuusmalli + paluuaaltokorjaus, commitit
6b33480 ja otsikon mittaukset), blob `74022f228604`. CSV:t:
`tools/dsp_sweep/lahtotaso/2026-11-29_{sweep,wp2c,s2}_N.csv`. Juurisyyt ja korjaus:
[firmware.md](firmware.md) §4.2 ("Paluuaalto omistajuusmallissa") ja `dsp.h`:n `isOwn` ja
`kVentKpa`.

| | M | C | N |
|---|---:|---:|---:|
| väärä tuomio jossain siemenessä | **6** | 0 | **0** |
| väärä rpm_too_high | 11 | 0 | 0 |
| hiljaa väärä cv | 27 | 0 | 0 |
| rpm väärä (> 5 %) jossain siemenessä | 28 | 0 | 0 |
| lukitusosuus < 50 % | 24 | **113** | **9** |

`diff`: M vs N 54 solua, C vs N 120 solua.

### Ruudukko N
dsp: `firmware/src/core/dsp.h (työpuu), blob 74022f228604`. Merkit kuten §4.

| xtalk | peak | base -10 | base -30 | base -55 |
|---:|---:|---|---|---|
| 0.00 | 0 | `......` | `......` | `......` |
| 0.00 | 20 | `......` | `......` | `......` |
| 0.00 | 40 | `......` | `......` | `......` |
| 0.00 | 60 | `......` | `......` | `.....-` |
| 0.15 | 0 | `......` | `......` | `......` |
| 0.15 | 20 | `......` | `......` | `......` |
| 0.15 | 40 | `......` | `......` | `......` |
| 0.15 | 60 | `......` | `......` | `......` |
| 0.30 | 0 | `......` | `......` | `......` |
| 0.30 | 20 | `......` | `......` | `......` |
| 0.30 | 40 | `......` | `......` | `.-....` |
| 0.30 | 60 | `......` | `......` | `.--...` |
| 0.50 | 0 | `......` | `......` | `......` |
| 0.50 | 20 | `......` | `......` | `......` |
| 0.50 | 40 | `......` | `.-....` | `.-....` |
| 0.50 | 60 | `......` | `......` | `.---..` |

Merkkijonon paikat vasemmalta: rpm 600 900 1200 1500 2000 3000.

### Hyväksyntäehto (tehtävänanto 29.11.2026) ja tila

Ehto: väärä tuomio 0 kaikissa soluissa, ja lukittuneiden siementen määrä (lukitusosuus
≥ 99 % ja rpm-virhe ≤ 5 %) ei laske yhdessäkään solussa, jossa M tai C lukittui, enintään
yhden siemenen toleranssilla (toleranssi: toteuttaja, ehdotus).

- Väärä tuomio: **0** (täyttyy).
- Lukitus: **5 solua 288:sta ei täytä ehtoa** (M / C / N lukittuneita siemeniä 8:sta):

| rpm | xtalk | peak | base | M | C | N | N:n lukitusosuus ka | syy (diagnoosi) |
|---:|---:|---:|---:|---:|---:|---:|---:|---|
| 900 | 0,3 | 40 | −55 | 8 | 0 | 0 | 0,28 | oma pulssi hylätään niukasti: edeltävän sylinterin aallon laskun jälkivärähtely + vuoto nostaa sen nousun 0,77 × omaksi (raja 0,75) |
| 900 | 0,3 | 60 | −55 | 8 | 8 | 0 | 0,00 | Schmitt ei laukea omaan imuun (A sisältää aallon, laukaisu 0,65 × A > imun syvyys); ainoat ehdokkaat ovat aallon laskuja, joten C lukittui ilmeisesti niihin (oikea rpm; merkkiä ei tarkistettu tiukasti) |
| 1200 | 0,3 | 60 | −55 | 8 | 8 | 0 | 0,00 | valepulssi (oma aallon lasku + seuraavan vuoto) kelpaa omaksi: kaksi pulssia syklissä, haku ei löydä kolmea samankokoista |
| 1500 | 0,5 | 60 | −55 | 0 | 8 | 0 | 0,00 | sama tyyppi, xtalk 0,5 |
| 3000 | 0 | 60 | −55 | 8 | 3 | 0 | 0,01 | oma nousu merkkitasolla vain ~2 kPa (suodin tasoittaa 5 ms:n aallon); edeltävän kanavan nousu laukaisee `kLeakRise`-säännön |

Lisäksi N jää ilman lukitusta neljässä solussa, joissa M antoi väärän rpm:n (2,6–3,2 ×) eikä
C lukittunut: 900 / 0,5 / 40 / −30, 900 / 0,5 / 40 / −55, 900 / 0,5 / 60 / −55 ja
1200 / 0,5 / 60 / −55.

Kaikki viisi ovat `base` −55 (aalto ei leikkaudu) ja `peak` 40–60 eli 2–3 × imun syvyys;
neljässä viidestä ristivuoto on 0,3–0,5. Yhteinen syy: omistajuus päätetään merkkitasolla,
kun oma pulssi on noussut vain ~0,3 × syvyys, joten nousuvertailu on herkkä aallon
jälkivärähtelylle ja suotimen tasoitukselle. Ehdotus jatkoon (ei tehty): päätös myöhemmin,
kun pulssi on noussut enemmän (viive +4–6 ms joutokäynnillä). Se muuttaa kirjausviivettä ja
lukitusaikoja, joten se on oma muutoksensa.

### Penkit

WP-2c-penkki (16 siementä): N on jokaisessa rivissä täsmälleen sama kuin C (§5).

| skenaario | sykliväli tick M / C / N (s) | sykliväli M / C / N (ms) | toipuminen M / C / N (s) |
|---|---|---|---|
| rpm-pudotus 3000 → 850 | 0,55 / 0,25 / 0,25 | 501 / 261 / 261 | 1,40 / 0,35 / 0,35 |
| rpm-pudotus 2000 → 850 | 0,55 / 0,30 / 0,30 | 543 / 264 / 264 | 1,45 / 0,35 / 0,35 |
| rpm-pudotus 1700 → 850 | 0,55 / 0,30 / 0,30 | 561 / 261 / 261 | 1,50 / 0,35 / 0,35 |
| kaasun katkaisu | 0,55 / 0,35 / 0,35 | 522 / 303 / 303 | 1,45 / 0,35 / 0,35 |
| blippaus 850 → 2000 | 0,60 / 0,15 / 0,15 | 582 / 145 / 145 | 2,25 / 1,45 / 1,45 |
| blippaus 850 → 2500 | 0,55 / 0,25 / 0,25 | 545 / 242 / 242 | 2,35 / 1,85 / 1,85 |
| blippaus 850 → 3000 | 0,65 / 0,25 / 0,25 | 642 / 230 / 230 | 2,50 / 2,10 / 2,10 |

has_pulse ei pudonnut yhdessäkään (0/16 kaikilla). Käynnistys 6000 rpm: pulssit max
147 / 114 / 114 ms, rpm voimassa max 275 / 240 / 240 ms. Joutokäynnille 850: pulssit
514 / 467 / 467 ms. Joutokäynnin rpm-virhe nimellistä vasten: 600 rpm 0,288 / 0,287 / 0,287 %,
850 rpm 0,268 / 0,267 / 0,267 %.

S2-penkki: tasanne (base −30, peak 40, 900 rpm, 8 siementä) M 8/8 / C 0/8 / **N 8/8**
(cv 0,9–1,1 %); joutokäynti 98 solua × 16 siementä, solut alle 16/16: M 0 / C 70 / **N 0**.

### Muut mittaukset

- **Joutokäynnin rpm-tarkkuus toteutuneisiin jaksoihin** (`test_accuracy_idle_to_3000_rpm`):
  600 / 850 rpm 0,061 / 0,073 %, sama kuin C (M 0,026 / 0,034 %). Raja 1 % (rivi 3).
- **ns/näyte** (MinGW g++ -O2, `Dsp::push` + `rpm()`, 60 s esigeneroitua dataa, paras
  viidestä, kolmen ajon pienin; kone kuormitettu, hajonta ±30 %): C / N:
  850 rpm 112 / 129, 850 rpm xtalk 0,3 102 / 177, 900 rpm peak 40 base −30 65 / 157
  (C ei lukitu eikä kirjaa syklejä), 3000 rpm xtalk 0,3 peak 20 150 / 181, 6000 rpm
  175 / 223. Lisäkulu tulee nousun silmukasta (`fallOf`, ≤ 64 näytettä kerran ehdokasta
  kohden kanavaa kohden). ESP32:lla ei mitattu.
- `test_dsp`:n mittausrivit (lukitusajat, välit, virheet) ovat C:n kanssa samat paitsi rpm
  max xtalk 0,3:n alipaineaskeleessa ja -rampissa (1,007 → 1,009–1,010 ×).
- `test_integration`: rivin 6 viive "letku takaisin → vihreä" 3,55 → 3,40 s ja "vanha
  tuomio näkyi vielä" 1,00 → 0,85 s (letku irti tunnistetaan kalibroidusta näytteestä).
