// Included only in the standalone DAW target. Main owns slots 0,1 and
// process/flush owns 2,3. The low bits encode slot and load fault.
enum { SLOT_MASK = 3, FAULT = 4, STEP = 8, TAIL = 48000 };

static bool snapshot(Koe *k, uint64_t *word, uint64_t *mix) {
    *word = atomic_load(&k->published);
    *mix = atomic_load(&k->slots[*word & SLOT_MASK]);
    return *word == atomic_load(&k->published);
}

static uint64_t read_mix(Koe *k) {
    uint64_t word, mix;
    while (!snapshot(k, &word, &mix)) {}
    return mix;
}

static uint64_t next_word(uint64_t word, unsigned flags) {
    return (word & ~(uint64_t)(STEP - 1)) + STEP + flags;
}

static bool commit_audio(Koe *k, uint64_t *word, uint64_t mix) {
    unsigned slot = 2 | ((*word ^ 1) & 1);
    atomic_store(&k->slots[slot], mix);
    uint64_t next = next_word(*word, slot);
    if (!atomic_compare_exchange_strong(&k->published, word, next)) return false;
    *word = next;
    return true;
}

#if __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error External state requires little endian
#endif
// Schema 1: fixed LE prefix (magic, version, payload bytes, descriptor
// including NUL), two Float32 semitones, CRC32 of all preceding bytes.
static const unsigned char prefix[] = "KOES\1\0\0\0\10\0\0\0" KOE_ID;
enum { CRC_OFFSET = sizeof prefix + 8, STATE_SIZE = CRC_OFFSET + 4 };

static uint32_t checksum(const unsigned char *data) {
    uint32_t crc = UINT32_MAX;
    for (unsigned i = 0; i < CRC_OFFSET; i++) {
        crc ^= data[i];
        for (unsigned j = 0; j < 8; j++)
            crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0);
    }
    return ~crc;
}

static bool save_state(const clap_plugin_t *p, const clap_ostream_t *s) {
    if (!s || !s->write) return false;
    unsigned char bytes[STATE_SIZE];
    uint64_t word, mix;
    while (!snapshot(state(p), &word, &mix)) {}
    if (word & FAULT) return false;
    memcpy(bytes, prefix, sizeof prefix);
    memcpy(bytes + sizeof prefix, &mix, 8);
    uint32_t crc = checksum(bytes);
    memcpy(bytes + CRC_OFFSET, &crc, 4);
    for (int i = 0; i < STATE_SIZE;) {
        int64_t n = s->write(s, bytes + i, STATE_SIZE - i);
        if (n <= 0 || n > STATE_SIZE - i) return false;
        i += n;
    }
    return true;
}

static bool load_state(const clap_plugin_t *p, const clap_istream_t *s) {
    Koe *k = state(p);
    uint64_t word = atomic_load(&k->published), closed;
    do {
        closed = next_word(word, (word & SLOT_MASK) | FAULT);
    } while (!atomic_compare_exchange_strong(&k->published, &word, closed));
    if (!s || !s->read) return false;
    unsigned char bytes[STATE_SIZE], extra;
    for (int i = 0; i < STATE_SIZE;) {
        int64_t n = s->read(s, bytes + i, STATE_SIZE - i);
        if (n <= 0 || n > STATE_SIZE - i) return false;
        i += n;
    }
    if (s->read(s, &extra, 1) != 0 || memcmp(bytes, prefix, sizeof prefix)) return false;
    uint32_t crc;
    memcpy(&crc, bytes + CRC_OFFSET, 4);
    if (crc != checksum(bytes)) return false;
    float values[2];
    uint64_t mix;
    memcpy(values, bytes + sizeof prefix, 8);
    if (!valid(PITCH, values[0]) || !valid(FORMANT, values[1])) return false;
    memcpy(&mix, values, 8);
    unsigned slot = (closed ^ 1) & 1;
    atomic_store(&k->slots[slot], mix);
    uint64_t next = next_word(closed, slot);
    if (!atomic_compare_exchange_strong(&k->published, &closed, next)) return false;
    const clap_host_params_t *params = k->host->get_extension ?
        k->host->get_extension(k->host, CLAP_EXT_PARAMS) : NULL;
    if (params && params->rescan) params->rescan(k->host, CLAP_PARAM_RESCAN_VALUES);
    return true;
}

static uint32_t tail_frames(const clap_plugin_t *p) { (void)p; return TAIL; }
