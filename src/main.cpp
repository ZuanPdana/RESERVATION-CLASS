#include <Arduino.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <PCF8574.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <MQTT.h>
#include <ArduinoJson.h>
#include <esp_random.h>
#include <time.h>

#include "Config.h"
#include "RootCA.h"
#include "KeypadInput.h"
#include "Protocol.h"
#include "DoorHardware.h"
#include "ManualCommand.h"
#include <sys/time.h>

DoorHardware door;
ManualCommand manual, finishRequest, currentFinish;
bool finishQueued = false;
int64_t lastSchedule = 0;
uint32_t activeBooking = 0;
CommandGuard guard;
bool manualPending = false;
bool keypadGranted = false;
bool refreshDoor = true;
bool lastOutput = false;
int64_t lastObservationUs = -1;
uint32_t lastSensorReport = 0;
time_t connectedSince = 0;

PCF8574 keypad(Config::I2C_ADDRESS);
WiFiClientSecure tls;
MQTTClient mqtt(1024);
KeyFilter keyFilter;
KeypadInput input;
PendingRequest pending;

const String clientId = String("device-") + Config::DEVICE_ID;
const String prefix = String("rooms/v1/devices/") + Config::DEVICE_ID;
const String requestTopic = prefix + "/access/request";
const String resultTopic = prefix + "/access/result";
const String eventTopic = prefix + "/event";
const String commandTopic = prefix + "/command";
const String scheduleTopic = prefix + "/schedule";
const String ackTopic = prefix + "/ack";
const String presenceTopic = prefix + "/presence";

bool networkEnabled = false;
bool ntpStarted = false;
bool sessionReady = false;
bool keypadReady = false;
uint32_t lastHeartbeat = 0;
uint32_t lastWifiAttempt = 0;
uint32_t lastMqttAttempt = 0;
uint32_t lastKeypadAttempt = 0;
bool firstConnect = true;

LiquidCrystal_I2C lcd(Config::LCD_ADDRESS, 16, 2);
bool lcdReady = false;
const char *notice = nullptr;
uint32_t noticeAt = 0;

void showNotice(const char *text) {
    notice = text;
    noticeAt = millis();
}

void lcdLine(uint8_t row, const char *text) {
    static char previous[2][17] = {};
    char line[17];
    snprintf(line, sizeof(line), "%-16.16s", text);
    if (!strcmp(previous[row], line)) return;
    lcd.setCursor(0, row);
    lcd.print(line);
    memcpy(previous[row], line, sizeof(line));
}

void serviceDisplay() {
    if (!lcdReady) return;
    DoorReading reading;
    bool active;
    const bool known = door.snapshot(reading, active);
    char header[17];
    snprintf(header, sizeof(header), "%.7s %s", Config::DEVICE_ID,
             Config::BENCH_TEST ? "Uji" : sessionReady ? "Online" : "Offline");
    lcdLine(0, header);
    if (active) lcdLine(1, "Silakan buka");
    else if (known && !reading.closed) lcdLine(1, "Pintu terbuka");
    else if (!keypadReady) lcdLine(1, "Cek keypad");
    else if (pending.active()) lcdLine(1, "Memeriksa...");
    else if (input.invalid) lcdLine(1, "A untuk reset");
    else if (input.count) {
        char masked[17];
        snprintf(masked, sizeof(masked), "Kode: %.*s", int(input.count), "******");
        lcdLine(1, masked);
    } else if (notice && millis() - noticeAt < 2500) lcdLine(1, notice);
    else {
        notice = nullptr;
        lcdLine(1, sessionReady ? "Kode / # masuk" : "Akses lokal");
    }
}

