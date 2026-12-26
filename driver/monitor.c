// dmon v2. Only control messages cross the property boundary. The audio stays
// in the permission-checked HAL input. The table and requests are control-only.
#include <CoreAudio/AudioServerPlugIn.h>
#include <CoreFoundation/CoreFoundation.h>
#include <os/lock.h>
#include <stdatomic.h>
#include <string.h>

typedef struct {
    pid_t pid;
    uint32_t id, starts;
    bool requested;
} Client;

enum { MAX_CLIENTS = 128 };
#define OFF 0u
#define ARMED UINT32_MAX
#define STANDARD (UINT32_MAX - 1u)
typedef struct {
    os_unfair_lock lock;
    _Atomic uint32_t timing; // OFF, ARMED, STANDARD, or the fixed lead in frames
    _Atomic uint32_t blocks;
    Client clients[MAX_CLIENTS];
} Monitor;

_Static_assert(sizeof(Monitor) <= 4096 - 512 && ATOMIC_LLONG_LOCK_FREE == 2 &&
               ATOMIC_INT_LOCK_FREE == 2, "monitor layout");

// HAL can share one input buffer between clients. Select the timeline
// once at ReadInput. A call joining or leaving must never alternate the
// monitor between two adjacent periods. All readers get the same postmix.
static void refresh(Monitor *m) {
    bool direct = false;
    for (size_t i = 0; i < MAX_CLIENTS; ++i) {
        Client *c = &m->clients[i];
        if (c->requested && c->starts) {
            direct = true;
            break;
        }
    }
    if (!direct) atomic_store(&m->timing, OFF);
    else if (atomic_load(&m->timing) == OFF) atomic_store(&m->timing, ARMED);
}

void koe_monitor_client(Monitor *m, const AudioServerPlugInClientInfo *info, uint32_t add) {
    if (!info || info->mProcessID <= 0) return;
    os_unfair_lock_lock(&m->lock);
    for (size_t i = 0; i < MAX_CLIENTS; ++i) {
        Client *c = &m->clients[i];
        if (add ? c->pid != 0 : c->pid != info->mProcessID || c->id != info->mClientID) continue;
        *c = (Client){ .pid = add ? info->mProcessID : 0, .id = info->mClientID };
        break;
    }
    refresh(m);
    os_unfair_lock_unlock(&m->lock);
}

void koe_monitor_running(Monitor *m, uint32_t id, uint32_t start, uint32_t running) {
    os_unfair_lock_lock(&m->lock);
    for (size_t i = 0; i < MAX_CLIENTS; ++i) {
        Client *c = &m->clients[i];
        if (!running) c->starts = 0;
        else if (c->pid && c->id == id) {
            if (start) c->starts++;
            else if (c->starts) c->starts--;
        }
    }
    refresh(m);
    // A larger-period client may have gone away. Re-evaluate on the next read.
    if (!start && atomic_load(&m->timing) == STANDARD) atomic_store(&m->timing, ARMED);
    os_unfair_lock_unlock(&m->lock);
}

typedef struct {
    char magic[4];
    uint32_t enabled, advance, blocks;
} Packet;

CFDataRef koe_copy_monitor(Monitor *m, pid_t pid) {
    Packet p = { .magic = "DM02" };
    os_unfair_lock_lock(&m->lock);
    for (size_t i = 0; i < MAX_CLIENTS; ++i) {
        Client *c = &m->clients[i];
        if (c->pid != pid || !c->requested) continue;
        p.enabled = 1;
        p.blocks = atomic_load(&m->blocks);
        uint32_t timing = atomic_load(&m->timing);
        if (timing <= 32768) p.advance = timing;
        break;
    }
    os_unfair_lock_unlock(&m->lock);
    return CFDataCreate(NULL, (const UInt8 *)&p, sizeof p);
}

int32_t koe_set_monitor(Monitor *m, pid_t pid, CFTypeRef data) {
    if (pid <= 0 || !data || CFGetTypeID(data) != CFDataGetTypeID() ||
        CFDataGetLength(data) != sizeof(Packet)) return -1;
    Packet p;
    memcpy(&p, CFDataGetBytePtr(data), sizeof p);
    if (memcmp(p.magic, "DM02", 4) || p.enabled > 1 || p.advance || p.blocks) return -1;
    bool found = false;
    os_unfair_lock_lock(&m->lock);
    for (size_t i = 0; i < MAX_CLIENTS; ++i) {
        Client *c = &m->clients[i];
        if (c->pid != pid) continue;
        c->requested = p.enabled;
        found = true;
    }
    refresh(m);
    os_unfair_lock_unlock(&m->lock);
    return found ? 0 : -1;
}

// A 480-frame client sharing a 15-frame monitor can change the ordering
// and sizes of ReadInput and WriteMix at every 10 ms boundary. Use the
// same offset even if the writer has already produced *more* than we need.
// If it actually falls behind, stay on the ordinary timeline until a
// client leaves. Switching back on the next callback repeats and skips
// one period every 10 ms. Never wait for an in-flight write on the IO thread.
uint32_t koe_monitor_advance(Monitor *m, int64_t input, uint64_t end, uint32_t frames) {
    uint32_t timing = atomic_load(&m->timing);
    if (timing == OFF || timing == STANDARD || !frames || frames > 32768) return 0;
    uint32_t lead = timing == ARMED ? frames : timing;
    uint64_t first = (uint64_t)input + lead;
    if (input < -(int64_t)lead || end == UINT64_MAX || end < first + frames ||
        end - first > 65536) {
        if (timing != ARMED)
            atomic_compare_exchange_strong(&m->timing, &timing, STANDARD);
        return 0;
    }
    if (timing == ARMED && !atomic_compare_exchange_strong(&m->timing, &timing, lead))
        return 0;
    atomic_fetch_add_explicit(&m->blocks, 1, memory_order_relaxed);
    return lead;
}
