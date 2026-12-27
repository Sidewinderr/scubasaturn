// SPDX-License-Identifier: GPL-2.0-or-later
// ScubaSaturn: lightweight CPU RGBA8888 drawing helpers + cached anti-aliased TTF font.
// Supports UTF-8 decoding with ASCII + Latin-1 + Latin Extended-A glyph caching,
// and a crisp fallback box for unsupported codepoints (e.g. CJK).
// Uses stb_truetype.h bundled in yabause/src/nanovg/ with Inter-Medium.ttf on BananaOS.
#pragma once

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

#define STBTT_STATIC
#ifndef STB_TRUETYPE_IMPLEMENTATION
#define STB_TRUETYPE_IMPLEMENTATION
#endif
#include "../nanovg/stb_truetype.h"

namespace scuba {

static inline uint32_t RGBA(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {
    return (uint32_t)r | ((uint32_t)g << 8) | ((uint32_t)b << 16) | ((uint32_t)a << 24);
}

static inline uint32_t BlendRGBA(uint32_t dst, uint32_t src, uint8_t alpha) {
    if (alpha == 0) return dst;
    if (alpha == 255) return src | 0xFF000000u;
    uint32_t dr = dst & 0xFFu, dg = (dst >> 8) & 0xFFu, db = (dst >> 16) & 0xFFu;
    uint32_t sr = src & 0xFFu, sg = (src >> 8) & 0xFFu, sb = (src >> 16) & 0xFFu;
    uint32_t a = alpha, ia = 255u - a;
    uint32_t r = (sr * a + dr * ia + 127u) / 255u;
    uint32_t g = (sg * a + dg * ia + 127u) / 255u;
    uint32_t b = (sb * a + db * ia + 127u) / 255u;
    return RGBA((uint8_t)r, (uint8_t)g, (uint8_t)b, 255);
}

static inline uint32_t Utf8Next(const char **p) {
    const unsigned char *s = (const unsigned char *)*p;
    if (!s || !*s) return 0;
    uint32_t c = s[0];
    if (c < 0x80) { *p += 1; return c; }
    if ((c & 0xE0) == 0xC0 && s[1]) {
        *p += 2;
        return ((c & 0x1F) << 6) | (s[1] & 0x3F);
    }
    if ((c & 0xF0) == 0xE0 && s[1] && s[2]) {
        *p += 3;
        return ((c & 0x0F) << 12) | ((s[1] & 0x3F) << 6) | (s[2] & 0x3F);
    }
    if ((c & 0xF8) == 0xF0 && s[1] && s[2] && s[3]) {
        *p += 4;
        return ((c & 0x07) << 18) | ((s[1] & 0x3F) << 12) | ((s[2] & 0x3F) << 6) | (s[3] & 0x3F);
    }
    *p += 1;
    return 0xFFFD;
}

struct ThemeColors {
    uint32_t bg, card, cardAlt, border, ink, dim, accent, accentInk, warn, ok, badgeBg;
};

static inline ThemeColors GetTheme(bool light) {
    if (light) {
        return {
            RGBA(238, 234, 224), RGBA(255, 252, 246), RGBA(246, 242, 234), RGBA(196, 190, 178),
            RGBA(28, 26, 36),    RGBA(104, 98, 108),  RGBA(206, 134, 0),   RGBA(255, 255, 255),
            RGBA(202, 58, 58),   RGBA(42, 148, 86),   RGBA(224, 218, 204),
        };
    }
    return {
        RGBA(18, 18, 24),    RGBA(31, 31, 41),    RGBA(40, 40, 52),    RGBA(68, 64, 80),
        RGBA(244, 240, 231), RGBA(152, 148, 164), RGBA(245, 184, 40),  RGBA(20, 20, 26),
        RGBA(238, 82, 85),   RGBA(76, 194, 120),  RGBA(46, 44, 58),
    };
}

static inline bool DetectLightTheme() {
    const char *env = getenv("SCUBA_THEME");
    if (env) {
        if (strcmp(env, "light") == 0) return true;
        if (strcmp(env, "dark") == 0) return false;
    }
    FILE *f = fopen("/data/banana/settings.conf", "r");
    if (!f) return false;
    char line[256];
    bool light = false;
    while (fgets(line, sizeof(line), f)) {
        if (strstr(line, "theme=light") || strstr(line, "theme = light")) light = true;
    }
    fclose(f);
    return light;
}

class TtfFont {
public:
    static TtfFont &instance() {
        static TtfFont s;
        return s;
    }

    bool loaded() {
        if (!tried_) init();
        return ok_;
    }

    int text_width(const char *s, int px_size) {
        if (!s || !*s) return 0;
        if (!loaded()) return (int)strlen(s) * (px_size * 3 / 5);
        SizeCache &sc = get_size(px_size);
        int w = 0;
        const char *p = s;
        while (uint32_t cp = Utf8Next(&p)) {
            w += get_glyph(sc, cp).advance;
        }
        return w;
    }

    void draw_left(uint32_t *buf, int bw, int bh, int x, int cy, const char *s, int px_size, uint32_t col, int max_w = 0) {
        if (!buf || !s || !*s || !loaded()) return;
        SizeCache &sc = get_size(px_size);
        int baseline = cy + (sc.ascent + sc.descent) / 2;
        int pen_x = x;
        int limit_x = (max_w > 0) ? (x + max_w) : bw;
        const char *p = s;
        while (uint32_t cp = Utf8Next(&p)) {
            const Glyph &g = get_glyph(sc, cp);
            if (max_w > 0 && pen_x + g.advance > limit_x) break;
            if (g.missing) {
                // Draw a crisp hollow placeholder box for unsupported glyphs (e.g. CJK)
                int bx = pen_x + 1;
                int bh_box = std::max(6, (px_size * 7) / 10);
                int bw_box = std::max(5, g.advance - 3);
                int by = baseline - bh_box;
                for (int i = 0; i < bw_box; ++i) {
                    if (bx + i >= 0 && bx + i < bw) {
                        if (by >= 0 && by < bh) buf[by * bw + bx + i] = col;
                        if (by + bh_box - 1 >= 0 && by + bh_box - 1 < bh) buf[(by + bh_box - 1) * bw + bx + i] = col;
                    }
                }
                for (int j = 0; j < bh_box; ++j) {
                    if (by + j >= 0 && by + j < bh) {
                        if (bx >= 0 && bx < bw) buf[(by + j) * bw + bx] = col;
                        if (bx + bw_box - 1 >= 0 && bx + bw_box - 1 < bw) buf[(by + j) * bw + bx + bw_box - 1] = col;
                    }
                }
            } else if (g.w > 0 && g.h > 0 && !g.alpha.empty()) {
                int gx0 = pen_x + g.xoff;
                int gy0 = baseline + g.yoff;
                for (int gy = 0; gy < g.h; ++gy) {
                    int dy = gy0 + gy;
                    if (dy < 0 || dy >= bh) continue;
                    uint32_t *row = buf + dy * bw;
                    const uint8_t *arow = g.alpha.data() + gy * g.w;
                    for (int gx = 0; gx < g.w; ++gx) {
                        int dx = gx0 + gx;
                        if (dx < 0 || dx >= bw || (max_w > 0 && dx >= limit_x)) continue;
                        uint8_t a = arow[gx];
                        if (a) row[dx] = BlendRGBA(row[dx], col, a);
                    }
                }
            }
            pen_x += g.advance;
        }
    }

    void draw_centered(uint32_t *buf, int bw, int bh, int cx, int cy, const char *s, int px_size, uint32_t col, int max_w = 0) {
        int tw = text_width(s, px_size);
        if (max_w > 0 && tw > max_w) tw = max_w;
        draw_left(buf, bw, bh, cx - tw / 2, cy, s, px_size, col, max_w);
    }

    void draw_right(uint32_t *buf, int bw, int bh, int rx, int cy, const char *s, int px_size, uint32_t col) {
        int tw = text_width(s, px_size);
        draw_left(buf, bw, bh, rx - tw, cy, s, px_size, col, 0);
    }

private:
    struct Glyph {
        int w = 0, h = 0, xoff = 0, yoff = 0, advance = 0;
        bool missing = false;
        std::vector<uint8_t> alpha;
    };
    struct SizeCache {
        int px_size = 16;
        float scale = 1.0f;
        int ascent = 0, descent = 0;
        std::unordered_map<uint32_t, Glyph> glyphs;
    };

    bool tried_ = false;
    bool ok_ = false;
    std::vector<unsigned char> ttf_data_;
    stbtt_fontinfo info_{};
    std::map<int, SizeCache> caches_;

    void init() {
        tried_ = true;
        const char *paths[] = {
            "/usr/share/banana/banana/fonts/Inter-Medium.ttf",
            "/usr/share/banana/banana/fonts/Inter-Regular.ttf",
            "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
            nullptr
        };
        FILE *f = nullptr;
        for (int i = 0; paths[i]; ++i) {
            f = fopen(paths[i], "rb");
            if (f) break;
        }
        if (!f) return;
        fseek(f, 0, SEEK_END);
        long sz = ftell(f);
        fseek(f, 0, SEEK_SET);
        if (sz <= 0 || sz > 8 * 1024 * 1024) { fclose(f); return; }
        ttf_data_.resize((size_t)sz);
        if (fread(ttf_data_.data(), 1, (size_t)sz, f) != (size_t)sz) {
            fclose(f);
            ttf_data_.clear();
            return;
        }
        fclose(f);
        if (!stbtt_InitFont(&info_, ttf_data_.data(), 0)) {
            ttf_data_.clear();
            return;
        }
        ok_ = true;
    }

    Glyph &get_glyph(SizeCache &sc, uint32_t cp) {
        auto it = sc.glyphs.find(cp);
        if (it != sc.glyphs.end()) return it->second;
        Glyph g;
        int glyph_idx = stbtt_FindGlyphIndex(&info_, (int)cp);
        if (glyph_idx == 0 && cp != ' ') {
            // Unsupported codepoint (e.g. CJK/Japanese): crisp box fallback
            g.missing = true;
            g.advance = std::max(8, (sc.px_size * 5) / 8);
            auto res = sc.glyphs.emplace(cp, std::move(g));
            return res.first->second;
        }
        int adv = 0, lsb = 0;
        stbtt_GetGlyphHMetrics(&info_, glyph_idx, &adv, &lsb);
        g.advance = (int)roundf(adv * sc.scale);
        int w = 0, h = 0, xoff = 0, yoff = 0;
        unsigned char *bmp = stbtt_GetGlyphBitmap(&info_, 0, sc.scale, glyph_idx, &w, &h, &xoff, &yoff);
        if (bmp && w > 0 && h > 0) {
            g.w = w; g.h = h; g.xoff = xoff; g.yoff = yoff;
            g.alpha.assign(bmp, bmp + (size_t)w * (size_t)h);
        }
        if (bmp) stbtt_FreeBitmap(bmp, nullptr);
        auto res = sc.glyphs.emplace(cp, std::move(g));
        return res.first->second;
    }

    SizeCache &get_size(int px_size) {
        auto it = caches_.find(px_size);
        if (it != caches_.end()) return it->second;
        SizeCache sc;
        sc.px_size = px_size;
        sc.scale = stbtt_ScaleForPixelHeight(&info_, (float)px_size);
        int a = 0, d = 0, lg = 0;
        stbtt_GetFontVMetrics(&info_, &a, &d, &lg);
        sc.ascent = (int)roundf(a * sc.scale);
        sc.descent = (int)roundf(d * sc.scale);
        // Pre-warm ASCII + common punctuation
        for (uint32_t ch = 32; ch < 127; ++ch) get_glyph(sc, ch);
        auto res = caches_.emplace(px_size, std::move(sc));
        return res.first->second;
    }
};

static inline void FillRect(uint32_t *buf, int bw, int bh, int x, int y, int w, int h, uint32_t c) {
    int x0 = std::max(0, x), y0 = std::max(0, y);
    int x1 = std::min(bw, x + w), y1 = std::min(bh, y + h);
    for (int j = y0; j < y1; ++j) {
        std::fill_n(buf + j * bw + x0, x1 - x0, c);
    }
}

static inline void FillRoundRect(uint32_t *buf, int bw, int bh, int x, int y, int w, int h, int r, uint32_t c) {
    if (w <= 0 || h <= 0) return;
    r = std::max(0, std::min(r, std::min(w, h) / 2));
    if (r == 0) { FillRect(buf, bw, bh, x, y, w, h, c); return; }
    int x0 = std::max(0, x), y0 = std::max(0, y);
    int x1 = std::min(bw, x + w), y1 = std::min(bh, y + h);
    float rf = (float)r;
    for (int j = y0; j < y1; ++j) {
        float py = (float)j + 0.5f;
        float dy = 0.0f;
        if (py < y + rf) dy = (y + rf) - py;
        else if (py > y + h - rf) dy = py - (y + h - rf);
        uint32_t *row = buf + j * bw;
        if (dy == 0.0f) {
            std::fill_n(row + x0, x1 - x0, c);
            continue;
        }
        for (int i = x0; i < x1; ++i) {
            float px = (float)i + 0.5f;
            float dx = 0.0f;
            if (px < x + rf) dx = (x + rf) - px;
            else if (px > x + w - rf) dx = px - (x + w - rf);
            if (dx == 0.0f) {
                row[i] = c;
            } else {
                float dist = sqrtf(dx * dx + dy * dy);
                if (dist <= rf - 0.5f) row[i] = c;
                else if (dist < rf + 0.5f) {
                    uint8_t a = (uint8_t)std::max(0, std::min(255, (int)((rf + 0.5f - dist) * 255.0f)));
                    row[i] = BlendRGBA(row[i], c, a);
                }
            }
        }
    }
}

static inline void DrawCard(uint32_t *buf, int bw, int bh, int x, int y, int w, int h, int r, uint32_t border, uint32_t fill, int bw_px = 2) {
    FillRoundRect(buf, bw, bh, x, y, w, h, r, border);
    FillRoundRect(buf, bw, bh, x + bw_px, y + bw_px, w - bw_px * 2, h - bw_px * 2, std::max(0, r - bw_px), fill);
}

} // namespace scuba
