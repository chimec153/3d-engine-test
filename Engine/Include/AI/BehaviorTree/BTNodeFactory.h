#pragma once

#include "../../Core/Macro.h"

#include <functional>
#include <string>
#include <vector>

// 언리얼은 JSON 의 "type" 에서 클래스를 찾을 때 UObject 리플렉션을 쓴다.
// 우리는 그것이 없으므로 문자열 등록소를 둔다.
//
// Core/ObjectFactory.h 의 SceneFactory / GameObjectFactory 와 같은 모양이고
// 같은 이유다: 맵이 Engine.dll 에 살아서 모든 모듈이 한 벌을 공유하고,
// Game.dll 이 static init 때 자기 노드를 등록하면 엔진은 그 타입이 무엇인지
// 몰라도 문자열로 만들 수 있다. 에디터가 게임 타입을 모른 채 씬을 만드는
// 것과 정확히 같은 구조라, 나중에 에디터에서 트리를 편집하는 길도 열려 있다.

namespace Engine
{
    class BTNode;

    class ENGINE_DLL BTNodeFactory
    {
    public:
        using Ctor = std::function<BTNode*()>;

        static void Register(const std::string& strName, Ctor fnCtor);
        // 없는 이름이면 nullptr — 로더가 그 트리를 통째로 거부한다.
        static BTNode* Create(const std::string& strName);
        static bool    Has(const std::string& strName);
        static std::vector<std::string> ListAll();
    };
}

// TYPE = 정규화된 타입 (예: RTS::BTTask_Gather)
// NAME = 트리 파일의 "type" 에 적을 이름이자 토큰 접미사
#define REGISTER_BT_NODE(TYPE, NAME) \
    namespace { \
        static const bool _reg_bt_node_##NAME = [](){ \
            Engine::BTNodeFactory::Register(#NAME, [](){ return static_cast<Engine::BTNode*>(new TYPE()); }); \
            return true; \
        }(); \
    }
