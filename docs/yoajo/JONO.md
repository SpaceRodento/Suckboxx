# Yöajon jono

Paketit, jotka odottavat yötä. Yöajo ottaa **ylimmän rivin, jonka riippuvuus on täyttynyt ja
jota ei ole varattu** ([PROMPTI.md](PROMPTI.md) Y4). Jokaisen paketin koko teksti on omassa
tiedostossaan [paketit/](paketit)-kansiossa; alla oleva taulukko on hakemisto.

Jokaisen paketin on oltava tehtävissä **ilman rautaa, ilman `pio`:ta ja ilman ihmisen
vastausta**. Laitetta vaativa työ kuuluu [docs/jatko.md](../jatko.md):n Avoimet-listaan, ei
tänne. Malli on Zignalmeisterin ja PlantMeisterin `docs/yoajo/`:sta (31.10.2026).

## Säännöt lyhyesti

- **Tunnus on identiteetti, ei paikka.** Tunnuksia (S1, S2, …) ei koskaan käytetä uudelleen;
  prioriteetti on taulukon rivijärjestys. Valmis paketti poistuu taulukosta, ja sen tiedosto
  siirtyy `paketit/tehdyt/`-kansioon.
- **Riippuvuus täyttyy, kun se on yhdistetty `dev/integraatio`on.** Tarkista puusta, älä tästä
  tiedostosta.
- **Törmäys koskee vain avointa työtä.** Kaksi pakettia törmää, jos ne koskevat samaa tiedostoa
  ja toinen on avoin PR tai elävä `yo/<ID>-*`-varaus. Johda törmäys diffeistä
  (`python3 tools/gh_api.py files <n>`), ei pakettien muistiinpanoista.
- **Laitekoodi** = `firmware/src/`. Enintään kaksi laitekoodipakettia yössä (Y5), koska
  jokainen vaatii seuraavana päivänä ihmisen laitetestin.
- **Kaksi pakettilajia.** Rakennuspaketti tuottaa koodia. Katselmuspaketti tuottaa löydöksiä:
  tuore sessio lukee olemassa olevan muutoksen koodia ja päätöksiä vasten. Katselmoija ei saa
  olla sama sessio kuin kirjoittaja.
- **Mikä on yöajon päätettävissä:** mekanismi kyllä, tarkoitus ei (Y8). Uusi kynnys, joka
  sisältää arvovalinnan, on kysymys omistajalle, ei paketin ratkaisu.

## Jono

| # | Tunnus | Paketti | Laji | Laitekoodi | Riippuvuus |
|---|---|---|---|---|---|
| 1 | S10 | [Mockin lomakejäsennys laitteen kaltaiseksi](paketit/S10-mock-lomakkeet.md) | rakennus | ei | S8 |
| 2 | S13 | [Käytösmatriisin UI-sarake vastaan koodi, ja rivi 11](paketit/S13-matriisi-ui-sarake.md) | katselmus | ei | S6 |
| 3 | S7 | [Mutaatiotestauksen työkalu coreen](paketit/S7-mutaatiotyokalu.md) | rakennus | ei | – |
| 4 | S15 | [Korjausehdotuksen luonnos ESPAsyncWebServerille (ei lähetetä)](paketit/S15-upstream-luonnos.md) | dokumentaatio | ei | R13 |

Tehty päiväistunnossa 31.10.2026 (tiedostot [paketit/tehdyt/](paketit/tehdyt)): S1, S2, S6,
S8, S9. Päiväistunnossa 29.11.2026: S11, S12, S14, S16, S3, S4, S5. Samana päivänä tehtiin päiväistunnon omat katselmukset ja paketit R13, WP-15 ja WP-16
([docs/paketit.md](../paketit.md)).

## Ehdotukset

Yöajo kirjoittaa tänne ehdotuksen, kun yksikään jonon paketti ei ole otettavissa
(PROMPTI.md). Muoto: **Ongelma** (todisteineen, tiedosto ja rivi) / **Pysyttävä totena** /
**Valmis kun** / **Laitekoodi** (kyllä/ei). Päiväistunto muuttaa hyväksytyn ehdotuksen
paketiksi.

*(tyhjä)*
