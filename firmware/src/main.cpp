#include <Arduino.h>
#include <BLEDevice.h>
#include <esp_bt.h>
#include <esp_err.h>
#include <esp_gap_ble_api.h>
#include <esp_system.h>
#include <mbedtls/base64.h>
#include <mbedtls/md.h>
#include "secrets.h"

static uint8_t rnd_addr[6];
static char hashed_key_b64[64] = "";
static bool key_valid = false;
static int key_decode_res = -1;
static size_t key_decoded_len = 0;

static volatile bool ble_active = false;
static volatile int last_gap_status = -1;
static volatile uint32_t gap_event_count = 0;
static esp_err_t tx_pwr_err = ESP_OK;
static esp_err_t cb_reg_err = ESP_OK;
static esp_err_t rand_addr_err = ESP_OK;
static esp_err_t raw_cfg_err = ESP_OK;
static esp_err_t adv_start_err = ESP_OK;
static esp_reset_reason_t boot_reason = ESP_RST_UNKNOWN;
static unsigned long last_heartbeat_ms = 0;

static uint8_t findmy_adv_data[31] = {
  0x1e, 0xff, 0x4c, 0x00, 0x12, 0x19, 0x00,
  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
  0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
  0x00, 0x00
};

static esp_ble_adv_params_t findmy_adv_params = {
  .adv_int_min = 0x00A0,
  .adv_int_max = 0x0140,
  .adv_type = ADV_TYPE_NONCONN_IND,
  .own_addr_type = BLE_ADDR_TYPE_RANDOM,
  .peer_addr = {0, 0, 0, 0, 0, 0},
  .peer_addr_type = BLE_ADDR_TYPE_PUBLIC,
  .channel_map = ADV_CHNL_ALL,
  .adv_filter_policy = ADV_FILTER_ALLOW_SCAN_ANY_CON_ANY
};

static const char *reset_reason_str(esp_reset_reason_t reason) {
  switch (reason) {
    case ESP_RST_POWERON: return "POWERON";
    case ESP_RST_EXT: return "EXT_PIN";
    case ESP_RST_SW: return "SOFTWARE";
    case ESP_RST_PANIC: return "PANIC";
    case ESP_RST_INT_WDT: return "INT_WDT";
    case ESP_RST_TASK_WDT: return "TASK_WDT";
    case ESP_RST_WDT: return "OTHER_WDT";
    case ESP_RST_DEEPSLEEP: return "DEEPSLEEP";
    case ESP_RST_BROWNOUT: return "BROWNOUT";
    case ESP_RST_SDIO: return "SDIO";
    default: return "UNKNOWN";
  }
}

static int tx_power_dbm(esp_power_level_t lvl) {
  switch (lvl) {
    case ESP_PWR_LVL_N12: return -12;
    case ESP_PWR_LVL_N9: return -9;
    case ESP_PWR_LVL_N6: return -6;
    case ESP_PWR_LVL_N3: return -3;
    case ESP_PWR_LVL_N0: return 0;
    case ESP_PWR_LVL_P3: return 3;
    case ESP_PWR_LVL_P6: return 6;
    case ESP_PWR_LVL_P9: return 9;
    default: return -99;
  }
}

static void set_addr_from_key(uint8_t *addr, const uint8_t *key) {
  addr[0] = key[0] | 0xC0;
  addr[1] = key[1];
  addr[2] = key[2];
  addr[3] = key[3];
  addr[4] = key[4];
  addr[5] = key[5];
}

static void set_payload_from_key(uint8_t *payload, const uint8_t *key) {
  memcpy(&payload[7], &key[6], 22);
  payload[29] = key[0] >> 6;
}

static void compute_hashed_adv_key(const uint8_t *pub_key, size_t len) {
  uint8_t sha[32];
  mbedtls_md(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), pub_key, len, sha);
  size_t olen = 0;
  mbedtls_base64_encode(
    reinterpret_cast<unsigned char *>(hashed_key_b64),
    sizeof(hashed_key_b64),
    &olen,
    sha,
    sizeof(sha)
  );
  hashed_key_b64[olen] = '\0';
}

static void print_hex(const uint8_t *buf, size_t len) {
  for (size_t i = 0; i < len; i++) {
    Serial.printf("%02X%s", buf[i], (i + 1 < len) ? " " : "");
  }
  Serial.println();
}

