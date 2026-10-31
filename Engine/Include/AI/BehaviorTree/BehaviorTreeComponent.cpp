#include "BehaviorTreeComponent.h"
#include "BTTaskNode.h"
#include "BTDecorator.h"
#include "BTService.h"

namespace Engine
{
    namespace
    {
        const std::string g_strEmptyBTC;

        // 한 프레임에 검색을 몇 번까지 이어갈 것인가.
        //
        // 즉시 끝나는 태스크가 줄줄이 이어지면(Selector 의 앞 자식들이
        // 연달아 실패) 한 프레임에 여러 번 도는 것이 맞다 — 안 그러면
        // 자식 하나당 한 프레임씩 걸린다. 다만 트리가 잘못 만들어져
        // 무한 루프가 되면 게임이 멈추므로 상한을 둔다.
        constexpr int kMaxSearchesPerFrame = 32;
    }

    BehaviorTreeComponent::BehaviorTreeComponent() = default;

    BehaviorTreeComponent::~BehaviorTreeComponent()
    {
        StopTree("destroyed");
    }

    std::shared_ptr<Component> BehaviorTreeComponent::Clone()
    {
        // 실행 상태는 복사하지 않는다. 트리와 문맥만 물려주고, 복제본은
        // 자기 StartTree 로 처음부터 돈다 — 인스턴스 스택에는 원본의
        // 노드 메모리와 관찰 등록이 들어 있어서 그대로 베끼면 두 유닛이
        // 같은 데코레이터 등록을 공유하게 된다.
        auto pNew = std::make_shared<BehaviorTreeComponent>();
        pNew->m_pRootTree     = m_pRootTree;
        pNew->m_eExecMode     = m_eExecMode;
        pNew->m_pOwnerContext = nullptr;
        return pNew;
    }

    // ====================================================================
    //  시작 · 정지
    // ====================================================================

    bool BehaviorTreeComponent::StartTree(const BehaviorTree* pTree, BT_EXEC_MODE eMode)
    {
        if (!pTree || !pTree->Root())
            return false;

        StopTree("restarting");

        m_pRootTree = pTree;
        m_eExecMode = eMode;

        // 블랙보드는 트리보다 오래 산다. 이미 이 키 정의로 맞춰져 있으면
        // 값을 그대로 둔다 — 트리를 갈아 끼웠다고 유닛이 알던 것을
        // 잊어야 할 이유가 없다.
        if (BlackboardComponent* pBB = GetBlackboardComponent())
        {
            if (!pBB->IsCompatibleWith(&pTree->BBData()))
                pBB->InitFrom(&pTree->BBData());
        }

        if (!PushInstance(pTree))
            return false;

        m_bRunning = true;
        m_bPaused  = false;

        // 뿌리부터 훑는 요청은 PushInstance 가 이미 걸었다. 실제 검색은
        // 다음 Update 에서 돈다.
        return true;
    }

    void BehaviorTreeComponent::StopTree(const std::string&)
    {
        if (m_vecInstanceStack.empty())
        {
            m_bRunning = false;
            return;
        }

        // 돌고 있던 태스크를 중단하고 보조 노드를 전부 거둔다. 이것을
        // 빠뜨리면 죽은 유닛의 데코레이터가 블랙보드에 남아, 다음에 그
        // 블랙보드를 건드리는 누구든 죽은 포인터를 부른다.
        if (m_iActiveInstanceIdx < m_vecInstanceStack.size())
        {
            BehaviorTreeInstance& tInst = m_vecInstanceStack[m_iActiveInstanceIdx];
            if (tInst.eActiveType == BT_ACTIVE::ACTIVE_TASK && tInst.pActiveNode)
            {
                const BTTaskNode* pTask = static_cast<const BTTaskNode*>(tInst.pActiveNode);
                pTask->WrappedAbortTask(*this, GetNodeMemory(pTask, m_iActiveInstanceIdx));
            }
        }

        while (!m_vecInstanceStack.empty())
            PopInstance();

        m_bRunning               = false;
        m_bPaused                = false;
        m_bWaitingForLatentAbort = false;
        m_bInSearch              = false;
        m_bRequestedFlowUpdate   = false;
        m_tExecutionRequest.Reset();
        m_tSearchData.Reset();
    }

    void BehaviorTreeComponent::StartLogic()
    {
        if (!m_bRunning && m_pRootTree)
            StartTree(m_pRootTree, m_eExecMode);
    }

    void BehaviorTreeComponent::StopLogic(const std::string& strReason)
    {
        StopTree(strReason);
    }

    void BehaviorTreeComponent::PauseLogic(const std::string&)
    {
        m_bPaused = true;
    }

    bool BehaviorTreeComponent::ResumeLogic(const std::string&)
    {
        if (!m_bPaused)
            return false;

        m_bPaused = false;
        return true;
    }

    // ---- 인스턴스 스택 ----------------------------------------------------

