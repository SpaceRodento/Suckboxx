#pragma once
// Suckboxx core - signaalinkäsittely (WP-2, docs/firmware.md §4.2).
//
// Muuntaa 1 kHz:n kalibroidut kPa-näytteet kanavittain D1-luvuiksi (syklin
// keskiarvo, minimi, huippu-huippu) ja kierrosluvuksi. Koko käytösmatriisi (§8)
// nojaa näihin lukuihin, joten tämän moduulin virhe näkyy suoraan vääränä
// säätöohjeena.
//
// Ketju per kanava:
//
//   kPa ──┬──► EMA ───────────────────────────────────────► level_kpa (aina voimassa)
//         ├──► 4. kert. Butterworth-LP ──► suhteellinen Schmitt ──► pulssiehdokas
//         │      (rengaspuskuri)            └► keskikohta, omistajuus ──► oma pulssi
//         └──► suodattamaton integraali omasta keskikohdasta omaan ──► D1-keskiarvo
//   mV ───────► vika- (rivi 7) ja saturaatiomonitori (rivi 10)
//
// Suodatettua signaalia käytetään VAIN siihen, missä pulssit ovat. Keskiarvo
// lasketaan suodattamattomasta signaalista täsmälleen yhden syklin yli (oman
// pulssin keskikohdasta seuraavaan), jolloin letkuresonanssi ja kohina
// keskiarvoistuvat pois ilman suotimen viivettä (D1). Jakso ja rpm tulevat
// samoista keskikohdista: laskevan ja nousevan reunan puoliväli tasolla pohja +
// 0,3 x syvyys, joka ei riipu laukaisukynnyksestä eikä pulssin koosta.
//
// Pulssin omistajuus (isOwn). Sylinterien imut ovat 240 kampiasteen välein, ja
// Dsp saa kaikki kolme kanavaa samalla näytteellä. Vuotopulssin (xtalk) keskellä
// sen aiheuttanut sylinteri on omassa imussaan, joten sen kanava putoaa samaan
// aikaan 1/xtalk-kertaisesti; oman pulssin keskellä muut kanavat näkevät vain
// vuodon. Pulssi on kuoppa: pudotus (huipusta ennen pulssia keskikohtaan) ja
// nousu (keskikohdasta nykyhetkeen). Se on oma, kun jokaisen muun kanavan
// samanaikainen kuoppa on pienempi - pudotus TAI nousu enintään (1 -
// kOwnMargin) x oma - eikä mikään muu pudonnut kanava nouse vuodon omistajan
// tavoin (>= kLeakRise x oma nousu). Vuodolla omistaja putoaa ja nousee
// 1/xtalk-kertaisesti, yhteisellä alipaineen askeleella kaikki yhtä paljon,
// omalla pulssilla muut xtalk-kertaisesti. Suhde ei riipu sylinterien
// pulssien keskinäisestä koosta. Positiivinen paluuaalto (H1) heti imun
// jälkeen tekee muihin kanaviin pelkän pudotuksen (edeltävän sylinterin aalto
// laskee oman pulssin aikana) tai pelkän nousun (seuraavan sylinterin imu
// nousee aaltoonsa), ei kuoppaa (ks. isOwn). Vertailu tehdään AINA muihin
// kanaviin lukituksesta riippumatta - fysikaalinen tieto on olemassa
// käynnistyksestä lähtien, joten kanava ei voi lukittua vuotojen rytmiin.
// Tasainen kanava putoaa ~0 eikä estä mitään; jos kaikki muut ovat
// tasaisia, jokainen pulssi on ehdokas (varatila). Ainoa poikkeus: kanava,
// joka ei ole elävä (ks. todistajat alla), jätetään vertailusta, kun kolmas
// kanava on elävä. Vuoto ei koskaan ole syklin raja eikä päivitä viitteitä.
//
// Vikaantunut kanava: anturin mV alueen ulkopuolella (rivi 7) tai letku irti
// (kanava ilmanpaineessa: kalibroitu näyte yli -kVentKpa ja yli kVentKpa
// kummankin muun yläpuolella, myös niiden kahden viimeisimmän oman
// pulssivälin suurimman näytteen yläpuolella - paluuaallon huippu käy
// ilmanpaineessa jokaisessa sylinterissä) -> kanava on heti kuollut (ei vertailukanava,
// ei omia pulsseja, ei todistaja) ja asettuu palattuaan kRing näytettä kuten
// käynnistyksessä; D1-ketju katkeaa, joten vian ylittävää sykliä ei kirjata.
// Takaisin kytketyn letkun tasoaskel (koko alipaine, 25-55 kPa) ei siten ole
// oma pulssi, todistaja eikä muiden pulssin estävä pudotus. Asettunut kanava
// on elävä vasta ensimmäisestä uudesta omasta pulssistaan, jonka pudotuksen
// on oltava >= kOwnFloor x ennen vikaa mitattu oma syvyys (suotimen
// asettumisen ylitys ei ole pulssi); ennen vikaa mitattu, vielä tuore pulssi
// ei tee siitä pakollista todistajaa. sensor_fault-lippu
// nousee edelleen vasta fault_hold_s:n jälkeen. has_pulsen aikakatkaisu
// tyhjentää kanavan omien pulssien historian; kun yhdelläkään kanavalla ei
// ole has_pulsea, myös opittu sytytysjärjestys unohdetaan (letkut voidaan
// kytkeä pysähdyksen aikana uudelleen).
//
// Sykli = kaksi peräkkäistä omaa pulssia. Kirjataan, kun
//  - jakso on rpm-alueella ja pulssi läpäisee amplitudiehdon (ampOk);
//  - haussa (ei has_pulse) kolme peräkkäistä omaa pulssia ovat samankokoisia
//    (jokainen pari);
//  - todistajat (confirm): toinen kanava todistaa, kun se on elävä (asettunut,
//    asettumisen jälkeen oma pulssi, joka on tämän kanavan toiseksi
//    viimeisimmän oman pulssin jälkeen). Vian jälkeen asettuvan kanavan ennen
//    vikaa mitattu oma pulssi syklin sisällä äänestää, mutta sitä ei vaadita.
//    Todistajan omia pulsseja on syklin sisällä täsmälleen yksi ja omalla
//    paikallaan: tätä kanavaa seuraava sylinteri 1/3:n, edeltävä 2/3:n kohdalla
//    +- kSlotTol. Järjestys (sylinterit + letkujen kytkentä) opitaan
//    äänestämällä kaikista todistuksista (order_). Kaksi pulssia tai väärä
//    paikka hylkää syklin (ohitettu pulssi, 2T: säilynyt merkki osuu toisen
//    kanavan paikalle); nolla ei äänestä - kuollut tai heikko kanava ei estä
//    muita.
//  - vähintään yksi todistaja. Yhden todistajan syklissä rajapulssit
//    samankokoiset (kaasunlisäyksen 2T: kutistuva pulssi); tauon jälkeen
//    rajapulssi saa kasvaa 1...2 x (kaasunlisäyksen lopussa pulssit kasvavat
//    takaisin juuri silloin, kun vika tai irti oleva letku jättää yhden
//    todistajan). Lisäksi
//    todistajan paikka nopeuden muutoksella korjattuna (s + (1 - jakso /
//    edellinen oma väli) / 9) kSlotTolSingle:n sisällä: nT-välissä
//    yksittäinen merkki osuu paikalleen (k + 1/3) / n:ssä tai (k + 2/3) /
//    n:ssä, mutta nopeuden muutos ei selitä sen siirtymää. Tauon jälkeen
//    (jakso tavallinen, mutta edellisestä hyväksytystä yli kBothRatio x
//    viite) edellinen oma väli voi olla ohitetun pulssin 2T. Jos se on silti
//    syklin mittainen (+-kSmallPulseRatio, "rytmi"), paikan on oltava s +-
//    (|siirtymä| + kSlotTolSingle): nopeuden muutoksen suuruus on tiedossa,
//    suunta ei. Jos todistajan edellinen oma väli on syklin mittainen, tämän
//    syklin alkupulssin on osuttava todistajan syklissä vastapaikalle (1 - s)
//    +- kSlotTol. Ilman rytmiä ja vastapaikkaa paikallaan oleva todistaja
//    riittää (ks. poikkeus alla: letku irti, xtalk 0,5). Pitkä sykli (yli
//    kBothRatio x tuorein jakso: viite tai sitä lyhyempi edellinen oma väli)
//    tai pitkä tauko edellisestä hyväksytystä (yli kBothRatio x viite: rpm:n
//    pudotus tai kaikki ohittivat pulsseja) vaatii kaikki elävät todistajat.
//  - varatila (ei eläviä todistajia, esim. kaksi letkua irti): kolme
//    samankokoista omaa pulssia ja jakso edellisen oman välin ja viitteen +-
//    kFallbackWindow sisällä.
// Uusi jakso kelpaa heti ilman viitettä (todistajien paikat eivät riipu
// kierrosluvusta), joten rpm:n muutos näkyy noin yhden uuden jakson päästä.
// Jakson hypätessä yli 1,5-kertaiseksi tai alle 0,55-kertaiseksi näytön
// keskiarvo alkaa alusta, ja hypännyt sykli (osin vanhaa käyntiä) jätetään
// siitä pois; näyttö pysyy sen yhden syklin ajan edellisissä arvoissa.
//
// Laukaisu (suhteellinen Schmitt) tarvitsee pulssin koon A. Kaasunlisäyksessä
// kaikkien sylinterien pulssit kutistuvat yhtä aikaa: A laskee muiden kanavien
// tuoreeseen omaan syvyyteen (peerDepth), ja jos rajaa ei tule 1,2 x jakson
// aikana, A vaimenee (kDecayStart; jakso = tuorein jakso, kun muut kanavat
// pulssivat, varatilassa viite). Vuotopulssi saa laukaista - omistajuus
// hylkää sen.
//
// Mitatut rajat (EngineSim -> mV -> nimellinen kPa -> Dsp, oletusparametrit:
// resonanssi, kohina, 1 % jitter; 8 siementä x 12 vaihetta x xtalk 0/0,3/0,5,
// heikon sylinterin ja muut varianttiperheet xtalk 0/0,3; väärä sykli = jokin
// merkki (loppu, loppu - jakso) osuu lähimpänä toisen sylinterin imuun tai
// merkit eivät ole saman sylinterin peräkkäiset imut):
//  - Väärät syklit: 0 rpm-pudotuksissa (askel, ramppi 150 ms-1 s, kaasun
//    katkaisu 100-700 ms), blipeissä (850/950 -> 1500...3000, nousu 150-600
//    ms, pika- ja tuplablipit), alipaineen askelissa ja rampeissa (8-25 kPa,
//    20-200 ms, 600-950 rpm, jitter 1 ja 5 %), käynnistyksissä ja 1,1-1,5 s:n
//    pysähdyksen jälkeen (600-1500 rpm, xtalk 0...0,5, myös heikko sylinteri
//    0,3-0,5 x). Heikko sylinteri (0,4-0,5 x, xtalk 0/0,3) rpm-pudotuksissa,
//    blipeissä ja alipaineen muutoksissa: 0; samoin jitter 3 %. Anturi alas
//    tai ylös tai letku irti 20-400 ms (ja takaisin) blipin ympärillä tai
//    alipaineen askeleessa: 0 myös vikaantuneella kanavalla (1,32 M ajoa).
//    Yksi letku irti koko ajan pika-, tupla- ja tavallisissa blipeissä 3000
//    rpm:ään: 0 (xtalk 0...0,5, 138240 ajoa). Kanavan rpm ei ylitä 1,05 x
//    todellista.
//    Hyväksytyt harvinaiset poikkeukset, joissa terve kanava voi kirjata
//    2T/3T- tai vuotosyklin (kierroksen 7 mittaus): heikko sylinteri (0,4-0,5
//    x) tauollisissa tupla- ja kolmoisblipeissä (59/82944 ajoa) ja
//    tauottomassa tuplablipissä 200 ms:n nousulla (0,4 x, xtalk 0,3:
//    2/69120); 3 %:n jitter tauollisissa tupla- ja kolmoisblipeissä
//    (7/12288); 100 ms:n nousun blipit (heikko sylinteri 74/41472, letku irti
//    96/10368, xtalk 0/0,15 281/6912); xtalk 0,5:llä yhden todistajan
//    tauon jälkeinen vuotosykli: letku irti, tuplablippi 950 -> 3000 (nousu
//    200 ms, tauko 100 ms) 1/82944 ja yksittäinen blippi (nousu 250 ms)
//    2/82944, sekä kaikki letkut kiinni ja lyhyt (50-300 ms) vika toisella
//    kanavalla samassa tuplablipissä (9 riviä 8 x 12 -ruudukossa); xtalk 0,5
//    pikablippi (nousu ja lasku 200 ms), jonka alkuun päättyy 100 ms:n vika:
//    yksi 5T kahden todistajan aliaksena 1/40320. Siinä ainoan todistajan edellinen oma
//    pulssi oli 6,5 jaksoa aiemmin eikä edellinen oma väli ollut syklin
//    mittainen, joten syklin alkua ei voi tarkistaa; tarkistus (hylkäys tai
//    odotus todistajan seuraavaan pulssiin) maksoi kokeiluissa letku irti
//    -tilanteissa has_pulse-pudotuksia (4b27feb:hen verrattuna 18 -> 22 ajoa,
//    600 rpm:n joutokäynniltä 1117 -> 1938) ja jopa 150 ms pidempiä välejä.
//  - Terveen kanavan has_pulse ei putoa näissä (paitsi alla). Pisin väli:
//    rpm-askel alas <= 2 uutta jaksoa + 30 ms (850 rpm: 312 ms, 600 rpm: 381
//    ms), kaasun katkaisu 4500 -> 1500 / 150 ms 288 ms; blip nousu >= 300 ms
//    <= 296 ms, 150 ms <= 363 ms (xtalk 0,5: 412 ms), pika- ja tuplablip <= 391
//    ms (xtalk 0,5: 568 ms); alipaineen askel <= 3,05 jaksoa (5 % jitter 3,21),
//    ramppi 200 ms 1,05 (5 %: 1,15), 20-100 ms <= 3,07 jaksoa. Vika 20-400 ms
//    blipin ympärillä (777600 ajoa, has_pulse ei putoa): nousu 150 ms <= 413
//    ms (xtalk 0,5: 529 ms), 300 ms <= 354 ms (xtalk 0,3: 394, 0,5: 434 ms),
//    pikablip <= 462 ms (xtalk 0,5: 572 ms), tuplablip <= 553 ms (xtalk 0,5
//    tauon kanssa: 890 ms) - paitsi xtalk 0,5:n tauottomassa tuplablipissä
//    850 -> 3000: <= 992 ms, 49/8640 tämän solun ajoa yli 900 ms:n (20-100
//    ms:n vika 16/5184, 250-400 ms 33/3456; 50 ms:n tauolla 12/40320, <= 989
//    ms). Siinä vika jättää terveen kanavan
//    tauon jälkeen yhden todistajan varaan toisen blipin alussa, jolloin
//    pulssi kutistuu (22 -> 14 kPa) ja rajapulssien samankokoisuus hylkää
//    oikean syklin; seuraavat ovat 2T:itä. Kutistuvan pulssin poikkeus (0,49
//    ... 1 x) jätti 8 x 12 -ruudukossa 2 ajoa yli rajan (<= 987 ms) ja päästi yhden todistajan
//    2T:itä läpi (letku irti, 100 ms:n nousu: 23 -> 26 / 2592 ajoa; rytmi ja
//    vastapaikka kunnossa), joten sitä ei käytetä. Alipaineen askeleessa <=
//    4,05 jaksoa (askel 2 + vika 1); letku irrotetaan joutokäynnillä: muiden
//    väli 145 ms (ei menetettyä sykliä).
//  - Jokaisen kanavan rpm ja keskiarvo 1,5 s muutoksen jälkeen: rpm <= 0,39 %,
//    keskiarvo <= 0,052 kPa (5 % jitter: 0,085); RpmEstimate 1,2 s jälkeen <=
//    0,7 %. (600 rpm:llä 8 sykliä = 1,6 s, joten 1,5 s:n kohdalla näytössä on
//    vielä muutosta edeltävä sykli: kaasun katkaisu 2500 -> 600 0,42 kPa,
//    alipaineen askel -58 -> -45 kPa 3,3 kPa.) Lyhyt vika ei vääristä
//    vikaantuneen kanavan keskiarvoa (ketju katkeaa).
//  - Yksittäisen syklin jakso vs toteutunut < 3 %, paitsi kaasun katkaisu 3000
//    -> 850 / 300 ms <= 9,6 % ja 4500 -> 1500 / 150 ms <= 9,1 % (suodatettu 4
//    kPa:n pulssi rampin päällä siirtää keskikohtaa) sekä hetkellisen rpm-askeleen
//    ylittävä sykli <= 16,3 % ja sen naapuri <= 10,1 % - merkit silti oikeissa
//    imuissa.
//  - Lukitus ilmanpaineesta: 600 rpm 653 ms, 850 rpm 467 ms, 950 rpm 418 ms,
//    1500 rpm 270 ms, 3000 rpm 157 ms (<= 3,5 sykliä + 40 ms; 3000 rpm 3,9
//    sykliä); 1,1-1,5 s:n pysähdyksen jälkeen 664 / 475 / 428 / 287 ms. Liitos
//    käyvään 6000 rpm:ssä 110 ms (asettuminen 37,5 ms on jo ~2 sykliä). Heikon
//    sylinterin kanssa terveet lukittuvat <= 664 ms (600 rpm). Letkut 2 ja 3
//    vaihdetaan pysähdyksen aikana: lukitus <= 653 ms (600 rpm), käynnin
//    aikana has_pulse ei putoa (väli <= 3,7 jaksoa).
//  - Pienin havaittava imupulssi: 850-1500 rpm 1-1,5 kPa, 3000 rpm 2, 4500 rpm
//    2,5, 6000 rpm 4,5 kPa; xtalk 0,3:lla 3 / 3,5 / 6,5 kPa (6000 rpm 4 kPa
//    xtalk 0,3: 93 % sykleistä). Rpm-virhe rajallakin <= 1 %.
//  - Kohina: hyst_min_kpa 0,3 kestää 0,5 kPa RMS (+ 3 kPa 112 Hz) ilman väärää
//    sykliä; 0,6 kPa: 6 väärää 8 minuutissa (S5a: nosta hyst_min ~0,5:een).
//  - Hajonta (rivi 2): jitter 5 % -> cv 0,046, 15 % -> 0,140 (totuus 0,137).
//  - Viive: sykli kirjataan, kun sen päättänyt pulssi on noussut takaisin
//    merkkitasolle, ~15-20 ms imun keskikohdan jälkeen; uusi kierrosluku
//    näkyy noin yhden uuden jakson päästä.
//  - Kaikki yllä olevat mittaukset on tehty ennen paluuaaltokorjausta (haaran
//    3b1f5bd koodilla); test_dsp:n mittausrivit ovat korjauksen jälkeen samat
//    paitsi rpm max xtalk 0,3:n alipaineaskeleessa ja -rampissa 1,007 ->
//    1,009-1,010 x.
//  - Positiivinen paluuaalto (EngineSim peak, 29.11.2026, tämä koodi;
//    tools/dsp_sweep, 8 siementä, docs/dsp-kartoitus.md §8). Ruudukko 600-3000
//    rpm x xtalk 0/0,15/0,3/0,5 x peak 0/20/40/60 x base -10/-30/-45/-55:
//    väärä tuomio, väärä rpm_too_high ja yli 5 %:n rpm-virhe 0 solua 384:stä
//    (7fdc0cb: 7 / 13 / 37); lukitusosuus alle 50 % 15 solussa (3b1f5bd:
//    166). Joutokäyntialue 800-1300 rpm x xtalk 0,15-0,35 x peak 35-55 x base
//    -40/-45/-50 (144 solua): väärää 0, mutta lukitusosuus alle 50 % 27
//    solussa ja 15 solussa sekä 7fdc0cb että 3b1f5bd lukittuvat 8/8 ja tämä
//    0-1/8 (esim. 1000 / 0,15 / 55 / -45, 1300 / 0,35 / 45 / -45). Heikkous
//    ei rajoitu base -55:een eikä xtalk 0,5:een: se on koko alue, jossa
//    paluuaalto on >= 2 x imun syvyys (peak >= 40-45 / depth 20) ja
//    ristivuotoa on. Tunnettu raja, ks. Suunnittelurajat. Tiukka tarkistus
//    (test_return_wave_with_crosstalk_locks_on_intake, 9 solua x 4
//    siementä): väärät 0; kanavan rpm <= 0,28 % paitsi 2000 rpm:n soluissa
//    0,7-1,35 % (40-48 % sykleistä hylätään). Golden sim_return_wave_h1
//    lukittuu 4,42 s:ssa (900 rpm, base -30, peak 40).
//
// Suunnittelurajat:
//  - xtalk 0,5 (omistajuuden marginaali 1 - xtalk >= 0,5 > kOwnMargin)
//    kolmella kanavalla ja yhden letkun ollessa irti. Yksi letku irti
//    (FaultHose, rivi 6): yksi todistaja ei seuraa äkillistä hidastumista,
//    joten rpm-pudotuksen väli on pidempi (ramppi 3000 -> 850 / 150 ms <= 422
//    ms, askel 2500 -> 600 <= 526 ms, 6000 -> 850 <= 895 ms). Pika-, tupla-
//    ja tavallisissa blipeissä 3000 rpm:ään terveen kanavan has_pulse ei
//    putoa (145152 ajoa; kierroksella 6 xtalk 0,5:n tuplablipissä 18/6912
//    ajoa, 1,41 s), pisin väli xtalk 0,5:n tauottomassa tuplablipissä 987 ms
//    (tauon kanssa 890 ms). Hetkellinen
//    rpm-askel (vain simulaattorissa, /api/sim) letkun ollessa irti voi
//    kirjata yhden väärän syklin (askeleet 3000 -> 850, 4500 -> 1500, 6000 ->
//    850, xtalk 0,3/0,5: 64/2304 ajoa, sama kuin 5a45dc7; lyhyt vika askeleen
//    kohdalla 224/24192): ensimmäinen uuden käynnin vuoto on vanhan oman
//    pulssin kokoinen (4,8 vs 5,1 kPa, leveys 9,5 vs 9,4 ms) ja osuu vanhaan
//    jaksoon (+7 %).
//  - Kaksi letkua irti (varatila, yksi kanava): has_pulse putoaa rpm:n
//    muuttuessa (blipit, katkaisut ja askeleet; väli <= 1,7 s) ja muutamassa
//    alipaineen askeleessa (20/15552 ajoa); väärä sykli hetkellisessä
//    rpm-askeleessa (xtalk 0,3/0,5: 177/2304 ajoa) ja 150 ms:n rampissa
//    3000 -> 850 xtalk 0,5:llä (8/288). Tasaisessa käynnissä, alipaineen
//    muutoksissa ja xtalk 0/0,3:n blipeissä ja katkaisuissa 0. Tila on
//    FaultHose (rivi 6).
//  - Irrotettu letku tunnistetaan, kun muut kanavat ovat yli kVentKpa (12
//    kPa) ilmanpaineen alapuolella: lähes täydellä kaasulla (alipaine < 12
//    kPa) takaisinkytkennän askel on vastaavasti pieni. Kanava, joka on
//    synkronointivirheen vuoksi yli 12 kPa muita korkeammalla JA lähellä
//    ilmanpainetta, tulkittaisiin irrotetuksi. Muiden kanavien on lisäksi
//    oltava kahden viimeisimmän oman pulssivälinsä ajan yli kVentKpa
//    irrotetun alapuolella: jos niiden paluuaalto käy lähellä ilmanpainetta
//    (base -30, peak >= 20), irrotettua letkua ei tunnisteta tasostaan, ja
//    takaisinkytkennän askel kulkee tavallisena ehdokkaana omistajuuden läpi
//    (ei mitattu; FaultHose tulee statuksen tasosta, rivi 6). Marginaali
//    muiden huippuun on sama kVentKpa (toteuttajan valinta, ei testin
//    kiinnittämä: 0,8 x kVentKpa menee kaikista testeistä läpi). Muiden
//    kanavien taso luetaan kalibroidusta näytteestä samoin kuin oman: oman
//    kanavan x on testin perustelema (test_short_fault_keeps_healthy_channels),
//    muiden x vain yhdenmukaisuuden vuoksi (suodatettu y menee testeistä läpi).
//  - Paluuaalto (peak >= 2 x imun syvyys) ja ristivuoto 0,15-0,35: omistajuus
//    päätetään merkkitasolla, kun oma pulssi on noussut vasta ~0,3 x
//    syvyyden, joten nousuvertailu on herkkä aallon jälkivärähtelylle. Kanava
//    jää ilman lukitusta myös joutokäynnin alipaineella (base -40...-50,
//    800-1300 rpm, ks. mittaukset yllä). Suunta on turvallinen (ei rpm:ää,
//    ei tuomiota). Korjausehdotus (ei tehty): päätös myöhemmin, kun pulssi on
//    noussut enemmän; se muuttaa kirjausviivettä ja lukitusaikoja.
//  - Letku irti + paluuaalto + ristivuoto 0,3 (test_return_wave_with_hose_off
//    _never_wrong): ehjät kanavat jäävät ilman lukitusta (900 / 0,3 / 40 / -30
//    ja 1500 / 0,3 / 20 / -30), ja base -45:llä ehjä kanava lukittuu välillä
//    irrotetun sylinterin vuotoon (täysi jakso: keskiarvo ja rpm oikein,
//    merkki väärä).
//  - Heikko sylinteri (0,3-0,5 x muiden syvyydestä): oikein xtalk 0,5:een
//    asti käynnistyksissä ja 0,3:een asti käytössä; sen oma kanava saa jäädä
//    ilman has_pulsea (pikablipeissä ja 4500-6000 rpm:llä se putoaa usein),
//    mutta se ei estä muita - RpmEstimate on mediaani. 0,4 x 6000 rpm:llä
//    (xtalk 0,3) terveet kirjaavat 61-71 % sykleistä, has_pulse pysyy.
//  - Letkujen viive-ero (R1: samat letkut +-2 cm, < 0,1 ms), tasainen käynti:
//    kaikilla letkuilla 1 ms toimii kaikkialla; 2 ms 4500 rpm:ään asti (6000
//    rpm:llä 44 % sykleistä, has_pulse pysyy, väli <= 0,48 s); 3 ms 3000
//    rpm:ään asti (4500 rpm: ei lukitu, 6000 rpm: 31-37 % sykleistä, has_pulse
//    67 %), ja 1/48 ajossa kirjautuu yksi vuotosykli (6000 -> 1500, xtalk 0,3).
//    Yhden letkun ollessa irti (yksi todistaja, kSlotTolSingle): 1 ms
//    kaikkialla; 2 ms 3000 rpm:ään asti, 4500 rpm:llä 93 % sykleistä, 6000
//    rpm:llä terve kanava ei lukitu (1,75 ms: 9-13 % sykleistä, has_pulse
//    putoaa 23/96 ajossa; raja ~1,5 ms).
//  - Hetkellinen sammutus (simulaattori) katkaisee kesken olevan imun:
//    600 rpm:llä 2/96 ajossa (heikon sylinterin kanssa <= 5/96) 5 % lyhyt
//    sykli, jonka toisen merkin imua ei ole olemassa (sama 237da3a:ssa);
//    viisi pysähdystä ajossa: 600 rpm 11-17/96 ajoa, kaikki 60 ms:n sisällä
//    pysähdyksestä.
//
// Testikoukku: jos SBX_DSP_CYCLE_HOOK(kanava, jakso, loppu_int, loppu_frac) on
// määritelty ennen tätä otsaketta, recordCycle kutsuu sitä jokaisesta
// kirjatusta syklistä (native-testit). Määrittelemättömänä ei koodia eikä tilaa.

