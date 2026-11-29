#!/usr/bin/env python3
"""Mockin ja laitteen aikajanapariteetti (S4, 29.11.2026).

Samat skenaariot (sim-avaimet ja /api/sim-tapahtumat ajassa) ajetaan

  (a) laitteen koodilla: tools/replay/build/replay --sim ... --at S ... --out x.csv
      ja replay x.csv --jsonl x.jsonl (sama Processor kuin laitteella, laitteen
      ajoitus 4 / 50 ms, docs/firmware.md §6.1)
  (b) mockilla ilman HTTP-palvelinta: tools/mock_server.py:n Device ajetaan
      näyte kerrallaan simuloidulla ajalla (kuten --check-snapshot)

ja verrataan aikajanat: tila (vikatiloissa myös fault_ch) ja liput sat, uncal_zero
ja drift. Vertailu sietää ajoituseron TOL_S mutta ei arvoeroa: jokaisen tikin
arvon pitää esiintyä toisella puolella ±TOL_S:n sisällä. Siirtymä, joka on
myöhässä yli TOL_S, tai tila, jota toinen ei näytä lainkaan, on ero.

    bash tools/replay/build.sh             # tai SAN=0 (MinGW-g++)
    python3 tools/check_mock_parity.py     # kaikki skenaariot
    python3 tools/check_mock_parity.py -v row6_hose_off_syl2   # aikajanat näkyviin
    python3 tools/check_mock_parity.py --list

Poistumiskoodi: 0 = ei odottamattomia eroja, 1 = odottamaton ero, 2 = käyttö- tai
ajovirhe (replay puuttuu, skenaario ei aja).

Tunnettu ero (Known) on kapea: kenttä, puoli, arvo ja aikaikkuna. Se näkyy
taulukossa "odotettu"-merkinnällä ja viitteellä, ei piiloteta, eikä se peitä
saman skenaarion muita eroja. Jos odotettu ero ei enää näy, se raportoidaan
("odotettu ero puuttuu") mutta ei kaada: korjaus voi olla tullut laitteelle tai
mockille, ja merkinnän poisto on erillinen päätös.

Mock käyttää simulaattorin valmiita syklirajoja (mock_server.py ChanDsp) eikä voi
toistaa DSP:n syklintunnistusta (S2:n havainto), joten siitä johtuvat erot ovat
odotettuja. Mock ja EngineSim eivät ole bittitarkkoja (eri PRNG, float64), joten
satunnaisuus näkyy siirtymähetkissä; siksi toleranssi.
"""

import argparse
import json
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import mock_server as ms  # noqa: E402

REPLAY = os.path.join(ROOT, "tools", "replay", "build", "replay")
# Windowsissa sama build-kansio voi sisältää myös WSL:n käännöksen (ELF ilman
# päätettä), jota CreateProcess ei osaa ajaa: käytä silloin replay.exe:tä.
if os.name == "nt" and os.path.exists(REPLAY + ".exe"):
    REPLAY += ".exe"

# Siirtymähetken toleranssi. Päättäjä: S4-paketin teksti ("esim. ±0,25 s",
# docs/yoajo/paketit/S4-mock-aikajanapariteetti.md); arvo on paketin ehdotus, ei
# D-päätös. Mitattu 29.11.2026: täsmäävät siirtymät ≤ 0,20 s, DSP:n käynnistysviive
# 0,22–0,32 s (ks. KNOWN_STARTUP).
TOL_S = 0.25

FLAGS = ("sat", "uncal_zero", "drift")
FAULT_STATES = ("fault_sensor", "fault_hose", "fault_master")
FIELDS = ("tila",) + tuple("flags." + f for f in FLAGS)


class Known:
    """Odotettu ero: kentän `field` tikit puolella `side` ("laite"/"mock", None =
    kumpi tahansa), joiden arvo on `value` (None = mikä tahansa) ja aika [t0, t1]."""

    def __init__(self, field, side, value, t0, t1, ref, why):
        self.field, self.side, self.value = field, side, value
        self.t0, self.t1, self.ref, self.why = t0, t1, ref, why

    def covers(self, field, side, value, t):
        return (field == self.field and (self.side is None or side == self.side) and
                (self.value is None or value == self.value) and self.t0 <= t <= self.t1)


