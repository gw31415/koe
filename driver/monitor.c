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
typedef struct {
    os_unfair_lock lock;
    _Atomic bool direct;
    _Atomic uint64_t status; // high half = successful blocks, low half = advance
    Client clients[MAX_CLIENTS];
} Monitor;

_Static_assert(sizeof(Monitor) <= 4096 - 512 && ATOMIC_LLONG_LOCK_FREE == 2 &&
               ATOMIC_BOOL_LOCK_FREE == 2, "monitor layout");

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
    atomic_store(&m->direct, direct);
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
        uint64_t status = atomic_load(&m->status);
        p.blocks = status >> 32;
        if (atomic_load(&m->direct)) p.advance = (uint32_t)status;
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

// ReadInput uses the previous WriteMix only if it is the exact next block.
// One atomic load on the normal path. No locks, allocation or waiting.
uint32_t koe_monitor_advance(Monitor *m, int64_t input, uint64_t end, uint32_t frames) {
    if (!atomic_load(&m->direct)) return 0;
    uint32_t advance = frames && frames <= 32768 && end != UINT64_MAX &&
        input >= -(int64_t)frames && end == (uint64_t)input + 2ULL * frames ? frames : 0;
    uint32_t count = atomic_load_explicit(&m->status, memory_order_relaxed) >> 32;
    count += advance != 0;
    atomic_store_explicit(&m->status, ((uint64_t)count << 32) | advance, memory_order_relaxed);
    return advance;
}
