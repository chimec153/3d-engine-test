#pragma once

#include "BTNode.h"
#include "BlackboardComponent.h"

// 언리얼 UBTDecorator 에 해당한다. 이 프레임워크에서 가장 중요한 파일이다.

namespace Engine
{
    // 가지로 들어가는 문에 걸린 조건.
    //
    // 문지기 노릇만 하면 매 프레임 뿌리부터 다시 도는 것과 다를 바 없다.
    // 언리얼 BT 를 언리얼답게 만드는 것은 **관찰**이다: 데코레이터가 활성
    // 가지에 붙어 있는 동안 블랙보드 키를 지켜보다가, 조건의 참/거짓이
    // 뒤집히는 순간 실행 엔진에 재검색을 요청한다.
    //
    //   BT_ABORT::LOWER_PRIORITY — 조건이 참이 되면, 나보다 오른쪽에서
    //       돌고 있는 태스크를 잘라내고 내 가지로 온다.
    //       ("일하다가 목이 마르면 즉시 일을 놓는다")
    //
    //   BT_ABORT::SELF — 조건이 거짓이 되면, 내 가지에서 돌고 있는 것을
    //       잘라내고 오른쪽으로 넘어간다.
    //       ("물을 다 마셨으면 물 가지를 떠난다")
    //
    // 우선순위 비교는 ExecutionIndex 하나로 한다 (BTNodeIndex::TakesPriorityOver).
    // 트리 그림에서 왼쪽에 있으면 급한 것이다 — 그게 전부다.
    class ENGINE_DLL BTDecorator : public BTAuxiliaryNode
    {
    public:
        BT_ABORT GetFlowAbortMode() const { return m_eFlowAbortMode; }
        bool     IsInversed() const { return m_bInverseCondition; }

        // 부모 복합 노드에서 이 데코레이터가 지키는 자식의 번호.
        int  GetChildIndex() const { return m_iChildIndex; }
        void SetChildIndex(int i) { m_iChildIndex = i; }

        // 문을 통과시킬 것인가. 반전(m_bInverseCondition)까지 적용한 값이다.
        bool WrappedCanExecute(BehaviorTreeComponent& tOwner, const uint8_t* pMemory) const;

        // 관찰 중 조건이 뒤집혔을 때 실행 엔진을 두드린다. 언리얼
        // UBTDecorator::ConditionalFlowAbort 를 그대로 옮긴 것이다.
        void ConditionalFlowAbort(BehaviorTreeComponent& tOwner) const;

        virtual bool Configure(const BTConfig& tCfg, BehaviorTree& tTree) override;
        virtual void DescribeProperties(std::vector<BTNodeProperty>& vecOut) const override;

    protected:
        // 파생이 구현하는 조건. 반전은 여기서 신경 쓰지 않는다.
        virtual bool CalculateRawConditionValue(BehaviorTreeComponent& tOwner,
                                                const uint8_t* pMemory) const = 0;

        // 관찰할 블랙보드 키를 여기서 등록한다. 가지에 붙는 순간 불린다.
        // 파생이 재정의하지 않으면 관찰하지 않는다 — 그때 이 데코레이터는
        // 진입할 때 한 번만 재는 평범한 문지기다.
        virtual void OnBecomeRelevant(BehaviorTreeComponent& tOwner, uint8_t* pMemory) const override;
        virtual void OnCeaseRelevant(BehaviorTreeComponent& tOwner, uint8_t* pMemory) const override;

        // 파생이 관찰하고 싶은 키를 여기에 채운다.
        virtual void GatherObservedKeys(std::vector<BBKey>& vecOut) const {}

        BT_ABORT m_eFlowAbortMode    = BT_ABORT::NONE;
        bool     m_bInverseCondition = false;

    private:
        int      m_iChildIndex       = 0;
    };

    // 블랙보드 키 하나를 보는 흔한 데코레이터. 언리얼
    // UBTDecorator_Blackboard 에 해당하고, 게임 쪽 데코레이터 대부분은
    // 이것으로 충분하다 — 조건을 코드로 쓰는 대신 서비스가 블랙보드에
    // 답을 올려두고 여기서 비교만 한다.
    class ENGINE_DLL BTDecorator_Blackboard : public BTDecorator
    {
    public:
        enum class OP : uint8_t
        {
            IS_SET,         // 값이 있다
            IS_NOT_SET,     // 값이 없다
            EQUAL,          // == fOperand / iOperand
            NOT_EQUAL,
            LESS,           // <  fOperand
            LESS_EQUAL,
            GREATER,        // >  fOperand
            GREATER_EQUAL,
            IS_TRUE,        // BOOL 전용
            IS_FALSE,
        };

        BTDecorator_Blackboard() { m_strNodeName = "Blackboard"; }

        virtual bool Configure(const BTConfig& tCfg, BehaviorTree& tTree) override;
        virtual void DescribeProperties(std::vector<BTNodeProperty>& vecOut) const override;

    protected:
        virtual bool CalculateRawConditionValue(BehaviorTreeComponent& tOwner,
                                                const uint8_t* pMemory) const override;
        virtual void GatherObservedKeys(std::vector<BBKey>& vecOut) const override;

    private:
        BBKey m_iKey     = kInvalidBBKey;
        OP    m_eOp      = OP::IS_SET;
        float m_fOperand = 0.f;
    };
}
