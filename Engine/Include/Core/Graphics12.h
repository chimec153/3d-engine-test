#pragma once

#include <d3d11.h>

// The D3D12 device under Graphics (see Graphics::RequestDx12). Graphics.cpp only.
namespace Engine
{
	// False when nobody asked for DX12 or it does not work here (Dx12Refusal).
	// Then the out pointers are untouched and Init makes the D3D11 device.
	bool CreateDevice12(const DXGI_SWAP_CHAIN_DESC& tDesc, IDXGISwapChain** ppSwapChain, ID3D11Device** ppDevice, ID3D11DeviceContext** ppContext);
	// Waits until the GPU is done, before the D3D11 side goes. No-op on D3D11.
	void FinishDevice12(ID3D11DeviceContext* pContext);
	// After the D3D11 side is gone.
	void DestroyDevice12();
}
