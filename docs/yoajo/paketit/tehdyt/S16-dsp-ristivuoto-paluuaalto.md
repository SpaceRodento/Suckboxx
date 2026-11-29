# S16 — DSP: ristivuoto ja paluuaalto yhdessä

**Laji:** rakennus. **Laitekoodi:** kyllä (`firmware/src/core/dsp.h`).
**Tila 29.11.2026:** tehty haarassa `wp/dsp-tasanne` (omistajuusmalli + paluuaaltokorjaus) ja
yhdistetty `dev/integraatio`on; ASan/UBSan 15 kokonaisuutta OK. Avoinna kolme kysymystä omistajalle ja yksi asia, jonka vain
moottorinauhoitus ratkaisee.

## Alkuperäinen havainto (S2:n raportti 31.10.2026)

S2 korjasi pelkän paluuaallon masterin raja-raja-mallissa (`kPlateau*`). Ristivuoto ja
paluuaalto yhdessä monistivat rpm:n: `xtalk` 0,3 ja `peak` ≥ 20 1500 rpm:ssä antoivat
2,5–2,8 × rpm:n, ja `base` −30 + `xtalk` 0,3 + `peak` 60 600–900 rpm:ssä ei antanut rpm:ää
lainkaan.

## Mitä ratkesi

Kartoitus ja luvut: [dsp-kartoitus.md](../../../dsp-kartoitus.md) §4 ja §8. M = master 7fdc0cb,
C = omistajuushaara 3b1f5bd, N = tämä.

- **Väärä rpm ja väärä tuomio poistuivat.** 384 solun ruudukossa (600–3000 rpm × `xtalk`
  0–0,5 × `peak` 0–60 × `base` −10 / −30 / −45 / −55 × 8 siementä) ja 144 solun
  joutokäyntialueella N:llä on väärä tuomio, väärä rpm_too_high ja yli 5 %:n rpm-virhe 0
  solussa. M:llä luvut ovat 7 / 13 / 37 (ruudukko).
- **S2 säilyi.** Haaran malli ei lukittunut paluuaallolla (C:llä lukitusosuus < 50 % 166
  solussa 384:stä, S2-penkin tasanne 0/8). N: tasanne 8/8, S2:n joutokäyntipenkki 0/98 solua
  alle 16/16, golden `sim_return_wave_h1` ennallaan. WP-2c-penkissä N on bitilleen sama kuin
  C (transientit 0,15–0,35 s vs. M:n 0,55–0,65 s).
- **Juurisyyt** (`dsp.h` `isOwn`, `kVentKpa`; firmware.md §4.2):
  1. Paluuaallon huippu ilmanpaineessa näytti irrotetulta letkulta. Nyt vaaditaan, että
     kanava on myös muiden kanavien viimeaikaisen huipun yläpuolella (`top_now`/`top_prev`).
  2. Edeltävän sylinterin aallon lasku osui oman imun alkuun, ja pelkkä pudotusvertailu
     hylkäsi oman pulssin. Nyt pulssi on kuoppa (pudotus ja nousu), ja vuodon omistajan nousu
     (`kLeakRise`, `kLeakFall`) hylkää valepulssin.
- **Testit kiinnittävät säännöt** (katselmus 29.11.2026): vuotosäännön poisto ja
  `kLeakRise` 2,4 kaatavat `test_return_wave_with_crosstalk_locks_on_intake`n.
  Letku irti -huipun nollauksen poisto kaataa `test_hose_off_after_start_from_atmosphere`n.
  Letku irti + paluuaalto -yhdistelmän turvallisuus on `test_return_wave_with_hose_off_never_wrong`issa.

## Mitä jäi auki

### Moottorinauhoitus ratkaisee

