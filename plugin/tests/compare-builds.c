// Compare two internal builds on identical samples, including irregular host blocks.
// clang -O2 plugin/tests/compare-builds.c -o /tmp/compare && /tmp/compare OLD NEW
#include "host.h"
#include <time.h>

int main(int argc, char **argv) {
    if (argc != 3) return 2;
    TestHost hosts[] = {open_plugin(argv[1]), open_plugin(argv[2])};
    const clap_plugin_t *p[] = {instance(hosts[0]), instance(hosts[1])};
    const uint32_t lengths[] = {1, 15, 64, 128, 255, 256, 257, 480};
    const char *names[] = {"neutral", "formant", "shift", "automation", "silence"};
    uint32_t seed = 5;
    float input[480], output[2][480];
    for (int mode = 0; mode < 5; ++mode) {
        uint64_t cost[2] = {0}, frames = 0;
        for (int i = 0; i < 6000; ++i) {
            if (i % 2000 == 0) {
                p[0]->reset(p[0]);
                p[1]->reset(p[1]);
            }
            uint32_t n = lengths[i % 8];
            Events e = pair_events(mode == 2 ? 5 : 0, mode == 1 ? 2 : 0);
            if (mode == 3) {
                e = pair_events((i / 53) % 25 - 12, (i / 37) % 25 - 12);
                e.values[1].header.time = n / 2;
            }
            for (uint32_t j = 0; j < n; ++j) {
                seed = seed * 1664525u + 1013904223u;
                double t = (frames + j) / 48000.;
                double noise = seed / 4294967296. - .5;
                input[j] = mode == 4 ? 0 : .35*sin(790*t) + .15*sin(1580*t)
                    + noise * (i % 17 ? .015 : .45);
            }
            for (int pass = 0; pass < 2; ++pass) {
                int k = (i + pass) % 2;
                uint64_t start = clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID);
                clap_process_status result = run_block(p[k], input, output[k], n, e);
                cost[k] += clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID) - start;
                assert(result == CLAP_PROCESS_CONTINUE);
            }
            if (memcmp(output[0], output[1], n * sizeof(float))) {
                fprintf(stderr, "%s: PCM mismatch at block %d\n", names[mode], i);
                return 1;
            }
            frames += n;
        }
        printf("%s: %.2f -> %.2f ns/frame\n", names[mode],
               (double)cost[0]/frames, (double)cost[1]/frames);
    }
    for (int i = 0; i < 2; ++i) {
        release_instance(p[i]);
        close_plugin(hosts[i]);
    }
}