    bool BehaviorTreeComponent::PushInstance(const BehaviorTree* pTree)
    {
        if (!pTree || !pTree->Root())
            return false;

        BehaviorTreeInstance tInst;
        tInst.pTree      = pTree;
        tInst.pRoot      = pTree->Root();
        tInst.eActiveType = BT_ACTIVE::COMPOSITE;
        tInst.vecMemory.assign(pTree->GetInstanceMemorySize(), 0);

        m_vecInstanceStack.push_back(std::move(tInst));
        m_iActiveInstanceIdx = static_cast<uint16_t>(m_vecInstanceStack.size() - 1);

        // 노드마다 자기 메모리를 초기화한다. 복합 노드의 자식 번호를
        // NOT_INITIALIZED 로 두는 것이 여기서 일어난다 — 0 으로 두면
        // 첫 검색이 "이미 0번 자식에 있었다" 고 착각한다.
        BehaviorTreeInstance& tRef = m_vecInstanceStack.back();
        for (size_t i = 0; i < pTree->NodeCount(); ++i)
        {
            const BTNode* pNode = pTree->NodeByExecutionIndex(static_cast<uint16_t>(i));
            if (!pNode || pNode->GetInstanceMemorySize() == 0)
                continue;

            uint8_t* pMem = tRef.vecMemory.data() + pNode->GetMemoryOffset();
            pNode->InitializeMemory(*this, pMem, BT_MEM_INIT::INITIALIZE);
        }

        // 새 인스턴스의 뿌리부터 훑도록 요청을 건다. StartTree 도 서브트리
        // 진입(BTTask_RunBehavior)도 이 한 자리를 쓴다 — 두 곳에서 따로
        // 걸면 인스턴스 번호를 한쪽이 틀리게 적는다.
        m_tExecutionRequest.Reset();
        m_tExecutionRequest.pExecuteNode        = pTree->Root();
        m_tExecutionRequest.iExecuteInstance    = m_iActiveInstanceIdx;
        m_tExecutionRequest.tSearchStart        = BTNodeIndex(m_iActiveInstanceIdx, 0);
        m_tExecutionRequest.eContinueWithResult = BT_RESULT::FAILED;
        m_tExecutionRequest.bTryNextChild       = false;
        m_bRequestedFlowUpdate = true;

        return true;
    }

    void BehaviorTreeComponent::PopInstance()
    {
        if (m_vecInstanceStack.empty())
            return;

        BehaviorTreeInstance& tInst = m_vecInstanceStack.back();

        // 보조 노드를 거둔다 — 데코레이터의 블랙보드 관찰이 여기서 끊긴다.
        const uint16_t iIdx = static_cast<uint16_t>(m_vecInstanceStack.size() - 1);
        std::vector<const BTAuxiliaryNode*> vecAux = tInst.vecActiveAux;
        for (const BTAuxiliaryNode* pAux : vecAux)
        {
            uint8_t* pMem = GetNodeMemory(pAux, iIdx);
            pAux->WrappedOnCeaseRelevant(*this, pMem);
        }
        tInst.vecActiveAux.clear();

        m_vecInstanceStack.pop_back();
        m_iActiveInstanceIdx = m_vecInstanceStack.empty()
            ? 0 : static_cast<uint16_t>(m_vecInstanceStack.size() - 1);
    }

    void BehaviorTreeComponent::PopInstancesDownTo(uint16_t iInstance)
    {
        while (m_vecInstanceStack.size() > static_cast<size_t>(iInstance) + 1)
            PopInstance();
    }

    // ====================================================================
    //  틱
    // ====================================================================

    void BehaviorTreeComponent::AdoptSuccessorTree()
    {
        const BehaviorTree* pNew = m_pRootTree;
        // 에디터로 여러 번 고쳤으면 사슬 끝이 지금 판이다.
        while (pNew->GetSuccessor())
            pNew = pNew->GetSuccessor();

        // StartTree 가 앞서 StopTree 를 부른다 — 돌던 태스크를 중단하고
        // 관찰 등록을 거둔다. 그것을 건너뛰면 지워질 트리의 데코레이터가
        // 블랙보드에 남는다.
        StartTree(pNew, m_eExecMode);
    }

    void BehaviorTreeComponent::Update(float fDeltaTime)
    {
        // 에디터가 트리 파일을 고쳤는가. 틱 첫머리에서 갈아타므로 이번
        // 프레임부터 새 트리가 돈다.
        if (m_pRootTree && m_pRootTree->GetSuccessor())
            AdoptSuccessorTree();

        if (!m_bRunning || m_bPaused || m_vecInstanceStack.empty())
            return;

        // 1. 활성 가지의 보조 노드. 서비스가 블랙보드를 갱신하고, 그 값을
        //    관찰하던 데코레이터가 조건이 뒤집히면 실행 요청을 건다.
        //    "판단" 이 시작되는 유일한 자리다.
        TickActiveAuxNodes(fDeltaTime);

        // 2. 요청 처리. 즉시 끝나는 태스크가 줄줄이 이어지면 같은 프레임에
        //    계속 내려간다.
        for (int i = 0; i < kMaxSearchesPerFrame && m_bRequestedFlowUpdate; ++i)
            ProcessExecutionRequest();

        if (m_vecInstanceStack.empty())
            return;

        // 3. 돌고 있는 태스크 하나만 틱한다. 뿌리로 올라가지 않는다 —
        //    이 한 줄이 옛 방식(매 프레임 전체 재평가)과의 차이 전부다.
        {
            BehaviorTreeInstance& tInst = m_vecInstanceStack[m_iActiveInstanceIdx];
            if (tInst.eActiveType == BT_ACTIVE::ACTIVE_TASK && tInst.pActiveNode)
            {
                const BTTaskNode* pTask = static_cast<const BTTaskNode*>(tInst.pActiveNode);
                if (pTask->WantsTick())
                {
                    uint8_t* pMem = GetNodeMemory(pTask, m_iActiveInstanceIdx);
                    pTask->WrappedTickTask(*this, pMem, fDeltaTime);
                }
            }
        }

        // 4. 태스크 틱 안에서 생긴 요청 (FinishLatentTask 가 흔하다).
        for (int i = 0; i < kMaxSearchesPerFrame && m_bRequestedFlowUpdate; ++i)
            ProcessExecutionRequest();
    }

