#pragma once

#include "BTNode.h"

#include <vector>

// 언리얼 UBTCompositeNode + Composites/ 에 해당한다.

namespace Engine
{
    class BTTaskNode;
    class BTDecorator;
    class BTService;

    // 복합 노드의 자식 하나. 언리얼 FBTCompositeChild 와 같다 —
    // 자식은 복합이거나 태스크이고, 그 자식으로 들어가는 문에
    // 데코레이터가 걸린다.
    struct ENGINE_DLL BTCompositeChild
    {
        BTCompositeNode*          pChildComposite = nullptr;
        BTTaskNode*               pChildTask      = nullptr;
        std::vector<BTDecorator*> vecDecorators;

        BTNode* ChildNode() const;
    };

    // 자식을 고르는 방식만 다른 노드들의 조상.
    //
    // 언리얼과 같은 모양이다: 복합 노드는 "다음에 몇 번 자식으로 갈까"
    // 하나만 답하고(GetNextChildHandler), 실제로 내려가고 올라오고
    // 데코레이터를 재는 것은 전부 실행 엔진(BehaviorTreeComponent)이 한다.
    // 그래서 Selector 는 언리얼에서도 실질 10줄이다.
    class ENGINE_DLL BTCompositeNode : public BTNode
    {
    public:
        // 지금 몇 번째 자식에 들어가 있는가. 유닛마다 다르므로 노드가 아니라
        // 인스턴스 메모리에 있다 — 노드는 모든 유닛이 공유한다.
        struct MEMORY
        {
            int iCurrentChild = BTSpecialChild::NOT_INITIALIZED;
        };

        virtual uint16_t GetInstanceMemorySize() const override { return sizeof(MEMORY); }
        virtual void InitializeMemory(BehaviorTreeComponent& tOwner, uint8_t* pMemory,
                                      BT_MEM_INIT eInit) const override;

        // 이 노드의 자식 중 tIndex 를 품고 있는 것은 몇 번인가.
        // 언리얼 GetMatchingChildIndex 다 — 우선순위가 높은 가지로 점프할 때
        // "어느 자식으로 내려가야 그 노드에 닿는가" 를 이것으로 찾는다.
        int GetMatchingChildIndex(uint16_t iInstance, const BTNodeIndex& tIndex) const;

        // 자식으로 들어있는 복합 노드의 번호. 되돌아 올라올 때 쓴다.
        int GetChildIndexOf(const BTNode* pChild) const;

        // 자식을 붙인다. 트리 조립 때만 부른다.
        int AddChildComposite(BTCompositeNode* pChild);
        int AddChildTask(BTTaskNode* pChild);
        void AddDecorator(int iChildIndex, BTDecorator* pDecorator);
        void AddService(BTService* pService);

        int  GetChildrenNum() const { return static_cast<int>(m_vecChildren.size()); }
        const BTCompositeChild& GetChild(int i) const { return m_vecChildren[i]; }
        BTNode* GetChildNode(int i) const;

        const std::vector<BTService*>& GetServices() const { return m_vecServices; }

        // 다음에 갈 자식. BTSpecialChild::RETURN_TO_PARENT 면 이 노드는 끝났다.
        // 언리얼 GetNextChild 와 같고, 실제 규칙은 파생이 정한다.
        virtual int GetNextChildHandler(int iPrevChild, BT_RESULT eLastResult) const = 0;

        // 자식 하나의 문에 걸린 데코레이터가 전부 통과하는가.
        bool DoDecoratorsAllowExecution(BehaviorTreeComponent& tOwner,
                                        uint16_t iInstance, int iChildIndex) const;

        // 이 노드의 마지막 자손의 ExecutionIndex. 가지 전체를 구간으로
        // 가리킬 때 쓴다 (BTNodeIndexRange).
        uint16_t GetLastExecutionIndex() const { return m_iLastExecutionIndex; }
        void     SetLastExecutionIndex(uint16_t i) { m_iLastExecutionIndex = i; }

        // 자식 i 로 들어가는 첫 노드의 ExecutionIndex. 데코레이터가 있으면
        // 그 데코레이터가 첫 노드다 — abort 구간을 잡을 때 이 구분이 중요하다.
        uint16_t GetChildExecutionIndex(int iChildIndex, bool bFirstNode) const;

        // 마지막 자식이 실패하고 부모로 돌아갈 때 무엇을 돌려줄지.
        // Selector 는 FAILED, Sequence 는 SUCCEEDED 로 바뀐 뒤 올라간다.
        virtual BT_RESULT GetResultForFailedChild(int iChildIndex, BT_RESULT eLast) const
        {
            return eLast;
        }

        // 자식이 끝났을 때 부모가 결과를 뒤집는가 (SimpleParallel 이 쓴다).
        virtual bool CanAbortLowerPriority() const { return true; }
        virtual bool CanAbortSelf() const { return true; }

    private:
        std::vector<BTCompositeChild> m_vecChildren;
        // 이 복합 노드가 활성인 동안 도는 서비스.
        std::vector<BTService*>       m_vecServices;
        uint16_t                      m_iLastExecutionIndex = 0;
    };

    // ---- Selector: 하나라도 성공하면 끝. 우선순위 폴백. -------------------
    // 언리얼 BTComposite_Selector.cpp 를 그대로 옮긴 것이다.
    class ENGINE_DLL BTComposite_Selector : public BTCompositeNode
    {
    public:
        BTComposite_Selector() { m_strNodeName = "Selector"; }
        virtual int GetNextChildHandler(int iPrevChild, BT_RESULT eLastResult) const override;
    };

    // ---- Sequence: 하나라도 실패하면 끝. 차례대로. -----------------------
    class ENGINE_DLL BTComposite_Sequence : public BTCompositeNode
    {
    public:
        BTComposite_Sequence() { m_strNodeName = "Sequence"; }
        virtual int GetNextChildHandler(int iPrevChild, BT_RESULT eLastResult) const override;
    };

    // ---- SimpleParallel: 주 태스크 하나 + 그 동안 도는 가지 하나 ---------
    // 언리얼과 같이 자식이 정확히 둘이다 (0 = 주 태스크, 1 = 배경 가지).
    // 주 태스크가 끝나면 배경 가지도 함께 끝난다.
    class ENGINE_DLL BTComposite_SimpleParallel : public BTCompositeNode
    {
    public:
        BTComposite_SimpleParallel() { m_strNodeName = "SimpleParallel"; }
        virtual int GetNextChildHandler(int iPrevChild, BT_RESULT eLastResult) const override;
    };
}
