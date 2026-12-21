/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* theme.h - colour palettes for the viewer's light and dark themes. */
#ifndef MDPRETTY_THEME_H
#define MDPRETTY_THEME_H

#include <stdint.h>

typedef struct {
    int dark;
    uint32_t bg_top, bg_bottom;
    uint32_t glow1, glow2;
    uint32_t card, card_border;
    uint32_t ink, ink_soft, muted, faint;
    uint32_t accent, accent_bright, accent_soft;
    uint32_t border, hairline;
    uint32_t code_panel, code_header, code_text, code_muted, code_border;
    uint32_t inline_code_bg, inline_code_fg;
    uint32_t quote_bg, quote_text;
    uint32_t table_head, table_alt;
    uint32_t shadow;
    uint32_t button_bg, button_hover, button_border;
    uint32_t chip_bg, chip_border;
    uint32_t scroll_track, scroll_thumb, scroll_thumb_hover;
    uint32_t scrim;
    uint32_t selection;
    uint32_t toast_bg, toast_ink;
} Theme;

static const Theme THEME_LIGHT = {
    .dark = 0,
    .bg_top = 0xF7F3EC, .bg_bottom = 0xEDE7DD,
    .glow1 = 0xF2C9B4, .glow2 = 0xD9E2E0,
    .card = 0xFFFDF9, .card_border = 0xEBE4D8,
    .ink = 0x24201C, .ink_soft = 0x3B3630, .muted = 0x675E53, .faint = 0xA69D90,
    .accent = 0xC7522B, .accent_bright = 0xE0683C, .accent_soft = 0xF8E6DC,
    .border = 0xE7DFD2, .hairline = 0xDCD3C5,
    .code_panel = 0x1B1F28, .code_header = 0x151920, .code_text = 0xDCE3EE,
    .code_muted = 0x7C8799, .code_border = 0x2B323F,
    .inline_code_bg = 0xF1E8DD, .inline_code_fg = 0xB34523,
    .quote_bg = 0xFAF3EB, .quote_text = 0x4E473E,
    .table_head = 0xF6F0E7, .table_alt = 0xFBF8F2,
    .shadow = 0x3B2C1C,
    .button_bg = 0xFFFDF9, .button_hover = 0xF3EDE3, .button_border = 0xDDD4C6,
    .chip_bg = 0xEFE9DF, .chip_border = 0xE2DACD,
    .scroll_track = 0x000000, .scroll_thumb = 0x9C9284, .scroll_thumb_hover = 0x7C7367,
    .scrim = 0x1C1610,
    .selection = 0xF3D6C7,
    .toast_bg = 0x23201C, .toast_ink = 0xFFF9F1
};

static const Theme THEME_DARK = {
    .dark = 1,
    .bg_top = 0x10131A, .bg_bottom = 0x0B0D12,
    .glow1 = 0x3B281F, .glow2 = 0x1A2B3A,
    .card = 0x161A22, .card_border = 0x262C37,
    .ink = 0xEAEEF5, .ink_soft = 0xD0D7E2, .muted = 0x8D96A6, .faint = 0x5F6979,
    .accent = 0xFF8A5B, .accent_bright = 0xFFA37D, .accent_soft = 0x35241D,
    .border = 0x2A313D, .hairline = 0x2E3542,
    .code_panel = 0x0E1117, .code_header = 0x0A0D12, .code_text = 0xDCE3EE,
    .code_muted = 0x7C8799, .code_border = 0x242B36,
    .inline_code_bg = 0x2D2220, .inline_code_fg = 0xFFA886,
    .quote_bg = 0x1A1F28, .quote_text = 0xB7C0CE,
    .table_head = 0x1C212B, .table_alt = 0x191E27,
    .shadow = 0x000000,
    .button_bg = 0x1C212A, .button_hover = 0x262C37, .button_border = 0x303744,
    .chip_bg = 0x1B2029, .chip_border = 0x2D3441,
    .scroll_track = 0xFFFFFF, .scroll_thumb = 0x697384, .scroll_thumb_hover = 0x8C96A8,
    .scrim = 0x030508,
    .selection = 0x4B2E24,
    .toast_bg = 0xF0EAE1, .toast_ink = 0x1E1A16
};

#endif /* MDPRETTY_THEME_H */