bool validConfiguration() {
    const size_t length = strlen(Config::DEVICE_ID);
    if (length < 1 || length > 64) return false;
    for (size_t i = 0; i < length; ++i) {
        char c = Config::DEVICE_ID[i];
        if (!isalnum(static_cast<unsigned char>(c)) && c != '_' && c != '-') return false;
    }
    String host(Config::MQTT_HOST);
    host.toLowerCase();
    if (host.endsWith(".")) host.remove(host.length() - 1);
    if (host == "broker.emqx.io") {
        Serial.println("Broker publik diblokir untuk menjaga kerahasiaan kode.");
        return false;
    }
    return host.length() > 0 && host != "host_emqx_anda" &&
           host.indexOf('/') < 0 && host.indexOf(':') < 0 &&
           strlen(Config::WIFI_SSID) > 0 && strcmp(Config::WIFI_SSID, "WIFI_SSID") != 0 &&
           strlen(Config::MQTT_PASSWORD) > 0 &&
           strcmp(Config::MQTT_PASSWORD, "PASSWORD_MQTT_PERANGKAT") != 0;
}

bool utcNow(char *out, size_t length) {
    const time_t now = time(nullptr);
    struct tm utc;
    return now >= 1704067200 && gmtime_r(&now, &utc) &&
           strftime(out, length, "%Y-%m-%dT%H:%M:%SZ", &utc);
}

void onMessage(MQTTClient *, char topic[], char payload[], int length) {
    // Callback dapat dipanggil saat menunggu PUBACK.
    // Jangan pernah memanggil publish di dalam callback.
    if (!topic || !payload || length <= 0) return;
    if (scheduleTopic == topic) {
        StaticJsonDocument<512> doc;
        if (length > 384 || deserializeJson(doc, payload, length) ||
            doc["pairing_revision"] != Config::PAIRING_REVISION ||
            !doc["issued_ms"].is<int64_t>() || !doc["end_ms"].is<int64_t>() ||
            !doc["previous_ms"].is<int64_t>()) return;
        struct timeval tv;
        if (gettimeofday(&tv, nullptr) || tv.tv_sec < 1704067200) return;
        const int64_t utc = int64_t(tv.tv_sec) * 1000 + tv.tv_usec / 1000;
        const int64_t stamp = doc["issued_ms"], end = doc["end_ms"], prev = doc["previous_ms"];
        if (stamp <= 0 || stamp > utc + 3000 || prev < 0 || prev > stamp ||
            (end && (end <= stamp || end > 4102444800000LL))) return;
        if (stamp <= lastSchedule || utc - stamp > 15000) return;
        lastSchedule = stamp;
        activeBooking = doc["active_id"] | 0U;
        if (end && !activeBooking) activeBooking = UINT32_MAX;
        if (end) {
            finishQueued = false;
            currentFinish = ManualCommand();
        }
        door.schedule(stamp, end, prev, utc);
        return;
    }
    if (!sessionReady) return;
    if (commandTopic == topic) {
        ManualCommand received;
        if (received.decode(payload, length, Config::PAIRING_REVISION)) {
            if (received.finishId && !received.error) {
                finishRequest = received;
                finishQueued = true;
            } else if (received.finishId && received.error) {
                Serial.printf("Perintah penyelesaian ditolak: %s.\n", received.error);
            } else if (!received.finishId && !manualPending && strcmp(received.id, guard.lastId) != 0) {
                manual = received;
                manualPending = true;
            }
        }
        return;
    }
    if (resultTopic != topic) return;
    bool allowed = false;
    const char *result = pending.acceptResult(payload, length, millis(),
                                              Config::RESPONSE_TIMEOUT_MS, allowed);
    if (result) {
        keypadGranted = allowed;
        if (!allowed) showNotice("Akses ditolak");
        Serial.println(result);
        if (pending.reason[0]) Serial.println(pending.reason);
    }
}

void dropSession() {
    if (sessionReady) Serial.println("Koneksi hilang. Input dibersihkan.");
    sessionReady = false;
    manualPending = keypadGranted = finishQueued = false;
    lastSchedule = 0;
    refreshDoor = true;
    connectedSince = 0;
    input.clear();
    pending.cancel();
    tls.stop();
    lastMqttAttempt = millis();
}

