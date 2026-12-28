#pragma once
#include <Arduino.h>
#include <driver/gpio.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include "Config.h"
#include "DoorState.h"
#include "KeypadInput.h"
#include "Alarm.h"

#if !defined(CONFIG_IDF_TARGET_ESP32S3)
#error "Pilih board ESP32-S3 untuk proyek ini."
#endif

struct DoorReading {
    bool closed;
    int64_t atUs;
};

class DoorHardware {
    static constexpr gpio_num_t output = static_cast<gpio_num_t>(Config::RELAY_PIN);
    static constexpr gpio_num_t sensor = static_cast<gpio_num_t>(Config::HALL_PIN);
    static constexpr int off = !Config::RELAY_ACTIVE_LEVEL;
    portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
    esp_timer_handle_t timer = nullptr;
    QueueHandle_t events = nullptr;
    DoorState state;
    KeyFilter exitButton;
    static constexpr gpio_num_t exitPin = static_cast<gpio_num_t>(Config::EXIT_PIN);
    Alarm alarm;
    uint32_t checkout = 0;
    uint32_t ackVersion = 0;
    int64_t started = 0, confirmed = 0, lastChangeUs = 0;
    bool finishMode = false, waiting = false, ackDue = false, didBeep = false;
    bool relayFault = false, relayFaultPending = false;
    static constexpr gpio_num_t buzzer = static_cast<gpio_num_t>(Config::BUZZER_PIN);
    bool ready = false;

    static void tick(void *arg) { static_cast<DoorHardware *>(arg)->poll(); }
    static bool readClosed() { return gpio_get_level(sensor) == Config::HALL_CLOSED_LEVEL; }

    // Dipanggil di tugas esp_timer tiap 10 ms. Tanpa Serial, I2C, TLS atau MQTT.
    void poll() {
        portENTER_CRITICAL(&mux);
        const int64_t us = esp_timer_get_time();
        bool wasOn = state.energised;
        bool changed = state.sample(readClosed(), static_cast<uint32_t>(us / 1000),
                                    Config::HALL_DEBOUNCE_MS, Config::UNLOCK_MS,
                                    Config::COOLDOWN_MS);
        if (changed) lastChangeUs = us;
        if (wasOn && !state.energised) gpio_set_level(output, off);
        const int64_t ms = us / 1000;
        // Jalur lokal tetap berjalan selama TLS/MQTT menunggu jaringan.
        if (exitButton.update(gpio_get_level(exitPin) == 0 ? 'E' : 0,
                              uint32_t(ms), Config::DEBOUNCE_MS)) {
            startPulse(uint32_t(ms), true);
        }
        if (waiting && !state.energised && state.closed && state.rawClosed &&
            uint32_t(ms) - state.changedAt >= Config::HALL_DEBOUNCE_MS) {
            if (gpio_set_level(output, off) == ESP_OK) {
                relayFault = false;
                state.energised = false;
                waiting = false;
                ackDue = true;
                ++ackVersion;
                if (!didBeep) confirmed = ms + Config::FINISH_CONFIRM_MS;
                didBeep = true;
            } else if (!relayFault) {
                relayFault = relayFaultPending = true;
            }
        }
        const bool sound = waiting ? ((ms - started) / Config::FINISH_BEEP_MS) % 2 == 0 :
            (ms < confirmed || alarm.tick(ms, state.known && !state.closed));
        if (sound != alarm.output) {
            gpio_set_level(buzzer, sound ? Config::BUZZER_ACTIVE_LEVEL : !Config::BUZZER_ACTIVE_LEVEL);
            alarm.output = sound;
        }
        const DoorReading event{state.closed, us};
        portEXIT_CRITICAL(&mux);
        if (changed && xQueueSend(events, &event, 0) != pdTRUE) {
            // Jika jaringan lama macet, prioritaskan kondisi terkini.
            DoorReading old;
            xQueueReceive(events, &old, 0);
            xQueueSend(events, &event, 0);
        }
    }

    // Pemanggil memegang mux. Tombol keluar tetap tersedia saat checkout.
    const char *startPulse(uint32_t now, bool direct) {
        const char *error = state.start(readClosed(), now, Config::HALL_DEBOUNCE_MS, direct);
        if (!error && gpio_set_level(output, Config::RELAY_ACTIVE_LEVEL) != ESP_OK) {
            gpio_set_level(output, off);
            state.energised = false;
            relayFaultPending = true;
            error = "GPIO relay gagal";
        }
        if (!error && direct && finishMode) {
            waiting = ackDue = true;
            started = esp_timer_get_time() / 1000;
            ++ackVersion;
        }
        return error;
    }

public:
    bool begin() {
        // Isi latch sebelum mengaktifkan driver output, lalu tegaskan keadaan OFF.
        gpio_config_t pin = {};
        pin.pin_bit_mask = 1ULL << Config::RELAY_PIN;
        pin.mode = GPIO_MODE_OUTPUT;
        if (gpio_set_level(output, off) != ESP_OK ||
            gpio_config(&pin) != ESP_OK ||
            gpio_set_level(output, off) != ESP_OK) return false;
        pin.pin_bit_mask = 1ULL << Config::BUZZER_PIN;
        if (gpio_set_level(buzzer, !Config::BUZZER_ACTIVE_LEVEL) != ESP_OK ||
            gpio_config(&pin) != ESP_OK ||
            gpio_set_level(buzzer, !Config::BUZZER_ACTIVE_LEVEL) != ESP_OK) return false;
        pin.pin_bit_mask = 1ULL << Config::HALL_PIN;
        pin.mode = GPIO_MODE_INPUT;
        if (Config::HALL_CLOSED_LEVEL == LOW) pin.pull_up_en = GPIO_PULLUP_ENABLE;
        else pin.pull_down_en = GPIO_PULLDOWN_ENABLE;
        if (gpio_config(&pin) != ESP_OK) return false;
        pin.pin_bit_mask = 1ULL << Config::EXIT_PIN;
        pin.pull_up_en = GPIO_PULLUP_ENABLE;
        pin.pull_down_en = GPIO_PULLDOWN_DISABLE;
        if (gpio_config(&pin) != ESP_OK) return false;
        events = xQueueCreate(16, sizeof(DoorReading));
        if (!events) return false;
        esp_timer_create_args_t args = {};
        args.callback = &tick;
        args.arg = this;
        args.dispatch_method = ESP_TIMER_TASK;
        args.name = "hall_relay";
        if (esp_timer_create(&args, &timer) != ESP_OK) return false;
        ready = esp_timer_start_periodic(timer, 10000) == ESP_OK;
        return ready;
    }

