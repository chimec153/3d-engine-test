#pragma once

// d3d11.h 가 Windows.h 를 끌어온다. NOMINMAX 없이 들어가면 min/max 매크로가
// std::min/std::max 를 깨뜨린다 (엔진이 유니티 빌드라 다른 파일까지 옮는다).
#ifndef NOMINMAX
#  define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#  define WIN32_LEAN_AND_MEAN
#endif
#include <d3d11.h>
#include <string>
#include <vector>

#include "Sprite2DExport.h"
#include "SpriteDrawList.h"
#include "OrthoCamera2D.h"

namespace Engine
{
    // 포워드 2D 스프라이트 배치 렌더러.
    //
    // 디퍼드 경로와 아무 관계가 없다. 자기 파이프라인 상태(블렌드/뎁스/샘플러/
    // 셰이더)를 직접 들고 있고, 넘겨받은 디바이스·컨텍스트만 쓴다. 그래서
    // 스왑체인 없는 오프스크린 디바이스에서도 그대로 돈다.
    //
    // 픽셀 셰이더 두 경로:
    //   indexed8 : R8 아틀라스 + 256x1 팔레트. 인덱스 0 은 clip.
    //   rgba8    : 일반 RGBA 알파 블렌딩.
    // 둘 다 point 샘플링이다 (픽셀아트).
    class ENGINE_DLL SpriteBatch2D
    {
    public:
        SpriteBatch2D() = default;
        ~SpriteBatch2D() { Release(); }

        // strHlslPath 가 비어 있으면 내장 셰이더를 쓴다. 파일을 주면 그걸
        // 컴파일한다 (진입점 VS_Main / PS_Indexed8 / PS_Rgba8).
        bool Init(ID3D11Device* pDevice, ID3D11DeviceContext* pContext,
                  const std::wstring& strHlslPath = L"", size_t maxQuads = 8192);
        void Release();

        // 목록을 정렬해서 한 번에 그린다. 연속으로 같은 상태인 드로우끼리만
        // 묶이므로 정렬 순서는 그대로 지켜진다.
        void Draw(const SpriteDrawList& list, const OrthoCamera2D& camera);

        size_t LastBatchCount() const { return m_iLastBatches; }
        size_t LastQuadCount() const { return m_iLastQuads; }

    private:
        struct Vertex { float x, y, u, v, r, g, b, a; };

        void FlushBatch(size_t first, size_t count, const SpriteDraw& state);

        ID3D11Device*        m_pDevice = nullptr;
        ID3D11DeviceContext* m_pContext = nullptr;

        ID3D11VertexShader* m_pVS = nullptr;
        ID3D11PixelShader*  m_pPSIndexed = nullptr;
        ID3D11PixelShader*  m_pPSRgba = nullptr;
        ID3D11InputLayout*  m_pLayout = nullptr;
        ID3D11Buffer*       m_pVB = nullptr;
        ID3D11Buffer*       m_pIB = nullptr;
        ID3D11Buffer*       m_pCB = nullptr;
        ID3D11BlendState*   m_pBlend = nullptr;
        ID3D11DepthStencilState* m_pDepth = nullptr;
        ID3D11RasterizerState*   m_pRaster = nullptr;
        ID3D11SamplerState*      m_pSampler = nullptr;

        size_t m_iMaxQuads = 0;
        #pragma warning(suppress : 4251) // SpriteDrawList.h 와 같은 까닭
        std::vector<Vertex> m_vecVertices;
        size_t m_iLastBatches = 0;
        size_t m_iLastQuads = 0;
    };
}
