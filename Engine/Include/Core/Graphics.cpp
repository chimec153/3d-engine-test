#include "Graphics.h"
#include "Graphics12.h"
#include "PathManager.h"
#include "../Bindable/Camera.h"
#include "../Bindable/Transform.h"
#include "../Bindable/PointLight.h"
#include "../Render/RenderThread.h"
#include "../Render/RhiThread.h"
#include "Logger.h"

#include <dxgi1_5.h>
#include <wrl/client.h>

#pragma comment(lib, "dxgi.lib")

namespace
{
	// DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING when the system supports it, else 0.
	// Without it a windowed flip swap chain can still wait for the display in
	// Present(0), so turning vsync off did not uncap the frame rate.
	// ResizeBuffers has to pass the same flags the swap chain was made with.
	// Kept here, not in Graphics, so the class layout clients compiled against
	// stays the same.
	UINT g_iSwapChainFlags = 0;

	// Here for the same reason.
	Microsoft::WRL::ComPtr<ID3D11DeviceContext> g_pRecorder;	// only while the RHI thread runs
	D3D11_VIEWPORT g_tBackBufferPort = {};

	UINT QuerySwapChainFlags()
	{
		IDXGIFactory5* pFactory = nullptr;
		BOOL bTearing = FALSE;

		if (SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&pFactory))))
		{
			if (FAILED(pFactory->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &bTearing, sizeof(bTearing))))
			{
				bTearing = FALSE;
			}

			pFactory->Release();
		}

		return bTearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0;
	}
}

namespace Engine
{
	Graphics* Graphics::m_pInst = nullptr;

	namespace dx = DirectX;

	Graphics::Graphics() :
		pDevice(nullptr)
		, pSwapChain(nullptr)
		, pDeviceContext(nullptr)
		, pRenderTargetView(nullptr)
		, pCamera()
	{
	}

	void Graphics::DestroyInst()
	{
		if (m_pInst)
		{
			FinishDevice12(*m_pInst->pDeviceContext);

			delete m_pInst;
			m_pInst = nullptr;
		}

		DestroyDevice12();
	}

	bool Graphics::Init(HWND hWnd, int iWidth, int iHeight)
	{
		DXGI_SWAP_CHAIN_DESC desc = {};

		desc.BufferDesc.Width = 0;
		desc.BufferDesc.Height = 0;
		// BGRA8 (was RGBA8). D2D's DXGI-surface render target only
		// supports BGRA8; switching the swap chain to BGRA lets Text
		// (and any other D2D path) draw straight into the backbuffer
		// without a staging texture. The RTV below doesn't pin a
		// format so it picks the swap-chain's automatically, and the
		// PS still outputs straight RGBA — D3D11 does the channel swap
		// at write time.
		desc.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
		desc.BufferDesc.RefreshRate.Denominator = 0;
		desc.BufferDesc.RefreshRate.Numerator = 0;
		desc.BufferDesc.Scaling = DXGI_MODE_SCALING_UNSPECIFIED;
		desc.BufferDesc.ScanlineOrdering = DXGI_MODE_SCANLINE_ORDER_UNSPECIFIED;
		desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
		desc.BufferCount = 2;
		desc.OutputWindow = hWnd;
		desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
		desc.SampleDesc.Count = 1;
		desc.SampleDesc.Quality = 0;
		desc.Windowed = true;
		g_iSwapChainFlags = QuerySwapChainFlags();
		desc.Flags = g_iSwapChainFlags;

		UINT iFlags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;

#ifdef _DEBUG
		iFlags |= D3D11_CREATE_DEVICE_DEBUG;
#endif

		if (!CreateDevice12(desc, &pSwapChain, &pDevice, &pDeviceContext)
			&& FAILED(D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, 0, iFlags, nullptr, 0, D3D11_SDK_VERSION, &desc, &pSwapChain, &pDevice, nullptr, &pDeviceContext)))
		{
			return false;
		}

		D3D11_DEPTH_STENCIL_DESC tDepthStencilDesc = {};

		tDepthStencilDesc.DepthEnable = true;
		tDepthStencilDesc.DepthFunc = D3D11_COMPARISON_LESS;
		tDepthStencilDesc.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
		tDepthStencilDesc.StencilEnable = false;
		tDepthStencilDesc.StencilReadMask = 0xff;
		tDepthStencilDesc.StencilWriteMask = 0xff;

		CPtr<ID3D11DepthStencilState> pDepthStencilState;

		if (FAILED(pDevice->CreateDepthStencilState(&tDepthStencilDesc, &pDepthStencilState)))
		{
			return false;
		}

