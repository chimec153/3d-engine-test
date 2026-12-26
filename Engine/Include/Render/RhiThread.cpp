#include "RhiThread.h"
#include "RenderThread.h"
#include "../Core/Graphics.h"
#include "../Core/Logger.h"
#include <atomic>
#include <process.h>
#include <vector>
#include <wrl/client.h>

namespace Engine
{
	namespace
	{
		// Unity builds put this next to RenderThread.cpp - hence the names.
		struct RhiJob
		{
			// Run before the list, in order.
			std::vector<std::function<void(ID3D11DeviceContext*)>> vecCommands;
			Microsoft::WRL::ComPtr<ID3D11CommandList> pList;
			bool bPresent = false;
		};

		HANDLE s_hRhiThread = nullptr;
		HANDLE s_hRhiWork = nullptr;	// auto reset: a job (or the stop) is waiting
		HANDLE s_hRhiIdle = nullptr;	// manual reset: no job is running
		bool s_bRhiWanted = false;
		std::atomic<bool> s_bRhiRunning{ false };
		bool s_bRhiStop = false;		// guarded by s_hRhiWork
		RhiJob s_tRhiJob;					// guarded by s_hRhiWork / s_hRhiIdle
		std::vector<std::function<void(ID3D11DeviceContext*)>> s_vecRhiCommands;	// owner of the recorder only
		std::atomic<double> s_fRhiExecuteMs{ 0.0 };
		std::atomic<double> s_fRhiPresentMs{ 0.0 };
	}

	void RhiThread::SetEnabled(bool bOn)
	{
		s_bRhiWanted = bOn;
	}

	bool RhiThread::IsRunning()
	{
		return s_bRhiRunning;
	}

	void RhiThread::Enqueue(std::function<void(ID3D11DeviceContext*)> fn)
	{
		if (!s_bRhiRunning)
		{
			fn(Graphics::GetInst()->GetDeviceContext());
			return;
		}

		s_vecRhiCommands.push_back(std::move(fn));
	}

	double RhiThread::ExecuteMs()
	{
		return s_fRhiExecuteMs;
	}

	double RhiThread::PresentMs()
	{
		return s_fRhiPresentMs;
	}

	void RhiThread::Start()
	{
		if (!s_bRhiWanted || s_bRhiRunning)
		{
			return;
		}

		D3D11_FEATURE_DATA_THREADING tThreading = {};

		if (FAILED(Graphics::GetInst()->GetDevice()->CheckFeatureSupport(D3D11_FEATURE_THREADING, &tThreading, sizeof(tThreading)))
			|| !tThreading.DriverCommandLists)
		{
			LOG_WARN("RENDER", "the driver has no command lists - RHI thread stays off");
			return;
		}

		s_bRhiStop = false;
		s_hRhiWork = CreateEvent(nullptr, FALSE, FALSE, nullptr);
		s_hRhiIdle = CreateEvent(nullptr, TRUE, TRUE, nullptr);

		if (s_hRhiWork && s_hRhiIdle && Graphics::GetInst()->StartRecording())
		{
			s_hRhiThread = reinterpret_cast<HANDLE>(_beginthreadex(nullptr, 0, &RhiThread::ThreadMain, nullptr, 0, nullptr));
		}

		if (!s_hRhiThread)
		{
			LOG_ERROR("RENDER", "RHI thread did not start");
			Stop();
			return;
		}

		SetThreadDescription(s_hRhiThread, L"RHIThread");
		s_bRhiRunning = true;

		LOG_INFO("RENDER", "RHI thread on");
	}

	void RhiThread::Stop()
	{
		RenderThread::Sync();

		if (s_hRhiThread)
		{
			Flush();

			s_bRhiStop = true;
			SetEvent(s_hRhiWork);
			WaitForSingleObject(s_hRhiThread, INFINITE);
			CloseHandle(s_hRhiThread);
			s_hRhiThread = nullptr;
			s_bRhiRunning = false;

			LOG_INFO("RENDER", "RHI thread off");
		}

		Graphics::GetInst()->StopRecording();

		if (s_hRhiWork)
		{
			CloseHandle(s_hRhiWork);
			s_hRhiWork = nullptr;
		}

		if (s_hRhiIdle)
		{
			CloseHandle(s_hRhiIdle);
			s_hRhiIdle = nullptr;
		}
	}

	void RhiThread::Submit(bool bPresent)
	{
		RhiJob tJob;
		tJob.vecCommands.swap(s_vecRhiCommands);
		tJob.bPresent = bPresent;
		Graphics::GetInst()->FinishRecording(tJob.pList.GetAddressOf());

		RenderThread::WaitFor(s_hRhiIdle);

		s_tRhiJob = std::move(tJob);
		ResetEvent(s_hRhiIdle);
		SetEvent(s_hRhiWork);
	}

	void RhiThread::Flush()
	{
		if (!s_bRhiRunning)
		{
			return;
		}

		Submit(false);
		RenderThread::WaitFor(s_hRhiIdle);
	}

	unsigned __stdcall RhiThread::ThreadMain(void*)
	{
		LARGE_INTEGER tFreq, tBeg, tExecuted, tEnd;
		QueryPerformanceFrequency(&tFreq);

		for (;;)
		{
			WaitForSingleObject(s_hRhiWork, INFINITE);

			if (s_bRhiStop)
			{
				break;
			}

			Graphics* pGraphics = Graphics::GetInst();

			QueryPerformanceCounter(&tBeg);

			for (const std::function<void(ID3D11DeviceContext*)>& fn : s_tRhiJob.vecCommands)
			{
				fn(pGraphics->Immediate());
			}

			if (s_tRhiJob.pList)
			{
				// Nothing else draws on the immediate context, so there is no
				// state of its own to put back.
				pGraphics->Immediate()->ExecuteCommandList(s_tRhiJob.pList.Get(), FALSE);
			}

			QueryPerformanceCounter(&tExecuted);

			if (s_tRhiJob.bPresent)
			{
				pGraphics->Present();

				QueryPerformanceCounter(&tEnd);
				s_fRhiExecuteMs = s_fRhiExecuteMs * 0.9 + (1000.0 * (tExecuted.QuadPart - tBeg.QuadPart) / tFreq.QuadPart) * 0.1;
				s_fRhiPresentMs = s_fRhiPresentMs * 0.9 + (1000.0 * (tEnd.QuadPart - tExecuted.QuadPart) / tFreq.QuadPart) * 0.1;
			}

			// The list holds what it draws with - let go before anyone resizes.
			s_tRhiJob = RhiJob();

			SetEvent(s_hRhiIdle);
		}

		return 0;
	}
}
