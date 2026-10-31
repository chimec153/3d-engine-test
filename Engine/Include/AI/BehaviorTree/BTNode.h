#pragma once

#include "BehaviorTreeInstance.h"
#include "BTNodeProperty.h"

#include <string>

// 언리얼 UBTNode / UBTAuxiliaryNode 에 해당한다.

namespace Engine
{
    class BehaviorTreeComponent;
    class BehaviorTree;
    class BTCompositeNode;
    class BTConfig;

    // 모든 노드의 조상.
    //
    // **노드는 유닛마다 만들지 않는다.** 트리 에셋이 한 벌을 들고 그 트리를
    // 쓰는 모든 유닛이 같은 포인터를 본다. 그래서 노드에는 유닛별 상태를
    // 절대 두면 안 되고, 필요하면 GetInstanceMemorySize 를 재정의해
    // 인스턴스 메모리를 얻어 쓴다. 야생 수십 마리가 트리를 각자 들지 않는
    // 이유이고, 그래서 실행 관련 가상 함수가 전부 const 다.
    class ENGINE_DLL BTNode
    {
    public:
        virtual ~BTNode() = default;

        // 트리가 조립될 때 한 번 불린다. 인덱스와 메모리 자리를 받는다.
        void InitializeNode(BTCompositeNode* pParent, uint16_t iExecutionIndex,
                            uint16_t iMemoryOffset, uint8_t iTreeDepth);

        // 데이터에서 읽은 설정을 받는다. 게임 쪽 노드가 자기 파라미터
        // (반경, 자원 종류, 블랙보드 키…)를 여기서 꺼낸다. 실패하면 false —
        // 로더가 그 트리를 통째로 거부한다.
        virtual bool Configure(const BTConfig& tCfg, BehaviorTree& tTree);

        // 유닛별 상태가 필요하면 재정의한다. 0 이면 메모리를 안 받는다.
        virtual uint16_t GetInstanceMemorySize() const { return 0; }

        // 인스턴스가 이 노드의 메모리를 처음 잡을 때 / 놓을 때.
        virtual void InitializeMemory(BehaviorTreeComponent& tOwner, uint8_t* pMemory,
                                      BT_MEM_INIT eInit) const;
        virtual void CleanupMemory(BehaviorTreeComponent& tOwner, uint8_t* pMemory,
                                   BT_MEM_CLEAR eClear) const;

        // 이 타입이 트리 파일에서 받는 필드. 트리 에디터의 속성 편집창이
        // 이것을 읽어 칸을 만든다. 기본은 모든 노드가 갖는 "name" 하나이고,
        // 파생은 이것을 부른 뒤 자기 것을 덧붙인다.
        //
        // Configure 가 읽는 키와 여기 적는 키가 갈리면 편집창이 아무 일도
        // 하지 않는 칸을 보여주게 된다 — 둘은 같은 파일에서 나란히 둘 것.
        virtual void DescribeProperties(std::vector<BTNodeProperty>& vecOut) const;

        // 디버그 뷰가 쓴다.
        virtual std::string GetStaticDescription() const;
        virtual void        DescribeRuntimeValues(const BehaviorTreeComponent& tOwner,
                                                  const uint8_t* pMemory,
                                                  std::vector<std::string>& vecOut) const;

        template<typename T>
        T* GetNodeMemory(BehaviorTreeInstance& tInstance) const
        {
            return reinterpret_cast<T*>(tInstance.vecMemory.data() + m_iMemoryOffset);
        }

        template<typename T>
        const T* GetNodeMemory(const BehaviorTreeInstance& tInstance) const
        {
            return reinterpret_cast<const T*>(tInstance.vecMemory.data() + m_iMemoryOffset);
        }

        uint16_t         GetExecutionIndex() const { return m_iExecutionIndex; }
        uint16_t         GetMemoryOffset()   const { return m_iMemoryOffset; }
        uint8_t          GetTreeDepth()      const { return m_iTreeDepth; }
        BTCompositeNode* GetParentNode()     const { return m_pParent; }
        BehaviorTree*    GetTreeAsset()      const { return m_pTreeAsset; }

