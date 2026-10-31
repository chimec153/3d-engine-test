#include "BTConfig.h"

#include <cstdio>
#include <cstdlib>

namespace Engine
{
    // 재귀 하강 파서. 문법은 JSON 에서 주석(//, 줄 끝까지)만 더한 것이다.
    class BTConfigParser
    {
    public:
        BTConfigParser(const std::string& strText) : m_str(strText) {}

        // 값 하나. 여기서만 구간을 적는다 — 갈래마다 적으면 한 군데를
        // 빠뜨렸을 때 에디터가 엉뚱한 자리를 잘라낸다.
        std::shared_ptr<BTConfig> ParseValue()
        {
            SkipSpace();
            if (m_iPos >= m_str.size())
                return Fail("unexpected end");

            const size_t iStart = m_iPos;

            const char c = m_str[m_iPos];
            std::shared_ptr<BTConfig> p;
            if      (c == '{')  p = ParseObject();
            else if (c == '[')  p = ParseArray();
            else if (c == '"')  p = ParseString();
            else if (c == 't' || c == 'f') p = ParseBool();
            else if (c == 'n')  p = ParseNull();
            else                p = ParseNumber();

            if (p)
            {
                p->m_uSrcBegin = static_cast<uint32_t>(iStart);
                p->m_uSrcEnd   = static_cast<uint32_t>(m_iPos);
            }
            return p;
        }

        const std::string& Error() const { return m_strError; }
        bool AtEnd() { SkipSpace(); return m_iPos >= m_str.size(); }

    private:
        std::shared_ptr<BTConfig> Make(BTConfig::TYPE eType)
        {
            auto p = std::make_shared<BTConfig>();
            p->m_eType = eType;
            return p;
        }

        std::shared_ptr<BTConfig> Fail(const char* szWhy)
        {
            if (m_strError.empty())
            {
                m_strError = "line " + std::to_string(Line()) + ": " + szWhy;
            }
            return nullptr;
        }

        size_t Line() const
        {
            size_t n = 1;
            for (size_t i = 0; i < m_iPos && i < m_str.size(); ++i)
            {
                if (m_str[i] == '\n')
                    ++n;
            }
            return n;
        }

        void SkipSpace()
        {
            while (m_iPos < m_str.size())
            {
                const char c = m_str[m_iPos];
                if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == ',')
                {
                    ++m_iPos;
                    continue;
                }

                // 주석. 트리 파일은 사람이 읽는 것이라 이것이 있어야 한다.
                if (c == '/' && m_iPos + 1 < m_str.size() && m_str[m_iPos + 1] == '/')
                {
                    while (m_iPos < m_str.size() && m_str[m_iPos] != '\n')
                        ++m_iPos;
                    continue;
                }

                break;
            }
        }

        std::shared_ptr<BTConfig> ParseObject()
        {
            auto p = Make(BTConfig::TYPE::OBJECT);
            ++m_iPos;   // '{'

            while (true)
            {
                SkipSpace();
                if (m_iPos >= m_str.size())
                    return Fail("unterminated object");

                if (m_str[m_iPos] == '}')
                {
                    ++m_iPos;
                    return p;
                }

                if (m_str[m_iPos] != '"')
                    return Fail("expected key string");

                const size_t iKeyBegin = m_iPos;

                auto pKey = ParseString();
                if (!pKey)
                    return nullptr;

                SkipSpace();
                if (m_iPos >= m_str.size() || m_str[m_iPos] != ':')
                    return Fail("expected ':'");
                ++m_iPos;

                auto pVal = ParseValue();
                if (!pVal)
                    return nullptr;

                p->m_vecChildren.push_back({ pKey->m_strText, pVal,
                                             static_cast<uint32_t>(iKeyBegin) });
            }
        }

        std::shared_ptr<BTConfig> ParseArray()
        {
            auto p = Make(BTConfig::TYPE::ARRAY);
            ++m_iPos;   // '['

            while (true)
            {
                SkipSpace();
                if (m_iPos >= m_str.size())
                    return Fail("unterminated array");

                if (m_str[m_iPos] == ']')
                {
                    ++m_iPos;
                    return p;
                }

                auto pVal = ParseValue();
                if (!pVal)
                    return nullptr;

                p->m_vecChildren.push_back({ std::string(), pVal, 0u });
            }
        }

        std::shared_ptr<BTConfig> ParseString()
        {
            auto p = Make(BTConfig::TYPE::STRING);
            ++m_iPos;   // '"'

            while (m_iPos < m_str.size() && m_str[m_iPos] != '"')
            {
                char c = m_str[m_iPos];
                if (c == '\\' && m_iPos + 1 < m_str.size())
                {
                    ++m_iPos;
                    const char e = m_str[m_iPos];
                    switch (e)
                    {
                    case 'n': c = '\n'; break;
                    case 't': c = '\t'; break;
                    case 'r': c = '\r'; break;
                    default:  c = e;    break;
                    }
                }

                p->m_strText.push_back(c);
                ++m_iPos;
            }

            if (m_iPos >= m_str.size())
                return Fail("unterminated string");

            ++m_iPos;   // 닫는 '"'
            return p;
        }

        std::shared_ptr<BTConfig> ParseBool()
        {
            if (m_str.compare(m_iPos, 4, "true") == 0)
            {
                auto p = Make(BTConfig::TYPE::BOOL);
                p->m_bBool = true;
                m_iPos += 4;
                return p;
            }
            if (m_str.compare(m_iPos, 5, "false") == 0)
            {
                auto p = Make(BTConfig::TYPE::BOOL);
                p->m_bBool = false;
                m_iPos += 5;
                return p;
            }
            return Fail("bad boolean");
        }

