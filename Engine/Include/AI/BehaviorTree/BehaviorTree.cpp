#include "BehaviorTree.h"
#include "BTTaskNode.h"
#include "BTDecorator.h"
#include "BTService.h"

namespace Engine
{
    namespace
    {
        // 노드 메모리는 8 바이트 정렬로 잡는다. 인스턴스 메모리 블록에
        // 구조체를 그대로 얹으므로(reinterpret_cast) 정렬이 어긋나면
        // x64 에서도 조용히 느려지고 타입에 따라서는 깨진다.
        uint16_t Align8(uint16_t i)
        {
            return static_cast<uint16_t>((i + 7u) & ~7u);
        }
    }

    void BehaviorTree::Initialize()
    {
        m_iInstanceMemorySize = 0;
        m_vecByExecIndex.clear();

        if (!m_pRoot)
            return;

        uint16_t iExecIndex    = 0;
        uint16_t iMemoryOffset = 0;

        InitializeNodeRecursive(m_pRoot, iExecIndex, iMemoryOffset, 0);

        m_iInstanceMemorySize = Align8(iMemoryOffset);
    }

    uint16_t BehaviorTree::ReserveMemory(BTNode* pNode, uint16_t& iMemoryOffset, uint16_t iExtra)
    {
        const uint16_t iOffset = Align8(iMemoryOffset);
        const uint16_t iSize   = static_cast<uint16_t>(pNode->GetInstanceMemorySize() + iExtra);
        iMemoryOffset = static_cast<uint16_t>(iOffset + iSize);
        return iOffset;
    }

    // DFS 전위 순회. 이 순서가 곧 우선순위다.
    //
    // 자식 하나마다 [데코레이터들] 다음에 [자식 노드] 순으로 번호가 붙는다.
    // 데코레이터가 자기가 지키는 자식보다 먼저 오는 것이 중요하다 —
    // LOWER_PRIORITY abort 가 "그 데코레이터 자신부터" 검색을 시작하는데,
    // 자식이 먼저면 데코레이터를 건너뛰어 조건을 안 보고 들어간다.
    void BehaviorTree::InitializeNodeRecursive(BTCompositeNode* pNode, uint16_t& iExecIndex,
                                               uint16_t& iMemoryOffset, uint8_t iDepth)
    {
        {
            const uint16_t iOffset = ReserveMemory(pNode, iMemoryOffset, 0);
            pNode->InitializeNode(pNode->GetParentNode(), iExecIndex, iOffset, iDepth);
            m_vecByExecIndex.push_back(pNode);
            ++iExecIndex;
        }

        // 이 복합 노드에 붙은 서비스. 보조 노드라 틱 시계 자리를 더 받는다.
        for (BTService* pService : pNode->GetServices())
        {
            const uint16_t iOffset = ReserveMemory(pService, iMemoryOffset,
                                                   pService->GetSpecialMemorySize());
            pService->SetTreeAsset(this);
            pService->InitializeNode(pNode, iExecIndex, iOffset, iDepth);
            m_vecByExecIndex.push_back(pService);
            ++iExecIndex;
        }

        for (int i = 0; i < pNode->GetChildrenNum(); ++i)
        {
            const BTCompositeChild& tChild = pNode->GetChild(i);

            // 문지기가 먼저다.
            for (BTDecorator* pDec : tChild.vecDecorators)
            {
                const uint16_t iOffset = ReserveMemory(pDec, iMemoryOffset,
                                                       pDec->GetSpecialMemorySize());
                pDec->SetTreeAsset(this);
                pDec->InitializeNode(pNode, iExecIndex, iOffset, iDepth);
                m_vecByExecIndex.push_back(pDec);
                ++iExecIndex;
            }

            if (tChild.pChildComposite)
            {
                tChild.pChildComposite->InitializeNode(pNode, iExecIndex,
                                                       0, static_cast<uint8_t>(iDepth + 1));
                InitializeNodeRecursive(tChild.pChildComposite, iExecIndex, iMemoryOffset,
                                        static_cast<uint8_t>(iDepth + 1));
            }
            else if (tChild.pChildTask)
            {
                BTTaskNode* pTask = tChild.pChildTask;
                const uint16_t iOffset = ReserveMemory(pTask, iMemoryOffset, 0);
                pTask->SetTreeAsset(this);
                pTask->InitializeNode(pNode, iExecIndex, iOffset,
                                      static_cast<uint8_t>(iDepth + 1));
                m_vecByExecIndex.push_back(pTask);
                ++iExecIndex;

                // 태스크에 붙은 서비스 — 그 태스크가 도는 동안에만 산다.
                for (BTService* pService : pTask->GetServices())
                {
                    const uint16_t iSvcOffset = ReserveMemory(pService, iMemoryOffset,
                                                              pService->GetSpecialMemorySize());
                    pService->SetTreeAsset(this);
                    pService->InitializeNode(pNode, iExecIndex, iSvcOffset,
                                             static_cast<uint8_t>(iDepth + 1));
                    m_vecByExecIndex.push_back(pService);
                    ++iExecIndex;
                }
            }
        }

        // 이 가지의 마지막 번호. 데코레이터가 "이 노드가 내 가지 안에
        // 있는가" 를 구간 하나로 묻게 해준다 (BTNodeIndexRange).
        pNode->SetLastExecutionIndex(static_cast<uint16_t>(iExecIndex - 1));
    }

    const BTNode* BehaviorTree::NodeByExecutionIndex(uint16_t i) const
    {
        return (i < m_vecByExecIndex.size()) ? m_vecByExecIndex[i] : nullptr;
    }
}
