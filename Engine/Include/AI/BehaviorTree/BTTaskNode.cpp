#include "BTTaskNode.h"
#include "BTService.h"
#include "BehaviorTreeComponent.h"

namespace Engine
{
    void BTTaskNode::AddService(BTService* pService)
    {
        if (pService)
            m_vecServices.push_back(pService);
    }

    BT_RESULT BTTaskNode::WrappedExecuteTask(BehaviorTreeComponent& tOwner, uint8_t* pMemory) const
    {
        return ExecuteTask(tOwner, pMemory);
    }

    BT_RESULT BTTaskNode::WrappedAbortTask(BehaviorTreeComponent& tOwner, uint8_t* pMemory) const
    {
        return AbortTask(tOwner, pMemory);
    }

    void BTTaskNode::WrappedTickTask(BehaviorTreeComponent& tOwner, uint8_t* pMemory,
                                     float fDelta) const
    {
        if (m_bNotifyTick)
            TickTask(tOwner, pMemory, fDelta);
    }

    void BTTaskNode::WrappedOnTaskFinished(BehaviorTreeComponent& tOwner, uint8_t* pMemory,
                                           BT_RESULT eResult) const
    {
        if (m_bNotifyTaskFinished)
            OnTaskFinished(tOwner, pMemory, eResult);
    }

    // IN_PROGRESS 를 냈던 태스크가 나중에 끝났음을 알린다.
    //
    // 이 한 함수가 상태 기계를 대체한다. 옛 코드에서 "TO_NODE 로 걸어가는
    // 중" 은 m_eState 에 적힌 값이었지만, 여기서는 **실행 중인 태스크 자체**가
    // 그것이고 도착하면 이 함수가 불린다. 밖에서 상태를 읽을 필요가 있으면
    // 활성 태스크의 이름을 보면 된다 (GetActiveTaskName).
    void BTTaskNode::FinishLatentTask(BehaviorTreeComponent& tOwner, BT_RESULT eResult) const
    {
        tOwner.OnTaskFinished(this, eResult);
    }
}
