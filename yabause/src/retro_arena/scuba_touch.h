// SPDX-License-Identifier: GPL-2.0-or-later
// ScubaSaturn: read-only evdev multitouch reader for the RG DS top panel
// (Goodix GT9xx on fe5c0000.i2c). Used when SCUBA_SWAP=1 puts the dashboard on
// the top panel, because SDL_evdev.c only maps the bottom panel (fe5e0000.i2c).
// Gracefully inactive on RG DS Plus (no top touchscreen).
#pragma once

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/input.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

class ScubaTopTouch {
public:
    ~ScubaTopTouch() { close(); }

    void open_device() {
        if (tried_) return;
        tried_ = true;
        const char *bus = getenv("BANANA_TOP_TOUCH");
        if (!bus || !*bus) bus = "fe5c0000";

        for (int i = 0; i < 32; ++i) {
            char sys_path[128], real_buf[PATH_MAX], dev_path[64];
            snprintf(sys_path, sizeof(sys_path), "/sys/class/input/event%d/device", i);
            if (!realpath(sys_path, real_buf)) continue;
            if (!strstr(real_buf, bus)) continue;

            snprintf(dev_path, sizeof(dev_path), "/dev/input/event%d", i);
            int fd = ::open(dev_path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
            if (fd < 0) continue;

            struct input_absinfo ax{}, ay{};
            if (ioctl(fd, EVIOCGABS(ABS_MT_POSITION_X), &ax) == 0 && ax.maximum > ax.minimum) {
                min_x_ = ax.minimum; max_x_ = ax.maximum;
            } else if (ioctl(fd, EVIOCGABS(ABS_X), &ax) == 0 && ax.maximum > ax.minimum) {
                min_x_ = ax.minimum; max_x_ = ax.maximum;
            }
            if (ioctl(fd, EVIOCGABS(ABS_MT_POSITION_Y), &ay) == 0 && ay.maximum > ay.minimum) {
                min_y_ = ay.minimum; max_y_ = ay.maximum;
            } else if (ioctl(fd, EVIOCGABS(ABS_Y), &ay) == 0 && ay.maximum > ay.minimum) {
                min_y_ = ay.minimum; max_y_ = ay.maximum;
            }

            fd_ = fd;
            if (getenv("SCUBA_STATS")) {
                fprintf(stderr, "[SCUBA_TOP_TOUCH] Opened %s (%s) x=[%d..%d] y=[%d..%d]\n",
                        dev_path, real_buf, min_x_, max_x_, min_y_, max_y_);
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

    struct Event {
        bool valid;
        bool down;
        int x;
        int y;
    };

    // Polls up to one logical touch event per call (maps to 640x480).
    Event poll() {
        Event out{false, down_, x_, y_};
        if (fd_ < 0) return out;
        bool changed = false;
        struct input_event ev;
        while (true) {
            ssize_t n = ::read(fd_, &ev, sizeof(ev));
            if (n != (ssize_t)sizeof(ev)) {
                if (n < 0 && errno == EINTR) continue;
                if (n == 0 || (n < 0 && errno != EAGAIN)) close();
                break;
            }
            if (ev.type == EV_ABS) {
                if (ev.code == ABS_MT_POSITION_X || ev.code == ABS_X) {
                    int span = max_x_ - min_x_;
                    if (span > 0) x_ = ((ev.value - min_x_) * 640) / span;
                    if (x_ < 0) x_ = 0; if (x_ > 639) x_ = 639;
                    changed = true;
                } else if (ev.code == ABS_MT_POSITION_Y || ev.code == ABS_Y) {
                    int span = max_y_ - min_y_;
                    if (span > 0) y_ = ((ev.value - min_y_) * 480) / span;
                    if (y_ < 0) y_ = 0; if (y_ > 479) y_ = 479;
                    changed = true;
                } else if (ev.code == ABS_MT_TRACKING_ID) {
                    down_ = (ev.value >= 0);
                    changed = true;
                }
            } else if (ev.type == EV_KEY && ev.code == BTN_TOUCH) {
                down_ = (ev.value != 0);
                changed = true;
            } else if (ev.type == EV_SYN && ev.code == SYN_REPORT && changed) {
                out = {true, down_, x_, y_};
                break;
            }
        }
        return out;
    }

    bool active() const { return fd_ >= 0; }

private:
    int fd_ = -1;
    bool tried_ = false;
    bool down_ = false;
    int x_ = 320, y_ = 240;
    int min_x_ = 0, max_x_ = 640;
    int min_y_ = 0, max_y_ = 480;
};