**Paluuaallon todellinen koko ja muoto.** N:n heikkous riippuu siitä, kuinka suuri
paluuaalto on imupulssiin nähden. Kun `peak` on ≥ 2 × imun syvyys (`peak` 40–60, depth 20)
ja ristivuotoa on 0,15–0,35, N jää usein ilman lukitusta. Tämä koskee myös joutokäynnin
alipainetta `base` −40…−50 ja 800–1300 rpm:ää. Joutokäyntialueella M lukittuu lähes
kaikkialla (virheenä vain `xtalk` 0,35:n väärä rpm ilman tuomiota), ja 15 solussa 144:stä
sekä M että C lukittuvat 8/8 ja N 0–1/8. Suunta on turvallinen: ei rpm:ää, ei tuomiota,
mittari näyttää "ei signaalia". Ensimmäinen nauhoitus (`tools/sim_fit.py`) kertoo, onko
paluuaalto oikealla moottorilla näin suuri. Se kertoo myös todellisen `xtalk`in: D16:n
mukaan SE-letkut puristetaan kiinni, joten ristivuoto voi olla lähellä nollaa. `xtalk`
0:lla eroa M:ään ei ole.

### Kysymykset omistajalle

1. **Saako joutokäyntialue jäädä lukituksettomaksi, kun paluuaalto on suuri ja
   ristivuotoa on, kunnes nauhoitus näyttää paluuaallon koon? Vai tehdäänkö
   omistajuuspäätöksen myöhentäminen nyt?** Myöhentäminen tarkoittaa, että omistajuus
   päätetään, kun pulssi on noussut enemmän kuin nyt (~0,3 × syvyys). Se lisää
   kirjausviivettä noin 4–6 ms joutokäynnillä ja muuttaa lukitusaikoja, joten goldenien
   lukitusajoista johdetut arvot johdettaisiin uudelleen. Vakioiden säätö kartoituksen
   mukaan ei auta: katselmoijan mutanttikokeessa nousurajan nosto 0,75 → 0,9 korjasi osan
   soluista ja rikkoi toisia.
2. **Letku irti -tila (§8 rivi 6):** ehjät kanavat jäävät paluuaallon ja ristivuodon kanssa
   ilman lukitusta (900 / 0,3 / 40 / −30, 1500 / 0,3 / 20 / −30). `base` −45:llä ehjä kanava
   lukittuu välillä irrotetun sylinterin vuotoon (täysi jakso, keskiarvo ja rpm oikein,
   merkki väärä). Näytetäänkö irti-tilassa ehjien kanavien rpm, ja riittääkö oikea
   keskiarvo, vaikka merkki on väärä?
3. **2000 rpm, `xtalk` 0,3, `peak` 40–60:** N hylkää 40–48 % sykleistä, ja kanavan rpm
   poikkeaa 8 toteutuneesta syklistä 0,7–1,35 %. Rivin 3 raja on 1 %, ja kartoituksen 5 %:n
   mittari ei näe eroa. Hyväksytäänkö tämä D12:n ikkunan ylälaidassa, vai kuuluuko se
   kohdan 1 korjaukseen?

### Toteuttajan päättämät rajat ja vakiot (kysymyksinä)

| vakio / raja | arvo | perustelu | kiinnitys |
|---|---|---|---|
| `kLeakRise` | 2 | 1 / suunnitteluraja `xtalk` 0,5 | 2,4 yhdessä `kLeakFall` 0,72:n kanssa kaatuu, mutta 2,4 yksin selviää testeistä |
| `kLeakFall` | 0,6 | pudotusehto, jotta pelkkä nousu (letku irtoaa, anturi palaa) ei estä; aiemmin `kLeakRise × kMarkFrac` | ks. yllä |
| `othersHigh`-marginaali | `kVentKpa` (12 kPa) | sama kuin tasotestissä | 0,8 × selviää testeistä |
| muiden kanavien taso letku irti -testissä | kalibroitu x | yhdenmukaisuus oman kanavan kanssa | suodatettu y selviää testeistä; vain oman kanavan x on testin perustelema |
| testitapausten solut | `test_return_wave_*`, `test_hose_off_after_start_from_atmosphere` | toteuttaja ja katselmoija | assertit: 0 väärää (tehtävänanto), 1 % (rivi 3), D1 0,1 kPa |
| kartoituksen rajat | virhe 5 %, asettuminen 3 s, kesto 8 s, toleranssi 1 siemen | dsp-kartoitus.md §3 | – |
