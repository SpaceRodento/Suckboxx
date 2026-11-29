// Suckboxx - DSP:n kartoitustyökalu (S16, docs/dsp-kartoitus.md).
//
// Ajaa EngineSimin datan koko Processor-ketjun läpi (mV -> kPa -> DSP ->
// käytösmatriisi), jolloin "väärä vihreä" mitataan statuksen tuomiotilasta
// eikä vain rpm-arvion cv:stä. Sama valjas käännetään eri dsp.h-versioille
// (build.sh: DSP=... tai DSP_REF=...), ja diff vertaa kahta CSV:tä.
//
//   dsp_sweep sweep [--rpm L] [--xtalk L] [--peak L] [--base L] [--seeds N]
//                   [--seed0 S] [--seconds 8] [--settle 3] [--err-lim 0.05]
//                   [--sim avain=arvo ...] [--set avain=arvo ...]
//                   [--poll-ms 4] [--tick-ms 50] [--csv out.csv] [--md out.md]
//   dsp_sweep wp2c  [--seeds 16] [--csv out.csv] [--md out.md]
//   dsp_sweep s2    [--seeds 16] [--plateau-seeds 8] [--csv out.csv] [--md out.md]
//   dsp_sweep diff  A.csv B.csv [--labels A,B] [--md out.md]
//   dsp_sweep grid  A.csv [--title T] [--md out.md]
//
// L = pilkulla erotettu lista ("600,900,1500"); desimaalit pisteellä.
// --sim: /api/sim-avaimet (sim_api.h) kaikille soluille ennen ruudukon
// arvoja, kuten tools/replay --sim. --set: konfiguraatiokenttä (config.h).
//
// Ajoitus: sweep ja s2 kuten tools/replay (poll 4 ms, tick 50 ms =
// laitteen ajoitus, recording.h feedFrames); wp2c kuten test_integrationin
// Bench (poll 1 ms, tick joka 50. näyte), jotta luvut ovat samassa
// tick-resoluutiossa kuin WP-2c:n testit.
//
// Kalibrointi: sweep ja s2 kuten tools/replay --sim:n otsake (offset 0,
// gain 1, zero_valid = 1, gain_valid = 0), restoreCalibration. wp2c kuten
// Bench: Processorin oletus (zero_valid = 0); käynnistysskenaariot nollaavat
// automaattisesti moottori seis -jaksolla (rivi 1) kuten zeroThenStart.
//
// Peili-DSP: Processor ei näytä DSP:tä tickien välillä, joten valjas ajaa
// rinnalla toista Dsp-oliota samoilla kPa-arvoilla (nominalKpa + applyCal,
// sama nollaus kalibroinnin vaihtuessa kuin Processor::commitCal). Sen avulla
// lukitusaika ja sykliväli mitataan näytteen tarkkuudella. Jokaisessa tickissä
// peilin rpm-arvio ja kanavatilat verrataan Processorin omiin bitilleen; ero
// on työkalun virhe (poistumiskoodi 3), ei mittaustulos.
//
// Poistumiskoodi: 0 = OK, 1 = virhe, 2 = käyttövirhe, 3 = peili poikkesi.

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "core/sim_api.h"
#include "recording.h"

#ifndef SBX_SWEEP_DSP_ID
#define SBX_SWEEP_DSP_ID "firmware/src/core/dsp.h"
#endif

namespace {

using sbx::Calibration;
using sbx::Config;
using sbx::Dsp;
using sbx::EngineSim;
using sbx::Processor;
using sbx::RawFrame;
using sbx::RawSample;
using sbx::RpmEstimate;
using sbx::SimParams;
using sbx::StatusResult;
using sbx::SyncState;
using sbx::kChannels;

// ---------------------------------------------------------------------------
// Rajat. Kaikki ovat toteuttajan ehdotuksia (S16-kartoitus 29.11.2026), eivät
// SUUNNITTELU.md:n, käytösmatriisin (§8) tai docs/firmware.md:n päätöksiä.
// Ne ovat CLI:stä muutettavissa, ja jokainen tuloste kertoo käytetyt arvot.
// ---------------------------------------------------------------------------

// rpm-virhe, jonka ylittyessä arvio on "väärä" (toteuttaja, ehdotus). 5 % on
// selvästi yli 1 %:n jitterin aiheuttaman hajonnan ja alle pienimmän
// rakenteellisen virheen (väärä jakso 2T/3 tai T/2 = 33-50 %, kolminkertaistus
// ristivuodolla). test_dsp:n tarkkuusraja on 1 % (rpm_err_rel < 0,01).
constexpr float kDefaultErrLim = 0.05f;
// Asettumisaika ennen mittausikkunaa, s (toteuttaja, ehdotus). S2:n mittaus
// käytti ikkunaa t >= 3 s (0c2aeca), ja D12:n stable_hold_s on 3 s, joten
// tuomio voi tulla aikaisintaan ~3 s:n kohdalla.
constexpr float kDefaultSettleS = 3.0f;
// Solun kesto, s (toteuttaja, ehdotus; s16.cpp ja S2: 8 s).
constexpr float kDefaultSeconds = 8.0f;
// diff: lukitusosuuden ero, jonka ylittyessä solu on "eri" (toteuttaja, ehdotus).
constexpr float kDiffLockFrac = 0.05f;

constexpr const char* kDspId = SBX_SWEEP_DSP_ID;

int usage(const char* why) {
  if (why != nullptr) std::fprintf(stderr, "dsp_sweep: %s\n", why);
  std::fprintf(stderr,
               "käyttö:\n"
               "  dsp_sweep sweep [--rpm L] [--xtalk L] [--peak L] [--base L] [--seeds N] [--seed0 S]\n"
               "                  [--seconds 8] [--settle 3] [--err-lim 0.05] [--sim k=v ...]\n"
               "                  [--set k=v ...] [--poll-ms 4] [--tick-ms 50] [--csv f] [--md f]\n"
               "  dsp_sweep wp2c  [--seeds 16] [--csv f] [--md f]\n"
               "  dsp_sweep s2    [--seeds 16] [--plateau-seeds 8] [--csv f] [--md f]\n"
               "  dsp_sweep diff  A.csv B.csv [--labels A,B] [--md f]\n"
               "  dsp_sweep grid  A.csv [--title T] [--md f]\n"
               "  L = pilkulla erotettu lista, esim. 600,900,1500\n");
  return 2;
}

// --- apu ---------------------------------------------------------------------

std::string fmt(const char* f, ...) __attribute__((format(printf, 1, 2)));
std::string fmt(const char* f, ...) {
  char buf[512];
  va_list ap;
  va_start(ap, f);
  std::vsnprintf(buf, sizeof(buf), f, ap);
  va_end(ap);
  return buf;
}

double d(float v) { return static_cast<double>(v); }

bool parseFloat(const std::string& s, float& out) { return sbx::rec::detail::parseFloat(s, out); }

bool parseList(const std::string& s, std::vector<float>& out) {
  out.clear();
  size_t a = 0;
  while (a <= s.size()) {
    size_t b = s.find(',', a);
    if (b == std::string::npos) b = s.size();
    float v = 0.0f;
    if (!parseFloat(s.substr(a, b - a), v)) return false;
    out.push_back(v);
    a = b + 1;
  }
  return !out.empty();
}

bool parseInt(const std::string& s, int lo, int hi, int& out) {
  char* end = nullptr;
  const long v = std::strtol(s.c_str(), &end, 10);
  if (end == s.c_str() || *end != '\0' || v < lo || v > hi) return false;
  out = static_cast<int>(v);
  return true;
}

bool writeText(const std::string& path, const std::string& text) {
  std::FILE* fp = std::fopen(path.c_str(), "wb");  // "wb": LF myös Windowsilla
  if (fp == nullptr) return false;
  const bool ok = std::fwrite(text.data(), 1, text.size(), fp) == text.size();
  return std::fclose(fp) == 0 && ok;
}

// Tulostus stdoutiin ja haluttaessa tiedostoon.
bool emit(const std::string& text, const std::string& path) {
  std::fwrite(text.data(), 1, text.size(), stdout);
  if (path.empty()) return true;
  if (!writeText(path, text)) {
    std::fprintf(stderr, "dsp_sweep: ei voi kirjoittaa: %s\n", path.c_str());
    return false;
  }
  return true;
}

bool isVerdict(SyncState s) {
  return s == SyncState::Synced || s == SyncState::Near || s == SyncState::OutOfSync;
}

void setSim(SimParams& p, const char* key, float v) { sbx::simSet(p, sbx::simFindKey(key), v); }

// --- valjas --------------------------------------------------------------------

struct Timing {
  uint32_t poll_ms = 4;
  uint32_t tick_ms = 50;
};

// EngineSim -> Processor (+ peili-Dsp). Yksi näyte per step().
class Runner {
 public:
  Runner(const Config& cfg, const SimParams& sp, const Calibration* cal, Timing tm)
      : mem_(sbx::rec::kRingCapacity), cfg_(cfg), tm_(tm) {
    proc_.reset(new Processor(mem_.data(), mem_.size()));
    ok_ = proc_->configure(cfg);
    if (cal != nullptr) proc_->restoreCalibration(*cal);
    sim.configure(sp, cfg.sensor);
    mirror_.configure(cfg.dsp, cfg.sensor);
    mirror_.reset();
    mcal_ = proc_->calibration();
  }
  Runner(const Runner&) = delete;
  Runner& operator=(const Runner&) = delete;

