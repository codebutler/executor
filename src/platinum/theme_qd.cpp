#include <base/common.h>
#include <QuickDraw.h>
#include <CQuickDraw.h>
#include <MemoryMgr.h>

#include <rsys/appearance_mgr.h>
#include <quickdraw/cquick.h>

#include "theme_data.h"

using namespace Executor;

PlatinumPortGuard::PlatinumPortGuard()
{
    GrafPtr p = qdGlobals().thePort;
    has_color_ = p && CGrafPort_p(p);
    GetForeColor(&fg_);
    GetBackColor(&bk_);
    GetPenState(&pen_);
    if(p)
    {
        font_ = PORT_TX_FONT(p);
        size_ = PORT_TX_SIZE(p);
        face_ = PORT_TX_FACE(p);
        mode_ = PORT_TX_MODE(p);
    }
    else
    {
        font_ = 0;
        size_ = 12;
        face_ = 0;
        mode_ = srcOr;
    }
}

PlatinumPortGuard::~PlatinumPortGuard()
{
    RGBForeColor(&fg_);
    RGBBackColor(&bk_);
    SetPenState(&pen_);
    GrafPtr p = qdGlobals().thePort;
    if(p)
    {
        TextFont(font_);
        TextSize(size_);
        TextFace(face_);
        TextMode(mode_);
    }
}

bool Executor::platinum_is_color_port(void)
{
    GrafPtr p = qdGlobals().thePort;
    if(!p)
        return true;
    if(CGrafPort_p(p))
    {
        PixMapHandle pm = CPORT_PIXMAP((CGrafPtr)p);
        if(pm && *pm)
            return PIXMAP_PIXEL_SIZE(pm) >= 4;
        return true;
    }
    /* Classic B&W GrafPort: check MainDevice depth (rootless 32bpp uses
     * 32-bit screens even when a legacy app calls NewWindow/OpenPort). */
    GDHandle gd = LM(MainDevice);
    if(gd && *gd && GD_PMAP(gd) && *GD_PMAP(gd))
        return PIXMAP_PIXEL_SIZE(GD_PMAP(gd)) >= 4;
    return false;
}

void Executor::platinum_rgb(uint8_t r, uint8_t g, uint8_t b, RGBColor *out)
{
    out->red = (unsigned short)((r << 8) | r);
    out->green = (unsigned short)((g << 8) | g);
    out->blue = (unsigned short)((b << 8) | b);
}

static uint8_t luma8(uint8_t r, uint8_t g, uint8_t b)
{
    return (uint8_t)((r * 77 + g * 150 + b * 29) >> 8);
}

void Executor::platinum_fore(uint8_t r, uint8_t g, uint8_t b)
{
    if(!platinum_is_color_port())
    {
        /* 1-bit degradation: dark shades → black, bright shades → white. */
        ForeColor(luma8(r, g, b) < 0xA0 ? blackColor : whiteColor);
        return;
    }
    RGBColor c;
    platinum_rgb(r, g, b, &c);
    RGBForeColor(&c);
}

void Executor::platinum_back(uint8_t r, uint8_t g, uint8_t b)
{
    if(!platinum_is_color_port())
    {
        BackColor(luma8(r, g, b) < 0x80 ? blackColor : whiteColor);
        return;
    }
    RGBColor c;
    platinum_rgb(r, g, b, &c);
    RGBBackColor(&c);
}

void Executor::platinum_pixel(INTEGER x, INTEGER y, uint8_t r8, uint8_t g8,
                              uint8_t b8)
{
    Rect px;
    SetRect(&px, x, y, x + 1, y + 1);
    platinum_paint_rect(&px, r8, g8, b8);
}

void Executor::platinum_paint_rect(const Rect *r, uint8_t r8, uint8_t g8,
                                   uint8_t b8)
{
    platinum_fore(r8, g8, b8);
    PaintRect(r);
}

void Executor::platinum_frame_rect(const Rect *r, uint8_t r8, uint8_t g8,
                                   uint8_t b8)
{
    PenNormal();
    platinum_fore(r8, g8, b8);
    FrameRect(r);
}

void Executor::platinum_hline(INTEGER y, INTEGER x1, INTEGER x2, uint8_t r8,
                              uint8_t g8, uint8_t b8)
{
    PenNormal();
    platinum_fore(r8, g8, b8);
    MoveTo(x1, y);
    LineTo(x2, y);
}

