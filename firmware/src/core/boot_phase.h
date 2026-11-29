#pragma once
// Suckboxx core - käynnistyksen raja diagnostiikan laskureille (S14, R13 L5).
//
// Liima (src/hal/) jakaa näytteenoton häiriöt kahteen osaan: setupin aikana
// syntyneet (käynnistysosuus, *_boot) ja procBootDone()n jälkeen syntyneet
// (ajonaikaiset). Sampler käy jo, kun käsittelytaski, Wi-Fi ja web vasta
// alustetaan (main.cpp), joten ensimmäisten jaksojen häiriöt eivät kerro
// ajonaikaisesta ajoituksesta (docs/firmware.md §4.9).
//
// Raja on yksi esp_timer-kellon aikaleima (alin 32 bittiä, sama kuin
// SampleMsg::t_us). loopTask asettaa sen kerran (BootMark::set), ja jokainen
// laskureita kirjoittava taski luokittelee omat havaintonsa omalla
// BootPhase-salvallaan.
//
// Luokittelu tehdään havainnon aikaleiman mukaan:
//  - myöhästyminen ja jonon pudotus: näytteen herätyshetki t0
//  - ohitus: herätyshetki, jolla jälkeen jääminen havaitaan
//  - seq-aukko: aukon jälkeisen näytteen t_us.
// Rajan ylittävä tapahtuma (alkoi ennen rajaa, havaittiin sen jälkeen) lasketaan
// siis ajonaikaiseksi: ajonaikainen laskuri ei koskaan piilota häiriötä
// käynnistysosuuteen. (Valinta on toteuttajan, S14; ks. raportin kysymykset.)
//
// Ei Arduino- eikä FreeRTOS-riippuvuuksia: testataan PC:llä (test_boot_phase).

#include <atomic>
#include <cstdint>

namespace sbx {

// Kerran asetettava raja. Yksi kirjoittaja (loopTask), monta lukijaa (sampler-
// ja käsittelytaski, molemmat ytimellä 1). Aika kirjoitetaan ennen lippua
// (release) ja luetaan lipun jälkeen (acquire), joten lukija, joka näkee lipun,
// näkee myös ajan. Aika kirjoitetaan vain kerran, joten datakilpaa ei synny.
// Alustus on vakio (constexpr-konstruktorit), ei globaalia konstruktoria.
class BootMark {
 public:
  // Toinen ja myöhemmät kutsut eivät muuta rajaa.
  void set(uint32_t t_us) {
    if (done_.load(std::memory_order_relaxed)) return;  // vain sama kirjoittaja
    t_us_ = t_us;
    done_.store(true, std::memory_order_release);
  }

  // Tosi ja raja ulos, jos raja on asetettu.
  bool get(uint32_t& t_us) const {
    if (!done_.load(std::memory_order_acquire)) return false;
    t_us = t_us_;
    return true;
  }

 private:
  uint32_t t_us_ = 0;
  std::atomic<bool> done_{false};
};

// Yhden taskin salpa: tosi, kunnes ensimmäinen rajalla tai sen jälkeen otettu
// havainto tulee, sen jälkeen aina epätosi. Taskin havaintojen aikaleimat
// kasvavat (FIFO-jono, herätykset järjestyksessä), joten salpa on oikein.
// Se pitää myös 32-bittisen vertailun kiertoturvallisena: kello kiertää
// 71 min:ssa, ja etumerkillinen ero on luotettava vain ±35 min rajasta, mutta
// vertailu tehdään vain hetken rajan ympärillä.
class BootPhase {
 public:
  bool booting(const BootMark& mark, uint32_t t_us) {
    if (!booting_) return false;
    uint32_t boundary_us = 0;
    if (mark.get(boundary_us) && static_cast<int32_t>(t_us - boundary_us) >= 0) booting_ = false;
    return booting_;
  }

 private:
  bool booting_ = true;
};

}  // namespace sbx
