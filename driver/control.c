// AudioControl v1. HAL serializes CFData across processes. Only the packed
// parameters and deadline are read from the render callback.
#include <CoreFoundation/CoreFoundation.h>
#include <mach/mach_time.h>
#include <math.h>
#include <os/lock.h>
#include <stdatomic.h>
#include <stdint.h>
#include <string.h>

typedef struct {
    _Atomic uint64_t pair, expires;
    os_unfair_lock lock;
    int32_t pid;
    uint64_t session, sequence;
    _Atomic uint32_t epoch;
} Control;

_Static_assert(sizeof(Control) <= 48 && ATOMIC_LLONG_LOCK_FREE == 2, "driver control layout");
#define OFF UINT64_MAX

uint32_t koe_epoch(Control *c) { return atomic_load(&c->epoch); }

// ReadInput only needs a valid lease and its tag, never the pitch pair.
// Read the epoch first and verify it again after the ring transfer.
uint64_t koe_read_epoch(Control *c) {
    uint32_t epoch = atomic_load(&c->epoch);
    return mach_continuous_time() < atomic_load(&c->expires) ? epoch : OFF;
}

uint64_t koe_current(Control *c) {
    if (mach_continuous_time() >= atomic_load(&c->expires)) return OFF;
    return atomic_load(&c->pair);
}

CFDataRef koe_copy_mix(Control *c) {
    uint64_t pair = koe_current(c);
    return CFDataCreate(NULL, (const UInt8 *)&pair, pair == OFF ? 0 : sizeof pair);
}

// Native little-endian AC01 envelope. The session is never returned in
// readback. The HAL-supplied client PID and a fresh nonce must both match.
int32_t koe_set_mix(Control *c, int32_t pid, CFTypeRef data) {
    if (pid <= 0 || !data || CFGetTypeID(data) != CFDataGetTypeID() ||
        CFDataGetLength(data) != 32) return -1;
    const UInt8 *p = CFDataGetBytePtr(data);
    if (memcmp(p, "AC01", 4)) return -1;
    uint32_t op;
    uint64_t session, seq, pair;
    float values[2];
    memcpy(&op,p+4,4); memcpy(&session,p+8,8); memcpy(&seq,p+16,8);
    memcpy(&pair,p+24,8); memcpy(values,p+24,8);
    if (!session || !seq || op < 1 || op > 3) return -1;
    for (int i = 0; i < 2; i++)
        if (!isfinite(values[i]) || fabsf(values[i]) > 12) return -1;
    mach_timebase_info_data_t tb;
    mach_timebase_info(&tb);
    os_unfair_lock_lock(&c->lock);
    uint64_t before = koe_current(c);
    int32_t result = -1;
    if (op == 1 ? before == OFF && session != c->session :
        before != OFF && c->pid == pid && c->session == session && seq > c->sequence) {
        c->pid = pid; c->session = session; c->sequence = seq;
        if (op == 3) {
            atomic_store(&c->expires, 0);
            atomic_fetch_add(&c->epoch, 1);
        }
        else {
            if (op == 1) atomic_fetch_add(&c->epoch, 1);
            atomic_store(&c->pair, pair);
            atomic_store(&c->expires, mach_continuous_time() + 5000000000ULL * tb.denom / tb.numer);
        }
        result = op == 3 || before != pair;
    }
    os_unfair_lock_unlock(&c->lock);
    return result;
}
