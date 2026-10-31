#include "Line.h"

#include "../Bindable/Transform.h"

#include <cmath>

namespace Engine
{
    Line::Line()
        : Panel()
    {
    }

    void Line::SetPoints(float fX0, float fY0, float fX1, float fY1)
    {
        m_fX0 = fX0; m_fY0 = fY0;
        m_fX1 = fX1; m_fY1 = fY1;
        Rebuild();
    }

    void Line::SetThickness(float fPx)
    {
        m_fThickness = (fPx > 0.f) ? fPx : 1.f;
        Rebuild();
    }

    void Line::Rebuild()
    {
        const float dx = m_fX1 - m_fX0;
        const float dy = m_fY1 - m_fY0;
        const float fLen = std::sqrt(dx * dx + dy * dy);
        if (fLen <= 0.f) return;

        // The rect is the unrotated segment centred on the midpoint; the
        // Transform's Z rotation then turns it about that same centre,
        // which is why the rect is placed centred rather than at (x0,y0).
        const float cx = (m_fX0 + m_fX1) * 0.5f;
        const float cy = (m_fY0 + m_fY1) * 0.5f;

        SetRect(cx - fLen * 0.5f, cy - m_fThickness * 0.5f, fLen, m_fThickness);

        if (auto pTr = GetTransform())
            pTr->SetRZ(std::atan2(dy, dx));
    }

    std::shared_ptr<Component> Line::Clone()
    {
        return std::make_shared<Line>(*this);
    }
}
