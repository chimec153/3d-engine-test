#pragma once
#include "../Core/Macro.h"
#include <functional>

struct ID3D11DeviceContext;

namespace Engine
{
	// Optional RHI thread (Unreal's third thread). Off by default.
	//
	// While it runs, Graphics::GetDeviceContext returns a deferred context: the
	// thread that draws only records, and this thread executes the recorded list
	// on the immediate context and presents it.
	//
	//   render thread | record N ....... Submit | record N+1 ..... Submit
	//   RHI thread    |                         | execute + Present N ...
	//
	// One frame is in flight at most - Submit waits for the one before - so the
	// picture is up to one frame older than without the thread.
	//
	// The recorder follows the same ownership rule as the immediate context does
	// without this thread (see RenderThread.h): uploads the game thread makes
	// between Sync and Submit are recorded into the same list, in order.
	//
	// What a deferred context can not do has to come from the immediate one:
	//   reading back (Map READ)  Graphics::GetImmediateContext - waits
	//   GetData                  Enqueue - does not wait
	class ENGINE_DLL RhiThread
	{
		friend class Window;
		friend class Graphics;

	public:
		// Call before Window::Init. What the engine binds once at start (samplers,
		// the viewport) has to be recorded too, so it can not be turned on later.
		// Stays off when the driver has no command lists of its own - the
		// runtime's emulation is slower than not having the thread.
		static void SetEnabled(bool bOn);
		static bool IsRunning();

		// Runs fn on the RHI thread, after every list handed over so far and
		// before the one being recorded now. Without the thread it runs here and
		// now. Same callers as GetDeviceContext.
		static void Enqueue(std::function<void(ID3D11DeviceContext*)> fn);

		// Milliseconds, smoothed. Execute is what the thread takes off the one
		// that draws.
		static double ExecuteMs();
		static double PresentMs();

	private:
		// From Window::Init, right after the device is made.
		static void Start();
		static void Stop();
		// Hands over what was recorded. Called by the thread that owns the recorder.
		static void Submit(bool bPresent);
		// Submit without Present, then waits until it ran. After it the caller
		// may use the immediate context until its next Submit.
		static void Flush();
		static unsigned __stdcall ThreadMain(void*);
	};
}
