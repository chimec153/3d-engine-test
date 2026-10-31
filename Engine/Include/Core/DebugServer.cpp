// WinSock2 must come before anything that pulls in <Windows.h>, which
// drags in the legacy winsock.h and redefines every socket type. Macro.h
// (via DebugServer.h) includes Windows.h, so these two lead.
//
// This file is also excluded from the unity build for the same reason: in
// a merged translation unit some earlier .cpp has already included
// Windows.h and the include order here would not matter.
#include <WinSock2.h>
#include <WS2tcpip.h>

#include "DebugServer.h"
#include "Logger.h"

#include <cstring>

#pragma comment(lib, "ws2_32.lib")

namespace Engine
{
    CDebugServer* CDebugServer::m_pInst = nullptr;

    namespace
    {
        const unsigned long long kNoSocket = ~0ull;   // INVALID_SOCKET widened

        // Identity matters, not content - Deferred() hands back this address.
        const char kDeferredSentinel[] = "";
    }

    const char* CDebugServer::Deferred()
    {
        return kDeferredSentinel;
    }

    CDebugServer::CDebugServer()
    {
    }

    CDebugServer::~CDebugServer()
    {
        CloseClient();

        if (m_hListen != kNoSocket)
        {
            ::closesocket(static_cast<SOCKET>(m_hListen));
            m_hListen = kNoSocket;
        }

        if (m_bWinsock)
        {
            ::WSACleanup();
            m_bWinsock = false;
        }
    }

    bool CDebugServer::Init(unsigned short uPort)
    {
        WSADATA tData = {};
        if (::WSAStartup(MAKEWORD(2, 2), &tData) != 0)
        {
            LOG_ERROR("DEBUGSRV", "WSAStartup failed");
            return false;
        }
        m_bWinsock = true;

        SOCKET hListen = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (hListen == INVALID_SOCKET)
        {
            LOG_ERROR("DEBUGSRV", "socket() failed (%d)", ::WSAGetLastError());
            return false;
        }

        // Loopback only. Binding INADDR_ANY would expose command execution
        // to the network.
        sockaddr_in tAddr = {};
        tAddr.sin_family = AF_INET;
        tAddr.sin_port   = ::htons(uPort);
        tAddr.sin_addr.s_addr = ::htonl(INADDR_LOOPBACK);

        if (::bind(hListen, reinterpret_cast<sockaddr*>(&tAddr), sizeof(tAddr)) == SOCKET_ERROR)
        {
            LOG_WARN("DEBUGSRV", "port %u unavailable (%d) - no command channel",
                     uPort, ::WSAGetLastError());
            ::closesocket(hListen);
            return false;
        }

        if (::listen(hListen, 1) == SOCKET_ERROR)
        {
            LOG_ERROR("DEBUGSRV", "listen() failed (%d)", ::WSAGetLastError());
            ::closesocket(hListen);
            return false;
        }

        // Non-blocking: Poll() must never stall a frame.
        u_long ulNonBlock = 1;
        ::ioctlsocket(hListen, FIONBIO, &ulNonBlock);

        m_hListen    = static_cast<unsigned long long>(hListen);
        m_uPort      = uPort;
        m_bListening = true;

        LOG_INFO("DEBUGSRV", "listening on 127.0.0.1:%u", uPort);
        return true;
    }

    void CDebugServer::CloseClient()
    {
        if (m_hClient != kNoSocket)
        {
            ::closesocket(static_cast<SOCKET>(m_hClient));
            m_hClient = kNoSocket;
        }
        m_iRxLen = 0;

        // A deferred command loses its listener when the client goes away.
        // Clearing it here keeps the next client from inheriting the wait.
        m_bDeferred = false;
    }

