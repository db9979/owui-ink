# bt_audio

Mikrofon und Lautsprecher des Metalio E-Ink4 Plus. Beide hängen am Bluetooth-Audio-Chip; das ESP ist dort I2S-Slave.

- Steuerung über UART1 (TX GPIO39, RX GPIO38, 115200): `AT+RX=2`, dann `AT+MODE=1` und auf `SET MODE 1` warten.
- I2S: BCLK 42, WS 43, DOUT 44, DIN 45, 16 kHz, 32 bit stereo; links das Mikrofon, rechts das Rücksignal.
- Verstärker über `plus_hal::SetAudioAmplifier` (vom Aufrufer als `set_pa` übergeben).

Abgeleitet aus `main/boards/common/audio/bluetooth/` (bluetooth_audio.cc, bt_audio_codec.cc) des Hersteller-Repos
https://github.com/CloudZao/Metalio-E-INK4-Plus, Stand 6ef40d7c06bffb79fd2571eb8b856accc6781ba4, MIT (siehe LICENSE).
Für OWUI Ink neu geschrieben: ohne Board-, Settings- und Power-Policy-Abhängigkeiten, ohne Gerätenamen-Befehle,
eine Hintergrund-Task für den Start, Lesen/Schreiben als einfache Funktionen.
