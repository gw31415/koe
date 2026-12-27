// Send a CFData property to Koe, without opening an audio stream.
#include <CoreAudio/CoreAudio.h>
#include <CoreFoundation/CoreFoundation.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

int32_t koe_send_mix(uint64_t bits, int32_t enabled) {
    CFStringRef uid = CFSTR("Koe_UID");
    AudioDeviceID device = kAudioObjectUnknown;
    UInt32 size = sizeof device;
    AudioObjectPropertyAddress address = {
        kAudioHardwarePropertyTranslateUIDToDevice, kAudioObjectPropertyScopeGlobal,
        kAudioObjectPropertyElementMain
    };
    if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &address, sizeof uid, &uid,
                                   &size, &device) || device == kAudioObjectUnknown) return -1;
    address.mSelector = 'ac01';
    if (!AudioObjectHasProperty(device, &address)) return -2;
    static uint64_t session, seq;
    if (!session && !enabled) return 0;
    uint32_t op = enabled ? (session ? 2 : 1) : 3;
    if (!session) do { arc4random_buf(&session, sizeof session); } while (!session);
    uint8_t packet[32] = "AC01";
    ++seq;
    memcpy(packet+4,&op,4); memcpy(packet+8,&session,8);
    memcpy(packet+16,&seq,8); memcpy(packet+24,&bits,8);
    CFDataRef data = CFDataCreate(NULL, packet, sizeof packet);
    if (!data) return -1;
    OSStatus result = AudioObjectSetPropertyData(device, &address, 0, NULL, sizeof data, &data);
    CFRelease(data);
    if (result || !enabled) session = 0;
    return result == noErr ? 0 : -1;
}
