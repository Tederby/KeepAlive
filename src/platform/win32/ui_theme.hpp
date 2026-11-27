#pragma once

#include "platform/win32/win32_raii.hpp"

#include <windows.h>

#include <algorithm>
#include <string>

namespace keepalive::platform::win32 {

struct UiPalette {
    bool dark = true;

    COLORREF chassis_bg = RGB(0x14, 0x15, 0x17);
    COLORREF module_bg = RGB(0x1B, 0x1C, 0x20);
    COLORREF well_bg = RGB(0x10, 0x11, 0x13);
    COLORREF control_bg = RGB(0x22, 0x24, 0x29);
    COLORREF control_hover_bg = RGB(0x2A, 0x2D, 0x33);
    COLORREF control_press_bg = RGB(0x18, 0x19, 0x1D);
    COLORREF list_sel_bg = RGB(0x26, 0x28, 0x2F);

    COLORREF ink_primary = RGB(0xEA, 0xEA, 0xE6);
    COLORREF ink_secondary = RGB(0x8E, 0x90, 0x94);
    COLORREF ink_dim = RGB(0x5B, 0x5E, 0x64);

    COLORREF border_outer = RGB(0x32, 0x35, 0x3C);
    COLORREF border_dashed = RGB(0x3D, 0x40, 0x48);
    COLORREF border_strong = RGB(0x52, 0x56, 0x60);
    COLORREF hatch_line = RGB(0x25, 0x27, 0x2C);