#include <cmath>
#include <cstdint>

#include "types.h"

namespace sbx {

// ---------------------------------------------------------------------------
// 2. kertaluvun IIR-osa, Direct Form II transposed. DF2T on floatilla
// kaskadimuodoista tarkin (tilat pysyvät signaalin suuruusluokassa) ja vaatii
// vain kaksi tilamuuttujaa.
// ---------------------------------------------------------------------------
class Biquad {
 public:
  // Bilineaarimuunnos esivääristyksellä (prewarp), jotta -3 dB osuu täsmälleen
  // fc:hen myös kun fc/fs ei ole pieni (40 Hz / 1 kHz siirtyisi ilman sitä ~1 %).
  void setLowpass(float fc_hz, float fs_hz, float q) {
    const float k = std::tan(kPi * fc_hz / fs_hz);
    const float k2 = k * k;
    const float norm = 1.0f / (1.0f + k / q + k2);
    b0_ = k2 * norm;
    b1_ = 2.0f * b0_;
    b2_ = b0_;
    a1_ = 2.0f * (k2 - 1.0f) * norm;
    a2_ = (1.0f - k / q + k2) * norm;
    s1_ = 0.0f;
    s2_ = 0.0f;
  }

  // Tilat vakiotulon x lepotilaan. Ilman tätä suodin lähtisi nollasta, ja
  // -55 kPa:n signaali näkyisi käynnistyksessä 55 kPa:n askeleena.
  void prime(float x) {
    s2_ = (b2_ - a2_) * x;
    s1_ = (b1_ - a1_) * x + s2_;
  }