    void BehaviorTreeComponent::TickActiveAuxNodes(float fDelta)
    {
        for (size_t i = 0; i < m_vecInstanceStack.size(); ++i)
        {
            // 목록을 복사해 돈다 — 서비스가 블랙보드를 건드리면 그 자리에서
            // 데코레이터가 가지를 갈아, 지금 밟고 있는 목록이 바뀐다.
            std::vector<const BTAuxiliaryNode*> vecAux = m_vecInstanceStack[i].vecActiveAux;

            for (const BTAuxiliaryNode* pAux : vecAux)
            {
                if (!pAux || !pAux->WantsTick())
                    continue;

                // 사이에 가지가 바뀌어 빠졌으면 틱하지 않는다.
                if (i >= m_vecInstanceStack.size()
                    || !m_vecInstanceStack[i].HasActiveAux(pAux))
                    continue;

                uint8_t* pMem = GetNodeMemory(pAux, static_cast<uint16_t>(i));
                pAux->WrappedTickNode(*this, pMem, fDelta);
            }
        }
    }

    // ====================================================================
    //  실행 요청
    // ====================================================================

    // 데코레이터가 관찰 중 조건이 참으로 뒤집혔다 — 자기 가지로 오라는 뜻.
    void BehaviorTreeComponent::RequestExecution(const BTDecorator* pRequestedBy)
    {
        if (!pRequestedBy)
            return;

        BTCompositeNode* pParent = pRequestedBy->GetParentNode();
        if (!pParent)
            return;

        const int iInstance = FindInstanceContainingNode(pParent);
        if (iInstance < 0)
            return;

        RequestExecution(pParent, static_cast<uint16_t>(iInstance), pRequestedBy,
                         pRequestedBy->GetChildIndex(), BT_RESULT::ABORTED);
    }

    // 태스크가 끝났다 — 부모가 다음 자식을 고르게 한다.
    void BehaviorTreeComponent::RequestExecution(BT_RESULT eContinueWithResult)
    {
        if (m_vecInstanceStack.empty())
            return;

        const BehaviorTreeInstance& tInst = m_vecInstanceStack[m_iActiveInstanceIdx];
        const BTNode* pActive = tInst.pActiveNode;
        if (!pActive || !pActive->GetParentNode())
            return;

        RequestExecution(pActive->GetParentNode(), m_iActiveInstanceIdx, pActive,
                         BTSpecialChild::NOT_INITIALIZED, eContinueWithResult);
    }

    void BehaviorTreeComponent::RequestExecution(const BTCompositeNode* pRequestedOn,
                                                 uint16_t iInstance, const BTNode* pRequestedBy,
                                                 int iRequestedByChildIndex,
                                                 BT_RESULT eContinueWithResult)
    {
        if (!m_bRunning || m_vecInstanceStack.empty() || !pRequestedOn || !pRequestedBy)
            return;

        // ABORTED 는 "지금 돌고 있는 것을 자르고 더 급한 데로 간다" 는 신호다.
        // 언리얼도 이 한 값으로 두 뜻을 구분한다.
        const bool bSwitchToHigherPriority = (eContinueWithResult == BT_RESULT::ABORTED);

        BTNodeIndex tExecIdx(iInstance, pRequestedBy->GetExecutionIndex());
        uint16_t iLastExec = BTNodeIndex::INVALID;

        if (bSwitchToHigherPriority && iRequestedByChildIndex >= 0)
        {
            // 데코레이터가 지키는 자식 가지의 첫 노드부터, 그 다음 형제
            // 직전까지가 이번 검색의 구간이다.
            tExecIdx.iExecution = pRequestedOn->GetChildExecutionIndex(iRequestedByChildIndex, true);
            iLastExec = pRequestedOn->GetChildExecutionIndex(iRequestedByChildIndex + 1, true);
        }

        const BTNodeIndex tSearchEnd(iInstance, iLastExec);

        // 이미 더 급한 요청이 대기 중이면 무시한다.
        if (m_tExecutionRequest.IsSet()
            && m_tExecutionRequest.tSearchStart.TakesPriorityOver(tExecIdx))
            return;

        // 지금 돌고 있는 것이 이미 더 급하면 자를 이유가 없다. 이 검사가
        // 없으면 낮은 우선순위 데코레이터가 물 마시는 중인 유닛을 채집으로
        // 끌어내린다.
        if (bSwitchToHigherPriority)
        {
            const BTNodeIndex tActive = ActiveNodeIndex();
            if (tActive.IsSet() && tActive.TakesPriorityOver(tExecIdx))
                return;
        }

        m_tExecutionRequest.pExecuteNode        = pRequestedOn;
        m_tExecutionRequest.iExecuteInstance    = iInstance;
        m_tExecutionRequest.tSearchStart        = tExecIdx;
        m_tExecutionRequest.tSearchEnd          = bSwitchToHigherPriority ? tSearchEnd : BTNodeIndex();
        m_tExecutionRequest.eContinueWithResult = eContinueWithResult;
        m_tExecutionRequest.bTryNextChild       = !bSwitchToHigherPriority;

        // 검색 도중이면 지금 처리하지 않는다 — 활성 노드가 반쯤 바뀐
        // 상태를 다시 훑으면 반드시 깨진다. 플래그만 세우고 틱의 루프가
        // 집어간다.
        m_bRequestedFlowUpdate = true;
    }

