#pragma once

#include "BrainComponent.h"
#include "BehaviorTree.h"
#include "BehaviorTreeInstance.h"
#include "BlackboardComponent.h"
#include "BTDebug.h"

#include <vector>

// 언리얼 UBehaviorTreeComponent 에 해당한다. 이 프레임워크의 실행 엔진이고,
// 언리얼에서도 여기가 3558줄로 나머지를 다 합친 것보다 크다 (Selector 는 39줄).
//
// 하는 일 하나로 줄이면: **활성 노드를 기억한다.** 매 틱 뿌리부터 다시
// 돌지 않고 돌고 있는 태스크만 틱하며, 트리를 다시 훑는 것은 누군가
// RequestExecution 을 부를 때뿐이다. 그것을 부르는 것은 거의 언제나
// 블랙보드를 관찰하던 데코레이터다.

namespace Engine
{
    class BTTaskNode;
    class BTDecorator;

    // 트리가 끝났을 때 어떻게 할 것인가. 언리얼 EBTExecutionMode 다.
    enum class BT_EXEC_MODE : uint8_t
    {
        SINGLE_RUN,     // 한 번 돌고 멈춘다
        LOOPED,         // 끝나면 뿌리부터 다시 — AI 는 거의 언제나 이쪽이다
    };

    // 다음 검색을 어디서부터 어디까지 할 것인가.
    struct BTExecutionRequest
    {
        const BTCompositeNode* pExecuteNode     = nullptr;
        uint16_t               iExecuteInstance = 0;
        BTNodeIndex            tSearchStart;
        BTNodeIndex            tSearchEnd;
        BT_RESULT              eContinueWithResult = BT_RESULT::FAILED;
        bool                   bTryNextChild       = false;

        bool IsSet() const { return pExecuteNode != nullptr; }
        void Reset() { *this = BTExecutionRequest(); }
    };

    class ENGINE_DLL BehaviorTreeComponent : public BrainComponent
    {
    public:
        BehaviorTreeComponent();
        virtual ~BehaviorTreeComponent();

        virtual void Update(float fDeltaTime) override;
        virtual std::shared_ptr<Component> Clone() override;

        // ---- 시작 · 정지 ---------------------------------------------------
        bool StartTree(const BehaviorTree* pTree, BT_EXEC_MODE eMode = BT_EXEC_MODE::LOOPED);
        void StopTree(const std::string& strReason = "");

        virtual void StartLogic() override;
        virtual void StopLogic(const std::string& strReason) override;
        virtual void PauseLogic(const std::string& strReason) override;
        virtual bool ResumeLogic(const std::string& strReason) override;
        virtual bool IsRunning() const override { return m_bRunning && !m_bPaused; }
        virtual bool IsPaused()  const override { return m_bPaused; }

        // 게임 쪽 노드가 자기 유닛을 되찾는 손잡이. 엔진은 이것이 무엇인지
        // 모른다 — 노드가 알아서 캐스팅한다. 언리얼은 GetAIOwner() 로
        // AAIController 를 돌려주지만, 이 엔진에는 그 타입이 없다.
        void  SetOwnerContext(void* p) { m_pOwnerContext = p; }
        void* GetOwnerContext() const { return m_pOwnerContext; }

        // ---- 실행 요청 -----------------------------------------------------
        // 데코레이터가 관찰 중 조건이 뒤집혔을 때 부른다. 이 프레임워크에서
        // 트리가 다시 훑어지는 거의 유일한 계기다.
        void RequestExecution(const BTDecorator* pRequestedBy);
        // 태스크가 끝났을 때 부모 복합 노드가 다음 자식을 고르게 한다.
        void RequestExecution(BT_RESULT eContinueWithResult);
        void RequestExecution(const BTCompositeNode* pRequestedOn, uint16_t iInstance,
                              const BTNode* pRequestedBy, int iRequestedByChildIndex,
                              BT_RESULT eContinueWithResult);

        // 태스크가 끝났음을 알린다 (즉시 결과든 FinishLatentTask 든 여기로 온다).
        void OnTaskFinished(const BTTaskNode* pTask, BT_RESULT eResult);