bool sendHeartbeat() {
    char utc[24];
    if (!utcNow(utc, sizeof(utc))) return false;
    StaticJsonDocument<256> doc;
    doc["state"] = "online";
    doc["heartbeat_at"] = utc;
    doc["client_id"] = clientId.c_str();
    char message[224];
    serializeJson(doc, message, sizeof(message));
    if (!mqtt.publish(presenceTopic, message, false, 1)) return false;
    lastHeartbeat = millis();
    return true;
}

void connectBroker() {
    firstConnect = false;
    input.clear();
    Serial.printf("Menghubungkan MQTT TLS sebagai %s...\n", clientId.c_str());
    if (!mqtt.connect(clientId.c_str(), clientId.c_str(), Config::MQTT_PASSWORD)) {
        Serial.printf("Gagal tersambung. MQTT=%d, CONNACK=%d\n",
                      static_cast<int>(mqtt.lastError()), static_cast<int>(mqtt.returnCode()));
        if (mqtt.lastError() == LWMQTT_CONNECTION_DENIED) {
            if (mqtt.returnCode() == LWMQTT_NOT_AUTHORIZED ||
                mqtt.returnCode() == LWMQTT_BAD_USERNAME_OR_PASSWORD) {
                Serial.printf("Broker menolak autentikasi/otorisasi. Username dan client ID: %s\n",
                              clientId.c_str());
                Serial.println("Periksa password perangkat dan aturan autentikasi EMQX.");
            }
        } else if (mqtt.lastError() == LWMQTT_NETWORK_FAILED_CONNECT) {
            char detail[128] = {};
            if (tls.lastError(detail, sizeof(detail))) Serial.println(detail);
        }
        dropSession();
        return;
    }
    connectedSince = time(nullptr);
    if (!mqtt.subscribe(resultTopic, 1) || !mqtt.subscribe(commandTopic, 1) ||
        !mqtt.subscribe(scheduleTopic, 1) || !sendHeartbeat()) {
        Serial.println("Gagal berlangganan/kirim heartbeat. Periksa ACL EMQX.");
        dropSession();
        return;
    }
    refreshDoor = true;
    sessionReady = true;
    Serial.printf("MQTT siap. Menunggu Laravel di %s\n", resultTopic.c_str());
}

void serviceNetwork() {
    if (!networkEnabled) return;
    if (WiFi.status() != WL_CONNECTED) {
        if (sessionReady) dropSession();
        if (millis() - lastWifiAttempt >= 15000) {
            lastWifiAttempt = millis();
            WiFi.reconnect();
        }
        return;
    }
    if (!ntpStarted) {
        Serial.println("Wi-Fi tersambung. Sinkronisasi waktu NTP...");
        configTime(0, 0, "pool.ntp.org", "time.google.com", "time.cloudflare.com");
        ntpStarted = true;
    }
    if (time(nullptr) < 1704067200) return;
    if (!sessionReady) {
        if (firstConnect || millis() - lastMqttAttempt >= 5000) connectBroker();
        return;
    }
    if (!mqtt.loop()) {
        dropSession();
        return;
    }
    if (millis() - lastHeartbeat >= Config::HEARTBEAT_MS && !sendHeartbeat()) {
        dropSession();
    }
}

void randomId(char *dest, size_t capacity) {
    snprintf(dest, capacity, "%08lx%08lx%08lx%08lx",
             (unsigned long)esp_random(), (unsigned long)esp_random(),
             (unsigned long)esp_random(), (unsigned long)esp_random());
}

bool reportSensor(const DoorReading &reading) {
    // Rujuk waktu pengamatan, walau loop sempat menunggu PUBACK.
    struct timeval tv;
    if (gettimeofday(&tv, nullptr) != 0 || tv.tv_sec < 1704067200) return false;
    const int64_t lagUs = esp_timer_get_time() - reading.atUs;
    const int64_t atMs = (int64_t(tv.tv_sec) * 1000000 + tv.tv_usec - lagUs) / 1000;
    const time_t sec = atMs / 1000;
    struct tm utc;
    char stamp[32], id[33], payload[236];
    if (!gmtime_r(&sec, &utc) || !strftime(stamp, sizeof(stamp), "%Y-%m-%dT%H:%M:%S", &utc))
        return false;
    snprintf(stamp+19, sizeof(stamp)-19, ".%03dZ", int(atMs % 1000));
    randomId(id, sizeof(id));
    StaticJsonDocument<320> doc;
    doc["event_id"] = id;
    doc["event_type"] = "sensor_change";
    doc["sensor_change"] = reading.closed ? "closed" : "open";
    doc["observed_at"] = stamp;
    if (doc.overflowed() || measureJson(doc) >= sizeof(payload)) return false;
    serializeJson(doc, payload, sizeof(payload));
    if (!mqtt.publish(eventTopic, payload, false, 1)) return false;
    lastObservationUs = reading.atUs;
    lastSensorReport = millis();
    return true;
}