  bool ok() const { return ok_; }
  bool mismatch() const { return mismatch_; }
  uint64_t n() const { return n_; }
  float now() const { return static_cast<float>(n_) / 1000.0f; }
  Processor& proc() { return *proc_; }
  const Dsp& mirror() const { return mirror_; }
  const Config& config() const { return cfg_; }
  // POST /api/sim -tapaan (test_integration Bench::set): rpm_set = rpm-avain mukana.
  void set(const SimParams& s, bool rpm_set = false) { sim.configure(s, cfg_.sensor, rpm_set); }

  // Yksi näyte. true = tämän näytteen jälkeen ajettiin tick.
  bool step() {
    const RawFrame f = sim.next();
    proc_->push(f);
    float kpa[kChannels];
    for (int c = 0; c < kChannels; ++c) {
      kpa[c] = sbx::applyCal(sbx::nominalKpa(f.mv[c], f.rail_mv, cfg_.sensor), c, mcal_);
    }
    mirror_.push(kpa, f);
    ++n_;
    // recording.h feedFrames: kysely joka poll_ms, tick kun edellisestä >= tick_ms.
    if (n_ % tm_.poll_ms != 0 || n_ - last_tick_ < tm_.tick_ms) return false;
    last_tick_ = n_;
    proc_->tick(now());
    checkMirror();
    const Calibration& c = proc_->calibration();
    if (!sameCal(c, mcal_)) {  // Processor::commitCal nollasi DSP:n
      mcal_ = c;
      mirror_.reset();
    }
    return true;
  }

  EngineSim sim;

 private:
  static bool sameCal(const Calibration& a, const Calibration& b) {
    for (int c = 0; c < kChannels; ++c) {
      if (!(a.offset_kpa[c] == b.offset_kpa[c] && a.gain[c] == b.gain[c])) return false;
    }
    return a.zero_valid == b.zero_valid && a.gain_valid == b.gain_valid;
  }
  void checkMirror() {
    const RpmEstimate a = proc_->rpm();
    const RpmEstimate b = mirror_.rpm();
    bool same = a.valid == b.valid && a.rpm == b.rpm && a.cv == b.cv;
    for (int c = 0; c < kChannels; ++c) {
      const sbx::ChannelState& x = proc_->channel(c);
      const sbx::ChannelState& y = mirror_.channel(c);
      same = same && x.cycles == y.cycles && x.has_pulse == y.has_pulse && x.mean_kpa == y.mean_kpa;
    }
    if (!same) mismatch_ = true;
  }

