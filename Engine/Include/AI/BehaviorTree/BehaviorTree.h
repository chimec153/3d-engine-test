#pragma once

#include "BTCompositeNode.h"
#include "BlackboardComponent.h"

#include <memory>
#include <string>
#include <vector>

// 언리얼 UBehaviorTree(에셋)에 해당한다.

namespace Engine
{
    // 트리 하나. **유닛마다 만들지 않는다** — 매니저가 파일당 한 벌 만들어
    // 캐시하고, 그 트리를 쓰는 모든 유닛이 같은 포인터를 본다.
    //
    // 유닛별 상태는 여기 없다. 전부 BehaviorTreeInstance 의 메모리 블록에
    // 있고, 이 클래스가 하는 일은 그 블록에서 각 노드가 쓸 자리
    // (MemoryOffset)와 우선순위(ExecutionIndex)를 정해주는 것이다.
    class ENGINE_DLL BehaviorTree
    {
    public:
        BehaviorTree() = default;
        ~BehaviorTree() = default;

        BehaviorTree(const BehaviorTree&) = delete;
        BehaviorTree& operator=(const BehaviorTree&) = delete;

        // 노드의 소유권을 트리가 가진다. 로더가 만들면서 넘긴다.
        template<typename T>
        T* Own(std::unique_ptr<T> pNode)
        {
            T* pRaw = pNode.get();
            pRaw->SetTreeAsset(this);
            m_vecNodes.push_back(std::move(pNode));
            return pRaw;
        }

        void SetRoot(BTCompositeNode* pRoot) { m_pRoot = pRoot; }
        BTCompositeNode* Root() const { return m_pRoot; }

        // 뿌리에서 DFS 전위 순회하며 ExecutionIndex 와 MemoryOffset 을
        // 매긴다. 조립이 끝난 뒤 딱 한 번 부른다.
        //
        // 순회 순서가 곧 우선순위다 — 트리 그림에서 왼쪽 위가 1번이고,
        // abort 판정은 이 번호 비교 하나로 끝난다.
        void Initialize();

        uint16_t GetInstanceMemorySize() const { return m_iInstanceMemorySize; }

        BlackboardData&       BBData()       { return m_tBlackboardData; }
        const BlackboardData& BBData() const { return m_tBlackboardData; }

        const std::string& GetName() const { return m_strName; }
        void SetName(const std::string& str) { m_strName = str; }

        // 이 트리를 읽어온 파일. 디버그 뷰가 노드 자리를 그 옆에 적어두는
        // 데 쓴다 — 트리 파일 자체에 되쓰지 않는 이유는 그것이 사람이 손으로
        // 쓰고 주석을 단 파일이기 때문이다 (되쓰면 주석이 통째로 날아간다).
        const std::string& GetSourcePath() const { return m_strSourcePath; }
        void SetSourcePath(const std::string& str) { m_strSourcePath = str; }

        // 트리 파일을 다시 읽으면 이 트리는 낡은 것이 된다. 그렇다고 이
        // 자리에서 지울 수는 없다 — 돌고 있는 컴포넌트가 노드 포인터와
        // 활성 노드를 들고 있어서 그 자리에서 죽는다. 그래서 옛 트리는
        // 살려둔 채 "다음 판은 저것" 이라고만 적어두고, 컴포넌트가 다음
        // 틱에 스스로 갈아탄다.
        const BehaviorTree* GetSuccessor() const { return m_pSuccessor; }
        void SetSuccessor(const BehaviorTree* p) { m_pSuccessor = p; }

        // 디버그 뷰가 ExecutionIndex 로 노드를 되찾을 때 쓴다.
        const BTNode* NodeByExecutionIndex(uint16_t i) const;
        size_t NodeCount() const { return m_vecNodes.size(); }

    private:
        void InitializeNodeRecursive(BTCompositeNode* pNode, uint16_t& iExecIndex,
                                     uint16_t& iMemoryOffset, uint8_t iDepth);
        uint16_t ReserveMemory(BTNode* pNode, uint16_t& iMemoryOffset, uint16_t iExtra);

        std::vector<std::unique_ptr<BTNode>> m_vecNodes;
        BTCompositeNode* m_pRoot = nullptr;

        BlackboardData m_tBlackboardData;
        std::string    m_strName;
        std::string    m_strSourcePath;

        const BehaviorTree* m_pSuccessor = nullptr;

        uint16_t m_iInstanceMemorySize = 0;

        // ExecutionIndex -> 노드. Initialize 가 채운다.
        std::vector<const BTNode*> m_vecByExecIndex;
    };
}
