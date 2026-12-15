#pragma once
// TEST ONLY. LovyanGFX 1.2.21's own drawing algorithms, ported line for line (LGFXBase.cpp: writeFastVLine :166, drawFastHLine
// :178, writeFastHLine :186, drawCircle :230, fillCircle and its helper :302, drawLine :513, fillTriangle :600), over any sink with
// fillPre / writeFastHLine / writeFastVLine / writeFillRect, SetColor and a clip (cl, ct, cr, cb). The port is PR #787's, which
// compared it with the real library's pixels on the board. The drawing calls take BandCanvas's parameter types (int32_t), so a
// float argument converts at the same place as on the device. No copy of this is in the firmware.
#include <stdint.h>

#include <algorithm>
#include <cstdlib>

namespace lgfxraster {

template <typename Sink>
struct Raster : Sink {
    using Sink::fillPre;
    using Sink::writeFastHLine;
    using Sink::writeFastVLine;
    using Sink::writeFillRect;

    template <typename T>
    void drawLine(int32_t x0_, int32_t y0_, int32_t x1, int32_t y1, const T& color) { this->SetColor(color); Line(x0_, y0_, x1, y1); }
    template <typename T>
    void fillTriangle(int32_t xa, int32_t ya, int32_t xb, int32_t yb, int32_t xc, int32_t yc, const T& color)
    {
        this->SetColor(color);
        Triangle(xa, ya, xb, yb, xc, yc);
    }
    template <typename T>
    void fillCircle(int32_t x, int32_t y, int32_t r, const T& color)
    {
        this->SetColor(color);
        writeFastHLine(x - r, y, (r << 1) + 1);
        CircleHelper(x, y, r, 3, 0);
    }
    template <typename T>
    void drawCircle(int32_t x, int32_t y, int32_t r, const T& color)
    {
        this->SetColor(color);
        Circle(x, y, r);
    }
    template <typename T>
    void drawFastHLine(int32_t x, int32_t y, int32_t w, const T& color) { this->SetColor(color); HLine(x, y, w); }
    void HLine(int32_t x, int32_t y, int32_t w) { if (w < 0) { x += w + 1; w = -w; } writeFastHLine(x, y, w); }   // :178