  std::vector<RawSample> mem_;
  std::unique_ptr<Processor> proc_;
  Dsp mirror_;
  Calibration mcal_;
  Config cfg_;
  Timing tm_;
  uint64_t n_ = 0;
  uint64_t last_tick_ = 0;
  bool ok_ = false;
  bool mismatch_ = false;
};

bool g_mismatch = false;

// --- sweep -------------------------------------------------------------------

struct Cell {
  float rpm = 850.0f, xtalk = 0.0f, peak = 0.0f, base = -55.0f;
};

struct Row {
  Cell cell;
  uint32_t seed = 1;
  int ticks = 0;            // tikit ikkunassa (t >= settle)
  float lock_frac = 0.0f;   // rpm voimassa / tikit
  float ratio_mean = 0.0f;  // rpm / tosi, voimassa olevista
  float ratio_min = 0.0f;
  float ratio_max = 0.0f;
  float err_mean = 0.0f;    // |rpm / tosi - 1|, keskiarvo
  float err_max = 0.0f;
  float cv_max = 0.0f;
  int lock_ms = -1;         // ensimmäinen näyte, jolla peilin rpm voimassa (koko ajosta)
  float first_verdict_s = -1.0f;  // ensimmäinen tuomiotila (koko ajosta)
  float verdict_frac = 0.0f;      // tuomiotila / tikit
  float false_verdict = 0.0f;     // tuomiotila ja rpm-virhe > raja / tikit
  float false_synced = 0.0f;      // sama, tila synced
  float false_high = 0.0f;        // rpm_too_high ja rpm-virhe > raja / tikit
  float silent_cv = 0.0f;         // rpm voimassa, virhe > raja ja cv <= unstable_cv / tikit
  float pulse_frac = 0.0f;        // kaikki kanavat has_pulse / tikit
};

struct SweepOpt {
  std::vector<float> rpm = {600, 900, 1200, 1500, 2000, 3000};
  std::vector<float> xtalk = {0.0f, 0.15f, 0.3f, 0.5f};
  std::vector<float> peak = {0, 20, 40, 60};
  std::vector<float> base = {-10, -30, -55};
  int seeds = 8;
  uint32_t seed0 = 1;
  float seconds = kDefaultSeconds;
  float settle = kDefaultSettleS;
  float err_lim = kDefaultErrLim;
  Timing tm;
  SimParams sim_base;
  Config cfg;
  std::string csv, md;
};

Calibration replayCal() {
  Calibration c;  // tools/replay --sim:n otsake: offset 0, gain 1
  c.zero_valid = true;
  c.gain_valid = false;
  return c;
}

Row runCell(const SweepOpt& o, const Cell& cell, uint32_t seed) {
  SimParams sp = o.sim_base;
  setSim(sp, "rpm", cell.rpm);
  setSim(sp, "xtalk", cell.xtalk);
  setSim(sp, "peak", cell.peak);
  setSim(sp, "base", cell.base);
  sp.seed = seed;
  const Calibration cal = replayCal();
  Runner r(o.cfg, sp, &cal, o.tm);
  Row row;
  row.cell = cell;
  row.seed = seed;
  const float lim = o.err_lim;
  const float cv_lim = o.cfg.status.unstable_cv;
  const uint64_t total = static_cast<uint64_t>(o.seconds * 1000.0f + 0.5f);
  int valid = 0, verdict = 0, fv = 0, fs = 0, fh = 0, silent = 0, pulse = 0;
  double qsum = 0.0, esum = 0.0;
  float qmin = 1e9f, qmax = 0.0f;
  for (uint64_t i = 0; i < total; ++i) {
    const bool tick = r.step();
    if (row.lock_ms < 0 && r.mirror().rpm().valid) row.lock_ms = static_cast<int>(r.n());
    if (!tick) continue;
    const StatusResult& st = r.proc().status();
    const float t = r.now();
    if (row.first_verdict_s < 0.0f && isVerdict(st.state)) row.first_verdict_s = t;
    if (t < o.settle) continue;
    ++row.ticks;
    const RpmEstimate e = r.proc().rpm();
    const float truth = r.sim.trueRpm();
    bool all = true;
    for (int c = 0; c < kChannels; ++c) all = all && r.proc().channel(c).has_pulse;
    if (all) ++pulse;
    bool wrong = !e.valid;
    if (e.valid && truth > 0.0f) {
      ++valid;
      const float q = e.rpm / truth;
      const float err = std::fabs(q - 1.0f);
      qsum += d(q);
      esum += d(err);
      qmin = std::min(qmin, q);
      qmax = std::max(qmax, q);
      row.err_max = std::max(row.err_max, err);
      row.cv_max = std::max(row.cv_max, e.cv);
      wrong = err > lim;
      if (wrong && e.cv <= cv_lim) ++silent;
    }
    if (isVerdict(st.state)) {
      ++verdict;
      if (wrong) {
        ++fv;
        if (st.state == SyncState::Synced) ++fs;
      }
    }
    if (st.state == SyncState::RpmTooHigh && wrong) ++fh;
  }
  if (r.mismatch() || !r.ok()) g_mismatch = true;
  const float nt = row.ticks > 0 ? static_cast<float>(row.ticks) : 1.0f;
  row.lock_frac = static_cast<float>(valid) / nt;
  row.verdict_frac = static_cast<float>(verdict) / nt;
  row.false_verdict = static_cast<float>(fv) / nt;
  row.false_synced = static_cast<float>(fs) / nt;
  row.false_high = static_cast<float>(fh) / nt;
  row.silent_cv = static_cast<float>(silent) / nt;
  row.pulse_frac = static_cast<float>(pulse) / nt;
  if (valid > 0) {
    row.ratio_mean = static_cast<float>(qsum / valid);
    row.err_mean = static_cast<float>(esum / valid);
    row.ratio_min = qmin;
    row.ratio_max = qmax;
  }
  return row;
}

const char* kCsvHeader =
    "rpm,xtalk,peak,base,seed,ticks,lock_frac,ratio_mean,ratio_min,ratio_max,err_mean,err_max,"
    "cv_max,lock_ms,first_verdict_s,verdict_frac,false_verdict,false_synced,false_high,silent_cv,"
    "pulse_frac";

std::string csvRow(const Row& w) {
  return fmt("%.0f,%.2f,%.0f,%.0f,%u,%d,%.4f,%.4f,%.4f,%.4f,%.5f,%.5f,%.4f,%d,%.3f,%.4f,%.4f,%.4f,"
             "%.4f,%.4f,%.4f\n",
             d(w.cell.rpm), d(w.cell.xtalk), d(w.cell.peak), d(w.cell.base), w.seed, w.ticks,
             d(w.lock_frac), d(w.ratio_mean), d(w.ratio_min), d(w.ratio_max), d(w.err_mean),
             d(w.err_max), d(w.cv_max), w.lock_ms, d(w.first_verdict_s), d(w.verdict_frac),
             d(w.false_verdict), d(w.false_synced), d(w.false_high), d(w.silent_cv),
             d(w.pulse_frac));
}

// Solun yhteenveto siemenistä.
struct Agg {
  Cell cell;
  int n = 0;
  float lock_mean = 0.0f, lock_min = 1.0f;
  float rmin = 1e9f, rmax = 0.0f;  // voimassa olevien rpm/tosi koko solussa
  bool any_valid = false;
  float err_mean = 0.0f;            // siementen err_mean:ien keskiarvo (voimassa olevista)
  float err_max = 0.0f;
  int lock_ms_max = -1;             // hitain lukitus; -1 = jokin siemen ei lukittunut
  bool all_locked = true;
  int fv_seeds = 0, fs_seeds = 0, fh_seeds = 0, silent_seeds = 0, wrong_seeds = 0;
  float fv_frac = 0.0f;             // väärän tuomion tikit / kaikki tikit
  float verdict_mean = 0.0f;
};

bool cellLess(const Cell& a, const Cell& b) {
  if (a.rpm != b.rpm) return a.rpm < b.rpm;
  if (a.xtalk != b.xtalk) return a.xtalk < b.xtalk;
  if (a.peak != b.peak) return a.peak < b.peak;
  return a.base > b.base;
}
bool cellEq(const Cell& a, const Cell& b) {
  return std::fabs(a.rpm - b.rpm) < 0.5f && std::fabs(a.xtalk - b.xtalk) < 0.005f &&
         std::fabs(a.peak - b.peak) < 0.5f && std::fabs(a.base - b.base) < 0.5f;
}

std::vector<Agg> aggregate(std::vector<Row> rows, float err_lim) {
  std::stable_sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) { return cellLess(a.cell, b.cell); });
  std::vector<Agg> out;
  std::vector<double> err_sum;
  std::vector<int> err_n;
  for (const Row& w : rows) {
    if (out.empty() || !cellEq(out.back().cell, w.cell)) {
      out.emplace_back();
      out.back().cell = w.cell;
      err_sum.push_back(0.0);
      err_n.push_back(0);
    }
    Agg& a = out.back();
    ++a.n;
    a.lock_mean += w.lock_frac;
    a.lock_min = std::min(a.lock_min, w.lock_frac);
    a.verdict_mean += w.verdict_frac;
    if (w.lock_frac > 0.0f) {
      a.any_valid = true;
      a.rmin = std::min(a.rmin, w.ratio_min);
      a.rmax = std::max(a.rmax, w.ratio_max);
      err_sum.back() += d(w.err_mean);
      ++err_n.back();
      a.err_max = std::max(a.err_max, w.err_max);
    }
    if (w.lock_ms < 0) a.all_locked = false;
    a.lock_ms_max = std::max(a.lock_ms_max, w.lock_ms);
    if (w.false_verdict > 0.0f) ++a.fv_seeds;
    if (w.false_synced > 0.0f) ++a.fs_seeds;
    if (w.false_high > 0.0f) ++a.fh_seeds;
    if (w.silent_cv > 0.0f) ++a.silent_seeds;
    if (w.err_max > err_lim) ++a.wrong_seeds;
    a.fv_frac += w.false_verdict;
  }
  for (size_t i = 0; i < out.size(); ++i) {
    Agg& a = out[i];
    a.err_mean = err_n[i] > 0 ? static_cast<float>(err_sum[i] / err_n[i]) : 0.0f;
    const float n = static_cast<float>(a.n > 0 ? a.n : 1);
    a.lock_mean /= n;
    a.verdict_mean /= n;
    a.fv_frac /= n;
    if (!a.all_locked) a.lock_ms_max = -1;
  }
  return out;
}

std::string cellName(const Cell& c) {
  return fmt("%.0f | %.2f | %.0f | %.0f", d(c.rpm), d(c.xtalk), d(c.peak), d(c.base));
}

std::string ratioText(const Agg& a) {
  if (!a.any_valid) return "–";
  return fmt("%.3f–%.3f", d(a.rmin), d(a.rmax));
}

std::string lockMsText(const Agg& a) { return a.lock_ms_max < 0 ? "ei kaikilla" : fmt("%d", a.lock_ms_max); }

std::string optHeader(const SweepOpt& o) {
  std::string s;
  s += fmt("# dsp=%s\n", kDspId);
  s += fmt("# seconds=%.3f settle_s=%.3f err_lim=%.4f (toteuttaja, ehdotus) unstable_cv=%.4f\n",
           d(o.seconds), d(o.settle), d(o.err_lim), d(o.cfg.status.unstable_cv));
  s += fmt("# seeds=%d seed0=%u poll_ms=%u tick_ms=%u\n", o.seeds, o.seed0, o.tm.poll_ms, o.tm.tick_ms);
  char json[sbx::kSimJsonSize];
  if (sbx::simToJson(o.sim_base, json, sizeof(json)) > 0) s += fmt("# sim_base=%s\n", json);
  return s;
}

