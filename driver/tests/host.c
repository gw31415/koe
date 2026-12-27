// coreaudiod の代わりに Koe.driver を読み込んで確かめる試験用ホスト。何も導入せず、音も出さない。
#include <CoreAudio/AudioServerPlugIn.h>
#include <CoreFoundation/CoreFoundation.h>
#include <dlfcn.h>
#include <execinfo.h>
#include <signal.h>
#include <math.h>
#include <mach/mach_time.h>
#include <malloc/malloc.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

static atomic_int checks, failures;
#define CHECK(cond, ...) do { atomic_fetch_add(&checks, 1); if (!(cond)) { \
    if (atomic_fetch_add(&failures, 1) < 40) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } } while (0)

static AudioServerPlugInDriverRef drv;
#define D (*drv)

enum { PLUG = 1, DEV = 2, SIN = 3, SOUT = 4, RING = 65536 };

// ---- 偽のホスト ----
static atomic_int notified;
static AudioObjectPropertyAddress last_addr;
static AudioObjectID last_object;
static OSStatus h_changed(AudioServerPlugInHostRef h, AudioObjectID o, UInt32 n, const AudioObjectPropertyAddress *a) {
    (void)h; atomic_fetch_add(&notified, 1); last_object = o; if (n) last_addr = a[0]; return 0;
}
static OSStatus h_copy(AudioServerPlugInHostRef h, CFStringRef k, CFPropertyListRef *o) { (void)h; (void)k; *o = NULL; return 0; }
static OSStatus h_write(AudioServerPlugInHostRef h, CFStringRef k, CFPropertyListRef d) { (void)h; (void)k; (void)d; return 0; }
static OSStatus h_delete(AudioServerPlugInHostRef h, CFStringRef k) { (void)h; (void)k; return 0; }
static OSStatus h_request(AudioServerPlugInHostRef h, AudioObjectID d, UInt64 a, void *i) { (void)h; (void)d; (void)a; (void)i; return 0; }
static const AudioServerPlugInHostInterface host_iface = { h_changed, h_copy, h_write, h_delete, h_request };