        // ---- 노드가 쓰는 것 -------------------------------------------------
        uint8_t*       GetNodeMemory(const BTNode* pNode, uint16_t iInstance);
        const uint8_t* GetNodeMemory(const BTNode* pNode, uint16_t iInstance) const;

        uint16_t      GetActiveInstanceIdx() const { return m_iActiveInstanceIdx; }
        const BTNode* GetActiveNode() const;
        // 스택 어디에 이 노드가 사는가. 서브트리 경계를 넘는 판정에 쓴다.
        int FindInstanceContainingNode(const BTNode* pNode) const;

        // 이 데코레이터가 지키는 가지가 지금 돌고 있는가.
        bool IsExecutingBranch(const BTNode* pNode, int iChildIndex) const;

        // 데코레이터가 가지에 붙고 빠질 때 관찰을 걸고 거둔다. 블랙보드를
        // 직접 만지지 않고 여기를 거치는 이유는, 통지가 왔을 때 곧바로
        // ConditionalFlowAbort 로 이어져야 하기 때문이다 — 그 배선이
        // 한 군데 있어야 "무엇이 트리를 깨우는가" 가 한 곳에서 읽힌다.
        void RegisterKeyObserver(BBKey iKey, const BTDecorator* pDecorator);
        void UnregisterKeyObservers(const BTDecorator* pDecorator);

        // 서브트리 진입/이탈. BTTask_RunBehavior 가 쓴다.
        bool PushInstance(const BehaviorTree* pTree);

        // ---- 디버그 뷰 ------------------------------------------------------
        // 뿌리부터 활성 노드까지의 경로. 언리얼 BT 디버거의 하이라이트에
        // 해당하고, 옛 m_eState 를 대신해 밖에서 읽는 "지금 무엇을 하는가" 다.
        void DescribeActivePath(std::vector<std::string>& vecOut) const;
        const std::string& GetActiveTaskName() const;

        // 트리 전체를 줄 목록으로. 활성 경로만이 아니라 안 간 가지와 지금
        // 관찰 중인 데코레이터까지 담는다 — 화면 오버레이가 읽는 것이 이것이다.
        // 데코레이터 조건을 재므로 const 가 아니다.
        void DescribeTree(std::vector<BTDebugRow>& vecOut);

        // 지금 돌고 있는 트리 에셋. 디버그 뷰가 노드 자리를 어디에 적어둘지
        // 알려면 이것이 어느 파일에서 왔는지를 물어야 한다.
        const BehaviorTree* GetRootTree() const { return m_pRootTree; }

    private:
        // 트리 파일이 다시 읽혔으면 새 트리로 갈아탄다. 돌던 것은 버린다 —
        // 노드가 통째로 다른 객체라 활성 노드를 옮길 방법이 없다.
        void AdoptSuccessorTree();

        void ProcessExecutionRequest();
        void ApplySearchData(const BTNode* pNewActiveNode);
        void ExecuteTask(const BTTaskNode* pTask);
        void AbortCurrentTask();
        void TickActiveAuxNodes(float fDelta);
        void UnregisterAuxNodesUpTo(const BTNodeIndex& tIndex);
        void UnregisterAuxNodesInBranch(const BTCompositeNode* pNode, uint16_t iInstance);
        void PopInstance();
        void PopInstancesDownTo(uint16_t iInstance);
        BTNodeIndex ActiveNodeIndex() const;

        std::vector<BehaviorTreeInstance> m_vecInstanceStack;
        uint16_t                          m_iActiveInstanceIdx = 0;

        BTSearchData       m_tSearchData;
        BTExecutionRequest m_tExecutionRequest;

        const BehaviorTree* m_pRootTree     = nullptr;
        void*               m_pOwnerContext = nullptr;
        BT_EXEC_MODE        m_eExecMode     = BT_EXEC_MODE::LOOPED;

        bool m_bRunning               = false;
        bool m_bPaused                = false;
        bool m_bWaitingForLatentAbort = false;
        // 검색 도중에 온 요청은 미뤘다가 검색이 끝난 뒤 처리한다. 재진입
        // 검색은 활성 노드가 반쯤 바뀐 상태를 보게 되어 반드시 깨진다.
        bool m_bInSearch              = false;
        // 이번 프레임에 검색이 필요하다. 틱 첫머리에서 처리한다.
        bool m_bRequestedFlowUpdate   = false;
    };
}
