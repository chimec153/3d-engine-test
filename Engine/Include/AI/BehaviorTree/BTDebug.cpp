#include "BTDebug.h"
#include "BehaviorTreeComponent.h"
#include "BTCompositeNode.h"
#include "BTTaskNode.h"
#include "BTDecorator.h"
#include "BTService.h"

// 포팅 6단계 — 디버그 뷰.
//
// 실행에는 아무것도 보태지 않는다. 트리 한 벌을 위에서 아래로 훑어 밖에서
// 그릴 수 있는 줄 목록으로 내놓는 것이 전부다. 실행 코드
// (BehaviorTreeComponent.cpp)와 파일을 나눈 것도 그래서다.
//
// 유니티 빌드라 익명 네임스페이스를 쓰지 않고 BTDbg_ 접두사를 붙였다.

namespace Engine
{
    // 활성 노드에서 뿌리로 올라가는 길에 이 노드가 있는가.
    // 트리가 수십 노드라 매번 훑어도 싸다 — 디버그 뷰에 색인을 만들 이유가 없다.
    static bool BTDbg_IsOnActivePath(const BTNode* pNode, const BTNode* pActive)
    {
        for (const BTNode* p = pActive; p; p = p->GetParentNode())
        {
            if (p == pNode)
                return true;
        }
        return false;
    }

    static std::string BTDbg_JoinRuntimeValues(const BehaviorTreeComponent& tOwner,
                                               const BTNode* pNode, uint16_t iInstance)
    {
        std::vector<std::string> vecValues;
        pNode->DescribeRuntimeValues(tOwner, tOwner.GetNodeMemory(pNode, iInstance), vecValues);

        std::string strOut;
        for (size_t i = 0; i < vecValues.size(); ++i)
        {
            if (i > 0)
                strOut += ", ";
            strOut += vecValues[i];
        }
        return strOut;
    }

    // 한 인스턴스를 훑는 동안 들고 다니는 것.
    struct BTDbgWalk
    {
        BehaviorTreeComponent*      pOwner    = nullptr;
        const BehaviorTreeInstance* pInst     = nullptr;
        std::vector<BTDebugRow>*    pOut      = nullptr;
        uint16_t                    iInstance = 0;
        // 활성 노드를 찍은 깊이. 서브트리가 여기에 이어붙는다.
        uint8_t                     iActiveDepth = 0;
    };

    // 찍은 줄의 번호를 돌려준다 — 그래프의 고리(iNode · iParent)를 그것으로 맨다.
    static uint16_t BTDbg_Emit(BTDbgWalk& tWalk, const BTNode* pNode, uint8_t iDepth,
                               BTDebugRow::KIND eKind)
    {
        BTDebugRow tRow;
        tRow.strName    = pNode->GetNodeName();
        tRow.iDepth     = iDepth;
        tRow.iInstance  = tWalk.iInstance;
        tRow.iExecution = pNode->GetExecutionIndex();
        tRow.eKind      = eKind;

        const uint8_t* pMemory = tWalk.pOwner->GetNodeMemory(pNode, tWalk.iInstance);

        if (eKind == BTDebugRow::KIND::DECORATOR || eKind == BTDebugRow::KIND::SERVICE)
        {
            // 보조 노드는 활성 가지에 붙어 있을 때만 뜻이 있다. 붙어 있는
            // 동안에만 데코레이터가 블랙보드를 관찰하고 서비스가 돈다.
            const BTAuxiliaryNode* pAux = static_cast<const BTAuxiliaryNode*>(pNode);
            tRow.eState = tWalk.pInst->HasActiveAux(pAux) ? BTDebugRow::STATE::OBSERVING
                                                          : BTDebugRow::STATE::IDLE;
        }
        else if (pNode == tWalk.pInst->pActiveNode)
        {
            tRow.eState         = BTDebugRow::STATE::ACTIVE;
            tWalk.iActiveDepth  = iDepth;
        }
        else if (BTDbg_IsOnActivePath(pNode, tWalk.pInst->pActiveNode))
        {
            tRow.eState = BTDebugRow::STATE::ON_PATH;
        }

        if (eKind == BTDebugRow::KIND::DECORATOR)
        {
            // 이 뷰에서 가장 값나가는 한 줄이다: "왜 저 가지로 안 가는가" 의 답이
            // 여기 있다. 조건은 순수 함수라 재는 것 자체가 트리를 건드리지 않는다.
            const BTDecorator* pDecorator = static_cast<const BTDecorator*>(pNode);
            tRow.strDetail = pDecorator->WrappedCanExecute(*tWalk.pOwner, pMemory)
                                 ? "pass" : "block";

            // 관찰하지 않는 데코레이터는 문지기일 뿐이라 지금 값이 바뀌어도
            // 트리를 깨우지 않는다 — 그 구분이 보여야 한다.
            if (pDecorator->GetFlowAbortMode() != BT_ABORT::NONE)
            {
                tRow.strDetail += " abort:";
                tRow.strDetail += DescribeAbortMode(pDecorator->GetFlowAbortMode());
            }
        }
        else
        {
            tRow.strDetail = BTDbg_JoinRuntimeValues(*tWalk.pOwner, pNode, tWalk.iInstance);
        }

        tWalk.pOut->push_back(std::move(tRow));
        return static_cast<uint16_t>(tWalk.pOut->size() - 1);
    }

