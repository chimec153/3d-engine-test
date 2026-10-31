#pragma once

#include "BTTypes.h"

#include <vector>

// 언리얼 FBehaviorTreeInstance / FBehaviorTreeSearchData 에 해당한다.
//
// 인스턴스가 "유닛 하나가 트리 하나를 돌고 있는 상태" 전부다. 노드는
// 트리 에셋이 한 벌만 들고 모든 유닛이 공유하므로, 유닛별로 다른 것은
// 여기 있는 것 — 활성 노드, 활성 보조 노드 목록, 그리고 노드 메모리
// 블록 하나뿐이다.

namespace Engine
{
    class BTNode;
    class BTAuxiliaryNode;
    class BTCompositeNode;
    class BehaviorTree;

    // 유닛 하나 x 트리 하나. 서브트리에 들어가면 이것이 스택에 쌓인다.
    struct ENGINE_DLL BehaviorTreeInstance
    {
        const BehaviorTree* pTree       = nullptr;
        const BTCompositeNode* pRoot    = nullptr;

        // 지금 이 인스턴스가 붙들고 있는 노드. 태스크면 그것이 돌고 있고,
        // 복합 노드면 아직 태스크까지 못 내려간 것이다.
        const BTNode* pActiveNode       = nullptr;
        BT_ACTIVE     eActiveType       = BT_ACTIVE::COMPOSITE;

        // 활성 가지에 붙어 있는 데코레이터와 서비스. 여기 있는 동안에만
        // 데코레이터가 블랙보드를 관찰하고 서비스가 틱한다 — 가지에서
        // 빠지면 OnCeaseRelevant 로 관찰을 거둔다.
        //
        // 언리얼 ActiveAuxNodes 와 같다. 이 목록이 곧 "지금 무엇이 트리를
        // 깨울 수 있는가" 의 전부라, abort 가 어디서 오는지는 여기만 보면 된다.
        std::vector<const BTAuxiliaryNode*> vecActiveAux;

        // 노드별 상태가 전부 여기 들어간다. 노드는 자기 MemoryOffset 으로
        // 이 블록을 집는다 (BTNode::GetNodeMemory).
        std::vector<uint8_t> vecMemory;

        void AddActiveAux(const BTAuxiliaryNode* pNode);
        void RemoveActiveAux(const BTAuxiliaryNode* pNode);
        bool HasActiveAux(const BTAuxiliaryNode* pNode) const;
    };

    // 검색 한 번이 만들어내는 변경 목록. 언리얼 FBehaviorTreeSearchData 다.
    //
    // 보조 노드의 등록·해제를 곧바로 하지 않고 여기 모아두는 이유는, 검색이
    // 도중에 실패해 되감길 수 있기 때문이다 — 바로 붙였다가 되감으면
    // OnBecomeRelevant / OnCeaseRelevant 가 짝이 안 맞는 쌍으로 불린다.
    struct ENGINE_DLL BTSearchUpdate
    {
        enum class MODE : uint8_t { ADD, REMOVE };

        const BTAuxiliaryNode* pAuxNode = nullptr;
        uint16_t               iInstance = 0;
        MODE                   eMode     = MODE::ADD;
    };

    struct ENGINE_DLL BTSearchData
    {
        std::vector<BTSearchUpdate> vecPendingUpdates;

        // 이번 검색이 훑을 우선순위 구간. SearchStart 보다 우선순위가 낮은
        // 노드는 건드리지 않는다 — "더 급한 것만 가로챈다" 가 이 두 값이다.
        BTNodeIndex tSearchStart;
        BTNodeIndex tSearchEnd;

        uint16_t iOwnerInstance = 0;
        bool     bFiltered      = false;
        bool     bPostponeSearch = false;

        void Reset()
        {
            vecPendingUpdates.clear();
            tSearchStart = BTNodeIndex();
            tSearchEnd   = BTNodeIndex();
            bFiltered    = false;
            bPostponeSearch = false;
        }

        // 같은 노드에 ADD 와 REMOVE 가 겹치면 나중 것만 남긴다. 언리얼
        // AddUniqueUpdate 와 같다 — 한 검색 안에서 가지를 들락날락하면
        // 짝이 안 맞는 통지가 나간다.
        void AddUniqueUpdate(const BTSearchUpdate& tUpdate);
    };
}
