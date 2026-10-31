#pragma once

#include "BTNodeProperty.h"

#include <string>
#include <vector>

// 노드 하나의 속성을 고치는 작은 창. 언리얼 BT 에디터의 디테일 패널 자리다.
//
// 칸 목록은 노드가 스스로 읊는다 (BTNode::DescribeProperties). 그래서 이
// 창은 어떤 노드 타입이 있는지도, 그 필드가 무슨 뜻인지도 모른다 —
// 게임이 새 노드를 등록해도 여기는 손댈 것이 없다.
//
// 모달이다. 여는 동안 게임이 멈추는데, 그게 맞다: 안 그러면 고치는 사이에
// 트리가 다시 읽혀 편집 대상이 사라진다. 언리얼에서도 에셋 편집 대화상자는
// 모달이다.

namespace Engine
{
    class ENGINE_DLL BTPropertyDialog
    {
    public:
        struct FIELD
        {
            BTNodeProperty tProp;
            // 들어갈 때는 지금 값, 나올 때는 사람이 고친 값. 빈 문자열은
            // "적지 않는다" 는 뜻이다 (필수 칸이면 확인을 못 누른다).
            std::string    strValue;
        };

        // 확인을 누르면 true 이고 vecFields 의 strValue 가 고쳐진다.
        static bool Run(HWND hParent, const std::string& strTitle,
                        std::vector<FIELD>& vecFields);
    };
}
