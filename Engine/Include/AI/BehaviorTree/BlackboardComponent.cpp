#include "BlackboardComponent.h"

namespace Engine
{
    namespace
    {
        const std::string g_strEmptyBB;
    }

    // ====================================================================
    //  BlackboardData
    // ====================================================================

    BBKey BlackboardData::AddKey(const std::string& strName, BB_TYPE eType)
    {
        auto it = m_mapNameToKey.find(strName);
        if (it != m_mapNameToKey.end())
        {
            // 같은 이름 같은 타입이면 그냥 그 키다. 트리 두 개가 같은
            // 블랙보드를 쓰면서 각자 키를 선언하는 것이 정상이다.
            return (m_vecKeys[it->second].eType == eType) ? it->second : kInvalidBBKey;
        }

        const BBKey iKey = static_cast<BBKey>(m_vecKeys.size());
        m_vecKeys.push_back({ strName, eType });
        m_mapNameToKey[strName] = iKey;
        return iKey;
    }

    BBKey BlackboardData::GetKeyID(const std::string& strName) const
    {
        auto it = m_mapNameToKey.find(strName);
        return (it != m_mapNameToKey.end()) ? it->second : kInvalidBBKey;
    }

    BB_TYPE BlackboardData::GetKeyType(BBKey iKey) const
    {
        return (iKey < m_vecKeys.size()) ? m_vecKeys[iKey].eType : BB_TYPE::NONE;
    }

    const std::string& BlackboardData::GetKeyName(BBKey iKey) const
    {
        return (iKey < m_vecKeys.size()) ? m_vecKeys[iKey].strName : g_strEmptyBB;
    }

    // ====================================================================
    //  BlackboardComponent
    // ====================================================================

    std::shared_ptr<Component> BlackboardComponent::Clone()
    {
        // 값은 복사하되 관찰자는 가져가지 않는다 — 관찰은 트리가 가지에
        // 붙을 때 다시 걸고, 복사해 오면 원본의 데코레이터를 가리키는
        // 죽은 손잡이가 된다.
        auto pNew = std::make_shared<BlackboardComponent>();
        pNew->m_pData     = m_pData;
        pNew->m_vecValues = m_vecValues;
        return pNew;
    }

    void BlackboardComponent::InitFrom(const BlackboardData* pData)
    {
        m_pData = pData;
        m_vecValues.clear();
        if (!pData)
            return;

        m_vecValues.resize(pData->KeyCount());
        for (size_t i = 0; i < m_vecValues.size(); ++i)
            m_vecValues[i].eType = pData->GetKeyType(static_cast<BBKey>(i));
    }

    BBKey BlackboardComponent::GetKeyID(const std::string& strName) const
    {
        return m_pData ? m_pData->GetKeyID(strName) : kInvalidBBKey;
    }

    bool BlackboardComponent::ValidKey(BBKey iKey, BB_TYPE eWant) const
    {
        return iKey < m_vecValues.size() && m_vecValues[iKey].eType == eWant;
    }

    // ---- 쓰기 ------------------------------------------------------------
    // 전부 같은 모양이다: 타입을 확인하고, **바뀔 때만** 통지한다.

    bool BlackboardComponent::SetBool(BBKey iKey, bool b)
    {
        if (!ValidKey(iKey, BB_TYPE::BOOL))
            return false;

        Value& t = m_vecValues[iKey];
        if (t.bSet && t.b == b)
            return true;

        t.b = b;
        t.bSet = true;
        NotifyObservers(iKey);
        return true;
    }

    bool BlackboardComponent::SetInt(BBKey iKey, int i)
    {
        if (!ValidKey(iKey, BB_TYPE::INT))
            return false;

        Value& t = m_vecValues[iKey];
        if (t.bSet && t.i == i)
            return true;

        t.i = i;
        t.bSet = true;
        NotifyObservers(iKey);
        return true;
    }

