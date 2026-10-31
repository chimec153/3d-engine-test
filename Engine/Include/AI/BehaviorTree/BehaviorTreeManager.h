#pragma once

#include "BehaviorTree.h"
#include "BTConfig.h"

#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

// 언리얼의 에셋 로딩 + UBehaviorTreeManager 에 해당한다.
//
// **경로당 트리 한 벌.** 같은 트리를 쓰는 유닛 백 마리가 같은 포인터를
// 본다 — 노드에 유닛별 상태를 두지 않는 이유가 여기서 값을 한다.

namespace Engine
{
    class BTCompositeNode;

    class ENGINE_DLL BehaviorTreeManager
    {
    public:
        static BehaviorTreeManager& Get();

        // dllexport 는 클래스의 암묵 멤버까지 전부 만들어내는데, 복사 대입은
        // unique_ptr 맵에서 막힌다. 어차피 싱글턴이라 복사할 일이 없다.
        BehaviorTreeManager(const BehaviorTreeManager&) = delete;
        BehaviorTreeManager& operator=(const BehaviorTreeManager&) = delete;

        // 트리 파일 경로는 루트 디렉터리에 상대적이다.
        void SetRootDir(const std::string& strDir) { m_strRoot = strDir; }
        const std::string& GetRootDir() const { return m_strRoot; }

        // 캐시에 있으면 그것을, 없으면 읽어서 만든다. 실패하면 nullptr 이고
        // strError 에 이유가 담긴다 (파일·줄·무엇이 잘못됐는지).
        const BehaviorTree* LoadTree(const std::string& strPath, std::string& strError);
        // 여러 트리가 키를 공유하려면 같은 블랙보드 파일을 가리켜야 한다.
        // 언리얼에서 여러 BT 가 한 UBlackboardData 에셋을 쓰는 것과 같다 —
        // 서브트리가 부모의 키를 읽으려면 이것이 아니면 방법이 없다.
        BlackboardData* LoadBlackboard(const std::string& strPath, std::string& strError);

        // 트리 파일을 다시 읽어 새 트리로 갈아 끼운다. 에디터가 파일을
        // 고친 뒤 부른다.
        //
        // 옛 트리는 **지우지 않는다.** 돌고 있는 컴포넌트가 그 노드
        // 포인터를 들고 있어서, 지우면 그 자리에서 죽는다. 대신 살려둔 채
        // successor 만 걸어주고 컴포넌트가 다음 틱에 갈아탄다. 실패하면
        // 캐시를 손대지 않고 strError 만 채운다.
        const BehaviorTree* ReloadTree(const std::string& strPath, std::string& strError);

        void Clear();

        // 트리 없이 만든 노드 타입 목록 (디버그 명령용).
        static std::vector<std::string> ListNodeTypes();

        // ---- 에디터가 묻는 것 -------------------------------------------------
        // 등록된 타입이 복합인지 태스크인지 데코레이터인지는 만들어 봐야
        // 안다 (로더도 BuildChild 에서 같은 수를 쓴다). 견본을 하나 만들어
        // 물어보고 버린다.
        enum class NODE_KIND : uint8_t { COMPOSITE, TASK, DECORATOR, SERVICE, UNKNOWN };

        struct NODE_TYPE
        {
            std::string strName;
            NODE_KIND   eKind = NODE_KIND::UNKNOWN;
        };

        static std::vector<NODE_TYPE> ListNodeTypesByKind();
        // 타입 하나의 종류와 속성 스키마. 트리에 아직 하나도 없는 타입도
        // 물을 수 있어야 새 노드를 만들 수 있다.
        static bool DescribeNodeType(const std::string& strType, NODE_KIND& eKind,
                                     std::vector<BTNodeProperty>& vecOut);

        // 트리 파일의 실제 경로. 에디터가 로더와 **같은 파일**을 열어야
        // 하므로 이 셈을 밖에서도 볼 수 있어야 한다.
        std::string ResolvePath(const std::string& strPath) const;

    private:
        BehaviorTreeManager();

        BehaviorTree* BuildTree(const std::string& strKey, const BTConfig& tCfg,
                                std::string& strError);
        // 복합 노드 하나와 그 아래 전부. 실패하면 nullptr.
        BTCompositeNode* BuildComposite(BehaviorTree& tTree, const BTConfig& tCfg,
                                        std::string& strError);
        // 복합 노드의 자식 하나 (복합이든 태스크든) + 그 문의 데코레이터.
        bool BuildChild(BehaviorTree& tTree, BTCompositeNode& tParent, const BTConfig& tCfg,
                        std::string& strError);
        bool BuildServices(BehaviorTree& tTree, const BTConfig& tCfg,
                           BTCompositeNode* pComposite, class BTTaskNode* pTask,
                           std::string& strError);

        std::unordered_map<std::string, std::unique_ptr<BehaviorTree>>   m_mapTrees;
        std::unordered_map<std::string, std::unique_ptr<BlackboardData>> m_mapBlackboards;

        // 다시 읽혀 밀려난 트리들. 아무도 안 쓰게 되었는지 셀 방법이 없어
        // 판이 끝날 때까지 들고 있는다 — 에디터로 몇 번 고치는 동안 트리
        // 몇 벌이 남는 것뿐이고, 잘못 지우면 그 자리에서 죽는다.
        std::vector<std::unique_ptr<BehaviorTree>> m_vecRetired;

        std::string m_strRoot;

        // 지금 읽고 있는 트리들. 서브트리가 자기를 다시 부르면 무한 재귀가
        // 되므로 여기서 끊는다 — 트리 파일은 사람이 손으로 쓰는 것이라
        // 실제로 일어난다.
        std::vector<std::string> m_vecLoading;
    };
}