// 直後が PROT_NONE のページになる領域。ドライバが 1 バイトでも書き越せば落ちる。
static void *guarded(size_t size) {
    static __thread unsigned char *page;
    size_t pg = (size_t)getpagesize();
    if (!page) {
        page = mmap(NULL, pg * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
        mprotect(page + pg, pg, PROT_NONE);
    }
    memset(page, 0xAB, pg);
    return page + pg - size;
}

static AudioObjectPropertyAddress addr(AudioObjectPropertySelector sel, AudioObjectPropertyScope scope) {
    AudioObjectPropertyAddress a = { sel, scope, kAudioObjectPropertyElementMain };
    return a;
}

// ---- 宣言している属性 ----
typedef enum { CUSTOM, RAW, U32, F64, IDS, STR, ASBD, RANGED, RANGE, LAYOUT } Kind;
typedef struct {
    AudioObjectID obj; AudioObjectPropertySelector sel; Kind kind;
    int size[3];       // global, input, output のバイト数
    UInt32 val[3];     // U32 と IDS(先頭)の期待値
    int settable;
    const char *str;
} Prop;

#define SAME(n) { n, n, n }
#define P_U32(o, s, v) { o, s, U32, SAME(4), SAME(v), 0, NULL }
#define P_STR(o, s, t) { o, s, STR, SAME(8), SAME(0), 0, t }

static const Prop props[] = {
    P_U32(PLUG, kAudioObjectPropertyBaseClass, kAudioObjectClassID),
    P_U32(PLUG, kAudioObjectPropertyClass, kAudioPlugInClassID),
    P_U32(PLUG, kAudioObjectPropertyOwner, 0),
    P_STR(PLUG, kAudioObjectPropertyManufacturer, "koe"),
    { PLUG, kAudioObjectPropertyOwnedObjects, IDS, SAME(4), SAME(DEV), 0, NULL },
    { PLUG, kAudioPlugInPropertyDeviceList, IDS, SAME(4), SAME(DEV), 0, NULL },
    { PLUG, kAudioPlugInPropertyBoxList, IDS, SAME(0), SAME(0), 0, NULL },
    P_U32(PLUG, kAudioPlugInPropertyTranslateUIDToBox, 0),
    P_U32(PLUG, kAudioPlugInPropertyTranslateUIDToDevice, DEV),
    P_STR(PLUG, kAudioPlugInPropertyResourceBundle, ""),

    P_U32(DEV, kAudioObjectPropertyBaseClass, kAudioObjectClassID),
    P_U32(DEV, kAudioObjectPropertyClass, kAudioDeviceClassID),
    P_U32(DEV, kAudioObjectPropertyOwner, PLUG),
    P_STR(DEV, kAudioObjectPropertyName, "Koe"),
    P_STR(DEV, kAudioObjectPropertyManufacturer, "koe"),
    P_STR(DEV, kAudioDevicePropertyDeviceUID, "Koe_UID"),
    P_STR(DEV, kAudioDevicePropertyModelUID, "Koe_ModelUID"),
    { DEV, kAudioObjectPropertyOwnedObjects, IDS, { 8, 4, 4 }, { SIN, SIN, SOUT }, 0, NULL },
    { DEV, kAudioDevicePropertyStreams, IDS, { 8, 4, 4 }, { SIN, SIN, SOUT }, 0, NULL },
    P_U32(DEV, kAudioDevicePropertyTransportType, kAudioDeviceTransportTypeVirtual),
    { DEV, kAudioDevicePropertyRelatedDevices, IDS, SAME(4), SAME(DEV), 0, NULL },
    P_U32(DEV, kAudioDevicePropertyClockDomain, 0),
    P_U32(DEV, kAudioDevicePropertyDeviceIsAlive, 1),
    P_U32(DEV, kAudioDevicePropertyDeviceIsRunning, 0),
    { DEV, kAudioDevicePropertyDeviceCanBeDefaultDevice, U32, SAME(4), { 0, 1, 0 }, 0, NULL },
    P_U32(DEV, kAudioDevicePropertyDeviceCanBeDefaultSystemDevice, 0),
    { DEV, kAudioDevicePropertyLatency, U32, SAME(4), { 0, 88, 0 }, 0, NULL },
    { DEV, kAudioObjectPropertyCustomPropertyInfoList, CUSTOM, SAME(24), SAME(0), 0, NULL },
    P_U32(DEV, kAudioDevicePropertySafetyOffset, 0),
    { DEV, kAudioObjectPropertyControlList, IDS, SAME(0), SAME(0), 0, NULL },
    { DEV, kAudioDevicePropertyNominalSampleRate, F64, SAME(8), SAME(0), 1, NULL },
    { DEV, kAudioDevicePropertyAvailableNominalSampleRates, RANGE, SAME(16), SAME(0), 0, NULL },
    P_U32(DEV, kAudioDevicePropertyIsHidden, 0),
    { DEV, kAudioDevicePropertyPreferredChannelsForStereo, RAW, SAME(8), SAME(1), 0, NULL },
    { DEV, kAudioDevicePropertyPreferredChannelLayout, LAYOUT, SAME(32), SAME(0), 0, NULL },
    P_U32(DEV, kAudioDevicePropertyZeroTimeStampPeriod, 16384),
    P_U32(DEV, kAudioDevicePropertyClockAlgorithm, kAudioDeviceClockAlgorithmRaw),
    P_U32(DEV, kAudioDevicePropertyClockIsStable, 1),

#define STREAM(o, dir, term) \
    P_U32(o, kAudioObjectPropertyBaseClass, kAudioObjectClassID), \
    P_U32(o, kAudioObjectPropertyClass, kAudioStreamClassID), \
    P_U32(o, kAudioObjectPropertyOwner, DEV), \
    { o, kAudioObjectPropertyOwnedObjects, IDS, SAME(0), SAME(0), 0, NULL }, \
    { o, kAudioStreamPropertyIsActive, U32, SAME(4), SAME(1), 1, NULL }, \
    P_U32(o, kAudioStreamPropertyDirection, dir), \
    P_U32(o, kAudioStreamPropertyTerminalType, term), \
    P_U32(o, kAudioStreamPropertyStartingChannel, 1), \
    P_U32(o, kAudioStreamPropertyLatency, 0), \
    { o, kAudioStreamPropertyVirtualFormat, ASBD, SAME(40), SAME(0), 1, NULL }, \
    { o, kAudioStreamPropertyPhysicalFormat, ASBD, SAME(40), SAME(0), 1, NULL }, \
    { o, kAudioStreamPropertyAvailableVirtualFormats, RANGED, SAME(56), SAME(0), 0, NULL }, \
    { o, kAudioStreamPropertyAvailablePhysicalFormats, RANGED, SAME(56), SAME(0), 0, NULL }
    STREAM(SIN, 1, kAudioStreamTerminalTypeMicrophone),
    STREAM(SOUT, 0, kAudioStreamTerminalTypeSpeaker),
};
#define NPROPS (sizeof props / sizeof props[0])

static const AudioObjectPropertyScope scopes[3] = {
    kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyScopeInput, kAudioObjectPropertyScopeOutput };

static int asbd_ok(const AudioStreamBasicDescription *f) {
    return f->mSampleRate == 48000 && f->mFormatID == kAudioFormatLinearPCM &&
        f->mFormatFlags == (kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked) && f->mBytesPerPacket == 4 &&
        f->mFramesPerPacket == 1 && f->mBytesPerFrame == 4 && f->mChannelsPerFrame == 1 && f->mBitsPerChannel == 32;
}

static CFStringRef uid_qualifier;

static void check_value(const Prop *p, int sc, const void *d) {
    const UInt32 *u = d;
    switch (p->kind) {
    case U32: CHECK(u[0] == p->val[sc], "obj %u sel %.4s scope %d value %u != %u", p->obj, (const char *)&p->sel, sc, u[0], p->val[sc]); break;
    case IDS:
        if (p->size[sc] >= 4) CHECK(u[0] == p->val[sc], "obj %u sel %x first id %u", p->obj, p->sel, u[0]);
        if (p->size[sc] == 8) CHECK(u[1] == SOUT, "second id %u", u[1]);
        break;
    case F64: CHECK(*(const Float64 *)d == 48000.0, "rate"); break;
    case RANGE: { const AudioValueRange *r = d; CHECK(r->mMinimum == 48000 && r->mMaximum == 48000, "range"); break; }
    case ASBD: CHECK(asbd_ok(d), "asbd obj %u", p->obj); break;
    case RANGED: { const AudioStreamRangedDescription *r = d;
        CHECK(asbd_ok(&r->mFormat) && r->mSampleRateRange.mMinimum == 48000 && r->mSampleRateRange.mMaximum == 48000, "ranged obj %u", p->obj); break; }
    case LAYOUT: { const AudioChannelLayout *l = d;
        CHECK(l->mChannelLayoutTag == kAudioChannelLayoutTag_UseChannelDescriptions && l->mChannelBitmap == 0 &&
              l->mNumberChannelDescriptions == 1 && l->mChannelDescriptions[0].mChannelLabel == kAudioChannelLabel_Mono, "layout"); break; }
    case CUSTOM:
        CHECK(u[0] == 'ac01' && u[1] == kAudioServerPlugInCustomPropertyDataTypeCFPropertyList &&
              u[2] == kAudioServerPlugInCustomPropertyDataTypeNone, "mix property descriptor");
        CHECK(u[3] == 'dmon' && u[4] == kAudioServerPlugInCustomPropertyDataTypeCFPropertyList &&
              u[5] == kAudioServerPlugInCustomPropertyDataTypeNone, "monitor descriptor");
        break;
    case RAW: CHECK(u[0] == 1 && u[1] == 1, "stereo pair"); break;
    case STR: {
        CFStringRef s = *(const CFStringRef *)d;
        CHECK(s && CFGetTypeID(s) == CFStringGetTypeID(), "not a CFString");
        if (s) {
            CFStringRef want = CFStringCreateWithCString(NULL, p->str, kCFStringEncodingUTF8);
            CHECK(CFEqual(s, want), "string sel %x != %s", p->sel, p->str);
            CFRelease(want);
            CFRelease(s);
        }
        break;
    }
    }
}

static const Prop *find_prop(AudioObjectID o, AudioObjectPropertySelector s) {
    for (size_t i = 0; i < NPROPS; i++) if (props[i].obj == o && props[i].sel == s) return &props[i];
    return NULL;
}

// 配列の属性の 1 要素の大きさ。値が 1 つの属性は 0。
static UInt32 element_size(const Prop *p) {
    switch (p->kind) {
    case CUSTOM: return sizeof(AudioServerPlugInCustomPropertyInfo);
    case IDS: return sizeof(AudioObjectID);
    case RANGE: return sizeof(AudioValueRange);
    case RANGED: return sizeof(AudioStreamRangedDescription);
    default: return 0;
    }
}

// 配列は、呼び手のバッファに入る要素だけを書いて noErr を返す。
static void check_truncation(const Prop *p, const AudioObjectPropertyAddress *a, UInt32 element, UInt32 want) {
    unsigned char full[128];
    UInt32 used = 999;
    CHECK(D->GetPropertyData(drv, p->obj, 0, a, 0, NULL, sizeof full, &used, full) == 0 && used == want, "full array sel %x", p->sel);
    for (UInt32 cap = 0; cap <= want + element; cap++) {
        UInt32 expect = cap / element * element;
        if (expect > want) expect = want;
        unsigned char *buf = guarded(cap);
        used = 999;
        OSStatus e = D->GetPropertyData(drv, p->obj, 0, a, 0, NULL, cap, &used, buf);
        CHECK(e == 0 && used == expect, "cap %u obj %u sel %x -> %x used %u != %u", cap, p->obj, p->sel, e, used, expect);
        if (e != 0 || used != expect) continue;
        CHECK(!memcmp(buf, full, expect), "cap %u sel %x: wrong elements", cap, p->sel);
        int untouched = 1;
        for (UInt32 i = expect; i < cap; i++) if (buf[i] != 0xAB) untouched = 0;
        CHECK(untouched, "cap %u sel %x: wrote past the last whole element", cap, p->sel);
    }
}

static void test_each_property(void) {
    for (size_t i = 0; i < NPROPS; i++) {
        const Prop *p = &props[i];
        const void *q = p->sel == kAudioPlugInPropertyTranslateUIDToDevice || p->sel == kAudioPlugInPropertyTranslateUIDToBox ? &uid_qualifier : NULL;
        UInt32 qs = q ? sizeof(CFStringRef) : 0;
        for (int sc = 0; sc < 3; sc++) {
            AudioObjectPropertyAddress a = addr(p->sel, scopes[sc]);
            CHECK(D->HasProperty(drv, p->obj, 0, &a), "has obj %u sel %x", p->obj, p->sel);
            Boolean settable = 2;
            CHECK(D->IsPropertySettable(drv, p->obj, 0, &a, &settable) == 0 && settable == p->settable, "settable obj %u sel %x = %d", p->obj, p->sel, settable);
            UInt32 size = 999;
            CHECK(D->GetPropertyDataSize(drv, p->obj, 0, &a, qs, q, &size) == 0 && size == (UInt32)p->size[sc], "size obj %u sel %x scope %d = %u", p->obj, p->sel, sc, size);
            UInt32 want = (UInt32)p->size[sc], used = 999;
            void *buf = guarded(want);
            OSStatus e = D->GetPropertyData(drv, p->obj, 0, &a, qs, q, want, &used, buf);
            CHECK(e == 0 && used == want, "get obj %u sel %x: %x used %u", p->obj, p->sel, e, used);
            if (e == 0) check_value(p, sc, buf);
            unsigned char big[128];
            memset(big, 0xCD, sizeof big);
            used = 999;
            e = D->GetPropertyData(drv, p->obj, 0, &a, qs, q, sizeof big, &used, big);
            CHECK(e == 0 && used == want && big[want] == 0xCD, "get big obj %u sel %x", p->obj, p->sel);
            if (e == 0 && p->kind == STR) CFRelease(*(CFStringRef *)big);
            UInt32 element = element_size(p);
            if (element) check_truncation(p, &a, element, want);
            else if (want > 0) {
                for (UInt32 small = 0; small < want; small += (want > 1 ? want - 1 : 1)) {
                    unsigned char guard[128];
                    memset(guard, 0xEE, sizeof guard);
                    used = 999;
                    e = D->GetPropertyData(drv, p->obj, 0, &a, qs, q, small, &used, guard);
                    CHECK(e == kAudioHardwareBadPropertySizeError && guard[0] == 0xEE && used == 999, "short %u obj %u sel %x -> %x", small, p->obj, p->sel, e);
                }
            }
        }
    }
}

// SDK のヘッダにある選択子をすべて当てて、宣言していないものを持つと言わないことを見る。
static const AudioObjectPropertySelector all_selectors[] = {
    'bcls','clas','stdv','lnam','lmod','lmak','lchn','lccn','lcnn','ownd','iden','snum','fwvn','piid','dev#','uidd','box#','uidb',
    'clk#','uidc','end#','uide','tran','buid','bhau','bhvi','bhmi','bpro','bxon','bxof','bdv#','bcl#','capp','uid ','muid','akin',
    'clkd','livn','goin','dflt','sflt','ltnc','stm#','ctrl','saft','nsrt','nsr#','icon','hidn','dch2','srnd','resc','resf','cuid',
    'acom','agrp','priv','sact','sdir','term','schn','sfmt','sfma','pft ','pfta','cscp','celm','sdrv','sdrr','lcsv','lcdv','lcdr',
    'lcsd','lcds','bcvl','scci','scai','scin','clkk','spcv','spcc','cust','rsrc','ring','clok','cstb', 0, 'zzzz', 0xFFFFFFFF };

static void test_unknown(void) {
    const AudioObjectID objects[] = { PLUG, DEV, SIN, SOUT };
    int unknown = 0;
    for (size_t o = 0; o < 4; o++) for (size_t s = 0; s < sizeof all_selectors / sizeof all_selectors[0]; s++) for (int sc = 0; sc < 3; sc++) {
        if (find_prop(objects[o], all_selectors[s])) continue;
        unknown++;
        AudioObjectPropertyAddress a = addr(all_selectors[s], scopes[sc]);
        Boolean st = 0; UInt32 size = 0, used = 0; unsigned char buf[128] = { 0 };
        CHECK(!D->HasProperty(drv, objects[o], 0, &a), "claims obj %u sel %x", objects[o], a.mSelector);
        CHECK(D->IsPropertySettable(drv, objects[o], 0, &a, &st) == kAudioHardwareUnknownPropertyError, "settable unknown");
        CHECK(D->GetPropertyDataSize(drv, objects[o], 0, &a, 0, NULL, &size) == kAudioHardwareUnknownPropertyError, "size unknown");
        CHECK(D->GetPropertyData(drv, objects[o], 0, &a, 0, NULL, sizeof buf, &used, buf) == kAudioHardwareUnknownPropertyError, "get unknown");
        CHECK(D->SetPropertyData(drv, objects[o], 0, &a, 0, NULL, sizeof buf, buf) == kAudioHardwareUnknownPropertyError, "set unknown");
    }
    const AudioObjectID bad[] = { 0, 5, 100, 0xFFFFFFFF };
    for (size_t o = 0; o < 4; o++) {
        AudioObjectPropertyAddress a = addr(kAudioObjectPropertyClass, kAudioObjectPropertyScopeGlobal);
        Boolean st = 0; UInt32 size = 0, used = 0; unsigned char buf[128] = { 0 };
        CHECK(!D->HasProperty(drv, bad[o], 0, &a), "has bad object");
        CHECK(D->IsPropertySettable(drv, bad[o], 0, &a, &st) == kAudioHardwareBadObjectError, "settable bad obj");
        CHECK(D->GetPropertyDataSize(drv, bad[o], 0, &a, 0, NULL, &size) == kAudioHardwareBadObjectError, "size bad obj");
        CHECK(D->GetPropertyData(drv, bad[o], 0, &a, 0, NULL, sizeof buf, &used, buf) == kAudioHardwareBadObjectError, "get bad obj");
        CHECK(D->SetPropertyData(drv, bad[o], 0, &a, 0, NULL, sizeof buf, buf) == kAudioHardwareBadObjectError, "set bad obj");
    }
    printf("  unknown (object, selector, scope) combinations: %d\n", unknown);
    // UID の翻訳: 違う UID は 0、qualifier の大きさ違いはエラー。
    AudioObjectPropertyAddress a = addr(kAudioPlugInPropertyTranslateUIDToDevice, kAudioObjectPropertyScopeGlobal);
    CFStringRef other = CFSTR("BlackHole2ch_UID");
    UInt32 used = 0, got = 99;
    CHECK(D->GetPropertyData(drv, PLUG, 0, &a, sizeof other, &other, 4, &used, &got) == 0 && got == 0, "other uid -> %u", got);
    CHECK(D->GetPropertyData(drv, PLUG, 0, &a, 0, NULL, 4, &used, &got) == kAudioHardwareBadPropertySizeError, "no qualifier");
}

static OSStatus set(AudioObjectID o, AudioObjectPropertySelector s, const void *d, UInt32 n) {
    AudioObjectPropertyAddress a = addr(s, kAudioObjectPropertyScopeGlobal);
    return D->SetPropertyData(drv, o, 0, &a, 0, NULL, n, d);
}

static UInt32 get_u32(AudioObjectID o, AudioObjectPropertySelector s) {
    AudioObjectPropertyAddress a = addr(s, kAudioObjectPropertyScopeGlobal);
    UInt32 v = 12345, used = 0;
    CHECK(D->GetPropertyData(drv, o, 0, &a, 0, NULL, 4, &used, &v) == 0, "get_u32");
    return v;
}

static void test_set(void) {
    Float64 r = 48000, bad = 44100;
    CHECK(set(DEV, 'nsrt', &r, 8) == 0, "set 48k");
    CHECK(set(DEV, 'nsrt', &bad, 8) == kAudioDeviceUnsupportedFormatError, "set 44.1k");
    CHECK(set(DEV, 'nsrt', &r, 4) == kAudioHardwareBadPropertySizeError, "short rate");
    AudioStreamBasicDescription f = { 48000, 'lpcm', 9, 4, 1, 4, 1, 32, 0 };
    for (AudioObjectID s = SIN; s <= SOUT; s++) {
        CHECK(set(s, 'sfmt', &f, sizeof f) == 0 && set(s, 'pft ', &f, sizeof f) == 0, "set same format");
        CHECK(set(s, 'sfmt', &f, sizeof f - 1) == kAudioHardwareBadPropertySizeError, "short format");
        AudioStreamBasicDescription g = f; g.mChannelsPerFrame = 2;
        CHECK(set(s, 'sfmt', &g, sizeof g) == kAudioDeviceUnsupportedFormatError, "2ch");
        g = f; g.mSampleRate = 44100;
        CHECK(set(s, 'pft ', &g, sizeof g) == kAudioDeviceUnsupportedFormatError, "44.1k format");
        int before = notified;
        UInt32 off = 0, on = 1;
        CHECK(set(s, 'sact', &off, 4) == 0 && get_u32(s, 'sact') == 0, "deactivate");
        CHECK(notified == before + 1 && last_object == s && last_addr.mSelector == 'sact' &&
              last_addr.mScope == kAudioObjectPropertyScopeGlobal && last_addr.mElement == 0, "notification");
        CHECK(set(s, 'sact', &off, 4) == 0 && notified == before + 1, "no change, no notification");
        CHECK(set(s, 'sact', &on, 4) == 0 && get_u32(s, 'sact') == 1 && notified == before + 2, "activate");
    }
    UInt32 v = 5;
    CHECK(set(DEV, 'livn', &v, 4) == kAudioHardwareUnsupportedOperationError, "read-only set");
}

// ---- 時計 ----
static double seconds_per_tick(void) {
    mach_timebase_info_data_t tb; mach_timebase_info(&tb);
    return (double)tb.numer / tb.denom * 1e-9;
}

static void test_clock(void) {
    const double spt = seconds_per_tick();
    CHECK(get_u32(DEV, 'goin') == 0, "idle");
    CHECK(D->StartIO(drv, DEV, 1) == 0, "start");
    CHECK(get_u32(DEV, 'goin') == 1, "running");
    Float64 s0 = 0, prev_s = -1, s = 0; UInt64 h0 = 0, prev_h = 0, h = 0, seed = 0;
    UInt64 begin = mach_absolute_time();
    int calls = 0, steps = 0;
    double worst_ppm = 0, max_age = 0;
    while ((mach_absolute_time() - begin) * spt < 3.0) {
        CHECK(D->GetZeroTimeStamp(drv, DEV, 1, &s, &h, &seed) == 0, "gzts");
        UInt64 now = mach_absolute_time();
        calls++;
        if (calls == 1) { s0 = s; h0 = h; CHECK(s == 0, "first sample time %f", s); }
        CHECK(s >= prev_s && h >= prev_h, "not monotonic");
        CHECK(h <= now, "timestamp in the future");
        CHECK(seed == 1, "seed");
        CHECK(((long long)s) % 16384 == 0, "not a multiple of the period");
        double age = (now - h) * spt;
        if (age > max_age) max_age = age;
        if (s > prev_s && calls > 1) {
            steps++;
            CHECK(s - prev_s == 16384, "skipped a period: %f", s - prev_s);
            double rate = (s - s0) / ((h - h0) * spt);
            double ppm = fabs(rate - 48000) / 48000 * 1e6;
            if (ppm > worst_ppm) worst_ppm = ppm;
        }
        prev_s = s; prev_h = h;
        usleep(1000);
    }
    CHECK(steps >= 8 && (prev_h - h0) * spt > 1.0, "too few periods: %d", steps);
    CHECK(worst_ppm <= 50, "ppm %f", worst_ppm);
    CHECK(max_age < 16384.0 / 48000 + 0.05, "stale timestamp %f", max_age);
    printf("  clock: %d calls, %d periods over %.3f s, worst rate error %.6f ppm, max age %.1f ms\n",
           calls, steps, (prev_h - h0) * spt, worst_ppm, max_age * 1e3);
    CHECK(D->StartIO(drv, DEV, 2) == 0, "second client");
    CHECK(D->StopIO(drv, DEV, 1) == 0 && get_u32(DEV, 'goin') == 1, "still running");
    Float64 s2; UInt64 h2;
    CHECK(D->GetZeroTimeStamp(drv, DEV, 2, &s2, &h2, &seed) == 0 && s2 >= prev_s, "clock kept across clients");
    CHECK(D->StopIO(drv, DEV, 2) == 0 && get_u32(DEV, 'goin') == 0, "stopped");
    CHECK(D->StopIO(drv, DEV, 2) == kAudioHardwareIllegalOperationError, "stop when stopped");
    CHECK(D->StartIO(drv, 9, 1) == kAudioHardwareBadObjectError, "start bad object");
    CHECK(D->StopIO(drv, SIN, 1) == kAudioHardwareBadObjectError, "stop bad object");
    CHECK(D->GetZeroTimeStamp(drv, 9, 1, &s2, &h2, &seed) == kAudioHardwareBadObjectError, "gzts bad object");
}

// ---- IO ----
static OSStatus io(UInt32 op, long long time, UInt32 frames, void *buf) {
    AudioServerPlugInIOCycleInfo info;
    memset(&info, 0, sizeof info);
    // 使わない側の時刻には壊れた値を入れ、取り違えを検出する。
    info.mInputTime.mSampleTime = op == kAudioServerPlugInIOOperationReadInput ? (Float64)time : 7777777;
    info.mOutputTime.mSampleTime = op == kAudioServerPlugInIOOperationWriteMix ? (Float64)time : 8888888;
    AudioObjectID stream = op == kAudioServerPlugInIOOperationReadInput ? SIN : SOUT;
    return D->DoIOOperation(drv, DEV, stream, 1, op, frames, &info, buf, NULL);
}
#define WRITE kAudioServerPlugInIOOperationWriteMix
#define READ kAudioServerPlugInIOOperationReadInput

static uint64_t session = 1, sequence;
static OSStatus control(pid_t pid, uint32_t op, uint64_t token, uint64_t seq, float pitch, float formant) {
    uint8_t packet[32] = "AC01";
    memcpy(packet+4,&op,4); memcpy(packet+8,&token,8); memcpy(packet+16,&seq,8);
    memcpy(packet+24,&pitch,4); memcpy(packet+28,&formant,4);
    CFDataRef data = CFDataCreate(NULL, packet, sizeof packet);
    AudioObjectPropertyAddress a = addr('ac01', kAudioObjectPropertyScopeGlobal);
    OSStatus e = D->SetPropertyData(drv, DEV, pid, &a, 0, NULL, sizeof data, &data);
    CFRelease(data);
    return e;
}
static OSStatus mix(float pitch, float formant, int enabled) {
    uint32_t op = enabled ? (sequence ? 2 : 1) : 3;
    OSStatus e = control(getpid(), op, session, ++sequence, pitch, formant);
    if (!e && !enabled) { session++; sequence = 0; }
    return e;
}

static void test_conversion(void) {
    CHECK(D->StartIO(drv, DEV, 1) == 0, "start");
    float w[256], r[256], second[256];
    for (int i = 0; i < 256; i++) w[i] = 0.25;
    io(WRITE, 0, 256, w);
    io(READ, 0, 256, r);
    CHECK(!memcmp(r, (float[256]){0}, sizeof r), "no dry signal without controller");
    CHECK(mix(4, 2, 1) == 0, "enable");
    CHECK(control(getpid(),1,session+1,1,0,0) != 0, "second owner");
    CHECK(control(getpid(),2,session,sequence,0,0) != 0, "replayed update");
    CHECK(control(getpid()+1,3,session,sequence+1,0,0) != 0, "different client");
    CHECK(control(getpid(),3,session+1,sequence+1,0,0) != 0, "different session");
    CHECK(mix(NAN, 0, 1) != 0 && mix(0, 13, 1) != 0, "reject bad controls");
    CFStringRef wrong = CFSTR("invalid");
    CHECK(set(DEV, 'ac01', &wrong, sizeof wrong) != 0, "reject wrong type");
    AudioObjectPropertyAddress a = addr('ac01', kAudioObjectPropertyScopeGlobal);
    CFDataRef data = NULL;
    UInt32 used;
    CHECK(D->GetPropertyData(drv, DEV, 0, &a, 0, NULL, sizeof data, &used, &data) == 0 &&
        data && CFDataGetLength(data) == 8 && !memcmp(CFDataGetBytePtr(data), (float[]){4, 2}, 8), "mix readback");
    if (data) CFRelease(data);
    // Move a 200 Hz voiced signal up an octave during a continuous session.
    double dry = 0, shifted = 0, dry_cos = 0, shifted_cos = 0;
    for (int t = 0; t < 256 * 220; t += 256) {
        if (t == 256 * 20) CHECK(mix(12, 0, 1) == 0, "live update");
        for (int i = 0; i < 256; i++) w[i] = 0.4 * sin(2 * M_PI * (t + i) / 240);
        io(WRITE, t + 256, 256, w);
        io(READ, t + 256, 256, r);
        io(READ, t + 256, 256, second);
        CHECK(!memcmp(r, second, sizeof r), "two readers, one render");
        for (int i = 0; i < 256; i++) if (t + i >= 256 * 220 - 48000) {
            double phase = 2 * M_PI * (t + i) / 240;
            dry += r[i] * sin(phase);
            shifted += r[i] * sin(phase * 2);
            dry_cos += r[i] * cos(phase);
            shifted_cos += r[i] * cos(phase * 2);
        }
    }
    dry = hypot(dry, dry_cos) / 24000;
    shifted = hypot(shifted, shifted_cos) / 24000;
    printf("  200 Hz -> 400 Hz: amplitudes %.5f / %.5f\n", dry, shifted);
    CHECK(shifted > 0.02 && shifted > dry * 4, "pitch shift without dry mix");
    CHECK(mix(0, 0, 0) == 0, "disable");
    io(READ, 256 * 220, 256, r);
    CHECK(!memcmp(r, (float[256]){0}, sizeof r), "mute even previously buffered samples");
    CHECK(mix(0, 0, 1) == 0, "re-enable");
    memset(w, 0, sizeof w);
    io(READ, 256 * 220, 256, r);
    CHECK(!memcmp(r, w, sizeof r), "no old ring samples after re-acquire");
    io(WRITE, 256 * 221, 256, w);
    io(READ, 256 * 221, 256, r);
    CHECK(!memcmp(r, (float[256]){0}, sizeof r), "no retained DSP after re-acquire");
    io(WRITE, 1000000, 256, w);
    io(READ, 1000000, 256, r);
    CHECK(!memcmp(r, (float[256]){0}, sizeof r), "no DSP history across a gap");
    CHECK(D->StopIO(drv, DEV, 1) == 0, "stop");
}

// At neutral settings the DSP adds 88 samples. Use real, bounded samples.
static UInt32 pattern(long long t) {
    return 0x3E000000 | ((UInt64)t * 0x9E3779B97F4A7C15ull >> 41);
}
static int matches(const UInt32 *r, long long t, UInt32 n, long long start) {
    for (UInt32 i = 0; i < n; i++) {
        long long source = t + i - 88;
        UInt32 bits = source < start ? 0 : pattern(source);
        float expected, actual;
        memcpy(&expected, &bits, 4);
        memcpy(&actual, r + i, 4);
        if (!(fabsf(expected - actual) < 1e-5f)) return 0;
    }
    return 1;
}
static void fill(UInt32 *b, long long t, UInt32 n) { for (UInt32 i = 0; i < n; i++) b[i] = pattern(t + i); }
static int all_zero(const UInt32 *b, UInt32 n) { for (UInt32 i = 0; i < n; i++) if (b[i]) return 0; return 1; }

static void expect_zero(long long t, UInt32 n, const char *why) {
    UInt32 r[4096];
    memset(r, 0x5A, sizeof r);
    CHECK(io(READ, t, n, r) == 0, "read");
    CHECK(all_zero(r, n), "%s: expected silence at %lld", why, t);
    CHECK(r[n] == 0x5A5A5A5A, "%s: wrote past the buffer", why);
}

static void test_loopback(UInt32 frames) {
    CHECK(D->StartIO(drv, DEV, 1) == 0, "start");
    UInt32 w[4096], r[4096];
    expect_zero(0, frames, "before any write");
    expect_zero(5 * RING + 100, frames, "before any write, later lap");
    // 半端な起点にして、ブロックがリングの端をまたぐようにする。
    long long t = RING - 7;
    int crossed = 0, mismatched = 0;
    for (int i = 0; i < 10000; i++, t += frames) {
        // Refresh the five-second controller lease even on a busy test host.
        if (i % 64 == 0) mix(0, 0, 1);
        fill(w, t, frames);
        if ((t / RING) != ((t + frames - 1) / RING)) crossed++;
        CHECK(io(WRITE, t, frames, w) == 0, "write");
        CHECK(io(READ, t, frames, r) == 0, "read");
        if (!matches(r, t, frames, RING - 7)) mismatched++;
    }
    CHECK(mismatched == 0, "%d mismatched blocks", mismatched);
    CHECK(crossed > 0, "never crossed the ring boundary");
    printf("  %u frames: 10000 write/read pairs, %d blocks straddle the ring end, %d mismatches\n", frames, crossed, mismatched);
    // 書き手が止まった / 読み手が先行した。
    for (long long k = t; k < t + 2 * RING; k += frames) expect_zero(k, frames, "writer stopped");
    // 半分だけ書かれた所を読む。
    CHECK(io(READ, t - frames / 2, frames, r) == 0, "read");
    fill(w, t - frames / 2, frames / 2);
    CHECK(matches(r, t - frames / 2, frames / 2, RING - 7) && all_zero(r + frames / 2, frames - frames / 2), "partially written block");
    // ちょうど 1 周前、数周前。
    long long last = t - frames;
    expect_zero(last + RING, frames, "one lap later");
    expect_zero(last + 7LL * RING, frames, "seven laps later");
    expect_zero(last - RING, frames, "one lap earlier");
    // 負の時刻。
    expect_zero(-(long long)frames, frames, "negative time");
    fill(w, 0, frames);
    CHECK(io(WRITE, -5, frames, w) == 0, "write across zero");
    CHECK(io(READ, -5, frames, r) == 0 && all_zero(r, 5) && matches(r + 5, 5, frames - 5, 0), "negative head is silent");
    CHECK(D->StopIO(drv, DEV, 1) == 0, "stop");
    // 再開すると時刻は 0 からになるので、前回の音が残っていてはいけない。
    CHECK(D->StartIO(drv, DEV, 1) == 0, "restart");
    for (long long k = 0; k < RING; k += frames) expect_zero(k, frames, "after restart");
    expect_zero(last, frames, "after restart, previous position");
    CHECK(D->StopIO(drv, DEV, 1) == 0, "stop");
}

static void test_offset_loopback(void) {
    // 実機の順序: 書き手は現在より先、読み手は過去を読む。
    CHECK(D->StartIO(drv, DEV, 1) == 0, "start");
    UInt32 w[512], r[512];
    int bad = 0;
    for (long long c = 0; c < 10000; c++) {
        if (c % 64 == 0) mix(0, 0, 1);
        long long now = c * 32;
        fill(w, now + 96, 32);
        io(WRITE, now + 96, 32, w);
        io(READ, now - 32, 32, r);
        if (now - 32 < 96) { if (!all_zero(r, 32)) bad++; }
        else if (!matches(r, now - 32, 32, 96)) bad++;
    }
    CHECK(bad == 0, "offset loopback: %d bad blocks", bad);
    CHECK(D->StopIO(drv, DEV, 1) == 0, "stop");
}

static void test_monitor(void) {
    AudioServerPlugInClientInfo c = { 11, getpid(), 1, CFSTR("reader") };
    AudioServerPlugInClientInfo other = { 12, getpid()+1, 1, CFSTR("other") };
    CHECK(!D->AddDeviceClient(drv, DEV, &c) && !D->AddDeviceClient(drv, DEV, &other), "add");
    CHECK(!D->StartIO(drv, DEV, 11) && !mix(0, 0, 1), "start monitor");
    AudioObjectPropertyAddress a = addr('dmon', kAudioObjectPropertyScopeGlobal);
    UInt8 packet[16] = { 'D','M','0','2',1 };
    CFDataRef data = CFDataCreate(NULL, packet, sizeof packet);
    CHECK(D->SetPropertyData(drv, DEV, 0, &a, 0, NULL, 8, &data) != 0, "reject unknown pid");
    CHECK(!D->SetPropertyData(drv, DEV, getpid(), &a, 0, NULL, 8, &data), "request monitor");
    CFRelease(data);
    UInt32 w[15], r[15], normal[15] = {0};
    for (int t = RING-110; t < RING+200; t+=15) {
        fill(w, t, 15);
        CHECK(!io(WRITE,t,15,w), "write postmix");
        CHECK(!io(READ,t-15,15,r) && !memcmp(r,w,sizeof r), "direct postmix");
        CHECK(!D->StartIO(drv,DEV,12), "normal client joins");
        CHECK(!io(READ,t-15,15,r) && !memcmp(w,r,sizeof r), "call and monitor share the early block");
        // HAL asks for t-15. Neutral conversion contributes 88 samples, so
        // the simultaneous reader must hear (t-15)-73, including at wrap.
        CHECK(matches(r,t,15,RING-110), "73 samples with concurrent call");
        CHECK(!D->StopIO(drv,DEV,12), "normal client leaves");
    }
    UInt32 size = 0;
    CHECK(!D->GetPropertyData(drv,DEV,getpid(),&a,0,NULL,8,&size,&data) && size==8, "status");
    CHECK(CFDataGetLength(data)==16 && CFDataGetBytePtr(data)[8]==15 && CFDataGetBytePtr(data)[12]==42, "monitor counters");
    CFRelease(data);
    // A second client can move the writer ahead by one or more periods.
    // Read the original 15-frame lead even for a split callback.
    UInt32 ahead[15];
    fill(w, RING+205, 15);
    fill(ahead, RING+220, 15);
    CHECK(!io(WRITE,RING+205,15,w) && !io(WRITE,RING+220,15,ahead), "write ahead");
    CHECK(!io(READ,RING+190,15,r) && !memcmp(w,r,sizeof r), "already published lead");
    CHECK(!io(READ,RING+205,7,r) && !io(READ,RING+212,8,r+7) &&
          !memcmp(ahead,r,sizeof r), "split read keeps lead");
    CHECK(!io(READ,RING+220,15,r) && !memcmp(ahead,r,sizeof r), "missing next block");
    for (int i=0; i<128; ++i) {
        int t = RING+235+i*15;
        fill(w,t,15);
        CHECK(!io(WRITE,t,15,w), "catch up after late write");
        if (i) {
            CHECK(!io(READ,t-15,15,r) && matches(r,t-15,15,RING-110),
                  "no repeated or skipped block after fallback");
        }
    }
    CHECK(!D->GetPropertyData(drv,DEV,getpid(),&a,0,NULL,8,&size,&data) &&
          !CFDataGetBytePtr(data)[8], "fallback reports no advance");
    CFRelease(data);
    CHECK(!D->StartIO(drv,DEV,12) && !D->StopIO(drv,DEV,12), "recorder exits");
    CHECK(!io(READ,RING+2125,15,r) && !memcmp(w,r,sizeof r), "reacquire lead");
    memcpy(normal,w,sizeof w);
    CHECK(!D->StartIO(drv,DEV,12) && !D->StopIO(drv,DEV,11), "call outlives monitor");
    fill(w, RING+2155, 15);
    CHECK(!io(WRITE,RING+2155,15,w) && !io(READ,RING+2140,15,r) &&
          !memcmp(normal,r,sizeof r), "last monitor stopped, ordinary timing");
    CHECK(matches(r,RING+2140,15,RING-110), "88 samples without monitor");
    CHECK(!D->StopIO(drv,DEV,12) && !D->RemoveDeviceClient(drv,DEV,&c) &&
          !D->RemoveDeviceClient(drv,DEV,&other), "remove");
    CHECK(!D->AddDeviceClient(drv,DEV,&c), "reuse");
    CHECK(!D->GetPropertyData(drv,DEV,getpid(),&a,0,NULL,8,&size,&data) && !CFDataGetBytePtr(data)[4], "no inherited request");
    CFRelease(data);
    CHECK(!D->RemoveDeviceClient(drv,DEV,&c), "remove reused client");
    CHECK(!mix(0,0,0), "end monitor controller session");
}

static void test_will_do(void) {
    const UInt32 ops[] = { 'thrd', 'cycl', 'read', 'cinp', 'pinp', 'pout', 'mixo', 'pmix', 'cmix', 'rite' };
    for (size_t i = 0; i < 10; i++) {
        Boolean will = 9, inplace = 0;
        CHECK(D->WillDoIOOperation(drv, DEV, 1, ops[i], &will, &inplace) == 0, "willdo");
        CHECK(will == (ops[i] == 'read' || ops[i] == 'rite') && inplace == 1, "willdo %x", ops[i]);
        AudioServerPlugInIOCycleInfo info = { 0 };
        CHECK(D->BeginIOOperation(drv, DEV, 1, ops[i], 32, &info) == 0 && D->EndIOOperation(drv, DEV, 1, ops[i], 32, &info) == 0, "begin/end");
    }
    AudioServerPlugInClientInfo c = { 1, getpid(), 1, CFSTR("test") };
    CHECK(D->AddDeviceClient(drv, DEV, &c) == 0 && D->RemoveDeviceClient(drv, DEV, &c) == 0, "clients");
    CHECK(D->AddDeviceClient(drv, 9, &c) == kAudioHardwareBadObjectError, "client bad obj");
    AudioObjectID made = 0;
    CHECK(D->CreateDevice(drv, NULL, &c, &made) == kAudioHardwareUnsupportedOperationError, "create");
    CHECK(D->DestroyDevice(drv, DEV) == kAudioHardwareUnsupportedOperationError, "destroy");
    CHECK(D->PerformDeviceConfigurationChange(drv, DEV, 0, NULL) == 0 && D->AbortDeviceConfigurationChange(drv, DEV, 0, NULL) == 0, "config change");
}

// ---- 確保の回数 ----
typedef void(malloc_logger_t)(uint32_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uint32_t);
extern malloc_logger_t *malloc_logger;
// logger の中で __thread を使うと、その確保が logger を呼んで再帰するので、スレッドを大域で指す。
static _Atomic(pthread_t) counted_thread;
static atomic_int allocations;
static void count_alloc(uint32_t type, uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t r, uint32_t skip) {
    (void)a; (void)b; (void)c; (void)r; (void)skip;
    if (atomic_load(&counted_thread) == pthread_self() && (type & 2)) atomic_fetch_add(&allocations, 1);
}

static int alloc_first, alloc_later, alloc_control;
static void *alloc_thread(void *arg) {
    (void)arg;
    UInt32 buf[512] = { 0 };
    AudioServerPlugInIOCycleInfo info = { 0 };
    Float64 s; UInt64 h, seed;
    allocations = 0; counted_thread = pthread_self();
    D->DoIOOperation(drv, DEV, SOUT, 1, WRITE, 32, &info, buf, NULL);
    counted_thread = NULL; alloc_first = allocations;
    allocations = 0; counted_thread = pthread_self();
    for (int i = 0; i < 10000; i++) {
        info.mInputTime.mSampleTime = info.mOutputTime.mSampleTime = 32 + i * 512.0;
        D->GetZeroTimeStamp(drv, DEV, 1, &s, &h, &seed);
        D->BeginIOOperation(drv, DEV, 1, WRITE, 32, &info);
        D->DoIOOperation(drv, DEV, SOUT, 1, WRITE, 512, &info, buf, NULL);
        D->DoIOOperation(drv, DEV, SIN, 1, READ, 512, &info, buf, NULL);
        D->EndIOOperation(drv, DEV, 1, WRITE, 32, &info);
    }
    counted_thread = NULL; alloc_later = allocations;
    // 数え方が効いていることの対照。
    allocations = 0; counted_thread = pthread_self();
    void *volatile p = malloc(64); free(p);
    counted_thread = NULL; alloc_control = allocations;
    return NULL;
}

static void test_allocations(void) {
    CHECK(D->StartIO(drv, DEV, 1) == 0, "start");
    mix(4, 2, 1);
    malloc_logger = count_alloc;
    pthread_t th;
    pthread_create(&th, NULL, alloc_thread, NULL);
    pthread_join(th, NULL);
    malloc_logger = NULL;
    CHECK(D->StopIO(drv, DEV, 1) == 0, "stop");
    printf("  allocations: first call on a new thread %d, next 50000 callbacks %d (control malloc counted %d)\n",
           alloc_first, alloc_later, alloc_control);
    CHECK(alloc_control == 1, "malloc counter is not working");
    CHECK(alloc_later == 0, "allocates in IO callbacks");
}

// ---- 時間 ----
static int cmp_u64(const void *a, const void *b) { UInt64 x = *(const UInt64 *)a, y = *(const UInt64 *)b; return x < y ? -1 : x > y; }

static void bench(UInt32 op, const char *name) {
    mix(4, 2, 1);
    enum { N = 10000, BATCH = 1000 };
    static UInt64 one[N];
    UInt32 buf[512]; fill(buf, 0, 512);
    AudioServerPlugInIOCycleInfo info = { 0 };
    const double ns = seconds_per_tick() * 1e9;
    for (int i = 0; i < N; i++) {
        info.mInputTime.mSampleTime = info.mOutputTime.mSampleTime = i * 32.0;
        UInt64 a = mach_absolute_time();
        D->DoIOOperation(drv, DEV, SOUT, 1, op, 32, &info, buf, NULL);
        one[i] = mach_absolute_time() - a;
    }
    UInt64 a = mach_absolute_time();
    for (int b = 0; b < N / BATCH; b++) for (int i = 0; i < BATCH; i++) {
        info.mInputTime.mSampleTime = info.mOutputTime.mSampleTime = i * 32.0;
        D->DoIOOperation(drv, DEV, SOUT, 1, op, 32, &info, buf, NULL);
    }
    double mean = (mach_absolute_time() - a) * ns / N;
    qsort(one, N, sizeof one[0], cmp_u64);
    printf("  DoIOOperation %s 32 frames: mean %.1f ns (batched), single-call median %.0f ns, p99.9 %.0f ns, max %.0f ns (timer step %.1f ns)\n",
           name, mean, one[N / 2] * ns, one[N - N / 1000] * ns, one[N - 1] * ns, ns);
}

// ---- CFString の持ち主 ----
static const struct { AudioObjectID o; AudioObjectPropertySelector s; } strings[] = {
    { PLUG, 'lmak' }, { PLUG, 'rsrc' }, { DEV, 'lnam' }, { DEV, 'lmak' }, { DEV, 'uid ' }, { DEV, 'muid' } };

static void test_strings(int rounds, int leak_on_purpose) {
    int heap = 0, tagged = 0;
    for (int n = 0; n < rounds; n++) for (size_t i = 0; i < 6; i++) {
        AudioObjectPropertyAddress a = addr(strings[i].s, kAudioObjectPropertyScopeGlobal);
        CFStringRef s = NULL; UInt32 used = 0;
        CHECK(D->GetPropertyData(drv, strings[i].o, 0, &a, 0, NULL, 8, &used, &s) == 0 && s, "string");
        if (!s) continue;
        // ヒープに置かれたものは、呼び手の持ち分がちょうど 1 のはず。
        if (malloc_size(s)) { heap++; CHECK(CFGetRetainCount(s) == 1, "retain count %ld", CFGetRetainCount(s)); }
        else tagged++;
        if (!leak_on_purpose) CFRelease(s);
    }
    printf("  CFStrings: %d heap objects with retain count 1, %d tagged/constant\n", heap, tagged);
}

static long blocks_in_use(void) {
    malloc_statistics_t st;
    malloc_zone_statistics(NULL, &st);
    return (long)st.blocks_in_use;
}

// leaks(1) は開発者モードが無効な機械では止まるので、生きている確保の数を自分で数える。
static void test_string_leaks(void) {
    test_strings(100, 0);
    long a = blocks_in_use();
    test_strings(10000, 0);
    long released = blocks_in_use() - a;
    a = blocks_in_use();
    test_strings(1000, 1);
    long kept = blocks_in_use() - a;
    printf("  live malloc blocks: +%ld after 60000 gets released, +%ld after 6000 gets deliberately not released (control)\n", released, kept);
    CHECK(released < 100, "driver keeps allocations: %ld", released);
    CHECK(kept >= 1000, "the counter does not see unreleased strings: %ld", kept);
}

// ---- 同時実行 ----
static atomic_int stop_threads;
static atomic_long reads_done, gzts_done, churn_done;

static void *reader_thread(void *arg) {
    (void)arg;
    while (!stop_threads) {
        for (size_t i = 0; i < NPROPS; i++) for (int sc = 0; sc < 3; sc++) {
            const Prop *p = &props[i];
            AudioObjectPropertyAddress a = addr(p->sel, scopes[sc]);
            const void *q = p->sel == 'uidd' || p->sel == 'uidb' ? &uid_qualifier : NULL;
            unsigned char buf[128]; UInt32 used = 0;
            OSStatus e = D->GetPropertyData(drv, p->obj, 0, &a, q ? 8 : 0, q, sizeof buf, &used, buf);
            CHECK(e == 0 && used == (UInt32)p->size[sc], "concurrent get %x", p->sel);
            if (e == 0 && p->kind == STR) check_value(p, sc, buf);
            else if (e == 0 && p->sel != 'goin' && p->sel != 'sact') check_value(p, sc, buf);
            atomic_fetch_add(&reads_done, 1);
        }
    }
    return NULL;
}

static void *clock_thread(void *arg) {
    (void)arg;
    Float64 prev = 0;
    while (!stop_threads) {
        Float64 s; UInt64 h, seed;
        CHECK(D->GetZeroTimeStamp(drv, DEV, 1, &s, &h, &seed) == 0 && s >= prev, "concurrent clock");
        prev = s;
        atomic_fetch_add(&gzts_done, 1);
    }
    return NULL;
}

static void *churn_thread(void *arg) {
    (void)arg;
    UInt32 on = 1, off = 0;
    while (!stop_threads) {
        CHECK(D->StartIO(drv, DEV, 7) == 0, "churn start");
        CHECK(D->StopIO(drv, DEV, 7) == 0, "churn stop");
        set(SIN, 'sact', &off, 4); set(SIN, 'sact', &on, 4);
        D->AddRef(drv); D->Release(drv);
        atomic_fetch_add(&churn_done, 1);
    }
    return NULL;
}

static void test_concurrent(void) {
    // The allocation and timing tests can outlive the previous five-second lease.
    if (mix(0, 0, 1) != 0) {
        session++;
        sequence = 0;
        CHECK(!mix(0, 0, 1), "acquire fresh controller for concurrency test");
    }
    CHECK(D->StartIO(drv, DEV, 1) == 0, "start");
    pthread_t th[4];
    stop_threads = 0;
    pthread_create(&th[0], NULL, reader_thread, NULL);
    pthread_create(&th[1], NULL, reader_thread, NULL);
    pthread_create(&th[2], NULL, clock_thread, NULL);
    pthread_create(&th[3], NULL, churn_thread, NULL);
    UInt32 w[512], r[512];
    long long t = 0, blocks = 0, bad = 0;
    UInt64 begin = mach_absolute_time();
    const double spt = seconds_per_tick();
    while ((mach_absolute_time() - begin) * spt < 5.0) {
        UInt32 n = blocks & 1 ? 512 : 32;
        fill(w, t, n);
        io(WRITE, t, n, w); io(READ, t, n, r);
        if (!matches(r, t, n, 0)) bad++;
        if (blocks % 1024 == 0) CHECK(!mix(0, 0, 1), "renew concurrent controller");
        t += n; blocks++;
    }
    stop_threads = 1;
    for (int i = 0; i < 4; i++) pthread_join(th[i], NULL);
    CHECK(bad == 0, "%lld corrupted blocks under concurrency", bad);
    CHECK(reads_done > 0 && gzts_done > 0 && churn_done > 0, "threads did not run");
    printf("  concurrent 5 s: %lld IO blocks (%lld bad), %ld property reads, %ld clock reads, %ld start/stop+set cycles\n",
           blocks, bad, (long)reads_done, (long)gzts_done, (long)churn_done);
    CHECK(D->StopIO(drv, DEV, 1) == 0 && get_u32(DEV, 'goin') == 0, "stop");
}

// ---- 読み込み ----
static int load(const char *path) {
    CFURLRef url = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)path, (CFIndex)strlen(path), true);
    CFPlugInRef plugin = CFPlugInCreate(NULL, url);
    CFRelease(url);
    if (!plugin) { printf("cannot create CFPlugIn for %s\n", path); return 0; }
    CFArrayRef factories = CFPlugInFindFactoriesForPlugInTypeInPlugIn(kAudioServerPlugInTypeUUID, plugin);
    if (!factories || CFArrayGetCount(factories) != 1) { printf("no factory\n"); return 0; }
    CFUUIDRef factory = CFArrayGetValueAtIndex(factories, 0);
    CHECK(CFPlugInInstanceCreate(NULL, factory, CFUUIDGetConstantUUIDWithBytes(NULL, 1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16)) == NULL, "wrong type");
    void *unknown = CFPlugInInstanceCreate(NULL, factory, kAudioServerPlugInTypeUUID);
    if (!unknown) {
        char exe[2048];
        snprintf(exe, sizeof exe, "%s/Contents/MacOS/Koe", path);
        printf("factory returned NULL (%s)\n", dlopen(exe, RTLD_NOW) ? "dlopen works" : dlerror());
        return 0;
    }
    drv = unknown;
    CFRelease(factories);
    CHECK(D->_reserved == NULL, "reserved");
    void *out = NULL;
    CHECK(D->QueryInterface(drv, CFUUIDGetUUIDBytes(kAudioServerPlugInDriverInterfaceUUID), &out) == 0 && out == drv, "QueryInterface driver");
    CHECK(D->QueryInterface(drv, CFUUIDGetUUIDBytes(IUnknownUUID), &out) == 0 && out == drv, "QueryInterface IUnknown");
    out = (void *)1;
    CHECK(D->QueryInterface(drv, CFUUIDGetUUIDBytes(kAudioServerPlugInTypeUUID), &out) == E_NOINTERFACE && out == NULL, "QueryInterface other");
    // factory の 1 + QueryInterface 2 回。
    CHECK(D->AddRef(drv) == 4, "AddRef");
    CHECK(D->Release(drv) == 3, "Release");
    CHECK(D->Release(drv) == 2, "Release");
    CHECK(D->Release(drv) == 1, "Release");
    AudioServerPlugInHostRef host = &host_iface;
    CHECK(D->Initialize(drv, host) == 0, "Initialize");
    return 1;
}

