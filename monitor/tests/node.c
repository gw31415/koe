#include "../sdk/AudioNode.h"
#include <assert.h>
#include <dlfcn.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv) {
    assert(argc == 3);
    void *legacy = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    void *node = dlopen(argv[2], RTLD_NOW | RTLD_LOCAL);
    assert(legacy && node && !dlsym(node, "audio_monitor_create"));
    void *(*create)(uint32_t,uint32_t,uint32_t) = dlsym(legacy, "audio_monitor_create");
    void (*destroy)(void *) = dlsym(legacy, "audio_monitor_destroy");
    uint32_t (*delay)(void *) = dlsym(legacy, "audio_monitor_latency_frames");
    void (*process)(void *,float *,uint32_t,const uint8_t *,uint32_t) =
        dlsym(legacy, "audio_monitor_process");
    const ANApi *(*get)(uint32_t) = dlsym(node, "audio_node_get_api");
    assert(create && destroy && delay && process && get && !get(0) && !get(0x20000));
    const ANApi *api = get(AN_VERSION_1_0);
    assert(api && get(0x1ffff) == api && api->size >= sizeof *api &&
           api->version == AN_VERSION_1_0 && api->kind == AN_EFFECT &&
           !api->capabilities && !api->epoch && !api->renew && !api->catalog && !api->acknowledge);
    ANConfig c = {.size=sizeof c, .kind=AN_EFFECT, .node_id="Koe_UID",
                  .rate=48000, .channels=1, .max_frames=480};
    ANContext *ctx;
    uint32_t latency, valid;
#define REJECT(field, value) do { \
    ANConfig bad = c; bad.field = value; ctx = (ANContext *)&c; latency = 999; \
    assert(api->create(&bad, &ctx, &latency) != AN_OK && !ctx && !latency); \
} while (0)
    REJECT(size, 4); REJECT(kind, AN_SOURCE); REJECT(node_id, "other");
    REJECT(rate, 44100); REJECT(channels, 2); REJECT(max_frames, 0);
    REJECT(sink_id, "sink"); REJECT(selection_count, 1); REJECT(revision, 1);
    assert(api->create(&c, &ctx, &latency) == AN_OK && ctx);
    void *old = create(48000, 1, 480);
    assert(old && delay(old) == latency && latency <= 48000);

    float pcm[481], reference[481], params[2] = {0};
    _Alignas(float) uint8_t bytes[9];
    ANBlock b = {.size=sizeof b, .samples=pcm, .parameters=bytes+1, .parameter_bytes=8};
    const unsigned sizes[] = {1, 14, 15, 16, 255, 256, 257, 480};
    for (int i = 0; i < 3000; ++i) {
        b.frames = i < 500 ? 15 : sizes[i % 8];
        b.flags = AN_TIME_VALID;
        b.time_ns = b.frame_index * 1000000000 / c.rate;
        if (!i || i == 1500) {
            b.flags |= AN_DISCONTINUITY;
            process(old, reference, 1, NULL, 0);
        }
        if (i == 500) params[1] = 1.5;
        if (i == 1250) params[0] = -3;
        if (i == 2500) { params[0] = 12; params[1] = -12; }
        memcpy(bytes+1, params, 8);
        for (unsigned j = 0; j < b.frames; ++j)
            pcm[j] = reference[j] = 0.2 * cos(0.017 * (b.frame_index+j));
        pcm[b.frames] = 42;
        b.parameters = i == 2000 ? NULL : bytes+1;
        b.parameter_bytes = i == 2000 ? 0 : 8;
        process(old, reference, b.frames, b.parameters, b.parameter_bytes);
        assert(api->render(ctx, &b, &valid) == AN_OK && valid == b.frames);
        assert(!memcmp(pcm, reference, valid*sizeof(float)) && pcm[valid] == 42);
        for (unsigned j = 0; j < valid; ++j) {
            if (i == 2000) assert(pcm[j] == 0);
            if (i < 500) {
                uint64_t t = b.frame_index+j;
                double expected = t < latency ? 0 : 0.2*cos(0.017*(t-latency));
                assert(fabs(pcm[j]-expected) < 1e-5);
            }
        }
        b.frame_index += valid;
    }
    const float invalid[] = {NAN, INFINITY, -12.1f, 0, 0, 0};
    for (unsigned i = 0; i < 6; ++i) {
        params[1] = invalid[i];
        memcpy(bytes+1, params, 8);
        b.parameters = i == 5 ? NULL : bytes+1;
        b.parameter_bytes = i == 3 ? 7 : i == 4 ? 0 : 8;
        for (unsigned j = 0; j < b.frames; ++j) pcm[j] = 0.125;
        assert(api->render(ctx, &b, &valid) == AN_INVALID && !valid);
        for (unsigned j = 0; j < b.frames; ++j) assert(!pcm[j]);
    }
    b.parameters = bytes+1;
    params[0] = params[1] = 0;
    memcpy(bytes+1, params, 8);
    process(old, reference, 1, NULL, 0);
    for (unsigned j = 0; j < b.frames; ++j) pcm[j] = reference[j] = 0.125;
    process(old, reference, b.frames, b.parameters, 8);
    assert(api->render(ctx, &b, &valid) == AN_OK && valid == b.frames);
    assert(!memcmp(pcm, reference, valid*sizeof(float)));
    b.flags = 4;
    assert(api->render(ctx, &b, &valid) == AN_INVALID && !valid);
    b.flags = AN_TIME_VALID;
    b.frames = 481;
    assert(api->render(ctx, &b, &valid) == AN_INVALID && !valid);
    b.size = 4;
    assert(api->render(ctx, &b, &valid) == AN_INVALID && !valid);
    printf("AudioNode: %llu frames bit-identical, latency %u frames\n", b.frame_index, latency);
    api->destroy(ctx);
    destroy(old);
    dlclose(node);
    dlclose(legacy);
}
