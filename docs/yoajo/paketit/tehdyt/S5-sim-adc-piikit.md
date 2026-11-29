# S5 — EngineSim: mitatut ADC-piikit simulaattoriin

**Laji:** rakennus. **Laitekoodi:** kyllä (`firmware/src/core/engine_sim.h`, `sim_api.h`).
**Riippuvuus:** WP-9 on `dev/integraatio`ssa.

## Mitattu totuus (ei saatavilla yöllä muualta)
jatko.md, penkkitesti 30.–31.10.2026 (`tools/serial_record.py`, 1 kHz, protolevy ilman
pinnien 100 nF:ää): kohina 3,5 mV RMS levossa (3,8–4,1 mV puhelin yhdistettynä), lisäksi
satunnaisia **±80–90 mV:n yksittäisiä piikkejä noin kerran sekunnissa** kanavaa kohden.
EngineSim mallintaa nyt vain gaussisen kohinan (`noise`).

## Miksi
WP-9:n nollauksen vakausportti (`zero_settle_kpa` 0,1 kPa / 1 s) ja letkuvian hystereesi on
viritetty simulaattorilla ilman piikkejä; WP-9 kirjasi tämän avoimeksi riskiksi. Piikki on
80–90 mV ≈ 3,5 kPa yhdessä näytteessä.

## Tehtävä
Lisää EngineSimiin piikkimalli (amplitudi mV ja taajuus /s, kanavakohtaisesti riippumaton) ja
`/api/sim`-avaimet (lisäys, ei olemassa olevan muutosta; docs/firmware.md §5:n avainlista ja
`tools/mock_server.py`:n vastine). Oletus 0 = nykyinen käytös. Mittaa piikeillä
(80–90 mV, 1/s): automaattisen nollauksen onnistuminen ja aika, väärät letkuvika- ja
drift-liput, lukitusaika ja D3-erotuksen hajonta. Lisää testit, jotka lukitsevat, ettei
mitattu piikkitaso riko näitä.

## Pysyttävä totena
`noise`-avaimen ja muiden avainten merkitys ennallaan; vanhat siemenet tuottavat samat
näytteet, kun piikit ovat pois (test_engine_sim).

## Valmis kun
Testit ajettu piikeillä ja ilman, ja PR:ssä on taulukko mitatuista vaikutuksista. Jos jokin
WP-9:n kynnys ei kestä mitattua piikkitasoa, se on **Kysymykset**-kohta (kynnys on omistajan),
ei hiljainen muutos.

## Tulos 29.11.2026 (haara wp/s5-adc-piikit, yhdistetty dev/integraatioon)

Mitatulla tasolla (80–90 mV, 1/s) yksikään WP-9:n portti ei pettänyt; kynnyksiin ei koskettu.
3/s ja 10/s ovat herkkyysajoja. Avoimet kysymykset: [docs/jatko.md](../../../jatko.md).

Kohina 4 mV RMS, siemenet 1–16 (kohina 4 mV RMS, siemenet 1–16; tick 20 Hz kuten Bench; master SYL 1; vaihteluväli siemenistä)

| Mittari | 0 | 80 mV 1/s | 90 mV 1/s | 90 mV 3/s* | 90 mV 10/s* |
|---|---|---|---|---|---|
| Kylmä automaattinen nollaus | 3,05 s | 3,05 | 3,05 | 3,05 | 3,05 |
| Levossa jokin muu tila kuin NoSignal (16 × 10 s) | 0 | 0 | 0 | 20 tickiä (1 siemen) | 0 |
| Pitkä lepo 8 × 600 s: väärät pulssijaksot | 0 | 0 | 0 | 1 (2/s: 0) | 27 |
| Levon tason 1 s:n vaihteluväli (raja 0,1 kPa) | 0,018–0,027 | 0,022–0,033 | 0,024–0,035 | 0,032–0,196 | 0,052–0,187 |
| Sammutus -> NoSignal | 1,00–1,05 s | samat | samat | samat | samat |
| Sammutus -> nollaus (WP-9-raja 4,25 s) | 4,05–4,15 | 4,05–4,15 | 4,05–4,15 | 4,10–4,25 | 4,10–4,30 |
| Nollauksen offset-virhe (raja ±0,05) | ≤0,028 | ≤0,028 | ≤0,027 | ≤0,030 | ≤0,040 |
| Lukitus (rpm valid) / ensimmäinen tuomio | 1,40 / 4,45 s | samat | samat | samat | samat |
| Väärä letkuvika / letku-cond / drift-lippu (16 × 50 s) | 0 | 0 | 0 | 0 | 0 |
| Vihreän välkyntä | 0 | 0 | 0 | 0 | 0 |
| D3: d:n hajonta, SYL 2 / SYL 3 (kPa) | 0,019–0,025 / 0,018–0,024 | 0,020–0,026 / 0,018–0,024 | 0,020–0,026 / 0,019–0,024 | 0,019–0,027 / 0,020–0,026 | 0,022–0,030 / 0,022–0,028 |
| D3: suurin \|d − totuus\| yhdessä tickissä | 0,061–0,090 | 0,060–0,096 | 0,061–0,097 | 0,061–0,105 | 0,073–0,133 |
| D3: keskiarvon virhe | 0,001–0,019 | 0,004–0,021 | 0,004–0,022 | 0,005–0,033 | 0,002–0,056 |
| Spread-mediaani (totuus 0,7) | 0,689–0,714 | 0,687–0,719 | 0,687–0,719 | 0,683–0,723 | 0,652–0,728 |
| 3000 rpm 60 s ilman driftiä / 20 rpm / 2 s: liputetut tickit | 0 / 0 | 0 / 0 | 0 / 0 | 0 / 0 | 0 / 0 |
| 60 rpm / 2 s tunnistus | 2,70–3,30 s | samat | samat | samat | samat |
| Letkuvika rajalla: poistui FaultHosesta / otsikon vaihtoja | 0 / ≤1 | 0 / ≤1 | 0 / ≤1 | 0 / ≤1 | 0 / ≤1 |
| SYL 2 letku irti 8 × 600 s: has_pulse / FaultHosesta poistumiset | 0 / 0 | 0 / 0 | 0 / 0 | 0 / 0 | 0 / 0 |

*3/s ja 10/s ovat herkkyysajoja, eivät mitattu taso. Kohinalla 2 mV tulokset ovat samanlaiset; 90 mV 10/s antaa silloin 20 väärää tickiä yhdessä siemenessä.

dsp_sweep piikeillä (lisätty --sim noise=4, vertailu samaan ilman piikkejä):
- Oletusruudukko: 3/288 solua eroaa.
- base −45: 2/96 solua eroaa.
- Joutoalue: 7/144 solua eroaa.
- Väärä tuomio, väärä rpm_too_high ja hiljaa väärä cv: 0 → 0 kaikissa.
- Erot ovat lukitusosuuksia jo ennestään heikoissa soluissa (Avoimet 6:n alue). Esimerkiksi 800/0,35/45/−45: 1,00 → 0,93 ja 900/0,5/60/−55: 0,50 → 0,61.
