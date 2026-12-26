#pragma once

#include "Macro.h"

#include <d3d11.h>
#include <d3d12.h>

namespace Engine
{
	// The D3D12 device under Graphics (see Graphics::RequestDx12). Graphics.cpp only.

	// False when nobody asked for DX12 or it does not work here (Dx12Refusal).
	// Then the out pointers are untouched and Init makes the D3D11 device.
	bool CreateDevice12(const DXGI_SWAP_CHAIN_DESC& tDesc, IDXGISwapChain** ppSwapChain, ID3D11Device** ppDevice, ID3D11DeviceContext** ppContext);
	// Right after Present. No-op on D3D11.
	void EndFrame12();
	// Waits until the GPU is done, before the D3D11 side goes. No-op on D3D11.
	void FinishDevice12(ID3D11DeviceContext* pContext);
	// After the D3D11 side is gone.
	void DestroyDevice12();

	// Drawing with D3D12 in the middle of a D3D11 frame. Only for the thread that
	// owns the immediate context, except where noted. Does nothing on D3D11 (false,
	// 0 or nullptr).
	class ENGINE_DLL Graphics12
	{
	public:
		// Hands the recorded D3D11 commands to the GPU and takes the resources over.
		// outResources[i] is in COMMON and good until End. The same resource may be
		// in the list more than once; nullptr stays nullptr. Textures only: a small
		// D3D11 buffer is a piece of a bigger one and does not come out - give those to
		// CreateShared or Upload instead. Unbind render and depth targets that are in the
		// list first and bind them again after End - D3D11 draws into a target that stayed
		// bound are lost. Each Begin/End pair is a
		// submission of its own, so keep them few. nullptr when it failed - then
		// there is no End to call.
		static ID3D12GraphicsCommandList6* Begin(ID3D11Resource* const* ppShared, UINT uCount, ID3D12Resource** outResources);
		// The caller has put every resource back to COMMON.
		static void End();

		// Memory and descriptors for this frame only. Between Begin and End.
		// ppBuffer and pOffset say where it landed, for a descriptor (no reference is taken).
		static D3D12_GPU_VIRTUAL_ADDRESS Upload(const void* pData, UINT uSize, UINT uAlign = 256, ID3D12Resource** ppBuffer = nullptr, UINT64* pOffset = nullptr);
		// CBV/SRV/UAV. May switch the list to a bigger heap, so set root tables only
		// after the last call.
		static D3D12_GPU_DESCRIPTOR_HANDLE Descriptors(UINT uCount, D3D12_CPU_DESCRIPTOR_HANDLE& outFirst);

		// A structured buffer that never changes, for both APIs. Any thread. The data
		// arrives with the next Begin or FlushUploads - before that nothing may read it.
		// pp11 may be nullptr when only D3D12 reads it.
		static bool CreateShared(const void* pData, UINT uCount, UINT uStride, ID3D12Resource** pp12, ID3D11Buffer** pp11);
		static void FlushUploads();
		// Takes the caller's references and lets go when the GPU is done. Any thread.
		static void ReleaseLater(ID3D12Resource* p12, ID3D11Buffer* p11);

		static UINT64 FrameIndex();
	};
}