    // ====================================================================
    //  검색 — 이 프레임워크의 본체
    // ====================================================================

    void BehaviorTreeComponent::ProcessExecutionRequest()
    {
        m_bRequestedFlowUpdate = false;

        if (!m_bRunning || m_vecInstanceStack.empty() || m_bWaitingForLatentAbort)
            return;

        if (!m_tExecutionRequest.IsSet())
            return;

        // 1. 돌고 있는 태스크가 있으면 먼저 중단한다. 중단이 즉시 안 끝나면
        //    (AbortTask 가 IN_PROGRESS) 요청을 그대로 두고 물러난다 —
        //    FinishLatentTask(ABORTED) 가 오면 다시 여기로 온다.
        if (m_vecInstanceStack[m_iActiveInstanceIdx].eActiveType == BT_ACTIVE::ACTIVE_TASK)
        {
            AbortCurrentTask();
            if (m_bWaitingForLatentAbort)
            {
                m_bRequestedFlowUpdate = true;
                return;
            }
        }

        const BTExecutionRequest tReq = m_tExecutionRequest;
        m_tExecutionRequest.Reset();

        m_bInSearch = true;
        m_tSearchData.Reset();
        m_tSearchData.tSearchStart = tReq.tSearchStart;
        m_tSearchData.tSearchEnd   = tReq.tSearchEnd;

        // 2. 서브트리 밖으로 나가는 요청이면 스택을 되감는다.
        if (tReq.iExecuteInstance < m_iActiveInstanceIdx)
            PopInstancesDownTo(tReq.iExecuteInstance);

        // 3. 이번 검색이 다시 밟을 구간의 보조 노드를 전부 뗀다.
        //    떼는 것은 예약만 하고 실제 통지는 ApplySearchData 가 한다 —
        //    검색이 중간에 실패해 되감기면 짝이 안 맞는 통지가 나가기 때문이다.
        UnregisterAuxNodesUpTo(tReq.tSearchStart);

        // 4. 내려간다.
        const BTCompositeNode* pTest = tReq.pExecuteNode;
        BT_RESULT eLast = tReq.eContinueWithResult;

        // 검색이 시작되는 복합 노드 자신의 서비스를 올린다. 아래 순회는
        // **자식으로 내려갈 때만** 그 자식의 서비스를 올리므로, 이 자리가
        // 없으면 뿌리에 달린 서비스는 영영 돌지 않는다 — 뿌리는 아무의
        // 자식도 아니기 때문이다.
        //
        // 실제로 그렇게 물렸다: 일꾼 트리의 감각 서비스가 한 번도 돌지 않아
        // 블랙보드가 전부 초기값이었고, 데코레이터가 그 초기값을 재는 바람에
        // 일꾼이 일감을 고르지 못한 채 굶어 죽었다.
        if (pTest)
        {
            for (const BTService* pService : pTest->GetServices())
            {
                m_tSearchData.AddUniqueUpdate(
                    { pService, tReq.iExecuteInstance, BTSearchUpdate::MODE::ADD });
            }
        }

        int iPrevChild = BTSpecialChild::NOT_INITIALIZED;
        if (tReq.bTryNextChild && pTest)
        {
            // 태스크가 정상 종료해서 온 요청이다 — 지금 자식 다음부터 고른다.
            const BTCompositeNode::MEMORY* pMem = reinterpret_cast<const BTCompositeNode::MEMORY*>(
                GetNodeMemory(pTest, tReq.iExecuteInstance));
            iPrevChild = pMem ? pMem->iCurrentChild : BTSpecialChild::NOT_INITIALIZED;
        }

        const BTTaskNode* pNextTask = nullptr;
        bool bOutOfNodes = false;
        int  iGuard = 0;

        while (pTest && !pNextTask && ++iGuard < 512)
        {
            int iChild = pTest->GetNextChildHandler(iPrevChild, eLast);

            // 우선순위 점프: 아직 검색 시작점까지 못 내려왔으면 그 노드를
            // 품은 자식으로 곧장 꺾는다. 언리얼 GetNextChild 의 첫 분기다.
            if (iPrevChild == BTSpecialChild::NOT_INITIALIZED
                && m_tSearchData.tSearchStart.IsSet()
                && BTNodeIndex(m_iActiveInstanceIdx, pTest->GetExecutionIndex())
                       .TakesPriorityOver(m_tSearchData.tSearchStart))
            {
                const int iMatch = pTest->GetMatchingChildIndex(m_iActiveInstanceIdx,
                                                                m_tSearchData.tSearchStart);
                if (iMatch != BTSpecialChild::RETURN_TO_PARENT)
                    iChild = iMatch;
            }

            if (iChild == BTSpecialChild::RETURN_TO_PARENT)
            {
                // 이 복합 노드는 끝났다. eLast 가 곧 이 노드의 결과다 —
                // Selector 는 마지막 자식이 실패해서 여기 왔고, Sequence 는
                // 성공해서 왔다.
                UnregisterAuxNodesInBranch(pTest, m_iActiveInstanceIdx);

                BTCompositeNode* pParent = pTest->GetParentNode();
                if (!pParent)
                {
                    // 뿌리까지 올라왔다. 서브트리면 부모 트리로 돌아간다.
                    if (m_iActiveInstanceIdx > 0)
                    {
                        PopInstance();
                        BehaviorTreeInstance& tUp = m_vecInstanceStack[m_iActiveInstanceIdx];
                        const BTNode* pUpActive = tUp.pActiveNode;

                        // 부모에서 돌고 있던 것은 이 서브트리를 부른
                        // RunBehavior 태스크다. 서브트리가 끝났으니 그
                        // 태스크도 끝난 것으로 정리한다 — 안 그러면 붙어
                        // 있던 서비스가 영영 안 꺼지고, 다음 abort 가
                        // 이미 끝난 태스크를 중단하려 든다.
                        if (pUpActive && tUp.eActiveType == BT_ACTIVE::ACTIVE_TASK)
                        {
                            const BTTaskNode* pUpTask = static_cast<const BTTaskNode*>(pUpActive);
                            for (const BTService* pSvc : pUpTask->GetServices())
                            {
                                if (!tUp.HasActiveAux(pSvc))
                                    continue;
                                tUp.RemoveActiveAux(pSvc);
                                pSvc->WrappedOnCeaseRelevant(
                                    *this, GetNodeMemory(pSvc, m_iActiveInstanceIdx));
                            }

                            pUpTask->WrappedOnTaskFinished(
                                *this, GetNodeMemory(pUpTask, m_iActiveInstanceIdx), eLast);
                            tUp.eActiveType = BT_ACTIVE::INACTIVE_TASK;
                        }

                        if (pUpActive && pUpActive->GetParentNode())
                        {
                            pTest      = pUpActive->GetParentNode();
                            iPrevChild = pTest->GetChildIndexOf(pUpActive);
                            continue;
                        }
                    }

                    bOutOfNodes = true;
                    break;
                }

                iPrevChild = pParent->GetChildIndexOf(pTest);
                pTest      = pParent;
                continue;
            }

            // 문지기. 통과 못 하면 그 자식은 실패한 것으로 치고 다음으로.
            if (!pTest->DoDecoratorsAllowExecution(*this, m_iActiveInstanceIdx, iChild))
            {
                // 언리얼 NotifyDecoratorsOnFailedActivation 이다. **통과하지
                // 못한 데코레이터도 LowerPriority/Both 면 활성 목록에 올린다.**
                //
                // 이 프레임워크 전체가 여기 걸려 있다. 조건이 거짓이라 가지에
                // 못 들어갔더라도 그 조건이 나중에 참이 되는 순간을 누군가는
                // 지켜보고 있어야 하고, 그게 바로 이 데코레이터다. 빠뜨리면
                // 관찰자가 활성 가지에만 붙어서 — 즉 이미 하고 있는 일만
                // 지켜보게 되어 — abort 가 영원히 일어나지 않는다.
                const BTCompositeChild& tFailed = pTest->GetChild(iChild);
                for (const BTDecorator* pDec : tFailed.vecDecorators)
                {
                    const BT_ABORT eAbort = pDec->GetFlowAbortMode();
                    if (eAbort == BT_ABORT::LOWER_PRIORITY || eAbort == BT_ABORT::BOTH)
                    {
                        m_tSearchData.AddUniqueUpdate(
                            { pDec, m_iActiveInstanceIdx, BTSearchUpdate::MODE::ADD });
                    }
                }

                iPrevChild = iChild;
                eLast      = BT_RESULT::FAILED;
                continue;
            }

            // 통과했다 — 이 자식으로 들어간다. 문에 걸린 데코레이터를
            // 활성 목록에 올릴 예약을 건다 (여기서 관찰이 켜진다).
            {
                const BTCompositeChild& tChild = pTest->GetChild(iChild);
                for (const BTDecorator* pDec : tChild.vecDecorators)
                {
                    m_tSearchData.AddUniqueUpdate(
                        { pDec, m_iActiveInstanceIdx, BTSearchUpdate::MODE::ADD });
                }

                if (uint8_t* pMem = GetNodeMemory(pTest, m_iActiveInstanceIdx))
                    reinterpret_cast<BTCompositeNode::MEMORY*>(pMem)->iCurrentChild = iChild;

                if (tChild.pChildComposite)
                {
                    for (const BTService* pSvc : tChild.pChildComposite->GetServices())
                    {
                        m_tSearchData.AddUniqueUpdate(
                            { pSvc, m_iActiveInstanceIdx, BTSearchUpdate::MODE::ADD });
                    }

                    pTest      = tChild.pChildComposite;
                    iPrevChild = BTSpecialChild::NOT_INITIALIZED;
                    eLast      = BT_RESULT::FAILED;
                    continue;
                }

                pNextTask = tChild.pChildTask;
            }
        }

        m_bInSearch = false;

        if (pNextTask)
        {
            ApplySearchData(pNextTask);
            ExecuteTask(pNextTask);
            return;
        }

        // 갈 곳이 없다.
        ApplySearchData(nullptr);

        if (!m_vecInstanceStack.empty())
            m_vecInstanceStack[m_iActiveInstanceIdx].eActiveType = BT_ACTIVE::INACTIVE_TASK;

        if (bOutOfNodes && m_eExecMode == BT_EXEC_MODE::LOOPED && m_pRootTree)
        {
            // 뿌리부터 다시. AI 는 거의 언제나 이쪽이다 — 트리가 한 바퀴
            // 돌았다고 유닛이 멈춰 서면 안 된다.
            m_tExecutionRequest.Reset();
            m_tExecutionRequest.pExecuteNode        = m_pRootTree->Root();
            m_tExecutionRequest.iExecuteInstance    = 0;
            m_tExecutionRequest.tSearchStart        = BTNodeIndex(0, 0);
            m_tExecutionRequest.eContinueWithResult = BT_RESULT::FAILED;
            m_tExecutionRequest.bTryNextChild       = false;
            m_bRequestedFlowUpdate = true;
        }
        else if (bOutOfNodes)
        {
            StopTree("out of nodes");
        }
    }

