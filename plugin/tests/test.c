#include "host.h"
#include <float.h>
#include <pthread.h>
#include <stdatomic.h>

static void check_profile(const clap_plugin_t *p) {
    const clap_plugin_audio_ports_t *ports = p->get_extension(p, CLAP_EXT_AUDIO_PORTS);
    const clap_plugin_params_t *params = p->get_extension(p, CLAP_EXT_PARAMS);
    assert(ports && params && params->count(p) == 2 && !p->get_extension(p, "unknown"));
    for (unsigned i = 0; i < 2; ++i) {
        clap_audio_port_info_t port;
        assert(ports->count(p, i) == 1 && ports->get(p, 0, i, &port));
        assert(port.channel_count == 1 && !strcmp(port.port_type, CLAP_PORT_MONO));
        assert(!port.id && !port.in_place_pair && (port.flags & CLAP_AUDIO_PORT_IS_MAIN));
        assert(!ports->get(p, 1, i, &port));
        clap_param_info_t info;
        assert(params->get_info(p, i, &info) && info.id == i + 1);
        assert(!strcmp(info.name, i ? "Formant" : "Pitch") && info.default_value == 0);
        assert(info.min_value == -12 && info.max_value == 12);
        double v;
        char buf[32];
        assert(params->get_value(p, info.id, &v) && v == 0);
        assert(params->value_to_text(p, info.id, 1.5, buf, sizeof buf));
        assert(params->text_to_value(p, info.id, buf, &v) && v == 1.5);
        assert(!params->text_to_value(p, info.id, "nan", &v));
        assert(!params->text_to_value(p, info.id, "1.5x", &v));
    }
    Events e = pair_events(2, -1.5);
    const clap_input_events_t events = {&e, event_count, get_event};
    params->flush(p, &events, NULL);
    p->reset(p);
    double v;
    assert(params->get_value(p, PITCH, &v) && v == 2);
    assert(params->get_value(p, FORMANT, &v) && v == -1.5);
}

static void automation(const clap_plugin_t *p, const clap_plugin_t *ref) {
    const unsigned sizes[] = {1, 14, 15, 16, 32, 64, 128, 255, 256, 257, 480};
    float a[481], b[481], in[481];
    unsigned t = 0;
    for (unsigned i = 0; i < 4000; ++i) {
        uint32_t n = sizes[i % (sizeof sizes / sizeof *sizes)];
        if (i == 0 || i == 1500 || i == 3650) {
            p->reset(p);
            ref->reset(ref);
            t = 0;
        }
        for (uint32_t j = 0; j < n; ++j)
            a[j] = in[j] = 0.2 * cos(0.017 * (t+j));
        a[n] = b[n] = 42;
        Events e = pair_events(0, 0);
        if (i >= 500 && i < 3650) e = pair_events(12*sin(0.001*i), 12*cos(0.03*i));
        uint32_t split = i >= 500 && i < 3650 ? n/2 : 0;
        if (split) {
            assert(run_block(ref, in, b, split, e) == CLAP_PROCESS_CONTINUE);
            Events next = pair_events(-3, 1.5);
            assert(run_block(ref, in+split, b+split, n-split, next) == CLAP_PROCESS_CONTINUE);
            e.count = 4;
            e.values[2] = event(PITCH, -3, split);
            e.values[3] = event(FORMANT, 1.5, split);
        } else {
            assert(run_block(ref, in, b, n, e) == CLAP_PROCESS_CONTINUE);
        }
        assert(run_block(p, a, a, n, e) == CLAP_PROCESS_CONTINUE);
        assert(a[n] == 42 && b[n] == 42 && !memcmp(a, b, n*sizeof(float)));
        if (i < 500 || i >= 3650) {
            for (uint32_t j = 0; j < n; ++j) {
                double expected = t+j < 88 ? 0 : 0.2*cos(0.017*(t+j-88));
                assert(fabs(a[j] - expected) < 1e-5);
            }
        }
        t += n;
    }
}