class Scenario:
    def __init__(self, name, ref, sim, seconds, events=(), zero_valid=1, gain_valid=0,
                 cfg=(), known=(), want=()):
        self.name = name
        self.ref = ref                # käytösmatriisin rivi tai paketti
        self.sim = list(sim)          # [(avain, arvo)] alussa (POST /api/sim ennen näytteitä)
        self.events = list(events)    # [(S, [(avain, arvo)])]
        self.seconds = seconds
        self.zero_valid = zero_valid  # replay --zero-valid; mockin Device.zero_valid
        self.gain_valid = gain_valid
        self.cfg = list(cfg)          # [(avain, arvo)]: replay --set; mockin POST /api/config
        self.known = list(known)
        # [(kenttä, arvo, t_min)], jotka laitteen aikajanassa on nähtävä hetkellä
        # t >= t_min: skenaario todella tuottaa rivinsä eikä täsmää tyhjänä (esim.
        # molemmat no_signal). Vain laitteen omat tikit, ei series():n synteettistä
        # t = 0 -pistettä. Päättäjä: käytösmatriisin rivi (ref); mikä tila riville kuuluu,
        # on §8:n. t_min on toteuttajan valinta (katselmus 29.11.2026): tapahtuman hetki,
        # tai käynnistyksen jälkeen (> 4,42 s = laitteen lukitus stable_hold_s:n jälkeen),
        # kun tila näkyy myös käynnistyksessä (unstable).
        self.want = list(want)


def kv(text):
    return [tuple(part.split("=", 1)) for part in text.split()]


# DSP:n käynnistysviive: laitteen ensimmäinen pulssi tulee 0,16–0,47 s:n kohdalla
# (Schmitt-rajat ja omistajuus opitaan ensimmäisistä sykleistä, dsp.h), mockin
# 0,05–0,20 s:n kohdalla (oraakkelin syklirajat). Mitattu 29.11.2026; ero kasvaa
# paluuaallolla 0,27 s:iin ja siirtää saturaatiovaroitusta (pitoaika 1,2 s
# ensimmäisestä pulssista) saman verran. Ikkunat ovat mitatusta + marginaali
# (toteuttaja), eivät käytöksen rajoja.
def KNOWN_STARTUP(sat=False):
    ref = "S2/S4: DSP:n käynnistys"
    k = [Known("tila", "mock", "unstable", 0.0, 0.6, ref,
               "laite tunnistaa ensimmäisen syklin mockia myöhemmin (mock: oraakkelin syklirajat)")]
    if sat:
        # Vain havaittu suunta (katselmus 29.11.2026): mock varoittaa ensin (1,40 s),
        # laite myöhemmin (1,66–1,72 s). Pitoajan pariteetti tarkistetaan ilman
        # käynnistysviivettä skenaariossa row10_saturation_mid.
        k.append(Known("flags.sat", "mock", True, 1.3, 1.6, ref,
                       "saturaatiovaroitus = ensimmäinen pulssi + 1,2 s (kSatHoldS), joten sama viive"))
        k.append(Known("flags.sat", "laite", False, 1.5, 1.8, ref,
                       "laitteen saturaatiovaroitus alkaa käynnistysviiveen verran mockia myöhemmin"))
    return k


