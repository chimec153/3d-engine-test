#pragma once

#include "Sprite2DExport.h"

namespace Engine
{
    // 2D 전용 직교 카메라.
    //
    // 월드 단위가 곧 픽셀이고 Y 가 아래로 증가한다. 2D 스프라이트를 원본과
    // 픽셀 단위로 맞추려면 이 규약이 제일 덜 헷갈린다. 3D 쪽 Camera 와는
    // 별개이고 디퍼드 파이프라인과도 무관하다.
    class ENGINE_DLL OrthoCamera2D
    {
    public:
        // 월드 좌표 (left, top) 을 화면 좌상단에 놓고 width x height 픽셀만큼 본다.
        void SetView(float fLeft, float fTop, float fWidth, float fHeight);

        float Left()   const { return m_fLeft; }
        float Top()    const { return m_fTop; }
        float Width()  const { return m_fWidth; }
        float Height() const { return m_fHeight; }

        // HLSL 의 row_major float4x4 로 그대로 올리는 4x4. 행 벡터 규약이라
        // 셰이더에서 mul(float4(pos, 0, 1), gViewProj) 로 쓴다.
        const float* ViewProjRowMajor() const { return m_fViewProj; }

        // 월드 좌표가 현재 보이는 범위 안인지. 청크 컬링에 쓴다.
        bool IsVisible(float x, float y, float w, float h) const
        {
            return x + w > m_fLeft && x < m_fLeft + m_fWidth
                && y + h > m_fTop  && y < m_fTop  + m_fHeight;
        }

    private:
        float m_fLeft = 0.f, m_fTop = 0.f, m_fWidth = 1.f, m_fHeight = 1.f;
        float m_fViewProj[16] = {};
    };
}
