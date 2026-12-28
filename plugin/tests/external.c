#include "host.h"
#include <pthread.h>
#include <stdatomic.h>

typedef struct {
    unsigned char bytes[256];
    size_t len, pos;
    int failure;
} Buffer;

static int64_t put(const clap_ostream_t *s, const void *src, uint64_t n) {
    Buffer *b = s->ctx;
    if (b->failure) return b->failure == 1 ? 0 : b->failure == 2 ? -1 : (int64_t)n + 1;
    if (n > 3) n = 3;
    assert(b->len + n <= sizeof b->bytes);
    memcpy(b->bytes + b->len, src, n);
    b->len += n;
    return n;
}

static int64_t take(const clap_istream_t *s, void *dst, uint64_t n) {
    Buffer *b = s->ctx;
    if (b->failure) return b->failure == 1 ? 0 : b->failure == 2 ? -1 : (int64_t)n + 1;
    if (n > 2) n = 2;
    if (n > b->len - b->pos) n = b->len - b->pos;
    memcpy(dst, b->bytes + b->pos, n);
    b->pos += n;
    return n;
}

static void compare(const clap_plugin_t *p, const clap_plugin_t *ref) {
    const unsigned sizes[] = {1, 15, 32, 64, 128, 255, 256, 257, 480, 1024};
    float in[1024], a[1024], b[1024];
    for (unsigned i = 0; i < 1000; i++) {
        uint32_t n = sizes[i % 10];
        for (unsigned j = 0; j < n; j++) in[j] = a[j] = 0.4f * cos(i + j * 0.045);
        Events e = pair_events((int)(i % 25)-12, (int)(i % 17)-8);
        if (n > 256) {
            e.count = 4;
            e.values[2] = event(PITCH, -2.25, 256);
            e.values[3] = event(FORMANT, 1.5, 256);
        }
        assert(run_block(p, a, a, n, e) == CLAP_PROCESS_CONTINUE);
        assert(run_block(ref, in, b, n, e) == CLAP_PROCESS_CONTINUE);
        assert(!memcmp(a, b, n * sizeof *a));
    }
    puts("Internal vs external PCM identical over 1000 variable blocks");
}

static void check_tail(const clap_plugin_t *p) {
    const clap_plugin_tail_t *tail = p->get_extension(p, CLAP_EXT_TAIL);
    assert(tail && tail->get(p) == 48000);
    for (int i = -12; i <= 12; i += 6) {
        p->reset(p);
        float a[480];
        for (int t = 0; t < 10; t++) {
            for (int j = 0; j < 480; j++) a[j] = cos(.045 * (480*t+j));
            assert(run_block(p, a, a, 480, pair_events(i, -i)) == CLAP_PROCESS_CONTINUE);
        }
        int last = 0, audible = 0;
        for (int t = 0; t < 110; t++) {
            memset(a, 0, sizeof a);
            assert(run_block(p, a, a, 480, (Events){0}) == CLAP_PROCESS_CONTINUE);
            for (int j = 0; j < 480; j++) {
                if (a[j] != 0) last = 480*t+j+1;
                if (fabs(a[j]) > 1e-6) audible = 480*t+j+1;
            }
        }
        printf("Pitch %d Formant %d: last nonzero %d, above -120dB %d\n", i, -i, last, audible);
        assert(last <= 48000 && audible > 0 && audible < 48000);
        if (!i) assert(last == 88);
    }
}

static unsigned rescans;
static void rescan(const clap_host_t *host, clap_param_rescan_flags flags) {
    (void)host;
    assert(flags == CLAP_PARAM_RESCAN_VALUES);
    rescans++;
}
static const void *extension(const clap_host_t *host, const char *id) {
    (void)host;
    static const clap_host_params_t params = {.rescan = rescan};
    return !strcmp(id, CLAP_EXT_PARAMS) ? &params : NULL;
}

// Stop a block after the audio snapshot and before its attempted commit.
static atomic_int phase;
static uint32_t pause_count(const clap_input_events_t *ev) {
    atomic_store(&phase, 1);
    while (atomic_load(&phase) == 1) sched_yield();
    return event_count(ev);
}
typedef struct { const clap_plugin_t *p; bool flush; } Job;
static void *worker(void *ctx) {
    Job *job = ctx;
    const clap_plugin_t *p = job->p;
    Events e = pair_events(-8, 9);
    clap_input_events_t events = {&e, pause_count, get_event};
    if (job->flush) {
        const clap_plugin_params_t *params = p->get_extension(p, CLAP_EXT_PARAMS);
        params->flush(p, &events, NULL);
    } else {
        float a[480], *samples = a;
        for (int j = 0; j < 480; j++) a[j] = .5f;
        clap_audio_buffer_t buffer = {.data32 = &samples, .channel_count = 1};
        clap_process_t block = {.frames_count = 480, .audio_inputs = &buffer,
            .audio_outputs = &buffer, .audio_inputs_count = 1, .audio_outputs_count = 1,
            .in_events = &events};
        assert(p->process(p, &block) == CLAP_PROCESS_CONTINUE);
        for (int j = 0; j < 480; j++) assert(!a[j]);
    }
    return NULL;
}

