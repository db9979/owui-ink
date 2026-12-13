# Monocypher 4.0.2 (eingebunden für OWUI Ink)

Quelle: https://github.com/LoupVaillant/Monocypher, Tag `4.0.2`, unverändert.
Lizenz: BSD-2-Clause oder CC0 (siehe `LICENCE.md`).

Genutzt wird nur `crypto_ed25519_check` (RFC 8032, mit SHA-512 aus `monocypher-ed25519.c`), um die
Signatur von Firmware-Updates zu prüfen (`core/src/firmware_update.cc`).
