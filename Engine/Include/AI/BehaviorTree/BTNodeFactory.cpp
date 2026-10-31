#include "BTNodeFactory.h"
#include "BTNode.h"

#include <unordered_map>

namespace Engine
{
    static std::unordered_map<std::string, BTNodeFactory::Ctor>& NodeMap()
    {
        // 함수 안의 static — Engine.dll 에 한 벌만 산다. 정적 초기화
        // 순서에 걸리지 않는 것이 중요하다: 게임 DLL 의 REGISTER_BT_NODE 가
        // DllMain 시점에 돌면서 이 맵을 먼저 만들기 때문이다.
        static std::unordered_map<std::string, BTNodeFactory::Ctor> map;
        return map;
    }

    void BTNodeFactory::Register(const std::string& strName, Ctor fnCtor)
    {
        NodeMap()[strName] = std::move(fnCtor);
    }

    BTNode* BTNodeFactory::Create(const std::string& strName)
    {
        auto it = NodeMap().find(strName);
        if (it == NodeMap().end())
            return nullptr;

        return it->second();
    }

    bool BTNodeFactory::Has(const std::string& strName)
    {
        return NodeMap().find(strName) != NodeMap().end();
    }

    std::vector<std::string> BTNodeFactory::ListAll()
    {
        std::vector<std::string> vec;
        vec.reserve(NodeMap().size());
        for (auto& kv : NodeMap())
            vec.push_back(kv.first);
        return vec;
    }
}