typedef void (*MonitorProcess)(void *, float *, uint32_t, const uint8_t *, uint32_t);
typedef struct {
    MonitorProcess process;
    void *ctx;
    int first, steady;
} MonitorProbe;

static void *provider_thread(void *arg) {
    MonitorProbe *probe = arg;
    float audio[15] = {0}, params[2] = {0};
    allocations = 0;
    counted_thread = pthread_self();
    probe->process(probe->ctx, audio, 15, (const uint8_t *)params, 8);
    probe->first = atomic_exchange(&allocations, 0);
    for (int i = 0; i < 10000; i++)
        probe->process(probe->ctx, audio, 15, (const uint8_t *)params, 8);
    counted_thread = NULL;
    probe->steady = allocations;
    return NULL;
}

// Compare independently loaded processors against real HAL WriteMix calls.
// This path never opens an audio device or changes the user's controller.
static void test_provider(const char *path) {
    void *lib = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (!lib) { CHECK(0, "dlopen: %s", dlerror()); return; }
    uint32_t (*abi)(void) = dlsym(lib, "audio_monitor_abi");
    void *(*create)(uint32_t,uint32_t,uint32_t) = dlsym(lib, "audio_monitor_create");
    uint32_t (*latency)(void *) = dlsym(lib, "audio_monitor_latency_frames");
    MonitorProcess process = dlsym(lib, "audio_monitor_process");
    void (*destroy)(void *) = dlsym(lib, "audio_monitor_destroy");
    if (!abi || !create || !latency || !process || !destroy) { CHECK(0, "missing monitor export"); return; }
    CHECK(abi() == 1 && !create(44100,1,15) && !create(48000,2,15) &&
          !create(48000,1,0), "monitor ABI and formats");
    void *ctx = create(48000,1,480);
    void *fresh = create(48000,1,480);
    if (!ctx || !fresh) { CHECK(0, "create monitor instances"); return; }
    CHECK(latency(ctx) == 88, "monitor declares actual delay");
    CHECK(!D->StartIO(drv, DEV, 1), "start reference driver");
    float params[2] = {0}, audio[481], reference[481];
    uint8_t unaligned[9];
    long long t = 0;
    malloc_logger = count_alloc;
    allocations = 0;
    for (int i = 0; i < 3000; i++) {
        uint32_t n = i < 2000 ? 15 : 480;
        if (i == 500) params[1] = 1.5;
        if (i == 2500) params[0] = -3;
        if (!(i % 100)) CHECK(!mix(params[0],params[1],1), "settings");
        memcpy(unaligned + 1, params, 8);
        for (uint32_t j = 0; j < n; j++)
            audio[j] = 0.2 * sin(2 * M_PI * 127 * (t+j)/48000.0);
        memcpy(reference, audio, n * sizeof(float));
        audio[n] = 42;
        CHECK(!io(WRITE,t,n,reference), "write driver");
        if (i) counted_thread = pthread_self();
        process(ctx, audio, n, unaligned + 1, 8);
        counted_thread = NULL;
        CHECK(!memcmp(audio,reference,n*sizeof(float)) && audio[n] == 42, "monitor mismatch %d", i);
        if (i < 500) for (uint32_t j = 0; j < n; j++) {
            double expected = t+j < 88 ? 0 : 0.2 * sin(2*M_PI*127*(t+j-88)/48000.0);
            CHECK(fabs(audio[j]-expected) < 1e-5, "neutral delay at %lld", t+j);
        }
        t += n;
    }
    malloc_logger = NULL;
    CHECK(!allocations, "monitor callback allocations: %d", allocations);
    CHECK(!D->StopIO(drv,DEV,1) && !mix(0,0,0), "stop reference driver");
    const float malformed[] = {NAN, INFINITY, 12.1f};
    for (int k = 0; k < 6; k++) {
        uint32_t n = k == 5 ? 481 : 480;
        if (k < 3) params[0] = malformed[k];
        else params[0] = 0;
        for (uint32_t j = 0; j < n; j++) audio[j] = 0.125;
        process(ctx, audio, n, k == 3 ? NULL : (const uint8_t *)params,
                k == 3 ? 0 : k == 4 ? 7 : 8);
        for (uint32_t j = 0; j < n; j++) CHECK(audio[j] == 0, "must silence invalid state");
    }
    for (int i = 0; i < 480; i++) audio[i] = reference[i] = 0.125;
    process(ctx, audio, 480, (const uint8_t *)params, 8);
    process(fresh, reference, 480, (const uint8_t *)params, 8);
    CHECK(!memcmp(audio,reference,480*sizeof(float)), "disabled processor retains samples");
    pthread_t thread;
    MonitorProbe probe = { .process = process, .ctx = fresh };
    malloc_logger = count_alloc;
    int created = pthread_create(&thread, NULL, provider_thread, &probe);
    if (!created) pthread_join(thread, NULL);
    malloc_logger = NULL;
    printf("  monitor allocations: first callback on a new thread %d, next 10000 callbacks %d\n",
           probe.first, probe.steady);
    CHECK(!created && !probe.steady, "steady-state allocations on a new thread");
    destroy(ctx);
    destroy(fresh);
    dlclose(lib);
}