  float process(float x) {
    const float y = b0_ * x + s1_;
    s1_ = b1_ * x - a1_ * y + s2_;
    s2_ = b2_ * x - a2_ * y;
    return y;
  }

 private:
  static constexpr float kPi = 3.14159265f;
  float b0_ = 1.0f, b1_ = 0.0f, b2_ = 0.0f, a1_ = 0.0f, a2_ = 0.0f;
  float s1_ = 0.0f, s2_ = 0.0f;
};

// 4. kertaluvun Butterworth-alipäästö kahtena biquadina.
//
// Miksi 4. kertaluku: letkuresonanssi on 90-215 Hz (SUUNNITTELU.md §2.3) ja
// sen amplitudi on samaa luokkaa kuin pienten (ristivuoto)pulssien. 40 Hz:n
// rajalla 4. kertaluku vaimentaa 90 Hz:n 0,04-kertaiseksi (3 kPa -> 0,12 kPa),
// 2. kertaluku vain 0,2-kertaiseksi, mikä riittäisi heilauttamaan hystereesiä.
// Butterworth, koska tasainen päästökaista ja maltillinen ylitys (~11 %) eivät
// tee pulssin jälkeen kaksoisylityksiä Schmittiin.
class ButterLp4 {
 public:
  void setup(float fc_hz, float fs_hz) {
    // Q-arvot napapareille: 1 / (2 cos(pi/8)) ja 1 / (2 cos(3 pi/8)).
    s_[0].setLowpass(fc_hz, fs_hz, 0.54119610f);
    s_[1].setLowpass(fc_hz, fs_hz, 1.30656296f);
  }
  void prime(float x) {
    s_[0].prime(x);
    s_[1].prime(x);
  }
  float process(float x) { return s_[1].process(s_[0].process(x)); }

 private:
  Biquad s_[2];
};


// ---------------------------------------------------------------------------
// Dsp - julkinen rajapinta docs/firmware.md §4.2.
// ---------------------------------------------------------------------------
class Dsp {
 public:
  // Kiinteät kapasiteetit (periaate 4: ei dynaamista muistia). avg_cycles ja
  // rpm_hist rajataan näihin; 32 sykliä = 4,5 s joutokäynnillä, enempää ei
  // säätönäytössä haluta, ja 64 jaksoa riittää hajonnan arvioon.
  static constexpr int kMaxAvgCycles = 32;
  static constexpr int kMaxRpmHist = 64;

  // Jaksoaikarajojen toleranssi: rpm_min/rpm_max ovat nimellisrajoja, ja ilman
  // toleranssia moottori juuri rajalla hylkäisi jitterin takia joka toisen syklin.
  static constexpr float kPeriodTolerance = 0.10f;
  // Pienin hyväksyttävä (suodatettu) pulssi = tämä x hyst_min_kpa: suodatettu
  // kohina ylittää pelkän hystereesin satunnaisesti (rivit 1 ja 6).
  static constexpr float kMinPulseHystFactor = 3.0f;
  // Raja skaalataan suotimen vahvistuksella syklin perustaajuudella (6000 rpm
  // = 50 Hz -> 0,38); alaraja estää rajan katoamisen, jos rpm_max nostetaan.
  static constexpr float kMinGateGain = 0.25f;
  // Skaalatun rajan varassa hyväksytyn syklin jakso tämän suhteen sisällä
  // edellisestä: kohina ei tuota peräkkäisiä samanmittaisia "syklejä". Sama
  // suhde rajaa tauon jälkeisen vastapaikan tarkistuksen (confirm) todistajan
  // väleihin, jotka ovat yksi jakso: 0,7...1,43 otti mukaan ohitetun pulssin
  // välejä ja hylkäsi oikeita syklejä (letku irti, xtalk 0,5: has_pulse
  // putosi 11 -> 24 ajossa 3456:sta).
  static constexpr float kSmallPulseRatio = 1.25f;
  // Lukituksen haku: kolme peräkkäistä omaa pulssia syvyydeltään tämän suhteen
  // sisällä (moottorin käynnistyksen askel ja kohina eivät toistu tasaisina).
  static constexpr float kEnvStableFrac = 0.7f;

  // Pulssin omistajuus (ks. isOwn). Oma pulssi: jokaisen muun kanavan
  // samanaikainen pudotus tai nousu on vähintään tämän osuuden verran omaa
  // pienempi. Vuotopulssilla molemmat ovat suurempia (omistajan kanava putoaa
  // ja nousee 1/xtalk-kertaisesti), alipaineaskeleella yhtä suuria (kaikki
  // putoavat yhtä paljon), omalla pulssilla (1 - xtalk) >= 0,5 xtalk 0,5:een
  // asti.
  static constexpr float kOwnMargin = 0.25f;
  // Vuodon omistajan nousu: muu kanava, joka nousee vähintään tämän kertaa
  // omaa enemmän ja on myös pudonnut, omistaa pulssin nousun (1 / xtalk >= 2
  // suunnittelurajaan xtalk 0,5 asti). Paluuaallon kanssa kanavan oman aallon
  // lasku ja seuraavan sylinterin imun vuoto muodostavat kuopan, jonka
  // pudotus on oma mutta nousu on vuotoa seuraavan sylinterin noususta
  // aaltoonsa (isOwn).
  static constexpr float kLeakRise = 2.0f;
  // Vuodon omistajan pudotusehto: muun kanavan on myös pudonnut vähintään
  // tämän kertaa oma nousu, jotta pelkkä nousu (letku irtoaa, anturi palaa)
  // ei estä. Toteuttajan valinta 29.11.2026 (0,6 = aiempi kLeakRise x
  // kMarkFrac; oma vakio, jottei merkkitason muutos siirrä omistajuusrajaa).
  static constexpr float kLeakFall = 0.6f;
  // "Samanaikainen" pudotus = minimi pulssin keskikohdan +- tämän monen
  // näytteen sisällä. Suodatetun pulssin pohja on leveä (joutokäynnillä 3 ms:n
  // viive-ero letkuissa muuttaa sitä ~2 %), mutta 6000 rpm:llä naapurisylinterin
  // pulssi on vain 6,7 ms päässä: leveämpi ikkuna (0,25 x pulssin leveys)
  // kasvatti naapurin pudotusta ja hukkasi pieniä omia pulsseja (821 vs 892/1001).
  static constexpr float kOwnHalfWindow = 1.0f;
  // Vian jälkeen asettuneen kanavan ensimmäisen oman pulssin pudotus
  // vähintään tämä osuus sen ennen vikaa mitatusta omasta syvyydestä.
  // Asettumisen jälkeen amplitudiarvio on nolla ja Schmitt laukeaa jo 0,15
  // kPa:n heilahduksesta: asettumisen aikana ohitetun oman pulssin
  // palautumisen ylitys (~1 kPa, 5 % syvyydestä) oli muiden ollessa tasaisia
  // "oma pulssi" väärällä paikalla ja esti terveiden syklit (600 rpm:n
  // alipaineaskel, letku irti: 1,4 s:n väli). Vain ensimmäinen: kaasunlisäyksen
  // kutistuva pulssi on suodatettuna jopa 0,08 x edellinen oma.
  static constexpr float kOwnFloor = 0.1f;
  // Varatilassa (ei eläviä todistajia) jakso hyväksytään vain edellisen oman
  // välin ja viitteen +- tämän sisällä. Yhdeltä kanavalta ei voi erottaa
  // rpm-pudotuksen jälkeistä vuotopulssia (xtalk x kasvanut pulssi) vanhan
  // nopeuden omasta: väli voi osua mihin tahansa 0,33...1,17 x vanhaa jaksoa.
  // Kapea ikkuna hylkää useimmat (mitattu: 54 -> 18 ajoa 192:sta); suurempi
  // rpm-muutos maksaa lukituksen ja uuden haun.
  static constexpr float kFallbackWindow = 0.1f;
  // Näytön keskiarvon uudelleenaloituksen alaraja (ks. kRestartRatio):
  // kampiakselin nopeus ei kasva syklissä 1,8-kertaiseksi (~2,8 sigmaa cv:llä
  // 0,15, rivi 2).
  static constexpr float kMinPeriodRatio = 0.55f;
  // A:n vaimennus lukittuna: jos rajaa ei ole tullut 1,2 x viitejakson aikana,
  // A vaimenee aikavakiolla 0,3 x jakso. Kaasunlisäyksessä pulssi kutistuu (20
  // -> 4,5 kPa suodatettuna kahdessa syklissä), ja vanha A pitäisi kynnyksen
  // pulssin yläpuolella.
  static constexpr float kDecayStart = 1.2f;
  static constexpr float kDecayTau = 0.3f;
  // Pulssin keskikohtamerkin taso: pohja + 0,3 x syvyys. Lähellä pohjaa
  // laskeva ja nouseva reuna ovat symmetrisiä, eikä alipaineen ramppi siirrä
  // keskikohtaa; 0,5:llä rampin ylittävä sykli heitti 5 %.
  static constexpr float kMarkFrac = 0.3f;
  // Suodatetun ja suodattamattoman signaalin rengaspuskuri: merkin reunat,
  // omistajuuden ikkunat ja integraalin katkaisu ovat <= ~60 ms taaksepäin.
  static constexpr int kRing = 64;
  // Lomituksen paikkatoleranssi (osuus jaksosta): toisen kanavan oma pulssi
  // 1/3:n tai 2/3:n kohdalla +- tämä. Jitter 5 % (3 sigmaa ~0,08) ja
  // kiihdytys siirtävät sitä < 0,1; ohitetun pulssin välissä (2T) merkit ovat
  // 1/6 sivussa. 0,125 päästi kiihdytyksessä 3T-välin (sivussa 0,12); letkujen
  // viive-ero (R1: < 0,1 ms) syö tästä 6000 rpm:llä 0,005 / ms.
  static constexpr float kSlotTol = 0.1f;
  // Kanavan muistamat omat keskikohdat (todistus muille kanaville): kaksi
  // riittää - jos molemmat osuvat toisen kanavan sykliin, siinä on ohitettu
  // pulssi; 3T-välissä kaksi uusinta osuvat myös. (Kolme ei muuttanut mitään.)
  static constexpr int kOwnHist = 2;
  // Sytytysjärjestyksen äänten kyllästys (ks. confirm): yksi täysi sykli
  // kaikilta kanavilta (6 ääntä) kyllästää, ja yksittäinen 2T-välin väärä ääni
  // ei käännä opittua järjestystä. Letkujen vaihto käydessä kääntää sen
  // ~1,5 syklissä.
  static constexpr int kOrderMax = 6;
  // Kaikkien elävien kanavien on vahvistettava sykli, jonka jakso (tai tauko
  // edellisestä hyväksytystä) on yli tämän kertaa viite: kaasun katkaisun
  // pudotus on 1,1-1,3 x/sykli (3000 -> 850 / 300 ms, viimeinen 1,49 x),
  // ohitettu pulssi 2 x ja kiihdytyksen 2T-väli ~1,4-1,6 x. Hetkellisessä
  // pudotuksessa (yli 2,3 x) yksittäisen merkin paikka voi osua 2T-välissäkin
  // oikeaan kohtaan.
  static constexpr float kBothRatio = 1.4f;
  // Yhden todistajan syklissä todistajan paikka nopeuden muutoksella
  // korjattuna (ks. confirm) tämän sisällä. nT-välissä paikat (k + 1/3) / n ja
  // (k + 2/3) / n osuvat 1/3:n tai 2/3:n lähelle (4T täsmälleen), joten
  // pelkkä kSlotTol ei riitä. Mitattu: oikeat syklit <= 0,072 (myös
  // pikablipin päättyvä hidastus, jossa ennuste on liian suuri), väärät
  // >= 0,087 (heikon sylinterin 2T kiihdytyksessä, 5T xtalk 0,5:llä).
  static constexpr float kSlotTolSingle = 0.08f;
  // Letku irti: kanava on ilmanpaineessa (yli -kVentKpa) ja yli kVentKpa
  // kummankin muun kanavan yläpuolella sekä nyt että niiden kahden
  // viimeisimmän oman pulssivälin huipusta (top_now, top_prev): positiivinen
  // paluuaalto (H1) nostaa jokaisen sylinterin vuorollaan ilmanpaineeseen
  // (base -30, peak 40: huippu leikkautuu 0 kPa:han), eikä se ole irrotettu
  // letku. Hinta: jos muiden paluuaalto käy kVentKpa:n päässä
  // ilmanpaineesta, irrotettua letkua ei tunnisteta tasostaan (FaultHose
  // tulee silti statuksen tasosta, rivi 6). Synkronointivirhe ei tee tätä:
  // joutokäynnillä kanava on -40...-55 kPa, ja kaasu auki (lähellä
  // ilmanpainetta) sylinterien ero on pieni; mitattu ero muihin <= 8 kPa
  // ilman synkronointivirhettä, 15,6 kPa 10 kPa:n virheellä (-45 kPa:ssa).
  // Irrotettu letku blipin huipulla (-25 kPa) on 21 kPa muiden yläpuolella.
  static constexpr float kVentKpa = 12.0f;
  // Näytön keskiarvo aloitetaan alusta, jos uusi jakso on yli 1,5 x (tai alle
  // kMinPeriodRatio x) näytettävien syklien keskijakso: kierrosluku muuttui
  // kerralla, eikä vanhan käynnin syklejä ole syytä näyttää vielä sekunnin ajan.
  static constexpr float kRestartRatio = 1.5f;
  // Rivi 10: saturaatio näkyy 1 s viimeisestä havainnosta.
  static constexpr uint32_t kSatWindowSamples = kSampleRateHz;