# Letku irti / anturivika kesken syklin: mockin oraakkelisykli, jonka aikana vika
# alkaa, kelpaa (huippu-huippu > portti) ja vie keskiarvoa kohti nollaa, joten mock
# näyttää ~1 s "Ei synkronissa" (out_of_sync), kunnes pulssi vanhenee
# (pulse_timeout_s). Laitteen DSP ei saa syklirajaa tasaisesta signaalista ja pitää
# vanhat keskiarvot (synced), kunnes pulssi vanhenee. Mitattu 29.11.2026: mock
# out_of_sync 6,10–7,10 s, laite synced (ero) 6,40–6,92 s. Ikkunat mitattu + noin
# 0,1 s (toteuttaja; katselmus 29.11.2026 kavensi: mock 1,3 → 1,2 s, laite 1,3 →
# 1,05 s), jotta laitteen pulssin vanhenemisen myöhästyminen ei jää ikkunan sisään.
def KNOWN_FAULT_CYCLE(t_fault, lost_tick=False):
    ref = "S4: mockin oraakkelisykli vian alkaessa"
    k = [Known("tila", "mock", "out_of_sync", t_fault, t_fault + 1.2, ref,
               "mock: vian alkuhetken sykli hyväksytään; laite: vanha tuomio pysyy"),
         Known("tila", "laite", "synced", t_fault, t_fault + 1.05, ref,
               "laite pitää vanhan tuomion, kun mock näyttää out_of_sync")]
    if lost_tick:
        # Anturivika: laitteen pulssi vanhenee (viimeinen sykli ennen vikaa + 1 s) yhden
        # tikin ennen fault_hold_s:ää; mockin viimeinen sykli on vian alkuhetken sykli,
        # joten sen pulssi vanhenisi vasta vian jälkeen eikä "unstable" näy.
        k.append(Known("tila", "laite", "unstable", t_fault + 0.9, t_fault + 1.1, ref,
                       "laitteen pulssi vanhenee tikkiä ennen anturivikaa, mockin ei"))
    return k