std::string sweepMarkdown(const std::vector<Agg>& aggs, const std::string& title, float err_lim, int seeds) {
  std::string s;
  s += fmt("### %s\n\n", title.c_str());
  s += fmt("dsp: `%s`. Siemeniä %d. Väärä = rpm-virhe > %.0f %% (toteuttaja, ehdotus).\n\n", kDspId, seeds,
           d(err_lim * 100.0f));
  int n_fv = 0, n_fh = 0, n_silent = 0, n_nolock = 0, n_wrong = 0;
  for (const Agg& a : aggs) {
    if (a.fv_seeds > 0) ++n_fv;
    if (a.fh_seeds > 0) ++n_fh;
    if (a.silent_seeds > 0) ++n_silent;
    if (a.lock_mean < 0.5f) ++n_nolock;
    if (a.wrong_seeds > 0) ++n_wrong;
  }
  s += fmt("Soluja %d: väärä tuomio %d, väärä rpm_too_high %d, hiljaa väärä cv %d, rpm väärä jossain "
           "siemenessä %d, lukitusosuus < 50 %% %d.\n\n",
           static_cast<int>(aggs.size()), n_fv, n_fh, n_silent, n_wrong, n_nolock);
  s += "| rpm | xtalk | peak | base | lukitus ka (min) | rpm/tosi | virhe ka | lukitus ms max | "
       "tuomio ka | väärä tuomio | väärä rpm_too_high | hiljaa väärä cv |\n";
  s += "|---:|---:|---:|---:|---|---|---:|---:|---:|---|---|---|\n";
  for (const Agg& a : aggs) {
    const bool fv = a.fv_seeds > 0;
    s += fmt("| %s | %.2f (%.2f) | %s | %.2f %% | %s | %.2f | %s | %d/%d | %d/%d |\n",
             cellName(a.cell).c_str(), d(a.lock_mean), d(a.lock_min), ratioText(a).c_str(),
             d(a.err_mean * 100.0f), lockMsText(a).c_str(), d(a.verdict_mean),
             fv ? fmt("**%d/%d (%.0f %%)**", a.fv_seeds, a.n, d(a.fv_frac * 100.0f)).c_str()
                : fmt("0/%d", a.n).c_str(),
             a.fh_seeds, a.n, a.silent_seeds, a.n);
  }
  s += "\n";
  return s;
}

int cmdSweep(const std::vector<std::string>& args) {
  SweepOpt o;
  for (size_t i = 0; i < args.size(); ++i) {
    const std::string& a = args[i];
    const bool nx = i + 1 < args.size();
    if (!nx) return usage(("puuttuva arvo: " + a).c_str());
    const std::string& v = args[++i];
    if (a == "--rpm" || a == "--xtalk" || a == "--peak" || a == "--base") {
      std::vector<float>& l = a == "--rpm" ? o.rpm : a == "--xtalk" ? o.xtalk : a == "--peak" ? o.peak : o.base;
      if (!parseList(v, l)) return usage(("lista: " + a).c_str());
    } else if (a == "--seeds") {
      if (!parseInt(v, 1, 10000, o.seeds)) return usage("--seeds 1…10000");
    } else if (a == "--seed0") {
      int s0 = 0;
      if (!parseInt(v, 0, 2000000000, s0)) return usage("--seed0");
      o.seed0 = static_cast<uint32_t>(s0);
    } else if (a == "--seconds" || a == "--settle" || a == "--err-lim") {
      float f = 0.0f;
      if (!parseFloat(v, f) || f < 0.0f) return usage(("luku: " + a).c_str());
      (a == "--seconds" ? o.seconds : a == "--settle" ? o.settle : o.err_lim) = f;
    } else if (a == "--poll-ms" || a == "--tick-ms") {
      int t = 0;
      if (!parseInt(v, 1, 1000, t)) return usage("--poll-ms/--tick-ms 1…1000");
      (a == "--poll-ms" ? o.tm.poll_ms : o.tm.tick_ms) = static_cast<uint32_t>(t);
    } else if (a == "--sim") {
      const size_t eq = v.find('=');
      if (eq == std::string::npos) return usage("--sim avain=arvo");
      if (sbx::simSetText(o.sim_base, v.substr(0, eq).c_str(), v.substr(eq + 1).c_str()) !=
          sbx::SimSetResult::Ok) {
        return usage(("--sim: " + v).c_str());
      }
    } else if (a == "--set") {
      const size_t eq = v.find('=');
      if (eq == std::string::npos) return usage("--set avain=arvo");
      if (sbx::configSetText(o.cfg, v.substr(0, eq).c_str(), v.substr(eq + 1).c_str()) != sbx::SetResult::Ok) {
        return usage(("--set: " + v).c_str());
      }
    } else if (a == "--csv") {
      o.csv = v;
    } else if (a == "--md") {
      o.md = v;
    } else {
      return usage(("tuntematon argumentti: " + a).c_str());
    }
  }
  char why[192];
  if (!sbx::configValidate(o.cfg, why, sizeof(why))) {
    std::fprintf(stderr, "dsp_sweep: %s\n", why);
    return 1;
  }
  if (!(o.seconds > o.settle)) return usage("--seconds > --settle");
  std::vector<Row> rows;
  std::string csv = optHeader(o);
  csv += kCsvHeader;
  csv += "\n";
  for (float rpm : o.rpm)
    for (float xt : o.xtalk)
      for (float pk : o.peak)
        for (float b : o.base)
          for (int k = 0; k < o.seeds; ++k) {
            Cell c;
            c.rpm = rpm;
            c.xtalk = xt;
            c.peak = pk;
            c.base = b;
            rows.push_back(runCell(o, c, o.seed0 + static_cast<uint32_t>(k)));
            csv += csvRow(rows.back());
          }
  if (!o.csv.empty() && !writeText(o.csv, csv)) {
    std::fprintf(stderr, "dsp_sweep: ei voi kirjoittaa: %s\n", o.csv.c_str());
    return 1;
  }
  const std::vector<Agg> aggs = aggregate(rows, o.err_lim);
  if (!emit(sweepMarkdown(aggs, "Kartoitus", o.err_lim, o.seeds), o.md)) return 1;
  if (g_mismatch) {
    std::fprintf(stderr, "dsp_sweep: peili-DSP poikkesi Processorista (työkalun virhe)\n");
    return 3;
  }
  return 0;
}

// --- diff --------------------------------------------------------------------

bool loadCsv(const std::string& path, std::vector<Row>& rows, std::string& dsp, float& err_lim) {
  std::FILE* fp = std::fopen(path.c_str(), "rb");
  if (fp == nullptr) return false;
  std::string text;
  char buf[8192];
  for (;;) {
    const size_t n = std::fread(buf, 1, sizeof(buf), fp);
    if (n == 0) break;
    text.append(buf, n);
  }
  std::fclose(fp);
  size_t a = 0;
  bool header = false;
  while (a < text.size()) {
    size_t b = text.find('\n', a);
    if (b == std::string::npos) b = text.size();
    std::string line = text.substr(a, b - a);
    a = b + 1;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.empty()) continue;
    if (line[0] == '#') {
      if (line.compare(0, 6, "# dsp=") == 0) dsp = line.substr(6);
      const size_t e = line.find("err_lim=");
      if (e != std::string::npos) err_lim = std::strtof(line.c_str() + e + 8, nullptr);
      continue;
    }
    if (!header) {
      header = line == kCsvHeader;
      if (!header) return false;
      continue;
    }
    float v[21];
    int k = 0;
    const char* p = line.c_str();
    while (k < 21) {
      char* end = nullptr;
      v[k++] = std::strtof(p, &end);
      if (end == p) return false;
      p = end;
      if (*p == ',') ++p;
    }
    Row w;
    w.cell.rpm = v[0];
    w.cell.xtalk = v[1];
    w.cell.peak = v[2];
    w.cell.base = v[3];
    w.seed = static_cast<uint32_t>(v[4]);
    w.ticks = static_cast<int>(v[5]);
    w.lock_frac = v[6];
    w.ratio_mean = v[7];
    w.ratio_min = v[8];
    w.ratio_max = v[9];
    w.err_mean = v[10];
    w.err_max = v[11];
    w.cv_max = v[12];
    w.lock_ms = static_cast<int>(v[13]);
    w.first_verdict_s = v[14];
    w.verdict_frac = v[15];
    w.false_verdict = v[16];
    w.false_synced = v[17];
    w.false_high = v[18];
    w.silent_cv = v[19];
    w.pulse_frac = v[20];
    rows.push_back(w);
  }
  return header;
}

