#pragma once
#include <stdint.h>
#include <stddef.h>

typedef struct { float pitch, formant; } KoeValues;
int koe_config_path(char *path, size_t size);
int koe_config_read(KoeValues *out);
uint64_t koe_load(uint64_t at);
void koe_store(uint64_t at, uint64_t v);
size_t koe_temp_dir(char *path, size_t size);
