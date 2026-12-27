// Compile the provider into this image so validation, reset and DSP stay
// identical. Only audio_node_get_api is exported from AudioNode.dylib.
#include "sdk/AudioNode.h"
#include "provider.c"

static ANStatus create(const ANConfig *c, ANContext **out, uint32_t *latency) {
    if (out) *out = NULL;
    if (latency) *latency = 0;
    if (!out || !latency || !c || c->size < sizeof *c || !c->node_id ||
        !*c->node_id || c->sink_id || c->selection || c->selection_count ||
        c->revision || c->selection_generation || !c->max_frames || !c->rate)
        return AN_INVALID;
    if (c->kind != AN_EFFECT || strcmp(c->node_id, "Koe_UID") ||
        c->rate != 48000 || c->channels != 1)
        return AN_UNSUPPORTED;
    Monitor *m = audio_monitor_create(c->rate, c->channels, c->max_frames);
    if (!m) return AN_FAILED;
    uint32_t delay = audio_monitor_latency_frames(m);
    if (delay > c->rate) {
        audio_monitor_destroy(m);
        return AN_FAILED;
    }
    *out = (ANContext *)m;
    *latency = delay;
    return AN_OK;
}

static void destroy(ANContext *ctx) {
    audio_monitor_destroy(ctx);
}

static void reset(Monitor *m) {
    float discard;
    audio_monitor_process(m, &discard, 1, NULL, 0);
}

static ANStatus render(ANContext *ctx, const ANBlock *b, uint32_t *valid) {
    Monitor *m = (Monitor *)ctx;
    if (valid) *valid = 0;
    if (!m || !valid || !b || b->size < sizeof *b || !b->samples ||
        !b->frames || b->frames > m->max_frames)
        return AN_INVALID;

    if (b->epoch || (b->flags & ~(AN_DISCONTINUITY | AN_TIME_VALID)) ||
        (!(b->flags & AN_TIME_VALID) && b->time_ns) ||
        b->frame_index > UINT64_MAX - b->frames) {
        reset(m);
        memset(b->samples, 0, b->frames * sizeof(float));
        return AN_INVALID;
    }
    if (b->flags & AN_DISCONTINUITY) reset(m);
    audio_monitor_process(m, b->samples, b->frames, b->parameters, b->parameter_bytes);
    // The provider clears active and silences the entire block on reset,
    // malformed ac01 or DSP failure. Distinguish these only on the slow path.
    if (!m->active && (b->parameters || b->parameter_bytes)) {
        uint64_t mix;
        return read_mix(b->parameters, b->parameter_bytes, &mix) ? AN_FAILED : AN_INVALID;
    }
    for (uint32_t i = 0; i < b->frames; ++i) {
        if (!isfinite(b->samples[i])) {
            reset(m);
            memset(b->samples, 0, b->frames * sizeof(float));
            return AN_FAILED;
        }
    }
    *valid = b->frames;
    return AN_OK;
}

const ANApi *audio_node_get_api(uint32_t version) {
    static const ANApi api = {
        .size = sizeof api, .version = AN_VERSION_1_0, .kind = AN_EFFECT,
        .create = create, .destroy = destroy, .render = render,
    };
    return (version >> 16) == (AN_VERSION_1_0 >> 16) ? &api : NULL;
}
