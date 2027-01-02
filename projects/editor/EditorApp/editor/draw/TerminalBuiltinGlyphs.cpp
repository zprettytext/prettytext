#include "stdafx.h"
#include "TerminalBuiltinGlyphs.h"
#include "elements/lib/host/windows/D2DCanvas.h"
#include "PrettyUtils/ui/directx/DirectDeviceFactory.h"

#include <algorithm>
#include <cmath>
#include <wrl.h>

using cycfi::elements::canvas;
using cycfi::elements::color;
using cycfi::elements::point;
using cycfi::elements::rect;
using cycfi::elements::rgba;

namespace editor_app::terminal_builtin_glyphs
{
    using u32 = uint32_t;

    // ---- Copied/ported from Windows Terminal `BuiltinGlyphs.cpp` ----
    // Instruction encoding and tables are kept identical.

    union Instruction
    {
        struct
        {
            u32 shape : 4; // Shape enum
            u32 begX : 5; // Pos enum
            u32 begY : 5; // Pos enum
            u32 endX : 5; // Pos enum
            u32 endY : 5; // Pos enum
        };
        u32 value = 0;
    };
    static_assert(sizeof(Instruction) == sizeof(u32));

    static constexpr u32 InstructionsPerGlyph = 4;

    enum Shape : u32
    {
        Shape_Filled025, // axis aligned rectangle, 25% filled
        Shape_Filled050, // axis aligned rectangle, 50% filled
        Shape_Filled075, // axis aligned rectangle, 75% filled
        Shape_Filled100, // axis aligned rectangle, 100% filled
        Shape_LightLine, // ~1/6th wide line
        Shape_HeavyLine, // ~2x light line
        Shape_EmptyRect, // axis aligned hollow rectangle
        Shape_RoundRect, // axis aligned hollow, rounded rectangle
        Shape_FilledEllipsis, // axis aligned, filled ellipse
        Shape_EmptyEllipsis, // axis aligned, hollow ellipse
        Shape_ClosedFilledPath, // filled path, the last segment connects to the first; set endX==Pos_Min to ignore
        Shape_OpenLinePath, // regular line path; Pos_Min positions are ignored
    };

    enum Pos : u32
    {
        Pos_Min,
        Pos_Max,

        Pos_0_1,
        Pos_0_1_Add_0_5,
        Pos_1_1,
        Pos_1_1_Sub_0_5,

        Pos_1_2,
        Pos_1_2_Sub_0_5,
        Pos_1_2_Add_0_5,
        Pos_1_2_Sub_1,
        Pos_1_2_Add_1,

        Pos_1_4,
        Pos_3_4,

        Pos_2_6,
        Pos_3_6,
        Pos_5_6,

        Pos_1_8,
        Pos_3_8,
        Pos_5_8,
        Pos_7_8,

        Pos_2_9,
        Pos_3_9,
        Pos_5_9,
        Pos_6_9,
        Pos_8_9,

        Pos_2_12,
        Pos_3_12,
        Pos_5_12,
        Pos_6_12,
        Pos_8_12,
        Pos_9_12,
        Pos_11_12,
    };

