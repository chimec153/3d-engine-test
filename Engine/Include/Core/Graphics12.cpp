#include "Graphics.h"
#include "Graphics12.h"
#include "Logger.h"

#include <d3d11on12.h>
#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#pragma comment(lib, "d3d12.lib")
#pragma comment(lib, "dxgi.lib")

using Microsoft::WRL::ComPtr;

namespace
{
	unsigned g_uAskedModel = 0;		// 0: nobody asked
	std::wstring g_strRefusal;
	ComPtr<ID3D12Device> g_pDevice;
	ComPtr<ID3D12CommandQueue> g_pQueue;
	std::atomic<int> g_iErrors{ 0 };

	bool Refuse(const char* pWhat, HRESULT hr)
	{
		wchar_t szText[160];
		swprintf_s(szText, L"%hs (0x%08X)", pWhat, static_cast<unsigned>(hr));
		g_strRefusal = szText;
		LOG_WARN("RENDER", "asked for D3D12, runs on D3D11 - %ls", szText);
		return false;
	}

#ifdef _DEBUG
	void CALLBACK OnMessage(D3D12_MESSAGE_CATEGORY, D3D12_MESSAGE_SEVERITY eSeverity, D3D12_MESSAGE_ID eId, LPCSTR pText, void*)
	{
		if (eSeverity > D3D12_MESSAGE_SEVERITY_ERROR)
		{
			return;
		}

		// One mistake repeats every frame - the first few say what it is.
		if (++g_iErrors <= 8)
		{
			LOG_ERROR("RENDER", "D3D12 #%d: %s", static_cast<int>(eId), pText);
		}
	}
#endif
}

namespace Engine
{
	bool CreateDevice12(const DXGI_SWAP_CHAIN_DESC& tDesc, IDXGISwapChain** ppSwapChain, ID3D11Device** ppDevice, ID3D11DeviceContext** ppContext)
	{
		const unsigned uMinModel = g_uAskedModel;
		g_uAskedModel = 0;
		g_strRefusal.clear();
		g_iErrors = 0;

		if (uMinModel == 0)
		{
			return false;
		}

#ifdef _DEBUG
		// Before the device: turning it on later removes the device.
		ComPtr<ID3D12Debug> pDebug;

		if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&pDebug))))
		{
			pDebug->EnableDebugLayer();
		}
#endif

		// Nothing is handed out until all of it worked. The default adapter, like
		// D3D11CreateDeviceAndSwapChain.
		ComPtr<ID3D12Device> pDevice12;
		HRESULT hr = D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&pDevice12));

		if (FAILED(hr))
		{
			return Refuse("no D3D12 device", hr);
		}

		// A runtime that does not know the asked model fails the call.
		D3D12_FEATURE_DATA_SHADER_MODEL tModel = { static_cast<D3D_SHADER_MODEL>(uMinModel) };
		hr = pDevice12->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &tModel, sizeof(tModel));

		if (FAILED(hr) || static_cast<unsigned>(tModel.HighestShaderModel) < uMinModel)
		{
			return Refuse("shader model too old", hr);
		}

		D3D12_FEATURE_DATA_D3D12_OPTIONS7 tOptions = {};
		hr = pDevice12->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS7, &tOptions, sizeof(tOptions));

		if (FAILED(hr) || tOptions.MeshShaderTier < D3D12_MESH_SHADER_TIER_1)
		{
			return Refuse("no mesh shaders", hr);
		}

#ifdef _DEBUG
		ComPtr<ID3D12InfoQueue1> pMessages;
		DWORD uCookie = 0;

		if (FAILED(pDevice12.As(&pMessages)) || FAILED(pMessages->RegisterMessageCallback(&OnMessage, D3D12_MESSAGE_CALLBACK_FLAG_NONE, nullptr, &uCookie)))
		{
			g_iErrors = -1;
		}
#endif

		D3D12_COMMAND_QUEUE_DESC tQueue = {};	// direct
		ComPtr<ID3D12CommandQueue> pQueue;
		hr = pDevice12->CreateCommandQueue(&tQueue, IID_PPV_ARGS(&pQueue));

		if (FAILED(hr))
		{
			return Refuse("no command queue", hr);
		}

		IUnknown* const apQueue[] = { pQueue.Get() };
		ComPtr<ID3D11Device> pDevice11;
		ComPtr<ID3D11DeviceContext> pContext11;
		hr = D3D11On12CreateDevice(pDevice12.Get(), D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, apQueue, 1, 0, &pDevice11, &pContext11, nullptr);

		if (FAILED(hr))
		{
			return Refuse("no D3D11 on D3D12", hr);
		}

		ComPtr<IDXGIFactory1> pFactory;
		ComPtr<IDXGISwapChain> pSwapChain;
		DXGI_SWAP_CHAIN_DESC tCopy = tDesc;		// CreateSwapChain wants it writable
		hr = CreateDXGIFactory1(IID_PPV_ARGS(&pFactory));

		if (SUCCEEDED(hr))
		{
			hr = pFactory->CreateSwapChain(pDevice11.Get(), &tCopy, &pSwapChain);
		}

		if (FAILED(hr))
		{
			return Refuse("no swap chain", hr);
		}

		g_pDevice = pDevice12;
		g_pQueue = pQueue;
		*ppSwapChain = pSwapChain.Detach();
		*ppDevice = pDevice11.Detach();
		*ppContext = pContext11.Detach();

		return true;
	}

	void FinishDevice12(ID3D11DeviceContext* pContext)
	{
		if (!g_pDevice || !pContext)
		{
			return;
		}

		pContext->ClearState();
		pContext->Flush();

		ComPtr<ID3D12Fence> pFence;

		if (SUCCEEDED(g_pDevice->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&pFence))) && SUCCEEDED(g_pQueue->Signal(pFence.Get(), 1)))
		{
			// No event: waits here.
			pFence->SetEventOnCompletion(1, nullptr);
		}
	}

	void DestroyDevice12()
	{
		g_pQueue.Reset();
		g_pDevice.Reset();
	}

	void Graphics::RequestDx12(unsigned uMinShaderModel)
	{
		g_uAskedModel = uMinShaderModel;
	}

	ID3D12Device* Graphics::GetDevice12()
	{
		return g_pDevice.Get();
	}

	ID3D12CommandQueue* Graphics::GetQueue12()
	{
		return g_pQueue.Get();
	}

	const wchar_t* Graphics::Dx12Refusal()
	{
		return g_strRefusal.c_str();
	}

	int Graphics::Dx12ErrorCount()
	{
		return g_iErrors;
	}

	const wchar_t* Graphics::AdapterName()
	{
		static DXGI_ADAPTER_DESC s_tDesc;
		ComPtr<IDXGIDevice> pDxgi;
		ComPtr<IDXGIAdapter> pAdapter;
		ID3D11Device* const pDevice = m_pInst ? m_pInst->GetDevice() : nullptr;

		if (!pDevice || FAILED(pDevice->QueryInterface(IID_PPV_ARGS(&pDxgi))) || FAILED(pDxgi->GetAdapter(&pAdapter)) || FAILED(pAdapter->GetDesc(&s_tDesc)))
		{
			return L"";
		}

		return s_tDesc.Description;
	}
}
