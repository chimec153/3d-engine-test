#pragma once

#include "BTNode.h"

// 언리얼 UBTService 에 해당한다.

namespace Engine
{
    // 활성 가지에 붙어 주기적으로 도는 노드.
    //
    // 하는 일은 거의 언제나 하나다: 세상을 읽어 블랙보드에 답을 올려둔다.
    // 그러면 그 키를 관찰하던 데코레이터가 알아서 가지를 갈아탄다 —
    // 서비스가 "판단" 을 하지 않고 "사실" 만 적는 것이 이 구조의 핵심이다.
    //
    // 붙어 있는 가지가 활성일 때만 돈다. 그래서 물 마시는 중에는 채집
    // 서비스가 아예 돌지 않고, 그만큼이 매 프레임 전부를 재던 옛 방식과의
    // 비용 차이다.
    class ENGINE_DLL BTService : public BTAuxiliaryNode
    {
    public:
        BTService()
        {
            m_bNotifyTick           = true;
            m_bNotifyBecomeRelevant = true;
        }

        virtual bool Configure(const BTConfig& tCfg, BehaviorTree& tTree) override;
        virtual void DescribeProperties(std::vector<BTNodeProperty>& vecOut) const override;

        float GetInterval() const { return m_fInterval; }

    protected:
        // 파생이 구현한다. 간격은 실행 엔진이 재므로 여기서는 그냥
        // "이번에 할 일" 만 한다.
        virtual void OnTick(BehaviorTreeComponent& tOwner, uint8_t* pMemory) const {}

        virtual void TickNode(BehaviorTreeComponent& tOwner, uint8_t* pMemory,
                              float fDelta) const override;
        virtual void OnBecomeRelevant(BehaviorTreeComponent& tOwner, uint8_t* pMemory) const override;

        // 틱 간격(초). 0 이면 매 프레임이다. 언리얼과 달리 RandomDeviation 은
        // 두지 않았다 — 이 게임은 유닛이 수십 단위라 위상을 흩을 이유가
        // 아직 없고, 필요해지면 여기 한 줄이다.
        float m_fInterval = 0.5f;

        // 가지에 붙는 순간 한 번 돌 것인가. 언리얼 bCallTickOnSearchStart 다 —
        // 켜지 않으면 첫 간격 동안 블랙보드가 낡은 값이라, 그 사이에
        // 데코레이터가 틀린 판단을 한다.
        bool  m_bTickOnBecomeRelevant = true;
    };
}