    inline constexpr float Pos_Lut[][2] = {
        /* Pos_Min         */ { -0.5f, 0.0f },
        /* Pos_Max         */ { 1.5f, 0.0f },

        /* Pos_0_1         */ { 0.0f, 0.0f },
        /* Pos_0_1_Add_0_5 */ { 0.0f, 0.5f },
        /* Pos_1_1         */ { 1.0f, 0.0f },
        /* Pos_1_1_Sub_0_5 */ { 1.0f, -0.5f },

        /* Pos_1_2         */ { 1.0f / 2.0f, 0.0f },
        /* Pos_1_2_Sub_0_5 */ { 1.0f / 2.0f, -0.5f },
        /* Pos_1_2_Add_0_5 */ { 1.0f / 2.0f, 0.5f },
        /* Pos_1_2_Sub_1   */ { 1.0f / 2.0f, -1.0f },
        /* Pos_1_2_Add_1   */ { 1.0f / 2.0f, 1.0f },

        /* Pos_1_4         */ { 1.0f / 4.0f, 0.0f },
        /* Pos_3_4         */ { 3.0f / 4.0f, 0.0f },

        /* Pos_2_6         */ { 2.0f / 6.0f, 0.0f },
        /* Pos_3_6         */ { 3.0f / 6.0f, 0.0f },
        /* Pos_5_6         */ { 5.0f / 6.0f, 0.0f },

        /* Pos_1_8         */ { 1.0f / 8.0f, 0.0f },
        /* Pos_3_8         */ { 3.0f / 8.0f, 0.0f },
        /* Pos_5_8         */ { 5.0f / 8.0f, 0.0f },
        /* Pos_7_8         */ { 7.0f / 8.0f, 0.0f },

        /* Pos_2_9         */ { 2.0f / 9.0f, 0.0f },
        /* Pos_3_9         */ { 3.0f / 9.0f, 0.0f },
        /* Pos_5_9         */ { 5.0f / 9.0f, 0.0f },
        /* Pos_6_9         */ { 6.0f / 9.0f, 0.0f },
        /* Pos_8_9         */ { 8.0f / 9.0f, 0.0f },

        /* Pos_2_12        */ { 2.0f / 12.0f, 0.0f },
        /* Pos_3_12        */ { 3.0f / 12.0f, 0.0f },
        /* Pos_5_12        */ { 5.0f / 12.0f, 0.0f },
        /* Pos_6_12        */ { 6.0f / 12.0f, 0.0f },
        /* Pos_8_12        */ { 8.0f / 12.0f, 0.0f },
        /* Pos_9_12        */ { 9.0f / 12.0f, 0.0f },
        /* Pos_11_12       */ { 11.0f / 12.0f, 0.0f },
    };

    // Match Windows Terminal BuiltinGlyphs:
    // - Box drawing + block elements: U+2500..U+259F
    // - Powerline: U+E0B0..U+E0BF
    static constexpr char32_t BoxDrawing_FirstChar = 0x2500;
    static constexpr u32 BoxDrawing_CharCount = 0xA0; // 0x2500..0x259F

    // Full BoxDrawing instruction table extracted from Windows Terminal `BuiltinGlyphs.cpp`.
#include "TerminalBoxDrawingTable.inl"

    static constexpr char32_t Powerline_FirstChar = 0xE0B0;
    static constexpr u32 Powerline_CharCount = 0x10; // 0xE0B0..0xE0BF

    static constexpr bool BoxDrawing_IsMapped(char32_t codepoint) noexcept
    {
        return codepoint >= BoxDrawing_FirstChar && codepoint < (BoxDrawing_FirstChar + BoxDrawing_CharCount);
    }

    static constexpr bool Powerline_IsMapped(char32_t codepoint) noexcept
    {
        return codepoint >= Powerline_FirstChar && codepoint < (Powerline_FirstChar + Powerline_CharCount);
    }

