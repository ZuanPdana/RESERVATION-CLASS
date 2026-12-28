#pragma once
#include <ArduinoJson.h>
#include <stdint.h>
#include <string.h>
#include <time.h>

// Waktu UTC Laravel toIso8601ZuluString(). configTime(0,0,...) memakai zona UTC.
inline time_t parseZulu(const char *value) {
    if (!value || strlen(value) != 20) return 0;
    struct tm t = {};
    const char *end = strptime(value, "%Y-%m-%dT%H:%M:%SZ", &t);
    if (!end || *end) return 0;
    time_t epoch = mktime(&t);
    char check[24];
    if (epoch < 1704067200 || !gmtime_r(&epoch, &t) ||
        !strftime(check, sizeof(check), "%Y-%m-%dT%H:%M:%SZ", &t) ||
        strcmp(value, check) != 0) return 0;
    return epoch;
}

inline bool commandUuid(const char *value) {
    if (!value || strlen(value) != 36) return false;
    for (unsigned i = 0; i < 36; ++i) {
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (value[i] != '-') return false;
        } else if (!strchr("0123456789abcdefABCDEF", value[i])) return false;
    }
    return true;
}

struct ManualCommand {
    char id[37] = {};
    uint32_t finishId = 0;
    bool lockRequested = false;
    time_t issued = 0;
    time_t expires = 0;
    const char *error = nullptr;

    bool decode(const char *payload, size_t length, uint32_t revision) {
        if (!payload || !length || length > 768) return false;
        StaticJsonDocument<1024> doc;
        if (deserializeJson(doc, payload, length)) return false;
        const char *uuid = doc["command_id"] | "";
        if (!commandUuid(uuid)) return false;
        memcpy(id, uuid, sizeof(id));
        issued = parseZulu(doc["issued_at"] | "");
        expires = parseZulu(doc["expires_at"] | "");
        error = nullptr;
        finishId = doc["action"] == "finish_reservation" && doc["reservation_id"].is<uint32_t>()
            ? doc["reservation_id"].as<uint32_t>() : 0;
        lockRequested = doc["action"] == "lock";
        if (!finishId && !lockRequested && doc["action"] != "unlock") error = "Aksi tidak didukung";
        else if (!doc["pairing_revision"].is<uint32_t>() || revision == 0 ||
                 doc["pairing_revision"].as<uint32_t>() != revision)
            error = "Revisi pasangan tidak sesuai";
        else if (!issued || expires <= issued || expires - issued > 5)
            error = "Format atau masa berlaku perintah salah";
        return true;
    }
};

// Satu perintah per detik penerbitan. Riwayat tetap ada selama sambung ulang.
// Jeda awal minimal 5 detik melampaui umur perintah dari sebelum reboot.
struct CommandGuard {
    time_t latest = 0;
    char lastId[37] = {};
    const char *check(const ManualCommand &cmd, time_t now, time_t sessionSince, int64_t uptimeUs) {
        if (cmd.error) return cmd.error;
        if (uptimeUs < 5000000LL || !sessionSince || cmd.issued < sessionSince ||
            now < cmd.issued || now >= cmd.expires) return "Perintah di luar waktu berlaku";
        if (cmd.issued <= latest || !strcmp(lastId, cmd.id)) return "Perintah berulang atau lama";
        latest = cmd.issued;
        memcpy(lastId, cmd.id, sizeof(lastId));
        return nullptr;
    }
};