    // 검색이 모아둔 보조 노드 변경을 실제로 적용한다.
    //
    // 뗄 것부터 붙일 것 순으로 한다. 반대로 하면 같은 노드를 뗐다 붙이는
    // 경우(가지에 그대로 남는 데코레이터)에 관찰이 잠깐 끊겼다 다시 걸려,
    // 그 사이에 온 블랙보드 변경을 통째로 놓친다.
    void BehaviorTreeComponent::ApplySearchData(const BTNode* pNewActiveNode)
    {
        for (const BTSearchUpdate& tUpdate : m_tSearchData.vecPendingUpdates)
        {
            if (tUpdate.eMode != BTSearchUpdate::MODE::REMOVE)
                continue;
            if (tUpdate.iInstance >= m_vecInstanceStack.size())
                continue;

            BehaviorTreeInstance& tInst = m_vecInstanceStack[tUpdate.iInstance];
            if (!tInst.HasActiveAux(tUpdate.pAuxNode))
                continue;

            tInst.RemoveActiveAux(tUpdate.pAuxNode);
            uint8_t* pMem = GetNodeMemory(tUpdate.pAuxNode, tUpdate.iInstance);
            tUpdate.pAuxNode->WrappedOnCeaseRelevant(*this, pMem);
        }

        for (const BTSearchUpdate& tUpdate : m_tSearchData.vecPendingUpdates)
        {
            if (tUpdate.eMode != BTSearchUpdate::MODE::ADD)
                continue;
            if (tUpdate.iInstance >= m_vecInstanceStack.size())
                continue;

            BehaviorTreeInstance& tInst = m_vecInstanceStack[tUpdate.iInstance];
            if (tInst.HasActiveAux(tUpdate.pAuxNode))
                continue;

            tInst.AddActiveAux(tUpdate.pAuxNode);
            uint8_t* pMem = GetNodeMemory(tUpdate.pAuxNode, tUpdate.iInstance);
            tUpdate.pAuxNode->WrappedOnBecomeRelevant(*this, pMem);
        }

        m_tSearchData.vecPendingUpdates.clear();

        if (!m_vecInstanceStack.empty())
            m_vecInstanceStack[m_iActiveInstanceIdx].pActiveNode = pNewActiveNode;
    }

