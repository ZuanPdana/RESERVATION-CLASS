#pragma once

#include <stdint.h>
#include <string.h>

const char keys[4][4] = {
    {'D', '#', '0', '*'},
    {'C', '9', '8', '7'},
    {'B', '6', '5', '4'},
    {'A', '3', '2', '1'}
};

// Baris P0–P3 digerakkan LOW bergantian. Kolom P4–P7 dilepas HIGH.
// Hasil 0 = dilepas, '!' = lebih dari satu tombol, false = galat I2C.
template <class Expander>
bool scanKeypad(Expander &port, char &key) {
    key = 0;
    bool ok = true;
    for (uint8_t row = 0; row < 4; ++row) {
        port.write8(static_cast<uint8_t>(~(1U << row)));
        if (port.lastError() != 0) {
            ok = false;
            break;
        }
        delayMicroseconds(100);
        const uint8_t data = port.read8();
        if (port.lastError() != 0) {
            ok = false;
            break;
        }
        for (uint8_t col = 0; col < 4; ++col) {
            if ((data & (1U << (col + 4))) == 0) {
                key = key ? '!' : keys[row][col];
            }
        }
    }
    port.write8(0xFF);
    return port.lastError() == 0 && ok;
}

class KeyFilter {
    char sample = 0;
    bool released = false;
    uint32_t changedAt = 0;

public:
    // Hanya terima tekanan baru setelah tombol sebelumnya benar-benar dilepas.
    char update(char key, uint32_t now, uint32_t debounceMs) {
        if (key != sample) {
            sample = key;
            changedAt = now;
        }
        if (now - changedAt < debounceMs) return 0;
        if (!sample) {
            released = true;
            return 0;
        }
        if (!released) return 0;
        released = false;
        return sample;
    }
};

struct KeypadInput {
    char digits[7] = {};
    uint8_t count = 0;
    uint32_t lastKeyAt = 0;
    bool invalid = false;

    void clear() {
        memset(digits, 0, sizeof(digits));
        count = 0;
        invalid = false;
    }

    bool expired(uint32_t now, uint32_t limit) const {
        return (count || invalid) && now - lastKeyAt >= limit;
    }

    // Hasil "enter" atau "code" hanya ketika # ditekan pada input yang sah.
    const char *press(char key, uint32_t now) {
        lastKeyAt = now;
        if (key == 'A') {
            clear();
        } else if (invalid) {
            return nullptr;
        } else if (key >= '0' && key <= '9') {
            if (count == 6) invalid = true;
            else digits[count++] = key;
        } else if (key == '*') {
            if (count) digits[--count] = 0;
        } else if (key == '#') {
            if (count == 0) return "enter";
            if (count == 6) return "code";
        } else if (key == '!') {
            invalid = true;
        }
        return nullptr;
    }
};
