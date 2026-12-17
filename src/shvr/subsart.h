// Imagem da legenda (#40), no estilo da do coc-vr: texto do jogo desenhado pelo GDI numa caixa escura
// semitransparente, centrada numa imagem transparente. Saida em RGBA pre-multiplicado.
#pragma once
#include <windows.h>
#include <vector>

namespace subsart {
constexpr int kW = 1024, kH = 512;
constexpr int kPad = 24, kBoxAlpha = 170;  // margem da caixa (px) e opacidade do fundo (0..255)

// false = falha do GDI.
inline bool Render(const wchar_t* text, std::vector<unsigned char>& out) {
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = kW;
    bi.bmiHeader.biHeight = -kH;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    const HDC dc = CreateCompatibleDC(nullptr);
    const HBITMAP bm = dc ? CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0) : nullptr;
    if (!bm) {
        if (dc) DeleteDC(dc);
        return false;
    }
    const HGDIOBJ oldBm = SelectObject(dc, bm);
    SetBkMode(dc, TRANSPARENT);
    const int wrap = kW - 4 * kPad;
    HFONT font = nullptr;
    HGDIOBJ oldFont = nullptr;
    RECT rt{};
    for (int px = 44;; px -= 4) {  // fala longa: diminui ate caber
        font = CreateFontW(-px, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0,
                           L"Segoe UI");
        oldFont = SelectObject(dc, font);
        rt = {0, 0, wrap, 0};
        DrawTextW(dc, text, -1, &rt, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
        if (rt.bottom + 2 * kPad <= kH || px <= 24) break;
        SelectObject(dc, oldFont);
        DeleteObject(font);
    }
    int w = rt.right + 2 * kPad, h = rt.bottom + 2 * kPad;
    if (w > kW) w = kW;
    if (h > kH) h = kH;
    const int bx = (kW - w) / 2, by = (kH - h) / 2;
    SetTextColor(dc, RGB(255, 255, 255));  // cobertura do texto (fundo preto)
    RECT r = {bx + kPad, by + kPad, bx + w - kPad, by + h - kPad};
    DrawTextW(dc, text, -1, &r, DT_CENTER | DT_WORDBREAK | DT_NOPREFIX);
    GdiFlush();
    out.assign(static_cast<size_t>(kW) * kH * 4, 0);
    for (int y = by; y < by + h; ++y)
        for (int x = bx; x < bx + w; ++x) {
            const unsigned char* s = static_cast<const unsigned char*>(bits) + (static_cast<size_t>(y) * kW + x) * 4;
            const int cov = s[1];
            unsigned char* o = out.data() + (static_cast<size_t>(y) * kW + x) * 4;
            o[0] = o[1] = o[2] = static_cast<unsigned char>(cov);  // branco pre-multiplicado sobre o preto
            o[3] = static_cast<unsigned char>(kBoxAlpha + (255 - kBoxAlpha) * cov / 255);
        }
    SelectObject(dc, oldFont);
    DeleteObject(font);
    SelectObject(dc, oldBm);
    DeleteObject(bm);
    DeleteDC(dc);
    return true;
}
}  // namespace subsart
