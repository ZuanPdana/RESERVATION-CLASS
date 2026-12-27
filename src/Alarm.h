#pragma once
#include <stdint.h>

// UTC hanya untuk sinkronisasi. Pulsa dan jeda memakai waktu monotonik.
struct Alarm {
    int64_t issued = 0, pending = 0, due = 0, last = 0;
    int64_t toneUntil = 0, repeatAt = 0;
    bool output = false;

    void finish(int64_t end, int64_t when, bool open) {
        if (end <= last) return;
        last = end;
        toneUntil = when + Config::END_TONE_MS;
        repeatAt = open ? when + Config::OPEN_LIMIT_MS : 0;
    }
    void advance(int64_t ms, bool open) {
        if (pending && ms >= due) {
            finish(pending, due, open);
            pending = 0;
        }
        if (!open) repeatAt = 0;
    }
    void sync(int64_t stamp, int64_t next, int64_t previous, int64_t utcMs,
              int64_t ms, bool open) {
        if (stamp <= issued || stamp > utcMs + 3000 || utcMs - stamp > 15000) return;
        issued = stamp;
        if (previous && previous <= utcMs && utcMs - previous < Config::END_TONE_MS)
            finish(previous, ms, open);
        if (next && next <= utcMs && utcMs - next < Config::END_TONE_MS)
            finish(next, ms, open);
        pending = next > utcMs && next > last ? next : 0;
        if (pending) {
            due = ms + next - utcMs;
            repeatAt = 0; // Sesi baru membatalkan alarm berulang sesi lama.
        }
    }
    bool tick(int64_t ms, bool open) {
        advance(ms, open);
        return ms < toneUntil || (repeatAt && ms >= repeatAt &&
               ((ms - repeatAt) / Config::BEEP_MS) % 2 == 0);
    }
};
