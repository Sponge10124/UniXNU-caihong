#pragma once

// 22G100 VirtualAudio reads ProductIDOverride before consulting the global
// product ID. Supply the J720 routing table for AID 2022 only in this host.
// The sole preference we own is in a versioned, driver-private suite.
// Never set the VirtualAudio domain, change a user value or force a reload.
static int opdAttachAudioProfile(void) {
    CFStringRef app = CFSTR("com.apple.audio.virtualaudio");
    CFStringRef suite = CFSTR("org.unixnu.sheng.audio.opd2404.j720.22G100");
    CFStringRef key = CFSTR("ProductIDOverride");
    CFPropertyListRef existing = CFPreferencesCopyAppValue(key, app);
    if (existing) {
        CFRelease(existing);
        return 0;
    }
    const int profile = 107;
    CFNumberRef number = CFNumberCreate(NULL, kCFNumberIntType, &profile);
    if (!number) return -1;
    CFPropertyListRef old = CFPreferencesCopyValue(key, suite, kCFPreferencesCurrentUser,
                                                  kCFPreferencesAnyHost);
    if (!old || !CFEqual(old, number))
        CFPreferencesSetValue(key, number, suite, kCFPreferencesCurrentUser, kCFPreferencesAnyHost);
    if (old) CFRelease(old);
    CFRelease(number);
    CFPreferencesAddSuitePreferencesToApp(app, suite);
    Boolean valid = false;
    CFIndex effective = CFPreferencesGetAppIntegerValue(key, app, &valid);
    if (valid && effective == profile) return 1;
    CFPreferencesRemoveSuitePreferencesFromApp(app, suite);
    return -2;
}

static void opdAudioProfileOnce(void) {
    const int result = opdAttachAudioProfile();
    os_log(OS_LOG_DEFAULT, "opd-audio-profile: j720=%{public}d", result);
}
