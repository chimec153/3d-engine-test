#pragma once

#include "Macro.h"
#include "Graphics.h"
#include "Timer.h"
#include <atomic>
#include <functional>
#include <unordered_map>

namespace Engine
{
	class ENGINE_DLL Window
	{
	private:
		static Window* m_pInst;
		static double  m_fPhaseMs;
		static std::atomic<double> m_fRenderMs;	// written where the frame is drawn
		static std::atomic<double> m_fPresentMs;
		static double  m_fWaitMs;
		static bool    m_bTickMask;

	public:
		// ---- Frame phase cost, and the switch that turns the tick masks
		// off. The frame counter cannot answer "did that help": when the
		// present is throttled, the wait lands in this process's CPU time
		// and swamps the difference. This times Input..PreDraw only - the
		// six walks over every object - and excludes Draw and Present.
		//
		// Smoothed 0.9 / 0.1 so one hitchy frame does not move it.
		static double PhaseMs()                { return m_fPhaseMs; }
		// Same smoothing. Draw without Present, Present alone, and how long the
		// game thread stood waiting for the render thread (0 without one).
		static double RenderMs()               { return m_fRenderMs; }
		static double PresentMs()              { return m_fPresentMs; }
		static double WaitMs()                 { return m_fWaitMs; }
		// false makes GameObject::NeedsPhase answer true for everything, so
		// the same build can be measured both ways (like the cull switch).
		static void SetTickMaskEnabled(bool b) { m_bTickMask = b; }
		static bool IsTickMaskEnabled()        { return m_bTickMask; }

	public:
		static Window* GetInst()
		{
			if (!m_pInst)
			{
				m_pInst = dbg_new Window;
			}

			return m_pInst;
		}
		static void DestroyInst()
		{
			if (m_pInst)
			{
				delete m_pInst;
				m_pInst = nullptr;
			}
		}

	public:
		Window();
		~Window();

		static void Shutdown();

	private:
		HWND m_hWnd;
		HINSTANCE m_hInst;
		bool m_bRun;
		std::shared_ptr<Timer> pTimer;
		// bStop moved to Timer — game-time pause is owned by the same
		// object that produces deltas. Use Window::GetInst()->GetTimer()
		// ->Stop() / Resume() from callers.
		int m_iWidth;
		int m_iHeight;
		bool m_bFullscreen;
		// Set while SetDisplayMode is moving the window. WM_SIZE arrives in
		// the middle of that, before the render targets have been rebuilt -
		// the listeners are fired once at the end instead.
		bool m_bApplyingMode;
		bool bCursorEnable;
		bool bLockRotate;
		float m_fFixedTime;
		std::function<void()> m_PrePresentCb;

		// Listeners fired from WndProc's WM_SIZE after m_iWidth/m_iHeight
		// are updated. Keyed by token so callers can unregister cleanly
		// (UIControl unregisters in its dtor). The current window style is
		// not user-resizable, so WM_SIZE only fires on minimize/restore
		// today — the callback is still load-bearing as the *only* hook
		// available if the window ever becomes resizable.
		std::unordered_map<int, std::function<void(int, int)>> m_mapResizeCallbacks;
		int m_iNextResizeToken = 0;

	public:
		void SetPrePresentCallback(std::function<void()> cb);

		int RegisterResizeCallback(std::function<void(int iWidth, int iHeight)> cb);
		void UnregisterResizeCallback(int iToken);

		// Resolution and windowed/fullscreen in one call - the two travel
		// together because either one rebuilds the swap chain. Fullscreen
		// here is a borderless window filling the monitor, so iWidth /
		// iHeight are ignored in that mode; windowed sizes are clamped to
		// the monitor so the title bar can't end up off-screen.
		//
		// Rebuilds the back buffer (Graphics::Resize) and every screen-sized
		// render target (RenderManager::Resize), then fires the resize
		// callbacks once. Call it from Update (a UI click), never from
		// inside a draw.
		bool SetDisplayMode(int iWidth, int iHeight, bool bFullscreen);
		bool IsFullscreen()	const;
		std::shared_ptr<Timer> GetTimer()	const;
		void CursorEnable();
		void CursorDisable();
		bool IsLockRotation()	const;
		int GetWidth()	const;
		int GetHeight()	const;
		bool IsCursorEnabled()	const;
		bool IsRun()	const;
		HWND GetWinHandle()	const;
		void StopRunning();
	public:
		bool Init(const TCHAR* pTitle, const TCHAR* pClass, HINSTANCE hInst, WNDPROC proc, int iWidth = 1280, int iHeight = 720);
		int Run();
		void Logic();

	private:
		bool Create(const TCHAR* pTitle, const TCHAR* pClass, HINSTANCE hInst, int iWidth = 1280, int iHeight = 720);
		int Register(const TCHAR* pClass, HINSTANCE hInst, WNDPROC proc);
		// Fires every registered resize listener with the current size.
		void NotifyResize();
		bool Input(float fDeltaTime);
		bool Update(float fDeltaTime);
		void FixedUpdate(float fDeltaTime);
		void Collision(float fDeltaTime);
		bool PostUpdate(float fDeltaTime);
		void PreDraw(float fDeltaTime);
		// Runs on the render thread when there is one.
		void Draw(float fDeltaTime);

	public:
		static LRESULT __stdcall WndProc(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam);

	private:
		static void Pick(class Collider* pSrc, class Collider* pDest, float fDeltaTime);
	};

}