  Dsp() { configure(DspParams(), SensorParams()); }

  // Laskee johdetut vakiot ja nollaa tilan. Kutsutaan aina kun konfiguraatio
  // muuttuu (S5a) - tila nollataan, koska vanhat syklit on mitattu eri
  // parametreilla.
  void configure(const DspParams& dp, const SensorParams& sp) {
    dp_ = dp;
    sp_ = sp;
    const float fs = static_cast<float>(kSampleRateHz);

    // Rajataajuus rajataan vakaalle alueelle: alle 0,5 Hz ei ole järkevä
    // (sykli on >= 5 Hz) ja yli 0,45 fs bilineaarimuunnos ei ole mielekäs.
    float fc = dp.lp_cutoff_hz;
    if (!(fc >= 0.5f)) fc = 0.5f;
    if (fc > 0.45f * fs) fc = 0.45f * fs;
    lp_proto_.setup(fc, fs);
    tan_fc_ = std::tan(kPi * fc / fs);

    // EMA: alpha = 1 - exp(-dt/tau) antaa tarkan aikavakion myös lyhyellä tau:lla.
    level_alpha_ = 1.0f;
    if (dp.level_tau_s > 0.0f) level_alpha_ = 1.0f - std::exp(-kSamplePeriodS / dp.level_tau_s);

    avg_n_ = clampInt(dp.avg_cycles, 1, kMaxAvgCycles);
    rpm_hist_n_ = clampInt(dp.rpm_hist, 2, kMaxRpmHist);
    // Hajonta on luotettava vasta kun puolet historiasta on kertynyt (16 -> 8
    // jaksoa = ~1 s joutokäynnillä). Liian aikainen sd kahdesta jaksosta
    // heiluttaisi rivin 2 (Unstable) päätöstä edestakaisin.
    min_rpm_periods_ = rpm_hist_n_ / 2 > 2 ? rpm_hist_n_ / 2 : 2;

    float rpm_min = dp.rpm_min > 1.0f ? dp.rpm_min : 1.0f;
    float rpm_max = dp.rpm_max > rpm_min ? dp.rpm_max : rpm_min * 2.0f;
    min_period_ = 120.0f * fs / rpm_max * (1.0f - kPeriodTolerance);
    max_period_ = 120.0f * fs / rpm_min * (1.0f + kPeriodTolerance);
    // Lukituksen haussa amplitudiarvio vanhenee, jos rajaa ei ole tullut
    // pisimmän hyväksyttävän jakson aikana.
    window_n_ = static_cast<uint32_t>(max_period_) + 1u;
    // Suotimen asettumisaika (4. kert. Butterworthin askelvaste asettuu 2 %:iin
    // ~1,3/fc:ssä). Ensimmäinen näyte voi osua resonanssin huippuun, jolloin
    // prime() jättää muutaman kPa:n soimisen; sen aikana amplitudia ei
    // kerätä, muuten ensimmäiset kynnykset olisivat liian leveät.
    settle_n_ = secondsToSamples(1.5f / fc);

    timeout_n_ = secondsToSamples(dp.pulse_timeout_s);
    fault_hold_n_ = secondsToSamples(sp.fault_hold_s);
    min_pulse_p2p_ = kMinPulseHystFactor * dp.hyst_min_kpa;
    reset();
  }

  // Nollaa tilan paikallaan: historiataulukoihin ei kosketa (laskurit
  // rajaavat niiden käytön), eikä pinoon rakenneta väliaikaista kanavaa -
  // configure() ajetaan ESP32:lla web-taskista (POST /api/config).
  void reset() {
    n_ = 0;
    order_ = 0;
    for (int i = 0; i < kChannels; ++i) clearChan(ch_[i]);
  }

  // 1 kHz. kpa = kalibroitu paine per kanava, raw = alkuperäinen kehys (mV
  // vikamonitoreille). Ensin kaikki kanavat suotimen läpi ja renkaisiin, sitten
  // tunnistus: pulssin omistajuus vertaa saman näytehetken muita kanavia.
  // O(1) per kanava: jokainen silmukka on rajattu kRing:llä ja ajetaan
  // korkeintaan kerran pulssia kohden; hyväksytyn syklin kohdalla
  // O(avg_cycles + rpm_hist).
  void push(const float (&kpa)[kChannels], const RawFrame& raw) {
    ++n_;
    for (int i = 0; i < kChannels; ++i) front(ch_[i], kpa[i], raw.mv[i]);
    for (int i = 0; i < kChannels; ++i) {
      // Letku irti (ilmanpaineessa, muut imevät): kanava on kuollut kuten
      // anturivian aikana ja asettuu takaisin kytkettäessä kRing näytettä.
      // Takaisinkytkennän tasoaskel (koko alipaine) ei siten ole oma pulssi,
      // todistaja eikä vertailukanavan pudotus muille. Kalibroitu näyte eikä
      // suodatettu: letkun irrotus tunnistetaan heti, ennen kuin suodatettu
      // nousu ehtii merkkitasolle ja näyttää kuopan nousulta (isOwn ei enää
      // hylkää pelkän pudotuksen takia; alipaineen askel + letku irti 30 ms
      // myöhemmin kirjasi muuten vuotosyklin irrotetulle kanavalle).
      Chan& c = ch_[i];
      const float a = ch_[(i + 1) % kChannels].x;
      const float b = ch_[(i + 2) % kChannels].x;
      if (c.primed && c.x > -kVentKpa && c.x - (a > b ? a : b) > kVentKpa && c.x - othersHigh(i) > kVentKpa) {
        c.settle = static_cast<uint32_t>(kRing);
        c.ready = false;
      }
      if (c.ready) detect(i);
    }
  }

  // mean/min/p2p säilyttävät viimeisen arvonsa, kun has_pulse putoaa
  // (types.h: voimassa vain kun has_pulse); rpm nollataan.
  const ChannelState& channel(int i) const {
    return ch_[(i >= 0 && i < kChannels) ? i : 0].pub;
  }

  // Kierrosluku = pulssivien kanavien mediaani. Hajonta lasketaan kanavittain
  // ja siitäkin otetaan mediaani (ei yhdistetä jaksoja): kaikki kanavat näkevät
  // saman kampiakselin, joten aito sykli-sykliltä vaihtelu näkyy jokaisessa,
  // mutta yhden kanavan tunnistusvirhe jää mediaanissa vähemmistöön.
  RpmEstimate rpm() const {
    RpmEstimate est;
    float v[kChannels];
    int n = 0;
    for (int i = 0; i < kChannels; ++i) {
      if (ch_[i].pub.has_pulse) v[n++] = ch_[i].pub.rpm;
    }
    if (n == 0) return est;
    est.rpm = median(v, n);
    // Sama taulukko hajonnoille (pino <= 112 tavua -O0:llakin).
    n = 0;
    for (int i = 0; i < kChannels; ++i) {
      if (ch_[i].pub.has_pulse && ch_[i].per_count >= min_rpm_periods_) v[n++] = ch_[i].sd_rpm;
    }
    if (n == 0 || !(est.rpm > 0.0f)) return est;
    est.sd_rpm = median(v, n);
    est.cv = est.sd_rpm / est.rpm;
    est.valid = true;
    return est;
  }

  const DspParams& params() const { return dp_; }

  // Alipäästön vahvistus taajuudella f (testit ja ampOk). Bilineaarimuunnetulle
  // Butterworthille tarkasti |H|^2 = 1 / (1 + (tan(pi f/fs) / tan(pi fc/fs))^8).
  float lpGain(float f_hz) const {
    float w = kPi * f_hz / static_cast<float>(kSampleRateHz);
    if (!(w >= 0.0f)) w = 0.0f;
    if (w > 1.5f) w = 1.5f;  // tan:n napa on pi/2:ssa (Nyquist)
    const float r = std::tan(w) / tan_fc_;
    const float r2 = r * r;
    const float r4 = r2 * r2;
    return 1.0f / std::sqrt(1.0f + r4 * r4);
  }

 private:
  static constexpr float kPi = 3.14159265f;

  // Suodatetun signaalin ääriarvot ja heilahdukset yhdeltä segmentiltä
  // (= Schmitt-rajojen väli, tai haussa vanhenemisaika jos rajaa ei tule).
  struct Seg {
    float hi = 0.0f, lo = 0.0f;
    float ru = 0.0f;  // suurin nousu: pohjasta myöhempään huippuun
    float dd = 0.0f;  // suurin lasku: huipusta myöhempään pohjaan
  };

  // Kirjattava sykli: integraali (kPa x näyte), jakso = integraalin väli
  // (keskikohdasta keskikohtaan), suodatettu pohja ja pulssin syvyys.
  struct Cyc {
    float integral, period, cmin, p2p;
    uint32_t end_int;  // loppumerkki (keskikohta) näyteindeksinä + murto-osa
    float end_frac;
  };

