#include "BTTreeEdit.h"
#include "BTConfig.h"

#include <cstdio>
#include <cstdlib>

// 트리 파일을 텍스트로 고친다. 왜 JSON 을 다시 쓰지 않는지는 헤더 참조.
//
// 유니티 빌드라 익명 네임스페이스를 쓰지 않고 BTEdit_ 접두사를 붙였다.

namespace Engine
{
    static bool BTEdit_IsBlank(char c) { return c == ' ' || c == '\t' || c == '\r'; }

    static size_t BTEdit_LineBegin(const std::string& s, size_t i)
    {
        while (i > 0 && s[i - 1] != '\n')
            --i;
        return i;
    }

    // 줄 끝('\n' 이 있는 자리). 없으면 문자열 끝.
    static size_t BTEdit_LineEnd(const std::string& s, size_t i)
    {
        while (i < s.size() && s[i] != '\n')
            ++i;
        return i;
    }

    static bool BTEdit_AllBlank(const std::string& s, size_t iBegin, size_t iEnd)
    {
        for (size_t i = iBegin; i < iEnd && i < s.size(); ++i)
        {
            if (!BTEdit_IsBlank(s[i]))
                return false;
        }
        return true;
    }

    static bool BTEdit_IsComment(const std::string& s, size_t i)
    {
        return i + 1 < s.size() && s[i] == '/' && s[i + 1] == '/';
    }

    // 공백을 건너뛴다 (줄바꿈은 넘지 않는다).
    static size_t BTEdit_SkipBlank(const std::string& s, size_t i)
    {
        while (i < s.size() && BTEdit_IsBlank(s[i]))
            ++i;
        return i;
    }

    // 구간을 들어낸다. 뒤따르는 쉼표와, 그래서 공백만 남는 줄까지 같이 —
    // 사람이 손으로 지울 때 하는 것과 같다.
    static void BTEdit_Cut(std::string& s, size_t iBegin, size_t iEnd, bool bTakeTrailingComment)
    {
        size_t p = BTEdit_SkipBlank(s, iEnd);
        if (p < s.size() && s[p] == ',')
            iEnd = p + 1;

        // 같은 줄 뒤에 붙은 주석은 방금 지운 것을 설명하던 것이다. 속성
        // 하나를 지울 때는 이러지 않는다 — 그 주석은 노드의 것이다.
        if (bTakeTrailingComment)
        {
            p = BTEdit_SkipBlank(s, iEnd);
            if (BTEdit_IsComment(s, p))
                iEnd = BTEdit_LineEnd(s, p);
        }

        const size_t iLine = BTEdit_LineBegin(s, iBegin);
        const size_t iEol  = BTEdit_LineEnd(s, iEnd);
        if (BTEdit_AllBlank(s, iLine, iBegin) && BTEdit_AllBlank(s, iEnd, iEol))
        {
            iBegin = iLine;
            iEnd   = (iEol < s.size()) ? iEol + 1 : iEol;
        }

        s.erase(iBegin, iEnd - iBegin);
    }

    // 노드 바로 위에 붙어 있는 주석 줄(과 그 사이 빈 줄)이 시작하는 자리.
    //
    // worker.bt.json 의 자식들은 거의 전부 "왜 여기에 있는가" 를 바로 위에
    // 달고 있다. 노드만 들어내면 그 주석이 남아 다음 노드를 설명하는 것처럼
    // 보인다 — 파일을 잘못 읽게 만드는 쪽이 더 나쁘다.
    static size_t BTEdit_CommentBlockBegin(const std::string& s, size_t iNodeBegin)
    {
        size_t iLine = BTEdit_LineBegin(s, iNodeBegin);
        if (!BTEdit_AllBlank(s, iLine, iNodeBegin))
            return iNodeBegin;   // 줄 가운데서 시작하는 노드다 — 건드리지 않는다

        while (iLine > 0)
        {
            const size_t iPrev = BTEdit_LineBegin(s, iLine - 1);
            const size_t p     = BTEdit_SkipBlank(s, iPrev);

            const bool bBlank   = (p >= iLine - 1);
            const bool bComment = BTEdit_IsComment(s, p);
            if (!bBlank && !bComment)
                break;

            iLine = iPrev;
        }
        return iLine;
    }

    // 새 필드를 끼워넣을 자리. "type" 값 바로 뒤가 사람이 찾는 자리다.
    static size_t BTEdit_AnchorAfterType(const BTConfig& tNode)
    {
        if (const BTConfig* pType = tNode.Get("type"))
            return pType->SrcEnd();

        return tNode.SrcBegin() + 1;   // 여는 중괄호 뒤
    }

