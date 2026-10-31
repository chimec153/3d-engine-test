#pragma once

#include "BTTaskNode.h"

// 언리얼 UBTTask_RunBehavior 에 해당한다.
//
// 트리 안에서 다른 트리를 부른다. 인스턴스 스택이 진짜 스택이 되는 유일한
// 자리이고, FBTNodeIndex 의 InstanceIndex 가 뜻을 갖는 이유다 —
// 서브트리의 어떤 노드도 부모 트리의 노드보다 우선순위가 높을 수 없다.
//
// 일꾼 · 야생 · 병사가 "목마르면 물, 굶으면 밥" 같은 공통 가지를 한 파일로
// 공유하게 하는 것이 목적이다. 서브트리는 부모와 **같은 블랙보드 파일**을
// 가리켜야 한다 — 아니면 키 번호가 어긋나 엉뚱한 값을 읽는다.

namespace Engine
{
    class BehaviorTree;

    class ENGINE_DLL BTTask_RunBehavior : public BTTaskNode
    {
    public:
        BTTask_RunBehavior() { m_strNodeName = "RunBehavior"; }

        virtual bool Configure(const BTConfig& tCfg, BehaviorTree& tTree) override;
        virtual void DescribeProperties(std::vector<BTNodeProperty>& vecOut) const override;

        const BehaviorTree* GetSubtree() const { return m_pSubtree; }

    protected:
        virtual BT_RESULT ExecuteTask(BehaviorTreeComponent& tOwner, uint8_t* pMemory) const override;

    private:
        const BehaviorTree* m_pSubtree = nullptr;
    };
}