        const std::string& GetNodeName() const { return m_strNodeName; }
        void SetNodeName(const std::string& str) { m_strNodeName = str; }

        void SetTreeAsset(BehaviorTree* pTree) { m_pTreeAsset = pTree; }

        // 이 노드를 만든 JSON 객체가 트리 파일의 어디부터 어디까지였는가.
        // 로더가 채운다 (BOM 을 걷어낸 본문 기준).
        //
        // 에디터가 노드를 지우거나 속성을 고칠 때 **이 구간만** 갈아끼운다.
        // 트리 파일은 사람이 손으로 쓰고 주석을 잔뜩 단 것이라, JSON 을
        // 통째로 다시 쓰면 그 주석이 전부 날아가기 때문이다.
        void     SetSourceSpan(uint32_t uBegin, uint32_t uEnd) { m_uSrcBegin = uBegin; m_uSrcEnd = uEnd; }
        uint32_t GetSourceBegin() const { return m_uSrcBegin; }
        uint32_t GetSourceEnd()   const { return m_uSrcEnd; }

    protected:
        // 데이터에 이름이 없으면 클래스 이름이 쓰인다 — 디버그 뷰에서
        // 노드를 알아볼 최소한의 이름은 늘 있어야 한다.
        std::string      m_strNodeName;

    private:
        BehaviorTree*    m_pTreeAsset      = nullptr;
        BTCompositeNode* m_pParent         = nullptr;

        // DFS 전위 순회 순서 = 우선순위. 작을수록 왼쪽이고 더 급하다.
        uint16_t         m_iExecutionIndex = 0;
        uint16_t         m_iMemoryOffset   = 0;
        uint8_t          m_iTreeDepth      = 0;

        uint32_t         m_uSrcBegin       = 0;
        uint32_t         m_uSrcEnd         = 0;
    };

    // 데코레이터와 서비스의 공통 조상. 둘 다 "가지에 붙어 있는 동안에만
    // 사는" 노드라 등록·해제 통지가 필요하다.
    //
    // 이 등록이 프레임워크의 심장이다. 활성 가지에 붙는 순간 데코레이터가
    // 블랙보드 관찰을 시작하고, 가지에서 빠지면 관찰을 거둔다 — 그래서
    // "지금 무엇이 트리를 깨울 수 있는가" 가 항상 활성 가지와 정확히 일치한다.
    class ENGINE_DLL BTAuxiliaryNode : public BTNode
    {
    public:
        // 서비스의 틱 간격을 위한 자리. 언리얼은 SpecialNodeMemory 로
        // 노드 메모리 앞에 몰래 붙이는데, 여기서는 보조 노드가 늘 이만큼을
        // 더 받는 것으로 단순화했다 — 숨은 오프셋 계산이 사라진다.
        struct MEMORY
        {
            float fNextTickRemaining = 0.f;
            float fAccumulatedDelta  = 0.f;
        };

        virtual uint16_t GetSpecialMemorySize() const { return sizeof(MEMORY); }

        void WrappedOnBecomeRelevant(BehaviorTreeComponent& tOwner, uint8_t* pMemory) const;
        void WrappedOnCeaseRelevant(BehaviorTreeComponent& tOwner, uint8_t* pMemory) const;
        void WrappedTickNode(BehaviorTreeComponent& tOwner, uint8_t* pMemory, float fDelta) const;

        bool WantsTick() const { return m_bNotifyTick; }

    protected:
        virtual void OnBecomeRelevant(BehaviorTreeComponent& tOwner, uint8_t* pMemory) const {}
        virtual void OnCeaseRelevant(BehaviorTreeComponent& tOwner, uint8_t* pMemory) const {}
        virtual void TickNode(BehaviorTreeComponent& tOwner, uint8_t* pMemory, float fDelta) const {}

        // 파생 노드가 생성자에서 켠다. 언리얼은 InitNotifyFlags 로 가상
        // 함수 재정의 여부를 컴파일 타임에 알아내지만, 여기서는 그냥
        // 명시적으로 켜게 뒀다 — 마법이 하나 줄어든다.
        bool m_bNotifyBecomeRelevant = false;
        bool m_bNotifyCeaseRelevant  = false;
        bool m_bNotifyTick           = false;
    };
}
