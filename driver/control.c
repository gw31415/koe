// HAL crosses the process boundary with a CFPropertyList. The audio thread
// only sees a single packed pair of Float32 values, or OFF.
#include <CoreFoundation/CoreFoundation.h>
#include <mach/mach_time.h>
#include <math.h>
#include <stdatomic.h>
#include <stdint.h>
#include <string.h>

typedef struct {
    _Atomic uint64_t pair;
    _Atomic uint64_t expires;
} Control;

_Static_assert(sizeof(Control) == 16 && ATOMIC_LLONG_LOCK_FREE == 2, "driver control layout");
#define OFF UINT64_MAX

uint64_t koe_current(Control *c) {
    if (mach_absolute_time() >= atomic_load(&c->expires)) return OFF;
    return atomic_load(&c->pair);
}

CFDataRef koe_copy_mix(Control *c) {
    uint64_t pair = koe_current(c);
    return CFDataCreate(NULL, (const UInt8 *)&pair, pair == OFF ? 0 : sizeof pair);
}

// Empty data ends the session. A crashed controller must not leave it active.
int32_t koe_set_mix(Control *c, CFTypeRef data) {
    if (!data || CFGetTypeID(data) != CFDataGetTypeID()) return -1;
    uint64_t before = koe_current(c);
    CFIndex n = CFDataGetLength(data);
    if (!n) {
        atomic_store(&c->expires, 0);
        return before != OFF;
    }
    float values[2];
    if (n != sizeof values) return -1;
    memcpy(values, CFDataGetBytePtr(data), sizeof values);
    for (int i = 0; i < 2; i++)
        if (!isfinite(values[i]) || fabsf(values[i]) > 12) return -1;
    uint64_t pair;
    memcpy(&pair, values, sizeof pair);
    mach_timebase_info_data_t tb;
    mach_timebase_info(&tb);
    atomic_store(&c->pair, pair);
    atomic_store(&c->expires, mach_absolute_time() + 5000000000ULL * tb.denom / tb.numer);
    return before != pair;
}
