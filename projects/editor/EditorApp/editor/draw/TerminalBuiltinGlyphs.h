#pragma once

#include <cstdint>
#include <elements/support/canvas.hpp>
#include <elements/support/rect.hpp>

namespace editor_app::terminal_builtin_glyphs
{
    // Subset of Windows Terminal BuiltinGlyphs logic:
    // - Box drawing + block elements: U+2500..U+259F
    // - Powerline: U+E0B0..U+E0BF
    //
    // The drawing is done directly onto `cycfi::elements::canvas` using vector primitives.
    bool IsBuiltinGlyph(char32_t codepoint) noexcept;

    // Draws the builtin glyph clipped to `cellRect` using `baseColor`.
    // The caller is expected to set background already.
    // `lastRightBoundary`: [in/out] On input, the right boundary (DIP) of the previous
    //   builtin-glyph drawing; 0.0f if this is the first. The function clamps
    //   the left edge to avoid overlapping with it. On output, set to the
    //   right boundary of this drawing (`cellRect.right`).
    void DrawBuiltinGlyph(cycfi::elements::canvas& canvas,
                          cycfi::elements::rect const& cellRect,
                          char32_t codepoint,
                          cycfi::elements::color const& baseColor);
}
