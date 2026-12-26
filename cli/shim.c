// Blood の Atomic は値に埋め込む型で、calloc や mmap で取った番地には置けない(平らな構造体に
// 入れられず、std.rt の番地版は利用者のパッケージから呼べない)。そこだけ C にする。
#include <fcntl.h>
#include <stdint.h>

uint64_t koe_load(uint64_t at) {
    return __atomic_load_n((const uint64_t *)(uintptr_t)at, __ATOMIC_ACQUIRE);
}

void koe_store(uint64_t at, uint64_t v) {
    __atomic_store_n((uint64_t *)(uintptr_t)at, v, __ATOMIC_RELEASE);
}

void koe_add(uint64_t at, uint64_t v) {
    __atomic_fetch_add((uint64_t *)(uintptr_t)at, v, __ATOMIC_RELAXED);
}

// open は可変長引数で、arm64 の macOS では固定引数の宣言で呼ぶと mode が壊れる。
int32_t koe_open(const char *path) {
    return open(path, O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
}

#include "config.h"
#include <errno.h>
#include <math.h>
#include <regex.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <limits.h>

int koe_config_path(char *path, size_t size) {
    const char *home = getenv("HOME"), *xdg = getenv("XDG_CONFIG_HOME");
    if (!home || *home != '/') return -1;
    char local[PATH_MAX];
    if (snprintf(local, sizeof local, "%s/.config/koe", home) >= sizeof local) return -1;
    struct stat st;
    int use_local = !xdg || *xdg != '/' || (stat(local, &st) == 0 && S_ISDIR(st.st_mode));
    int n = use_local ? snprintf(path, size, "%s/config.toml", local)
                      : snprintf(path, size, "%s/koe/config.toml", xdg);
    return n < 0 || (size_t)n >= size ? -1 : 0;
}

// Two top-level numeric TOML keys. Reject unknown keys and duplicate assignments.
int koe_config_read(KoeValues *out) {
    char path[PATH_MAX], line[4096];
    if (koe_config_path(path, sizeof path)) return -1;
    *out = (KoeValues){0};
    FILE *file = fopen(path, "r");
    if (!file) return errno == ENOENT ? 0 : -1;
    regex_t number;
    if (regcomp(&number, "^[+-]?(0|[1-9](_?[0-9])*)([.][0-9](_?[0-9])*)?([eE][+-]?[0-9](_?[0-9])*)?$", REG_EXTENDED | REG_NOSUB)) {
        fclose(file);
        return -1;
    }
    int seen = 0, result = 0;
    while (fgets(line, sizeof line, file)) {
        if (!strchr(line, '\n') && !feof(file)) { result = -1; break; }
        line[strcspn(line, "#\r\n")] = 0;
        char *key = line + strspn(line, " \t");
        if (!*key) continue;
        result = -1;
        char *eq = strchr(key, '=');
        if (!eq) break;
        *eq++ = 0;
        size_t len = strlen(key);
        while (len && strchr(" \t", key[len-1])) key[--len] = 0;
        int bit = !strcmp(key, "pitch") ? 1 : !strcmp(key, "formant") ? 2 : 0;
        if (!bit || (seen & bit)) break;
        seen |= bit;
        char *value = eq + strspn(eq, " \t");
        len = strlen(value);
        while (len && strchr(" \t", value[len-1])) value[--len] = 0;
        if (regexec(&number, value, 0, NULL, 0)) break;
        char *dst = value;
        for (char *p = value; *p; p++) if (*p != '_') *dst++ = *p;
        *dst = 0;
        double v = strtod(value, NULL);
        if (!isfinite(v) || fabs(v) > 12) break;
        if (bit == 1) out->pitch = v; else out->formant = v;
        result = 0;
    }
    regfree(&number);
    if (ferror(file)) result = -1;
    fclose(file);
    return result;
}

int32_t koe_defaults(uint64_t control) {
    KoeValues values;
    if (koe_config_read(&values)) return -1;
    uint32_t p, f;
    memcpy(&p, &values.pitch, sizeof p);
    memcpy(&f, &values.formant, sizeof f);
    koe_store(control, p);
    koe_store(control + 8, f);
    return 0;
}

#include <unistd.h>
size_t koe_temp_dir(char *path, size_t size) {
    return confstr(_CS_DARWIN_USER_TEMP_DIR, path, size);
}

int64_t koe_state_size(int32_t fd) {
    struct stat info;
    return fstat(fd, &info) ? -1 : info.st_size;
}
