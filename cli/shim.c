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
