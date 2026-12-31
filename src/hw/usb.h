// What can be plugged into a Wii by USB: the microphones some of its games came with. Each answers by itself what's asked of it by its control end, and has
// what goes through its other ends; who's there and who waits for whom is the system's (usb.cpp).
#pragma once
#include "../common.h"

struct UsbDevice {
    const u16 vendor, product;
    const u8 kind;               // its class, as lists tell it
    bool silent = false;         // it's there, but it hears nothing
    UsbDevice(u16 v, u16 p, u8 k) : vendor(v), product(p), kind(k) {}
    virtual ~UsbDevice() = default;
    virtual void reset() = 0;    // as when it's plugged in
    virtual s32 control(u8 type, u8 request, u16 value, u16 index, u8 *data, u32 n) = 0;  // the answer's length; below 0, it won't
    virtual s32 bulk(u8 end, u8 *data, u32 n) { (void)end, (void)data, (void)n; return -4; }
    // A thousandth of a second each piece. `sizes` has the room there is for each, one behind another in `data`, and gets what came, with how it went over it
    virtual void stream(u8 end, u8 *sizes, u32 pieces, u8 *data) = 0;
    virtual const u8 *about(u32 &n) const = 0;  // what it says of itself: the device, then its only configuration, whole
protected:
    s32 describe(u16 value, u8 *data, u32 n) const;  // a request of the standard: what it is
};
UsbDevice *new_wii_speak(), *new_usb_microphone();