    static bool BTEdit_WriteFile(const std::string& strFile, const std::string& strText,
                                 bool bBom, std::string& strError)
    {
        FILE* pFile = nullptr;
        // "wb" 다 — 줄바꿈을 손대지 않는다. 이 저장소는 파일마다 줄바꿈이
        // 달라서, 텍스트 모드로 열면 저장 한 번에 파일 전체가 바뀐 것으로
        // 보인다.
        if (::fopen_s(&pFile, strFile.c_str(), "wb") != 0 || !pFile)
        {
            strError = "cannot write " + strFile;
            return false;
        }

        if (bBom)
            ::fwrite("\xEF\xBB\xBF", 1, 3, pFile);
        if (!strText.empty())
            ::fwrite(strText.data(), 1, strText.size(), pFile);

        ::fclose(pFile);
        return true;
    }

    // ---- 읽고 쓰기 ---------------------------------------------------------

    bool BTTreeSource::Load(const std::string& strPath, std::string& strError)
    {
        m_strPath = strPath;
        m_strText.clear();
        m_bBom = false;
        m_pCfg.reset();

        const std::string strFile = BehaviorTreeManager::Get().ResolvePath(strPath);

        FILE* pFile = nullptr;
        if (::fopen_s(&pFile, strFile.c_str(), "rb") != 0 || !pFile)
        {
            strError = "cannot open " + strFile;
            return false;
        }

        char   szBuf[4096];
        size_t iRead = 0;
        while ((iRead = ::fread(szBuf, 1, sizeof(szBuf), pFile)) > 0)
            m_strText.append(szBuf, iRead);
        ::fclose(pFile);

        // 오프셋은 BOM 을 걷어낸 본문 기준이어야 한다 — 로더의 파서가
        // 그렇게 세므로, 여기서 다르게 세면 노드의 구간이 세 바이트씩 밀린다.
        if (m_strText.size() >= 3
            && static_cast<unsigned char>(m_strText[0]) == 0xEF
            && static_cast<unsigned char>(m_strText[1]) == 0xBB
            && static_cast<unsigned char>(m_strText[2]) == 0xBF)
        {
            m_strText.erase(0, 3);
            m_bBom = true;
        }

        m_strLastGood = m_strText;
        return Reparse(strError);
    }

    bool BTTreeSource::SaveAndReload(std::string& strError)
    {
        const std::string strFile = BehaviorTreeManager::Get().ResolvePath(m_strPath);

        if (!BTEdit_WriteFile(strFile, m_strText, m_bBom, strError))
            return false;

        if (!BehaviorTreeManager::Get().ReloadTree(m_strPath, strError))
        {
            // 되돌린다. 다시 읽히지 않는 트리 파일을 그대로 두면 다음에
            // 게임을 켤 때 이 트리를 쓰는 유닛이 통째로 멍해지고, 화면에는
            // 아무 단서도 남지 않는다.
            std::string strIgnored;
            BTEdit_WriteFile(strFile, m_strLastGood, m_bBom, strIgnored);
            m_strText = m_strLastGood;
            Reparse(strIgnored);
            return false;
        }

        m_strLastGood = m_strText;
        return Reparse(strError);
    }

    bool BTTreeSource::Reparse(std::string& strError)
    {
        std::string strWhy;
        m_pCfg = BTConfig::Parse(m_strText, strWhy);
        if (!m_pCfg)
        {
            strError = m_strPath + ": " + strWhy;
            return false;
        }
        return true;
    }

    const BTConfig* BTTreeSource::FindNode(uint32_t uNodeBegin) const
    {
        return m_pCfg ? m_pCfg->FindBySrcBegin(uNodeBegin) : nullptr;
    }

    std::string BTTreeSource::IndentAt(size_t iPos) const
    {
        const size_t iLine = BTEdit_LineBegin(m_strText, iPos);
        const size_t p     = BTEdit_SkipBlank(m_strText, iLine);
        return m_strText.substr(iLine, (p < iPos ? p : iPos) - iLine);
    }

    // ---- 편집 --------------------------------------------------------------

    bool BTTreeSource::DeleteNode(uint32_t uNodeBegin, std::string& strError)
    {
        const BTConfig* pNode = FindNode(uNodeBegin);
        if (!pNode)
        {
            strError = "that node is not in the tree file any more";
            return false;
        }

        const size_t iBegin = BTEdit_CommentBlockBegin(m_strText, pNode->SrcBegin());
        BTEdit_Cut(m_strText, iBegin, pNode->SrcEnd(), true);
        return Reparse(strError);
    }