    // 이 노드보다 우선순위가 낮은 보조 노드를 전부 뗄 예약을 건다.
    // 언리얼 UnregisterAuxNodesUpTo 그대로다.
    void BehaviorTreeComponent::UnregisterAuxNodesUpTo(const BTNodeIndex& tIndex)
    {
        for (size_t i = 0; i < m_vecInstanceStack.size(); ++i)
        {
            for (const BTAuxiliaryNode* pAux : m_vecInstanceStack[i].vecActiveAux)
            {
                const BTNodeIndex tAuxIdx(static_cast<uint16_t>(i), pAux->GetExecutionIndex());
                if (tIndex.TakesPriorityOver(tAuxIdx))
                {
                    m_tSearchData.AddUniqueUpdate(
                        { pAux, static_cast<uint16_t>(i), BTSearchUpdate::MODE::REMOVE });
                }
            }
        }
    }

    void BehaviorTreeComponent::UnregisterAuxNodesInBranch(const BTCompositeNode* pNode,
                                                           uint16_t iInstance)
    {
        if (!pNode || iInstance >= m_vecInstanceStack.size())
            return;

        const BTNodeIndexRange tRange(
            BTNodeIndex(iInstance, pNode->GetExecutionIndex()),
            BTNodeIndex(iInstance, pNode->GetLastExecutionIndex()));

        for (const BTAuxiliaryNode* pAux : m_vecInstanceStack[iInstance].vecActiveAux)
        {
            const BTNodeIndex tAuxIdx(iInstance, pAux->GetExecutionIndex());
            if (tRange.Contains(tAuxIdx))
            {
                m_tSearchData.AddUniqueUpdate(
                    { pAux, iInstance, BTSearchUpdate::MODE::REMOVE });
            }
        }
    }