    // Powerline instruction table copied from Windows Terminal BuiltinGlyphs.cpp (small table).
    static constexpr Instruction Powerline[Powerline_CharCount][InstructionsPerGlyph] = {
        // U+E0B0 Right triangle solid
        {
            Instruction{ Shape_ClosedFilledPath, Pos_0_1, Pos_0_1, Pos_1_1, Pos_1_2 },
            Instruction{ Shape_ClosedFilledPath, Pos_0_1, Pos_1_1, Pos_Min, Pos_Min },
        },
        // U+E0B1 Right triangle line
        {
            Instruction{ Shape_OpenLinePath, Pos_0_1, Pos_0_1, Pos_1_1_Sub_0_5, Pos_1_2 },
            Instruction{ Shape_OpenLinePath, Pos_0_1, Pos_1_1, Pos_Min, Pos_Min },
        },
        // U+E0B2 Left triangle solid
        {
            Instruction{ Shape_ClosedFilledPath, Pos_1_1, Pos_0_1, Pos_0_1, Pos_1_2 },
            Instruction{ Shape_ClosedFilledPath, Pos_1_1, Pos_1_1, Pos_Min, Pos_Min },
        },
        // U+E0B3 Left triangle line
        {
            Instruction{ Shape_OpenLinePath, Pos_1_1, Pos_0_1, Pos_0_1_Add_0_5, Pos_1_2 },
            Instruction{ Shape_OpenLinePath, Pos_1_1, Pos_1_1, Pos_Min, Pos_Min },
        },
        // U+E0B4 Right semi-circle solid
        {
            Instruction{ Shape_FilledEllipsis, Pos_0_1, Pos_1_2, Pos_1_1, Pos_1_2 },
        },
        // U+E0B5 Right semi-circle line
        {
            Instruction{ Shape_EmptyEllipsis, Pos_0_1, Pos_1_2, Pos_1_1_Sub_0_5, Pos_1_2_Sub_0_5 },
        },
        // U+E0B6 Left semi-circle solid
        {
            Instruction{ Shape_FilledEllipsis, Pos_1_1, Pos_1_2, Pos_1_1, Pos_1_2 },
        },
        // U+E0B7 Left semi-circle line
        {
            Instruction{ Shape_EmptyEllipsis, Pos_1_1, Pos_1_2, Pos_1_1_Sub_0_5, Pos_1_2_Sub_0_5 },
        },
        // U+E0B8 Lower left triangle
        {
            Instruction{ Shape_ClosedFilledPath, Pos_0_1, Pos_0_1, Pos_0_1, Pos_1_1 },
            Instruction{ Shape_ClosedFilledPath, Pos_1_1, Pos_1_1, Pos_Min, Pos_Min },
        },
        // U+E0B9 Backslash separator
        {
            Instruction{ Shape_LightLine, Pos_0_1, Pos_0_1, Pos_1_1, Pos_1_1 },
        },
        // U+E0BA Lower right triangle
        {
            Instruction{ Shape_ClosedFilledPath, Pos_0_1, Pos_1_1, Pos_1_1, Pos_1_1 },
            Instruction{ Shape_ClosedFilledPath, Pos_1_1, Pos_0_1, Pos_Min, Pos_Min },
        },
        // U+E0BB Forward slash separator
        {
            Instruction{ Shape_LightLine, Pos_0_1, Pos_1_1, Pos_1_1, Pos_0_1 },
        },
        // U+E0BC Upper left triangle
        {
            Instruction{ Shape_ClosedFilledPath, Pos_0_1, Pos_1_1, Pos_0_1, Pos_0_1 },
            Instruction{ Shape_ClosedFilledPath, Pos_1_1, Pos_0_1, Pos_Min, Pos_Min },
        },
        // U+E0BD Forward slash separator
        {
            Instruction{ Shape_LightLine, Pos_0_1, Pos_1_1, Pos_1_1, Pos_0_1 },
        },
        // U+E0BE Upper right triangle
        {
            Instruction{ Shape_ClosedFilledPath, Pos_0_1, Pos_0_1, Pos_1_1, Pos_0_1 },
            Instruction{ Shape_ClosedFilledPath, Pos_1_1, Pos_1_1, Pos_Min, Pos_Min },
        },
        // U+E0BF Backslash separator
        {
            Instruction{ Shape_LightLine, Pos_0_1, Pos_0_1, Pos_1_1, Pos_1_1 },
        },
    };

    bool IsBuiltinGlyph(char32_t codepoint) noexcept
    {
        return BoxDrawing_IsMapped(codepoint) || Powerline_IsMapped(codepoint);
    }

    static const Instruction* GetInstructions(char32_t codepoint) noexcept
    {
        if (BoxDrawing_IsMapped(codepoint))
            return &BoxDrawing[codepoint - BoxDrawing_FirstChar][0];
        if (Powerline_IsMapped(codepoint))
            return &Powerline[codepoint - Powerline_FirstChar][0];
        return nullptr;
    }

    static color Shade(color const& base, float alphaMul)
    {
        // Canvas uses 0..255 alpha.
        auto a = base.alpha * alphaMul;
        return {base.red, base.green, base.blue, a};
    }

