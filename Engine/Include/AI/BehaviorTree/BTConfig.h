#pragma once

#include "../../Core/Macro.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

// 트리를 파일에서 읽기 위한 최소 JSON. 언리얼의 .uasset 자리다.
//
// 외부 라이브러리를 안 쓴 이유는 엔진 ThirdParty 에 JSON 이 없고(지금은
// stb_truetype 하나), 트리 파일이 요구하는 문법이 객체·배열·문자열·수·
// 불리언뿐이기 때문이다. 주석(//)만 얹었다 — 트리 파일은 사람이 읽고
// 고치는 것이라 왜 그 순서인지를 적을 자리가 있어야 한다.

namespace Engine
{
    class ENGINE_DLL BTConfig
    {
    public:
        enum class TYPE : uint8_t { NUL, BOOL, NUMBER, STRING, ARRAY, OBJECT };

        // 파싱. 실패하면 nullptr 이고 strError 에 줄 번호가 담긴다.
        static std::shared_ptr<BTConfig> ParseFile(const std::string& strPath,
                                                   std::string& strError);
        static std::shared_ptr<BTConfig> Parse(const std::string& strText,
                                               std::string& strError);

        TYPE GetType() const { return m_eType; }
        bool IsObject() const { return m_eType == TYPE::OBJECT; }
        bool IsArray()  const { return m_eType == TYPE::ARRAY; }

        // ---- 객체 읽기 (없으면 기본값) --------------------------------------
        bool        Has(const std::string& strKey) const;
        bool        GetBool  (const std::string& strKey, bool bDefault) const;
        int         GetInt   (const std::string& strKey, int iDefault) const;
        float       GetFloat (const std::string& strKey, float fDefault) const;
        std::string GetString(const std::string& strKey, const std::string& strDefault) const;

        const BTConfig* Get(const std::string& strKey) const;

        // ---- 배열 읽기 ------------------------------------------------------
        size_t Size() const { return m_vecChildren.size(); }
        const BTConfig* At(size_t i) const;

        // ---- 원문 되짚기 (트리 에디터가 쓴다) --------------------------------
        //
        // 값마다 자기가 파일의 어디부터 어디까지였는지를 들고 있다. 에디터가
        // 노드를 지우거나 속성을 고칠 때 **그 구간만** 갈아끼우기 위해서다 —
        // JSON 을 통째로 다시 쓰면 이 파일이 잔뜩 달고 있는 "왜 이 순서인가"
        // 주석이 통째로 날아간다.
        //
        // 오프셋은 BOM 을 걷어낸 본문 기준이다 (ParseFile 이 걷어낸다).
        uint32_t SrcBegin() const { return m_uSrcBegin; }
        uint32_t SrcEnd()   const { return m_uSrcEnd; }

        // 객체 멤버를 차례로 본다. 키 이름만이 아니라 키가 시작한 자리까지
        // 있어야 하는 것은, 속성 하나를 지울 때 `"key": value` 를 통째로
        // 들어내야 하기 때문이다.
        size_t             MemberCount() const { return m_vecChildren.size(); }
        const std::string& MemberKey(size_t i) const;
        const BTConfig*    MemberValue(size_t i) const;
        uint32_t           MemberKeyBegin(size_t i) const;

        // 이 자리에서 시작하는 값을 이 아래에서 찾는다. 돌고 있는 노드가
        // 들고 있는 구간으로 방금 다시 읽은 원문에서 제자리를 되찾는 길이다.
        const BTConfig* FindBySrcBegin(uint32_t uBegin) const;

    private:
        struct Member
        {
            std::string               strKey;      // 객체일 때만
            std::shared_ptr<BTConfig> pValue;
            uint32_t                  uKeyBegin = 0;   // 객체일 때만
        };

        TYPE                m_eType = TYPE::NUL;
        bool                m_bBool = false;
        double              m_dNumber = 0.0;
        std::string         m_strText;
        std::vector<Member> m_vecChildren;

        uint32_t            m_uSrcBegin = 0;
        uint32_t            m_uSrcEnd   = 0;

        friend class BTConfigParser;
    };
}
