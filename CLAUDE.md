# Predaja projekta (stanje 4. 12. 2026)

Uporabnik piše slovensko, odgovarjaj v slovenščini.

## Naročilo
Firmware za ESP32-S3 3.49" touch LCD: ura, budilka, koledar z vnosi dejavnosti in nastavljivimi
obvestili, internetni radio in Spotify Connect; vse se nastavlja prek brskalnika.

## Odločitve uporabnika
- Plošča: Waveshare ESP32-S3-Touch-LCD-3.49 **V2 (Rev1.1)**
- Spotify: pravi Connect na napravi (cspot), ne le daljinec

## Stanje
- Napisano: `main/` (jedro, zvok, radio, Spotify, zaslon, splet, Wi-Fi), gradbene datoteke, README.
- Preverjeno: `./tests/run.sh` (logika in API), glavni postopki spletnega vmesnika v brskalniku z lažno napravo,
  zasloni v simulatorju na računalniku (simulator ni del paketa).
- **Ni preverjeno:** prevajanje z ESP-IDF 5.5, GitHub Actions, delovanje na napravi.

## Naslednji koraki
1. Prevedi (`idf.py set-target esp32s3 && idf.py build` ali GitHub Actions) in popravi napake.
2. Naloži na napravo; preveri zaslon, dotik, tipke, zvok, RTC, Wi-Fi in spletni vmesnik.
3. Preizkusi budilke in opomnike, radio (MP3, AAC), Spotify (prijava, predvajanje, preklop z radiem), OTA.

## Opombe
- `main/core` naj ostane brez odvisnosti od ESP-IDF, da ga je mogoče testirati na računalniku.
- JSON je nlohmann iz `cspot/cspot/bell/external`; IDF komponenta `json` (cJSON) bi povzročila podvojene simbole z bell.
- `cspot/` je kopija iz https://github.com/sharkzor/spotifyesp (GPLv3), tam je delujoč referenčni projekt.
- Nožice in inicializacija po https://github.com/waveshareteam/ESP32-S3-Touch-LCD-3.49-V2
- Pisave generira `tools/genfont.py`.