		pDeviceContext->OMSetDepthStencilState(*pDepthStencilState, 0);

		return CreateBackBufferViews(iWidth, iHeight);
	}

	// Rebuilds the swap chain at the new size. Only the back buffer and the
	// depth buffer are handled here - every other screen-sized target lives
	// in RenderManager, which Window::SetDisplayMode resizes right after.
	bool Graphics::Resize(int iWidth, int iHeight)
	{
		if (!pSwapChain || !pDevice || !pDeviceContext)
		{
			return false;
		}

		if (iWidth <= 0 || iHeight <= 0)
		{
			return false;
		}

		// ResizeBuffers fails with DXGI_ERROR_INVALID_CALL while any
		// reference to a swap-chain buffer is outstanding - the RTV and the
		// output merger's own hold on it both count.
		Recorder()->OMSetRenderTargets(0, nullptr, nullptr);

		if (g_pRecorder)
		{
			// So do lists that have not run. Only the target is let go: samplers
			// are bound once at start and have to stay.
			RhiThread::Flush();
			pDeviceContext->Flush();
		}

		pRenderTargetView = nullptr;
		pDepthStencilView = nullptr;

		// The cache remembers SRV pointers that RenderManager is about to
		// destroy and rebuild. A recycled address would let a later Bind()
		// decide it is already bound and skip the real re-bind.
		m_bindCache.Reset();

		if (FAILED(pSwapChain->ResizeBuffers(0, static_cast<UINT>(iWidth),
			static_cast<UINT>(iHeight), DXGI_FORMAT_UNKNOWN, g_iSwapChainFlags)))
		{
			return false;
		}

		if (!CreateBackBufferViews(iWidth, iHeight))
		{
			return false;
		}

		// Every camera that matters is in here - Camera::SetCameraType
		// registers itself on the way in.
		for (int i = 0; i < static_cast<int>(CAMERA_TYPE::END); ++i)
		{
			if (pCamera[i])
			{
				pCamera[i]->OnScreenResize();
			}
		}

		return true;
	}

	bool Graphics::CreateBackBufferViews(int iWidth, int iHeight)
	{
		CPtr<ID3D11Resource> pBackBuffer = nullptr;

		pSwapChain->GetBuffer(0, __uuidof(ID3D11Resource), reinterpret_cast<void**>(&pBackBuffer));

		if (FAILED(pDevice->CreateRenderTargetView(*pBackBuffer, nullptr, &pRenderTargetView)))
		{
			return false;
		}

		D3D11_TEXTURE2D_DESC tTextureDesc = {};

		tTextureDesc.Format = DXGI_FORMAT::DXGI_FORMAT_D32_FLOAT;
		tTextureDesc.Width = iWidth;
		tTextureDesc.Height = iHeight;
		tTextureDesc.BindFlags = D3D11_BIND_DEPTH_STENCIL;
		tTextureDesc.MipLevels = 1;
		tTextureDesc.SampleDesc.Count = 1;
		tTextureDesc.SampleDesc.Quality = 0;
		tTextureDesc.Usage = D3D11_USAGE_DEFAULT;
		tTextureDesc.ArraySize = 1;

		CPtr<ID3D11Texture2D> pTexture;

		if (FAILED(pDevice->CreateTexture2D(&tTextureDesc, nullptr, &pTexture)))
		{
			return false;
		}

		D3D11_DEPTH_STENCIL_VIEW_DESC tDSVDesc = {};

		tDSVDesc.Format = DXGI_FORMAT_D32_FLOAT;
		tDSVDesc.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;

		if (FAILED(pDevice->CreateDepthStencilView(*pTexture, &tDSVDesc, &pDepthStencilView)))
		{
			return false;
		}

		g_tBackBufferPort = { 0.f, 0.f, (float)iWidth,(float)iHeight,0.f, 1.f };

		BindBackBuffer();

		return true;
	}

	void Graphics::BindBackBuffer()
	{
		Recorder()->OMSetRenderTargets(1, pRenderTargetView.GetAddressof(), *pDepthStencilView);
		Recorder()->RSSetViewports(1, &g_tBackBufferPort);
	}

	bool Graphics::StartRecording()
	{
		if (FAILED(pDevice->CreateDeferredContext(0, &g_pRecorder)))
		{
			return false;
		}

#ifdef _DEBUG
		// Warned on every sub-rect upload, about drivers without command lists -
		// RhiThread stays off there. Thousands of lines a minute hide real ones.
		Microsoft::WRL::ComPtr<ID3D11InfoQueue> pQueue;

		if (SUCCEEDED(pDevice->QueryInterface(IID_PPV_ARGS(&pQueue))))
		{
			D3D11_MESSAGE_ID eId = D3D11_MESSAGE_ID_UPDATESUBRESOURCE_PREFERUPDATESUBRESOURCE1;
			D3D11_INFO_QUEUE_FILTER tFilter = {};
			tFilter.DenyList.NumIDs = 1;
			tFilter.DenyList.pIDList = &eId;
			pQueue->AddStorageFilterEntries(&tFilter);
		}
#endif

		// A new context has nothing bound, whatever the cache remembers.
		BindBackBuffer();
		m_bindCache.Reset();

		return true;
	}

	void Graphics::StopRecording()
	{
		if (!g_pRecorder)
		{
			return;
		}

		g_pRecorder.Reset();

		// Executing lists left the immediate context with no state.
		BindBackBuffer();
		m_bindCache.Reset();
	}

	void Graphics::FinishRecording(ID3D11CommandList** ppList)
	{
		// TRUE: the next list starts with the state this one ends with. Draws
		// skip what the bind cache says is bound, and the viewport is set once.
		const HRESULT hr = g_pRecorder->FinishCommandList(TRUE, ppList);

		if (FAILED(hr))
		{
			LOG_ERROR("RENDER", "FinishCommandList failed (0x%08X) - a frame is lost", static_cast<unsigned>(hr));
		}
	}

	ID3D11DeviceContext* Graphics::Immediate() const
	{
		return *pDeviceContext;
	}

	ID3D11DeviceContext* Graphics::Recorder() const
	{
		return g_pRecorder ? g_pRecorder.Get() : *pDeviceContext;
	}

	void Graphics::EndScene()
	{
		if (RhiThread::IsRunning())
		{
			RhiThread::Submit(true);
			return;
		}

		Present();
		EndFrame12();
	}

	void Graphics::Present()
	{
		UINT iPresentFlags = 0;

		if (m_iSyncInterval == 0 && g_iSwapChainFlags != 0)
		{
			// Alt+Enter can put DXGI in exclusive fullscreen, where Present
			// rejects the tearing flag.
			BOOL bExclusive = FALSE;

			if (SUCCEEDED(pSwapChain->GetFullscreenState(&bExclusive, nullptr)) && !bExclusive)
			{
				iPresentFlags = DXGI_PRESENT_ALLOW_TEARING;
			}
		}

		pSwapChain->Present(m_iSyncInterval, iPresentFlags);
	}

	void Graphics::Clear(float r, float g, float b)
	{
		float color[4] = { r,g,b,1.f };

		Recorder()->ClearRenderTargetView(*pRenderTargetView, color);
		Recorder()->ClearDepthStencilView(*pDepthStencilView, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.f, 0);
	}

	void Graphics::SetRenderTarget()
	{
		Recorder()->OMSetRenderTargets(1, pRenderTargetView.GetAddressof(), *pDepthStencilView);
	}

	void Graphics::Update(float fDeltaTime)
	{
	}

	void Graphics::PostUpdate(float fDeltaTime)
	{
	}

	std::shared_ptr<class Camera> Graphics::GetCamera(CAMERA_TYPE eType) const
	{
		return pCamera[static_cast<int>(eType)];
	}

	void Graphics::SetCamera(std::shared_ptr<class Camera> _pCamera, CAMERA_TYPE eType)
	{
		pCamera[static_cast<int>(eType)] = _pCamera;
	}

	void Graphics::SetLight(const std::shared_ptr<class LightComponent>& _pLight)
	{
		pLight = _pLight;
	}

	ID3D11DeviceContext* Graphics::GetDeviceContext() const
	{
		// A frame may still be on its way through the render thread.
		RenderThread::SyncForContext();

		return Recorder();
	}

	ID3D11DeviceContext* Graphics::GetImmediateContext() const
	{
		RenderThread::SyncForContext();
		RhiThread::Flush();

		return *pDeviceContext;
	}

	ID3D11Device* Graphics::GetDevice() const
	{
		return *pDevice;
	}

	const CPtr<ID3D11RenderTargetView>& Graphics::GetRTV() const
	{
		return pRenderTargetView;
	}

	const CPtr<ID3D11DepthStencilView>& Graphics::GetDSV() const
	{
		return pDepthStencilView;
	}

	const std::shared_ptr<LightComponent>& Graphics::GetLight() const
	{
		return pLight;
	}
}