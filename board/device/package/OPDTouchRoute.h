// SPDX-License-Identifier: BSD-2-Clause-Patent
// 22G100 IOHIDEventServiceUserClient DebugState. No contact data in the counters.
#pragma once
#include <stdint.h>

namespace opdroute {
inline const char *findTag(const char *text, const char *key) {
    return strnstr(text, key, strlen(text));
}
enum Owner : unsigned { None, Unknown, Other, HID, BB };
inline Owner creator(const char *name) {
    // IOCopyLogNameForPID emits "pid N, name". Match the entire process name.
    if (!name) return Unknown;
    if (!strncmp(name, "pid ", 4)) {
        name += 4;
        if (*name < '0' || *name > '9') return Unknown;
        while (*name >= '0' && *name <= '9') ++name;
        if (strncmp(name, ", ", 2)) return Unknown;
        name += 2;
    }
    if (!strcmp(name, "backboardd")) return BB;
    if (!strcmp(name, "hidd")) return HID;
    return *name ? Other : Unknown;
}

// OSSerialize::text() is NUL terminated. Only accept the integer form emitted
// by OSNumber. A missing counter is zero on an unused queue. A missing queue,
// an invalid number, or a reference instead of an integer is not a reading.
inline bool number(const char *xml, const char *key, uint64_t &value, bool optional = false) {
    const char *p = findTag(xml, key);
    value = 0;
    if (!p) return optional;
    p += strlen(key);
    if (strncmp(p, "<integer ", 9)) return false;
    p += 9;
    while (*p && *p != '>' && *p != '<' && *p != '/') ++p;
    if (strncmp(p, ">0x", 3)) return false;
    p += 3;
    unsigned digits = 0;
    for (; *p && *p != '<'; ++p) {
        if (++digits > 16) return false;
        unsigned d;
        if (*p >= '0' && *p <= '9') d = unsigned(*p - '0');
        else if (*p >= 'a' && *p <= 'f') d = unsigned(*p - 'a') + 10;
        else if (*p >= 'A' && *p <= 'F') d = unsigned(*p - 'A') + 10;
        else return false;
        value = (value << 4) | d;
    }
    return digits && !strncmp(p, "</integer>", 10);
}
struct Queue {
    uint64_t head = 0, tail = 0, attempts = 0, drops = 0, type = 0, notify = 0;
    bool parse(const char *xml) {
        if (!xml) return false;
        const char *q = findTag(xml, "<key>EventQueue</key><dict");
        const char *end = q ? findTag(q, "</dict>") : nullptr;
        const char *h = q ? findTag(q, "<key>head</key>") : nullptr;
        const char *t = q ? findTag(q, "<key>tail</key>") : nullptr;
        return end && h && t && h < end && t < end &&
            number(h, "<key>head</key>", head) && number(t, "<key>tail</key>", tail) &&
            head <= UINT32_MAX && tail <= UINT32_MAX &&
            number(q, "<key>NotificationCount</key>", notify, true) &&
            number(xml, "<key>EnqueueEventCount</key>", attempts, true) &&
            number(xml, "<key>DroppedEventCount</key>", drops, true) &&
            number(xml, "<key>LastEventType</key>", type, true) && drops <= attempts;
    }
};

struct Track {
    uint64_t id = 0, attempts = 0, drops = 0, notify = 0;
    Owner owner = None;
    uint32_t sampled = 0, enqueued = 0, read = 0, lost = 0, missed = 0, ambiguous = 0;
    void observe(uint64_t client, Owner who, const Queue &q) {
        // Never transfer evidence between user clients or across a reset.
        if (client != id || who != owner || q.attempts < attempts || q.drops < drops) {
            *this = Track{};
            id = client;
            owner = who;
        }
        attempts = q.attempts;
        drops = q.drops;
        notify = q.notify;
        // A later empty ring on this same client has passed all previously
        // verified records. A mere head advance could belong to an older item.
        if (q.head == q.tail) read = enqueued;
    }
    void pair(const Queue &before, const Queue &after) {
        ++sampled;
        if (before.attempts == after.attempts && before.tail == after.tail &&
            after.drops == before.drops) ++missed;
        else if (after.attempts != before.attempts + 1 || after.type != 11) ++ambiguous;
        else if (after.drops == before.drops + 1 && before.tail == after.tail) ++lost;
        else if (after.drops == before.drops && after.tail != before.tail) ++enqueued;
        else ++ambiguous;
        observe(id, owner, after);
    }
};
} // namespace opdroute