int main(int argc, char **argv) {
    assert(argc == 3);
    TestHost h = open_plugin(argv[1]), base = open_id(argv[2], "dev.amas.koe.clap");
    assert(h.entry->init(argv[1]));
    h.entry->deinit();
    const clap_plugin_t *ref = instance(base), *other = instance(h);
    clap_host_t host = {.clap_version = CLAP_VERSION_INIT, .name = "DAW test",
        .version = "1", .get_extension = extension, .request_process = noop,
        .request_callback = noop, .request_restart = noop};
    const clap_plugin_t *p = h.factory->create_plugin(h.factory, &host, KOE_ID);
    assert(p && p->init(p));
    ref->stop_processing(ref);
    ref->deactivate(ref);
    assert(ref->activate(ref, 48000, 1, 1024) && ref->start_processing(ref));
    assert(p->activate(p, 48000, 1, 1024) && p->start_processing(p));
    compare(p, ref);
    check_tail(p);
    const clap_plugin_state_t *state = p->get_extension(p, CLAP_EXT_STATE);
    const clap_plugin_params_t *params = p->get_extension(p, CLAP_EXT_PARAMS);
    assert(state && !ref->get_extension(ref, CLAP_EXT_STATE));
    float a[480] = {0};
    assert(run_block(other, a, a, 480, pair_events(3, -4)) == CLAP_PROCESS_CONTINUE);
    Buffer preset = {0};
    assert(state->save(other, &(clap_ostream_t){&preset, put}));
    // Schema 1 compatibility fixture, Pitch +3, Formant -4.
    static const unsigned char schema1[] = {
        0x4b, 0x4f, 0x45, 0x53, 0x01, 0x00, 0x00, 0x00, 0x08, 0x00,
        0x00, 0x00, 0x64, 0x65, 0x76, 0x2e, 0x61, 0x6d, 0x61, 0x73,
        0x2e, 0x6b, 0x6f, 0x65, 0x2e, 0x65, 0x78, 0x74, 0x65, 0x72,
        0x6e, 0x61, 0x6c, 0x00, 0x00, 0x00, 0x40, 0x40, 0x00, 0x00,
        0x80, 0xc0, 0x26, 0x6f, 0xf9, 0x75,
    };
    assert(preset.len == sizeof schema1 && !memcmp(preset.bytes, schema1, sizeof schema1));
    double v;
    for (int mode = 0; mode < 2; mode++) {
        atomic_store(&phase, 0);
        pthread_t thread;
        Job job = {p, mode};
        assert(!pthread_create(&thread, NULL, worker, &job));
        while (!atomic_load(&phase)) sched_yield();
        preset.pos = 0;
        assert(state->load(p, &(clap_istream_t){&preset, take}));
        atomic_store(&phase, 2);
        assert(!pthread_join(thread, NULL));
        assert(params->get_value(p, PITCH, &v) && v == 3);
        assert(params->get_value(p, FORMANT, &v) && v == -4);
        assert(run_block(p, a, a, 480, pair_events(5, -6)) == CLAP_PROCESS_CONTINUE);
        assert(params->get_value(other, PITCH, &v) && v == 3);
    }
    for (int i = 1; i <= 3; i++) {
        Buffer bad = {.failure = i};
        assert(!state->save(p, &(clap_ostream_t){&bad, put}));
    }
    for (size_t i = 0; i < preset.len + 5; i++) {
        Buffer bad = preset;
        bad.pos = 0;
        if (i < preset.len) bad.bytes[i] ^= 1;
        else if (i == preset.len) bad.len--;
        else if (i == preset.len + 1) bad.len++;
        else bad.failure = i - preset.len - 1;
        assert(!state->load(p, &(clap_istream_t){&bad, take}));
        p->reset(p);
        p->deactivate(p);
        assert(p->activate(p, 48000, 1, 480) && p->start_processing(p));
        for (unsigned j = 0; j < 480; j++) a[j] = 1;
        assert(run_block(p, a, a, 480, pair_events(0, 0)) == CLAP_PROCESS_CONTINUE);
        for (unsigned j = 0; j < 480; j++) assert(!a[j]);
        assert(params->get_value(p, PITCH, &v) && v == 5);
    }
    preset.pos = 0;
    assert(state->load(p, &(clap_istream_t){&preset, take}) && rescans == 3);
    for (unsigned j = 0; j < 480; j++) a[j] = 1;
    assert(run_block(p, a, a, 480, (Events){0}) == CLAP_PROCESS_CONTINUE);
    float energy = 0;
    for (unsigned j = 0; j < 480; j++) energy += a[j]*a[j];
    assert(energy > 0);
    release_instance(p);
    release_instance(other);
    release_instance(ref);
    close_plugin(h);
    close_plugin(base);
    puts("External state, stream errors, isolation and concurrent process/flush passed");
}