static void print_diagnostics() {
  esp_power_level_t cur_pwr = esp_ble_tx_power_get(ESP_BLE_PWR_TYPE_ADV);
  Serial.println("========== ESP32-S3 KLIKO DIAGNOSTICS ==========");
  Serial.printf("Reset reason  : %s (%d)\n", reset_reason_str(boot_reason), static_cast<int>(boot_reason));
  Serial.printf("Chip / Heap   : %s @ %u MHz | free=%u B\n", ESP.getChipModel(), ESP.getCpuFreqMHz(), ESP.getFreeHeap());
  Serial.printf("Key valid     : %s (res=%d, len=%u)\n", key_valid ? "JA" : "NEE", key_decode_res, static_cast<unsigned>(key_decoded_len));
  Serial.printf("Hashed adv key: %s\n", hashed_key_b64);
  Serial.printf(
    "BLE MAC       : %02X:%02X:%02X:%02X:%02X:%02X\n",
    rnd_addr[0], rnd_addr[1], rnd_addr[2], rnd_addr[3], rnd_addr[4], rnd_addr[5]
  );
  Serial.print("FindMy payload: ");
  print_hex(findmy_adv_data, sizeof(findmy_adv_data));
  Serial.printf("BLE TX power  : %d dBm (set=%s)\n", tx_power_dbm(cur_pwr), esp_err_to_name(tx_pwr_err));
  Serial.printf(
    "API results   : cb=%s addr=%s raw=%s start=%s\n",
    esp_err_to_name(cb_reg_err),
    esp_err_to_name(rand_addr_err),
    esp_err_to_name(raw_cfg_err),
    esp_err_to_name(adv_start_err)
  );
  Serial.printf(
    "State         : mode=FINDMY ble=%s last_status=%d events=%lu\n",
    ble_active ? "ACTIEF" : "UIT",
    last_gap_status,
    static_cast<unsigned long>(gap_event_count)
  );
  Serial.println("================================================");
  Serial.flush();
}

static void gap_callback(esp_gap_ble_cb_event_t event, esp_ble_gap_cb_param_t *param) {
  gap_event_count++;
  if (event == ESP_GAP_BLE_SET_STATIC_RAND_ADDR_EVT) {
    raw_cfg_err = esp_ble_gap_config_adv_data_raw(findmy_adv_data, sizeof(findmy_adv_data));
  } else if (event == ESP_GAP_BLE_ADV_DATA_RAW_SET_COMPLETE_EVT) {
    last_gap_status = param->adv_data_raw_cmpl.status;
    adv_start_err = esp_ble_gap_start_advertising(&findmy_adv_params);
  } else if (event == ESP_GAP_BLE_ADV_START_COMPLETE_EVT) {
    last_gap_status = param->adv_start_cmpl.status;
    ble_active = (last_gap_status == ESP_BT_STATUS_SUCCESS);
  }
}

void setup() {
  boot_reason = esp_reset_reason();
  Serial.begin(115200);
  unsigned long wait_start = millis();
  while (!Serial && (millis() - wait_start < 4000)) {
    delay(10);
  }
  delay(500);

  uint8_t public_key[32];
  key_decode_res = mbedtls_base64_decode(
    public_key,
    sizeof(public_key),
    &key_decoded_len,
    reinterpret_cast<const unsigned char *>(ADV_KEY_B64),
    strlen(ADV_KEY_B64)
  );

  if (key_decode_res != 0 || key_decoded_len != 28) {
    key_valid = false;
    print_diagnostics();
    return;
  }

  key_valid = true;
  compute_hashed_adv_key(public_key, key_decoded_len);
  set_addr_from_key(rnd_addr, public_key);
  set_payload_from_key(findmy_adv_data, public_key);

  BLEDevice::init("");
  tx_pwr_err = esp_ble_tx_power_set(ESP_BLE_PWR_TYPE_ADV, ESP_PWR_LVL_P3);
  cb_reg_err = esp_ble_gap_register_callback(gap_callback);
  rand_addr_err = esp_ble_gap_set_rand_addr(rnd_addr);

  delay(300);
  print_diagnostics();
}

void loop() {
  if (Serial.available()) {
    while (Serial.available()) {
      Serial.read();
    }
    print_diagnostics();
  }

  if (millis() - last_heartbeat_ms >= 10000) {
    last_heartbeat_ms = millis();
    esp_power_level_t cur_pwr = esp_ble_tx_power_get(ESP_BLE_PWR_TYPE_ADV);
    Serial.printf(
      "[HB %lus] mode=FINDMY ble=%s status=%d tx=%ddBm heap=%u events=%lu reset=%s\n",
      millis() / 1000,
      ble_active ? "ACTIEF" : "UIT",
      last_gap_status,
      tx_power_dbm(cur_pwr),
      ESP.getFreeHeap(),
      static_cast<unsigned long>(gap_event_count),
      reset_reason_str(boot_reason)
    );
    Serial.flush();
  }

  delay(50);
}