void Executor::platinum_vline(INTEGER x, INTEGER y1, INTEGER y2, uint8_t r8,
                              uint8_t g8, uint8_t b8)
{
    PenNormal();
    platinum_fore(r8, g8, b8);
    MoveTo(x, y1);
    LineTo(x, y2);
}

void Executor::platinum_blit_4bpp(INTEGER dst_h, INTEGER dst_v,
                                  const uint8_t *nibbles, INTEGER width,
                                  INTEGER height, INTEGER row_bytes,
                                  const RGBColor *clut, int skip_above)
{
    const bool color = platinum_is_color_port();
    for(INTEGER row = 0; row < height; ++row)
    {
        const uint8_t *rowp = nibbles + row * row_bytes;
        for(INTEGER col = 0; col < width; ++col)
        {
            uint8_t byte = rowp[col >> 1];
            uint8_t nibble = (col & 1) ? (byte & 0x0F) : ((byte >> 4) & 0x0F);
            if(nibble > skip_above)
                continue;
            RGBColor c = clut[nibble];
            if(color)
                RGBForeColor(&c);
            else
            {
                uint8_t r8 = (uint8_t)(c.red >> 8);
                uint8_t g8 = (uint8_t)(c.green >> 8);
                uint8_t b8 = (uint8_t)(c.blue >> 8);
                ForeColor(luma8(r8, g8, b8) < 0xA0 ? blackColor : whiteColor);
            }
            Rect px;
            SetRect(&px, dst_h + col, dst_v + row, dst_h + col + 1,
                    dst_v + row + 1);
            PaintRect(&px);
        }
    }
}

void Executor::platinum_blit_4bpp_masked(INTEGER dst_h, INTEGER dst_v,
                                         const uint8_t *nibbles,
                                         const uint8_t *mask, INTEGER width,
                                         INTEGER height, INTEGER row_bytes_4bpp,
                                         INTEGER row_bytes_mask,
                                         const RGBColor *clut, int skip_above)
{
    const bool color = platinum_is_color_port();
    for(INTEGER row = 0; row < height; ++row)
    {
        const uint8_t *rowp = nibbles + row * row_bytes_4bpp;
        const uint8_t *maskp = mask ? (mask + row * row_bytes_mask) : nullptr;
        for(INTEGER col = 0; col < width; ++col)
        {
            if(maskp)
            {
                uint8_t mbyte = maskp[col >> 3];
                if(!((mbyte >> (7 - (col & 7))) & 1))
                    continue;
            }
            uint8_t byte = rowp[col >> 1];
            uint8_t nibble = (col & 1) ? (byte & 0x0F) : ((byte >> 4) & 0x0F);
            if(nibble > skip_above)
                continue;
            RGBColor c = clut[nibble];
            if(color)
                RGBForeColor(&c);
            else
            {
                uint8_t r8 = (uint8_t)(c.red >> 8);
                uint8_t g8 = (uint8_t)(c.green >> 8);
                uint8_t b8 = (uint8_t)(c.blue >> 8);
                ForeColor(luma8(r8, g8, b8) < 0xA0 ? blackColor : whiteColor);
            }
            Rect px;
            SetRect(&px, dst_h + col, dst_v + row, dst_h + col + 1,
                    dst_v + row + 1);
            PaintRect(&px);
        }
    }
}

void Executor::platinum_blit_1bpp(INTEGER dst_h, INTEGER dst_v,
                                  const uint8_t *bits, INTEGER width,
                                  INTEGER height, INTEGER row_bytes,
                                  uint8_t r8, uint8_t g8, uint8_t b8)
{
    platinum_fore(r8, g8, b8);
    for(INTEGER row = 0; row < height; ++row)
    {
        const uint8_t *rowp = bits + row * row_bytes;
        for(INTEGER col = 0; col < width; ++col)
        {
            if((rowp[col >> 3] >> (7 - (col & 7))) & 1)
            {
                Rect px;
                SetRect(&px, dst_h + col, dst_v + row, dst_h + col + 1,
                        dst_v + row + 1);
                PaintRect(&px);
            }
        }
    }
}

void Executor::platinum_menu_bar_color(RGBColor *bar_color)
{
    platinum_rgb(platinum::kMenuBar[0], platinum::kMenuBar[1],
                 platinum::kMenuBar[2], bar_color);
}

void Executor::platinum_menu_hilite_color(RGBColor *c)
{
    uint8_t r, g, b;
    platinum::highlight_rgb(3, &r, &g, &b);
    platinum_rgb(r, g, b, c);
}