    void CDebugServer::SendReply(const char* pReply)
    {
        if (m_hClient == kNoSocket || !pReply)
            return;

        const SOCKET hClient = static_cast<SOCKET>(m_hClient);
        const int iLen = static_cast<int>(std::strlen(pReply));
        if (iLen > 0)
        {
            ::send(hClient, pReply, iLen, 0);
            if (pReply[iLen - 1] != '\n')
                ::send(hClient, "\n", 1, 0);
        }
        ::send(hClient, EndMarker(), static_cast<int>(std::strlen(EndMarker())), 0);
    }

    void CDebugServer::CompleteDeferred(const char* pReply)
    {
        if (!m_bDeferred)
            return;

        m_bDeferred = false;
        SendReply(pReply ? pReply : "OK");
    }

    void CDebugServer::Poll()
    {
        if (!m_bListening)
            return;

        // Hold everything until the pending command answers. Reading more
        // input now would let the next command run inside a step the caller
        // still believes is in progress.
        if (m_bDeferred)
            return;

        // One client at a time. A second caller waits in the backlog, which
        // is the right shape for a debug channel - two drivers issuing
        // commands into one world is a confusion, not a feature.
        if (m_hClient == kNoSocket)
        {
            SOCKET hNew = ::accept(static_cast<SOCKET>(m_hListen), nullptr, nullptr);
            if (hNew == INVALID_SOCKET)
                return;   // WSAEWOULDBLOCK on a quiet frame

            u_long ulNonBlock = 1;
            ::ioctlsocket(hNew, FIONBIO, &ulNonBlock);
            m_hClient = static_cast<unsigned long long>(hNew);
            m_iRxLen  = 0;
            LOG_INFO("DEBUGSRV", "client connected");
        }

        const SOCKET hClient = static_cast<SOCKET>(m_hClient);

        for (;;)
        {
            char szChunk[2048];
            const int iGot = ::recv(hClient, szChunk, sizeof(szChunk), 0);

            if (iGot == 0)
            {
                LOG_INFO("DEBUGSRV", "client disconnected");
                CloseClient();
                return;
            }
            if (iGot < 0)
            {
                if (::WSAGetLastError() == WSAEWOULDBLOCK)
                    return;   // nothing more this frame
                CloseClient();
                return;
            }

            // Overflowing the line buffer means the peer is not speaking our
            // protocol. Drop what we have rather than grow without bound.
            if (m_iRxLen + iGot > static_cast<int>(sizeof(m_szRx)) - 1)
            {
                LOG_WARN("DEBUGSRV", "line buffer overflow - dropping input");
                m_iRxLen = 0;
                continue;
            }

            std::memcpy(m_szRx + m_iRxLen, szChunk, static_cast<size_t>(iGot));
            m_iRxLen += iGot;
            m_szRx[m_iRxLen] = '\0';

            // Execute every complete line we now hold.
            for (;;)
            {
                char* pNl = static_cast<char*>(std::memchr(m_szRx, '\n',
                                                           static_cast<size_t>(m_iRxLen)));
                if (!pNl)
                    break;

                *pNl = '\0';
                const int iLineLen = static_cast<int>(pNl - m_szRx);

                // Tolerate CRLF from telnet and friends.
                if (iLineLen > 0 && m_szRx[iLineLen - 1] == '\r')
                    m_szRx[iLineLen - 1] = '\0';

                const char* pReply = m_fnHandler
                    ? m_fnHandler(m_szRx, m_pUser)
                    : "ERR no handler";
                if (!pReply)
                    pReply = "ERR null reply";

                // Consume the line before answering: a deferred command must
                // not be re-run when Poll comes back next frame.
                const int iUsed = iLineLen + 1;
                m_iRxLen -= iUsed;
                std::memmove(m_szRx, m_szRx + iUsed, static_cast<size_t>(m_iRxLen));
                m_szRx[m_iRxLen] = '\0';

                if (pReply == Deferred())
                {
                    m_bDeferred = true;
                    return;   // whatever else is buffered waits its turn
                }

                SendReply(pReply);
            }
        }
    }
}
