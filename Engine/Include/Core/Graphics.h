#pragma once

#include "Ptr.h"
#include <atomic>

struct ID3D12Device;
struct ID3D12CommandQueue;

namespace Engine
{
	// Phase E7 — centralized "what's currently bound to the device context"
	// cache. Replaces the per-Bindable-subclass static caches
	// (VertexShader::s_pBoundVS, PixelShader::s_pBoundPS, ..., Texture::s_pBound)
	// with one struct held by Graphics. Each Bindable's Bind() consults this
	// cache to skip redundant XSSet calls; RenderManager calls Reset() at
	// pass boundaries instead of 6 individual ResetBoundCache() invocations.
	struct ENGINE_DLL BindCache
	{
		static constexpr int kSamplerSlots = 8;
		static constexpr int kTextureSlots = 64;

		ID3D11VertexShader*       pBoundVS                  = nullptr;
		ID3D11PixelShader*        pBoundPS                  = nullptr;
		ID3D11InputLayout*        pBoundIL                  = nullptr;
		D3D_PRIMITIVE_TOPOLOGY    eBoundTopology            = D3D_PRIMITIVE_TOPOLOGY_UNDEFINED;
		ID3D11SamplerState*       pBoundSamplers[kSamplerSlots] = {};
		ID3D11ShaderResourceView* pBoundTextures[kTextureSlots] = {};

		void Reset()
		{
			pBoundVS = nullptr;
			pBoundPS = nullptr;
			pBoundIL = nullptr;
			eBoundTopology = D3D_PRIMITIVE_TOPOLOGY_UNDEFINED;
			for (int i = 0; i < kSamplerSlots; ++i) pBoundSamplers[i] = nullptr;
			for (int i = 0; i < kTextureSlots; ++i) pBoundTextures[i] = nullptr;
		}
	};

	class ENGINE_DLL Graphics
	{
		friend class RhiThread;
		friend class Bindable;
		friend class ImguiManager;

	public:
		Graphics();
		~Graphics() = default;

	private:
		static Graphics* m_pInst;

	public:
		static Graphics* GetInst()
		{
			if (!m_pInst)
			{
				m_pInst = dbg_new Graphics;
			}

			return m_pInst;
		}

		static void DestroyInst();

		// DX12 (Graphics12.cpp). Asks the next Init - only that one - to make a
		// D3D12 device and stand the usual D3D11 one on top of it (D3D11On12), so
		// everything written for D3D11 keeps working and new passes can use
		// GetDevice12. Without mesh shaders, or if anything fails, Init falls back
		// to plain D3D11 and Dx12Refusal says why. Static, so the class layout
		// clients compiled against stays the same.
		static void RequestDx12(unsigned uMinShaderModel = 0x65);
		static ID3D12Device* GetDevice12();			// nullptr on D3D11
		static ID3D12CommandQueue* GetQueue12();	// nullptr on D3D11
		static const wchar_t* Dx12Refusal();		// L"" when it worked or was not asked for
		// Errors the D3D12 debug layer has reported since Init, still there after
		// DestroyInst. -1 when a debug build could not listen; 0 in release builds.
		static int Dx12ErrorCount();
		static const wchar_t* AdapterName();		// either way

	private:
		CPtr<ID3D11Device> pDevice;
		CPtr<IDXGISwapChain> pSwapChain;
		CPtr<ID3D11DeviceContext> pDeviceContext;
		CPtr<ID3D11RenderTargetView> pRenderTargetView;
		CPtr<ID3D11DepthStencilView> pDepthStencilView;
		std::shared_ptr<class Camera> pCamera[static_cast<int>(CAMERA_TYPE::END)];
		std::shared_ptr<class LightComponent> pLight;
		BindCache m_bindCache;
		std::atomic<UINT> m_iSyncInterval{ 0 };	// read by the render thread. Present sync interval: 0 = no vsync, 1 = vsync

		// Back-buffer RTV + depth buffer/DSV + viewport, shared by Init and
		// Resize so the two can't drift apart.
		bool CreateBackBufferViews(int iWidth, int iHeight);
		// Target and viewport of the back buffer. Set only here, so a context
		// that starts with no state needs it.
		void BindBackBuffer();
		void Present();

		// For RhiThread, with nothing in flight.
		bool StartRecording();
		void StopRecording();
		void FinishRecording(ID3D11CommandList** ppList);
		ID3D11DeviceContext* Immediate()	const;
		// What draws and uploads go to: the deferred context while the RHI
		// thread runs, else the immediate one.
		ID3D11DeviceContext* Recorder()	const;

	public:
		bool Init(HWND hWnd, int iWidth, int iHeight);
		// Resolution change. Window::SetDisplayMode owns the order: this
		// first, then RenderManager::Resize, then the resize callbacks.
		bool Resize(int iWidth, int iHeight);
		void EndScene();
		void SetVSync(bool bOn) { m_iSyncInterval = bOn ? 1u : 0u; }
		void Clear(float r, float g, float b);
		void SetRenderTarget();
		void Update(float fDeltaTime);
		void PostUpdate(float fDeltaTime);

	public:
		std::shared_ptr<class Camera> GetCamera(CAMERA_TYPE eType = CAMERA_TYPE::NORMAL)	const;
		void SetCamera(std::shared_ptr<class Camera> pCamera, CAMERA_TYPE eType = CAMERA_TYPE::NORMAL);
		void SetLight(const std::shared_ptr<class LightComponent>& pLight);
		ID3D11DeviceContext* GetDeviceContext()	const;
		// For reading back (Map READ), which a deferred context can not do. Hands
		// over everything recorded so far and waits until it ran, so it costs a
		// stall - keep the pointer for the read, do not call it per draw.
		ID3D11DeviceContext* GetImmediateContext()	const;
		ID3D11Device* GetDevice()	const;
		const CPtr<ID3D11RenderTargetView>& GetRTV()	const;
		// Swap-chain access for D2D / DXGI interop. Text renders straight
		// to backbuffer 0 by wrapping its IDXGISurface in a D2D render
		// target — needs the swap chain to query that surface.
		const CPtr<IDXGISwapChain>& GetSwapChain() const { return pSwapChain; }
		const CPtr<ID3D11DepthStencilView>& GetDSV()	const;
		const std::shared_ptr<class LightComponent>& GetLight()	const;

		BindCache& GetBindCache() { return m_bindCache; }
		void ResetBindCache() { m_bindCache.Reset(); }
	};

}