std::string aggBrief(const Agg& a) {
  return fmt("%.2f | %s | %s | %s | %d | %d", d(a.lock_mean), ratioText(a).c_str(), lockMsText(a).c_str(),
             a.fv_seeds > 0 ? fmt("**%d**", a.fv_seeds).c_str() : "0", a.fh_seeds, a.silent_seeds);
}

int cmdDiff(const std::vector<std::string>& args) {
  std::vector<std::string> files;
  std::string la = "A", lb = "B", md;
  for (size_t i = 0; i < args.size(); ++i) {
    const std::string& a = args[i];
    if (a == "--labels" && i + 1 < args.size()) {
      const std::string& v = args[++i];
      const size_t c = v.find(',');
      if (c == std::string::npos) return usage("--labels A,B");
      la = v.substr(0, c);
      lb = v.substr(c + 1);
    } else if (a == "--md" && i + 1 < args.size()) {
      md = args[++i];
    } else if (a.compare(0, 2, "--") != 0) {
      files.push_back(a);
    } else {
      return usage(("tuntematon argumentti: " + a).c_str());
    }
  }
  if (files.size() != 2) return usage("diff tarvitsee kaksi CSV:tä");
  std::vector<Row> ra, rb;
  std::string da, db;
  float lim_a = kDefaultErrLim, lim_b = kDefaultErrLim;
  if (!loadCsv(files[0], ra, da, lim_a) || !loadCsv(files[1], rb, db, lim_b)) {
    std::fprintf(stderr, "dsp_sweep: CSV:n luku epäonnistui (eri muoto?)\n");
    return 1;
  }
  const std::vector<Agg> aa = aggregate(ra, lim_a);
  const std::vector<Agg> ab = aggregate(rb, lim_b);
  std::string s;
  s += fmt("### Ero: %s vs %s\n\n%s = `%s`, %s = `%s`.\n\n", la.c_str(), lb.c_str(), la.c_str(), da.c_str(),
           lb.c_str(), db.c_str());
  s += fmt("Solu on eri, jos lukitusosuuden keskiarvo eroaa > %.2f, väärän tuomion (VT), väärän "
           "rpm_too_highin (VRH) tai hiljaa väärän cv:n (hcv) siementen määrä eroaa tai rpm-virhe "
           "ylittää rajan vain toisessa (toteuttaja, ehdotus). Kummallekin: lukitusosuus ka | "
           "rpm/tosi | lukitus ms max | VT | VRH | hcv (siemeniä).\n\n",
           d(kDiffLockFrac));
  s += "| rpm | xtalk | peak | base ";
  for (const std::string* l : {&la, &lb}) {
    s += fmt("| %s lukitus | %s rpm/tosi | %s ms | %s VT | %s VRH | %s hcv ", l->c_str(), l->c_str(),
             l->c_str(), l->c_str(), l->c_str(), l->c_str());
  }
  s += "|\n|---:|---:|---:|---:|---:|---|---:|---:|---:|---:|---:|---|---:|---:|---:|---:|\n";
  int n = 0, missing = 0;
  int tot_fh_a = 0, tot_fh_b = 0;
  int tot_fv_a = 0, tot_fv_b = 0, tot_si_a = 0, tot_si_b = 0, nolock_a = 0, nolock_b = 0;
  for (const Agg& x : aa) {
    const Agg* y = nullptr;
    for (const Agg& z : ab) {
      if (cellEq(x.cell, z.cell)) y = &z;
    }
    if (y == nullptr) {
      ++missing;
      continue;
    }
    tot_fv_a += x.fv_seeds > 0;
    tot_fv_b += y->fv_seeds > 0;
    tot_fh_a += x.fh_seeds > 0;
    tot_fh_b += y->fh_seeds > 0;
    tot_si_a += x.silent_seeds > 0;
    tot_si_b += y->silent_seeds > 0;
    nolock_a += x.lock_mean < 0.5f;
    nolock_b += y->lock_mean < 0.5f;
    const bool differ = std::fabs(x.lock_mean - y->lock_mean) > kDiffLockFrac || x.fv_seeds != y->fv_seeds ||
                        x.fh_seeds != y->fh_seeds || x.silent_seeds != y->silent_seeds ||
                        (x.wrong_seeds > 0) != (y->wrong_seeds > 0);
    if (!differ) continue;
    ++n;
    s += fmt("| %s | %s | %s |\n", cellName(x.cell).c_str(), aggBrief(x).c_str(), aggBrief(*y).c_str());
  }
  s += fmt("\nEri soluja %d / %d", n, static_cast<int>(aa.size()));
  if (missing > 0) s += fmt(" (%d solua puuttuu %s:sta)", missing, lb.c_str());
  s += fmt(". Soluja, joissa jokin siemen: VT %s %d / %s %d, VRH %s %d / %s %d, hcv %s %d / %s %d. "
           "Lukitusosuus < 50 %%: %s %d / %s %d.\n",
           la.c_str(), tot_fv_a, lb.c_str(), tot_fv_b, la.c_str(), tot_fh_a, lb.c_str(), tot_fh_b, la.c_str(),
           tot_si_a, lb.c_str(), tot_si_b, la.c_str(), nolock_a, lb.c_str(), nolock_b);
  return emit(s, md) ? 0 : 1;
}

// --- grid --------------------------------------------------------------------
//
// Tiivis merkkiruudukko yhdestä CSV:stä: rivit xtalk x peak, sarakkeet
// base x rpm. Merkki (ensimmäinen pätevä): V = väärä tuomio jossain
// siemenessä, H = väärä rpm_too_high, x = rpm väärä jossain siemenessä,
// - = lukitusosuus < 50 %, ~ = lukitusosuus < 95 %, . = muuten. Rajat 50 % ja
// 95 % ovat toteuttajan ehdotuksia.

char gridMark(const Agg& a) {
  if (a.fv_seeds > 0) return 'V';
  if (a.fh_seeds > 0) return 'H';
  if (a.wrong_seeds > 0) return 'x';
  if (a.lock_mean < 0.5f) return '-';
  if (a.lock_mean < 0.95f) return '~';
  return '.';
}

