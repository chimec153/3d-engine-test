#include "BTCompositeNode.h"
#include "BTTaskNode.h"
#include "BTDecorator.h"
#include "BTService.h"
#include "BehaviorTreeComponent.h"

namespace Engine
{
    BTNode* BTCompositeChild::ChildNode() const
    {
        if (pChildComposite)
            return static_cast<BTNode*>(pChildComposite);
        return static_cast<BTNode*>(pChildTask);
    }

    // ---- 조립 -------------------------------------------------------------

    int BTCompositeNode::AddChildComposite(BTCompositeNode* pChild)
    {
        BTCompositeChild tChild;
        tChild.pChildComposite = pChild;
        m_vecChildren.push_back(tChild);
        return static_cast<int>(m_vecChildren.size()) - 1;
    }

    int BTCompositeNode::AddChildTask(BTTaskNode* pChild)
    {
        BTCompositeChild tChild;
        tChild.pChildTask = pChild;
        m_vecChildren.push_back(tChild);
        return static_cast<int>(m_vecChildren.size()) - 1;
    }

    void BTCompositeNode::AddDecorator(int iChildIndex, BTDecorator* pDecorator)
    {
        if (iChildIndex < 0 || iChildIndex >= GetChildrenNum() || !pDecorator)
            return;

        pDecorator->SetChildIndex(iChildIndex);
        m_vecChildren[iChildIndex].vecDecorators.push_back(pDecorator);
    }

    void BTCompositeNode::AddService(BTService* pService)
    {
        if (pService)
            m_vecServices.push_back(pService);
    }

    BTNode* BTCompositeNode::GetChildNode(int i) const
    {
        if (i < 0 || i >= GetChildrenNum())
            return nullptr;
        return m_vecChildren[i].ChildNode();
    }

    // ---- 문지기 -----------------------------------------------------------
    // 자식 하나에 걸린 데코레이터는 전부 통과해야 한다 (AND).
    //
    // 언리얼은 여기에 DecoratorOps 로 AND/OR/NOT 트리를 세울 수 있지만
    // 그건 에디터에서 손으로 엮는 고급 기능이고, 실무에서 쓰이는 것은
    // AND + 개별 반전(IsInversed)이다. 그 둘만 옮겼다 — 안 쓰는 것을
    // 미리 두면 실제로 무엇이 필요한지가 흐려진다.
    bool BTCompositeNode::DoDecoratorsAllowExecution(BehaviorTreeComponent& tOwner,
                                                     uint16_t iInstance, int iChildIndex) const
    {
        if (iChildIndex < 0 || iChildIndex >= GetChildrenNum())
            return false;

        const BTCompositeChild& tChild = m_vecChildren[iChildIndex];
        for (const BTDecorator* pDec : tChild.vecDecorators)
        {
            const uint8_t* pMemory = tOwner.GetNodeMemory(pDec, iInstance);
            if (!pDec->WrappedCanExecute(tOwner, pMemory))
                return false;
        }

        return true;
    }

    void BTCompositeNode::InitializeMemory(BehaviorTreeComponent&, uint8_t* pMemory,
                                           BT_MEM_INIT) const
    {
        if (pMemory)
            reinterpret_cast<MEMORY*>(pMemory)->iCurrentChild = BTSpecialChild::NOT_INITIALIZED;
    }

    // 언리얼 GetMatchingChildIndex 그대로다.
    //
    // 데코레이터가 "내 가지로 오라" 고 했을 때, 뿌리에서 그 데코레이터까지
    // 내려가려면 매 단계에서 어느 자식으로 꺾어야 하는지를 알아야 한다.
    // ExecutionIndex 가 DFS 순서라 자식 가지들이 연속 구간을 이루므로,
    // 목표 번호보다 처음으로 큰 자식을 찾아 그 앞이 답이다.
    int BTCompositeNode::GetMatchingChildIndex(uint16_t iInstance, const BTNodeIndex& tIndex) const
    {
        if (tIndex.iInstance != iInstance)
            return BTSpecialChild::RETURN_TO_PARENT;

        for (int i = 0; i < GetChildrenNum(); ++i)
        {
            if (GetChildExecutionIndex(i, true) > tIndex.iExecution)
                return (i > 0) ? (i - 1) : 0;
        }

        return GetChildrenNum() - 1;
    }

