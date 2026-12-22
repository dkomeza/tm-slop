#include "radio.h"

#include <Arduino.h>
#include <esp_event.h>
#include <esp_wifi.h>

#include "../config.h"
#include "demo.h"

static constexpr uint32_t TICK_MS = 100;
static constexpr int QUEUE_LENGTH = 256;

static DeviceTable table;
static SemaphoreHandle_t tableLock;
static QueueHandle_t sightings;
static volatile uint32_t dropped = 0;

#if !AQUARIUM_DEMO

// Runs inside the Wi-Fi driver's task for every frame in the air, so it only
// hashes a few header bytes and hands the result over without ever waiting.
// Addresses and names do not leave parseFrame().
static void onFrame(void *buf, wifi_promiscuous_pkt_type_t type) {
  if (type == WIFI_PKT_MISC) return; // has no payload
  const auto *packet = static_cast<const wifi_promiscuous_pkt_t *>(buf);
  const auto &rx = packet->rx_ctrl;
  if (rx.rx_state != 0 || rx.sig_len < 4) return;

  Sighting s;
  if (!parseFrame(packet->payload, rx.sig_len - 4, s)) return; // minus checksum
  s.rssi = rx.rssi;
  s.channel = rx.channel;
  if (xQueueSend(sightings, &s, 0) != pdTRUE) dropped = dropped + 1;
}

// Most networks sit on 1, 6 and 11, so those get every other visit between
// them and the rest take turns in the remaining slots.
static const uint8_t COMMON_CHANNELS[] = {1, 6, 11};
static const uint8_t OTHER_CHANNELS[] = {2, 7, 12, 3, 8, 13, 4, 9, 5, 10};

static uint8_t nextChannel() {
  static uint8_t step = 0, other = 0;
  uint8_t slot = step++ % 6;
  if (slot % 2 == 0) return COMMON_CHANNELS[slot / 2];
  return OTHER_CHANNELS[other++ % sizeof(OTHER_CHANNELS)];
}

static bool ok(esp_err_t err, const char *what) {
  if (err == ESP_OK) return true;
  Serial.printf("Radio: %s failed: %s\n", what, esp_err_to_name(err));
  return false;
}

static bool startSniffer() {
  esp_err_t err = esp_event_loop_create_default();
  if (err != ESP_ERR_INVALID_STATE && !ok(err, "event loop")) return false;

  wifi_init_config_t config = WIFI_INIT_CONFIG_DEFAULT();
  config.nvs_enable = 0; // the driver must not write anything to flash
  if (!ok(esp_wifi_init(&config), "init")) return false;
  if (!ok(esp_wifi_set_storage(WIFI_STORAGE_RAM), "storage")) return false;
  // No station and no access point: the radio only ever listens.
  if (!ok(esp_wifi_set_mode(WIFI_MODE_NULL), "mode")) return false;

  // Channels 12 and 13 need the manual policy; harmless as we never transmit.
  wifi_country_t country = {};
  memcpy(country.cc, "01", 3);
  country.schan = 1;
  country.nchan = CHANNELS;
  country.policy = WIFI_COUNTRY_POLICY_MANUAL;
  ok(esp_wifi_set_country(&country), "country"); // still useful without

  if (!ok(esp_wifi_start(), "start")) return false;

  wifi_promiscuous_filter_t filter = {};
  filter.filter_mask = WIFI_PROMIS_FILTER_MASK_MGMT | WIFI_PROMIS_FILTER_MASK_DATA |
                       WIFI_PROMIS_FILTER_MASK_CTRL;
  if (!ok(esp_wifi_set_promiscuous_filter(&filter), "filter")) return false;
  // Only the control frames that say who sent them.
  filter.filter_mask = WIFI_PROMIS_CTRL_FILTER_MASK_RTS | WIFI_PROMIS_CTRL_FILTER_MASK_PSPOLL |
                       WIFI_PROMIS_CTRL_FILTER_MASK_BAR | WIFI_PROMIS_CTRL_FILTER_MASK_BA;
  if (!ok(esp_wifi_set_promiscuous_ctrl_filter(&filter), "control filter")) return false;
  if (!ok(esp_wifi_set_promiscuous_rx_cb(onFrame), "callback")) return false;
  return ok(esp_wifi_set_promiscuous(true), "promiscuous mode");
}

#endif // !AQUARIUM_DEMO

static void radioTask(void *) {
#if AQUARIUM_DEMO
  static DemoRoom room(40, 8);
#else
  const bool listening = startSniffer();
  xSemaphoreTake(tableLock, portMAX_DELAY);
  table.setRadioOk(listening);
  xSemaphoreGive(tableLock);
  uint32_t lastHop = millis() - CHANNEL_DWELL_MS;
#endif
  uint32_t lastTick = millis();

  for (;;) {
#if AQUARIUM_DEMO
    vTaskDelay(pdMS_TO_TICKS(25));
    xSemaphoreTake(tableLock, portMAX_DELAY);
    room.step(table, millis());
    xSemaphoreGive(tableLock);
#else
    Sighting s;
    if (xQueueReceive(sightings, &s, pdMS_TO_TICKS(10)) == pdTRUE) {
      // Take whatever else is waiting too, but let the renderer in regularly.
      xSemaphoreTake(tableLock, portMAX_DELAY);
      int budget = 32;
      do {
        table.observe(s, millis());
      } while (--budget > 0 && xQueueReceive(sightings, &s, 0) == pdTRUE);
      xSemaphoreGive(tableLock);
    }
    if (listening && millis() - lastHop >= CHANNEL_DWELL_MS) {
      lastHop = millis();
      const uint8_t channel = nextChannel();
      if (esp_wifi_set_channel(channel, WIFI_SECOND_CHAN_NONE) == ESP_OK) {
        xSemaphoreTake(tableLock, portMAX_DELAY);
        table.setChannel(channel);
        xSemaphoreGive(tableLock);
      }
    }
#endif
    if (millis() - lastTick >= TICK_MS) {
      lastTick = millis();
      xSemaphoreTake(tableLock, portMAX_DELAY);
      table.tick(lastTick);
      xSemaphoreGive(tableLock);
    }
  }
}

void radioBegin() {
  tableLock = xSemaphoreCreateMutex();
  sightings = xQueueCreate(QUEUE_LENGTH, sizeof(Sighting));
  if (!tableLock || !sightings ||
      xTaskCreatePinnedToCore(radioTask, "radio", 6144, nullptr, 2, nullptr, 0) != pdPASS) {
    Serial.println("Radio: out of memory");
  }
}

bool radioSnapshot(World &out) {
  if (!tableLock || xSemaphoreTake(tableLock, pdMS_TO_TICKS(2)) != pdTRUE) return false;
  out = table.world();
  xSemaphoreGive(tableLock);
  return true;
}

uint32_t radioDropped() { return dropped; }
