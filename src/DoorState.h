#pragma once
#include <stdint.h>

// Logika murni. Semua selisih waktu tetap benar saat millis() kembali ke nol.
struct DoorState {
    bool sampled = false;
    bool rawClosed = false;
    bool known = false;
    bool closed = false;
    bool energised = false;
    bool manualPulse = false;
    bool cooling = false;
    uint32_t changedAt = 0;
    uint32_t pulseAt = 0;

    // true hanya saat posisi stabil pertama atau perubahan posisi stabil.
    bool sample(bool reading, uint32_t now, uint32_t debounce, uint32_t duration,
                uint32_t cooldown) {
        if (!sampled || reading != rawClosed) {
            sampled = true;
            rawClosed = reading;
            changedAt = now;
        }
        const bool changed = (!known || rawClosed != closed) && now - changedAt >= debounce;
        if (changed) {
            known = true;
            closed = rawClosed;
        }
        if (energised && ((!manualPulse && !closed) || now - pulseAt >= duration)) energised = false;
        if (cooling && now - pulseAt >= cooldown) cooling = false;
        return changed;
    }

    // Input sesaat juga harus sesuai pembacaan stabil.
    const char *blocked(bool reading, uint32_t now, uint32_t debounce) const {
        if (!known || now - changedAt < debounce || rawClosed != reading || closed != reading)
            return "Sensor belum stabil";
        if (!closed) return "Pintu sudah terbuka";
        if (energised || cooling) return "Relay masih aktif atau dalam jeda";
        return nullptr;
    }

    const char *start(bool reading, uint32_t now, uint32_t debounce, bool direct = false) {
        if (direct) {
            if (energised || cooling) return "Relay masih aktif atau dalam jeda";
        } else if (const char *why = blocked(reading, now, debounce)) return why;
        manualPulse = direct;
        pulseAt = now;
        cooling = energised = true;
        return nullptr;
    }
};
