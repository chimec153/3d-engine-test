#include "BTService.h"
#include "BTConfig.h"
#include "BehaviorTreeComponent.h"

namespace Engine
{
    bool BTService::Configure(const BTConfig& tCfg, BehaviorTree&)
    {
        m_fInterval             = tCfg.GetFloat("interval", 0.5f);
        m_bTickOnBecomeRelevant = tCfg.GetBool("tickOnStart", true);
        return true;
    }

    void BTService::DescribeProperties(std::vector<BTNodeProperty>& vecOut) const
    {
        BTNode::DescribeProperties(vecOut);
        vecOut.push_back(BTNodeProperty::Number("interval", "0.5"));
        vecOut.push_back(BTNodeProperty::Flag("tickOnStart", true));
    }

    void BTService::OnBecomeRelevant(BehaviorTreeComponent& tOwner, uint8_t* pMemory) const
    {
        if (!m_bTickOnBecomeRelevant)
            return;

        // 가지에 붙는 순간 한 번 돈다. 이것이 없으면 첫 간격 동안 블랙보드가
        // 낡은 값이고, 바로 그 사이에 데코레이터가 틀린 판단을 한다 —
        // "물가에 도착했는데 아직 목마르지 않다고 적혀 있다" 같은 것.
        OnTick(tOwner, pMemory);

        if (pMemory)
            reinterpret_cast<MEMORY*>(pMemory)->fNextTickRemaining = m_fInterval;
    }

    void BTService::TickNode(BehaviorTreeComponent& tOwner, uint8_t* pMemory, float fDelta) const
    {
        if (!pMemory)
            return;

        MEMORY* pAux = reinterpret_cast<MEMORY*>(pMemory);

        // 간격이 0 이면 매 프레임이다.
        if (m_fInterval <= 0.f)
        {
            OnTick(tOwner, pMemory);
            return;
        }

        pAux->fNextTickRemaining -= fDelta;
        if (pAux->fNextTickRemaining > 0.f)
            return;

        // 남은 시간을 0 으로 자르지 않고 간격을 더한다 — 프레임이 튀어
        // 간격을 넘겨도 장기적인 빈도가 유지된다. 다만 한참 밀렸을 때
        // 몰아서 여러 번 도는 것은 막는다 (판단은 최신 한 번이면 된다).
        pAux->fNextTickRemaining += m_fInterval;
        if (pAux->fNextTickRemaining < 0.f)
            pAux->fNextTickRemaining = m_fInterval;

        OnTick(tOwner, pMemory);
    }
}
