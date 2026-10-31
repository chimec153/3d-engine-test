#include "Logger.h"
#include "PathManager.h"

#include <cstdarg>
#include <cstdio>
#include <share.h>

namespace Engine
{
    CLogger* CLogger::m_pInst = nullptr;

    namespace
    {
        const char* LogLevelTag(ELogLevel e)
        {
            switch (e)
            {
            case ELogLevel::LV_TRACE: return "TRACE";
            case ELogLevel::LV_INFO:  return "INFO ";
            case ELogLevel::LV_WARN:  return "WARN ";
            case ELogLevel::LV_ERROR:   return "ERROR";
            default:               return "?????";
            }
        }
    }

    CLogger::CLogger()
    {
        ::InitializeCriticalSection(&m_tLock);
        m_bLockReady = true;
    }

    CLogger::~CLogger()
    {
        if (m_pFile)
        {
            std::fclose(m_pFile);
            m_pFile = nullptr;
        }

        if (m_bLockReady)
        {
            ::DeleteCriticalSection(&m_tLock);
            m_bLockReady = false;
        }
    }

    bool CLogger::Init()
    {
        char szDir[MAX_PATH] = {};

        // 뿌리는 PathManager 가 안다. 아직 없으면 실행 폴더에 남긴다 —
        // 로그가 사라지는 것보다 엉뚱한 데 생기는 편이 낫다.
        if (const TCHAR* pRoot = CPathManager::GetInst()->FindPath())
        {
#ifdef UNICODE
            ::WideCharToMultiByte(CP_ACP, 0, pRoot, -1, szDir, MAX_PATH, nullptr, nullptr);
#else
            ::strcpy_s(szDir, pRoot);
#endif
        }

        ::strcat_s(szDir, "Log");
        ::CreateDirectoryA(szDir, nullptr);

        ::strcpy_s(m_szPath, szDir);
        ::strcat_s(m_szPath, "\\engine.log");

        // 실행할 때마다 새로 쓴다. 이어 붙이면 "어느 실행의 줄인가" 를
        // 가리는 일이 로그를 읽는 첫 단계가 된다.
        //
        // 남이 읽는 것은 막지 않는다(_SH_DENYWR). fopen 은 배타로 열어서
        // 게임이 도는 동안 로그를 열 수가 없는데, 로그를 가장 보고 싶은
        // 때가 바로 도는 동안이다.
        m_pFile = ::_fsopen(m_szPath, "wt", _SH_DENYWR);
        if (!m_pFile)
        {
            m_pFile = nullptr;
            m_szPath[0] = '\0';
            return false;
        }

        SYSTEMTIME tNow = {};
        ::GetLocalTime(&tNow);
        std::fprintf(m_pFile, "# engine log  %04d-%02d-%02d %02d:%02d:%02d\n",
                     tNow.wYear, tNow.wMonth, tNow.wDay,
                     tNow.wHour, tNow.wMinute, tNow.wSecond);
        std::fflush(m_pFile);
        return true;
    }

    void CLogger::Write(ELogLevel eLevel, const char* pChannel, const char* pFormat, ...)
    {
        if (eLevel < m_eMinLevel || eLevel == ELogLevel::LV_OFF)
            return;
        if (!pFormat)
            return;

        char szBody[1024];
        va_list args;
        va_start(args, pFormat);
        const int iLen = ::vsnprintf(szBody, sizeof(szBody), pFormat, args);
        va_end(args);
        if (iLen < 0)
            return;

        SYSTEMTIME tNow = {};
        ::GetLocalTime(&tNow);

        char szLine[1200];
        ::_snprintf_s(szLine, _TRUNCATE, "[%02d:%02d:%02d.%03d][%s][%s] %s\n",
                      tNow.wHour, tNow.wMinute, tNow.wSecond, tNow.wMilliseconds,
                      LogLevelTag(eLevel), pChannel ? pChannel : "-", szBody);

        // 로딩 스레드가 있어서 두 곳에서 들어올 수 있다.
        if (m_bLockReady)
            ::EnterCriticalSection(&m_tLock);

        if (m_pFile)
        {
            std::fputs(szLine, m_pFile);
            // 매 줄 흘려보낸다. 크래시로 죽는 순간의 마지막 줄이 가장
            // 알고 싶은 줄인데, 버퍼에 남아 있으면 그게 사라진다.
            std::fflush(m_pFile);
        }

        if (m_bEcho)
            ::OutputDebugStringA(szLine);

        if (m_bLockReady)
            ::LeaveCriticalSection(&m_tLock);
    }
}
