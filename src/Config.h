#pragma once
#include <Arduino.h>

// Isi pada komputer Anda. Gunakan kredensial PERANGKAT dari web dan EMQX.
// Jangan unggah salinan yang sudah berisi kata sandi ke repositori.
namespace Config {
constexpr char WIFI_SSID[] = "SSID";
constexpr char WIFI_PASSWORD[] = "PASSWORD";
constexpr char MQTT_HOST[] = "HOST";  // hostname saja, tanpa mqtts://
constexpr uint16_t MQTT_PORT = 8883;
constexpr char DEVICE_ID[] = "ID";
constexpr char MQTT_PASSWORD[] = "PASSWORD";
// Laravel membentuk MQTT Client ID dan username dengan awalan device-.

constexpr uint8_t I2C_ADDRESS = 0x21;
constexpr int I2C_SDA = SDA;  // GPIO 8 pada ESP32-S3 DevKitC-1
constexpr int I2C_SCL = SCL;  // GPIO 9 pada ESP32-S3 DevKitC-1
constexpr int BUZZER_PIN = 6;
constexpr int BUZZER_ACTIVE_LEVEL = HIGH;
constexpr uint32_t FINISH_BEEP_MS = 500;
constexpr uint32_t FINISH_CONFIRM_MS = 1000;
constexpr uint32_t END_TONE_MS = 10000;
constexpr uint32_t OPEN_LIMIT_MS = 600000;
constexpr uint32_t BEEP_MS = 1000;
constexpr int HALL_PIN = 4;
constexpr int HALL_CLOSED_LEVEL = LOW;
constexpr int RELAY_PIN = 5;
constexpr int RELAY_ACTIVE_LEVEL = LOW;
constexpr uint32_t HALL_DEBOUNCE_MS = 60;
constexpr uint32_t UNLOCK_MS = 2000;
constexpr uint32_t COOLDOWN_MS = 5000;
constexpr uint32_t SENSOR_REFRESH_MS = 120000;
constexpr uint32_t PAIRING_REVISION = 2;
constexpr bool BENCH_TEST = false;
constexpr uint32_t HEARTBEAT_MS = 30000;
constexpr uint32_t INPUT_TIMEOUT_MS = 15000;
constexpr uint32_t RESPONSE_TIMEOUT_MS = 5000;
constexpr uint32_t DEBOUNCE_MS = 30;
static_assert(BUZZER_PIN != RELAY_PIN && BUZZER_PIN != HALL_PIN && BUZZER_PIN != I2C_SDA &&
              BUZZER_PIN != I2C_SCL && FINISH_BEEP_MS > 0 && FINISH_CONFIRM_MS > 0 &&
              BEEP_MS > 0 && OPEN_LIMIT_MS > END_TONE_MS,
              "Periksa pin dan interval buzzer");
static_assert(BUZZER_ACTIVE_LEVEL == HIGH || BUZZER_ACTIVE_LEVEL == LOW,
              "Periksa polaritas buzzer");
static_assert(HALL_PIN != RELAY_PIN && HALL_PIN != I2C_SDA && HALL_PIN != I2C_SCL &&
              RELAY_PIN != I2C_SDA && RELAY_PIN != I2C_SCL && I2C_SDA != I2C_SCL,
              "GPIO keypad, Hall dan relay harus berbeda");
static_assert(UNLOCK_MS >= 100 && UNLOCK_MS <= 5000 && COOLDOWN_MS > UNLOCK_MS,
              "Periksa durasi pulsa dan jeda relay");
static_assert((RELAY_ACTIVE_LEVEL == HIGH || RELAY_ACTIVE_LEVEL == LOW) &&
              (HALL_CLOSED_LEVEL == HIGH || HALL_CLOSED_LEVEL == LOW), "Periksa polaritas GPIO");
}