    // ---- LovyanGFX's algorithms, line for line, reading the sink's clip (the mask's is off) ----
    void Line(int32_t xa, int32_t ya, int32_t xb, int32_t yb)
    {
        const bool steep = std::abs(yb - ya) > std::abs(xb - xa);
        int32_t xstart = this->cl, ystart = this->ct, xend = this->cr, yend = this->cb;
        if (steep) { std::swap(xstart, ystart); std::swap(xend, yend); std::swap(xa, ya); std::swap(xb, yb); }
        if (xa > xb) { std::swap(xa, xb); std::swap(ya, yb); }
        if (xa > xend || xb < xstart) return;
        xend = std::min(xb, xend);
        int32_t dy = std::abs(yb - ya), ystep = (yb > ya) ? 1 : -1, dx = xb - xa, err = dx >> 1;
        while (xa < xstart || ya < ystart || ya > yend) {
            err -= dy;
            if (err < 0) { err += dx; ya += ystep; }
            if (++xa > xend) return;
        }
        int32_t xs = xa, dlen = 0;
        if (ystep < 0) std::swap(ystart, yend);
        yend += ystep;
        if (steep) {
            do {
                ++dlen;
                if ((err -= dy) < 0) { fillPre(ya, xs, 1, dlen); err += dx; xs = xa + 1; dlen = 0; ya += ystep; if (ya == yend) break; }
            } while (++xa <= xend);
            if (dlen) fillPre(ya, xs, 1, dlen);
        } else {
            do {
                ++dlen;
                if ((err -= dy) < 0) { fillPre(xs, ya, dlen, 1); err += dx; xs = xa + 1; dlen = 0; ya += ystep; if (ya == yend) break; }
            } while (++xa <= xend);
            if (dlen) fillPre(xs, ya, dlen, 1);
        }
    }
    void Triangle(int32_t xa, int32_t ya, int32_t xb, int32_t yb, int32_t xc, int32_t yc)
    {
        int32_t a, b;
        if (ya > yb) { std::swap(ya, yb); std::swap(xa, xb); }
        if (yb > yc) { std::swap(yc, yb); std::swap(xc, xb); }
        if (ya > yb) { std::swap(ya, yb); std::swap(xa, xb); }
        if (ya == yc) {
            a = b = xa;
            if (xb < a) a = xb; else if (xb > b) b = xb;
            if (xc < a) a = xc; else if (xc > b) b = xc;
            HLine(a, ya, b - a + 1);
            return;
        }
        if ((xb - xa) * (yc - ya) == (xc - xa) * (yb - ya)) { Line(xa, ya, xc, yc); return; }
        int32_t dy1 = yb - ya, dy2 = yc - ya;
        const bool change = ((xb - xa) * dy2 > (xc - xa) * dy1);
        int32_t dx1 = std::abs(xb - xa), dx2 = std::abs(xc - xa);
        int32_t xstep1 = xb < xa ? -1 : 1, xstep2 = xc < xa ? -1 : 1;
        a = b = xa;
        if (change) { std::swap(dx1, dx2); std::swap(dy1, dy2); std::swap(xstep1, xstep2); }
        int32_t err1 = (std::max(dx1, dy1) >> 1) + (xstep1 < 0 ? std::min(dx1, dy1) : dx1);
        int32_t err2 = (std::max(dx2, dy2) >> 1) + (xstep2 > 0 ? std::min(dx2, dy2) : dx2);
        if (ya != yb) {
            do {
                err1 -= dx1;
                while (err1 < 0) { err1 += dy1; a += xstep1; }
                err2 -= dx2;
                while (err2 < 0) { err2 += dy2; b += xstep2; }
                writeFastHLine(a, ya, b - a + 1);
            } while (++ya < yb);
        }
        if (change) {
            b = xb; xstep2 = xc < xb ? -1 : 1; dx2 = std::abs(xc - xb); dy2 = yc - yb;
            err2 = (std::max(dx2, dy2) >> 1) + (xstep2 > 0 ? std::min(dx2, dy2) : dx2);
        } else {
            a = xb; dx1 = std::abs(xc - xb); dy1 = yc - yb; xstep1 = xc < xb ? -1 : 1;
            err1 = (std::max(dx1, dy1) >> 1) + (xstep1 < 0 ? std::min(dx1, dy1) : dx1);
        }
        do {
            err1 -= dx1;
            while (err1 < 0) { err1 += dy1; if ((a += xstep1) == xc) break; }
            err2 -= dx2;
            while (err2 < 0) { err2 += dy2; if ((b += xstep2) == xc) break; }
            writeFastHLine(a, ya, b - a + 1);
        } while (++ya <= yc);
    }
    void CircleHelper(int32_t x, int32_t y, int32_t r, unsigned corners, int32_t delta)
    {
        if (r <= 0) return;
        ++delta;
        int32_t f = 1 - r, ddF_y = -(r << 1), ddF_x = 1, i = 0;
        do {
            int32_t len = 0;
            while (f < 0) { f += (ddF_x += 2); ++len; }
            i += len;
            f += (ddF_y += 2);
            if (corners & 0x1) {
                if (len) writeFillRect(x - r, y + i - len + 1, (r << 1) + delta, len);
                writeFastHLine(x - i, y + r, (i << 1) + delta);
            }
            if (corners & 0x2) {
                writeFastHLine(x - i, y - r, (i << 1) + delta);
                if (len) writeFillRect(x - r, y - i, (r << 1) + delta, len);
            }
        } while (i < --r);
    }
    void Circle(int32_t x, int32_t y, int32_t r)
    {
        if (r <= 0) { writeFastHLine(x, y, 1); return; }
        int32_t f = 1 - r, ddF_y = -(r << 1), ddF_x = 1, i = 0, j = -1;
        do {
            while (f < 0) { ++i; f += (ddF_x += 2); }
            f += (ddF_y += 2);
            writeFastHLine(x - i, y + r, i - j); writeFastHLine(x - i, y - r, i - j);
            writeFastHLine(x + j + 1, y - r, i - j); writeFastHLine(x + j + 1, y + r, i - j);
            writeFastVLine(x + r, y + j + 1, i - j); writeFastVLine(x + r, y - i, i - j);
            writeFastVLine(x - r, y - i, i - j); writeFastVLine(x - r, y + j + 1, i - j);
            j = i;
        } while (i < --r);
    }
};

}  // namespace lgfxraster
