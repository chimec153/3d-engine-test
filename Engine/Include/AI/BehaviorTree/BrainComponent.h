#pragma once

#include "../../Component/Component.h"

#include <string>

// 언리얼 UBrainComponent 에 해당한다.
//
// "이 유닛의 판단을 담당하는 컴포넌트" 라는 자리만 잡아두는 얇은 조상이다.
// 언리얼이 이 층을 둔 것은 행동트리 말고 다른 판단기(스테이트 트리, 직접
// 짠 상태 기계)를 같은 자리에 꽂을 수 있게 하기 위해서고, 여기서도 같다 —
// RTS::Controller 가 이 포인터 하나만 알면 무엇이 판단하든 상관없어진다.
//
// 블랙보드를 여기 두는 것도 언리얼과 같다. 블랙보드는 트리보다 오래 살고
// (트리를 갈아 끼워도 남는다) 트리 밖에서도 읽히므로, 트리가 소유하면 안 된다.

namespace Engine
{
    class BlackboardComponent;

    class ENGINE_DLL BrainComponent : public Component
    {
    public:
        virtual void StartLogic() {}
        virtual void StopLogic(const std::string& strReason) {}
        virtual void PauseLogic(const std::string& strReason) {}
        // 재개할 것이 있었으면 true.
        virtual bool ResumeLogic(const std::string& strReason) { return false; }

        virtual bool IsRunning() const { return false; }
        virtual bool IsPaused() const { return false; }

        void CacheBlackboardComponent(BlackboardComponent* pBB) { m_pBlackboard = pBB; }
        BlackboardComponent*       GetBlackboardComponent()       { return m_pBlackboard; }
        const BlackboardComponent* GetBlackboardComponent() const { return m_pBlackboard; }

    protected:
        BlackboardComponent* m_pBlackboard = nullptr;
    };
}
