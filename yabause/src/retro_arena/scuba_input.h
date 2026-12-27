// SPDX-License-Identifier: GPL-2.0-or-later
// ScubaSaturn: read-only evdev input helper for Anbernic RG DS (BananaOS).
// NEVER calls EVIOCGRAB on rocknix-singleadc-joypad (bananad shares it).
#pragma once

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/input.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

extern "C" {
#include "peripheral.h"
extern void *g_pad1_extern;
}

class ScubaJoypad {
public:
    ~ScubaJoypad() { close(); }

    void open_device() {
        if (fd_ >= 0) return;
        for (int i = 0; i < 32; ++i) {
            char phys_path[128], phys[128] = {}, dev_path[64];
            snprintf(phys_path, sizeof(phys_path), "/sys/class/input/event%d/device/phys", i);
            FILE *f = fopen(phys_path, "r");
            if (!f) continue;
            if (!fgets(phys, sizeof(phys), f)) { fclose(f); continue; }
            fclose(f);
            if (!strstr(phys, "rocknix-singleadc-joypad")) continue;
            snprintf(dev_path, sizeof(dev_path), "/dev/input/event%d", i);
            int fd = ::open(dev_path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
            if (fd < 0) continue;
            fd_ = fd;
            if (getenv("SCUBA_STATS")) {
                fprintf(stderr, "[SCUBA_EV] Opened %s (%s)\n", dev_path, phys);
                fflush(stderr);
            }
            return;
        }
    }

    void close() {
        if (fd_ >= 0) {
            ::close(fd_);
            fd_ = -1;
        }
    }

    // Returns bitmask: 1 = toggle menu, 2 = quit, 4 = brightness+, 8 = brightness-, 16 = cycle fastfwd
    int poll(bool log_events, bool menu_open = false, int *menu_key_out = nullptr) {
        if (fd_ < 0) open_device();
        if (fd_ < 0) return 0;

        int actions = 0;
        if (menu_key_out) *menu_key_out = -1;
        struct input_event ev;
        while (true) {
            ssize_t n = ::read(fd_, &ev, sizeof(ev));
            if (n != (ssize_t)sizeof(ev)) {
                if (n < 0 && errno == EINTR) continue;
                if (n == 0 || (n < 0 && errno != EAGAIN)) close();
                break;
            }
            if (ev.type != EV_KEY || ev.value == 2) continue;
            bool down = (ev.value == 1);
            if (log_events) {
                fprintf(stderr, "[SCUBA_EVKEY] code=%u down=%d\n", ev.code, down ? 1 : 0);
                fflush(stderr);
            }

            if (ev.code == BTN_SELECT) {
                select_held_ = down;
                continue;
            }
            if (down && ev.code == BTN_MODE) {
                actions |= select_held_ ? 2 : 1;
                continue;
            }
            if (down && select_held_ && ev.code == BTN_START) {
                actions |= 2;
                continue;
            }
            if (down && select_held_ && ev.code == BTN_DPAD_UP) {
                actions |= 4;
                continue;
            }
            if (down && select_held_ && ev.code == BTN_DPAD_DOWN) {
                actions |= 8;
                continue;
            }
            if (down && select_held_ && ev.code == BTN_TR2) {
                actions |= 16; // Select + R2: cycle fast forward
                continue;
            }

            if (menu_open) {
                if (down && menu_key_out) *menu_key_out = (int)ev.code;
                continue;
            }

            // Default Saturn mapping on RG DS:
            // Y=A, B=B, A=C, L1=X, X=Y, R1=Z, L2=L, R2=R, Start=Start, D-pad
            PerPad_struct *pad = (PerPad_struct *)g_pad1_extern;
            if (!pad) continue;
            switch (ev.code) {
                case BTN_WEST:       down ? PerPadAPressed(pad) : PerPadAReleased(pad); break; // Y
                case BTN_SOUTH:      down ? PerPadBPressed(pad) : PerPadBReleased(pad); break; // B
                case BTN_EAST:       down ? PerPadCPressed(pad) : PerPadCReleased(pad); break; // A
                case BTN_TL:         down ? PerPadXPressed(pad) : PerPadXReleased(pad); break; // L1
                case BTN_NORTH:      down ? PerPadYPressed(pad) : PerPadYReleased(pad); break; // X
                case BTN_TR:         down ? PerPadZPressed(pad) : PerPadZReleased(pad); break; // R1
                case BTN_TL2:        down ? PerPadLTriggerPressed(pad) : PerPadLTriggerReleased(pad); break; // L2
                case BTN_TR2:        down ? PerPadRTriggerPressed(pad) : PerPadRTriggerReleased(pad); break; // R2
                case BTN_START:      down ? PerPadStartPressed(pad) : PerPadStartReleased(pad); break;
                case BTN_DPAD_UP:    down ? PerPadUpPressed(pad) : PerPadUpReleased(pad); break;
                case BTN_DPAD_DOWN:  down ? PerPadDownPressed(pad) : PerPadDownReleased(pad); break;
                case BTN_DPAD_LEFT:  down ? PerPadLeftPressed(pad) : PerPadLeftReleased(pad); break;
                case BTN_DPAD_RIGHT: down ? PerPadRightPressed(pad) : PerPadRightReleased(pad); break;
                default: break;
            }
        }
        return actions;
    }

    bool active() const { return fd_ >= 0; }

private:
    int fd_ = -1;
    bool select_held_ = false;
};