    // ====================================================================
    //  태스크 실행 · 종료
    // ====================================================================

    void BehaviorTreeComponent::ExecuteTask(const BTTaskNode* pTask)
    {
        if (!pTask || m_vecInstanceStack.empty())
            return;

        BehaviorTreeInstance& tInst = m_vecInstanceStack[m_iActiveInstanceIdx];

        // 태스크에 붙은 서비스를 켠다. 검색 갱신을 거치지 않는 것은
        // 언리얼과 같다 — 이 서비스들은 태스크와 수명이 정확히 같다.
        for (const BTService* pSvc : pTask->GetServices())
        {
            tInst.AddActiveAux(pSvc);
            pSvc->WrappedOnBecomeRelevant(*this, GetNodeMemory(pSvc, m_iActiveInstanceIdx));
        }

        tInst.pActiveNode = pTask;
        tInst.eActiveType = BT_ACTIVE::ACTIVE_TASK;

        uint8_t* pMem = GetNodeMemory(pTask, m_iActiveInstanceIdx);
        const BT_RESULT eResult = pTask->WrappedExecuteTask(*this, pMem);

        // ExecuteTask 안에서 FinishLatentTask 를 불렀으면 활성 노드가 이미
        // 바뀌어 있다 — 그때는 두 번 알리지 않는다.
        if (eResult != BT_RESULT::IN_PROGRESS && GetActiveNode() == pTask)
            OnTaskFinished(pTask, eResult);
    }

    void BehaviorTreeComponent::AbortCurrentTask()
    {
        if (m_vecInstanceStack.empty())
            return;

        BehaviorTreeInstance& tInst = m_vecInstanceStack[m_iActiveInstanceIdx];
        if (tInst.eActiveType != BT_ACTIVE::ACTIVE_TASK || !tInst.pActiveNode)
            return;

        const BTTaskNode* pTask = static_cast<const BTTaskNode*>(tInst.pActiveNode);
        tInst.eActiveType = BT_ACTIVE::ABORTING_TASK;

        uint8_t* pMem = GetNodeMemory(pTask, m_iActiveInstanceIdx);
        const BT_RESULT eResult = pTask->WrappedAbortTask(*this, pMem);

        if (eResult == BT_RESULT::IN_PROGRESS)
        {
            // 정리에 시간이 걸린다 — 끝날 때까지 트리를 멈춰 둔다.
            m_bWaitingForLatentAbort = true;
            return;
        }

        OnTaskFinished(pTask, BT_RESULT::ABORTED);
    }

    void BehaviorTreeComponent::OnTaskFinished(const BTTaskNode* pTask, BT_RESULT eResult)
    {
        if (!pTask || m_vecInstanceStack.empty())
            return;

        const int iInstance = FindInstanceContainingNode(pTask);
        if (iInstance < 0)
            return;

        BehaviorTreeInstance& tInst = m_vecInstanceStack[iInstance];
        const uint16_t iIdx = static_cast<uint16_t>(iInstance);

        // 태스크에 붙은 서비스를 거둔다.
        for (const BTService* pSvc : pTask->GetServices())
        {
            if (!tInst.HasActiveAux(pSvc))
                continue;

            tInst.RemoveActiveAux(pSvc);
            pSvc->WrappedOnCeaseRelevant(*this, GetNodeMemory(pSvc, iIdx));
        }

        pTask->WrappedOnTaskFinished(*this, GetNodeMemory(pTask, iIdx), eResult);

        tInst.eActiveType = BT_ACTIVE::INACTIVE_TASK;

        if (eResult == BT_RESULT::ABORTED)
        {
            // 중단은 누군가 더 급한 것을 요청해서 일어난 것이다. 그 요청이
            // 아직 m_tExecutionRequest 에 있으므로 여기서 새로 걸지 않는다.
            m_bWaitingForLatentAbort = false;
            m_bRequestedFlowUpdate   = true;
            return;
        }

        // 정상 종료 — 부모가 다음 자식을 고른다.
        RequestExecution(eResult);
    }

    // ====================================================================
    //  조회
    // ====================================================================

    uint8_t* BehaviorTreeComponent::GetNodeMemory(const BTNode* pNode, uint16_t iInstance)
    {
        if (!pNode || iInstance >= m_vecInstanceStack.size())
            return nullptr;

        BehaviorTreeInstance& tInst = m_vecInstanceStack[iInstance];
        if (pNode->GetMemoryOffset() >= tInst.vecMemory.size())
            return nullptr;

        return tInst.vecMemory.data() + pNode->GetMemoryOffset();
    }

    const uint8_t* BehaviorTreeComponent::GetNodeMemory(const BTNode* pNode, uint16_t iInstance) const
    {
        return const_cast<BehaviorTreeComponent*>(this)->GetNodeMemory(pNode, iInstance);
    }

