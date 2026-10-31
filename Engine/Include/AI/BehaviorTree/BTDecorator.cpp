#include "BTDecorator.h"
#include "BTConfig.h"
#include "BehaviorTree.h"
#include "BehaviorTreeComponent.h"

namespace Engine
{
    // ---- BTDecorator ------------------------------------------------------

    bool BTDecorator::WrappedCanExecute(BehaviorTreeComponent& tOwner, const uint8_t* pMemory) const
    {
        const bool bRaw = CalculateRawConditionValue(tOwner, pMemory);
        return m_bInverseCondition ? !bRaw : bRaw;
    }

    bool BTDecorator::Configure(const BTConfig& tCfg, BehaviorTree& tTree)
    {
        m_bInverseCondition = tCfg.GetBool("inverse", false);

        const std::string strAbort = tCfg.GetString("abort", "none");
        if      (strAbort == "lower" || strAbort == "lowerpriority") m_eFlowAbortMode = BT_ABORT::LOWER_PRIORITY;
        else if (strAbort == "self")                                 m_eFlowAbortMode = BT_ABORT::SELF;
        else if (strAbort == "both")                                 m_eFlowAbortMode = BT_ABORT::BOTH;
        else                                                         m_eFlowAbortMode = BT_ABORT::NONE;

        // 관찰할 것이 있을 때만 등록·해제 통지를 켠다. NONE 인 데코레이터는
        // 문지기일 뿐이라 가지에 붙는 순간을 알 이유가 없다.
        const bool bObserving = (m_eFlowAbortMode != BT_ABORT::NONE);
        m_bNotifyBecomeRelevant = bObserving;
        m_bNotifyCeaseRelevant  = bObserving;

        return true;
    }

    void BTDecorator::DescribeProperties(std::vector<BTNodeProperty>& vecOut) const
    {
        BTNode::DescribeProperties(vecOut);
        vecOut.push_back(BTNodeProperty::Flag("inverse", false));
        // 이름은 Configure 가 읽는 문자열 그대로다 — "lowerpriority" 도
        // 받지만 파일에 적히는 것은 짧은 쪽이라 그것만 고르게 한다.
        vecOut.push_back(BTNodeProperty::Choice("abort", "none",
                                                { "none", "self", "lower", "both" }));
    }

    void BTDecorator::OnBecomeRelevant(BehaviorTreeComponent& tOwner, uint8_t*) const
    {
        if (m_eFlowAbortMode == BT_ABORT::NONE)
            return;

        std::vector<BBKey> vecKeys;
        GatherObservedKeys(vecKeys);

        for (BBKey iKey : vecKeys)
            tOwner.RegisterKeyObserver(iKey, this);
    }

    void BTDecorator::OnCeaseRelevant(BehaviorTreeComponent& tOwner, uint8_t*) const
    {
        // 가지에서 빠지면 관찰을 통째로 거둔다. 이것을 빠뜨리면 활성이
        // 아닌 데코레이터가 계속 트리를 깨워, 아무도 서 있지 않은 가지가
        // 실행을 요청하는 상태가 된다.
        tOwner.UnregisterKeyObservers(this);
    }

    // 관찰 중 조건이 뒤집혔을 때 실행 엔진을 두드린다.
    // 언리얼 UBTDecorator::ConditionalFlowAbort 를 그대로 옮긴 것이다.
    //
    // 여기가 이 프레임워크 전체에서 가장 중요한 열 줄이다. 조건이 참이
    // 되었으면 "나는 지금 돌고 있는 것보다 급하다" 는 뜻이라 낮은 우선순위를
    // 자르고 들어오고, 거짓이 되었으면 "내 가지는 더 이상 유효하지 않다" 는
    // 뜻이라 자기 가지를 자른다.
    void BTDecorator::ConditionalFlowAbort(BehaviorTreeComponent& tOwner) const
    {
        if (m_eFlowAbortMode == BT_ABORT::NONE)
            return;

        BTCompositeNode* pParent = GetParentNode();
        if (!pParent)
            return;

        const int iInstance = tOwner.FindInstanceContainingNode(pParent);
        if (iInstance < 0)
            return;

        const uint8_t* pMemory = tOwner.GetNodeMemory(this, static_cast<uint16_t>(iInstance));
        const bool bPass = WrappedCanExecute(tOwner, pMemory);
        const bool bExecutingBranch = tOwner.IsExecutingBranch(this, GetChildIndex());

        if (bPass)
        {
            // 조건이 참이 되었다. 내 가지가 아직 안 돌고 있고 LOWER_PRIORITY
            // 를 켰으면, 지금 돌고 있는 더 낮은 우선순위를 자르고 들어온다.
            if (!bExecutingBranch
                && (m_eFlowAbortMode == BT_ABORT::LOWER_PRIORITY
                    || m_eFlowAbortMode == BT_ABORT::BOTH))
            {
                tOwner.RequestExecution(this);
            }
        }
        else
        {
            // 조건이 거짓이 되었다. 내 가지가 돌고 있고 SELF 를 켰으면
            // 그것을 자르고 오른쪽 형제로 넘어간다.
            if (bExecutingBranch
                && (m_eFlowAbortMode == BT_ABORT::SELF
                    || m_eFlowAbortMode == BT_ABORT::BOTH))
            {
                tOwner.RequestExecution(BT_RESULT::FAILED);
            }
        }
    }