# Skenaariot. WP-10:n neljä tilannetta (synkassa, lähellä, ei synkassa, paluuaalto
# base=-30 peak=40) ja käytösmatriisin (SUUNNITTELU.md §8) rivit 1, 6, 7, 9 ja 12
# (S4:n tehtävä), lisäksi rivit 2, 5 ja 10 sekä S16:n tunnettu raja. Tapahtumat
# 6 s:n kohdalla: käynnistys ja vakausaika (stable_hold_s 3 s) ovat silloin ohi.
# Sim-arvot (err2=2/4, jitter 0,3, drift 60 rpm/s, base/peak) ovat toteuttajan valinta:
# kukin on rivinsä rajasta selvästi oikealla puolella (§8, types.h-oletukset).
SCENARIOS = [
    Scenario("idle_synced", "§8 rivit 2→3 (WP-10)", kv("rpm=850"), 8,
             want=[("tila", "synced", 0.0)]),
    Scenario("near_syl2", "§8 rivi 4a (WP-10)", kv("rpm=850 err2=2"), 8,
             want=[("tila", "near", 0.0)]),
    Scenario("out_of_sync_syl2", "§8 rivi 4b (WP-10)", kv("rpm=850 err2=4"), 8,
             want=[("tila", "out_of_sync", 0.0)]),
    # S2 (31.10.2026) ja S16 (29.11.2026): laite lukittuu nyt, kuten mock.
    Scenario("return_wave", "WP-10/S2 (base -30, peak 40)", kv("rpm=900 base=-30 peak=40"), 8,
             known=KNOWN_STARTUP(sat=True), want=[("tila", "synced", 0.0)]),
    Scenario("row1_shutdown_autozero", "§8 rivi 1", kv("rpm=850"), 12,
             events=[(6.0, kv("engine_on=0"))], zero_valid=0,
             want=[("tila", "no_signal", 6.0), ("flags.uncal_zero", False, 6.0)]),
    # Rivi 2: rpm:n hajonta > unstable_cv. drift-lippu seuraa satunnaista rpm:ää, joka
    # ei ole sama mockissa ja laitteessa (eri PRNG), joten sen hetket eivät ole vertailukelpoisia.
    Scenario("row2_unstable", "§8 rivi 2", kv("rpm=850 jitter=0.3"), 8,
             known=[Known("flags.drift", None, None, 0.0, 8.0, "S4: eri PRNG",
                          "jitter 0,3: drift-lippu seuraa satunnaista rpm-sarjaa")],
             want=[("tila", "unstable", 5.0)]),
    Scenario("row5_drift", "§8 rivi 5", kv("rpm=850"), 12, events=[(6.0, kv("drift=60"))],
             want=[("flags.drift", True, 6.0)]),
    Scenario("row6_hose_off_syl2", "§8 rivi 6", kv("rpm=850"), 12,
             events=[(6.0, kv("fault2=1")), (9.0, kv("fault2=0"))], known=KNOWN_FAULT_CYCLE(6.0),
             want=[("tila", "fault_hose(1)", 6.0)]),
    # Sama nopealla tasolukemalla (level_tau_s 0,2; toteuttaja): oletuksella (0,5 s) taso
    # laskee alle hose_off_kpa:n vasta ~1,7 s vian jälkeen, jolloin taso eikä
    # kHoseHoldS (0,5 s) määrää rivin 6 hetken, ja pitoajan virhe näkyy vasta ≥ 0,8 s:lla.
    # Tällä mockin pitoaika on sitova: mockin 0,6 s kaataa (mitattu 29.11.2026).
    # Marginaali on epäsymmetrinen (katselmus 29.11.2026): laitteen fault_hose 7,44 s,
    # mockin 7,65 s, koska mockin pulssi vanhenee vian alkuhetken syklin takia 0,23 s
    # myöhemmin (KNOWN_FAULT_CYCLE). Tunnistusraja on siksi mockin pitoajalle noin
    # +0,05 s mutta laitteen kHoseHoldS:lle noin +0,46 s (laitteen 0,7 s ei kaada).
    # Avoin kysymys omistajalle (S4-raportti); poistuu, jos mock hylkää vian alkuhetken
    # syklin (S4-raportin kysymys 1).
    Scenario("row6_hose_off_fast_level", "§8 rivi 6 (kHoseHoldS)", kv("rpm=850"), 10,
             events=[(6.0, kv("fault2=1"))], cfg=[("level_tau_s", "0.2")],
             known=KNOWN_FAULT_CYCLE(6.0), want=[("tila", "fault_hose(1)", 6.0)]),
    Scenario("row7_sensor_syl1", "§8 rivi 7", kv("rpm=850"), 10,
             events=[(6.0, kv("fault1=2"))], known=KNOWN_FAULT_CYCLE(6.0, lost_tick=True),
             want=[("tila", "fault_sensor(0)", 6.0)]),
    Scenario("row9_rpm_high", "§8 rivi 9", kv("rpm=3500"), 8, want=[("tila", "rpm_too_high", 0.0)]),
    Scenario("row10_saturation", "§8 rivi 10", kv("rpm=850 base=-25 peak=40"), 8,
             known=KNOWN_STARTUP(sat=True), want=[("flags.sat", True, 0.0)]),
    # Rivi 10 kesken käynnin (katselmus 29.11.2026): saturaatio alkaa 6 s:ssa ja loppuu
    # 9,5 s:ssa, joten kSatHoldS:n ja DSP:n saturated-muistin pariteetti tarkistetaan
    # ilman käynnistysviivettä eikä Known-merkintää tarvita. Mitattu: sat 7,28 / 7,25 s
    # päälle, 10,50 / 10,50 s pois. Tapahtumien hetket ja arvot toteuttajan valinta.
    Scenario("row10_saturation_mid", "§8 rivi 10 (kSatHoldS)", kv("rpm=850"), 12,
             events=[(6.0, kv("base=-25 peak=40")), (9.5, kv("peak=0"))],
             want=[("flags.sat", True, 6.0)]),
    Scenario("row12_master_hose", "§8 rivi 12 (master SYL 3, D16)", kv("rpm=850"), 10,
             events=[(6.0, kv("fault3=1"))], want=[("tila", "fault_master(2)", 6.0)]),
    # jatko.md Avoimet 6 / S16: iso paluuaalto (≥ 2 × depth) + ristivuoto 0,15–0,35
    # joutokäynnin alipaineella: laitteen DSP ei lukitu (suunta "ei signaalia"), mock
    # lukittuu oraakkelin syklirajoilla. Mitattu 29.11.2026: laite unstable 0,42–5,51 s
    # ja 6,29–8 s, no_signal 5,51–6,29 s; mock synced 4,25 s:sta; laitteen sat-lippu
    # 1,66–5,51 s, mockin 1,40 s:sta loppuun. Ikkunat mitattu + marginaali (toteuttaja,
    # kavennettu katselmuksessa 29.11.2026). Rajan olemassaolon valvoo want: jos laite
    # alkaa lukittua, unstable ei näy 5 s:n jälkeen ja skenaario kaatuu (S16:n rajan
    # katoaminen on omistajan tieto; merkintöjen poisto on erillinen päätös).
    Scenario("s16_xtalk_return_wave", "Avoimet 6 / S16", kv("rpm=850 base=-45 peak=45 xtalk=0.3"), 8,
             known=[
                 Known("flags.sat", "mock", True, 1.3, 1.6, "S2/S4: DSP:n käynnistys",
                       "saturaatiovaroitus = ensimmäinen pulssi + 1,2 s (kSatHoldS), joten sama viive"),
                 Known("tila", "mock", "synced", 4.0, 8.0, "jatko.md Avoimet 6 (S16)",
                       "laitteen DSP ei lukitu (paluuaalto + ristivuoto); mock lukittuu"),
                 Known("tila", "laite", "unstable", 4.3, 8.0, "jatko.md Avoimet 6 (S16)",
                       "laite jää odottamaan, kun mock näyttää tuomion"),
                 Known("tila", "laite", "no_signal", 5.3, 6.5, "jatko.md Avoimet 6 (S16)",
                       "laitteen kaikki kanavat menettävät pulssin hetkeksi (suunta 'ei signaalia')"),
                 Known("flags.sat", "laite", False, 5.3, 8.0, "jatko.md Avoimet 6 (S16)",
                       "saturaatiovaroitus vaatii pulssin, jota laitteella ei ole"),
                 Known("flags.sat", "mock", True, 5.3, 8.0, "jatko.md Avoimet 6 (S16)",
                       "mockin pulssi ja saturaatio jatkuvat, kun laitteen pulssi katoaa")],
             want=[("tila", "unstable", 5.0)]),
]


