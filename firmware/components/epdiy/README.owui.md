# Herkunft (epdiy)

Übernommen aus [CloudZao/Metalio-E-INK4-Plus](https://github.com/CloudZao/Metalio-E-INK4-Plus), Commit `6ef40d7c06bffb79fd2571eb8b856accc6781ba4`,
Pfad `tools/firmware-pocket-skill/metalio-plus-firmware/skills/firmware-build/assets/plus-app-base/components/epdiy`.
Lizenzen: siehe die Lizenzdateien in diesem Ordner und `docs/lizenzen.md`.

Änderungen für OWUI Ink:
- `output_lcd/lcd_driver.c`: `lcd_ll_select_clk_src` und `lcd_ll_set_group_clock_coeff` bekommen auf dem ESP32-S31
  die Gruppen-ID 0 statt des Registerzeigers (Schnittstelle von ESP-IDF 6.1). Markiert mit „OWUI Ink“.
- `metalio_touch.c/.h`: `metalio_touch_set_idle_poll_ms` – die Ausweich-Abfrage ohne Finger (sonst alle 20 ms) lässt
  sich im Standby verlängern, damit der Chip zwischen den Abfragen schlafen kann. Markiert mit „OWUI Ink“.
