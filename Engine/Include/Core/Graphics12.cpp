#include "Graphics.h"
#include "Graphics12.h"
#include "Logger.h"

#include <d3d11on12.h>
#include <dxgi1_6.h>
#include <mutex>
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

	// What the GPU may still be reading, one per frame in flight.
	struct Frame
	{
		ComPtr<ID3D12CommandAllocator> pAllocator;
		ComPtr<ID3D12Resource> pUpload;
		char* pMapped = nullptr;
		UINT64 uUploadSize = 0, uUploadUsed = 0;
		ComPtr<ID3D12DescriptorHeap> pHeap;
		UINT uHeapSize = 0, uHeapUsed = 0;
		UINT64 uDone = 0;	// the fence value that ends it
		std::vector<ComPtr<IUnknown>> vecGarbage;
	};

	struct PendingUpload
	{
		ComPtr<ID3D12Resource> pFrom, pTo;
		ComPtr<ID3D11Resource> pWrapped;
	};

	constexpr UINT64 kUploadSize = 4ull * 1024 * 1024;
	constexpr UINT kHeapSize = 4096;

	ComPtr<ID3D11On12Device2> g_pOn12;
	ComPtr<ID3D12Fence> g_pFence;
	UINT64 g_uFence = 0;	// last value asked for
	ComPtr<ID3D12GraphicsCommandList6> g_pList;
	bool g_bOpen = false;
	Frame g_atFrames[3];
	UINT64 g_uFrame = 0;
	std::vector<ComPtr<ID3D11Resource>> g_vecShared;	// taken over by Begin
	std::vector<ComPtr<ID3D12Resource>> g_vecTaken;		// the same, seen from D3D12
	std::mutex g_tLock;									// vecGarbage and g_vecPending
	std::vector<PendingUpload> g_vecPending;

	Frame& Now()
	{
		return g_atFrames[g_uFrame % std::size(g_atFrames)];
	}

	// These can fail every frame - the first few say what it is.
	void Complain(const char* pWhat, HRESULT hr)
	{
		static int s_iTold = 0;

		if (++s_iTold <= 8)
		{
			LOG_ERROR("RENDER", "D3D12: %s (0x%08X)", pWhat, static_cast<unsigned>(hr));
		}
	}

	ComPtr<ID3D12Resource> CreateBuffer12(D3D12_HEAP_TYPE eHeap, UINT64 uSize)
	{
		const D3D12_HEAP_PROPERTIES tHeap = { eHeap };
		D3D12_RESOURCE_DESC tDesc = {};
		tDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
		tDesc.Width = uSize;
		tDesc.Height = 1;
		tDesc.DepthOrArraySize = 1;
		tDesc.MipLevels = 1;
		tDesc.SampleDesc.Count = 1;
		tDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;

		ComPtr<ID3D12Resource> pBuffer;
		const HRESULT hr = g_pDevice->CreateCommittedResource(&tHeap, D3D12_HEAP_FLAG_NONE, &tDesc,
			eHeap == D3D12_HEAP_TYPE_UPLOAD ? D3D12_RESOURCE_STATE_GENERIC_READ : D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&pBuffer));

		if (FAILED(hr))
		{
			Complain("no buffer", hr);
		}

		return pBuffer;
	}

	bool OpenList()
	{
		const HRESULT hr = g_pList->Reset(Now().pAllocator.Get(), nullptr);

		if (FAILED(hr))
		{
			Complain("command list does not open", hr);
			return false;
		}

		g_bOpen = true;
		return true;
	}

	void RunList()
	{
		g_bOpen = false;
		const HRESULT hr = g_pList->Close();

		if (FAILED(hr))
		{
			Complain("command list does not close", hr);
			return;
		}

		ID3D12CommandList* const apLists[] = { g_pList.Get() };
		g_pQueue->ExecuteCommandLists(1, apLists);
	}

	void WaitFor(UINT64 uValue)
	{
		if (g_pFence->GetCompletedValue() < uValue)
		{
			// No event: waits here.
			g_pFence->SetEventOnCompletion(uValue, nullptr);
		}
	}

	// Gives the resources of Begin back to D3D11, which waits for the work signalled so far.
	void ReturnShared()
	{
		for (const ComPtr<ID3D11Resource>& pShared : g_vecShared)
		{
			UINT64 uValue = g_uFence;
			ID3D12Fence* pFence = g_pFence.Get();
			const HRESULT hr = g_pOn12->ReturnUnderlyingResource(pShared.Get(), 1, &uValue, &pFence);

			if (FAILED(hr))
			{
				Complain("resource does not go back to D3D11", hr);
			}
		}

		g_vecShared.clear();
		g_vecTaken.clear();
	}

	bool CreateDrawing12(ID3D11Device* pDevice11, HRESULT& hr)
	{
		hr = pDevice11->QueryInterface(IID_PPV_ARGS(&g_pOn12));

		if (SUCCEEDED(hr))
		{
			hr = g_pDevice->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&g_pFence));
		}

		for (Frame& tFrame : g_atFrames)
		{
			if (SUCCEEDED(hr))
			{
				hr = g_pDevice->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&tFrame.pAllocator));
			}
		}

		if (SUCCEEDED(hr))
		{
			hr = g_pDevice->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, g_atFrames[0].pAllocator.Get(), nullptr, IID_PPV_ARGS(&g_pList));
		}

		if (SUCCEEDED(hr))
		{
			hr = g_pList->Close();
		}

		return SUCCEEDED(hr);
	}

	void DestroyDrawing12()
	{
		for (Frame& tFrame : g_atFrames)
		{
			tFrame = {};
		}

		g_vecPending.clear();
		g_vecShared.clear();
		g_vecTaken.clear();
		g_pList.Reset();
		g_pFence.Reset();
		g_pOn12.Reset();
		g_uFence = 0;
		g_uFrame = 0;
		g_bOpen = false;
	}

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
		// CreateWrappedResource asks whether D3D11 made the resource - "no" is the
		// expected answer for ours, but the layer calls it an error.
		if (eSeverity > D3D12_MESSAGE_SEVERITY_ERROR || eId == D3D12_MESSAGE_ID_REFLECTSHAREDPROPERTIES_INVALIDOBJECT)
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
			ComPtr<ID3D12Debug1> pDebug1;

			// Checks every descriptor and buffer read on the GPU. Many times slower.
			if (wcsstr(GetCommandLineW(), L"-dx12gbv") && SUCCEEDED(pDebug.As(&pDebug1)))
			{
				pDebug1->SetEnableGPUBasedValidation(TRUE);
			}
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
		// Without its worker thread: taking a resource out (Unwrap, Return) only waits until that thread is idle and then
		// touches the resource states with no lock, while a loading thread creating a texture wakes it. That crashed 6 of
		// 40 starts in d3d11on12.dll (AddResourceToResidencySet).
		const UINT uFlags = D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_PREVENT_INTERNAL_THREADING_OPTIMIZATIONS;
		hr = D3D11On12CreateDevice(pDevice12.Get(), uFlags, nullptr, 0, apQueue, 1, 0, &pDevice11, &pContext11, nullptr);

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

		if (!CreateDrawing12(pDevice11.Get(), hr))
		{
			DestroyDrawing12();
			DestroyDevice12();
			return Refuse("no D3D12 drawing", hr);
		}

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

		if (SUCCEEDED(g_pQueue->Signal(g_pFence.Get(), ++g_uFence)))
		{
			WaitFor(g_uFence);
		}

		DestroyDrawing12();
	}

	void EndFrame12()
	{
		if (!g_pDevice)
		{
			return;
		}

		g_pQueue->Signal(g_pFence.Get(), ++g_uFence);
		Now().uDone = g_uFence;
		++g_uFrame;

		Frame& tFrame = Now();
		WaitFor(tFrame.uDone);
		tFrame.pAllocator->Reset();
		tFrame.uUploadUsed = 0;
		tFrame.uHeapUsed = 0;

		std::vector<ComPtr<IUnknown>> vecGarbage;
		{
			const std::lock_guard tGuard(g_tLock);
			vecGarbage.swap(tFrame.vecGarbage);
		}
	}

	ID3D12GraphicsCommandList6* Graphics12::Begin(ID3D11Resource* const* ppShared, UINT uCount, ID3D12Resource** outResources)
	{
		if (!g_pDevice || g_bOpen)
		{
			return nullptr;
		}

		FlushUploads();

		ID3D11DeviceContext* const pContext = Graphics::GetInst()->GetImmediateContext();

		for (UINT i = 0; i < uCount; ++i)
		{
			outResources[i] = nullptr;

			if (!ppShared[i])
			{
				continue;
			}

			const auto iterFound = std::find_if(g_vecShared.begin(), g_vecShared.end(), [&](const ComPtr<ID3D11Resource>& p) { return p.Get() == ppShared[i]; });

			if (iterFound == g_vecShared.end())
			{
				ComPtr<ID3D12Resource> pTaken;
				const HRESULT hr = g_pOn12->UnwrapUnderlyingResource(ppShared[i], g_pQueue.Get(), IID_PPV_ARGS(&pTaken));

				if (FAILED(hr))
				{
					Complain("resource does not come from D3D11", hr);
					ReturnShared();
					return nullptr;
				}

				g_vecShared.push_back(ppShared[i]);
				g_vecTaken.push_back(pTaken);
				outResources[i] = pTaken.Get();
			}
			else
			{
				outResources[i] = g_vecTaken[iterFound - g_vecShared.begin()].Get();
			}
		}

		// After the unwraps: they record the way back to COMMON.
		pContext->Flush();

		if (!OpenList())
		{
			ReturnShared();
			return nullptr;
		}

		if (Now().pHeap)
		{
			g_pList->SetDescriptorHeaps(1, Now().pHeap.GetAddressOf());
		}

		return g_pList.Get();
	}

	void Graphics12::End()
	{
		if (!g_bOpen)
		{
			return;
		}

		RunList();
		g_pQueue->Signal(g_pFence.Get(), ++g_uFence);
		ReturnShared();
	}

	D3D12_GPU_VIRTUAL_ADDRESS Graphics12::Upload(const void* pData, UINT uSize, UINT uAlign, ID3D12Resource** ppBuffer, UINT64* pOffset)
	{
		if (!g_bOpen)
		{
			return 0;
		}

		Frame& tFrame = Now();
		UINT64 uAt = (tFrame.uUploadUsed + uAlign - 1) / uAlign * uAlign;

		if (uAt + uSize > tFrame.uUploadSize)
		{
			const UINT64 uNewSize = std::max({ kUploadSize, tFrame.uUploadSize * 2, static_cast<UINT64>(uSize) });
			ComPtr<ID3D12Resource> pNew = CreateBuffer12(D3D12_HEAP_TYPE_UPLOAD, uNewSize);
			const D3D12_RANGE tNoRead = {};
			void* pMapped = nullptr;

			if (!pNew || FAILED(pNew->Map(0, &tNoRead, &pMapped)))
			{
				return 0;
			}

			if (tFrame.pUpload)
			{
				LOG_INFO("RENDER", "D3D12 upload memory grows to %llu", uNewSize);
				ReleaseLater(tFrame.pUpload.Detach(), nullptr);
			}

			tFrame.pUpload = pNew;
			tFrame.pMapped = static_cast<char*>(pMapped);
			tFrame.uUploadSize = uNewSize;
			uAt = 0;
		}

		memcpy(tFrame.pMapped + uAt, pData, uSize);
		tFrame.uUploadUsed = uAt + uSize;

		if (ppBuffer)
		{
			*ppBuffer = tFrame.pUpload.Get();
		}

		if (pOffset)
		{
			*pOffset = uAt;
		}

		return tFrame.pUpload->GetGPUVirtualAddress() + uAt;
	}

	D3D12_GPU_DESCRIPTOR_HANDLE Graphics12::Descriptors(UINT uCount, D3D12_CPU_DESCRIPTOR_HANDLE& outFirst)
	{
		outFirst = {};

		if (!g_bOpen)
		{
			return {};
		}

		Frame& tFrame = Now();

		if (tFrame.uHeapUsed + uCount > tFrame.uHeapSize)
		{
			D3D12_DESCRIPTOR_HEAP_DESC tDesc = {};
			tDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
			tDesc.NumDescriptors = std::max({ kHeapSize, tFrame.uHeapSize * 2, uCount });
			tDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;

			ComPtr<ID3D12DescriptorHeap> pNew;
			const HRESULT hr = g_pDevice->CreateDescriptorHeap(&tDesc, IID_PPV_ARGS(&pNew));

			if (FAILED(hr))
			{
				Complain("no descriptor heap", hr);
				return {};
			}

			if (tFrame.pHeap)
			{
				LOG_INFO("RENDER", "D3D12 descriptors grow to %u", tDesc.NumDescriptors);
				const std::lock_guard tGuard(g_tLock);
				tFrame.vecGarbage.push_back(tFrame.pHeap);
			}

			tFrame.pHeap = pNew;
			tFrame.uHeapSize = tDesc.NumDescriptors;
			tFrame.uHeapUsed = 0;
			g_pList->SetDescriptorHeaps(1, tFrame.pHeap.GetAddressOf());
		}

		const UINT64 uAt = static_cast<UINT64>(tFrame.uHeapUsed) * g_pDevice->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
		tFrame.uHeapUsed += uCount;
		outFirst.ptr = tFrame.pHeap->GetCPUDescriptorHandleForHeapStart().ptr + static_cast<SIZE_T>(uAt);
		return { tFrame.pHeap->GetGPUDescriptorHandleForHeapStart().ptr + uAt };
	}

	bool Graphics12::CreateShared(const void* pData, UINT uCount, UINT uStride, ID3D12Resource** pp12, ID3D11Buffer** pp11)
	{
		if (!g_pDevice || !uCount || !uStride)
		{
			return false;
		}

		// ponytail: an upload buffer per call. A shared pool if streaming chunks shows up in a profile.
		const UINT64 uSize = static_cast<UINT64>(uCount) * uStride;
		PendingUpload tPending;
		tPending.pFrom = CreateBuffer12(D3D12_HEAP_TYPE_UPLOAD, uSize);
		tPending.pTo = CreateBuffer12(D3D12_HEAP_TYPE_DEFAULT, uSize);

		const D3D12_RANGE tNoRead = {};
		void* pMapped = nullptr;

		if (!tPending.pFrom || !tPending.pTo || FAILED(tPending.pFrom->Map(0, &tNoRead, &pMapped)))
		{
			return false;
		}

		memcpy(pMapped, pData, static_cast<size_t>(uSize));
		tPending.pFrom->Unmap(0, nullptr);

		if (pp11)
		{
			D3D11_RESOURCE_FLAGS tFlags = {};
			tFlags.BindFlags = D3D11_BIND_SHADER_RESOURCE;
			tFlags.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
			tFlags.StructureByteStride = uStride;

			ComPtr<ID3D11Buffer> pWrapped;
			const HRESULT hr = g_pOn12->CreateWrappedResource(tPending.pTo.Get(), &tFlags, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COMMON, IID_PPV_ARGS(&pWrapped));

			if (FAILED(hr))
			{
				Complain("no shared buffer", hr);
				return false;
			}

			tPending.pWrapped = pWrapped;
			*pp11 = pWrapped.Detach();
		}

		*pp12 = ComPtr<ID3D12Resource>(tPending.pTo).Detach();

		const std::lock_guard tGuard(g_tLock);
		g_vecPending.push_back(std::move(tPending));
		return true;
	}

	void Graphics12::FlushUploads()
	{
		std::vector<PendingUpload> vecPending;
		{
			const std::lock_guard tGuard(g_tLock);
			vecPending.swap(g_vecPending);
		}

		if (vecPending.empty() || g_bOpen || !OpenList())
		{
			const std::lock_guard tGuard(g_tLock);
			g_vecPending.insert(g_vecPending.begin(), vecPending.begin(), vecPending.end());
			return;
		}

		for (const PendingUpload& tPending : vecPending)
		{
			g_pList->CopyResource(tPending.pTo.Get(), tPending.pFrom.Get());
		}

		RunList();

		// D3D11 keeps them from here on. Both sides only read, so they never go back.
		for (const PendingUpload& tPending : vecPending)
		{
			if (tPending.pWrapped)
			{
				g_pOn12->AcquireWrappedResources(tPending.pWrapped.GetAddressOf(), 1);
			}
		}

		const std::lock_guard tGuard(g_tLock);

		for (const PendingUpload& tPending : vecPending)
		{
			Now().vecGarbage.push_back(tPending.pFrom);
			Now().vecGarbage.push_back(tPending.pTo);
		}
	}

	void Graphics12::ReleaseLater(ID3D12Resource* p12, ID3D11Buffer* p11)
	{
		// The D3D11 one goes first: it stands on the other.
		ComPtr<IUnknown> apOld[2];
		apOld[0].Attach(p11);
		apOld[1].Attach(p12);

		if (g_pDevice)
		{
			const std::lock_guard tGuard(g_tLock);
			Now().vecGarbage.insert(Now().vecGarbage.end(), std::begin(apOld), std::end(apOld));
		}
	}

	UINT64 Graphics12::FrameIndex()
	{
		return g_uFrame;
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
