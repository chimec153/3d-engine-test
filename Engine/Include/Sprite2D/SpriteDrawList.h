#pragma once

#include <cstdint>
#include <vector>
#include <algorithm>

#include "Sprite2DExport.h"

namespace Engine
{
    // 2D 그리기 순서 키.
    //
    // 정렬 순서: band -> tier -> pass -> y -> cls -> x -> id
    //
    // 2단 구조는 band 안에서 성립한다. 한 band 의 바닥을 다 깔고 그 band 의
    // 세운 것을 그린 뒤, 다음 band 로 넘어간다.
    //   tier 0  바닥 — 납작한 지형 타일. 캐릭터와 앞뒤를 다툴 일이 없다.
    //   tier 1  세운 것 — 여러 칸 오브젝트 기둥과 살아있는 것. 여기서만
    //                  앞뒤가 문제가 되고, y 로 화가 알고리즘을 돌린다.
    //
    // band 를 y 보다 앞에 둔 건 근거가 있다. 원본 데이터에서 맵 오브젝트끼리는
    // 평면 우선 정렬이 맞다는 게 확인됐다(평면우선/ y우선이 갈리는 픽셀만 놓고
    // 원본 스크린샷과 대조했을 때 MAD 8.13 대 55.19).
    //
    // 다만 "살아있는 것이 어느 band 에 들어가는가"는 확인된 사실이 아니다.
    // 겹침 순서를 구분해줄 장면을 원본 스크린샷에서 찾지 못했다. 호출자가
    // 정하도록 열어둔다.
    struct SpriteSortKey
    {
        uint8_t  tier = 0;   // 0 바닥, 1 세운 것
        uint8_t  band = 0;   // 깊이 대역 (맵 평면 번호 등)
        uint8_t  pass = 0;   // 0 일반, 1 always-above-living
        uint8_t  cls  = 0;   // 0 맵 오브젝트, 1 살아있는 것
        int32_t  y    = 0;   // 앵커가 있는 행. 화가 알고리즘의 축
        int32_t  x    = 0;   // 같은 행 안에서의 좌우
        uint32_t id   = 0;   // 최종 타이브레이커. 프레임마다 같은 값이어야 한다

        bool operator<(const SpriteSortKey& o) const
        {
            // band 가 tier 보다 앞이다. tier 를 최상위에 두면 "평면 2 의 바닥
            // 타일"이 "평면 1 의 오브젝트"보다 먼저 깔려서, 검증된 원본 순서
            // (평면별로 타일 -> 오브젝트)가 깨진다.
            if (band != o.band) return band < o.band;
            if (tier != o.tier) return tier < o.tier;
            if (pass != o.pass) return pass < o.pass;
            if (y    != o.y   ) return y    < o.y;
            if (cls  != o.cls ) return cls  < o.cls;
            if (x    != o.x   ) return x    < o.x;
            return id < o.id;
        }
    };

    // 한 장의 스프라이트 드로우. 월드 좌표는 픽셀 단위다.
    struct SpriteDraw
    {
        SpriteSortKey             key;
        ID3D11ShaderResourceView* pTexture = nullptr;  // 아틀라스
        ID3D11ShaderResourceView* pPalette = nullptr;  // indexed8 일 때만
        float dstX = 0.f, dstY = 0.f, dstW = 0.f, dstH = 0.f;
        float u0 = 0.f, v0 = 0.f, u1 = 1.f, v1 = 1.f;
        float r = 1.f, g = 1.f, b = 1.f, a = 1.f;      // 틴트 x 불투명도
        bool  bIndexed = false;                        // true = indexed8 경로
    };

    // 제출 순서와 무관하게 키로 정렬해서 그리기 위한 목록.
    class ENGINE_DLL SpriteDrawList
    {
    public:
        void Reserve(size_t n) { m_vecDraws.reserve(n); }
        void Clear() { m_vecDraws.clear(); }
        void Push(const SpriteDraw& draw) { m_vecDraws.push_back(draw); }
        size_t Size() const { return m_vecDraws.size(); }

        // 같은 키가 여러 개 나와도 순서가 흔들리지 않게 안정 정렬을 쓴다.
        void Sort()
        {
            std::stable_sort(m_vecDraws.begin(), m_vecDraws.end(),
                [](const SpriteDraw& l, const SpriteDraw& r) { return l.key < r.key; });
        }

        const std::vector<SpriteDraw>& Draws() const { return m_vecDraws; }

    private:
        #pragma warning(suppress : 4251) // DLL 과 쓰는 쪽이 같은 툴셋·CRT 로 빌드된다. 엔진의 나머지는 fbxarch.h 가 4251 을 꺼 둔다
        std::vector<SpriteDraw> m_vecDraws;
    };
}