    bool requestFinish(uint32_t id) {
        if (!ready || !id) return false;
        portENTER_CRITICAL(&mux);
        if (checkout == id && !finishMode) {
            portEXIT_CRITICAL(&mux);
            return false;
        }
        if (checkout != id) {
            checkout = id;
            finishMode = true;
            didBeep = false;
            waiting = true;
            confirmed = 0;
            started = esp_timer_get_time() / 1000;
            if (alarm.pending > alarm.last) alarm.last = alarm.pending;
            alarm.pending = alarm.toneUntil = alarm.repeatAt = 0;
        }
        ackDue = true;
        ++ackVersion;
        portEXIT_CRITICAL(&mux);
        return true;
    }

    bool finishReading(uint32_t id, DoorReading &reading, uint32_t &version) {
        portENTER_CRITICAL(&mux);
        const uint32_t now = static_cast<uint32_t>(esp_timer_get_time() / 1000);
        bool valid = id && checkout == id && finishMode && ackDue && state.known &&
                     state.closed == state.rawClosed &&
                     now - state.changedAt >= Config::HALL_DEBOUNCE_MS &&
                     (!state.closed || (!waiting && !state.energised));
        if (valid) {
            reading = {state.closed, lastChangeUs};
            version = ackVersion;
        }
        portEXIT_CRITICAL(&mux);
        return valid;
    }

    void finishAcknowledged(uint32_t id, uint32_t version) {
        portENTER_CRITICAL(&mux);
        if (finishMode && checkout == id && ackVersion == version) ackDue = false;
        portEXIT_CRITICAL(&mux);
    }

    bool takeRelayFault() {
        portENTER_CRITICAL(&mux);
        const bool fault = relayFaultPending;
        relayFaultPending = false;
        portEXIT_CRITICAL(&mux);
        return fault;
    }

    void schedule(int64_t stamp, int64_t next, int64_t previous, int64_t utcMs) {
        portENTER_CRITICAL(&mux);
        if (stamp <= alarm.issued || stamp > utcMs + 3000 || utcMs - stamp > 15000) {
            portEXIT_CRITICAL(&mux);
            return;
        }
        if (finishMode && next) {
            finishMode = false;
            waiting = ackDue = false;
            confirmed = 0;
            if (previous > alarm.last) alarm.last = previous;
            alarm.pending = alarm.toneUntil = alarm.repeatAt = 0;
        } else if (finishMode) {
            alarm.issued = stamp;
            portEXIT_CRITICAL(&mux);
            return;
        }
        alarm.sync(stamp, next, previous, utcMs, esp_timer_get_time()/1000, state.known && !state.closed);
        portEXIT_CRITICAL(&mux);
    }

    const char *blocked() {
        if (!ready) return "Timer atau GPIO belum siap";
        portENTER_CRITICAL(&mux);
        const char *why = waiting ? "Menunggu penutupan pintu" :
            state.blocked(readClosed(), static_cast<uint32_t>(esp_timer_get_time()/1000),
                          Config::HALL_DEBOUNCE_MS);
        portEXIT_CRITICAL(&mux);
        return why;
    }

    const char *lock() {
        if (!ready) return "Timer atau GPIO belum siap";
        portENTER_CRITICAL(&mux);
        const uint32_t now = static_cast<uint32_t>(esp_timer_get_time() / 1000);
        const char *error = nullptr;
        if (!state.known || !state.closed || !state.rawClosed || !readClosed() ||
            now - state.changedAt < Config::HALL_DEBOUNCE_MS) {
            error = "Pintu belum tertutup stabil";
        } else if (gpio_set_level(output, off) != ESP_OK) {
            error = "GPIO relay gagal";
        } else {
            // Pertahankan jeda pulsa sebelumnya meskipun pulsa dihentikan lebih awal.
            state.energised = false;
        }
        portEXIT_CRITICAL(&mux);
        return error;
    }

    const char *unlock(bool direct = false) {
        if (!ready) return "Timer atau GPIO belum siap";
        portENTER_CRITICAL(&mux);
        const char *error = waiting && !direct ? "Menunggu penutupan pintu" :
            startPulse(static_cast<uint32_t>(esp_timer_get_time()/1000), direct);
        portEXIT_CRITICAL(&mux);
        return error;
    }

    bool next(DoorReading &reading) {
        return ready && xQueueReceive(events, &reading, 0) == pdTRUE;
    }
    bool snapshot(DoorReading &reading, bool &active) {
        portENTER_CRITICAL(&mux);
        bool valid = state.known;
        reading = {state.closed, esp_timer_get_time()};
        active = state.energised;
        portEXIT_CRITICAL(&mux);
        return valid;
    }
};
