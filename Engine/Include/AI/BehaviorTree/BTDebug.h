#pragma once

#include "../../Core/Macro.h"

#include <cstdint>
#include <string>
#include <vector>

// 디버그 뷰가 트리 한 벌을 읽어가는 형식.
//
// 언리얼 BT 디버거가 그리는 것과 같은 것을 담는다. 중요한 것은 여기에
// **"이번 프레임에 실패한 노드" 가 없다**는 점이다 — 이 실행 모델은 매
// 프레임 뿌리부터 다시 돌지 않으므로 그런 것이 존재하지 않는다. 대신
// 알아야 할 것은 셋이다: 무엇이 돌고 있는가(ACTIVE), 거기까지 어떻게
// 내려왔는가(ON_PATH), 그리고 **무엇이 그것을 깨울 수 있는가**(OBSERVING).
//
// 셋째가 이 뷰의 값이다. 옛 상태 기계에서 "왜 갑자기 일을 놓았는가" 는
// 코드를 읽어야 알 수 있었지만, 여기서는 지금 관찰 중인 데코레이터
// 목록이 그 답의 전부다.

namespace Engine
{
    struct ENGINE_DLL BTDebugRow
    {
        enum class KIND : uint8_t
        {
            COMPOSITE,
            TASK,
            DECORATOR,
            SERVICE,
        };

        enum class STATE : uint8_t
        {
            IDLE,       // 지금 이 가지에 없다
            ON_PATH,    // 뿌리에서 활성 노드로 내려오는 길목이다
            ACTIVE,     // 이 노드가 활성 노드다 (태스크면 돌고 있다)
            OBSERVING,  // 활성 가지에 붙어 있다 (데코레이터는 관찰 중, 서비스는 틱 중)
        };

        static constexpr uint16_t INVALID = 0xFFFFu;

        std::string strName;
        // 데코레이터면 조건이 지금 통과하는지와 abort 모드, 태스크·복합이면
        // DescribeRuntimeValues 가 내놓은 값들. 없으면 빈 문자열이다.
        std::string strDetail;

        // 그래프로 그릴 때 쓰는 두 고리. 글로 찍을 때는 들여쓰기만 있으면
        // 되지만, 상자와 선으로 그리려면 무엇이 무엇에 붙어 있는지가 있어야 한다.
        //
        //   iNode   이 줄이 붙어 있는 노드의 줄 번호. 노드 줄은 자기 자신이다.
        //           데코레이터와 서비스는 언리얼과 같이 노드 상자 안의 줄로
        //           그려지므로, 따로 떠다니는 것이 아니라 주인이 있어야 한다.
        //   iParent 부모 노드의 줄 번호. 노드 줄에만 있고, 이것이 곧 간선이다.
        uint16_t iNode   = INVALID;
        uint16_t iParent = INVALID;

        uint8_t  iDepth     = 0;
        uint16_t iInstance  = 0;   // 서브트리 스택에서의 깊이
        uint16_t iExecution = 0;   // = 우선순위. 작을수록 급하다.

        KIND  eKind  = KIND::COMPOSITE;
        STATE eState = STATE::IDLE;
    };
}
