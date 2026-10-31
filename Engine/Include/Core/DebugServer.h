#pragma once

#include "Macro.h"

namespace Engine
{
    // Handles one command line, returns the reply text (may be multi-line).
    //
    // The returned pointer only has to stay valid until the next call, so a
    // handler can hand back a pointer into its own static buffer. Keeping
    // std::string out of this signature keeps the DLL boundary clean, the
    // same reason CLogger has no STL members.
    typedef const char* (*DebugCommandFn)(const char* pLine, void* pUser);

    // Loopback command channel for driving the running app by text.
    //
    // Why a socket and not a command file: a file is fire-and-forget. You
    // write a line and never learn when it was consumed or what it did, so
    // the caller is back to sleeping and guessing. A socket carries the
    // reply, which is the entire point - "place house 24 31" answers
    // "ERR area not free" instead of silently doing nothing.
    //
    // Everything runs on the game thread: Poll() accepts, reads, dispatches
    // and answers, all from Update(). Commands therefore execute between
    // frames and never race the simulation. Nothing blocks - a quiet frame
    // costs one failed accept().
    //
    // SECURITY: binds 127.0.0.1 only, never 0.0.0.0. This is an execution
    // channel into the process (it can spawn buildings, grant resources and
    // control time), so the caller should only Init() it in debug builds.
    class ENGINE_DLL CDebugServer
    {
    private:
        CDebugServer();
        ~CDebugServer();

        static CDebugServer* m_pInst;

    public:
        static CDebugServer* GetInst()
        {
            if (!m_pInst)
            {
                m_pInst = dbg_new CDebugServer;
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

        // Starts listening. Returns false if the port is taken - that is not
        // fatal, the app just has no command channel.
        bool Init(unsigned short uPort = 27050);

        // Who answers the commands. Set this before Poll() does anything
        // useful; without it every line is answered with an error.
        void SetHandler(DebugCommandFn fn, void* pUser)
        {
            m_fnHandler = fn;
            m_pUser     = pUser;
        }

        // Call once per frame. Accepts one client, drains whatever it sent,
        // and answers each complete line.
        void Poll();

        // A handler returns this to say "the answer is not ready yet - hold
        // the connection and I will call CompleteDeferred later".
        //
        // This is what makes `step 600` useful: the reply lands when the 600
        // seconds have actually elapsed, so the caller blocks on the read
        // instead of sleeping and guessing. Compared by pointer identity, so
        // a handler must return exactly this.
        static const char* Deferred();

        bool IsDeferred() const { return m_bDeferred; }

        // Answers a deferred command. Ignored if nothing is pending.
        void CompleteDeferred(const char* pReply);

        bool IsListening() const { return m_bListening; }
        unsigned short Port() const { return m_uPort; }

    private:
        void CloseClient();
        void SendReply(const char* pReply);

        // Every reply ends with this line so a client knows where to stop
        // reading without guessing at timeouts.
        static const char* EndMarker() { return "--END--\n"; }

        unsigned long long m_hListen = ~0ull;   // SOCKET, kept opaque here
        unsigned long long m_hClient = ~0ull;
        bool               m_bListening = false;
        bool               m_bWinsock   = false;
        unsigned short     m_uPort      = 0;

        DebugCommandFn m_fnHandler = nullptr;
        void*          m_pUser     = nullptr;

        // While a deferred command is in flight the remaining input stays
        // buffered. Running the next line early would let it act on a world
        // the caller has not been told about yet.
        bool m_bDeferred = false;

        // Partial line carried between Poll() calls - TCP splits wherever
        // it likes and a command means nothing until its newline arrives.
        char m_szRx[8192] = {};
        int  m_iRxLen = 0;
    };
}
