// Send a CFData property to Koe, without opening an audio stream.
#include <CoreAudio/CoreAudio.h>
#include <CoreFoundation/CoreFoundation.h>
#include <stdint.h>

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
    address.mSelector = 'kmix';
    if (!AudioObjectHasProperty(device, &address)) return -2;
    CFDataRef data = CFDataCreate(NULL, (const UInt8 *)&bits, enabled ? sizeof bits : 0);
    if (!data) return -1;
    OSStatus result = AudioObjectSetPropertyData(device, &address, 0, NULL, sizeof data, &data);
    CFRelease(data);
    return result == noErr ? 0 : -1;
}
