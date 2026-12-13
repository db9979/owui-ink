# Herkunft (plus_hal)

Übernommen aus [CloudZao/Metalio-E-INK4-Plus](https://github.com/CloudZao/Metalio-E-INK4-Plus), Commit `6ef40d7c06bffb79fd2571eb8b856accc6781ba4`,
Pfad `tools/firmware-pocket-skill/metalio-plus-firmware/skills/firmware-build/assets/plus-app-base/components/plus_hal`.
Lizenzen: siehe die Lizenzdateien in diesem Ordner und `docs/lizenzen.md`.

Änderungen für OWUI Ink:
- Eigenes `CMakeLists.txt` (Wake-Marke `0x4f574931` = „OWI1“, nur Ladegerät-Initialisierung).
- `assets/app_lockscreen.bin`, `assets/app_deep_sleep.bin` und `generated/app_assets.h` neu erzeugt mit
  `tools/posters/make_posters.py` (eigene DE/EN-Bilder statt der Herstellerbilder).
- `LICENSE` aus dem Wurzelverzeichnis des Hersteller-Repos (MIT) hinzugefügt.