static void invalid(const clap_plugin_t *p) {
    float a[482];
    for (int i = 0; i < 15; ++i) {
        Events e = pair_events(-3, 2);
        unsigned n = 480;
        for (unsigned j = 0; j < n; ++j) a[j] = 0.125;
        a[n] = 42;
        switch (i) {
            case 0: n = 481; break;
            case 1: e.values[0].value = NAN; break;
            case 2: e.values[1].value = INFINITY; break;
            case 3: e.values[0].value = -12.01; break;
            case 4: e.values[1].param_id = 0; break;
            case 5: e.values[0].header.time = 42; break; // out of order
            case 6: e.values[1].header.time = n; break;
            case 7: e.values[1].header.size--; break;
            case 8: a[n-1] = NAN; break;
            case 9: a[0] = -INFINITY; break;
            case 10: a[10] = FLT_MAX; break;
            case 11: e.values[0].value = DBL_MAX; break;
            case 12: n = UINT32_MAX; break;
            case 13: e.values[1].header.size = 0; break;
            case 14: e.values[0].value = -INFINITY; break;
        }
        assert(run_block(p, a, a, n, e) == CLAP_PROCESS_ERROR);
        for (unsigned j = 0; j < 480; ++j) assert(a[j] == 0);
        assert(a[480] == 42);
        for (unsigned j = 0; j < 480; ++j) a[j] = 0.125;
        assert(run_block(p, a, a, 480, pair_events(0, 0)) == CLAP_PROCESS_CONTINUE);
        for (unsigned j = 0; j < 480; ++j) assert(a[j] == (j < 88 ? 0 : 0.125));
    }
}

typedef struct {
    const clap_plugin_t *plugin;
    atomic_bool done;
} Worker;

static void *process_changes(void *arg) {
    Worker *w = arg;
    const clap_plugin_t *p = w->plugin;
    uint32_t x = 3;
    for (unsigned i = 0; i < 4096; ++i) {
        float a[480];
        for (unsigned j = 0; j < 480; ++j) {
            x = x * 1664525 + 1013904223;
            a[j] = ((float)x / 2147483648.0f - 1) * (i % 3 ? 1024 : FLT_MIN);
        }
        Events e = pair_events((int)(i%25)-12, (int)(i%17)-8);
        assert(run_block(p, a, a, 480, e) == CLAP_PROCESS_CONTINUE);
        if (i % 32 == 0) {
            p->reset(p);
            p->stop_processing(p);
            assert(p->start_processing(p));
        }
    }
    p->stop_processing(p);
    atomic_store(&w->done, true);
    return NULL;
}

static void stress(const clap_plugin_t *p) {
    const clap_plugin_params_t *params = p->get_extension(p, CLAP_EXT_PARAMS);
    Worker w = {.plugin = p};
    atomic_init(&w.done, false);
    pthread_t thread;
    assert(!pthread_create(&thread, NULL, process_changes, &w));
    while (!atomic_load(&w.done)) {
        double v;
        assert(params->get_value(p, FORMANT, &v) && fabs(v) <= 12);
        struct timespec ts = {0, 1000000};
        nanosleep(&ts, NULL);
    }
    assert(!pthread_join(thread, NULL));
}

// Headerless records: frame count and reset (u32 LE), two f32 LE values,
// input and expected output (n mono f32 LE each). No legacy code required.
static void replay(const clap_plugin_t *p, const char *path) {
    FILE *file = fopen(path, "rb");
    assert(file);
    unsigned total = 0;
    for (unsigned i = 0; i < 4000; ++i) {
        uint32_t n, reset;
        float values[2], in[480], out[480], expected[480];
        assert(fread(&n, 4, 1, file) == 1 && n && n <= 480);
        assert(fread(&reset, 4, 1, file) == 1);
        assert(fread(values, 4, 2, file) == 2);
        assert(fread(in, 4, n, file) == n && fread(expected, 4, n, file) == n);
        if (reset) p->reset(p);
        float *result = i % 2 ? in : out;
        assert(run_block(p, in, result, n, pair_events(values[0], values[1])) == CLAP_PROCESS_CONTINUE);
        assert(!memcmp(result, expected, n*sizeof(float)));
        total += n;
    }
    assert(fgetc(file) == EOF && !ferror(file));
    fclose(file);
    printf("Fixture: %u frames bit-identical\n", total);
}

int main(int argc, char **argv) {
    assert(argc == 2 || argc == 3);
    TestHost h = open_plugin(argv[1]);
    const clap_plugin_t *p = instance(h), *ref = instance(h);
    check_profile(p);
    automation(p, ref);
    invalid(p);
    stress(p);
    p->deactivate(p);
    assert(p->activate(p, 48000, 1, 480) && p->start_processing(p));
    if (argc == 3) replay(p, argv[2]);
    release_instance(p);
    release_instance(ref);
    close_plugin(h);
    puts("CLAP profile, 88-frame delay, automation, reset and invalid input passed");
}
