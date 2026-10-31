#pragma once

#include "../../Core/Macro.h"

#include <cstdint>
#include <string>
#include <vector>

// 노드 타입 하나가 트리 파일에서 받는 필드 목록.
//
// 언리얼은 UPROPERTY 리플렉션으로 디테일 패널을 저절로 만든다. 여기에는
// 그것이 없으므로 노드가 자기 필드를 직접 읊는다 (BTNode::DescribeProperties).
// 표를 둘로 두지 않는 것이 요점이다 — Configure 가 읽는 키와 이 목록의
// 키가 갈리면 에디터가 아무 일도 하지 않는 필드를 보여주게 된다.
//
// 값은 전부 문자열로 오간다. 편집기가 다루는 것이 결국 텍스트이고, 어떤
// JSON 리터럴로 적을지는 타입이 정한다 (BTTreeEdit::EncodeValue).

namespace Engine
{
    struct ENGINE_DLL BTNodeProperty
    {
        enum class TYPE : uint8_t
        {
            BOOL,       // true / false
            INT,
            FLOAT,
            STRING,
            CHOICE,     // vecChoices 중 하나
            BB_KEY,     // 블랙보드 키 이름. 고를 거리는 트리가 안다.
        };

        std::string strKey;      // JSON 키
        std::string strLabel;    // 비면 strKey 를 쓴다
        std::string strDefault;  // 사람이 보는 값 그대로 (JSON 리터럴이 아니다)
        std::vector<std::string> vecChoices;

        TYPE eType = TYPE::STRING;
        // 비면 트리가 거부되는 필드. 편집창이 빈 채로 확인을 못 누르게 한다.
        bool bRequired = false;

        // 짧게 적기 위한 손. 스키마는 노드마다 서너 줄인데 생성자를 길게
        // 쓰면 정작 무엇을 받는지가 안 보인다.
        static BTNodeProperty Text(const std::string& strKey, const std::string& strDefault,
                                   bool bRequired = false)
        {
            BTNodeProperty t;
            t.strKey     = strKey;
            t.strDefault = strDefault;
            t.eType      = TYPE::STRING;
            t.bRequired  = bRequired;
            return t;
        }

        static BTNodeProperty Number(const std::string& strKey, const std::string& strDefault)
        {
            BTNodeProperty t = Text(strKey, strDefault);
            t.eType = TYPE::FLOAT;
            return t;
        }

        static BTNodeProperty Integer(const std::string& strKey, const std::string& strDefault)
        {
            BTNodeProperty t = Text(strKey, strDefault);
            t.eType = TYPE::INT;
            return t;
        }

        static BTNodeProperty Flag(const std::string& strKey, bool bDefault)
        {
            BTNodeProperty t = Text(strKey, bDefault ? "true" : "false");
            t.eType      = TYPE::BOOL;
            t.vecChoices = { "false", "true" };
            return t;
        }

        static BTNodeProperty Choice(const std::string& strKey, const std::string& strDefault,
                                     std::vector<std::string> vecChoices, bool bRequired = false)
        {
            BTNodeProperty t = Text(strKey, strDefault, bRequired);
            t.eType      = TYPE::CHOICE;
            t.vecChoices = std::move(vecChoices);
            return t;
        }

        // 고를 거리는 편집창이 트리의 블랙보드에서 채운다 — 스키마를 읊는
        // 시점에는 이 노드가 어느 트리에 붙을지 아직 모른다.
        static BTNodeProperty BlackboardKey(const std::string& strKey, bool bRequired = true)
        {
            BTNodeProperty t = Text(strKey, "", bRequired);
            t.eType = TYPE::BB_KEY;
            return t;
        }

        const std::string& Label() const { return strLabel.empty() ? strKey : strLabel; }
    };
}