int cmdGrid(const std::vector<std::string>& args) {
  std::string path, md, title = "Ruudukko";
  for (size_t i = 0; i < args.size(); ++i) {
    if (args[i] == "--md" && i + 1 < args.size()) {
      md = args[++i];
    } else if (args[i] == "--title" && i + 1 < args.size()) {
      title = args[++i];
    } else if (path.empty() && args[i].compare(0, 2, "--") != 0) {
      path = args[i];
    } else {
      return usage(("tuntematon argumentti: " + args[i]).c_str());
    }
  }
  if (path.empty()) return usage("grid tarvitsee CSV:n");
  std::vector<Row> rows;
  std::string dsp;
  float lim = kDefaultErrLim;
  if (!loadCsv(path, rows, dsp, lim)) {
    std::fprintf(stderr, "dsp_sweep: CSV:n luku epäonnistui\n");
    return 1;
  }
  const std::vector<Agg> aggs = aggregate(rows, lim);
  std::vector<float> rpms, xts, pks, bases;
  auto add = [](std::vector<float>& v, float x) {
    for (float y : v) {
      if (std::fabs(x - y) < 0.001f) return;
    }
    v.push_back(x);
  };
  for (const Agg& a : aggs) {
    add(rpms, a.cell.rpm);
    add(xts, a.cell.xtalk);
    add(pks, a.cell.peak);
    add(bases, a.cell.base);
  }
  std::sort(rpms.begin(), rpms.end());
  std::sort(xts.begin(), xts.end());
  std::sort(pks.begin(), pks.end());
  std::sort(bases.begin(), bases.end(), [](float a, float b) { return a > b; });
  std::string s = fmt("### %s\n\ndsp: `%s`. V = väärä tuomio, H = väärä rpm_too_high, x = rpm väärä "
                      "(> %.0f %%) jossain siemenessä, - = lukitusosuus < 50 %%, ~ = < 95 %%, . = kunnossa "
                      "(rajat: toteuttaja, ehdotus).\n\n",
                      title.c_str(), dsp.c_str(), d(lim * 100.0f));
  s += "| xtalk | peak |";
  for (float b : bases) s += fmt(" base %.0f |", d(b));
  s += "\n|---:|---:|";
  for (size_t i = 0; i < bases.size(); ++i) s += "---|";
  s += "\n";
  std::string rpm_head;
  for (float r : rpms) rpm_head += fmt("%s%.0f", rpm_head.empty() ? "" : " ", d(r));
  for (float x : xts) {
    for (float p : pks) {
      s += fmt("| %.2f | %.0f |", d(x), d(p));
      for (float b : bases) {
        std::string m;
        for (float r : rpms) {
          char c = ' ';
          for (const Agg& a : aggs) {
            Cell q;
            q.rpm = r;
            q.xtalk = x;
            q.peak = p;
            q.base = b;
            if (cellEq(a.cell, q)) c = gridMark(a);
          }
          m += c;
        }
        s += " `" + m + "` |";
      }
      s += "\n";
    }
  }
  s += fmt("\nMerkkijonon paikat vasemmalta: rpm %s.\n\n", rpm_head.c_str());
  return emit(s, md) ? 0 : 1;
}

// --- WP-2c-penkki --------------------------------------------------------------
//
// Skenaariot a529cc1:n viestistä ja docs/jatko.md:n "DSP EngineSim-penkissä
// (16 siementä)" -kappaleesta, ohjaus kuten test_integrationin
// test_wp2c_rpm_drop_keeps_pulse, test_wp2c_throttle_blip_tracks_rpm ja
// test_row9_full_throttle_start_locks_within_dsp_spec. Alkuperäistä
// penkkiohjelmaa ei ole repossa, joten tämä on rekonstruktio: siemenet,
// lämmittely ja mittausikkuna on valittu testien mukaan (toteuttaja).

enum class Scen { Drop, Cut, Blip, Start, Idle };

struct ScenDef {
  const char* name;
  Scen kind;
  float a, b;  // Drop/Cut: lähtö-rpm; Blip: huippu-rpm; Start/Idle: rpm, base
};

const ScenDef kWp2c[] = {
    {"rpm-pudotus 3000->850", Scen::Drop, 3000.0f, 0.0f},
    {"rpm-pudotus 2000->850", Scen::Drop, 2000.0f, 0.0f},
    {"rpm-pudotus 1700->850", Scen::Drop, 1700.0f, 0.0f},
    {"kaasun katkaisu 3000/-15->850/-55", Scen::Cut, 3000.0f, 0.0f},
    {"blippaus 850->2000", Scen::Blip, 2000.0f, 0.0f},
    {"blippaus 850->2500", Scen::Blip, 2500.0f, 0.0f},
    {"blippaus 850->3000", Scen::Blip, 3000.0f, 0.0f},
    {"käynnistys 6000 rpm (rivi 9)", Scen::Start, 6000.0f, -8.0f},
    {"käynnistys joutokäynnille 850", Scen::Start, 850.0f, -55.0f},
    {"joutokäynti 600", Scen::Idle, 600.0f, 0.0f},
    {"joutokäynti 850", Scen::Idle, 850.0f, 0.0f},
};

struct ScenResult {
  bool dropped = false;    // has_pulse putosi jollain kanavalla (tick)
  float gap_tick = 0.0f;   // pisin sykliväli, tick-tarkkuus (s), kuten test_integrationin track()
  int gap_ms = 0;          // sama peilistä näytteen tarkkuudella
  float peak_ratio = 0.0f; // näytetty rpm-huippu / tosi huippu (blippaus)
  float recover_s = -1.0f; // muutoksen alusta: viimeinen tick, jolla rpm ei voimassa tai virhe > raja
  float err_end = 0.0f;    // |rpm/tosi - 1| viimeisessä tickissä
  int lock_ms = -1;        // käynnistys: peilin rpm voimassa (ms käynnistyksestä)
  int pulse_ms = -1;       // käynnistys: kaikki kanavat has_pulse (peili)
  float state_s = -1.0f;   // käynnistys: odotettu tila tästä loppuun (s), rivi 9 = rpm_too_high
  float idle_err = 0.0f;   // joutokäynti: |rpm/tosi - 1| keskiarvo, t >= 3 s
  float idle_err_max = 0.0f;
};

// Muutoksen jälkeinen seuranta (tick-tarkkuus kuten track(), lisäksi peilistä).
template <typename Ctl>
ScenResult track(Runner& r, float seconds, float err_lim, Ctl ctl) {
  ScenResult tr;
  uint32_t cyc[kChannels], mcyc[kChannels];
  float last[kChannels];
  uint64_t mlast[kChannels];
  for (int c = 0; c < kChannels; ++c) {
    cyc[c] = r.proc().channel(c).cycles;
    mcyc[c] = r.mirror().channel(c).cycles;
    last[c] = 0.0f;
    mlast[c] = 0;
  }
  const uint64_t n0 = r.n();
  const uint32_t k = static_cast<uint32_t>(seconds * 1000.0f + 0.5f);
  float true_peak = 0.0f, rpm_peak = 0.0f;
  float err = 0.0f;
  for (uint32_t i = 1; i <= k; ++i) {
    ctl(static_cast<int>(i));
    true_peak = std::max(true_peak, r.sim.trueRpm());
    const bool tick = r.step();
    for (int c = 0; c < kChannels; ++c) {
      const uint32_t mc = r.mirror().channel(c).cycles;
      if (mc != mcyc[c]) {
        mcyc[c] = mc;
        const uint64_t at = r.n() - n0;
        tr.gap_ms = std::max(tr.gap_ms, static_cast<int>(at - mlast[c]));
        mlast[c] = at;
      }
    }
    if (!tick) continue;
    const float t = static_cast<float>(r.n() - n0) / 1000.0f;
    for (int c = 0; c < kChannels; ++c) {
      const sbx::ChannelState& s = r.proc().channel(c);
      if (!s.has_pulse) tr.dropped = true;
      if (s.cycles != cyc[c]) {
        cyc[c] = s.cycles;
        tr.gap_tick = std::max(tr.gap_tick, t - last[c]);
        last[c] = t;
      }
    }
    const RpmEstimate e = r.proc().rpm();
    rpm_peak = std::max(rpm_peak, e.rpm);
    const float truth = r.sim.trueRpm();
    err = e.valid && truth > 0.0f ? std::fabs(e.rpm / truth - 1.0f) : 1.0f;
    if (err > err_lim) tr.recover_s = t;
  }
  tr.err_end = err;
  tr.peak_ratio = true_peak > 0.0f ? rpm_peak / true_peak : 0.0f;
  return tr;
}

