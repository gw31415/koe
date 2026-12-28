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

// HAL apv1, CFData "APV1" + published byte. Never used from render callbacks.
#include <CoreAudio/AudioServerPlugIn.h>
#include <dispatch/dispatch.h>
static _Atomic uint32_t koe_private;
static AudioServerPlugInHostRef visibility_host;
static dispatch_queue_t visibility_queue;
#define VisibilityKey CFSTR("dev.amas.koe.private.v1")
void koe_visibility_init(AudioServerPlugInHostRef h) {
    visibility_host=h;
    visibility_queue=dispatch_queue_create("dev.amas.koe.visibility",DISPATCH_QUEUE_SERIAL);
    CFPropertyListRef saved=NULL;
    if(h && h->CopyFromStorage && !h->CopyFromStorage(h,VisibilityKey,&saved) && saved) {
        koe_private=CFEqual(saved,kCFBooleanTrue);
        CFRelease(saved);
    }
}
uint32_t koe_hidden(void) {return koe_private;}
CFDataRef koe_visibility(void) {
    UInt8 packet[]={'A','P','V','1',!koe_private};
    return CFDataCreate(NULL,packet,5);
}
static void persist_visibility(void *unused) {
    (void)unused;
    AudioServerPlugInHostRef h=visibility_host;
    if(h && h->WriteToStorage) h->WriteToStorage(h,VisibilityKey,koe_private?kCFBooleanTrue:kCFBooleanFalse);
}
int32_t koe_publish(CFDataRef value) {
    if(!value || CFGetTypeID(value)!=CFDataGetTypeID() || CFDataGetLength(value)!=5) return -1;
    const UInt8 *p=CFDataGetBytePtr(value);
    if(memcmp(p,"APV1",4) || p[4]>1) return -1;
    if(atomic_exchange(&koe_private,!p[4])==!p[4]) return 0;
    if(visibility_queue) dispatch_async_f(visibility_queue,NULL,persist_visibility);
    return 1;
}