    bool BTTreeSource::InsertIntoArray(uint32_t uNodeBegin, const std::string& strArrayKey,
                                       const std::string& strSnippet, std::string& strError)
    {
        const BTConfig* pNode = FindNode(uNodeBegin);
        if (!pNode || !pNode->IsObject())
        {
            strError = "that node is not in the tree file any more";
            return false;
        }

        const std::string strOuter = IndentAt(pNode->SrcBegin());
        const std::string strInner = strOuter + "    ";
        const std::string strItem  = strInner + "    ";

        const BTConfig* pArray = pNode->Get(strArrayKey);

        if (pArray && !pArray->IsArray())
        {
            strError = "\"" + strArrayKey + "\" is not an array";
            return false;
        }

        if (pArray && pArray->Size() > 0)
        {
            // 마지막 원소 뒤에 붙인다. 들여쓰기는 그 원소를 따른다 —
            // 사람이 맞춰 놓은 모양을 흉내내는 것이 가장 덜 튄다.
            const BTConfig*   pLast     = pArray->At(pArray->Size() - 1);
            const std::string strIndent = IndentAt(pLast->SrcBegin());
            m_strText.insert(pLast->SrcEnd(), ",\n" + strIndent + strSnippet);
        }
        else if (pArray)
        {
            m_strText.insert(pArray->SrcBegin() + 1,
                             "\n" + strItem + strSnippet + "\n" + strInner);
        }
        else
        {
            // 배열 자체가 없다. **닫는 중괄호 앞**에 만들어 붙인다.
            // "type" 옆에 끼워넣으면 한 줄로 적힌 노드가 가운데서 갈라져
            // 사람이 읽을 수 없게 된다. 이 파일에서 children · decorators ·
            // services 는 늘 마지막이기도 하다.
            const bool bOneLine = (m_strText.find('\n', pNode->SrcBegin()) >= pNode->SrcEnd());

            size_t iAt = pNode->SrcEnd() - 1;   // 닫는 '}'
            while (iAt > pNode->SrcBegin()
                   && (BTEdit_IsBlank(m_strText[iAt - 1]) || m_strText[iAt - 1] == '\n'))
                --iAt;

            // 앞에 멤버가 하나도 없으면 쉼표를 찍지 않는다.
            std::string strAdd = (m_strText[iAt - 1] == '{') ? "" : ",";

            if (bOneLine)
                strAdd += " \"" + strArrayKey + "\": [ " + strSnippet + " ]";
            else
                strAdd += "\n" + strInner + "\"" + strArrayKey + "\": [\n"
                        + strItem + strSnippet + "\n" + strInner + "]";

            m_strText.insert(iAt, strAdd);
        }

        return Reparse(strError);
    }

    bool BTTreeSource::InsertSibling(uint32_t uNodeBegin, const std::string& strSnippet,
                                     bool bAfter, std::string& strError)
    {
        const BTConfig* pNode = FindNode(uNodeBegin);
        if (!pNode)
        {
            strError = "that node is not in the tree file any more";
            return false;
        }

        const std::string strIndent = IndentAt(pNode->SrcBegin());

        if (!bAfter)
        {
            const size_t iLine = BTEdit_LineBegin(m_strText, pNode->SrcBegin());
            if (BTEdit_AllBlank(m_strText, iLine, pNode->SrcBegin()))
                m_strText.insert(iLine, strIndent + strSnippet + ",\n");
            else
                m_strText.insert(pNode->SrcBegin(), strSnippet + ", ");

            return Reparse(strError);
        }

        // 뒤에 넣는다. 쉼표가 이미 있으면 그 뒤가 자리이고, 없으면 (마지막
        // 원소다) 쉼표를 우리가 찍는다. 그 줄에 꼬리 주석이 붙어 있으면
        // 새 노드는 주석 다음 줄로 간다 — 그 주석은 앞 노드의 것이다.
        size_t p = BTEdit_SkipBlank(m_strText, pNode->SrcEnd());
        if (p < m_strText.size() && m_strText[p] == ',')
        {
            ++p;
        }
        else
        {
            m_strText.insert(pNode->SrcEnd(), ",");
            p = pNode->SrcEnd() + 1;
        }

        const size_t q = BTEdit_SkipBlank(m_strText, p);
        if (BTEdit_IsComment(m_strText, q))
            p = BTEdit_LineEnd(m_strText, q);

        m_strText.insert(p, "\n" + strIndent + strSnippet + ",");
        return Reparse(strError);
    }

    bool BTTreeSource::SetProperty(uint32_t uNodeBegin, const std::string& strKey,
                                   const std::string& strJsonValue, std::string& strError)
    {
        const BTConfig* pNode = FindNode(uNodeBegin);
        if (!pNode || !pNode->IsObject())
        {
            strError = "that node is not in the tree file any more";
            return false;
        }

        if (const BTConfig* pValue = pNode->Get(strKey))
        {
            m_strText.replace(pValue->SrcBegin(), pValue->SrcEnd() - pValue->SrcBegin(),
                              strJsonValue);
        }
        else
        {
            m_strText.insert(BTEdit_AnchorAfterType(*pNode),
                             ", \"" + strKey + "\": " + strJsonValue);
        }

        return Reparse(strError);
    }

