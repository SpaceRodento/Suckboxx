# Yöajon loki

Yksi rivi jokaisesta yöajosta, uusin alimpana. **Yöajo lisää oman rivinsä ennen
lopettamista** omaan PR:äänsä ([PROMPTI.md](PROMPTI.md) Y14). Rutiini merkitään ajetuksi,
vaikkei se tuottaisi mitään, joten tämä tiedosto on ainoa jälki repossa: **rivin puuttuminen on
itsessään tulos.** Päiväistunto kirjoittaa tänne myös omat jonoa koskevat rivinsä.

Rivi on hakemisto, ei raportti: päivä, tunnus, yksi tulossana (`valmis` / `osittain` /
`estynyt` / `tyhjä`) ja yksi lause, jota PR:n otsikko ei kerro. Yksityiskohdat kuuluvat PR:ään.
Tulossolu enintään 400 merkkiä.

| Päivä | Tunnus | Tulos | PR / haara |
|---|---|---|---|
| 2026-10-31 | – | päiväistunto: yöajon rakenne luotu (PROMPTI, JONO, LOKI, tools/gh_api.py); päivällä toteutettiin WP-8…WP-13 haaraan dev/integraatio, ja jonoon kirjoitettiin ensimmäiset yöpaketit | dev/integraatio |
| 2026-11-29 | S11, S12, S14 | päiväistunto: toteutettu rinnakkain, riippumattomasti katselmoitu ja yhdistetty dev/integraatioon; ASan/UBSan 15 kokonaisuutta / 338 testiä OK. Sivuhaara ccr-de1339ab-nh0irh (omistajuus-DSP) tagattu arkisto/2026-11-01-wp2-omistajuus ja yhdistys käynnissä haarassa wp/dsp-yhdistys | dev/integraatio |
| 2026-11-29 | S16 | päiväistunto: omistajuus-DSP (arkisto/2026-11-01-wp2-omistajuus) yhdistetty, paluuaalto korjattu omistajuusmalliin (wp/dsp-tasanne), kartoitustyökalu tools/dsp_sweep; katselmus 18 mutanttia, löydökset korjattu; ASan/UBSan 15 kokonaisuutta / 362 testiä OK. Joutokäyntialueen heikkous ja 9 kysymystä jatko.md Avoimet 6:ssa | dev/integraatio |
| 2026-11-29 | S3, S4, S5 | päiväistunto: rinnakkain toteutettu, katselmoitu (mutantit/sabotaasit) ja korjattu; S3 9 uutta goldenia (13/13), S4 tools/check_mock_parity.py 15 skenaariota + CI-askel, S5 piikkimalli (WP-9 kestää 80–90 mV 1/s). Integraatiossa S5:n virtatiivisteet kiinnitetty myös glibc:lle, pariteettityökalu valitsee Windowsissa replay.exe:n. ASan/UBSan 15 kokonaisuutta OK | dev/integraatio |
