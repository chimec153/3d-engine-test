#include "OrthoCamera2D.h"

namespace Engine
{
    void OrthoCamera2D::SetView(float fLeft, float fTop, float fWidth, float fHeight)
    {
        m_fLeft = fLeft;
        m_fTop = fTop;
        m_fWidth = (fWidth > 0.f) ? fWidth : 1.f;
        m_fHeight = (fHeight > 0.f) ? fHeight : 1.f;

        const float fRight = m_fLeft + m_fWidth;
        const float fBottom = m_fTop + m_fHeight;

        // (left, top) -> NDC(-1, +1), (right, bottom) -> NDC(+1, -1).
        // Y 가 아래로 증가하므로 y 스케일이 음수다.
        const float sx = 2.f / (fRight - m_fLeft);
        const float sy = -2.f / (fBottom - m_fTop);
        const float tx = -(fRight + m_fLeft) / (fRight - m_fLeft);
        const float ty = (fBottom + m_fTop) / (fBottom - m_fTop);

        float* m = m_fViewProj;
        m[0] = sx;  m[1] = 0.f; m[2] = 0.f; m[3] = 0.f;
        m[4] = 0.f; m[5] = sy;  m[6] = 0.f; m[7] = 0.f;
        m[8] = 0.f; m[9] = 0.f; m[10] = 1.f; m[11] = 0.f;
        m[12] = tx; m[13] = ty; m[14] = 0.f; m[15] = 1.f;
    }
}
