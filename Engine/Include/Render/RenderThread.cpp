#include "RenderThread.h"
#include "../Core/Logger.h"
#include <atomic>
#include <process.h>
#include <vector>
#ifdef _DEBUG
#include <DbgHelp.h>
#include <unordered_set>
#pragma comment(lib, "dbghelp.lib")
#endif

namespace Engine
{
	namespace
	{
		HANDLE s_hThread = nullptr;
		HANDLE s_hWork = nullptr;	// auto reset: a frame (or the stop) is waiting
		HANDLE s_hIdle = nullptr;	// manual reset: nothing is being drawn
		std::atomic<bool> s_bWanted{ false };
		std::atomic<bool> s_bRunning{ false };
		// Written by the game thread only. The render thread reads it to answer
		// OwnsContext, where it is always true.
		std::atomic<bool> s_bInFlight{ false };
		std::atomic<DWORD> s_uGameThread{ 0 };
		std::atomic<DWORD> s_uRenderThread{ 0 };
		bool s_bStop = false;					// guarded by s_hWork
		std::function<void()> s_fnFrame;		// guarded by s_hWork / s_hIdle
		std::vector<std::function<void()>> s_vecCommands;	// game thread only
		double s_fWaitMs = 0.0;					// game thread only
		unsigned s_uImplicitSyncs = 0;			// game thread only

#ifdef _DEBUG
		void ReportImplicitSync()
		{
			void* apFrames[12] = {};
			ULONG uHash = 0;
			const USHORT iCount = CaptureStackBackTrace(3, _countof(apFrames), apFrames, &uHash);
			static std::unordered_set<ULONG> s_setSeen;

			if (!s_setSeen.insert(uHash).second)
			{
				return;
			}

			const HANDLE hProcess = GetCurrentProcess();
			static const bool s_bSymbols = SymInitialize(hProcess, nullptr, TRUE);
			std::string strStack;

			for (USHORT i = 0; i < iCount && s_bSymbols; ++i)
			{
				alignas(SYMBOL_INFO) char acSymbol[sizeof(SYMBOL_INFO) + 256] = {};
				SYMBOL_INFO* pSymbol = reinterpret_cast<SYMBOL_INFO*>(acSymbol);
				pSymbol->SizeOfStruct = sizeof(SYMBOL_INFO);
				pSymbol->MaxNameLen = 255;
				DWORD64 uOffset = 0;
				IMAGEHLP_LINE64 tLine = { sizeof(IMAGEHLP_LINE64) };
				DWORD uColumn = 0;

				if (!SymFromAddr(hProcess, reinterpret_cast<DWORD64>(apFrames[i]), &uOffset, pSymbol))
				{
					continue;
				}

				strStack += " < ";
				strStack += pSymbol->Name;

				if (SymGetLineFromAddr64(hProcess, reinterpret_cast<DWORD64>(apFrames[i]) - 1, &uColumn, &tLine))
				{
					strStack += ":" + std::to_string(tLine.LineNumber);
				}
			}

			LOG_WARN("RENDER", "game thread used the context while a frame was drawn - waited%s", strStack.c_str());
		}
#endif
	}

	void RenderThread::SetEnabled(bool bOn)
	{
		s_bWanted = bOn;
	}

	bool RenderThread::IsRunning()
	{
		return s_bRunning;
	}

	bool RenderThread::IsRenderThread()
	{
		return s_bRunning && GetCurrentThreadId() == s_uRenderThread;
	}

	bool RenderThread::OwnsContext()
	{
		if (!s_bRunning)
		{
			return true;
		}

		const DWORD uThread = GetCurrentThreadId();

		return s_bInFlight ? uThread == s_uRenderThread : uThread == s_uGameThread;
	}

	void RenderThread::WaitFor(HANDLE hEvent)
	{
		// Not a plain WaitForSingleObject: DXGI may send the window a message
		// from inside Present (mode switch, Alt+Enter), and SendMessage blocks
		// the presenting thread until the window's thread answers. Only sent
		// messages are answered here - posted ones stay for Window::Run.
		while (MsgWaitForMultipleObjectsEx(1, &hEvent, INFINITE, QS_SENDMESSAGE, MWMO_INPUTAVAILABLE) == WAIT_OBJECT_0 + 1)
		{
			MSG msg;
			PeekMessage(&msg, nullptr, 0, 0, PM_NOREMOVE | PM_QS_SENDMESSAGE);
		}
	}

