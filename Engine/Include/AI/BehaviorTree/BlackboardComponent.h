#pragma once

#include "../../Component/Component.h"
#include "BTTypes.h"

#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

// 언리얼 UBlackboardData(키 정의 에셋) + UBlackboardComponent(런타임 값과
// 관찰자)에 해당한다.
//
// 언리얼과 같이 블랙보드는 **행동트리와 별개의 컴포넌트**다. AAIController 가
// BrainComponent 와 Blackboard 를 따로 들고 있는 것과 같은 이유다: 블랙보드는
// 트리가 없어도 뜻이 있고(다른 시스템이 읽고 쓴다), 트리를 갈아 끼워도
// 살아남아야 한다.

namespace Engine
{
    enum class BB_TYPE : uint8_t
    {
        NONE,
        BOOL,
        INT,
        FLOAT,
        VECTOR,
        OBJECT,     // 게임 쪽 포인터. 엔진은 무엇인지 모른다.
        STRING,
    };

    using BBKey = uint16_t;
    constexpr BBKey kInvalidBBKey = (std::numeric_limits<BBKey>::max)();

    // 관찰자가 통지를 받은 뒤 계속 볼 것인지. 언리얼
    // EBlackboardNotificationResult 다.
    enum class BB_NOTIFY : uint8_t { CONTINUE, REMOVE };

    // ---- 키 정의 (에셋. 트리마다 한 벌) ------------------------------------
    class ENGINE_DLL BlackboardData
    {
    public:
        // 이미 있는 이름이면 기존 키를 돌려준다 — 타입이 다르면 kInvalidBBKey.
        BBKey   AddKey(const std::string& strName, BB_TYPE eType);
        BBKey   GetKeyID(const std::string& strName) const;
        BB_TYPE GetKeyType(BBKey iKey) const;
        const std::string& GetKeyName(BBKey iKey) const;
        size_t  KeyCount() const { return m_vecKeys.size(); }

    private:
        struct KeyDef
        {
            std::string strName;
            BB_TYPE     eType = BB_TYPE::NONE;
        };

        std::vector<KeyDef>                    m_vecKeys;
        std::unordered_map<std::string, BBKey> m_mapNameToKey;
    };

    // ---- 런타임 값 (컴포넌트. 유닛마다 한 벌) ------------------------------
    class ENGINE_DLL BlackboardComponent : public Component
    {
    public:
        // 통지에 값을 싣지 않는다 (언리얼과 같다). 관찰자는 바뀐 키만 듣고
        // 값은 자기가 다시 읽는다 — 통지가 밀리거나 뭉쳐도 읽는 값이 늘
        // 최신이기 때문이다.
        using Observer = std::function<BB_NOTIFY(BlackboardComponent&, BBKey)>;

        virtual std::shared_ptr<Component> Clone() override;

        void InitFrom(const BlackboardData* pData);
        const BlackboardData* Data() const { return m_pData; }
        bool IsCompatibleWith(const BlackboardData* pData) const { return m_pData == pData; }

        BBKey GetKeyID(const std::string& strName) const;

        // 쓰기 — **값이 실제로 바뀔 때만** 통지한다. 이 한 줄이 프레임워크
        // 전체의 비용을 정한다: 매번 통지하면 그 키를 관찰하는 데코레이터가
        // 매 프레임 트리 검색을 걸어, 활성 노드를 기억하는 뜻이 사라진다.
        bool SetBool  (BBKey iKey, bool  b);
        bool SetInt   (BBKey iKey, int   i);
        bool SetFloat (BBKey iKey, float f);
        bool SetVector(BBKey iKey, float x, float y, float z);
        bool SetObject(BBKey iKey, void* p);
        bool SetString(BBKey iKey, const std::string& str);
        // 값을 지운다 (언리얼 ClearValue). OBJECT 를 nullptr 로 두는 것과
        // "값이 없다" 는 다르다 — 데코레이터의 IsSet 검사가 이것을 본다.
        bool ClearValue(BBKey iKey);

        bool  GetBool  (BBKey iKey) const;
        int   GetInt   (BBKey iKey) const;
        float GetFloat (BBKey iKey) const;
        void  GetVector(BBKey iKey, float& x, float& y, float& z) const;
        void* GetObject(BBKey iKey) const;
        const std::string& GetString(BBKey iKey) const;
        bool  IsSet    (BBKey iKey) const;

        // ---- 관찰 ---------------------------------------------------------
        // pOwner 는 해제용 손잡이다. 데코레이터가 가지에서 빠질 때
        // UnregisterFrom(this) 한 번으로 자기 관찰을 전부 거둔다.
        void RegisterObserver(BBKey iKey, const void* pOwner, Observer fnObserver);
        void UnregisterFrom(const void* pOwner);

        // 한 틱 안에서 여러 키를 고칠 때 통지를 뭉친다. 언리얼의
        // PauseObserverNotifications / ResumeObserverNotifications 이다 —
        // 서비스가 갈증·허기를 연달아 갱신할 때 트리 검색이 두 번 도는
        // 것을 막는다.
        void PauseObservers();
        void ResumeObservers(bool bSendQueued);

        // 디버그 뷰용.
        std::string DescribeKey(BBKey iKey) const;

    private:
        struct Value
        {
            BB_TYPE     eType = BB_TYPE::NONE;
            bool        bSet  = false;
            bool        b     = false;
            int         i     = 0;
            float       f     = 0.f;
            float       v[3]  = { 0.f, 0.f, 0.f };
            void*       p     = nullptr;
            std::string str;
        };

        struct ObserverEntry
        {
            BBKey       iKey    = kInvalidBBKey;
            const void* pOwner  = nullptr;
            Observer    fn;
            bool        bDead   = false;
        };

        void NotifyObservers(BBKey iKey);
        bool ValidKey(BBKey iKey, BB_TYPE eWant) const;

        const BlackboardData*      m_pData = nullptr;
        std::vector<Value>         m_vecValues;
        std::vector<ObserverEntry> m_vecObservers;

        // 통지 도중에 관찰자를 등록·해제하면 벡터가 흔들린다. 언리얼이
        // NotifyObserversRecursionCount 로 하는 것과 같은 자리다 — 도는
        // 동안에는 죽은 표시만 하고 다 돈 뒤에 걷어낸다.
        int m_iNotifyDepth = 0;
        int m_iDeadCount   = 0;

        int                m_iPauseDepth = 0;
        std::vector<BBKey> m_vecQueued;
    };
}