void serviceDoor() {
    DoorReading latest;
    bool active = false;
    // Tampilkan transisi lokal walaupun kredensial belum diatur.
    DoorReading event;
    if (door.next(event)) {
        Serial.println(event.closed ? "Hall: PINTU TERTUTUP" : "Hall: PINTU TERBUKA");
        if (sessionReady && !refreshDoor && event.atUs > lastObservationUs && !reportSensor(event)) {
            dropSession();
            return;
        }
        if (!refreshDoor) return;
    }
    if (!door.snapshot(latest, active)) return;
    if (active != lastOutput) {
        Serial.println(active ? "Relay: ON" : "Relay: OFF");
        lastOutput = active;
    }
    if (!sessionReady) return;
    if (refreshDoor || millis() - lastSensorReport >= Config::SENSOR_REFRESH_MS) {
        if (!reportSensor(latest)) dropSession();
        else refreshDoor = false;
    }
}

const char *pulseRelay(bool direct = false) {
    const char *error = door.unlock(direct);
    if (error) showNotice("Belum bisa buka");
    if (error) Serial.printf("Relay tidak diaktifkan: %s.\n", error);
    else {
        lastOutput = true;
        Serial.println("Relay: ON (pulsa buka kunci)");
    }
    return error;
}

void serviceFinish() {
    if (door.takeRelayFault()) Serial.println("Kontrol GPIO relay gagal.");
    if (!sessionReady) return;
    if (finishQueued) {
        finishQueued = false;
        const time_t now = time(nullptr);
        if (!activeBooking && lastSchedule && now * 1000LL - lastSchedule <= 20000 &&
            finishRequest.issued >= connectedSince && finishRequest.issued <= now &&
            now < finishRequest.expires) {
            if (door.requestFinish(finishRequest.finishId)) {
                currentFinish = finishRequest;
                keypadGranted = false;
                pending.cancel();
                input.clear();
            } else Serial.println("Perintah penyelesaian lama atau perangkat belum siap.");
        } else {
            Serial.println("Perintah penyelesaian ditolak: jadwal atau waktu tidak sah.");
        }
    }
    DoorReading reading;
    uint32_t version;
    const ManualCommand command = currentFinish;
    if (!door.finishReading(command.finishId, reading, version)) return;
    if (reading.closed && reading.atUs > lastObservationUs) {
        if (!reportSensor(reading)) {
            Serial.println("Gagal mengirim status pintu tertutup.");
            dropSession();
            return;
        }
        DoorReading latest;
        uint32_t latestVersion;
        if (!door.finishReading(command.finishId, latest, latestVersion) ||
            !latest.closed || latestVersion != version ||
            strcmp(currentFinish.id, command.id) != 0) return;
    }
    struct timeval tv;
    if (gettimeofday(&tv, nullptr) || tv.tv_sec < 1704067200) {
        Serial.println("Gagal membaca waktu ACK.");
        return;
    }
    StaticJsonDocument<512> ack;
    ack["action"] = "finish_reservation";
    ack["reservation_id"] = command.finishId;
    ack["pairing_revision"] = Config::PAIRING_REVISION;
    ack["command_id"] = command.id;
    ack["observed_ms"] = int64_t(tv.tv_sec) * 1000 + tv.tv_usec / 1000;
    ack["sensor_change"] = reading.closed ? "closed" : "open";
    ack[reading.closed ? "executed" : "accepted"] = true;
    if (reading.closed) ack["relay_off"] = true;
    char packet[400];
    if (ack.overflowed() || measureJson(ack) >= sizeof(packet)) {
        Serial.println("ACK penyelesaian terlalu besar.");
        return;
    }
    serializeJson(ack, packet, sizeof(packet));
    if (!mqtt.publish(ackTopic, packet, false, 1)) dropSession();
    else door.finishAcknowledged(command.finishId, version);
}