    COLORREF accent_orange = RGB(0xFF, 0x4F, 0x00); // Safety Orange
    COLORREF accent_green = RGB(0x00, 0xE6, 0x76);  // LED Indicator Green
    COLORREF accent_amber = RGB(0xEA, 0xB3, 0x08);  // Hi-Vis Amber
    COLORREF accent_steel = RGB(0x6B, 0x6E, 0x75);  // Inactive LED Steel
};

inline UiPalette MakeUtilitarianPalette(bool dark_mode) {
    UiPalette p{};
    p.dark = dark_mode;
    if (dark_mode) {
        return p;
    }

    // Light Mode: Anodized Aluminum / Raw Concrete chassis
    p.chassis_bg = RGB(0xE5, 0xE5, 0xE0);
    p.module_bg = RGB(0xF0, 0xEF, 0xEA);
    p.well_bg = RGB(0xDC, 0xDC, 0xD6);
    p.control_bg = RGB(0xE8, 0xE7, 0xE2);
    p.control_hover_bg = RGB(0xDF, 0xDE, 0xD8);
    p.control_press_bg = RGB(0xD2, 0xD1, 0xCB);
    p.list_sel_bg = RGB(0xD2, 0xD2, 0xCC);

    p.ink_primary = RGB(0x11, 0x12, 0x14);
    p.ink_secondary = RGB(0x5F, 0x61, 0x66);
    p.ink_dim = RGB(0x8E, 0x90, 0x94);

    p.border_outer = RGB(0xB4, 0xB4, 0xAE);
    p.border_dashed = RGB(0x9A, 0x9B, 0x9E);
    p.border_strong = RGB(0x6E, 0x70, 0x75);
    p.hatch_line = RGB(0xC9, 0xC9, 0xC3);

    p.accent_orange = RGB(0xFF, 0x4F, 0x00);
    p.accent_green = RGB(0x00, 0xB8, 0x5C); // Slightly deeper for crisp legibility on aluminum
    p.accent_amber = RGB(0xCA, 0x8A, 0x04);
    p.accent_steel = RGB(0x8E, 0x90, 0x94);
    return p;
}

inline void FillSolidRect(HDC hdc, const RECT& rc, COLORREF color) {
    UniqueBrush brush(CreateSolidBrush(color));
    FillRect(hdc, &rc, brush.Get());
}

inline void DrawBorderRect(HDC hdc, const RECT& rc, COLORREF color) {
    UniquePen pen(CreatePen(PS_SOLID, 1, color));
    HGDIOBJ old_pen = SelectObject(hdc, pen.Get());
    HGDIOBJ old_brush = SelectObject(hdc, GetStockObject(NULL_BRUSH));
    Rectangle(hdc, rc.left, rc.top, rc.right, rc.bottom);
    SelectObject(hdc, old_brush);
    SelectObject(hdc, old_pen);
}

inline void DrawDashedHLine(HDC hdc, int x1, int x2, int y, COLORREF color, int dash_px = 3, int gap_px = 3) {
    UniqueBrush brush(CreateSolidBrush(color));
    for (int x = x1; x < x2; x += dash_px + gap_px) {
        RECT seg{x, y, std::min(x + dash_px, x2), y + 1};
        FillRect(hdc, &seg, brush.Get());
    }
}

inline void DrawCornerBrackets(HDC hdc, const RECT& rc, int arm_px, COLORREF color) {
    UniquePen pen(CreatePen(PS_SOLID, 1, color));
    HGDIOBJ old_pen = SelectObject(hdc, pen.Get());

    const int l = rc.left;
    const int t = rc.top;
    const int r = rc.right - 1;
    const int b = rc.bottom - 1;

    // Top-left
    MoveToEx(hdc, l, t + arm_px, nullptr);
    LineTo(hdc, l, t);
    LineTo(hdc, l + arm_px + 1, t);

    // Top-right
    MoveToEx(hdc, r - arm_px, t, nullptr);
    LineTo(hdc, r, t);
    LineTo(hdc, r, t + arm_px + 1);

    // Bottom-left
    MoveToEx(hdc, l, b - arm_px, nullptr);
    LineTo(hdc, l, b);
    LineTo(hdc, l + arm_px + 1, b);

    // Bottom-right
    MoveToEx(hdc, r - arm_px, b, nullptr);
    LineTo(hdc, r, b);
    LineTo(hdc, r, b - arm_px - 1);

    SelectObject(hdc, old_pen);
}

inline void DrawRegistrationCrosshair(HDC hdc, int cx, int cy, int half_px, COLORREF color) {
    UniquePen pen(CreatePen(PS_SOLID, 1, color));
    HGDIOBJ old_pen = SelectObject(hdc, pen.Get());
    MoveToEx(hdc, cx - half_px, cy, nullptr);
    LineTo(hdc, cx + half_px + 1, cy);
    MoveToEx(hdc, cx, cy - half_px, nullptr);
    LineTo(hdc, cx, cy + half_px + 1);
    SelectObject(hdc, old_pen);
}

inline void DrawLedDot(HDC hdc, int cx, int cy, int radius_px, COLORREF fill_color, COLORREF rim_color) {
    UniquePen pen(CreatePen(PS_SOLID, 1, rim_color));
    UniqueBrush brush(CreateSolidBrush(fill_color));
    HGDIOBJ old_pen = SelectObject(hdc, pen.Get());
    HGDIOBJ old_brush = SelectObject(hdc, brush.Get());
    Ellipse(hdc, cx - radius_px, cy - radius_px, cx + radius_px + 1, cy + radius_px + 1);
    SelectObject(hdc, old_brush);
    SelectObject(hdc, old_pen);
}

inline void FillDiagonalHatch(HDC hdc, const RECT& rc, COLORREF bg_color, COLORREF line_color, int step_px = 6) {
    FillSolidRect(hdc, rc, bg_color);
    const int saved = SaveDC(hdc);
    IntersectClipRect(hdc, rc.left, rc.top, rc.right, rc.bottom);
    UniquePen pen(CreatePen(PS_SOLID, 1, line_color));
    HGDIOBJ old_pen = SelectObject(hdc, pen.Get());
    const int h = rc.bottom - rc.top;
    for (int x = rc.left - h; x < rc.right; x += step_px) {
        MoveToEx(hdc, x, rc.bottom, nullptr);
        LineTo(hdc, x + h, rc.top);
    }
    SelectObject(hdc, old_pen);
    RestoreDC(hdc, saved);
}

} // namespace keepalive::platform::win32
