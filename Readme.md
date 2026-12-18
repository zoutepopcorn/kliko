# Kliko Tracker (ESP32-S3 + Apple Find My)

*[Nederlandse versie / Dutch version](Readme_dutch.md)*

A lightweight tracker for a wheelie bin (or any other object) based on an **ESP32-S3** acting as an Apple Find My BLE beacon, paired with a self-hosted **`macless-haystack`** backend in Docker.

## Project Structure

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

## Requirements

* **Hardware:** ESP32-S3 (e.g., LOLIN S3 Mini / SuperMini) + USB-C cable
* **Server:** An always-on machine running Docker (e.g., Intel NUC, Raspberry Pi, or VPS)
* **Software:** Python 3, [PlatformIO](https://platformio.org/), and optionally **nRF Connect** (Android) to verify the BLE broadcast

## 1. Generate Keys

Each tracker requires a unique P-224 elliptic curve keypair.

1. Create a Python virtual environment and install the required packages:

   ```bash
   python3 -m venv .venv
   source .venv/bin/activate
   pip install -r scripts/requirements.txt
   ```

2. Generate a new keypair (e.g., with prefix `kliko` in the `output/` folder):

   ```bash
   python3 scripts/generate_keys.py kliko output
   ```

   This creates `output/kliko.keys` and `output/kliko_devices.json`.

### Key Overview

| Key | Format | Purpose | Secret? |
| --- | --- | --- | --- |
| **Advertisement key** | 40 chars (Base64, `==`) | Placed in `firmware/include/secrets.h` (`ADV_KEY_B64`) to broadcast the BLE signal | Public (in beacon) |
| **Hashed adv key** | 44 chars (Base64, `=`) | SHA-256 hash of the advertisement key; used to query the backend for reports | Semi-public |
| **Private key** | 40 chars (Base64, `==`) | Stored in `kliko_devices.json`; required to decrypt location reports | **Yes, strictly secret** |

> **Note:** Never commit `output/`, `firmware/include/secrets.h`, `docker/data/`, `*.keys`, `*_devices.json`, or `auth_adi.json` to a public repository. These are already excluded in `.gitignore`.

## 2. Set Up the Backend (`macless-haystack`)

The backend runs in Docker and fetches encrypted location reports from Apple's Find My network.

1. Copy the `docker/` folder to your server and follow the official [macless-haystack](https://github.com/dchristl/macless-haystack) instructions to complete the one-time Apple authentication (so `auth_adi.json` is stored in `docker/data/`).
2. Start the container and verify it is listening on port `6176`:

   ```bash
   cd docker
   docker compose up -d
   docker compose logs --tail=30
   ```

## 3. Flash the ESP32-S3 Firmware

1. Copy `firmware/include/secrets.example.h` to `firmware/include/secrets.h`:

   ```bash
   cp firmware/include/secrets.example.h firmware/include/secrets.h
   ```

2. Paste your 40-character **Advertisement key** (not the Private key or Hashed adv key) into `firmware/include/secrets.h` at `ADV_KEY_B64`.
3. Activate your `.venv` (with PlatformIO installed) and flash the board:

   ```bash
   source .venv/bin/activate
   cd firmware
   pio run -t upload && pio device monitor
   ```

   *Tip:* If the board does not enter download mode automatically, hold **BOOT**, tap **RST**, release **BOOT**, and run the upload again. Tap **RST** once after flashing.

## 4. Verification

* **Serial monitor:** Confirm that `Key valid : JA (res=0, len=28)` is logged, the calculated `Hashed adv key` matches `output/kliko.keys`, and the state shows `mode=FINDMY ble=ACTIEF status=0`.
* **BLE scanner (Android / nRF Connect):** Disable all scan filters (including *No unnamed* and *Only connectable*). Close to the board, the ESP32-S3 should appear as `N/A (Find My)` with a strong signal (around `-40` to `-60 dBm`) and without a `CONNECT` button.

## 5. Fetch and Decrypt Location Reports

A locked iPhone with *Find My network* enabled bundles offline-finding reports and typically uploads them within 15 to 30 minutes.

### Fetch via API

Poll gently (e.g., once every few minutes) to avoid Apple rate limits:

```bash
curl -s -X POST http://<SERVER_IP>:6176 \
  -H "Content-Type: application/json" \
  -d '{"ids":["<YOUR_HASHED_ADV_KEY>"],"days":1}'
```

Once a location is available, `results` contains one or more objects with an encrypted `payload`.

### Decrypt Location

* **Using the Python script:**

  ```bash
  python3 scripts/decrypt_report.py output/kliko_devices.json "<PAYLOAD_FROM_RESULTS>"
  ```

* **Using the `macless-haystack` Android app:**
  Set **Settings → Endpoint URL** to `http://<SERVER_IP>:6176` and import `output/kliko_devices.json` to view the location directly on the map.