# ---------------------------------------------------------------------------
# (a) laite: replay
# ---------------------------------------------------------------------------
def _run(cmd):
    r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    if r.returncode != 0:
        raise RuntimeError("%s\n%s" % (" ".join(cmd), r.stdout.decode("utf-8", "replace")))


def run_device(sc, tmp, replay):
    csv = os.path.join(tmp, sc.name + ".csv")
    jsonl = os.path.join(tmp, sc.name + ".jsonl")
    cmd = [replay, "--sim"] + ["%s=%s" % p for p in sc.sim]
    for t, pairs in sc.events:
        cmd += ["--at", "%g" % t] + ["%s=%s" % p for p in pairs]
    cmd += ["--seconds", "%g" % sc.seconds, "--out", csv,
            "--zero-valid", str(sc.zero_valid), "--gain-valid", str(sc.gain_valid)]
    _run(cmd)
    cmd = [replay, csv, "--jsonl", jsonl]
    for k, v in sc.cfg:
        cmd += ["--set", "%s=%s" % (k, v)]
    _run(cmd)
    ticks = []
    with open(jsonl, encoding="utf-8") as f:
        for line in f:
            j = json.loads(line)
            ticks.append((j["t"], j["state"], j["fault_ch"], j["flags"]))
    return ticks


