// SPDX-License-Identifier: BSD-2-Clause-Patent
// Missing private event types for the Darwin 24 IOHIDFamily headers. Only
// included in the 22G100 board event driver, never in user space.
#ifndef _IOKIT_HID_IOHIDEVENTTYPES_H
#define _IOKIT_HID_IOHIDEVENTTYPES_H
#include <stdint.h>
typedef uint32_t IOHIDEventType, IOHIDEventField;
typedef enum {
    kIOHIDEventTimestampTypeAbsolute, kIOHIDEventTimestampTypeContinuous, kIOHIDEventTimestampTypeDefault
} IOHIDEventTimestampType;
typedef uint32_t IOHIDMotionType, IOHIDMotionPath, IOHIDDigitizerTransducerType;
typedef uint32_t IOHIDPowerType, IOHIDPowerSubType, IOHIDBiometricEventType;
typedef uint32_t IOHIDGenericGestureType, IOHIDUnicodeEncodingType, IOHIDProximityDetectionMask;
typedef uint16_t IOHIDEventPhaseBits;
typedef double IOHIDDouble;
enum : uint32_t {
    kIOHIDEventFieldIsBuiltIn = 4,
    kIOHIDEventTypeNULL = 0, kIOHIDEventTypeDigitizer = 11,
    kIOHIDEventFieldDigitizerX = 0xb0000, kIOHIDEventFieldDigitizerY = 0xb0001,
    kIOHIDEventFieldDigitizerButtonMask = 0xb0003,
    kIOHIDEventFieldDigitizerType = 0xb0004, kIOHIDEventFieldDigitizerIndex = 0xb0005,
    kIOHIDEventFieldDigitizerIdentity = 0xb0006, kIOHIDEventFieldDigitizerEventMask = 0xb0007,
    kIOHIDEventFieldDigitizerRange = 0xb0008, kIOHIDEventFieldDigitizerTouch = 0xb0009,
    kIOHIDEventFieldDigitizerPressure = 0xb000a,
    kIOHIDEventFieldDigitizerCollection = 0xb0016,
    kIOHIDEventFieldDigitizerChildEventMask = 0xb0018,
    kIOHIDEventFieldDigitizerIsDisplayIntegrated = 0xb0019,
    kIOHIDEventFieldDigitizerDidUpdateMask = 0xb001d,
    kIOHIDDigitizerTransducerTypeFinger = 2, kIOHIDDigitizerTransducerTypeHand = 3,
    kIOHIDDigitizerEventTouch = 1u << 1, kIOHIDDigitizerEventPosition = 1u << 2,
    kIOHIDDigitizerEventRange = 1u,
    kIOHIDDigitizerEventCancel = 1u << 7, kIOHIDDigitizerEventFromEdgeTip = 1u << 11
};
#endif