    // 복합 노드 하나와 그 아래 전부. 그리는 차례가 곧 ExecutionIndex 차례이고,
    // 그래서 앞에 있는 줄이 더 급한 줄이다. 자기 줄 번호를 돌려준다.
    static uint16_t BTDbg_WalkComposite(BTDbgWalk& tWalk, const BTCompositeNode* pComposite,
                                        uint8_t iDepth, uint16_t iParentRow)
    {
        const uint16_t iSelf = BTDbg_Emit(tWalk, pComposite, iDepth,
                                          BTDebugRow::KIND::COMPOSITE);
        (*tWalk.pOut)[iSelf].iNode   = iSelf;
        (*tWalk.pOut)[iSelf].iParent = iParentRow;

        for (const BTService* pService : pComposite->GetServices())
        {
            const uint16_t iSvc = BTDbg_Emit(tWalk, pService, iDepth + 1,
                                             BTDebugRow::KIND::SERVICE);
            (*tWalk.pOut)[iSvc].iNode = iSelf;
        }

        const int iChildCount = pComposite->GetChildrenNum();
        for (int i = 0; i < iChildCount; ++i)
        {
            const BTCompositeChild& tChild = pComposite->GetChild(i);

            // 데코레이터를 자식보다 먼저 찍는다 — 글로 볼 때 문이 그 자식
            // 바로 위에 오는 것이 읽기 좋다. 자식의 줄 번호는 아직 모르므로
            // 자리만 기억해 두었다가 아래에서 되돌아와 맨다.
            const size_t iDecFirst = tWalk.pOut->size();
            for (const BTDecorator* pDecorator : tChild.vecDecorators)
                BTDbg_Emit(tWalk, pDecorator, iDepth + 1, BTDebugRow::KIND::DECORATOR);
            const size_t iDecEnd = tWalk.pOut->size();

            uint16_t iChildRow = BTDebugRow::INVALID;

            if (tChild.pChildComposite)
            {
                iChildRow = BTDbg_WalkComposite(tWalk, tChild.pChildComposite,
                                                iDepth + 1, iSelf);
            }
            else if (tChild.pChildTask)
            {
                iChildRow = BTDbg_Emit(tWalk, tChild.pChildTask, iDepth + 1,
                                       BTDebugRow::KIND::TASK);
                (*tWalk.pOut)[iChildRow].iNode   = iChildRow;
                (*tWalk.pOut)[iChildRow].iParent = iSelf;

                for (const BTService* pService : tChild.pChildTask->GetServices())
                {
                    const uint16_t iSvc = BTDbg_Emit(tWalk, pService, iDepth + 2,
                                                     BTDebugRow::KIND::SERVICE);
                    (*tWalk.pOut)[iSvc].iNode = iChildRow;
                }
            }

            for (size_t k = iDecFirst; k < iDecEnd; ++k)
                (*tWalk.pOut)[k].iNode = iChildRow;
        }

        return iSelf;
    }

    void BehaviorTreeComponent::DescribeTree(std::vector<BTDebugRow>& vecOut)
    {
        vecOut.clear();

        uint8_t iBaseDepth = 0;
        for (size_t i = 0; i < m_vecInstanceStack.size(); ++i)
        {
            const BehaviorTreeInstance& tInstance = m_vecInstanceStack[i];
            if (!tInstance.pRoot)
                continue;

            BTDbgWalk tWalk;
            tWalk.pOwner       = this;
            tWalk.pInst        = &tInstance;
            tWalk.pOut         = &vecOut;
            tWalk.iInstance    = static_cast<uint16_t>(i);
            tWalk.iActiveDepth = iBaseDepth;

            BTDbg_WalkComposite(tWalk, tInstance.pRoot, iBaseDepth, BTDebugRow::INVALID);

            // 서브트리는 자기를 띄운 RunBehavior 태스크 아래에 이어 그린다.
            // 서브트리가 도는 동안 그 태스크가 곧 부모 인스턴스의 활성 노드다.
            iBaseDepth = static_cast<uint8_t>(tWalk.iActiveDepth + 1);
        }
    }
}