# ---------------------------------------------------------------------------
# (b) mock: Device ilman säikeitä ja seinäkelloa
# ---------------------------------------------------------------------------
def run_mock(sc, seed=1):
    dev = ms.Device(seed, False, False)
    # Kuten replay --sim: otsakkeen zero_valid/gain_valid, offset 0 ja gain 1
    # (EngineSimissä ei anturivirheitä /api/sim-avaimilla, replay.cpp).
    dev.zero_valid = bool(sc.zero_valid)
    dev.gain_valid = bool(sc.gain_valid)
    if sc.cfg:
        r = dev.api_config_set(sc.cfg)
        if not r["ok"]:
            raise RuntimeError("%s: config: %s" % (sc.name, r["err"]))
    r = dev.api_sim_set(sc.sim)
    if not r["ok"]:
        raise RuntimeError("%s: sim: %s" % (sc.name, r["err"]))
    # Sama näyte kuin replay --at: round(S · 1000), sovelletaan ennen näytettä.
    events = sorted(((int(round(t * ms.FS)), pairs) for t, pairs in sc.events), key=lambda e: e[0])
    ticks = []
    k = 0
    with dev.lock:
        for i in range(int(round(sc.seconds * ms.FS))):
            while k < len(events) and events[k][0] == i:
                r = dev.api_sim_set(events[k][1])
                if not r["ok"]:
                    raise RuntimeError("%s: sim @%d: %s" % (sc.name, i, r["err"]))
                k += 1
            dev._sample()
            if dev.n % ms.TICK_SAMPLES == 0:
                res = dev.result  # laskettu ennen automaattista nollausta, kuten laitteen tick
                flags = {f: res[f] for f in ("sat", "uncal_zero", "uncal_gain", "drift")}
                ticks.append((round(dev.n * ms.DT, 3), res["state"], res["fault_ch"], flags))
    return ticks


# ---------------------------------------------------------------------------
# Aikajanat ja vertailu
# ---------------------------------------------------------------------------
def field_value(field, tick):
    _, st, fch, flags = tick
    if field == "tila":
        return "%s(%d)" % (st, fch) if st in FAULT_STATES else st
    return flags[field.split(".", 1)[1]]


def series(ticks, field):
    """[(t, arvo)]. Alkuun t = 0 käynnistystila: StatusMachine aloittaa tilasta
    no_signal (status.h), ja liput ovat ensimmäisen tikin arvoissa. Ilman tätä
    toisen puolen ensimmäistä tikkiä edeltävää hetkeä ei voisi verrata."""
    out = [(t[0], field_value(field, t)) for t in ticks]
    if out:
        out.insert(0, (0.0, "no_signal" if field == "tila" else out[0][1]))
    return out


def segments(ser):
    segs = []
    for t, v in ser:
        if not segs or segs[-1][0] != v:
            segs.append((v, t))
    return segs


def mismatches(a, b, tol):
    """a:n tikit (t, arvo), joiden arvoa b ei näytä missään hetkessä [t − tol, t + tol].
    b on porrasfunktio: arvo pätee tikistä seuraavaan tikkiin."""
    out = []
    j = 0
    for t, v in a:
        lo, hi = t - tol, t + tol
        while j + 1 < len(b) and b[j + 1][0] <= lo:
            j += 1
        k = j
        seen = False
        while k < len(b) and b[k][0] <= hi:
            if b[k][1] == v:
                seen = True
                break
            k += 1
        if not seen:
            out.append((t, v))
    return out


def group(points, gap):
    """Peräkkäiset (t, arvo) samalla arvolla väleiksi [(arvo, t0, t1)]."""
    out = []
    for t, v in points:
        if out and out[-1][0] == v and t - out[-1][2] <= gap:
            out[-1][2] = t
        else:
            out.append([v, t, t])
    return out


