#pragma once
#include "../api.h"
#include <assert.h>
#include <dlfcn.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    void *lib;
    const clap_plugin_entry_t *entry;
    const clap_plugin_factory_t *factory;
} TestHost;

static const void *no_extension(const clap_host_t *h, const char *id) {
    (void)h; (void)id;
    return NULL;
}

static void noop(const clap_host_t *h) { (void)h; }

static TestHost open_id(const char *path, const char *id) {
    void *lib = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (!lib) fprintf(stderr, "%s\n", dlerror());
    assert(lib);
    const clap_plugin_entry_t *entry = dlsym(lib, "clap_entry");
    assert(entry && entry->clap_version.major == 1 && entry->init(path));
    const clap_plugin_factory_t *f = entry->get_factory(CLAP_PLUGIN_FACTORY_ID);
    assert(f && f->get_plugin_count(f) == 1 && !f->get_plugin_descriptor(f, 1));
    assert(!strcmp(f->get_plugin_descriptor(f, 0)->id, id));
    return (TestHost){lib, entry, f};
}

static TestHost open_plugin(const char *path) { return open_id(path, KOE_ID); }

static const clap_plugin_t *instance(TestHost h) {
    static const clap_host_t host = {
        .clap_version = CLAP_VERSION_INIT, .name = "Koe tests", .version = "1",
        .get_extension = no_extension, .request_process = noop, .request_callback = noop,
        .request_restart = noop
    };
    const clap_plugin_factory_t *f = h.factory;
    const char *id = f->get_plugin_descriptor(f, 0)->id;
    assert(!f->create_plugin(f, &host, "wrong"));
    const clap_plugin_t *p = f->create_plugin(f, &host, id);
    assert(p && p->init(p));
    assert(!p->activate(p, 44100, 1, 480) && !p->activate(p, 48000, 0, 480));
    assert(!p->activate(p, 48000, 15, 14) && p->activate(p, 48000, 1, 480));
    const clap_plugin_latency_t *latency = p->get_extension(p, CLAP_EXT_LATENCY);
    assert(latency && latency->get(p) == 88);
    assert(p->start_processing(p));
    return p;
}

static void release_instance(const clap_plugin_t *p) {
    p->stop_processing(p);
    p->deactivate(p);
    p->destroy(p);
}

static void close_plugin(TestHost h) {
    h.entry->deinit();
    dlclose(h.lib);
}

typedef struct {
    uint32_t count;
    clap_event_param_value_t values[4];
} Events;

static clap_event_param_value_t event(clap_id id, double value, uint32_t time) {
    return (clap_event_param_value_t){
        .header = {.size = sizeof(clap_event_param_value_t), .time = time,
                   .space_id = CLAP_CORE_EVENT_SPACE_ID, .type = CLAP_EVENT_PARAM_VALUE},
        .param_id = id, .value = value, .note_id = -1, .port_index = -1, .channel = -1, .key = -1
    };
}

static Events pair_events(float pitch, float formant) {
    return (Events){2, {event(PITCH, pitch, 0), event(FORMANT, formant, 0)}};
}

static uint32_t event_count(const clap_input_events_t *list) {
    return ((Events *)list->ctx)->count;
}

static const clap_event_header_t *get_event(const clap_input_events_t *list, uint32_t i) {
    Events *events = list->ctx;
    return i < events->count ? &events->values[i].header : NULL;
}

static bool reject_output(const clap_output_events_t *list, const clap_event_header_t *e) {
    (void)list; (void)e;
    return false;
}

static clap_process_status run_block(const clap_plugin_t *p, float *in, float *out,
                                     uint32_t n, Events changes) {
    clap_audio_buffer_t input = {.data32 = &in, .channel_count = 1};
    clap_audio_buffer_t output = {.data32 = &out, .channel_count = 1};
    const clap_input_events_t events = {&changes, event_count, get_event};
    const clap_output_events_t sink = {NULL, reject_output};
    clap_process_t block = {
        .steady_time = -1, .frames_count = n,
        .audio_inputs = &input, .audio_outputs = &output,
        .audio_inputs_count = 1, .audio_outputs_count = 1,
        .in_events = &events, .out_events = &sink
    };
    return p->process(p, &block);
}
