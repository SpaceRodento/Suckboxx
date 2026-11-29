// BootMark + BootPhase (core/boot_phase.h, S14).
//
// Liima jakaa myöhästymiset, seq-aukot, jonon pudotukset ja ohitukset
// käynnistysosuuteen ja ajonaikaiseen osuuteen tämän salvan avulla
// (hal/proc_task.cpp, hal/sampler.cpp). Laskureiden kytkentää ei voi ajaa
// PC:llä; se tarkistetaan laitetestissä (docs/jatko.md, Laitetesti 1 kohta 1).
//
// Päättäjät (Y9):
//  - docs/firmware.md §4.9 ja WP-13: setupin aikana syntyneet erikseen, raja
//    procBootDone(), rajalla otettu näyte on ajonaikainen (>= 0)
//  - R13 §3 (docs/katselmukset/2026-10-31-wp13-hal-kirjastot.md): salpa tekee
//    kellon kiertymisestä merkityksettömän; L8: ennen lipun näkymistä käsitelty
//    rajan jälkeinen näyte menee käynnistysosuuteen (hyväksytty, ei korjausta)
//  - toteuttaja (S14): rajan ylittävä tapahtuma luokitellaan havaintohetken
//    mukaan, eli ajonaikaiseksi.

#include <unity.h>

#include <cstdint>

#include "core/boot_phase.h"

using sbx::BootMark;
using sbx::BootPhase;

void setUp() {}
void tearDown() {}

// firmware.md §4.9: ennen procBootDone()a kaikki on käynnistystä.
void test_before_mark_everything_is_boot() {
  BootMark mark;
  BootPhase ph;
  uint32_t b = 123;
  TEST_ASSERT_FALSE(mark.get(b));
  TEST_ASSERT_EQUAL_UINT32(123u, b);  // get ei koske ulostuloon ilman rajaa
  for (uint32_t t = 0; t < 10000000u; t += 997u) TEST_ASSERT_TRUE(ph.booting(mark, t));
}

// WP-13 (proc_task.cpp: ero >= 0): rajalla otettu on ajonaikainen, mikrosekuntia
// ennen otettu käynnistystä.
void test_boundary_sample_is_runtime() {
  BootMark mark;
  mark.set(5000000u);
  BootPhase ph;
  TEST_ASSERT_TRUE(ph.booting(mark, 4999999u));
  TEST_ASSERT_FALSE(ph.booting(mark, 5000000u));
}

// WP-13 (procBootDone palaa heti toisella kutsulla): raja ei siirry.
void test_second_set_is_ignored() {
  BootMark mark;
  mark.set(1000u);
  mark.set(9000u);
  uint32_t b = 0;
  TEST_ASSERT_TRUE(mark.get(b));
  TEST_ASSERT_EQUAL_UINT32(1000u, b);
}

// R13 §3: kerran ajonaikainen, aina ajonaikainen. Ilman salpaa näyte 36 min
// rajan jälkeen näyttäisi etumerkillisessä vertailussa olevan ennen rajaa.
void test_latch_survives_clock_wrap() {
  BootMark mark;
  mark.set(1000u);
  BootPhase ph;
  TEST_ASSERT_FALSE(ph.booting(mark, 2000u));
  const uint32_t t36min = 1000u + 0x80000000u + 1000u;  // > 2^31 µs rajan jälkeen
  TEST_ASSERT_TRUE(static_cast<int32_t>(t36min - 1000u) < 0);  // esiehto: vertailu kääntyisi
  TEST_ASSERT_FALSE(ph.booting(mark, t36min));
  TEST_ASSERT_FALSE(ph.booting(mark, 0u));
}

// R13 §3: raja juuri ennen 32-bittisen kellon kiertoa, näyte kierron jälkeen.
void test_boundary_just_before_wrap() {
  BootMark mark;
  mark.set(0xFFFFFF00u);
  BootPhase ph;
  TEST_ASSERT_TRUE(ph.booting(mark, 0xFFFFFE00u));
  TEST_ASSERT_FALSE(ph.booting(mark, 0x00000010u));
}

// R13 L8: jos käsittelytaski käsittelee rajan jälkeisen näytteen ennen kuin
// lippu on asetettu, näyte menee käynnistysosuuteen. Kun lippu näkyy, seuraava
// näyte vaihtaa osuuden.
void test_sample_before_flag_visible_counts_as_boot() {
  BootMark mark;
  BootPhase ph;
  TEST_ASSERT_TRUE(ph.booting(mark, 3000010u));  // t >= tuleva raja, lippu ei vielä näy
  mark.set(3000000u);
  TEST_ASSERT_FALSE(ph.booting(mark, 3001000u));
}

// Kaksi taskia (sampler ja käsittelytaski) lukevat samaa rajaa omilla
// salvoillaan: samat aikaleimat luokittuvat samoin.
void test_two_tasks_agree() {
  BootMark mark;
  mark.set(7000u);
  BootPhase sampler;
  BootPhase proc;
  for (uint32_t t = 0; t < 20000u; t += 250u) {
    TEST_ASSERT_EQUAL(sampler.booting(mark, t), proc.booting(mark, t));
  }
}

// Laskureiden jako pienoismallina: kukin tapahtuma luokitellaan havainto-
// hetkensä mukaan. Raja 3 s. Toteuttaja (S14): 2,9 s:sta alkanut ja 3,1 s:ssa
// havaittu ohitus on ajonaikainen, jotta ajonaikainen laskuri ei piilota sitä.
void test_counters_split_by_observation_time() {
  struct Event {
    uint32_t t_us;  // havaintohetki
    uint32_t n;     // ohitettujen jaksojen määrä
  };
  const Event events[] = {
      {500000u, 1u},   // ensimmäinen hidas luku
      {1200000u, 7u},  // Wi-Fin PHY-kalibrointi pysäytti ytimen
      {3100000u, 200u},  // alkoi 2,9 s, havaittu rajan jälkeen
      {9000000u, 2u},  // ajonaikainen (esim. NVS-tallennus)
  };
  BootMark mark;
  BootPhase ph;
  uint32_t boot = 0;
  uint32_t run = 0;
  for (const Event& e : events) {
    if (e.t_us >= 3000000u) mark.set(3000000u);  // loopTask asettaa rajan 3 s:ssa
    if (ph.booting(mark, e.t_us)) {
      boot += e.n;
    } else {
      run += e.n;
    }
  }
  TEST_ASSERT_EQUAL_UINT32(8u, boot);
  TEST_ASSERT_EQUAL_UINT32(202u, run);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_before_mark_everything_is_boot);
  RUN_TEST(test_boundary_sample_is_runtime);
  RUN_TEST(test_second_set_is_ignored);
  RUN_TEST(test_latch_survives_clock_wrap);
  RUN_TEST(test_boundary_just_before_wrap);
  RUN_TEST(test_sample_before_flag_visible_counts_as_boot);
  RUN_TEST(test_two_tasks_agree);
  RUN_TEST(test_counters_split_by_observation_time);
  return UNITY_END();
}
