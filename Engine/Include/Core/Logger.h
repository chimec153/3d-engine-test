#pragma once

#include "Macro.h"

namespace Engine
{
    // 로그 한 줄의 무게. ERROR 는 wingdi.h 가 매크로로 쓰고 있어서 ERR 이다.
    enum class ELogLevel
    {
        LV_TRACE,   // 매 프레임 나올 수 있는 것
        LV_INFO,    // 한 번 일어나는 것 (씬 전환, 배치 성공)
        LV_WARN,    // 의도한 경로지만 알고는 있어야 하는 것 (거부, 대체)
        LV_ERROR,   // 하려던 일을 못 한 것
        LV_OFF      // SetMinLevel 전용 — 전부 끈다
    };

    // 엔진 전역 로그.
    //
    // 왜 엔진에 있는가: 소비자가 셋(Client / Editor / 게임)이고, 정작 로그가
    // 가장 필요한 실패는 엔진 안에서 난다 (셰이더 컴파일, 리소스 로드, 메시
    // 임포트). 지금은 그런 자리마다 OutputDebugString 이 흩어져 있어서 디버거
    // 없이는 아무것도 볼 수 없고, 수준도 채널도 없어 걸러낼 수가 없다.
    //
    // 파일과 디버거 출력창 양쪽으로 나간다. 파일은 실행할 때마다 새로 쓴다 —
    // 쌓아두면 어느 실행의 줄인지 구분하는 일이 먼저가 된다.
    //
    // 멤버에 STL 을 두지 않는다. dllexport 하는 클래스가 std::string 이나
    // std::mutex 를 들면 C4251 이 뜨고, 그 경고는 "DLL 양쪽의 STL 구현이
    // 같아야 한다" 는 실제 제약을 가리킨다. FILE* 과 CRITICAL_SECTION 이면
    // 그 제약이 없다.
    class ENGINE_DLL CLogger
    {
    private:
        CLogger();
        ~CLogger();

        static CLogger* m_pInst;

    public:
        static CLogger* GetInst()
        {
            if (!m_pInst)
            {
                m_pInst = dbg_new CLogger;
            }

            return m_pInst;
        }
        static void DestoryInst()
        {
            if (m_pInst)
            {
                delete m_pInst;
                m_pInst = nullptr;
            }
        }

        // 로그 파일을 연다. CPathManager::Init 뒤에 부를 것 — 파일이 놓일
        // 뿌리를 거기서 얻는다. 실패해도 로그는 죽지 않는다: 파일만 없고
        // 디버거 출력은 그대로 나간다.
        bool Init();

        // pChannel 은 "BUILD", "AI", "SAVE" 처럼 짧은 정적 문자열.
        // 수준으로 거르고 채널로 찾는다.
        void Write(ELogLevel eLevel, const char* pChannel, const char* pFormat, ...);

        // 이 수준 아래는 버린다. 기본은 TRACE (전부 적는다).
        void SetMinLevel(ELogLevel eLevel) { m_eMinLevel = eLevel; }
        ELogLevel GetMinLevel() const { return m_eMinLevel; }

        // 디버거 출력창으로도 보낼지. 기본 켜짐.
        void SetEcho(bool bOn) { m_bEcho = bOn; }

        // 지금 쓰고 있는 파일 경로 (없으면 빈 문자열).
        const char* Path() const { return m_szPath; }

    private:
        FILE*             m_pFile   = nullptr;
        ELogLevel         m_eMinLevel = ELogLevel::LV_TRACE;
        bool              m_bEcho   = true;
        bool              m_bLockReady = false;
        CRITICAL_SECTION  m_tLock{};
        char              m_szPath[MAX_PATH] = {};
    };
}

// 부르는 쪽이 짧아야 실제로 쓰인다.
//   LOG_WARN("BUILD", "refused (%d,%d): would seal", cx, cz);
#define LOG_TRACE(ch, ...) Engine::CLogger::GetInst()->Write(Engine::ELogLevel::LV_TRACE, ch, __VA_ARGS__)
#define LOG_INFO(ch, ...)  Engine::CLogger::GetInst()->Write(Engine::ELogLevel::LV_INFO,  ch, __VA_ARGS__)
#define LOG_WARN(ch, ...)  Engine::CLogger::GetInst()->Write(Engine::ELogLevel::LV_WARN,  ch, __VA_ARGS__)
#define LOG_ERROR(ch, ...) Engine::CLogger::GetInst()->Write(Engine::ELogLevel::LV_ERROR,   ch, __VA_ARGS__)
