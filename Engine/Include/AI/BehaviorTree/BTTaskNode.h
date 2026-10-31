#pragma once

#include "BTNode.h"

#include <vector>

// 언리얼 UBTTaskNode 에 해당한다.

namespace Engine
{
    class BTService;

    // 잎. 실제로 무언가를 하는 유일한 노드다.
    //
    // 결과를 즉시 낼 수도 있고(SUCCEEDED/FAILED), IN_PROGRESS 를 내고
    // 나중에 FinishLatentTask 로 알릴 수도 있다. 후자가 언리얼 BT 가
    // 상태 기계를 대체할 수 있는 이유다 — "걸어가는 중" 이 상태 값이
    // 아니라 **실행 중인 태스크 그 자체**가 된다.
    class ENGINE_DLL BTTaskNode : public BTNode
    {
    public:
        // 이 태스크가 실행 중일 때만 도는 서비스.
        void AddService(BTService* pService);
        const std::vector<BTService*>& GetServices() const { return m_vecServices; }

        BT_RESULT WrappedExecuteTask(BehaviorTreeComponent& tOwner, uint8_t* pMemory) const;
        BT_RESULT WrappedAbortTask(BehaviorTreeComponent& tOwner, uint8_t* pMemory) const;
        void      WrappedTickTask(BehaviorTreeComponent& tOwner, uint8_t* pMemory, float fDelta) const;
        void      WrappedOnTaskFinished(BehaviorTreeComponent& tOwner, uint8_t* pMemory,
                                        BT_RESULT eResult) const;

        // IN_PROGRESS 를 낸 태스크가 나중에 끝났음을 알린다.
        void FinishLatentTask(BehaviorTreeComponent& tOwner, BT_RESULT eResult) const;

        bool WantsTick() const { return m_bNotifyTick; }
        // 자기 가지의 데코레이터가 SELF abort 를 걸어도 무시한다. 언리얼
        // bIgnoreRestartSelf 와 같다 — 같은 태스크를 껐다 켜는 것이
        // 무의미한 경우(이미 그 일을 하고 있다)를 위한 것이다.
        bool IgnoreRestartSelf() const { return m_bIgnoreRestartSelf; }

    protected:
        // 파생이 구현한다.
        virtual BT_RESULT ExecuteTask(BehaviorTreeComponent& tOwner, uint8_t* pMemory) const = 0;

        // 중단 요청. 즉시 끝낼 수 있으면 ABORTED, 정리에 시간이 걸리면
        // IN_PROGRESS 를 내고 나중에 FinishLatentTask(ABORTED) 한다.
        // 기본은 즉시 중단이다 — 대부분의 태스크는 되돌릴 것이 없다.
        virtual BT_RESULT AbortTask(BehaviorTreeComponent& tOwner, uint8_t* pMemory) const
        {
            return BT_RESULT::ABORTED;
        }

        virtual void TickTask(BehaviorTreeComponent& tOwner, uint8_t* pMemory, float fDelta) const {}
        virtual void OnTaskFinished(BehaviorTreeComponent& tOwner, uint8_t* pMemory,
                                    BT_RESULT eResult) const {}

        bool m_bNotifyTick         = false;
        bool m_bNotifyTaskFinished = false;
        bool m_bIgnoreRestartSelf  = false;

    private:
        std::vector<BTService*> m_vecServices;
    };
}