def check(sc, tmp, replay, tol=TOL_S):
    """(odottamattomat, odotetut, käyttämättömät Known, aikajanat)."""
    dev = run_device(sc, tmp, replay)
    mock = run_mock(sc)
    unexpected, expected, used, lines = [], [], set(), []
    for field in FIELDS:
        ds, mser = series(dev, field), series(mock, field)
        bad = False
        for side, a, b, other in (("laite", ds, mser, "mock"), ("mock", mser, ds, "laite")):
            miss = mismatches(a, b, tol)
            for v, t0, t1 in group(miss, 0.06):
                txt = "%s: %s näyttää %s %.2f–%.2f s, %s ei ±%.2f s:n sisällä" % (
                    field, side, v, t0, t1, other, tol)
                # Koko väli ikkunan sisällä (ikkuna on yhtenäinen, joten päätepisteet riittävät).
                ks = [k for k in sc.known
                      if k.covers(field, side, v, t0) and k.covers(field, side, v, t1)]
                if ks:
                    used.add(id(ks[0]))
                    expected.append("%s (%s)" % (txt, ks[0].ref))
                else:
                    unexpected.append(txt)
                bad = True
        lines.append((field, bad, segments(ds), segments(mser)))
    for field, v, t_min in sc.want:
        # Laitteen omat tikit (ei series():n synteettistä t = 0 -pistettä).
        if not any(tk[0] >= t_min and field_value(field, tk) == v for tk in dev):
            unexpected.append("%s: laite ei näytä %s hetkellä ≥ %.2f s (skenaario ei tuota riviään, %s)" % (
                field, v, t_min, sc.ref))
    unused = [k for k in sc.known if id(k) not in used]
    return unexpected, expected, unused, lines


def fmt_segs(segs):
    return " → ".join("%s@%.2f" % (v, t) for v, t in segs)


def main(argv=None):
    # Windowsin konsoli (cp1252) ei osaa merkkejä → ja ± (katselmus 29.11.2026).
    for f in (sys.stdout, sys.stderr):
        try:
            f.reconfigure(encoding="utf-8", errors="replace")
        except (AttributeError, ValueError):
            pass
    ap = argparse.ArgumentParser(description="Mockin ja laitteen aikajanapariteetti (S4)")
    ap.add_argument("names", nargs="*", help="skenaariot (oletus kaikki)")
    ap.add_argument("-v", "--verbose", action="store_true", help="kaikkien kenttien aikajanat")
    ap.add_argument("--list", action="store_true", help="skenaariot ja viitteet")
    ap.add_argument("--replay", default=REPLAY, help="replay-ohjelma (oletus %(default)s)")
    a = ap.parse_args(argv)
    if a.list:
        for sc in SCENARIOS:
            print("%-24s %s" % (sc.name, sc.ref))
        return 0
    unknown = set(a.names) - {sc.name for sc in SCENARIOS}
    if unknown:
        print("tuntematon skenaario: %s" % ", ".join(sorted(unknown)))
        return 2
    chosen = [sc for sc in SCENARIOS if not a.names or sc.name in a.names]
    replay = a.replay
    if not os.path.isfile(replay) and os.path.isfile(replay + ".exe"):
        replay += ".exe"
    if not os.path.isfile(replay):
        print("replay puuttuu: %s (bash tools/replay/build.sh)" % replay)
        return 2

    rows = []
    with tempfile.TemporaryDirectory(prefix="mock_parity_") as tmp:
        for sc in chosen:
            try:
                rows.append((sc,) + check(sc, tmp, replay))
            except RuntimeError as e:
                print("%s: ajo epäonnistui:\n%s" % (sc.name, e))
                return 2

    n_bad = 0
    w = max(len(r[0].name) for r in rows)
    print("%-*s  %-32s %s" % (w, "skenaario", "viite", "tulos"))
    for sc, unexp, exp, unused, lines in rows:
        if unexp:
            verdict = "ERO"
            n_bad += 1
        elif exp:
            verdict = "odotettu ero"
        else:
            verdict = "täsmää"
        print("%-*s  %-32s %s" % (w, sc.name, sc.ref, verdict))
        for d in unexp:
            print("    ! " + d)
        for d in exp:
            print("    ~ " + d)
        for k in unused:
            print("    ? odotettu ero puuttuu: %s %s %s (%s)" % (k.field, k.side or "*", k.value, k.ref))
        for field, bad, ds, mseg in lines:
            if a.verbose or bad:
                print("      %-16s laite: %s" % (field, fmt_segs(ds)))
                print("      %-16s mock:  %s" % ("", fmt_segs(mseg)))
    print("%d skenaariota, %d odottamattomalla erolla (toleranssi ±%.2f s)" % (len(rows), n_bad, TOL_S))
    return 1 if n_bad else 0


if __name__ == "__main__":
    sys.exit(main())