ScenResult runScenario(const ScenDef& sd, uint32_t seed, float err_lim) {
  const Timing bench{1, 50};
  Config cfg;
  SimParams s;
  s.seed = seed;
  ScenResult res;
  switch (sd.kind) {
    case Scen::Drop:
    case Scen::Cut: {
      s.rpm = sd.a;
      if (sd.kind == Scen::Cut) {
        s.base_kpa = -15.0f;
        s.depth_kpa = 12.0f;
      }
      Runner r(cfg, s, nullptr, bench);
      for (int i = 0; i < 3000; ++i) r.step();
      SimParams p = r.sim.params();
      p.rpm = 850.0f;
      if (sd.kind == Scen::Cut) {
        p.base_kpa = -55.0f;
        p.depth_kpa = 20.0f;
      }
      r.set(p, true);
      res = track(r, 3.0f, err_lim, [](int) {});
      if (r.mismatch()) g_mismatch = true;
      break;
    }
    case Scen::Blip: {
      Runner r(cfg, s, nullptr, bench);
      for (int i = 0; i < 4000; ++i) r.step();
      const float top = sd.a;
      res = track(r, 3.0f, err_lim, [&](int t) {
        if (t % 10 != 0 || t > 1310) return;
        float u = t <= 300 ? static_cast<float>(t) / 300.0f
                           : (t <= 600 ? 1.0f : 1.0f - static_cast<float>(t - 600) / 700.0f);
        if (u < 0.0f) u = 0.0f;
        SimParams p = r.sim.params();
        p.rpm = 850.0f + (top - 850.0f) * u;
        p.base_kpa = -55.0f + 30.0f * u;
        p.depth_kpa = 20.0f - 8.0f * u;
        r.set(p, true);
      });
      if (r.mismatch()) g_mismatch = true;
      break;
    }
    case Scen::Start: {
      s.rpm = sd.a;
      s.base_kpa = sd.b;
      if (sd.a > 3000.0f) s.depth_kpa = 6.0f;  // rivi 9: täysi kaasu, pieni pulssi
      SimParams off = s;
      off.engine_on = false;
      Runner r(cfg, off, nullptr, bench);
      for (int i = 0; i < 4000; ++i) r.step();  // rivi 1: automaattinen nollaus
      r.set(s);
      const SyncState want = sd.a > cfg.status.sync_rpm_max ? SyncState::RpmTooHigh : SyncState::Synced;
      const uint64_t n0 = r.n();
      bool in_want = false;
      for (int i = 0; i < 8000; ++i) {
        const bool tick = r.step();
        const int at = static_cast<int>(r.n() - n0);
        if (res.lock_ms < 0 && r.mirror().rpm().valid) res.lock_ms = at;
        bool all = true;
        for (int c = 0; c < kChannels; ++c) all = all && r.mirror().channel(c).has_pulse;
        if (res.pulse_ms < 0 && all) res.pulse_ms = at;
        if (!tick) continue;
        if (r.proc().status().state == want) {
          if (!in_want) res.state_s = static_cast<float>(at) / 1000.0f;
          in_want = true;
        } else {
          in_want = false;
          res.state_s = -1.0f;
        }
      }
      if (!r.proc().calibration().zero_valid) res.state_s = -2.0f;  // nollaus ei onnistunut
      if (r.mismatch()) g_mismatch = true;
      break;
    }
    case Scen::Idle: {
      s.rpm = sd.a;
      Runner r(cfg, s, nullptr, bench);
      double sum = 0.0;
      int n = 0;
      for (int i = 0; i < 10000; ++i) {
        if (!r.step() || r.now() < 3.0f) continue;
        const RpmEstimate e = r.proc().rpm();
        const float err = e.valid ? std::fabs(e.rpm / r.sim.trueRpm() - 1.0f) : 1.0f;
        sum += d(err);
        ++n;
        res.idle_err_max = std::max(res.idle_err_max, err);
      }
      res.idle_err = n > 0 ? static_cast<float>(sum / n) : 1.0f;
      if (r.mismatch()) g_mismatch = true;
      break;
    }
  }
  return res;
}

int parseSeedsArgs(const std::vector<std::string>& args, int& seeds, int* plateau, std::string& csv,
                   std::string& md) {
  for (size_t i = 0; i < args.size(); ++i) {
    const std::string& a = args[i];
    if (i + 1 >= args.size()) return usage(("puuttuva arvo: " + a).c_str());
    const std::string& v = args[++i];
    if (a == "--seeds") {
      if (!parseInt(v, 1, 10000, seeds)) return usage("--seeds 1…10000");
    } else if (a == "--plateau-seeds" && plateau != nullptr) {
      if (!parseInt(v, 1, 10000, *plateau)) return usage("--plateau-seeds 1…10000");
    } else if (a == "--csv") {
      csv = v;
    } else if (a == "--md") {
      md = v;
    } else {
      return usage(("tuntematon argumentti: " + a).c_str());
    }
  }
  return 0;
}

std::string pct(float v) { return fmt("%.3f %%", d(v * 100.0f)); }

int cmdWp2c(const std::vector<std::string>& args) {
  int seeds = 16;
  std::string csv_path, md_path;
  if (const int u = parseSeedsArgs(args, seeds, nullptr, csv_path, md_path)) return u;
  const float lim = kDefaultErrLim;
  std::string csv = fmt("# dsp=%s\n# wp2c seeds=%d err_lim=%.4f (toteuttaja, ehdotus) timing=bench(1,50)\n",
                        kDspId, seeds, d(lim));
  csv += "scenario,seed,dropped,gap_tick_s,gap_ms,peak_ratio,recover_s,err_end,lock_ms,pulse_ms,state_s,"
         "idle_err,idle_err_max\n";
  std::string md = fmt("### WP-2c-penkki\n\ndsp: `%s`. Siemeniä %d, ajoitus kuten test_integrationin Bench "
                       "(tick joka 50. näyte). Toipuminen = muutoksen alusta viimeinen tick, jolla rpm ei "
                       "voimassa tai virhe > %.0f %% (toteuttaja, ehdotus).\n\n",
                       kDspId, seeds, d(lim * 100.0f));
  md += "| skenaario | has_pulse putosi | sykliväli tick max (s) | sykliväli ms max | rpm-huippu / tosi min | "
        "toipuminen max (s) | lukitus ms (mediaani / max) | kaikki pulssivat ms max | tila (s) max | "
        "rpm-virhe ka (max) |\n";
  md += "|---|---:|---:|---:|---:|---:|---|---:|---:|---|\n";
  for (const ScenDef& sd : kWp2c) {
    std::vector<ScenResult> rs;
    for (int k = 0; k < seeds; ++k) {
      rs.push_back(runScenario(sd, static_cast<uint32_t>(k + 1), lim));
      const ScenResult& x = rs.back();
      csv += fmt("%s,%d,%d,%.3f,%d,%.4f,%.3f,%.5f,%d,%d,%.3f,%.5f,%.5f\n", sd.name, k + 1, x.dropped ? 1 : 0,
                 d(x.gap_tick), x.gap_ms, d(x.peak_ratio), d(x.recover_s), d(x.err_end), x.lock_ms, x.pulse_ms,
                 d(x.state_s), d(x.idle_err), d(x.idle_err_max));
    }
    int dropped = 0, gap_ms = 0, lock_max = -1, pulse_max = -1;
    bool lock_all = true, pulse_all = true, state_all = true;
    float gap_tick = 0.0f, peak_min = 1e9f, rec_max = -1.0f, state_max = -1.0f, ie = 0.0f, ie_max = 0.0f;
    std::vector<int> locks;
    for (const ScenResult& x : rs) {
      dropped += x.dropped ? 1 : 0;
      gap_tick = std::max(gap_tick, x.gap_tick);
      gap_ms = std::max(gap_ms, x.gap_ms);
      peak_min = std::min(peak_min, x.peak_ratio);
      rec_max = std::max(rec_max, x.recover_s);
      if (x.lock_ms < 0) lock_all = false;
      if (x.pulse_ms < 0) pulse_all = false;
      if (x.state_s < 0.0f) state_all = false;
      lock_max = std::max(lock_max, x.lock_ms);
      pulse_max = std::max(pulse_max, x.pulse_ms);
      state_max = std::max(state_max, x.state_s);
      locks.push_back(x.lock_ms);
      ie += x.idle_err / static_cast<float>(seeds);
      ie_max = std::max(ie_max, x.idle_err_max);
    }
    std::sort(locks.begin(), locks.end());
    const bool tr = sd.kind == Scen::Drop || sd.kind == Scen::Cut || sd.kind == Scen::Blip;
    const bool st = sd.kind == Scen::Start;
    md += fmt("| %s | %s | %s | %s | %s | %s | %s | %s | %s | %s |\n", sd.name,
              tr ? fmt("%d/%d", dropped, seeds).c_str() : "–", tr ? fmt("%.2f", d(gap_tick)).c_str() : "–",
              tr ? fmt("%d", gap_ms).c_str() : "–",
              sd.kind == Scen::Blip ? fmt("%.2f", d(peak_min)).c_str() : "–",
              tr ? (rec_max < 0.0f ? "0" : fmt("%.2f", d(rec_max)).c_str()) : "–",
              st ? (lock_all ? fmt("%d / %d", locks[locks.size() / 2], lock_max).c_str() : "ei kaikilla")
                 : "–",
              st ? (pulse_all ? fmt("%d", pulse_max).c_str() : "ei kaikilla") : "–",
              st ? (state_all ? fmt("%.2f", d(state_max)).c_str() : "ei kaikilla") : "–",
              sd.kind == Scen::Idle ? (pct(ie) + " (" + pct(ie_max) + ")").c_str() : "–");
  }
  md += "\nTila: käynnistyksessä odotettu tila (6000 rpm: rpm_too_high, 850: synced) yhtäjaksoisesti "
        "loppuun asti (8 s), s käynnistyksestä; sisältää D12:n vakausodotuksen (stable_hold_s 3 s).\n\n";
  if (!csv_path.empty() && !writeText(csv_path, csv)) return 1;
  if (!emit(md, md_path)) return 1;
  if (g_mismatch) {
    std::fprintf(stderr, "dsp_sweep: peili-DSP poikkesi Processorista (työkalun virhe)\n");
    return 3;
  }
  return 0;
}