    void DrawBuiltinGlyph(canvas& cnv, rect const& cellRect, char32_t codepoint, color const& baseColor)
    {
        const auto instructions = GetInstructions(codepoint);
        if (!instructions)
            return;

        // Re-implement Windows Terminal BuiltinGlyphs::DrawBuiltinGlyph with Direct2D primitives.
        D2DCanvas* ncv = cnv.GetNativeCanvas();
        if (!ncv)
            return;

        auto* renderTarget = ncv->GetRenderTarget();
        auto* brush = ncv->GetBrush();
        auto factory = DirectDeviceFactory::SingleInstance().GetD2dFactory();
        if (!renderTarget || !brush)
            return;

        // ---- Switch to pixel mode for sub-DIP drawing precision ----
        // On high-DPI displays, 1 DIP can be 2+ physical pixels.
        // Drawing in pixel mode ensures roundf() snaps to true pixel boundaries,
        // producing crisp lines and rects without sub-pixel blur.
        D2D1_UNIT_MODE savedUnitMode = renderTarget->GetUnitMode();
        renderTarget->SetUnitMode(D2D1_UNIT_MODE_PIXELS);
       
       
      


        // Get DPI and the current transform's DIP-space translation offset.
        float dpiX = 96.0f, dpiY = 96.0f;
        renderTarget->GetDpi(&dpiX, &dpiY);
        const float pixelScaleX = dpiX / 96.0f;
        const float pixelScaleY = dpiY / 96.0f;

        D2D1_MATRIX_3X2_F currentTransform;
        renderTarget->GetTransform(&currentTransform);
        const float dipOffsetX = currentTransform.dx;
        const float dipOffsetY = currentTransform.dy;
        float rcWidth = cellRect.width()* pixelScaleX;
        
       
        D2D1_RECT_F rect{
            roundf((static_cast<float>(cellRect.left)   + dipOffsetX - 0.001f) * pixelScaleX),
            roundf((static_cast<float>(cellRect.top)    + dipOffsetY) * pixelScaleY),
            roundf((static_cast<float>(cellRect.right)  + dipOffsetX) * pixelScaleX),
            roundf((static_cast<float>(cellRect.bottom) + dipOffsetY) * pixelScaleY),
        };

        renderTarget->SetTransform(D2D1::Matrix3x2F::Identity());

        // RAII guards — destruction order (reverse declaration) matters:
        //   1. ClipGuard      → PopAxisAlignedClip  (still in pixel mode)
        //   2. TransformGuard → restore original transform
        //   3. UnitModeGuard  → restore DIP unit mode
        struct UnitModeGuard
        {
            ID2D1DeviceContext *rt;
            D2D1_UNIT_MODE saved;
            ~UnitModeGuard()
            {
                if (rt)
                    rt->SetUnitMode(saved);
            }
        } unitModeGuard{renderTarget, savedUnitMode};

        struct TransformGuard
        {
            ID2D1DeviceContext *rt;
            D2D1_MATRIX_3X2_F saved;
            ~TransformGuard()
            {
                if (rt)
                    rt->SetTransform(saved);
            }
        } transformGuard{renderTarget, currentTransform};

        renderTarget->PushAxisAlignedClip(rect, D2D1_ANTIALIAS_MODE_ALIASED);
        struct ClipGuard
        {
            ID2D1DeviceContext *rt;
            ~ClipGuard()
            {
                if (rt)
                    rt->PopAxisAlignedClip();
            }
        } clipGuard{renderTarget};

        const auto rectX = rect.left;
        const auto rectY = rect.top;
        //const auto rectW = rect.right - rect.left;
        const auto rectH = rect.bottom - rect.top;
        // Pixel-mode roundf gives true 1-pixel granularity.
        const auto lightLineWidth = std::max(1.0f, roundf(rcWidth / 6.0f));
        const auto cornerRadius = std::min(lightLineWidth * 5.0f, std::min(rcWidth, rectH) * 0.5f);

        auto toD2D = [](color const& c) -> D2D1_COLOR_F {
            return D2D1_COLOR_F{ c.red, c.green, c.blue, c.alpha };
        };

        const D2D1_COLOR_F shadeColorMap[4] = {
            toD2D(Shade(baseColor, 0.25f)),
            toD2D(Shade(baseColor, 0.50f)),
            toD2D(Shade(baseColor, 0.75f)),
            toD2D(Shade(baseColor, 1.00f)),
        };

        brush->SetColor(toD2D(baseColor));
        /*const D2D1_RECT_F r{ rect.left, rect.top, rect.right, rect.bottom };
        renderTarget->FillRectangle(r, brush);
        return;*/

        D2D1_POINT_2F geometryPoints[2 * InstructionsPerGlyph];
        size_t geometryPointsCount = 0;

        for (size_t i = 0; i < InstructionsPerGlyph; ++i)
        {
            const auto& instruction = instructions[i];
            if (instruction.value == 0)
                break;

            const auto shape = static_cast<Shape>(instruction.shape);
            auto begX = Pos_Lut[instruction.begX][0] * rcWidth;
            auto begY = Pos_Lut[instruction.begY][0] * rectH;
            auto endX = Pos_Lut[instruction.endX][0] * rcWidth;
            auto endY = Pos_Lut[instruction.endY][0] * rectH;

            begX += Pos_Lut[instruction.begX][1] * lightLineWidth;
            begY += Pos_Lut[instruction.begY][1] * lightLineWidth;
            endX += Pos_Lut[instruction.endX][1] * lightLineWidth;
            endY += Pos_Lut[instruction.endY][1] * lightLineWidth;

            const auto lineWidth = shape == Shape_HeavyLine ? lightLineWidth * 2.0f : lightLineWidth;
            const auto lineWidthHalf = lineWidth * 0.5f;
            const auto isHollowRect = shape == Shape_EmptyRect || shape == Shape_RoundRect;
            const auto isLine = shape == Shape_LightLine || shape == Shape_HeavyLine;
            const auto isLineX = isLine && begX == endX;
            const auto isLineY = isLine && begY == endY;
            const auto lineOffsetX = isHollowRect || isLineX ? lineWidthHalf : 0.0f;
            const auto lineOffsetY = isHollowRect || isLineY ? lineWidthHalf : 0.0f;

            // In pixel mode, roundf snaps coordinates to exact physical pixel boundaries.
            auto begXabs = rectX + roundf(begX - lineOffsetX) + lineOffsetX;
            const auto begYabs = rectY + roundf(begY - lineOffsetY) + lineOffsetY;
            const auto endXabs = rectX + roundf(endX + lineOffsetX) - lineOffsetX;
            const auto endYabs = rectY + roundf(endY + lineOffsetY) - lineOffsetY;

            switch (shape)
            {
            case Shape_Filled025:
            case Shape_Filled050:
            case Shape_Filled075:
            case Shape_Filled100:
            {
                const auto brushColor = brush->GetColor();
                brush->SetColor(shadeColorMap[shape]);
               
                const D2D1_RECT_F r{ begXabs, begYabs, endXabs, endYabs };
                renderTarget->FillRectangle(r, brush);
                brush->SetColor(brushColor);
                break;
            }
            case Shape_LightLine:
            case Shape_HeavyLine:
            {
                const D2D1_POINT_2F beg{ begXabs, begYabs };
                const D2D1_POINT_2F end{ endXabs, endYabs };
                renderTarget->DrawLine(beg, end, brush, lineWidth, nullptr);
                break;
            }
            case Shape_EmptyRect:
            {
                const D2D1_RECT_F r{ begXabs, begYabs, endXabs, endYabs };
                renderTarget->DrawRectangle(r, brush, lineWidth, nullptr);
                break;
            }
            case Shape_RoundRect:
            {
                const D2D1_ROUNDED_RECT rr{ { begXabs, begYabs, endXabs, endYabs }, cornerRadius, cornerRadius };
                renderTarget->DrawRoundedRectangle(rr, brush, lineWidth, nullptr);
                break;
            }
            case Shape_FilledEllipsis:
            {
                const D2D1_ELLIPSE e{ { rectX + begX, rectY + begY }, endX, endY };
                renderTarget->FillEllipse(e, brush);
                break;
            }
            case Shape_EmptyEllipsis:
            {
                const D2D1_ELLIPSE e{ { rectX + begX, rectY + begY }, endX, endY };
                renderTarget->DrawEllipse(e, brush, lineWidth, nullptr);
                break;
            }
            case Shape_ClosedFilledPath:
            case Shape_OpenLinePath:
                if (instruction.begX)
                    geometryPoints[geometryPointsCount++] = { begXabs, begYabs };
                if (instruction.endX)
                    geometryPoints[geometryPointsCount++] = { endXabs, endYabs };
                break;
            }
        }

        if (geometryPointsCount)
        {
            const auto shape = instructions[0].shape;
            const auto beginType = shape == Shape_ClosedFilledPath ? D2D1_FIGURE_BEGIN_FILLED : D2D1_FIGURE_BEGIN_HOLLOW;
            const auto endType = shape == Shape_ClosedFilledPath ? D2D1_FIGURE_END_CLOSED : D2D1_FIGURE_END_OPEN;

            Microsoft::WRL::ComPtr<ID2D1PathGeometry> geometry;
            if (SUCCEEDED(factory->CreatePathGeometry(geometry.GetAddressOf())))
            {
                Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
                if (SUCCEEDED(geometry->Open(sink.GetAddressOf())))
                {
                    sink->BeginFigure(geometryPoints[0], beginType);
                    sink->AddLines(&geometryPoints[1], static_cast<UINT32>(geometryPointsCount - 1));
                    sink->EndFigure(endType);
                    sink->Close();

                    if (beginType == D2D1_FIGURE_BEGIN_FILLED)
                        renderTarget->FillGeometry(geometry.Get(), brush, nullptr);
                    else
                        renderTarget->DrawGeometry(geometry.Get(), brush, lightLineWidth, nullptr);
                }
            }
        }
    }
}
