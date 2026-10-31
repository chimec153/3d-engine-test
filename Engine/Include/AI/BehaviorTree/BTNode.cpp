#include "BTNode.h"

namespace Engine
{
    // ---- BTTypes 의 잔손 --------------------------------------------------

    std::string BTNodeIndex::Describe() const
    {
        return "[" + std::to_string(iInstance) + ":" + std::to_string(iExecution) + "]";
    }

    const char* DescribeResult(BT_RESULT e)
    {
        switch (e)
        {
        case BT_RESULT::SUCCEEDED:   return "Succeeded";
        case BT_RESULT::FAILED:      return "Failed";
        case BT_RESULT::ABORTED:     return "Aborted";
        case BT_RESULT::IN_PROGRESS: return "InProgress";
        default:                     return "?";
        }
    }

    const char* DescribeAbortMode(BT_ABORT e)
    {
        switch (e)
        {
        case BT_ABORT::NONE:           return "None";
        case BT_ABORT::LOWER_PRIORITY: return "LowerPriority";
        case BT_ABORT::SELF:           return "Self";
        case BT_ABORT::BOTH:           return "Both";
        default:                       return "?";
        }
    }

    // ---- BehaviorTreeInstance --------------------------------------------

    void BehaviorTreeInstance::AddActiveAux(const BTAuxiliaryNode* pNode)
    {
        if (!pNode || HasActiveAux(pNode))
            return;

        vecActiveAux.push_back(pNode);
    }

    void BehaviorTreeInstance::RemoveActiveAux(const BTAuxiliaryNode* pNode)
    {
        for (size_t i = vecActiveAux.size(); i-- > 0; )
        {
            if (vecActiveAux[i] == pNode)
                vecActiveAux.erase(vecActiveAux.begin() + i);
        }
    }

    bool BehaviorTreeInstance::HasActiveAux(const BTAuxiliaryNode* pNode) const
    {
        for (const BTAuxiliaryNode* p : vecActiveAux)
        {
            if (p == pNode)
                return true;
        }
        return false;
    }

    void BTSearchData::AddUniqueUpdate(const BTSearchUpdate& tUpdate)
    {
        // 같은 노드에 대한 앞선 지시는 지운다 — 한 검색 안에서 가지를
        // 들락날락하면 OnBecomeRelevant / OnCeaseRelevant 가 짝이 안 맞는
        // 쌍으로 나간다. 마지막 지시만 뜻이 있다.
        for (size_t i = vecPendingUpdates.size(); i-- > 0; )
        {
            const BTSearchUpdate& t = vecPendingUpdates[i];
            if (t.pAuxNode == tUpdate.pAuxNode && t.iInstance == tUpdate.iInstance)
                vecPendingUpdates.erase(vecPendingUpdates.begin() + i);
        }

        vecPendingUpdates.push_back(tUpdate);
    }

    // ---- BTNode -----------------------------------------------------------

    void BTNode::InitializeNode(BTCompositeNode* pParent, uint16_t iExecutionIndex,
                                uint16_t iMemoryOffset, uint8_t iTreeDepth)
    {
        m_pParent         = pParent;
        m_iExecutionIndex = iExecutionIndex;
        m_iMemoryOffset   = iMemoryOffset;
        m_iTreeDepth      = iTreeDepth;
    }

    bool BTNode::Configure(const BTConfig&, BehaviorTree&)
    {
        return true;
    }

    void BTNode::InitializeMemory(BehaviorTreeComponent&, uint8_t*, BT_MEM_INIT) const
    {
    }

    void BTNode::CleanupMemory(BehaviorTreeComponent&, uint8_t*, BT_MEM_CLEAR) const
    {
    }

    void BTNode::DescribeProperties(std::vector<BTNodeProperty>& vecOut) const
    {
        // 이름은 모든 노드가 받는다. 비워두면 클래스가 정한 이름이 쓰인다.
        vecOut.push_back(BTNodeProperty::Text("name", ""));
    }

    std::string BTNode::GetStaticDescription() const
    {
        return m_strNodeName;
    }

    void BTNode::DescribeRuntimeValues(const BehaviorTreeComponent&, const uint8_t*,
                                       std::vector<std::string>&) const
    {
    }

    // ---- BTAuxiliaryNode --------------------------------------------------
    // 가지에 붙고 빠지는 통지. 여기가 데코레이터의 관찰이 켜지고 꺼지는
    // 유일한 자리다 — 활성 가지와 관찰 목록이 어긋나면 트리가 엉뚱한
    // 순간에 깨거나 영영 안 깬다.

    void BTAuxiliaryNode::WrappedOnBecomeRelevant(BehaviorTreeComponent& tOwner,
                                                  uint8_t* pMemory) const
    {
        // 틱 시계는 늘 초기화한다 — 통지를 안 받는 노드라도 서비스면
        // 간격을 재야 하기 때문이다.
        if (pMemory)
        {
            MEMORY* pAux = reinterpret_cast<MEMORY*>(pMemory);
            pAux->fNextTickRemaining = 0.f;
            pAux->fAccumulatedDelta  = 0.f;
        }

        if (m_bNotifyBecomeRelevant)
            OnBecomeRelevant(tOwner, pMemory);
    }

    void BTAuxiliaryNode::WrappedOnCeaseRelevant(BehaviorTreeComponent& tOwner,
                                                 uint8_t* pMemory) const
    {
        if (m_bNotifyCeaseRelevant)
            OnCeaseRelevant(tOwner, pMemory);
    }

    void BTAuxiliaryNode::WrappedTickNode(BehaviorTreeComponent& tOwner, uint8_t* pMemory,
                                          float fDelta) const
    {
        if (!m_bNotifyTick)
            return;

        TickNode(tOwner, pMemory, fDelta);
    }
}
