# Ura Radio

Firmware za **Waveshare ESP32-S3-Touch-LCD-3.49 V2 (Rev1.1)**, 640 × 172 ležeče:
ura, budilke, koledar z dejavnostmi in obvestili, internetni radio in Spotify Connect.
Vse se nastavlja v brskalniku.

> **Stanje:** logika (urnik, koledar, shramba, API, branje radijskega toka) je preizkušena s testi
> na računalniku, spletni vmesnik v brskalniku, zasloni pa v simulatorju.
> **Firmware kot celota še ni bil preveden z ESP-IDF in ne preizkušen na napravi.**
> Pri prvem prevajanju ali zagonu lahko pričakuješ napake.

## Prevajanje in nalaganje

### A) Brez namestitve orodij (GitHub Actions)
1. Na GitHubu ustvari prazen repozitorij in vanj naloži vsebino te mape. Datotek je preveč za nalaganje
   z vlečenjem v brskalniku, zato uporabi GitHub Desktop ali git:

       git init -b main && git add -A -f . && git commit -m "Ura Radio"
       git remote add origin https://github.com/UPORABNIK/ura-radio.git && git push -u origin main

2. V zavihku **Actions** počakaj, da se konča `build` (ali ga zaženi z *Run workflow*).
3. Prenesi `ura-radio-firmware` in razpakiraj.
4. Napravo priključi po USB in naloži (`pip install esptool`):

       esptool.py --chip esp32s3 write_flash 0x0 ura_radio_full.bin

   Če naprave ne najde, drži tipko **BOOT** med priklopom kabla.

### B) Lokalno z ESP-IDF 5.5

    idf.py set-target esp32s3
    idf.py build flash monitor

Kasnejše posodobitve: v spletnem vmesniku **Nastavitve → Nova programska oprema** izberi `ura_radio.bin`.
Ponovno nalaganje `ura_radio_full.bin` po USB pobriše shranjene podatke Wi-Fi in prijavo v Spotify na čipu (NVS).

## Prva nastavitev
1. Po zagonu naprava ustvari omrežje `UraRadio-XXXX`, geslo `uraradio123`.
2. Poveži se in odpri `http://192.168.4.1`.
3. V **Nastavitve** vpiši svoj Wi-Fi, shrani in klikni *Zaženi znova*.
4. Potem je vmesnik na `http://ura-radio.local` ali na IP naslovu, ki je izpisan na zaslonu.
5. Priporočeno: nastavi geslo za vmesnik (uporabnik `admin`). Povezava je navaden HTTP, zato naprave ne izpostavljaj internetu.

## Uporaba
Na zaslonu z drsanjem levo/desno: ura, koledar, radio, Spotify, budilke.

| Tipka | Kratek pritisk | Dolg pritisk |
|---|---|---|
| BOOT | dremež / potrdi opomnik / radio vklop-izklop | |
| PWR | ugasni budilko ali opomnik | 2 s: izklop |

- **Budilke:** enkratne ali po dnevih, piski ali radio, glasnost, dremež, postopno glasneje.
  Če radio ne zaigra v 12 s, zazvonijo piski. Po 20 minutah se budilka ustavi sama.
- **Koledar:** ponavljanje (dan, teden, mesec, leto), do 5 opomnikov na dogodek (največ 28 dni prej),
  zvonček, piski ali tiho, ponavljanje do potrditve, tihe ure.
- **Obvestila na telefon:** namesti aplikacijo [ntfy](https://ntfy.sh), naroči se na težko uganljivo temo
  in njen naslov vpiši v nastavitve. Kdor pozna ime javne teme, lahko obvestila bere.
- **Radio:** neposredni MP3 in AAC tokovi ter seznami `.m3u` / `.pls`.
- **Zaspi:** časovnik (15–90 min na zaslonu, do 8 ur prek API-ja `sleep.set`), po izteku radio in Spotify utihneta (zadnjih 20 s se glasnost zniža). Gumb *Zaspi* je na straneh Radio in Spotify ter v brskalniku. Budilka časovnik prekliče.
- **Spotify:** telefon in naprava naj bosta v istem omrežju; v aplikaciji Spotify med napravami izberi *Ura Radio*.

## Omejitve
- Spotify Connect uporablja neuradno knjižnico **cspot**. Zahteva **Premium**, Spotify je ne podpira in
  lahko kadar koli neha delovati.
- Radio ne podpira HLS (`.m3u8` s segmenti), Ogg/FLAC in starih strežnikov, ki odgovorijo z `ICY 200 OK`.
- Mesečni dogodek na 29.–31. dan se v mesecih brez tega dne preskoči.
- Do 20 budilk, 300 dogodkov, 40 postaj. Ni sinhronizacije z Google/Apple koledarjem.
- Budilke delujejo le, ko je naprava vklopljena. Uro hrani vgrajeni RTC, sinhronizira se prek interneta.

## Če zaslon ali dotik nista pravilno obrnjena
`idf.py menuconfig` → **Ura Radio**: zasuk zaslona za 180°, zrcaljenje dotika.
Pri GitHub Actions dodaj v `sdkconfig.defaults` npr. `CONFIG_URA_DISPLAY_FLIP=y`.

## Razvoj na računalniku

    ./tests/run.sh              # testi logike in API
    python3 tests/dev_server.py # spletni vmesnik na http://localhost:8765

`main/core` logika brez ESP-IDF · `main/ui` zasloni (LVGL) · `main/web` spletni vmesnik · `cspot/` Spotify

## Licenca in zahvale
GPLv3 (glej `LICENSE`), ker vključuje [cspot](https://github.com/feelfreelinux/cspot) in
[bell](https://github.com/feelfreelinux/bell). Kopija knjižnic in povezovalna koda za Spotify izhajata iz
[sharkzor/spotifyesp](https://github.com/sharkzor/spotifyesp). Razporeditev nožic po primerih
[Waveshare](https://github.com/waveshareteam/ESP32-S3-Touch-LCD-3.49-V2). Pisava na zaslonu: Inter (SIL OFL).
Knjižnice v `cspot/cspot/bell/external` imajo svoje licence.