    // ---- BTDecorator_Blackboard -------------------------------------------

    bool BTDecorator_Blackboard::Configure(const BTConfig& tCfg, BehaviorTree& tTree)
    {
        if (!BTDecorator::Configure(tCfg, tTree))
            return false;

        const std::string strKey = tCfg.GetString("key", "");
        if (strKey.empty())
            return false;

        m_iKey = tTree.BBData().GetKeyID(strKey);
        if (m_iKey == kInvalidBBKey)
            return false;

        const std::string strOp = tCfg.GetString("op", "isSet");
        if      (strOp == "isSet")    m_eOp = OP::IS_SET;
        else if (strOp == "isNotSet") m_eOp = OP::IS_NOT_SET;
        else if (strOp == "==")       m_eOp = OP::EQUAL;
        else if (strOp == "!=")       m_eOp = OP::NOT_EQUAL;
        else if (strOp == "<")        m_eOp = OP::LESS;
        else if (strOp == "<=")       m_eOp = OP::LESS_EQUAL;
        else if (strOp == ">")        m_eOp = OP::GREATER;
        else if (strOp == ">=")       m_eOp = OP::GREATER_EQUAL;
        else if (strOp == "isTrue")   m_eOp = OP::IS_TRUE;
        else if (strOp == "isFalse")  m_eOp = OP::IS_FALSE;
        else return false;

        m_fOperand = tCfg.GetFloat("value", 0.f);

        if (m_strNodeName == "Blackboard")
            m_strNodeName = strKey + " " + strOp;

        return true;
    }

    void BTDecorator_Blackboard::DescribeProperties(std::vector<BTNodeProperty>& vecOut) const
    {
        BTDecorator::DescribeProperties(vecOut);
        vecOut.push_back(BTNodeProperty::BlackboardKey("key"));
        vecOut.push_back(BTNodeProperty::Choice("op", "isSet",
            { "isSet", "isNotSet", "==", "!=", "<", "<=", ">", ">=", "isTrue", "isFalse" }));
        // 숫자 비교일 때만 쓰인다. 나머지 op 에서는 읽히지 않는다.
        vecOut.push_back(BTNodeProperty::Number("value", "0"));
    }

    void BTDecorator_Blackboard::GatherObservedKeys(std::vector<BBKey>& vecOut) const
    {
        if (m_iKey != kInvalidBBKey)
            vecOut.push_back(m_iKey);
    }

    bool BTDecorator_Blackboard::CalculateRawConditionValue(BehaviorTreeComponent& tOwner,
                                                            const uint8_t*) const
    {
        const BlackboardComponent* pBB = tOwner.GetBlackboardComponent();
        if (!pBB || m_iKey == kInvalidBBKey)
            return false;

        switch (m_eOp)
        {
        case OP::IS_SET:     return pBB->IsSet(m_iKey);
        case OP::IS_NOT_SET: return !pBB->IsSet(m_iKey);
        case OP::IS_TRUE:    return pBB->GetBool(m_iKey);
        case OP::IS_FALSE:   return !pBB->GetBool(m_iKey);
        default: break;
        }

        // 숫자 비교. INT 든 FLOAT 든 float 로 견준다 — 트리 데이터에서
        // 온 값이라 정밀도가 문제 되는 자리가 아니다.
        const BB_TYPE eType = pBB->Data() ? pBB->Data()->GetKeyType(m_iKey) : BB_TYPE::NONE;
        const float fValue = (eType == BB_TYPE::INT)
            ? static_cast<float>(pBB->GetInt(m_iKey))
            : pBB->GetFloat(m_iKey);

        switch (m_eOp)
        {
        case OP::EQUAL:         return fValue == m_fOperand;
        case OP::NOT_EQUAL:     return fValue != m_fOperand;
        case OP::LESS:          return fValue <  m_fOperand;
        case OP::LESS_EQUAL:    return fValue <= m_fOperand;
        case OP::GREATER:       return fValue >  m_fOperand;
        case OP::GREATER_EQUAL: return fValue >= m_fOperand;
        default:                return false;
        }
    }
}