    bool BlackboardComponent::SetFloat(BBKey iKey, float f)
    {
        if (!ValidKey(iKey, BB_TYPE::FLOAT))
            return false;

        Value& t = m_vecValues[iKey];
        // 비트 비교다. 부동소수를 엡실론으로 비교하면 조금씩 흐르는 값
        // (갈증 게이지)이 영원히 "안 바뀐 것" 이 되어 통지가 끊긴다.
        //
        // 그래서 갈증 같은 연속값은 이 키에 그대로 싣지 않고, 서비스가
        // 임계와 비교해 BOOL 로 올려두는 것이 옳다 — 매 프레임 바뀌는
        // FLOAT 를 관찰하면 매 프레임 트리 검색이 돈다.
        if (t.bSet && t.f == f)
            return true;

        t.f = f;
        t.bSet = true;
        NotifyObservers(iKey);
        return true;
    }

    bool BlackboardComponent::SetVector(BBKey iKey, float x, float y, float z)
    {
        if (!ValidKey(iKey, BB_TYPE::VECTOR))
            return false;

        Value& t = m_vecValues[iKey];
        if (t.bSet && t.v[0] == x && t.v[1] == y && t.v[2] == z)
            return true;

        t.v[0] = x;
        t.v[1] = y;
        t.v[2] = z;
        t.bSet = true;
        NotifyObservers(iKey);
        return true;
    }

    bool BlackboardComponent::SetObject(BBKey iKey, void* p)
    {
        if (!ValidKey(iKey, BB_TYPE::OBJECT))
            return false;

        Value& t = m_vecValues[iKey];
        if (t.bSet && t.p == p)
            return true;

        t.p = p;
        t.bSet = true;
        NotifyObservers(iKey);
        return true;
    }

    bool BlackboardComponent::SetString(BBKey iKey, const std::string& str)
    {
        if (!ValidKey(iKey, BB_TYPE::STRING))
            return false;

        Value& t = m_vecValues[iKey];
        if (t.bSet && t.str == str)
            return true;

        t.str = str;
        t.bSet = true;
        NotifyObservers(iKey);
        return true;
    }

    bool BlackboardComponent::ClearValue(BBKey iKey)
    {
        if (iKey >= m_vecValues.size())
            return false;

        Value& t = m_vecValues[iKey];
        if (!t.bSet)
            return true;

        // 타입은 남긴다 — 키 정의에서 온 것이라 값과 함께 지우면 안 된다.
        const BB_TYPE eType = t.eType;
        t = Value{};
        t.eType = eType;

        NotifyObservers(iKey);
        return true;
    }

    // ---- 읽기 ------------------------------------------------------------

    bool  BlackboardComponent::GetBool  (BBKey iKey) const { return ValidKey(iKey, BB_TYPE::BOOL)   ? m_vecValues[iKey].b : false; }
    int   BlackboardComponent::GetInt   (BBKey iKey) const { return ValidKey(iKey, BB_TYPE::INT)    ? m_vecValues[iKey].i : 0; }
    float BlackboardComponent::GetFloat (BBKey iKey) const { return ValidKey(iKey, BB_TYPE::FLOAT)  ? m_vecValues[iKey].f : 0.f; }
    void* BlackboardComponent::GetObject(BBKey iKey) const { return ValidKey(iKey, BB_TYPE::OBJECT) ? m_vecValues[iKey].p : nullptr; }

    void BlackboardComponent::GetVector(BBKey iKey, float& x, float& y, float& z) const
    {
        if (!ValidKey(iKey, BB_TYPE::VECTOR))
        {
            x = y = z = 0.f;
            return;
        }

        const Value& t = m_vecValues[iKey];
        x = t.v[0];
        y = t.v[1];
        z = t.v[2];
    }

    const std::string& BlackboardComponent::GetString(BBKey iKey) const
    {
        return ValidKey(iKey, BB_TYPE::STRING) ? m_vecValues[iKey].str : g_strEmptyBB;
    }

    bool BlackboardComponent::IsSet(BBKey iKey) const
    {
        return iKey < m_vecValues.size() && m_vecValues[iKey].bSet;
    }