	void RenderThread::Sync()
	{
		if (!s_bInFlight.load(std::memory_order_relaxed) || GetCurrentThreadId() != s_uGameThread)
		{
			return;
		}

		LARGE_INTEGER tFreq, tBeg, tEnd;
		QueryPerformanceFrequency(&tFreq);
		QueryPerformanceCounter(&tBeg);

		WaitFor(s_hIdle);

		QueryPerformanceCounter(&tEnd);
		s_fWaitMs += 1000.0 * (tEnd.QuadPart - tBeg.QuadPart) / tFreq.QuadPart;

		// A message answered in WaitFor may have come through here already.
		s_bInFlight = false;

		std::vector<std::function<void()>> vecCommands;
		vecCommands.swap(s_vecCommands);

		for (const std::function<void()>& fn : vecCommands)
		{
			fn();
		}
	}

	void RenderThread::SyncForContext()
	{
		if (!s_bInFlight.load(std::memory_order_relaxed) || GetCurrentThreadId() != s_uGameThread)
		{
			return;
		}

		++s_uImplicitSyncs;
#ifdef _DEBUG
		ReportImplicitSync();
#endif
		Sync();
	}

	void RenderThread::Enqueue(std::function<void()> fn)
	{
		if (OwnsContext())
		{
			fn();
			return;
		}

		assert(GetCurrentThreadId() == s_uGameThread);

		s_vecCommands.push_back(std::move(fn));
	}

	unsigned RenderThread::ImplicitSyncs()
	{
		return s_uImplicitSyncs;
	}

	void RenderThread::Apply()
	{
		if (s_bWanted == s_bRunning)
		{
			return;
		}

		if (!s_bWanted)
		{
			Stop();
			return;
		}

		s_uGameThread = GetCurrentThreadId();
		s_bStop = false;
		s_hWork = CreateEvent(nullptr, FALSE, FALSE, nullptr);
		s_hIdle = CreateEvent(nullptr, TRUE, TRUE, nullptr);

		unsigned uThread = 0;

		if (s_hWork && s_hIdle)
		{
			s_hThread = reinterpret_cast<HANDLE>(_beginthreadex(nullptr, 0, &RenderThread::ThreadMain, nullptr, CREATE_SUSPENDED, &uThread));
		}

		if (!s_hThread)
		{
			LOG_ERROR("RENDER", "render thread did not start - drawing on the game thread");
			s_bWanted = false;
			Stop();
			return;
		}

		s_uRenderThread = uThread;
		s_bRunning = true;
		SetThreadDescription(s_hThread, L"RenderThread");
		ResumeThread(s_hThread);

		LOG_INFO("RENDER", "render thread on");
	}

	void RenderThread::Stop()
	{
		if (s_hThread)
		{
			Sync();

			s_bStop = true;
			SetEvent(s_hWork);
			WaitForSingleObject(s_hThread, INFINITE);
			CloseHandle(s_hThread);
			s_hThread = nullptr;
			s_bRunning = false;

			LOG_INFO("RENDER", "render thread off");
		}

		if (s_hWork)
		{
			CloseHandle(s_hWork);
			s_hWork = nullptr;
		}

		if (s_hIdle)
		{
			CloseHandle(s_hIdle);
			s_hIdle = nullptr;
		}
	}

	bool RenderThread::Submit(std::function<void()> fnFrame)
	{
		if (!s_bRunning)
		{
			return false;
		}

		Sync();

		s_fnFrame = std::move(fnFrame);
		ResetEvent(s_hIdle);
		s_bInFlight = true;
		SetEvent(s_hWork);

		return true;
	}

	double RenderThread::TakeWaitMs()
	{
		const double fMs = s_fWaitMs;
		s_fWaitMs = 0.0;
		return fMs;
	}

	unsigned __stdcall RenderThread::ThreadMain(void*)
	{
		// A screenshot taken before Present encodes through WIC.
		const HRESULT hrCom = CoInitializeEx(nullptr, COINIT_MULTITHREADED);

		for (;;)
		{
			WaitForSingleObject(s_hWork, INFINITE);

			if (s_bStop)
			{
				break;
			}

			s_fnFrame();
			// What the frame captured goes before the game thread runs again.
			s_fnFrame = nullptr;

			SetEvent(s_hIdle);
		}

		if (SUCCEEDED(hrCom))
		{
			CoUninitialize();
		}

		return 0;
	}
}
