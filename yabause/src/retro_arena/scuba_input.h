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
#include <sys/ioctl.h>
#include <unistd.h>

extern "C" {
#include "peripheral.h"
extern void *g_pad1_extern;
}

class ScubaJoypad {
public:
    // 0 = RG DS Default (Y=A, B=B, A=C, L1=X, X=Y, R1=Z, L2=L, R2=R)
    // 1 = Classic Arc   (X=A, Y=B, B=C, L1=X, A=Y, R1=Z, L2=L, R2=R)
    int layout_preset = 0;
    float deadzone = 0.35f;

    // Last button event for live Controller Test view
    int last_code = -1;
    bool last_down = false;

    ~ScubaJoypad() { close(); }

    static const char *button_name(int code) {
        switch (code) {
            case BTN_SOUTH:      return "B";
            case BTN_EAST:       return "A";
            case BTN_NORTH:      return "X";
            case BTN_WEST:       return "Y";
            case BTN_TL:         return "L1";
            case BTN_TR:         return "R1";
            case BTN_TL2:        return "L2";
            case BTN_TR2:        return "R2";
            case BTN_SELECT:     return "SELECT";
            case BTN_START:      return "START";
            case BTN_MODE:       return "F / MODE";
            case BTN_THUMBL:     return "L3";
            case BTN_THUMBR:     return "R3";
            case BTN_DPAD_UP:    return "D-UP";
            case BTN_DPAD_DOWN:  return "D-DOWN";
            case BTN_DPAD_LEFT:  return "D-LEFT";
            case BTN_DPAD_RIGHT: return "D-RIGHT";
            default:             return "OTHER";
        }
    }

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
            struct input_absinfo ax{}, ay{};
            if (ioctl(fd, EVIOCGABS(ABS_X), &ax) == 0 && ax.maximum > ax.minimum) {
                ax_min_ = ax.minimum; ax_max_ = ax.maximum;
            }
            if (ioctl(fd, EVIOCGABS(ABS_Y), &ay) == 0 && ay.maximum > ay.minimum) {
                ay_min_ = ay.minimum; ay_max_ = ay.maximum;
            }
            fd_ = fd;
            if (getenv("SCUBA_STATS")) {
                fprintf(stderr, "[SCUBA_EV] Opened %s (%s) ax=[%d..%d] ay=[%d..%d]\n",
                        dev_path, phys, ax_min_, ax_max_, ay_min_, ay_max_);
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
            if (ev.type == EV_ABS && (ev.code == ABS_X || ev.code == ABS_Y)) {
                PerPad_struct *pad = (PerPad_struct *)g_pad1_extern;
                if (ev.code == ABS_X) {
                    float cx = 0.5f * (ax_min_ + ax_max_);
                    float half = 0.5f * (ax_max_ - ax_min_);
                    float nx = (half > 1.0f) ? ((float)ev.value - cx) / half : 0.0f;
                    bool want_l = (nx < -deadzone);
                    bool want_r = (nx >  deadzone);
                    if (want_l != stick_l_) {
                        stick_l_ = want_l;
                        if (menu_open) { if (want_l && menu_key_out) *menu_key_out = BTN_DPAD_LEFT; }
                        else if (pad) { (stick_l_ || dpad_l_) ? PerPadLeftPressed(pad) : PerPadLeftReleased(pad); }
                    }
                    if (want_r != stick_r_) {
                        stick_r_ = want_r;
                        if (menu_open) { if (want_r && menu_key_out) *menu_key_out = BTN_DPAD_RIGHT; }
                        else if (pad) { (stick_r_ || dpad_r_) ? PerPadRightPressed(pad) : PerPadRightReleased(pad); }
                    }
                } else {
                    float cy = 0.5f * (ay_min_ + ay_max_);
                    float half = 0.5f * (ay_max_ - ay_min_);
                    float ny = (half > 1.0f) ? ((float)ev.value - cy) / half : 0.0f;
                    bool want_u = (ny < -deadzone);
                    bool want_d = (ny >  deadzone);
                    if (want_u != stick_u_) {
                        stick_u_ = want_u;
                        if (menu_open) { if (want_u && menu_key_out) *menu_key_out = BTN_DPAD_UP; }
                        else if (pad) { (stick_u_ || dpad_u_) ? PerPadUpPressed(pad) : PerPadUpReleased(pad); }
                    }
                    if (want_d != stick_d_) {
                        stick_d_ = want_d;
                        if (menu_open) { if (want_d && menu_key_out) *menu_key_out = BTN_DPAD_DOWN; }
                        else if (pad) { (stick_d_ || dpad_d_) ? PerPadDownPressed(pad) : PerPadDownReleased(pad); }
                    }
                }
                continue;
            }
            if (ev.type != EV_KEY || ev.value == 2) continue;
            bool down = (ev.value == 1);
            last_code = (int)ev.code;
            last_down = down;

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

            PerPad_struct *pad = (PerPad_struct *)g_pad1_extern;
            if (!pad) continue;
            if (layout_preset == 1) {
                switch (ev.code) {
                    case BTN_NORTH:      down ? PerPadAPressed(pad) : PerPadAReleased(pad); break; // X
                    case BTN_WEST:       down ? PerPadBPressed(pad) : PerPadBReleased(pad); break; // Y
                    case BTN_SOUTH:      down ? PerPadCPressed(pad) : PerPadCReleased(pad); break; // B
                    case BTN_TL:         down ? PerPadXPressed(pad) : PerPadXReleased(pad); break; // L1
                    case BTN_EAST:       down ? PerPadYPressed(pad) : PerPadYReleased(pad); break; // A
                    case BTN_TR:         down ? PerPadZPressed(pad) : PerPadZReleased(pad); break; // R1
                    case BTN_TL2:        down ? PerPadLTriggerPressed(pad) : PerPadLTriggerReleased(pad); break;
                    case BTN_TR2:        down ? PerPadRTriggerPressed(pad) : PerPadRTriggerReleased(pad); break;
                    case BTN_START:      down ? PerPadStartPressed(pad) : PerPadStartReleased(pad); break;
                    case BTN_DPAD_UP:    dpad_u_ = down; (dpad_u_ || stick_u_) ? PerPadUpPressed(pad) : PerPadUpReleased(pad); break;
                    case BTN_DPAD_DOWN:  dpad_d_ = down; (dpad_d_ || stick_d_) ? PerPadDownPressed(pad) : PerPadDownReleased(pad); break;
                    case BTN_DPAD_LEFT:  dpad_l_ = down; (dpad_l_ || stick_l_) ? PerPadLeftPressed(pad) : PerPadLeftReleased(pad); break;
                    case BTN_DPAD_RIGHT: dpad_r_ = down; (dpad_r_ || stick_r_) ? PerPadRightPressed(pad) : PerPadRightReleased(pad); break;
                    default: break;
                }
            } else {
                // Default Saturn mapping on RG DS:
                // Y=A, B=B, A=C, L1=X, X=Y, R1=Z, L2=L, R2=R, Start=Start, D-pad
                switch (ev.code) {
                    case BTN_WEST:       down ? PerPadAPressed(pad) : PerPadAReleased(pad); break; // Y
                    case BTN_SOUTH:      down ? PerPadBPressed(pad) : PerPadBReleased(pad); break; // B
                    case BTN_EAST:       down ? PerPadCPressed(pad) : PerPadCReleased(pad); break; // A
                    case BTN_TL:         down ? PerPadXPressed(pad) : PerPadXReleased(pad); break; // L1
                    case BTN_NORTH:      down ? PerPadYPressed(pad) : PerPadYReleased(pad); break; // X
                    case BTN_TR:         down ? PerPadZPressed(pad) : PerPadZReleased(pad); break; // R1
                    case BTN_TL2:        down ? PerPadLTriggerPressed(pad) : PerPadLTriggerReleased(pad); break;
                    case BTN_TR2:        down ? PerPadRTriggerPressed(pad) : PerPadRTriggerReleased(pad); break;
                    case BTN_START:      down ? PerPadStartPressed(pad) : PerPadStartReleased(pad); break;
                    case BTN_DPAD_UP:    dpad_u_ = down; (dpad_u_ || stick_u_) ? PerPadUpPressed(pad) : PerPadUpReleased(pad); break;
                    case BTN_DPAD_DOWN:  dpad_d_ = down; (dpad_d_ || stick_d_) ? PerPadDownPressed(pad) : PerPadDownReleased(pad); break;
                    case BTN_DPAD_LEFT:  dpad_l_ = down; (dpad_l_ || stick_l_) ? PerPadLeftPressed(pad) : PerPadLeftReleased(pad); break;
                    case BTN_DPAD_RIGHT: dpad_r_ = down; (dpad_r_ || stick_r_) ? PerPadRightPressed(pad) : PerPadRightReleased(pad); break;
                    default: break;
                }
            }
        }
        return actions;
    }

    bool active() const { return fd_ >= 0; }

private:
    int fd_ = -1;
    bool select_held_ = false;
    int ax_min_ = -32768, ax_max_ = 32767;
    int ay_min_ = -32768, ay_max_ = 32767;
    bool dpad_u_ = false, dpad_d_ = false, dpad_l_ = false, dpad_r_ = false;
    bool stick_u_ = false, stick_d_ = false, stick_l_ = false, stick_r_ = false;
};
