#pragma once
#include "../Core/Macro.h"
#include <functional>

namespace Engine
{
	// Optional render thread (Unreal's game thread / render thread split). Off
	// by default - an app that never calls SetEnabled(true) draws on the game
	// thread exactly as before.
	//
	// The immediate context has no lock, so the rule is ownership: exactly one
	// thread may touch it (and everything a draw reads) at a time.
	//
	//   game thread   | Submit(frame N) ... game work ... Sync() ... Submit(N+1)
	//   render thread |   draw + Present N .............. idle ......   draw N+1
	//
	// Between Submit and Sync the render thread owns the context; between Sync
	// and the next Submit the game thread does. Never more than one frame is
	// in flight, so input lag grows by less than a frame.
	//
	// By default the engine calls Sync at the top of every frame: drawing moves
	// to the other thread but nothing overlaps, and code written for one thread
	// stays correct. A scene that returns true from Scene::OverlapsRender takes
	// that over: its Update runs while the previous frame is still being drawn,
	// and it must call Sync itself before touching anything a draw reads.
	class ENGINE_DLL RenderThread
	{
		friend class Window;
		friend class RhiThread;

	public:
		// Takes effect at the top of the next frame.
		static void SetEnabled(bool bOn);
		static bool IsRunning();
		static bool IsRenderThread();
		// True when the calling thread may use the immediate context now.
		static bool OwnsContext();

		// Game thread: waits until the submitted frame is drawn and presented,
		// then runs what Enqueue held back. No-op when nothing is in flight, so
		// calling it twice costs nothing.
		static void Sync();
		// What Graphics::GetDeviceContext calls. A game-thread caller that does
		// not own the context gets a Sync instead of a race - a stall, never a
		// corrupted command stream. Debug builds log each such place once.
		static void SyncForContext();

		// ENQUEUE_RENDER_COMMAND: runs fn right away if this thread owns the
		// context, otherwise at the next Sync, in order. Capture by value - what
		// it points at must outlive the next Sync. Game or render thread only.
		static void Enqueue(std::function<void()> fn);

		// How often SyncForContext had to wait. Should stay still in a scene
		// that overlaps on purpose.
		static unsigned ImplicitSyncs();

	private:
		// Starts or stops the thread to match SetEnabled.
		static void Apply();
		static void Stop();
		// WaitForSingleObject for a thread that may own a window.
		static void WaitFor(HANDLE hEvent);
		// Hands a frame over. False without a thread - the caller draws it.
		static bool Submit(std::function<void()> fnFrame);
		// Milliseconds spent in Sync since the last call.
		static double TakeWaitMs();
		static unsigned __stdcall ThreadMain(void*);
	};
}