    const BTNode* BehaviorTreeComponent::GetActiveNode() const
    {
        if (m_vecInstanceStack.empty())
            return nullptr;
        return m_vecInstanceStack[m_iActiveInstanceIdx].pActiveNode;
    }

    BTNodeIndex BehaviorTreeComponent::ActiveNodeIndex() const
    {
        const BTNode* pActive = GetActiveNode();
        if (!pActive)
            return BTNodeIndex();

        return BTNodeIndex(m_iActiveInstanceIdx, pActive->GetExecutionIndex());
    }

    // 노드가 어느 인스턴스에 사는가. 트리 에셋 포인터로 찾는다 — 같은
    // 트리를 서브트리로 두 번 밀어 넣으면 애매해지지만, 그때는 활성
    // 인스턴스를 먼저 본다.
    int BehaviorTreeComponent::FindInstanceContainingNode(const BTNode* pNode) const
    {
        if (!pNode)
            return -1;

        const BehaviorTree* pTree = pNode->GetTreeAsset();

        if (m_iActiveInstanceIdx < m_vecInstanceStack.size()
            && m_vecInstanceStack[m_iActiveInstanceIdx].pTree == pTree)
            return static_cast<int>(m_iActiveInstanceIdx);

        for (size_t i = 0; i < m_vecInstanceStack.size(); ++i)
        {
            if (m_vecInstanceStack[i].pTree == pTree)
                return static_cast<int>(i);
        }

        return -1;
    }

    // 언리얼 IsExecutingBranch 그대로다. 활성 노드가 이 노드의 가지 구간
    // 안에 있는가를 ExecutionIndex 비교 둘로 답한다.
    bool BehaviorTreeComponent::IsExecutingBranch(const BTNode* pNode, int iChildIndex) const
    {
        const int iInstance = FindInstanceContainingNode(pNode);
        if (iInstance < 0 || !m_vecInstanceStack[iInstance].pActiveNode)
            return false;

        const BehaviorTreeInstance& tInst = m_vecInstanceStack[iInstance];
        if (pNode == tInst.pRoot || pNode == tInst.pActiveNode)
            return true;

        const BTCompositeNode* pParent = pNode->GetParentNode();
        if (!pParent)
            return false;

        const uint16_t iActiveExec = tInst.pActiveNode->GetExecutionIndex();
        const uint16_t iNextChild  = pParent->GetChildExecutionIndex(iChildIndex + 1, true);

        return iActiveExec >= pNode->GetExecutionIndex() && iActiveExec < iNextChild;
    }

    // ---- 관찰 배선 --------------------------------------------------------
    // 데코레이터가 블랙보드를 직접 붙잡지 않고 여기를 거치는 이유: 통지가
    // 왔을 때 곧바로 ConditionalFlowAbort 로 이어져야 하고, 그 배선이
    // 한 군데 있어야 "무엇이 트리를 깨우는가" 를 한 곳에서 읽을 수 있다.

    void BehaviorTreeComponent::RegisterKeyObserver(BBKey iKey, const BTDecorator* pDecorator)
    {
        BlackboardComponent* pBB = GetBlackboardComponent();
        if (!pBB || !pDecorator)
            return;

        pBB->RegisterObserver(iKey, pDecorator,
            [this, pDecorator](BlackboardComponent&, BBKey) -> BB_NOTIFY
            {
                pDecorator->ConditionalFlowAbort(*this);
                return BB_NOTIFY::CONTINUE;
            });
    }

    void BehaviorTreeComponent::UnregisterKeyObservers(const BTDecorator* pDecorator)
    {
        if (BlackboardComponent* pBB = GetBlackboardComponent())
            pBB->UnregisterFrom(pDecorator);
    }

    // ---- 디버그 뷰 --------------------------------------------------------

    void BehaviorTreeComponent::DescribeActivePath(std::vector<std::string>& vecOut) const
    {
        vecOut.clear();
        if (m_vecInstanceStack.empty())
            return;

        for (size_t i = 0; i < m_vecInstanceStack.size(); ++i)
        {
            const BehaviorTreeInstance& tInst = m_vecInstanceStack[i];
            if (!tInst.pActiveNode)
                continue;

            // 활성 노드에서 뿌리까지 부모를 타고 올라간 뒤 뒤집는다.
            std::vector<std::string> vecUp;
            for (const BTNode* p = tInst.pActiveNode; p; p = p->GetParentNode())
                vecUp.push_back(p->GetNodeName());

            for (size_t j = vecUp.size(); j-- > 0; )
                vecOut.push_back(std::string(vecUp.size() - 1 - j + i * 2, ' ') + vecUp[j]);
        }
    }

    const std::string& BehaviorTreeComponent::GetActiveTaskName() const
    {
        if (m_vecInstanceStack.empty())
            return g_strEmptyBTC;

        const BehaviorTreeInstance& tInst = m_vecInstanceStack[m_iActiveInstanceIdx];
        if (tInst.eActiveType != BT_ACTIVE::ACTIVE_TASK || !tInst.pActiveNode)
            return g_strEmptyBTC;

        return tInst.pActiveNode->GetNodeName();
    }
}