// --- S2-penkki -----------------------------------------------------------------
//
// 0c2aeca:n viesti: tools/replay-polku (poll 4 / tick 50, otsakkeen
// kalibrointi zero_valid = 1), 8 s, ikkuna t >= 3 s, ehto cv < unstable_cv.
// "Lukitus" siemenelle = jokaisessa ikkunan tickissä rpm voimassa ja
// cv <= unstable_cv (toteuttaja: viestissä ei kerrota, vaaditaanko jokainen
// tick; tiukempi luenta valittu). Ruudukko 600-1200 rpm 100 rpm:n välein x
// peak 0-60 10 kPa:n välein x base -30 / -55 (toteuttaja: viesti kertoo vain
// välit ja että base -30 ja -55 olivat mukana).

struct S2Run {
  bool ok = false;
  float cv_max = 0.0f;
  float ratio_min = 0.0f, ratio_max = 0.0f;
};

S2Run runS2(float rpm, float peak, float base, uint32_t seed) {
  SweepOpt o;
  o.seconds = 8.0f;
  o.settle = 3.0f;
  Cell c;
  c.rpm = rpm;
  c.peak = peak;
  c.base = base;
  const Row w = runCell(o, c, seed);
  S2Run r;
  r.ok = w.lock_frac >= 1.0f && w.cv_max <= o.cfg.status.unstable_cv;
  r.cv_max = w.cv_max;
  r.ratio_min = w.ratio_min;
  r.ratio_max = w.ratio_max;
  return r;
}

int cmdS2(const std::vector<std::string>& args) {
  int seeds = 16, plateau = 8;
  std::string csv_path, md_path;
  if (const int u = parseSeedsArgs(args, seeds, &plateau, csv_path, md_path)) return u;
  std::string csv = fmt("# dsp=%s\n# s2 seeds=%d plateau_seeds=%d timing=replay(4,50) window_s=3 seconds=8\n",
                        kDspId, seeds, plateau);
  csv += "case,rpm,peak,base,seed,ok,cv_max,ratio_min,ratio_max\n";
  std::string md = fmt("### S2-penkki\n\ndsp: `%s`. Ajoitus kuten tools/replay (poll 4 ms, tick 50 ms), 8 s, "
                       "ikkuna t >= 3 s. Lukitus = jokaisessa ikkunan tickissä rpm voimassa ja cv <= "
                       "unstable_cv (toteuttaja).\n\n",
                       kDspId);
  // (a) tasanne: base -30, peak 40, 900 rpm.
  int ok = 0;
  float cmin = 1e9f, cmax = 0.0f;
  for (int k = 1; k <= plateau; ++k) {
    const S2Run r = runS2(900.0f, 40.0f, -30.0f, static_cast<uint32_t>(k));
    ok += r.ok ? 1 : 0;
    cmin = std::min(cmin, r.cv_max);
    cmax = std::max(cmax, r.cv_max);
    csv += fmt("plateau,900,40,-30,%d,%d,%.4f,%.4f,%.4f\n", k, r.ok ? 1 : 0, d(r.cv_max), d(r.ratio_min),
               d(r.ratio_max));
  }
  md += fmt("Tasanne (base −30, peak 40, 900 rpm): lukitus %d/%d, cv max %.1f–%.1f %%.\n\n", ok, plateau,
            d(cmin * 100.0f), d(cmax * 100.0f));
  // (b) joutokäyntiruudukko.
  md += fmt("Joutokäynti 600–1200 rpm × peak 0–60 × base −30/−55, %d siementä. Solut alle %d/%d:\n\n", seeds,
            seeds, seeds);
  md += "| base | rpm | peak | lukitus | cv max (pahin) |\n|---:|---:|---:|---:|---:|\n";
  int cells = 0, bad = 0;
  for (float base : {-30.0f, -55.0f}) {
    for (float rpm = 600.0f; rpm <= 1200.5f; rpm += 100.0f) {
      for (float peak = 0.0f; peak <= 60.5f; peak += 10.0f) {
        int n_ok = 0;
        float cvw = 0.0f;
        for (int k = 1; k <= seeds; ++k) {
          const S2Run r = runS2(rpm, peak, base, static_cast<uint32_t>(k));
          n_ok += r.ok ? 1 : 0;
          cvw = std::max(cvw, r.cv_max);
          csv += fmt("idle,%.0f,%.0f,%.0f,%d,%d,%.4f,%.4f,%.4f\n", d(rpm), d(peak), d(base), k, r.ok ? 1 : 0,
                     d(r.cv_max), d(r.ratio_min), d(r.ratio_max));
        }
        ++cells;
        if (n_ok < seeds) {
          ++bad;
          md += fmt("| %.0f | %.0f | %.0f | %d/%d | %.1f %% |\n", d(base), d(rpm), d(peak), n_ok, seeds,
                    d(cvw * 100.0f));
        }
      }
    }
  }
  md += fmt("\nAlle %d/%d: %d / %d solua.\n\n", seeds, seeds, bad, cells);
  if (!csv_path.empty() && !writeText(csv_path, csv)) return 1;
  if (!emit(md, md_path)) return 1;
  if (g_mismatch) {
    std::fprintf(stderr, "dsp_sweep: peili-DSP poikkesi Processorista (työkalun virhe)\n");
    return 3;
  }
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 2) return usage(nullptr);
  const std::string cmd = argv[1];
  if (cmd == "-h" || cmd == "--help") {
    usage(nullptr);
    return 0;
  }
  std::vector<std::string> args(argv + 2, argv + argc);
  if (cmd == "sweep") return cmdSweep(args);
  if (cmd == "wp2c") return cmdWp2c(args);
  if (cmd == "s2") return cmdS2(args);
  if (cmd == "diff") return cmdDiff(args);
  if (cmd == "grid") return cmdGrid(args);
  return usage(("tuntematon alikomento: " + cmd).c_str());
}