    std::string BlackboardComponent::DescribeKey(BBKey iKey) const
    {
        if (iKey >= m_vecValues.size() || !m_pData)
            return "?";

        const Value& t = m_vecValues[iKey];
        std::string str = m_pData->GetKeyName(iKey) + "=";

        if (!t.bSet)
            return str + "(unset)";

        switch (t.eType)
        {
        case BB_TYPE::BOOL:   return str + (t.b ? "true" : "false");
        case BB_TYPE::INT:    return str + std::to_string(t.i);
        case BB_TYPE::FLOAT:  return str + std::to_string(t.f);
        case BB_TYPE::VECTOR: return str + "(" + std::to_string(t.v[0]) + ","
                                            + std::to_string(t.v[1]) + ","
                                            + std::to_string(t.v[2]) + ")";
        case BB_TYPE::OBJECT: return str + (t.p ? "obj" : "null");
        case BB_TYPE::STRING: return str + t.str;
        default:              return str + "?";
        }
    }

    // ---- 관찰 ------------------------------------------------------------

    void BlackboardComponent::RegisterObserver(BBKey iKey, const void* pOwner, Observer fnObserver)
    {
        if (iKey >= m_vecValues.size() || !fnObserver)
            return;

        m_vecObservers.push_back({ iKey, pOwner, std::move(fnObserver), false });
    }

    void BlackboardComponent::UnregisterFrom(const void* pOwner)
    {
        if (m_iNotifyDepth > 0)
        {
            // 통지 도중이다 — 죽은 표시만 하고 다 돈 뒤에 걷어낸다.
            // 여기서 지우면 NotifyObservers 가 밟고 있는 벡터가 움직인다.
            for (ObserverEntry& t : m_vecObservers)
            {
                if (t.pOwner == pOwner && !t.bDead)
                {
                    t.bDead = true;
                    ++m_iDeadCount;
                }
            }
            return;
        }

        for (size_t i = m_vecObservers.size(); i-- > 0; )
        {
            if (m_vecObservers[i].pOwner == pOwner)
                m_vecObservers.erase(m_vecObservers.begin() + i);
        }
    }

    void BlackboardComponent::PauseObservers()
    {
        ++m_iPauseDepth;
    }

    void BlackboardComponent::ResumeObservers(bool bSendQueued)
    {
        if (m_iPauseDepth > 0)
            --m_iPauseDepth;

        if (m_iPauseDepth > 0)
            return;

        std::vector<BBKey> vecPending;
        vecPending.swap(m_vecQueued);

        if (!bSendQueued)
            return;

        // 같은 키가 여러 번 밀렸으면 한 번만 통지한다. 관찰자는 값을 자기가
        // 다시 읽으므로 두 번 부를 이유가 없다.
        for (size_t i = 0; i < vecPending.size(); ++i)
        {
            bool bDup = false;
            for (size_t j = 0; j < i; ++j)
            {
                if (vecPending[j] == vecPending[i])
                {
                    bDup = true;
                    break;
                }
            }

            if (!bDup)
                NotifyObservers(vecPending[i]);
        }
    }

    void BlackboardComponent::NotifyObservers(BBKey iKey)
    {
        if (m_iPauseDepth > 0)
        {
            m_vecQueued.push_back(iKey);
            return;
        }

        ++m_iNotifyDepth;

        // 인덱스로 돈다 — 관찰자가 통지를 받아 트리 검색을 걸면 그 안에서
        // 또 등록·해제가 일어나 벡터가 재할당될 수 있다.
        for (size_t i = 0; i < m_vecObservers.size(); ++i)
        {
            if (m_vecObservers[i].bDead || m_vecObservers[i].iKey != iKey)
                continue;

            // 콜백을 복사해 부른다. 부르는 도중에 벡터가 커지면 참조가
            // 죽는다 — 실제로 데코레이터가 가지를 바꾸면서 그렇게 된다.
            Observer fn = m_vecObservers[i].fn;
            if (fn(*this, iKey) == BB_NOTIFY::REMOVE && i < m_vecObservers.size())
            {
                if (!m_vecObservers[i].bDead)
                {
                    m_vecObservers[i].bDead = true;
                    ++m_iDeadCount;
                }
            }
        }

        --m_iNotifyDepth;

        if (m_iNotifyDepth == 0 && m_iDeadCount > 0)
        {
            for (size_t i = m_vecObservers.size(); i-- > 0; )
            {
                if (m_vecObservers[i].bDead)
                    m_vecObservers.erase(m_vecObservers.begin() + i);
            }
            m_iDeadCount = 0;
        }
    }
}
