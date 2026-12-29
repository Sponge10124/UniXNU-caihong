#pragma once

// Read IOHIDEventDriver's published registry only, without retaining any
// service or element pointers across timer callbacks. A nonzero mask means
// registry properties exist, not that CoreMotion subscribed.
template <typename Driver>
static unsigned opdMotionStatus015(Driver *d, unsigned motion) {
    if (!d || motion < 1 || motion > 4) return 0;
    const char *key = motion==1 ? "Accel" : motion==2 ? "DeviceOrientation" :
                      motion==3 ? "Gyro" : "Compass";
    return 1u | (d->getProperty(key) ? 2u : 0u) |
           (d->getProperty("DeviceUsagePairs") ? 4u : 0u) |
           (d->getProperty("Built-In") ? 8u : 0u) |
           (d->getProperty("Transport") ? 16u : 0u) |
           (d->getProperty("ReportInterval") ? 32u : 0u) |
           (d->getProperty("LocationID") ? 64u : 0u) |
           (d->getProperty("SensorProperties") ? 128u : 0u);
}