    bool BTTreeSource::RemoveProperty(uint32_t uNodeBegin, const std::string& strKey,
                                      std::string& strError)
    {
        const BTConfig* pNode = FindNode(uNodeBegin);
        if (!pNode || !pNode->IsObject())
        {
            strError = "that node is not in the tree file any more";
            return false;
        }

        for (size_t i = 0; i < pNode->MemberCount(); ++i)
        {
            if (pNode->MemberKey(i) != strKey)
                continue;

            const BTConfig* pValue = pNode->MemberValue(i);
            if (!pValue)
                return true;

            BTEdit_Cut(m_strText, pNode->MemberKeyBegin(i), pValue->SrcEnd(), false);
            return Reparse(strError);
        }

        return true;   // 없으면 할 일이 없다
    }

    bool BTTreeSource::ReadProperty(uint32_t uNodeBegin, const std::string& strKey,
                                    std::string& strOut) const
    {
        const BTConfig* pNode = FindNode(uNodeBegin);
        if (!pNode || !pNode->IsObject())
            return false;

        const BTConfig* pValue = pNode->Get(strKey);
        if (!pValue)
            return false;

        // 원문을 그대로 준다. 편집창이 다루는 것이 결국 사람이 친 텍스트라,
        // 값을 해석했다 되돌리면 0.50 이 0.5 로 바뀌는 식의 잔변화가 난다.
        std::string strRaw = m_strText.substr(pValue->SrcBegin(),
                                              pValue->SrcEnd() - pValue->SrcBegin());

        if (pValue->GetType() == BTConfig::TYPE::STRING && strRaw.size() >= 2)
            strRaw = strRaw.substr(1, strRaw.size() - 2);

        strOut = strRaw;
        return true;
    }

    // ---- 조각 만들기 --------------------------------------------------------

    std::string BTTreeSource::EncodeValue(const BTNodeProperty& tProp, const std::string& strValue)
    {
        switch (tProp.eType)
        {
        case BTNodeProperty::TYPE::BOOL:
            return (strValue == "true" || strValue == "1") ? "true" : "false";

        case BTNodeProperty::TYPE::INT:
        case BTNodeProperty::TYPE::FLOAT:
        {
            // 사람이 친 것을 그대로 적되 수가 아니면 0 으로 떨어뜨린다.
            // 그대로 넣으면 파일이 통째로 파싱되지 않아, 고친 사람이
            // 무엇을 잘못했는지 모르는 채 트리 전체를 잃는다.
            const char* pBegin = strValue.c_str();
            char*       pEnd   = nullptr;
            std::strtod(pBegin, &pEnd);
            if (!pEnd || pEnd == pBegin)
                return "0";

            return strValue.substr(0, static_cast<size_t>(pEnd - pBegin));
        }

        default:
            break;
        }

        std::string strOut = "\"";
        for (char c : strValue)
        {
            if (c == '"' || c == '\\')
                strOut += '\\';
            strOut += c;
        }
        strOut += '"';
        return strOut;
    }

    std::string BTTreeSource::MakeSnippet(const std::string& strType,
                                          const std::vector<BTNodeProperty>& vecProps,
                                          const std::vector<std::string>& vecValues,
                                          BehaviorTreeManager::NODE_KIND eKind)
    {
        std::string strOut = "{ \"type\": \"" + strType + "\"";

        for (size_t i = 0; i < vecProps.size() && i < vecValues.size(); ++i)
        {
            const std::string& strValue = vecValues[i];
            // 비었거나 기본값과 같으면 적지 않는다 — 트리 파일은 사람이
            // 읽는 것이라 안 적어도 되는 줄이 없는 편이 낫다.
            if (strValue.empty() || strValue == vecProps[i].strDefault)
                continue;

            strOut += ", \"" + vecProps[i].strKey + "\": "
                    + EncodeValue(vecProps[i], strValue);
        }

        // 복합 노드는 자식이 없으면 로더가 트리를 통째로 거부한다
        // ("needs a non-empty children array"). 빈 복합 노드는 이 파일
        // 형식에 존재할 수 없으므로, 자리를 지킬 Wait 하나를 같이 넣는다.
        if (eKind == BehaviorTreeManager::NODE_KIND::COMPOSITE)
            strOut += ", \"children\": [ { \"type\": \"Wait\", \"duration\": 0.5 } ]";

        strOut += " }";
        return strOut;
    }
}
