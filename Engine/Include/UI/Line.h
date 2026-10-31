#pragma once

#include "Panel.h"

namespace Engine
{
    // A line segment, drawn as a thin Panel rotated to the angle between
    // its two endpoints. There is no line primitive in the renderer and
    // there does not need to be — VS_UI already builds its quad through
    // g_matTransform, so the rotation is free once the UI transform path
    // honours it.
    //
    // Not clickable: UIControl's hit test uses the axis-aligned rect and
    // would be wrong for a rotated quad. Lines are decoration.
    class ENGINE_DLL Line : public Panel
    {
    public:
        Line();
        virtual ~Line() override = default;

        // Pixel endpoints. Thickness stays whatever SetThickness set.
        void SetPoints(float fX0, float fY0, float fX1, float fY1);
        void SetThickness(float fPx);

        virtual std::shared_ptr<Component> Clone() override;

    private:
        void Rebuild();

        float m_fX0 = 0.f, m_fY0 = 0.f;
        float m_fX1 = 0.f, m_fY1 = 0.f;
        float m_fThickness = 2.f;
    };
}
