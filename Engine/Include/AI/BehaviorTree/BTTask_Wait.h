#pragma once

#include "BTTaskNode.h"

// 언리얼 UBTTask_Wait 에 해당한다.

namespace Engine
{
    // 정해진 시간 동안 아무것도 하지 않고 붙들고 있다가 성공한다.
    //
    // 이것이 있어야 "지금은 할 일이 없다" 를 트리로 적을 수 있다. Selector 의
    // 마지막 자식에 두면, 앞의 가지가 전부 막혔을 때 여기서 잠시 머물다
    // 끝나고 — 끝나면 뿌리가 완료되어 LOOPED 가 처음부터 다시 훑는다.
    //
    // 없으면 두 가지 중 하나가 된다: 아무 자식도 못 고른 Selector 가 곧바로
    // 다시 훑어 한 프레임에 상한(kMaxSearchesPerFrame)까지 도는 헛돌기가
    // 되거나, 할 일 없는 태스크가 IN_PROGRESS 로 트리를 영영 붙들어 다시는
    // 일감을 고르지 않게 되거나.
    class ENGINE_DLL BTTask_Wait : public BTTaskNode
    {
    public:
        BTTask_Wait()
        {
            m_strNodeName = "Wait";
            m_bNotifyTick = true;
        }

        // 남은 시간은 유닛마다 다르다 — 노드는 모든 유닛이 공유한다.
        struct MEMORY
        {
            float fRemaining = 0.f;
        };

        virtual bool     Configure(const BTConfig& tCfg, BehaviorTree& tTree) override;
        virtual void     DescribeProperties(std::vector<BTNodeProperty>& vecOut) const override;
        virtual uint16_t GetInstanceMemorySize() const override { return sizeof(MEMORY); }

        virtual void DescribeRuntimeValues(const BehaviorTreeComponent& tOwner,
                                           const uint8_t* pMemory,
                                           std::vector<std::string>& vecOut) const override;

    protected:
        virtual BT_RESULT ExecuteTask(BehaviorTreeComponent& tOwner, uint8_t* pMemory) const override;
        virtual void      TickTask(BehaviorTreeComponent& tOwner, uint8_t* pMemory,
                                   float fDelta) const override;

    private:
        float m_fDuration = 0.5f;
    };
}