  struct Chan {
    ChannelState pub;
    ButterLp4 lp;
    bool primed = false;
    bool ready = false;   // tunnistus ajetaan tällä näytteellä (asettunut)
    uint32_t settle = 0;  // näytteitä jäljellä suotimen asettumiseen
    uint32_t live_from = 0;  // näyte, jolla asettuminen viimeksi päättyi
    float x = 0.0f, y = 0.0f;            // kuluva näyte: kalibroitu ja suodatettu
    float x_prev = 0.0f, y_prev = 0.0f;  // edellinen

    // Suhteellinen Schmitt (ks. detect): amplitudi kahdesta viimeisimmästä
    // segmentistä, run_hi = huippu virityksen jälkeen, run_lo = pohja rajan jälkeen.
    Seg prev, cur;
    uint32_t seg_len = 0;
    float run_hi = 0.0f, run_lo = 0.0f;
    uint32_t t_lo = 0;           // pohjan näyteindeksi
    bool armed = false;
    uint32_t since_boundary = 0;
    float decay = 1.0f;          // A:n vaimennus lukittuna (kDecayStart)
    float decay_k = 1.0f;        // kerroin per näyte jaksolle decay_for
    float decay_for = 0.0f;
    float fire_top = 0.0f;       // huippu ennen viimeisintä rajaa

    // Rengaspuskurit: suodatettu (merkki, omistajuus) ja kalibroitu (integraali).
    float ring[kRing] = {};
    float xring[kRing] = {};

    // Rajapulssin mittaus: keskikohta laskevan (hf) ja nousevan reunan
    // puolivälistä merkkitasolla.
    bool wait_rise = false;      // odotetaan nousevaa reunaa merkkitasolle
    float mark_lvl = 0.0f;
    float pulse_depth = 0.0f;    // lasku huipusta pohjaan
    uint32_t hf_int = 0;
    float hf_frac = 0.0f;

    // Omat pulssit: keskikohdat (uusin ensin), syvyydet ja integraali
    // viimeisimmästä omasta keskikohdasta.
    uint32_t own_int[kOwnHist] = {};
    float own_frac[kOwnHist] = {};
    int own_n = 0;
    float own_d1 = 0.0f, own_d2 = 0.0f;  // kahden edellisen oman pulssin syvyys
    float own_lo = 0.0f;         // edellisen oman pulssin pohja (p2p:n nousu)
    float acc = 0.0f;            // suodattamaton integraali viimeisimmästä omasta keskikohdasta
    bool chain = false;          // acc on voimassa (keskikohta oli puskurissa)
    float last_period = 0.0f;    // edellinen oma-oma-väli (pienen pulssin rajaehto)
    float ref_period = 0.0f;     // viimeisin hyväksytty jakso, 0 = ei viitettä
    uint32_t since_cycle = 0;    // näytteitä viimeisestä hyväksytystä syklistä

    // Syklihistoria. Keskiarvo sum(integraali) / sum(jakso) on aikapainotettu
    // eli täsmälleen avg_cycles kokonaisen syklin yli (D1). Laskurit rajaavat
    // käytön, joten reset() ei nollaa taulukoita.
    float cyc_int[kMaxAvgCycles] = {};
    float cyc_per[kMaxAvgCycles] = {};
    float cyc_min[kMaxAvgCycles] = {};
    float cyc_p2p[kMaxAvgCycles] = {};
    int cyc_head = 0;
    int cyc_count = 0;
    float per[kMaxRpmHist] = {};
    int per_head = 0;
    int per_count = 0;
    float sd_rpm = 0.0f;

    // Suurin kalibroitu näyte viimeisimmästä omasta pulssista (top_now) ja
    // sitä edeltävältä omien pulssien väliltä (top_prev): letku irti -testi.
    float top_now = 0.0f, top_prev = 0.0f;

    float level = 0.0f;
    uint32_t fault_run = 0;
    uint32_t since_sat = 0;
  };