// lldb は開発者権限の確認ダイアログで止まることがあるので、落ちた場所は自分で出す。
static void on_crash(int sig, siginfo_t *info, void *context) {
    (void)context;
    void *frames[32];
    fprintf(stderr, "signal %d at address %p\n", sig, info->si_addr);
    backtrace_symbols_fd(frames, backtrace(frames, 32), 2);
    _exit(139);
}

int main(int argc, char **argv) {
    struct sigaction sa = { 0 };
    sa.sa_sigaction = on_crash;
    sa.sa_flags = SA_SIGINFO;
    sigaction(SIGBUS, &sa, NULL);
    sigaction(SIGSEGV, &sa, NULL);
    sigaction(SIGILL, &sa, NULL);
    sigaction(SIGTRAP, &sa, NULL);
    setvbuf(stdout, NULL, _IOLBF, 0);
    const char *path = argc > 1 ? argv[1] : "build/Koe.driver";
    const char *mode = argc > 2 ? argv[2] : "all";
    uid_qualifier = CFSTR("Koe_UID");
    if (!load(path)) return 2;
    if (!strcmp(mode, "monitor") && argc == 4) { test_provider(argv[3]); }
    else if (!strcmp(mode, "expiry")) {
        CHECK(!mix(1,1,1), "acquire");
        sleep(6);
        CHECK(mix(1,1,1) != 0, "expired renewal denied");
        CHECK(!control(getpid(),1,session+1,1,0,0), "fresh session after expiry");
        CHECK(mix(1,1,0) != 0, "expired release denied");
    }
    else if (!strcmp(mode, "load")) { test_each_property(); }
    else {
        printf("properties (%zu declared, 3 scopes each)\n", NPROPS); test_each_property(); test_unknown(); test_set();
        printf("clock\n"); test_clock();
        printf("io\n"); test_will_do(); test_monitor(); test_conversion(); mix(0, 0, 1);
        test_loopback(15); test_loopback(32); test_loopback(512);
        test_offset_loopback(); test_allocations();
        printf("timing\n");
        CHECK(D->StartIO(drv, DEV, 1) == 0, "start"); bench(WRITE, "WriteMix"); bench(READ, "ReadInput"); CHECK(D->StopIO(drv, DEV, 1) == 0, "stop");
        printf("strings\n"); test_string_leaks();
        printf("concurrency\n"); test_concurrent();
    }
    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
