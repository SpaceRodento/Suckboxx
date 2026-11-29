# Suckboxx – projektin säännöt Claude-sessioille

## Master pidetään tuoreena (omistajan päätös 29.11.2026)

Master on se, mikä flashataan laitteeseen ja kytketään moottoriin. Siksi sen on oltava
aina viimeisin vihreä tila, eikä valmista työtä kerätä `dev/integraatio`on odottamaan.

- **Päiväsessio vie työn masteriin heti, kysymättä:** kun paketti tai paketti-erä on
  yhdistetty `dev/integraatio`on ja portit ovat vihreät, avaa PR `dev/integraatio` →
  `master` ja yhdistä se samassa sessiossa (merge-commit, kuvaus `--body-file`lla).
- **Portit ennen PR:ää:** ASan/UBSan WSL:ssä (`tools/run_native_tests.sh`), kaikki goldenit
  `--expect`, `python -m unittest discover -s tools -p "test_*.py"`,
  `tools/check_mock_parity.py`, `tools/check_core_gcc84.sh`, `pio run -e esp32dev_adc`
  (jos `firmware/src` muuttui) ja CI vihreä `dev/integraatio`n viimeisimmälle commitille.
- **Laitetesti ei ole ehto.** Avoimet omistajan kysymykset eivät estä yhdistämistä, kun
  käytös on turvallisella puolella (ei väärää vihreää) ja kysymys on kirjattu
  `docs/jatko.md`:hen ja PR:n kuvaukseen.
- **Ei masteriin:** tunnettu punainen välitila, kaatuva portti, tai muutos, joka voi antaa
  väärän vihreän tuomion ilman omistajan päätöstä. Kerro silloin syy omistajalle.
- **Yöajo ei muutu:** yöajo ei pushaa `dev/integraatio`on eikä masteriin
  (`docs/yoajo/PROMPTI.md` Y11). Seuraava päiväsessio yhdistää yön PR:t ja vie ne masteriin
  tämän säännön mukaan.
- **PR:n kuvaukseen** kuuluu aina kohta "Laitetestissä huomioitavaa": mikä muuttui laitteen
  käytöksessä tai rajapinnassa (`/api/*`, sarjaloki, tilat).