  static int clampInt(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

  static uint32_t secondsToSamples(float s) {
    const float n = s * static_cast<float>(kSampleRateHz) + 0.5f;
    if (!(n >= 1.0f)) return 1u;
    if (n > 4.0e9f) return 4000000000u;
    return static_cast<uint32_t>(n);
  }

  static float median(float* v, int n) {
    for (int i = 1; i < n; ++i) {  // n <= kChannels: lisäyslajittelu riittää
      const float t = v[i];
      int j = i - 1;
      while (j >= 0 && v[j] > t) {
        v[j + 1] = v[j];
        --j;
      }
      v[j + 1] = t;
    }
    return (n & 1) ? v[n / 2] : 0.5f * (v[n / 2 - 1] + v[n / 2]);
  }

  static bool similar(float a, float b) { return a >= kEnvStableFrac * b && b >= kEnvStableFrac * a; }
  static bool near(float p, float ref) {
    return p <= (1.0f + kFallbackWindow) * ref && p >= (1.0f - kFallbackWindow) * ref;
  }

  static void segReset(Seg& s, float y) {
    s.hi = s.lo = y;
    s.ru = s.dd = 0.0f;
  }

  static void segAdd(Seg& s, float y) {
    if (y > s.hi) {
      s.hi = y;
    } else if (s.hi - y > s.dd) {
      s.dd = s.hi - y;
    }
    if (y < s.lo) {
      s.lo = y;
    } else if (y - s.lo > s.ru) {
      s.ru = y - s.lo;
    }
  }

  // Kaikki skalaarit alkuarvoihin kenttä kerrallaan (ei väliaikaista Chania).
  void clearChan(Chan& c) const {
    c.pub = ChannelState();
    c.lp = lp_proto_;
    c.primed = c.ready = false;
    c.settle = c.live_from = 0;
    c.x = c.y = c.x_prev = c.y_prev = 0.0f;
    segReset(c.prev, 0.0f);
    segReset(c.cur, 0.0f);
    c.seg_len = 0;
    c.run_hi = c.run_lo = 0.0f;
    c.t_lo = 0;
    c.armed = false;
    c.since_boundary = 0;
    c.decay = c.decay_k = 1.0f;
    c.decay_for = c.fire_top = 0.0f;
    c.wait_rise = false;
    c.mark_lvl = c.pulse_depth = 0.0f;
    c.hf_int = 0;
    c.hf_frac = 0.0f;
    c.own_n = 0;
    c.own_d1 = c.own_d2 = c.own_lo = 0.0f;
    c.acc = 0.0f;
    c.chain = false;
    c.last_period = c.ref_period = 0.0f;
    c.since_cycle = 0;
    c.cyc_head = c.cyc_count = 0;
    c.per_head = c.per_count = 0;
    c.sd_rpm = 0.0f;
    c.top_now = c.top_prev = 0.0f;
    c.level = 0.0f;
    c.fault_run = 0;
    c.since_sat = kSatWindowSamples;  // ei saturaatiota ennen ensimmäistä havaintoa
  }

  // Ajanhetken (kokonais- + murto-osa näytteinä) ikä nyt, näytteinä. Erotus
  // kokonaisluvuin kääntyy oikein uint32-ylivuodossa (~49 vrk).
  float age(uint32_t t_int, float t_frac) const { return static_cast<float>(n_ - t_int) - t_frac; }

  // Tuorein jaksoarvio: viimeisin hyväksytty jakso tai, jos se on lyhyempi,
  // edellinen oma väli. Hylättyjen syklien aikana (esim. kaasunlisäys ja
  // samaan aikaan toisen kanavan vika) viite jää vanhan, hitaamman käynnin
  // mittaiseksi; pidempi oma väli taas on ohitettu pulssi, ei hidastuminen.
  static float freshPeriod(const Chan& c) {
    return c.last_period > 0.0f && c.last_period < c.ref_period ? c.last_period : c.ref_period;
  }

  // Pulssin huippu-huippu A kahden viimeisimmän segmentin yli.
  //
  // Lukittuna A = min(suurin nousu, suurin lasku). Jaksollisella signaalilla
  // molemmat ovat p2p. Tason askel kasvattaa vain toista (alipaine kasvaa:
  // laskua, pienenee: nousua), joten minimi ei reagoi siihen - absoluuttinen
  // verhokäyrä levisi askeleen verran ja jätti pulssit kynnysten väliin.
  //
  // Haussa A = suurin nousu. Ensimmäistä laskua ei yleensä nähdä huipusta
  // asti (asettuminen päättyy mielivaltaiseen kohtaan), ja moottorin
  // käynnistyksen askel (ilmanpaine -> -55 kPa) kasvattaa vain laskua.
  static float amplitude(const Chan& c, bool lock) {
    float ru = c.prev.ru > c.cur.ru ? c.prev.ru : c.cur.ru;
    const float ru_x = c.cur.hi - c.prev.lo;
    if (ru_x > ru) ru = ru_x;
    if (!lock) return ru;
    float dd = c.prev.dd > c.cur.dd ? c.prev.dd : c.cur.dd;
    const float dd_x = c.prev.hi - c.cur.lo;
    if (dd_x > dd) dd = dd_x;
    return ru < dd ? ru : dd;
  }

  static void roll(Chan& c, float y) {
    c.prev = c.cur;
    segReset(c.cur, y);
    c.seg_len = 0;
  }

  // Monitorit, EMA, suodin ja renkaat - kaikille kanaville ennen tunnistusta.
  void front(Chan& c, float x, uint16_t mv) {
    // Monitorit raakajännitteestä, ei kPa:sta: anturivika pitää tunnistaa
    // vaikka kalibrointi olisi pielessä (rivi 7). Vika = yhtäjaksoisesti
    // fault_hold_s alueen ulkopuolella; yksikin hyvä näyte nollaa laskurin.
    if (mv < sp_.fault_lo_mv || mv > sp_.fault_hi_mv) {
      if (c.fault_run < fault_hold_n_) ++c.fault_run;
      // Anturi alueen ulkopuolella: kanava on heti kuollut (ei vertailukanava,
      // ei omia pulsseja) ja asettuu palattuaan kuten käynnistyksessä. Suotimen
      // kymmenien kPa:n askel ja sen ylitys (~11 %) ovat poissa renkaasta
      // kRing näytteen jälkeen; muuten ylityksen lasku näyttäisi pulssilta.
      c.settle = static_cast<uint32_t>(kRing);
    } else {
      c.fault_run = 0;
    }
    c.pub.sensor_fault = c.fault_run >= fault_hold_n_;
    if (mv >= sp_.sat_mv) {
      c.since_sat = 0;
    } else if (c.since_sat < kSatWindowSamples) {
      ++c.since_sat;
    }
    c.pub.saturated = c.since_sat < kSatWindowSamples;
    c.pub.last_mv = mv;
    c.ready = false;

    // NaN/Inf jäisi IIR-tiloihin pysyvästi; korvataan edellisellä näytteellä.
    if (!std::isfinite(x)) {
      if (!c.primed) return;
      x = c.x_prev;
    }
    c.pub.last_kpa = x;

    if (!c.primed) {
      // Ensimmäinen näyte: EMA, suodin ja renkaat lähtevät suoraan signaalin
      // tasolta, muuten taso ryömisi nollasta ja näyttäisi hetken "moottori
      // seis" (rivi 1), ja renkaan nollat näyttäisivät pudotukselta.
      c.primed = true;
      c.settle = settle_n_;
      c.lp.prime(x);
      c.level = x;
      c.top_now = c.top_prev = x;
      c.x = c.x_prev = x;
      c.y = c.y_prev = x;
      for (int k = 0; k < kRing; ++k) c.ring[k] = c.xring[k] = x;
      c.pub.level_kpa = x;
      return;
    }

    c.level += level_alpha_ * (x - c.level);
    c.pub.level_kpa = c.level;

    // has_pulse putoaa tasan pulse_timeout_s viimeisen syklin jälkeen. Historia
    // tyhjennetään, jotta uuden käynnin luvut eivät sekoitu vanhoihin (esim.
    // letku kytketty takaisin).
    if (c.pub.has_pulse && ++c.since_cycle >= timeout_n_) {
      c.pub.has_pulse = false;
      c.pub.rpm = 0.0f;
      c.cyc_count = 0;
      c.per_count = 0;
      c.sd_rpm = 0.0f;
      c.ref_period = 0.0f;
      // Myös haun historia: pysähdystä edeltävät syvyydet ja keskikohdat
      // eivät saa kelpuuttaa uuden käynnin ensimmäistä pulssia kolmikkoon.
      c.own_n = 0;
      c.own_d1 = c.own_d2 = 0.0f;
      c.chain = false;
      c.last_period = 0.0f;
      // Moottori seis (ei pulssia millään): letkut voidaan kytkeä uudelleen,
      // joten opittu järjestys unohdetaan; käynnissä vaihto kääntää sen.
      if (!ch_[0].pub.has_pulse && !ch_[1].pub.has_pulse && !ch_[2].pub.has_pulse) order_ = 0;
    }

    c.x = x;
    if (x > c.top_now) c.top_now = x;
    c.y = c.lp.process(x);
    c.ring[n_ % kRing] = c.y;
    c.xring[n_ % kRing] = x;
    c.acc += 0.5f * (c.x_prev + x);  // trapetsi välille [n-1, n]

    if (c.settle > 0) {
      // Viritetty heti asettumisen jälkeen: ensimmäinen raja voi osua mihin
      // tahansa vaiheeseen, mutta lukitus vaatii kolme samankokoista omaa pulssia.
      if (--c.settle == 0) {
        c.armed = true;
        c.live_from = n_;
      }
      c.wait_rise = false;
      // Vian ylittävä sykli ei kelpaa: sen integraalissa on vian näytteitä.
      c.chain = false;
      segReset(c.prev, c.y);
      segReset(c.cur, c.y);
      c.run_hi = c.run_lo = c.y;
      c.x_prev = x;
      c.y_prev = c.y;
      return;
    }
    c.ready = true;
  }

  // Suhteellinen Schmitt: raja, kun signaali putoaa D = (A + h) / 2
  // viimeisimmän huipun alle, eli h/2 pulssin puolivälin alapuolelle;
  // viritys, kun se on noussut pohjasta hystereesin h = max(hyst_min_kpa,
  // hyst_frac x A) verran. Kynnykset kulkevat huipun ja pohjan mukana, joten
  // alipaineen muutos ei voi jättää pulsseja kiinteiden kynnysten väliin.
  // Raja vain käynnistää pulssin mittauksen: jakso ja D1-integraali tulevat
  // omien pulssien keskikohdista (finishPulse), joten vuotopulssin laukaisema
  // raja ei katkaise sykliä.
  void detect(int i) {
    Chan& c = ch_[i];
    const float y = c.y;
    segAdd(c.cur, y);
    ++c.seg_len;
    if (c.since_boundary < 0xFFFFFFFFu) ++c.since_boundary;

    const bool lock = c.pub.has_pulse;
    float amp = amplitude(c, lock);
    const float peer = peerDepth(i);
    if (lock) {
      // Odotettu raja myöhässä: A vaimenee (kaasu auki -> pulssi kutistuu).
      // Odotus tuoreimmasta jaksosta (ks. freshPeriod), kun muut kanavat
      // pulssivat (peer > 0): omistajuus vertaa niihin, joten oma väli on
      // todellinen. Varatilassa (ei muita) oma "pulssi" voi olla vuoto (T/3),
      // ja nopea vaimennus lukitsi kanavan vuotojen rytmiin (kaksi letkua
      // irti, alipaineen askel: 1,4 s:n väli).
      const float p = peer > 0.0f ? freshPeriod(c) : c.ref_period;
      if (static_cast<float>(c.since_boundary) > kDecayStart * p) {
        if (p != c.decay_for) {
          c.decay_for = p;
          c.decay_k = std::exp(-1.0f / (kDecayTau * p));
        }
        c.decay *= c.decay_k;
      }
      amp *= c.decay;
    }
    // Sylinterit jakavat kaasun, joten pulssit kutistuvat kaikilla kanavilla
    // yhtä aikaa (kaasunlisäys). Kun muut elävät kanavat ovat jo
    // mitanneet uuden, pienemmän oman pulssin tämän kanavan viimeisimmän
    // oman jälkeen, A laskee niistä suurimpaan. Tämän kanavan vuotopulssit
    // tulevat juuri niistä sylintereistä (<= xtalk x niiden syvyys), joten ne
    // jäävät yhä laukaisutason (A + h) / 2 alle.
    if (peer > 0.0f && peer < amp) amp = peer;
    float h = dp_.hyst_frac * amp;
    if (h < dp_.hyst_min_kpa) h = dp_.hyst_min_kpa;
    const float d = 0.5f * (amp + h);

    if (!c.armed) {
      if (y < c.run_lo) {
        c.run_lo = y;
        c.t_lo = n_;
      }
      if (y > c.run_lo + h) {
        // Rajan laukaissut pulssi on nyt nähty pohjaan asti: mitataan se.
        c.armed = true;
        startPulse(i);
        c.run_hi = y;
      }
    } else {
      if (y > c.run_hi) c.run_hi = y;
      const float thr = c.run_hi - d;
      if (y < thr) {
        c.fire_top = c.run_hi;
        // Edellinen pulssi ei noussut merkkitasolle ennen uutta rajaa: sen
        // keskikohtaa ei tunneta, joten se ohitetaan (oma ketju jatkuu ja
        // lomitustarkistus hylkää 2T-välin).
        c.wait_rise = false;
        roll(c, y);
        c.since_boundary = 0;
        c.decay = 1.0f;
        c.armed = false;
        c.run_lo = y;
        c.t_lo = n_;
      }
    }

    // Rajapulssin nouseva reuna merkkitasolla -> pulssi mitattu.
    if (c.wait_rise && y >= c.mark_lvl && c.y_prev < c.mark_lvl) {
      finishPulse(i, n_ - 1u, (c.mark_lvl - c.y_prev) / (y - c.y_prev));
    }

    // Haussa amplitudiarvio vanhenee: jos rajaa ei tule pisimmän hyväksyttävän
    // jakson aikana, vanha segmentti vieritetään pois (letku irti, moottori seis).
    if (!lock && c.seg_len >= window_n_) roll(c, y);

    c.x_prev = c.x;
    c.y_prev = y;
  }

  // Rajapulssin mittaus virityshetkellä (pohja tunnetaan): merkkitason
  // laskeva ylitys haetaan rengaspuskurista taaksepäin pohjasta, nouseva
  // pohjan jälkeen puskurista tai seuraavista näytteistä (finishPulse).
  // Molemmat haut on rajattu puskurin pituuteen.
  void startPulse(int i) {
    Chan& c = ch_[i];
    c.pulse_depth = c.fire_top - c.run_lo;
    const float lvl = c.run_lo + kMarkFrac * c.pulse_depth;
    c.mark_lvl = lvl;
    bool found = false;
    for (uint32_t k = 0; k < static_cast<uint32_t>(kRing - 2); ++k) {
      const uint32_t j1 = c.t_lo - k;
      const uint32_t j0 = j1 - 1u;
      if (n_ - j0 >= static_cast<uint32_t>(kRing)) break;
      const float y0 = c.ring[j0 % kRing];
      const float y1 = c.ring[j1 % kRing];
      if (y0 >= lvl && y1 < lvl) {
        c.hf_int = j0;
        c.hf_frac = (y0 - lvl) / (y0 - y1);
        found = true;
        break;
      }
    }
    // Lasku kesti yli puskurin (vain alle rpm_min:n): keskikohtaa ei tunneta.
    if (!found) return;
    uint32_t from = c.t_lo;
    if (n_ - from > static_cast<uint32_t>(kRing - 2)) from = n_ - static_cast<uint32_t>(kRing - 2);
    for (uint32_t j = from; j != n_; ++j) {
      const float y0 = c.ring[j % kRing];
      const float y1 = c.ring[(j + 1u) % kRing];
      if (y0 < lvl && y1 >= lvl) {
        finishPulse(i, j, (lvl - y0) / (y1 - y0));
        return;
      }
    }
    c.wait_rise = true;
  }

  // Renkaan ikä (näytteinä, float) kokonaisluvuksi renkaan sisällä; rajaus
  // ennen muunnosta, jottei ikuisesti odottanut reuna vuoda int-alueen yli.
  static int ringAge(float a, bool up) {
    const float last = static_cast<float>(kRing - 1);
    if (!(a > 0.0f)) a = 0.0f;
    if (a > last) a = last;
    return static_cast<int>(up ? std::ceil(a) : a);
  }

  // Kanavan k kuoppa pulssin ikkunassa (iät nyt-hetkestä, m = keskikohta).
  // Pudotus (paluuarvo): suurin arvo välillä [hf - leveys, keskikohta] miinus
  // pienin keskikohdan +- kOwnHalfWindow:ssa. Pudotusikkuna päättyy
  // keskikohtaan, jottei toisen kanavan nousu (anturi palaa, alipaine laskee)
  // näy pudotuksena. Nousu (rise): suurin arvo keskikohdasta nykyhetkeen
  // miinus sama pienin. Nousu on lyhyt (merkkitasoon asti ~0,3 x syvyys), joten
  // sitä ei käytetä yksinään: isOwn hylkää vain kanavan, jonka pudotus JA
  // nousu ovat omaa suuremmat (kuoppa), tai joka nousee vuodon omistajan
  // tavoin. (Kuoppa = min(lasku, nousu hr:ään asti) yhtenä lukuna mitattiin
  // haarassa aiemmin: rampissa menetettiin sykli lisää, 4,03 vs 3,04 jaksoa.)
  float fallOf(const Chan& k, float m, float width, float& rise) const {
    float hi = -1.0e30f, lo = 1.0e30f;
    const int a1 = ringAge(m + 1.5f * width, false);
    for (int a = ringAge(m, true); a <= a1; ++a) {
      const float y = k.ring[(n_ - static_cast<uint32_t>(a)) % kRing];
      if (y > hi) hi = y;
    }
    const int b1 = ringAge(m + kOwnHalfWindow, false);
    for (int a = ringAge(m - kOwnHalfWindow, true); a <= b1; ++a) {
      const float y = k.ring[(n_ - static_cast<uint32_t>(a)) % kRing];
      if (y < lo) lo = y;
    }
    float up = -1.0e30f;
    const int c1 = ringAge(m, false);
    for (int a = 0; a <= c1; ++a) {
      const float y = k.ring[(n_ - static_cast<uint32_t>(a)) % kRing];
      if (y > up) up = y;
    }
    rise = up > lo ? up - lo : 0.0f;
    return hi > lo ? hi - lo : 0.0f;
  }

  // Muiden kanavien suurin kalibroitu näyte kahdelta viimeisimmältä omien
  // pulssien väliltä (letku irti -testi, ks. kVentKpa). O(1).
  float othersHigh(int i) const {
    float hi = -1.0e30f;
    for (int j = 0; j < kChannels; ++j) {
      if (j == i) continue;
      const Chan& o = ch_[j];
      if (o.top_now > hi) hi = o.top_now;
      if (o.top_prev > hi) hi = o.top_prev;
    }
    return hi;
  }

  // Kanava j on kanavan i elävä todistaja, kun se on asettunut (anturi
  // alueella ja letku kiinni, ks. front ja push: ei fault_hold_s:n odotusta)
  // ja pysyy i:n tahdissa: sillä on oma pulssi i:n toiseksi viimeisimmän oman
  // pulssin jälkeen (ja pisimmän jakson sisällä). Vaiennut kanava (heikko
  // sylinteri, ohitetut pulssit) lakkaa todistamasta kahden syklin jälkeen
  // nykyisellä kierrosluvulla - ei pisimmän jakson (0,44 s) jälkeen, eikä
  // oman vanhan tahtinsa mukaan, joka kaasunlisäyksen ohitettujen pulssien
  // jälkeen on pitkä (heikon sylinterin pikablipeissä muiden väli olisi ~1
  // s). Lukitusta (has_pulse) ei vaadita: omat pulssit tunnistetaan
  // fysikaalisesti (isOwn) myös haun aikana. Vian (anturi, letku irti) jälkeen
  // kanava on elävä vasta asettumisen jälkeisestä omasta pulssista: ennen
  // vikaa mitattu pulssi on vielä tuore, mutta kanava ei ollut koko syklin
  // ajan elossa, joten se ei todista (nolla pulssia) ja "kaikki elävät"
  // -sääntö hylkäsi muiden oikeat syklit has_pulsen aikakatkaisuun asti.
  bool live(int i, int j) const {
    const Chan& c = ch_[i];
    const Chan& o = ch_[j];
    float span = c.own_n > 1 ? age(c.own_int[1], c.own_frac[1]) : max_period_;
    if (span > max_period_) span = max_period_;
    const float a = o.own_n > 0 ? age(o.own_int[0], o.own_frac[0]) : max_period_;
    return o.settle == 0 && a < span && a < static_cast<float>(n_ - o.live_from);
  }

  // Suurin muiden elävien kanavien oma pulssisyvyys, joka on mitattu
  // tämän kanavan viimeisimmän oman pulssin jälkeen (0 = ei yhtään).
  float peerDepth(int i) const {
    const Chan& c = ch_[i];
    const float mine = c.own_n > 0 ? age(c.own_int[0], c.own_frac[0]) : 1.0e9f;
    float best = 0.0f;
    for (int j = 0; j < kChannels; ++j) {
      const Chan& o = ch_[j];
      if (j == i || !live(i, j)) continue;
      if (age(o.own_int[0], o.own_frac[0]) < mine && o.own_d1 > best) best = o.own_d1;
    }
    return best;
  }

  // Pulssin omistajuus. Sylinterien imut ovat 240 kampiasteen välein, joten
  // vuotopulssin keskellä sen aiheuttanut sylinteri on omassa imussaan ja sen
  // kanava putoaa samaan aikaan 1/xtalk-kertaisesti; oman pulssin keskellä
  // muut kanavat näkevät vain vuodon (xtalk x). Suhde ei riipu sylinterien
  // pulssien keskinäisestä koosta. Alipaineen askel pudottaa kaikkia yhtä
  // paljon, joten sekään ei ole oma pulssi. Pudotus ja nousu (fallOf)
  // mitataan samasta ikkunasta kaikilta kanavilta (sama suodin = sama viive).
  // Muu kanava estää, kun
  //  - sen pudotus JA nousu ovat yli (1 - kOwnMargin) x omat (vuodon
  //    omistaja, yhteinen askel tai kuoppa). Pelkkä pudotus ei estä:
  //    edeltävän sylinterin paluuaalto (H1) laskee juuri oman imun alussa
  //    (900 rpm, base -30, peak 40: pudotus 1,4 x oma, nousu 0,3 x), ja
  //    vanha pelkkä pudotusvertailu hylkäsi kaikki omat pulssit;
  //  - se on myös pudonnut (>= kLeakFall = 0,6 x oma nousu) ja
  //    nousee >= kLeakRise x omaa enemmän:
  //    pulssin nousu on vuotoa. Paluuaallon kanssa oman aallon lasku ja
  //    seuraavan sylinterin imun vuoto tekevät kuopan, jonka pudotus on oma
  //    (pudotusehto ei estä), mutta nousu tulee seuraavan sylinterin
  //    noususta aaltoonsa (600 rpm, xtalk 0,3, peak 40, base -55: nousu 3,6 x
  //    oma). Pudotusehto pitää pelkän nousun (letku irtoaa, anturi palaa)
  //    poissa. Vertailu tehdään
  // aina muihin kanaviin - myös lukitsemattomiin: fysikaalinen tieto on
  // olemassa käynnistyksestä lähtien. Tasainen kanava antaa ~0, joten se ei
  // estä mitään; jos kaikki muut ovat tasaisia, jokainen pulssi on ehdokas
  // (varatila, ks. accept). Poikkeus: kanava, joka ei ole elävä (vaiennut,
  // asettuu vian tai letkun takaisinkytkennän jälkeen, ei vielä pulssi), ei
  // ole vertailukanava, kun kolmas kanava on elävä - vertailu jää silloin
  // kanavaan, joka todistetusti tuottaa omia pulsseja. Vian alku ja
  // palautumisen ylitys tai takaisin kytketyn letkun tasoaskel estivät muuten
  // muiden omia pulsseja (alipaineen askeleen kanssa has_pulse putosi).
  // Kun kumpikaan muu ei ole elävä (käynnistys, moottori sammui), vertailu
  // tehdään kaikkiin: muuten ensimmäisenä pulssiva kanava omistaisi vuodot.
  // Vian jälkeen asettuneen kanavan ensimmäisen oman pulssin on lisäksi
  // oltava vähintään kOwnFloor sen edellisestä omasta syvyydestä.
  bool isOwn(int i, float m_age, float width) const {
    const Chan& c = ch_[i];
    float ri = 0.0f, rj = 0.0f;
    const float fi = fallOf(c, m_age, width, ri);
    const bool first = c.own_n == 0 || age(c.own_int[0], c.own_frac[0]) >= static_cast<float>(n_ - c.live_from);
    if (!(fi > (first ? kOwnFloor * c.own_d1 : 0.0f))) return false;
    const float keep = 1.0f - kOwnMargin;
    for (int j = 0; j < kChannels; ++j) {
      if (j == i || (!live(i, j) && live(i, kChannels - i - j))) continue;
      const float fj = fallOf(ch_[j], m_age, width, rj);
      if (fj > keep * fi && rj > keep * ri) return false;
      if (rj >= kLeakRise * ri && fj >= kLeakFall * ri) return false;
    }
    return true;
  }

  // Pulssi mitattu: keskikohta, omistajuus ja oman pulssin sykli.
  void finishPulse(int i, uint32_t hr_int, float hr_frac) {
    Chan& c = ch_[i];
    c.wait_rise = false;
    const float width = static_cast<float>(hr_int - c.hf_int) + (hr_frac - c.hf_frac);
    float mf = c.hf_frac + 0.5f * width;
    const float whole = std::floor(mf);
    const uint32_t mi = c.hf_int + static_cast<uint32_t>(whole);
    mf -= whole;
    if (isOwn(i, age(mi, mf), width)) ownPulse(i, mi, mf);
  }

  // Integraali keskikohdasta m = mi + mf nykyhetkeen (lineaarisesti
  // interpoloidusta signaalista, kuten trapetsi).
  float tailIntegral(const Chan& c, uint32_t mi, float mf) const {
    const float x0 = c.xring[mi % kRing];
    const float x1 = c.xring[(mi + 1u) % kRing];
    const float xm = x0 + mf * (x1 - x0);
    float t = (1.0f - mf) * 0.5f * (xm + x1);
    for (uint32_t j = mi + 1u; j != n_; ++j) t += 0.5f * (c.xring[j % kRing] + c.xring[(j + 1u) % kRing]);
    return t;
  }

  // Lomitus ja sytytysjärjestys. Muiden elävien kanavien omat keskikohdat
  // välillä (ikä a_new, ikä a_old): kanava, jolla niitä on yksi, vahvistaa
  // syklin, jos se on omalla paikallaan; kaksi tai paikan ohi = hylkäys
  // (ohitettu pulssi, 2T); nolla = ei ääntä (kuollut kanava ei estä muita).
  // Paikka: imujärjestys on kiinteä (sylinterit + letkujen kytkentä), joten
  // kanavaa i seuraava sylinteri on aina 1/3:n ja edeltävä 2/3:n kohdalla.
  // Järjestys opitaan äänestämällä (order_) kaikista vahvistuksista; kun se
  // tunnetaan, jokaisen kanavan on osuttava juuri omaan paikkaansa - 2T-välissä
  // yksittäinen säilynyt merkki osuu toisen kanavan paikalle. Palauttaa
  // vahvistavien määrän tai -1; nl = elävät muut kanavat (pakolliset
  // todistajat). Kanava, joka asettuu vian jälkeen, ei ole pakollinen, mutta
  // sen ennen vikaa mitattu oma pulssi syklin sisällä on oikea ja äänestää
  // (muuten lyhytkin vika kaasunlisäyksen lopussa jätti terveen kanavan
  // yhden todistajan varaan juuri, kun pulssit kasvavat).
  //
  // dev = vahvistavan todistajan suurin poikkeama paikastaan (ks. slotDev).
  // Kun kierrosnopeus muuttuu tasaisesti, jakso / edellinen oma väli = lr ja
  // kulmanopeus syklin alussa ~(1 + (lr - 1) / 2) x keskimääräinen; kampi
  // saavuttaa 1/3:n ja 2/3:n aikaisemmin (hidastuessa) siirtymällä
  // (1 - lr) / 2 x s(1 - s) = (1 - lr) / 9. Tauon jälkeen (pause, ks. accept)
  // edellinen oma väli kertoo nopeuden vain, jos se on yksi jakso
  // (+-kSmallPulseRatio, "rytmi"); muuten se on usein ohitetun pulssin 2T.
  int confirm(int i, float a_new, float a_old, float period, bool pause, int& nl, float& dev) {
    int np = 0, sum = 0;
    nl = 0;
    dev = 0.0f;
    // Nopeuden muutoksen siirtymä (1 - lr) / 9, lr = jakso / edellinen oma väli.
    const float skew = ch_[i].last_period > 0.0f ? (1.0f - period / ch_[i].last_period) / 9.0f : 0.0f;
    for (int j = 0; j < kChannels; ++j) {
      if (j == i) continue;
      if (live(i, j)) {
        ++nl;
      } else if (ch_[j].settle == 0) {
        continue;
      }
      float u = 0.0f, back = 0.0f;
      const int n = ownIn(ch_[j], a_new, a_old, u, back);
      if (n == 0) continue;
      u = (a_old - u) / period;
      back -= a_old;  // todistajan edellinen oma pulssi ennen syklin alkua (< 0: ei tiedossa)
      const bool first = std::fabs(u - 1.0f / 3.0f) <= kSlotTol;
      if (n > 1 || !(first || std::fabs(u - 2.0f / 3.0f) <= kSlotTol)) return -1;
      const float d = slotDev(u, first ? 1.0f / 3.0f : 2.0f / 3.0f, skew, back, period, pause);
      if (d > dev) dev = d;
      // Ääni +1: j seuraa i:tä (j = i + 1 mod 3) 1/3:n kohdalla.
      sum += (((j - i + kChannels) % kChannels == 1) == first) ? 1 : -1;
      ++np;
    }
    if (np == 0) return 0;
    if (sum != np && sum != -np) return -1;  // kanavat eri mieltä järjestyksestä
    const bool against = order_ != 0 && (order_ > 0) != (sum > 0);
    order_ += sum;
    if (order_ > kOrderMax) order_ = kOrderMax;
    if (order_ < -kOrderMax) order_ = -kOrderMax;
    return against ? -1 : np;
  }

  // Todistajan poikkeama paikastaan s (1/3 tai 2/3); yli kSlotTolSingle =
  // hylkäys. u = paikka syklissä, skew = odotettu siirtymä (1 - lr) / 9, back
  // = todistajan edellinen oma pulssi ennen syklin alkua (<= 0: ei tiedossa).
  //  - Tavallinen sykli: |u - s - skew|.
  //  - Tauon jälkeen rytmissä |u - s| - |skew|: edellinen oma väli voi olla
  //    nopeuden muuttuessa lyhyt 2T (kaasunlisäyksen lopussa 1,8 jaksoa: lr
  //    0,83, vaikka moottori hidastui), joten muutoksen suunta ei ole
  //    tiedossa, vain suuruus. Kiihdytys vinouttaa 2T-välin säilyneen merkin
  //    1/6:sta 1/3:n toleranssiin (letku irti, pikablippi 850 -> 2000, xtalk 0:
  //    u = 0,234, 0,087 sivussa).
  //  - Jos todistajan edellinen oma väli on yksi jakso (+-kSmallPulseRatio),
  //    tämän syklin alkupulssin on osuttava todistajan syklissä vastapaikalle
  //    1 - s +- kSlotTol (vuodosta alkava sykli osui 0,46:een). Tiukempi
  //    kSlotTolSingle hylkäsi oikeita syklejä hidastuksessa (letku irti,
  //    pikablippi 850 -> 3000: väli 551 -> 690 ms) ilman yhtään mitattua
  //    väärää.
  //  - Ilman rytmiä ja vastapaikkaa paikkaa ei tarkisteta (ks. otsikon
  //    poikkeus: letku irti, xtalk 0,5).
  static float slotDev(float u, float s, float skew, float back, float period, bool pause) {
    if (!pause) return std::fabs(u - s - skew);
    const float lr = 1.0f - 9.0f * skew;  // jakso / edellinen oma väli
    float d = lr <= kSmallPulseRatio && kSmallPulseRatio * lr >= 1.0f ? std::fabs(u - s) - std::fabs(skew) : 0.0f;
    if (d < 0.0f) d = 0.0f;
    const float w = back + u * period;  // todistajan väli
    if (back > 0.0f && w <= kSmallPulseRatio * period && kSmallPulseRatio * w >= period) {
      const float m = std::fabs(back / w - (1.0f - s));
      if (m > kSlotTol) return m;
    }
    return d;
  }

  // Kanavan o omat keskikohdat välillä (ikä a_new, ikä a_old): määrä, viimeksi
  // löydetyn ikä (a) ja sitä edeltävän oman pulssin ikä (prev, 0 = ei
  // tiedossa). Oma funktionsa, jotta confirmin pino pysyy -O0:llakin <= 112
  // tavussa.
  int ownIn(const Chan& o, float a_new, float a_old, float& a, float& prev) const {
    int n = 0;
    for (int k = 0; k < o.own_n; ++k) {
      const float t = age(o.own_int[k], o.own_frac[k]);
      if (t > a_new && t < a_old) {
        ++n;
        a = t;
        prev = k + 1 < o.own_n ? age(o.own_int[k + 1], o.own_frac[k + 1]) : 0.0f;
      }
    }
    return n;
  }

  // Syklin hyväksyntä (ks. ownPulse).
  bool accept(int i, float period, float depth, float a_new, float a_old) {
    Chan& c = ch_[i];
    if (!(period >= min_period_ && period <= max_period_ && ampOk(depth, period, c.last_period))) return false;
    // Kolme samankokoista: jokainen pari (pelkät naapurit päästivät varatilassa
    // kasvavan oman pulssin ja kaksi vuotoa rajalla 0,70 / 0,97 läpi).
    const bool three = similar(depth, c.own_d1) && similar(c.own_d1, c.own_d2) && similar(depth, c.own_d2);
    if (!c.pub.has_pulse && !three) return false;
    // Pitkä sykli (slow) verrataan tuoreimpaan jaksoon: 2T kaasunlisäyksen
    // jälkeen on vanhaan viitteeseen nähden tavallinen, mutta 2 x edellinen
    // oma väli. Tauko (pause): jakso tavallinen, mutta edellisestä
    // hyväksytystä on yli kBothRatio x viite.
    const float since = static_cast<float>(c.since_cycle);
    const bool slow = c.ref_period > 0.0f && period > kBothRatio * freshPeriod(c);
    const bool susp = slow || (c.ref_period > 0.0f && since > kBothRatio * c.ref_period);
    int nl = 0;
    float dev = 0.0f;
    const int np = confirm(i, a_new, a_old, period, susp && !slow, nl, dev);
    if (np < 0) return false;
    if (nl == 0) {
      // Varatila: jakso edellisen oman välin (ja lukittuna viitteen) +-
      // kFallbackWindow sisällä. Ohitettu pulssi tekee välistä 2T:n, ja
      // kaasunlisäyksen jälkeen vanha viite voi olla juuri 2 x uusi jakso.
      return three && near(period, c.last_period) && (!c.pub.has_pulse || near(period, c.ref_period));
    }
    if (np == 0) return false;
    // Yksi todistaja (toinen kanava kuollut tai ohitti pulssinsa): rajapulssit
    // samankokoiset kuten varatilassa. Nopeassa kaasunlisäyksessä pulssi
    // kutistuu ~2 x syklissä, kanavat ohittavat pulsseja, ja 2T-välin
    // säilynyt merkki voi osua kiihdytyksen vinouttamana 0,1:n sisään;
    // kutistuva pulssi paljastaa tilanteen. Poikkeus: tauon jälkeen (toinen
    // muu kanava ei ole elävä, muuten kaikkia eläviä vaaditaan alla) rajapulssi
    // saa kasvaa enintään kaksi kEnvStableFrac-askelta (1...2,04 x).
    // Kaasunlisäyksen lopussa pulssit kasvavat (12,96 -> 20,38 kPa) juuri
    // silloin, kun lyhytkin vika tai irti oleva letku jättää terveen kanavan
    // yhden todistajan varaan (xtalk 0,5:n tuplablipissä has_pulse putosi,
    // 1,4 s:n väli). Ilman rajausta poikkeus päästi 2T:n läpi pitkässä
    // syklissä (skew-korjaus selitti sen hidastumisena), kutistuvalla
    // pulssilla (29,3 -> 4,2 kPa) ja pienestä pulssista alkaneena (2,4 ->
    // 12,2 kPa).
    if (np == 1 && c.pub.has_pulse && !similar(depth, c.own_d1) && !(susp && !slow && similar(kEnvStableFrac * depth, c.own_d1))) return false;
    // Yksi todistaja ei riitä pelkällä paikallaan: sen on osuttava
    // nopeusmuutoksella korjattuun paikkaan (kSlotTolSingle, tauon jälkeen
    // myös vastapaikkaan, ks. slotDev).
    if (np == 1 && dev > kSlotTolSingle) return false;
    // Pitkä sykli tai pitkä tauko edellisestä hyväksytystä (viite vanhentunut,
    // esim. kaikki kanavat ohittivat pulsseja kaasunlisäyksessä): kaikki
    // elävät todistajat.
    return np >= nl || !susp;
  }

  // Oma pulssi: sykli edellisestä omasta keskikohdasta tähän, kun accept
  // hyväksyy sen:
  //  - jakso on rpm-alueella ja pulssi läpäisee amplitudiehdon (ampOk);
  //  - haussa (ei has_pulse) kolme peräkkäistä omaa pulssia ovat samankokoisia;
  //  - muut elävät kanavat todistavat (confirm): vähintään yksi; yhden
  //    todistajan syklissä rajapulssit samankokoiset; kaikki elävät, jos jakso
  //    tai tauko edellisestä hyväksytystä on yli kBothRatio x viite (rpm:n
  //    pudotus tai ohitettu pulssi: yksittäisen merkin paikka ei silloin riitä);
  //  - varatila (ei eläviä muita kanavia, esim. kaksi letkua irti): kolme
  //    samankokoista ja jakso edellisen välin ja viitteen +- kFallbackWindow.
  void ownPulse(int i, uint32_t mi, float mf) {
    Chan& c = ch_[i];
    const bool cut = n_ - mi < static_cast<uint32_t>(kRing - 1);
    const float tail = cut ? tailIntegral(c, mi, mf) : 0.0f;
    float period = 0.0f;
    if (c.own_n > 0) period = static_cast<float>(mi - c.own_int[0]) + (mf - c.own_frac[0]);
    const float depth = c.pulse_depth;
    if (c.chain && cut && c.own_n > 0 && accept(i, period, depth, age(mi, mf), age(c.own_int[0], c.own_frac[0]))) {
      closeCycle(c, mi, mf, c.acc - tail, period);
    }
    c.acc = tail;
    c.chain = cut;
    c.last_period = period;
    for (int k = kOwnHist - 1; k > 0; --k) {
      c.own_int[k] = c.own_int[k - 1];
      c.own_frac[k] = c.own_frac[k - 1];
    }
    c.own_int[0] = mi;
    c.own_frac[0] = mf;
    if (c.own_n < kOwnHist) ++c.own_n;
    c.own_d2 = c.own_d1;
    c.own_d1 = depth;
    c.own_lo = c.run_lo;
    c.top_prev = c.top_now;
    c.top_now = c.x;
  }

  // Hyväksytty sykli päättyy omaan keskikohtaan m = mi + mf. Oma funktionsa,
  // jotta ownPulsen pino pysyy -O0:llakin <= 112 tavussa.
  void closeCycle(Chan& c, uint32_t mi, float mf, float integral, float period) {
    Cyc cy;
    cy.integral = integral;
    cy.period = period;
    cy.cmin = c.run_lo;
    // Huippu-huippu (docs §4.2): pulssin nousu edellisen oman pulssin
    // pohjasta, lukittuna min(nousu, lasku) - painehyppy kasvattaa vain toista.
    cy.p2p = c.fire_top - c.own_lo;
    if (c.pub.has_pulse && c.pulse_depth < cy.p2p) cy.p2p = c.pulse_depth;
    cy.end_int = mi;
    cy.end_frac = mf;
    recordCycle(c, cy);
  }

  // Pulssin amplitudiehto (kohinasuoja). Raja 3 x hyst_min_kpa koskee
  // suodatettua signaalia, joten se skaalataan suotimen vahvistuksella syklin
  // omalla perustaajuudella: 6000 rpm:ssä 0,9 -> 0,34 kPa. Muuten 6 kPa:n
  // pulssi täydellä kaasulla (~0,8 kPa suodatettuna) hylättäisiin kokonaan ja
  // rpm katoaisi (D13, rivi 9). Kohina ei hyödy skaalauksesta, koska skaalattu
  // raja vaatii lisäksi edellisen kanssa yhtäpitävän jakson (kSmallPulseRatio).
  bool ampOk(float amp, float period, float last_period) const {
    if (amp >= min_pulse_p2p_) return true;
    float g = lpGain(static_cast<float>(kSampleRateHz) / period);
    if (g < kMinGateGain) g = kMinGateGain;
    if (amp < g * min_pulse_p2p_) return false;
    return last_period > 0.0f && period <= kSmallPulseRatio * last_period &&
           kSmallPulseRatio * period >= last_period;
  }

  void recordCycle(Chan& c, const Cyc& cy) {
#ifdef SBX_DSP_CYCLE_HOOK
    // Testikoukku (vain native-testit määrittelevät): jokainen kirjattu sykli
    // kanavan, jakson ja loppumerkin kanssa. Määrittelemättömänä ei koodia.
    SBX_DSP_CYCLE_HOOK(static_cast<int>(&c - ch_), cy.period, cy.end_int, cy.end_frac);
#endif
    // Näytön keskiarvo alkaa alusta, jos kierrosluku muuttui kerralla yli
    // kRestartRatio-kertaisesti, ja hypännyt sykli jätetään siitä pois: askeleen
    // ylittävä sykli on osin vanhaa käyntiä ja pysyisi 600 rpm:llä 8 syklin
    // näytössä 1,6 s. Näyttö pysyy silloin yhden syklin vanhoissa arvoissa.
    const bool jumped = periodJumped(c, cy.period);
    if (jumped) {
      c.cyc_count = 0;
    } else {
      c.cyc_int[c.cyc_head] = cy.integral;
      c.cyc_per[c.cyc_head] = cy.period;
      c.cyc_min[c.cyc_head] = cy.cmin;
      c.cyc_p2p[c.cyc_head] = cy.p2p;
      c.cyc_head = (c.cyc_head + 1) % kMaxAvgCycles;
      if (c.cyc_count < kMaxAvgCycles) ++c.cyc_count;
    }
    c.ref_period = cy.period;
    c.per[c.per_head] = cy.period;
    c.per_head = (c.per_head + 1) % kMaxRpmHist;
    if (c.per_count < kMaxRpmHist) ++c.per_count;

    ++c.pub.cycles;
    c.pub.has_pulse = true;
    c.since_cycle = 0;
    publishAverages(c);
    c.sd_rpm = rpmSpread(c);
  }

  // Poikkeaako jakso yli kRestartRatio-kertaisesti (tai alle kMinPeriodRatio)
  // näyttöikkunan keskijaksosta? Omat funktionsa, jotta recordCyclen pino
  // pysyy -O0:llakin <= 128 tavussa.
  bool periodJumped(const Chan& c, float period) const {
    const int n0 = c.cyc_count < avg_n_ ? c.cyc_count : avg_n_;
    if (n0 <= 0) return false;
    float sp = 0.0f;
    for (int k = 0; k < n0; ++k) sp += c.cyc_per[(c.cyc_head - 1 - k + kMaxAvgCycles) % kMaxAvgCycles];
    const float avgp = sp / static_cast<float>(n0);
    return period > kRestartRatio * avgp || period < kMinPeriodRatio * avgp;
  }

  // Näyttöarvot avg_cycles viimeisimmän syklin yli. Keskiarvo on
  // sum(integraali) / sum(jakso) eli aikapainotettu: sama kuin yksi
  // integraali N kokonaisen syklin yli.
  void publishAverages(Chan& c) const {
    const int n = c.cyc_count < avg_n_ ? c.cyc_count : avg_n_;
    // Hypännyt sykli tyhjensi ikkunan: näyttö pysyy edellisissä arvoissa
    // (0 / 0 olisi NaN).
    if (n <= 0) return;
    float s_int = 0.0f, s_per = 0.0f, s_min = 0.0f, s_p2p = 0.0f;
    for (int k = 0; k < n; ++k) {
      const int i = (c.cyc_head - 1 - k + kMaxAvgCycles) % kMaxAvgCycles;
      s_int += c.cyc_int[i];
      s_per += c.cyc_per[i];
      s_min += c.cyc_min[i];
      s_p2p += c.cyc_p2p[i];
    }
    const float inv_n = 1.0f / static_cast<float>(n);
    c.pub.mean_kpa = s_int / s_per;
    c.pub.min_kpa = s_min * inv_n;
    c.pub.p2p_kpa = s_p2p * inv_n;
    // rpm = 120 / keskijakso (ei 120/T:n keskiarvo, joka on jitterillä harhainen
    // ylöspäin): kierroksia aikayksikössä.
    c.pub.rpm = 120.0f * static_cast<float>(kSampleRateHz) * static_cast<float>(n) / s_per;
  }

  // Sykli-sykliltä hajonta rpm-yksiköissä rpm_hist viimeisimmästä jaksosta.
  float rpmSpread(const Chan& c) const {
    const int m = c.per_count < rpm_hist_n_ ? c.per_count : rpm_hist_n_;
    if (m < 2) return 0.0f;
    const float fs = static_cast<float>(kSampleRateHz);
    float sum = 0.0f;
    for (int k = 0; k < m; ++k) {
      sum += 120.0f * fs / c.per[(c.per_head - 1 - k + kMaxRpmHist) % kMaxRpmHist];
    }
    const float avg = sum / static_cast<float>(m);
    float ss = 0.0f;
    for (int k = 0; k < m; ++k) {
      const float dv = 120.0f * fs / c.per[(c.per_head - 1 - k + kMaxRpmHist) % kMaxRpmHist] - avg;
      ss += dv * dv;
    }
    return std::sqrt(ss / static_cast<float>(m - 1));
  }

  DspParams dp_;
  SensorParams sp_;
  ButterLp4 lp_proto_;
  float tan_fc_ = 1.0f;
  float level_alpha_ = 1.0f;
  int avg_n_ = 8;
  int rpm_hist_n_ = 16;
  int min_rpm_periods_ = 8;
  float min_period_ = 0.0f;  // näytteinä
  float max_period_ = 0.0f;
  uint32_t settle_n_ = 1;
  uint32_t window_n_ = 1;
  uint32_t timeout_n_ = 1;
  uint32_t fault_hold_n_ = 1;
  float min_pulse_p2p_ = 0.0f;
  uint32_t n_ = 0;  // kuluvan näytteen indeksi (yhteinen kaikille kanaville)
  // Sytytysjärjestys: > 0 = imut kanavajärjestyksessä 1 -> 2 -> 3, < 0 =
  // 1 -> 3 -> 2, 0 = ei vielä tiedossa (äänet, ks. confirm).
  int order_ = 0;
  Chan ch_[kChannels];
};

}  // namespace sbx
