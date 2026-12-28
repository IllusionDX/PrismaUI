#pragma once

#include "prismaui/core/types.h"

namespace prismaui {

/// Semantic UI theme tokens (zero global state — pass or store per app / VST instance).
struct Theme {
    // Surfaces
    Color bg_canvas   = rgb(0x0E0E11); // deepest viewport / canvas backdrop
    Color bg_surface  = rgb(0x141418); // window / app root
    Color bg_panel    = rgb(0x1B1B20); // sidebars, docks, inspectors
    Color bg_elevated = rgb(0x232329); // cards, toolbars, popups
    Color bg_control  = rgb(0x282830); // buttons, inputs, list items
    Color bg_hover    = rgb(0x32323C); // hovered control fill
    Color bg_active   = rgb(0x3B3B47); // pressed / active control fill

    // Borders & dividers
    Color border        = rgb(0x34343E);
    Color border_subtle = rgb(0x26262E);
    Color border_strong = rgb(0x4A4A58);

    // Accents & semantic states
    Color accent        = rgb(0x3B82F6);
    Color accent_hover  = rgb(0x5294FF);
    Color accent_border = rgb(0x6BA4FF);
    Color danger        = rgb(0xE5484D);
    Color success       = rgb(0x30A46C);
    Color warning       = rgb(0xF5A524);

    // Typography
    Color text          = rgb(0xEDEDEF);
    Color text_muted    = rgb(0x9898A6);
    Color text_on_accent= rgb(0xFFFFFF);

    static constexpr Theme dark() { return Theme{}; }

    static constexpr Theme light() {
        Theme t{};
        t.bg_canvas      = rgb(0xE8E8EC);
        t.bg_surface     = rgb(0xF3F3F6);
        t.bg_panel       = rgb(0xFAFAFC);
        t.bg_elevated    = rgb(0xFFFFFF);
        t.bg_control     = rgb(0xECECF0);
        t.bg_hover       = rgb(0xE2E2E8);
        t.bg_active      = rgb(0xD4D4DC);
        t.border         = rgb(0xCFCFD8);
        t.border_subtle  = rgb(0xE2E2E8);
        t.border_strong  = rgb(0xA8A8B4);
        t.accent         = rgb(0x2563EB);
        t.accent_hover   = rgb(0x1D4ED8);
        t.accent_border  = rgb(0x3B82F6);
        t.danger         = rgb(0xDC2626);
        t.success        = rgb(0x16A34A);
        t.warning        = rgb(0xD97706);
        t.text           = rgb(0x18181B);
        t.text_muted     = rgb(0x646473);
        t.text_on_accent = rgb(0xFFFFFF);
        return t;
    }
};

} // namespace prismaui
