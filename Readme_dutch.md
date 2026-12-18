# Kliko Tracker (ESP32-S3 + Apple Find My)

*[English version](README.md)*

Een lichtgewicht tracker voor een kliko (of ander object) op basis van een **ESP32-S3** die zich voordoet als een Apple Find My BLE-beacon, gekoppeld aan een zelfgehoste **`macless-haystack`**-backend in Docker.

## Mappenstructuur

```text
kliko-tracker/
├── .gitignore
├── README.md
├── README_dutch.md
├── docker/
│   └── docker-compose.yml
├── firmware/
│   ├── platformio.ini
│   ├── include/
│   │   └── secrets.example.h
│   └── src/
│       └── main.cpp
└── scripts/
    ├── requirements.txt
    ├── generate_keys.py
    └── decrypt_report.py
```

## Benodigdheden

* **Hardware:** ESP32-S3 (bijv. LOLIN S3 Mini / SuperMini) + USB-C-kabel
* **Server:** Een always-on machine met Docker (bijv. Intel NUC, Raspberry Pi of VPS)
* **Software:** Python 3, [PlatformIO](https://platformio.org/), en optioneel **nRF Connect** (Android) om het BLE-signaal te verifiëren

## 1. Sleutels genereren

Voor elke tracker heb je een uniek P-224 elliptic curve sleutelpaar nodig.

1. Maak een virtuele Python-omgeving aan en installeer de vereiste packages:

   ```bash
   python3 -m venv .venv
   source .venv/bin/activate
   pip install -r scripts/requirements.txt
   ```

2. Genereer een nieuw sleutelpaar (bijv. met prefix `kliko` in de map `output/`):

   ```bash
   python3 scripts/generate_keys.py kliko output
   ```

   Dit maakt `output/kliko.keys` en `output/kliko_devices.json` aan.

### Overzicht van de gegenereerde sleutels

| Sleutel | Formaat | Doel | Geheim? |
| --- | --- | --- | --- |
| **Advertisement key** | 40 tekens (Base64, `==`) | Komt in `firmware/include/secrets.h` (`ADV_KEY_B64`) om het BLE-signaal uit te zenden | Publiek (in beacon) |
| **Hashed adv key** | 44 tekens (Base64, `=`) | SHA-256-hash van de advertisement key; gebruik je om rapporten op te vragen bij de backend | Semi-publiek |
| **Private key** | 40 tekens (Base64, `==`) | Staat in `kliko_devices.json`; nodig om versleutelde locaties te ontsleutelen | **Ja, strikt geheim** |

> **Let op:** Commit nooit `output/`, `firmware/include/secrets.h`, `docker/data/`, `*.keys`, `*_devices.json` of `auth_adi.json` naar een publieke repository. Deze staan al uitgesloten in `.gitignore`.

## 2. Backend opzetten (`macless-haystack`)

De backend draait in Docker en haalt versleutelde locatierapporten op bij Apple's Find My-netwerk.

1. Kopieer de map `docker/` naar je server en volg de officiële [macless-haystack](https://github.com/dchristl/macless-haystack)-instructies om de eenmalige Apple-authenticatie af te ronden (zodat `auth_adi.json` in `docker/data/` staat).
2. Start de container en controleer of deze luistert op poort `6176`:

   ```bash
   cd docker
   docker compose up -d
   docker compose logs --tail=30
   ```

## 3. ESP32-S3 Firmware flashen

1. Kopieer `firmware/include/secrets.example.h` naar `firmware/include/secrets.h`:

   ```bash
   cp firmware/include/secrets.example.h firmware/include/secrets.h
   ```

2. Plak je 40-tekens **Advertisement key** (niet de Private key of Hashed adv key) in `firmware/include/secrets.h` bij `ADV_KEY_B64`.
3. Activeer je `.venv` (met PlatformIO geïnstalleerd) en flash het bordje:

   ```bash
   source .venv/bin/activate
   cd firmware
   pio run -t upload && pio device monitor
   ```

   *Tip:* Komt het bordje niet automatisch in download-modus? Houd **BOOT** ingedrukt, tik kort op **RST**, laat **BOOT** los en start de upload opnieuw. Tik na het flashen één keer kort op **RST**.

## 4. Verificatie

* **Seriële monitor:** Controleer dat `Key valid : JA (res=0, len=28)` wordt gelogd, de berekende `Hashed adv key` overeenkomt met `output/kliko.keys` en de status op `mode=FINDMY ble=ACTIEF status=0` staat.
* **BLE-scanner (Android / nRF Connect):** Zet alle scanfilters uit (ook *No unnamed* en *Only connectable*). Direct naast het bordje verschijnt de ESP32-S3 als `N/A (Find My)` met een sterk signaal (rond `-40` tot `-60 dBm`) zonder `CONNECT`-knop.

## 5. Locatie ophalen en ontsleutelen

Een vergrendelde iPhone met *Find My network* ingeschakeld bundelt offline-finding-rapporten en uploadt deze doorgaans binnen 15 tot 30 minuten.

### Rapport ophalen via de API

Poll rustig (bijv. maximaal eens per paar minuten) om rate-limits bij Apple te voorkomen:

```bash
curl -s -X POST http://<SERVER_IP>:6176 \
  -H "Content-Type: application/json" \
  -d '{"ids":["<YOUR_HASHED_ADV_KEY>"],"days":1}'
```

Zodra er een locatie bekend is, bevat `results` één of meer objecten met een versleutelde `payload`.

### Locatie ontsleutelen

* **Via het Python-script:**

  ```bash
  python3 scripts/decrypt_report.py output/kliko_devices.json "<PAYLOAD_UIT_RESULTS>"
  ```

* **Via de `macless-haystack` Android-app:**
  Stel onder **Settings → Endpoint URL** `http://<SERVER_IP>:6176` in en importeer `output/kliko_devices.json` om de locatie direct op de kaart te zien.