void serviceAccess() {
    if (!sessionReady) return;
    if (!mqtt.connected() || WiFi.status() != WL_CONNECTED) {
        dropSession();
        return;
    }
    // Dahulukan lock agar keputusan keypad yang tertunda tidak membuka kembali pintu.
    if (keypadGranted && !(manualPending && manual.lockRequested)) {
        keypadGranted = false;
        if (millis() - pending.sentAt < Config::RESPONSE_TIMEOUT_MS) pulseRelay();
        else Serial.println("Keputusan sudah terlambat.");
    }
    if (!manualPending) return;
    const ManualCommand command = manual;
    manualPending = false;
    const char *reason = guard.check(command, time(nullptr), connectedSince, esp_timer_get_time());
    if (!reason && command.lockRequested) {
        keypadGranted = false;
        pending.cancel();
        input.clear();
        reason = door.lock();
        refreshDoor = true;
        if (!reason) Serial.println("LOCK: relay OFF, sensor pintu tertutup.");
    } else if (!reason) {
        reason = pulseRelay(true);
    }
    if (reason) Serial.printf("Perintah ditolak: %s.\n", reason);

    // Laravel DeviceTelemetry::ack mencatat pulsa. Posisi berasal dari Hall.
    StaticJsonDocument<256> ack;
    ack["command_id"] = command.id;
    ack[reason ? "rejected" : "executed"] = true;
    ack["reason"] = reason ? reason : (command.lockRequested
        ? "Relay OFF, pintu tertutup. Posisi baut tidak diketahui."
        : "Pulsa buka kunci dimulai");
    char packet[224];
    serializeJson(ack, packet, sizeof(packet));
    if (!mqtt.publish(ackTopic, packet, false, 1)) dropSession();
}

void submitRequest(const char *type) {
    char utc[24];
    if (!sessionReady || !mqtt.connected() || !utcNow(utc, sizeof(utc))) {
        showNotice("Belum terhubung");
        Serial.println("Belum tersambung. Input tidak dikirim.");
        return;
    }
    // Hindari menghabiskan kode sekali pakai saat pintu sudah terbuka.
    if (const char *reason = door.blocked()) {
        showNotice("Tunggu sebentar");
        Serial.printf("Permintaan tidak dikirim: %s.\n", reason);
        return;
    }
    // Pasang ID sebelum publish karena callback dapat terjadi selama menunggu PUBACK.
    randomId(pending.id, sizeof(pending.id));
    char payload[224];
    const size_t length = encodeRequest(payload, sizeof(payload), pending.id,
                                        type, input.digits, utc);
    pending.sentAt = millis();
    Serial.printf("Permintaan %s ke Laravel, ID=%s\n", type, pending.id);
    const bool ok = length > 0 &&
        mqtt.publish(requestTopic.c_str(), payload, static_cast<int>(length), false, 1);
    memset(payload, 0, sizeof(payload));
    if (!ok) {
        Serial.println("Pengiriman tidak terkonfirmasi. Tanpa kirim ulang otomatis.");
        dropSession();
    }
}

void processKey(char key) {
    if (pending.active() || keypadGranted) {
        Serial.println("Tunggu balasan Laravel.");
        return;
    }
    const char *type = input.press(key, millis());
    if (type) {
        submitRequest(type);
        input.clear();
    } else if (input.invalid) {
        Serial.println("Input tidak valid. Tekan A untuk mengulang.");
    } else if (key == '#') {
        Serial.println("Lengkapi 6 digit atau tekan A untuk reset.");
    } else if (key == 'A' || key == '*' || (key >= '0' && key <= '9')) {
        Serial.printf("Input: %u/6 digit\n", static_cast<unsigned>(input.count));
    }
}