        std::shared_ptr<BTConfig> ParseNull()
        {
            if (m_str.compare(m_iPos, 4, "null") != 0)
                return Fail("bad null");

            m_iPos += 4;
            return Make(BTConfig::TYPE::NUL);
        }

        std::shared_ptr<BTConfig> ParseNumber()
        {
            const size_t iStart = m_iPos;
            while (m_iPos < m_str.size())
            {
                const char c = m_str[m_iPos];
                if ((c >= '0' && c <= '9') || c == '-' || c == '+' || c == '.'
                    || c == 'e' || c == 'E')
                {
                    ++m_iPos;
                    continue;
                }
                break;
            }

            if (m_iPos == iStart)
                return Fail("expected value");

            auto p = Make(BTConfig::TYPE::NUMBER);
            p->m_dNumber = std::atof(m_str.substr(iStart, m_iPos - iStart).c_str());
            return p;
        }

        const std::string& m_str;
        size_t             m_iPos = 0;
        std::string        m_strError;
    };

    // ---- BTConfig ---------------------------------------------------------

    std::shared_ptr<BTConfig> BTConfig::Parse(const std::string& strText, std::string& strError)
    {
        BTConfigParser tParser(strText);
        auto p = tParser.ParseValue();
        if (!p)
        {
            strError = tParser.Error();
            return nullptr;
        }

        if (!tParser.AtEnd())
        {
            strError = "trailing content after root value";
            return nullptr;
        }

        return p;
    }

    std::shared_ptr<BTConfig> BTConfig::ParseFile(const std::string& strPath, std::string& strError)
    {
        FILE* pFile = nullptr;
        if (fopen_s(&pFile, strPath.c_str(), "rb") != 0 || !pFile)
        {
            strError = "cannot open " + strPath;
            return nullptr;
        }

        std::string strText;
        char szBuf[4096];
        size_t iRead = 0;
        while ((iRead = fread(szBuf, 1, sizeof(szBuf), pFile)) > 0)
            strText.append(szBuf, iRead);
        fclose(pFile);

        // BOM 이 있으면 건너뛴다 — 이 저장소는 BOM 있는 파일이 섞여 있다.
        if (strText.size() >= 3
            && static_cast<unsigned char>(strText[0]) == 0xEF
            && static_cast<unsigned char>(strText[1]) == 0xBB
            && static_cast<unsigned char>(strText[2]) == 0xBF)
        {
            strText.erase(0, 3);
        }

        auto p = Parse(strText, strError);
        if (!p)
            strError = strPath + ": " + strError;

        return p;
    }

    const BTConfig* BTConfig::Get(const std::string& strKey) const
    {
        if (m_eType != TYPE::OBJECT)
            return nullptr;

        for (const Member& t : m_vecChildren)
        {
            if (t.strKey == strKey)
                return t.pValue.get();
        }
        return nullptr;
    }

    bool BTConfig::Has(const std::string& strKey) const
    {
        return Get(strKey) != nullptr;
    }

    bool BTConfig::GetBool(const std::string& strKey, bool bDefault) const
    {
        const BTConfig* p = Get(strKey);
        if (!p)
            return bDefault;
        if (p->m_eType == TYPE::BOOL)
            return p->m_bBool;
        if (p->m_eType == TYPE::NUMBER)
            return p->m_dNumber != 0.0;
        return bDefault;
    }

    int BTConfig::GetInt(const std::string& strKey, int iDefault) const
    {
        const BTConfig* p = Get(strKey);
        return (p && p->m_eType == TYPE::NUMBER) ? static_cast<int>(p->m_dNumber) : iDefault;
    }

    float BTConfig::GetFloat(const std::string& strKey, float fDefault) const
    {
        const BTConfig* p = Get(strKey);
        return (p && p->m_eType == TYPE::NUMBER) ? static_cast<float>(p->m_dNumber) : fDefault;
    }

    std::string BTConfig::GetString(const std::string& strKey, const std::string& strDefault) const
    {
        const BTConfig* p = Get(strKey);
        return (p && p->m_eType == TYPE::STRING) ? p->m_strText : strDefault;
    }

    const BTConfig* BTConfig::At(size_t i) const
    {
        if (i >= m_vecChildren.size())
            return nullptr;
        return m_vecChildren[i].pValue.get();
    }

    // ---- 원문 되짚기 -------------------------------------------------------

    const std::string& BTConfig::MemberKey(size_t i) const
    {
        static const std::string s_strEmpty;
        return (i < m_vecChildren.size()) ? m_vecChildren[i].strKey : s_strEmpty;
    }

    const BTConfig* BTConfig::MemberValue(size_t i) const
    {
        return (i < m_vecChildren.size()) ? m_vecChildren[i].pValue.get() : nullptr;
    }

    uint32_t BTConfig::MemberKeyBegin(size_t i) const
    {
        return (i < m_vecChildren.size()) ? m_vecChildren[i].uKeyBegin : 0u;
    }

    // 구간이 겹치지 않는 트리라 그냥 훑는다 — 트리 파일은 수백 줄이고
    // 이 길은 사람이 노드를 하나 고를 때만 밟는다.
    const BTConfig* BTConfig::FindBySrcBegin(uint32_t uBegin) const
    {
        if (m_uSrcBegin == uBegin)
            return this;

        for (const Member& t : m_vecChildren)
        {
            if (!t.pValue)
                continue;

            if (const BTConfig* p = t.pValue->FindBySrcBegin(uBegin))
                return p;
        }
        return nullptr;
    }
}
