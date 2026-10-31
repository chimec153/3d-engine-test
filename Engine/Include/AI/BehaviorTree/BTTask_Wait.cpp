#include "BTTask_Wait.h"
#include "BTConfig.h"
#include "BehaviorTreeComponent.h"

namespace Engine
{
    bool BTTask_Wait::Configure(const BTConfig& tCfg, BehaviorTree&)
    {
        m_fDuration = tCfg.GetFloat("duration", 0.5f);
        return m_fDuration > 0.f;
    }

    void BTTask_Wait::DescribeProperties(std::vector<BTNodeProperty>& vecOut) const
    {
        BTNode::DescribeProperties(vecOut);
        // 0 이면 Configure 가 트리를 거부한다 — 붙들지 않는 Wait 는
        // Selector 를 한 프레임에 상한까지 헛돌게 한다.
        vecOut.push_back(BTNodeProperty::Number("duration", "0.5"));
    }

    BT_RESULT BTTask_Wait::ExecuteTask(BehaviorTreeComponent&, uint8_t* pMemory) const
    {
        if (!pMemory)
            return BT_RESULT::FAILED;

        reinterpret_cast<MEMORY*>(pMemory)->fRemaining = m_fDuration;
        return BT_RESULT::IN_PROGRESS;
    }

    void BTTask_Wait::TickTask(BehaviorTreeComponent& tOwner, uint8_t* pMemory, float fDelta) const
    {
        if (!pMemory)
            return;

        MEMORY* pMem = reinterpret_cast<MEMORY*>(pMemory);
        pMem->fRemaining -= fDelta;

        if (pMem->fRemaining <= 0.f)
            FinishLatentTask(tOwner, BT_RESULT::SUCCEEDED);
    }

    void BTTask_Wait::DescribeRuntimeValues(const BehaviorTreeComponent&, const uint8_t* pMemory,
                                            std::vector<std::string>& vecOut) const
    {
        if (!pMemory)
            return;

        const MEMORY* pMem = reinterpret_cast<const MEMORY*>(pMemory);
        char szBuf[32] = {};
        snprintf(szBuf, sizeof(szBuf), "%.2fs left", pMem->fRemaining);
        vecOut.push_back(szBuf);
    }
}