    int BTCompositeNode::GetChildIndexOf(const BTNode* pChild) const
    {
        for (int i = 0; i < GetChildrenNum(); ++i)
        {
            if (m_vecChildren[i].ChildNode() == pChild)
                return i;
        }
        return BTSpecialChild::NOT_INITIALIZED;
    }

    uint16_t BTCompositeNode::GetChildExecutionIndex(int iChildIndex, bool bFirstNode) const
    {
        // 범위 밖이면 이 가지의 끝 다음을 가리킨다 — abort 구간의 상한으로 쓰인다.
        if (iChildIndex >= GetChildrenNum())
            return GetLastExecutionIndex() + 1;

        if (iChildIndex < 0)
            return GetExecutionIndex();

        const BTCompositeChild& tChild = m_vecChildren[iChildIndex];

        // 데코레이터가 있으면 그것이 자식 가지의 첫 노드다. 이 구분이
        // 중요한 이유: LOWER_PRIORITY abort 는 "그 데코레이터 자신부터"
        // 검색을 시작해야 하고, 자식 태스크부터 시작하면 데코레이터를
        // 건너뛰어 조건을 안 보고 들어간다.
        if (bFirstNode && !tChild.vecDecorators.empty())
            return tChild.vecDecorators[0]->GetExecutionIndex();

        BTNode* pNode = tChild.ChildNode();
        return pNode ? pNode->GetExecutionIndex() : GetLastExecutionIndex() + 1;
    }

    // ---- Selector ---------------------------------------------------------
    // 언리얼 BTComposite_Selector.cpp 그대로다. 실패하면 다음 자식,
    // 성공하면 부모로.
    int BTComposite_Selector::GetNextChildHandler(int iPrevChild, BT_RESULT eLastResult) const
    {
        int iNext = BTSpecialChild::RETURN_TO_PARENT;

        if (iPrevChild == BTSpecialChild::NOT_INITIALIZED)
            iNext = 0;
        else if (eLastResult == BT_RESULT::FAILED && (iPrevChild + 1) < GetChildrenNum())
            iNext = iPrevChild + 1;

        return iNext;
    }

    // ---- Sequence ---------------------------------------------------------
    // 성공하면 다음 자식, 실패하면 부모로. Selector 의 거울이다.
    int BTComposite_Sequence::GetNextChildHandler(int iPrevChild, BT_RESULT eLastResult) const
    {
        int iNext = BTSpecialChild::RETURN_TO_PARENT;

        if (iPrevChild == BTSpecialChild::NOT_INITIALIZED)
            iNext = 0;
        else if (eLastResult == BT_RESULT::SUCCEEDED && (iPrevChild + 1) < GetChildrenNum())
            iNext = iPrevChild + 1;

        return iNext;
    }

    // ---- SimpleParallel ---------------------------------------------------
    // 자식이 정확히 둘이다: 0 = 주 태스크, 1 = 주 태스크가 도는 동안 함께
    // 도는 가지. 언리얼과 달리 완전한 병렬 실행은 아니고(활성 태스크는
    // 여전히 하나), 배경 가지는 주 태스크가 끝나면 함께 끝난다.
    //
    // 이 게임에서 이것이 필요한 자리는 "걸어가면서 주변을 살핀다" 다 —
    // 서비스로도 되지만, 배경 쪽이 태스크를 돌려야 하면 이쪽이어야 한다.
    int BTComposite_SimpleParallel::GetNextChildHandler(int iPrevChild, BT_RESULT eLastResult) const
    {
        if (iPrevChild == BTSpecialChild::NOT_INITIALIZED)
            return 0;

        // 주 태스크가 끝났으면 이 노드도 끝난다 — 배경 가지가 뭘 하든.
        return BTSpecialChild::RETURN_TO_PARENT;
    }
}
