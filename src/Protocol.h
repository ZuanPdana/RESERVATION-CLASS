#pragma once

#include <ArduinoJson.h>
#include <string.h>
#include <stdint.h>

// Format ini mengikuti AccessService::evaluateKeypadRequest() pada Laravel.
inline size_t encodeRequest(char *out, size_t capacity, const char *id,
                            const char *type, const char *digits, const char *utc) {
    StaticJsonDocument<256> message;
    message["request_id"] = id;
    message["type"] = type;
    message["device_time"] = utc;
    if (strcmp(type, "code") == 0) message["digits"] = digits;
    if (message.overflowed() || measureJson(message) >= capacity) return 0;
    return serializeJson(message, out, capacity);
}

struct PendingRequest {
    char id[33] = {};
    uint32_t sentAt = 0;
    char reason[128] = {};

    bool active() const { return id[0] != 0; }
    void cancel() { id[0] = 0; }
    bool expired(uint32_t now, uint32_t timeout) const {
        return active() && now - sentAt >= timeout;
    }

    // Abaikan pesan terlambat dan hasil untuk permintaan lain.
    const char *acceptResult(const char *json, size_t length, uint32_t now, uint32_t timeout,
                             bool &allowed) {
        allowed = false;
        if (!active() || expired(now, timeout) || length == 0 || length > 768) return nullptr;
        StaticJsonDocument<1024> doc;
        if (deserializeJson(doc, json, length)) return nullptr;
        if (doc["request_id"] != id || !doc["decision"].is<const char *>()) return nullptr;
        cancel();
        reason[0] = 0;
        // Laravel mengirim alasan singkat. Saring angka dan karakter kontrol
        // agar tidak mencetak PIN atau isi paket MQTT mentah ke Serial.
        const char *message = doc["reason"] | "";
        const size_t size = strlen(message);
        if (size < sizeof(reason) &&
            strspn(message, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ .,-") == size) {
            memcpy(reason, message, size + 1);
        }
        if (doc["decision"] == "allow") {
            allowed = true;
            return "AKSES DIIZINKAN";
        }
        if (doc["decision"] == "duplicate") return "Permintaan sudah diproses.";
        if (doc["decision"] == "deny") return "AKSES DITOLAK";
        return "Respons Laravel tidak dikenali.";
    }
};