void initKeypad() {
    lastKeypadAttempt = millis();
    keypadReady = keypad.begin(0xFF) && keypad.lastError() == 0;
    keyFilter = KeyFilter();
    Serial.printf("PCF8574 0x%02X: %s\n", Config::I2C_ADDRESS,
                  keypadReady ? "siap" : "tidak terdeteksi, periksa kabel/alamat");
}

void serviceKeypad() {
    if (!keypadReady) {
        if (millis() - lastKeypadAttempt >= 3000) initKeypad();
        return;
    }
    char rawKey;
    if (!scanKeypad(keypad, rawKey)) {
        input.clear();
        keypadReady = false;
        lastKeypadAttempt = millis();
        Serial.println("I2C terputus. Input dibersihkan.");
        return;
    }
    const char key = keyFilter.update(rawKey, millis(), Config::DEBOUNCE_MS);
    if (key) processKey(key);
}

void setup() {
    const bool ready = door.begin();
    Serial.begin(115200);
    if (!ready) {
        Serial.println("Inisialisasi GPIO/timer gagal. Kontrol akses dinonaktifkan.");
        return;
    }
    Serial.printf("Hall GPIO%d, relay GPIO%d OFF, pulsa %lu ms.\n",
                  Config::HALL_PIN, Config::RELAY_PIN, (unsigned long)Config::UNLOCK_MS);
    Wire.begin(Config::I2C_SDA, Config::I2C_SCL, 100000);
    initKeypad();
    Wire.beginTransmission(Config::LCD_ADDRESS);
    lcdReady = Wire.endTransmission() == 0;
    if (lcdReady) {
        lcd.init();
        lcd.backlight();
        serviceDisplay();
    }
    Serial.printf("LCD 0x%02X: %s, tombol keluar GPIO%d\n", Config::LCD_ADDRESS,
                  lcdReady ? "siap" : "tidak terdeteksi", Config::EXIT_PIN);
    Serial.println("# = Enter/kirim, * = hapus satu, A = reset.");
    if (Config::BENCH_TEST) {
        Serial.println("UJI MEJA. Jaringan mati. U untuk relay tanpa solenoid, B untuk simulasi akhir reservasi.");
        return;
    }
    networkEnabled = validConfiguration();
    if (!networkEnabled) {
        Serial.println("Mode lokal. Tombol keluar aktif. Periksa Config.h untuk akses web.");
        return;
    }
    tls.setCACert(rootCA);
    tls.setHandshakeTimeout(12);
    mqtt.begin(Config::MQTT_HOST, Config::MQTT_PORT, tls);
    mqtt.setOptions(60, true, 3000);
    mqtt.setWill(presenceTopic.c_str(), "{\"state\":\"offline\"}", false, 1);
    mqtt.onMessageAdvanced(onMessage);
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);
    WiFi.begin(Config::WIFI_SSID, Config::WIFI_PASSWORD);
    lastWifiAttempt = millis();
    Serial.println("Menghubungkan Wi-Fi...");
}

void loop() {
    if (Config::BENCH_TEST && Serial.available()) {
        const int key = Serial.read();
        if (key == 'U') pulseRelay();
        if (key == 'B') {
            const int64_t ms = esp_timer_get_time() / 1000 + 1;
            door.schedule(ms, 0, ms, ms);
        }
    }
    serviceNetwork();
    serviceFinish();
    serviceAccess();
    serviceDoor();
    const uint32_t now = millis();
    if (pending.expired(now, Config::RESPONSE_TIMEOUT_MS)) {
        pending.cancel();
        showNotice("Waktu habis");
        Serial.println("Tidak ada balasan. Periksa mqtt:subscribe, ID perangkat dan ACL.");
    }
    if (input.expired(now, Config::INPUT_TIMEOUT_MS)) {
        input.clear();
        Serial.println("Waktu input habis.");
    }
    serviceKeypad();
    serviceDisplay();
    yield();
}
