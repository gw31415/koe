#pragma once
#include "sdk/clap/entry.h"
#include "sdk/clap/factory/plugin-factory.h"
#include "sdk/clap/plugin-features.h"
#include "sdk/clap/ext/audio-ports.h"
#include "sdk/clap/ext/params.h"
#include "sdk/clap/ext/latency.h"

#ifdef KOE_EXTERNAL
#include "sdk/clap/ext/state.h"
#include "sdk/clap/ext/tail.h"
#define KOE_ID "dev.amas.koe.external"
#else
#define KOE_ID "dev.amas.koe.clap"
#endif
enum { PITCH = 1, FORMANT = 2 };
