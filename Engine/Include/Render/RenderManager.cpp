#include "RenderManager.h"
#include "MRT.h"
#include "../Core/Window.h"
#include "../Bindable/PointLight.h"
#include "../Bindable/BindableManager.h"
#include "../Bindable/VertexShader.h"
#include "../Bindable/PixelShader.h"
#include "../Bindable/ConstantBuffer.h"
#include "../Bindable/BlendState.h"
#include "../Bindable/HullShader.h"
#include "../Bindable/DomainShader.h"
#include "../Bindable/DepthStencilState.h"
#include "../Bindable/RasterizerState.h"
#include "../Bindable/Transform.h"
#include "../Bindable/ConstantBuffer.h"
#include "../Bindable/Camera.h"
#include "../Bindable/PointLight.h"
#include "../Bindable/IndexBuffer.h"
#include "../Bindable/VertexBuffer.h"
#include "../Bindable/Texture.h"
#include "../Bindable/InputLayout.h"
#include "../Bindable/Material.h"
#include "../Bindable/Mesh.h"
#include "../Bindable/Animation.h"
#include "../Animation/Skeleton.h"
#include "../Bindable/ConstantBuffer.h"
#include "../Bindable/SkyBox.h"
#include "../Bindable/ComputeShader.h"
#include "../Shader/StructuredBuffer.h"
#include "../Core/Graphics.h"
#include "../Component/MeshRendererComponent.h"
#include "../GameObject/GameObject.h"
#include "../Bindable/Decal.h"
#include "../Bindable/Particle.h"
#include "../Bindable/PaperBurn.h"
#include "../Bindable/UIRenderer.h"
#include <algorithm>

namespace
{
	// Phase E5 — render a single MeshRendererComponent solo. Mirrors the
	// per-MR loop body in RenderOpaque/RenderAlpha — extracted into a
	// helper so the bucket-iteration code can fall back to it cleanly.
	void RenderSoloMR(const std::shared_ptr<Engine::MeshRendererComponent>& pMR)
	{
		if (!pMR) return;
		Engine::GameObject* pOwner = pMR->GetGameObjectOwner();
		std::shared_ptr<Engine::Transform> pTr =
			pOwner ? pOwner->GetComponent<Engine::Transform>() : nullptr;
		if (pTr)
		{
			pTr->Bind();
		}
		pMR->Bind();
		if (pMR->GetMesh())
		{
			pMR->GetMesh()->Draw(pMR->MakeMaterialResolver());
		}
		pMR->PostBind();
		if (pTr) pTr->PostBind();
	}

	// Phase E5 — true DrawInstanced fast path for a homogeneous bucket
	// (all members share Mesh/VS/PS/Material; none have Animation or
	// decorator Components like PaperBurn that bind per-instance state).
	// Returns true if the instanced draw was issued; false means the
	// caller must fall back to RenderSoloMR for each member.
	// piDrawn, when given, receives how many members actually went into the
	// instanced draw — the debug HUD reports drawn counts, not bucket sizes.
	bool TryRenderInstancedBucket(const std::vector<std::shared_ptr<Engine::MeshRendererComponent>>& bucket,
	                              int* piDrawn = nullptr)
	{
		if (bucket.size() < 2) return false;

#ifdef _DEBUG
		if (GetAsyncKeyState(VK_SPACE) & 0x8000)
		{
			return false;
		}
#endif

		const auto& pFirst = bucket.front();
		if (!pFirst || !pFirst->GetMesh() || !pFirst->GetVertexShader())
			return false;

		// Animation / decorator components break shared-state instancing
		// (per-instance bone palette, per-instance PaperBurn CB, etc.).
		if (pFirst->GetAnimation()) return false;
		if (auto* pOwner = pFirst->GetGameObjectOwner())
		{
			for (const auto& pSibling : pOwner->GetComponentList())
			{
				if (pSibling.get() == pFirst.get()) continue;
				// PaperBurn is the only RenderBind-overriding decorator
				// today; conservatively bail on any non-trivial sibling.
				if (std::dynamic_pointer_cast<Engine::PaperBurn>(pSibling))
					return false;
			}
		}

		auto pInstVS = Engine::StaticFindBindable<Engine::VertexShader>(
			pFirst->GetVertexShader()->GetTag() + "Inst");
		if (!pInstVS) return false;
		auto pInstIL = pInstVS->GetInstInputLayout();
		if (!pInstIL) return false;
		const int iInstSize = pInstIL->GetInstSize();
		if (iInstSize <= 0) return false;

		// Resolve the matching Inst PS. The non-Inst PS takes VSOut, but
		// the Inst VS outputs VSInstOut (more fields, different register
		// layout) — using the non-Inst PS produces a VS/PS linkage error
		// on Position semantic register mismatch. The "Inst" PS variants
		// in anisotropic_microfacet.hlsl take VSInstOut directly and read
		// per-instance material data from the input struct instead of
		// material textures / CB.
		//
		// Naming convention: original PS names use "Map" suffixes for
		// texture variants; the Inst counterparts strip "Map" and append
		// "Inst". Example:
		//   "anisotropic_microfacet PS_NoDiffuseNoSpecMapNoNormalMap"
		//   → strip Map → "anisotropic_microfacet PS_NoDiffuseNoSpecNoNormal"
		//   → +Inst → "anisotropic_microfacet PS_NoDiffuseNoSpecNoNormalInst"
		std::shared_ptr<Engine::PixelShader> pInstPS;
		if (auto pBasePS = pFirst->GetPixelShader())
		{
			const std::string& strBase = pBasePS->GetTag();
			// Direct {tag}Inst lookup first — covers any PS already named
			// to match the convention.
			pInstPS = Engine::StaticFindBindable<Engine::PixelShader>(strBase + "Inst");
			if (!pInstPS)
			{
				std::string strStripped;
				strStripped.reserve(strBase.size());
				for (size_t i = 0; i < strBase.size(); )
				{
					if (i + 3 <= strBase.size() && strBase.compare(i, 3, "Map") == 0)
						i += 3;
					else
						strStripped.push_back(strBase[i++]);
				}
				pInstPS = Engine::StaticFindBindable<Engine::PixelShader>(strStripped + "Inst");
			}
		}
		if (!pInstPS) return false;

		// Build per-instance data buffer — visible members only. The bucket
		// still holds everything (RenderShadow needs off-screen casters), so
		// this is where view-frustum culling actually saves work: GetInstData
		// is the expensive part of the pass and it now runs once per visible
		// entity instead of once per entity.
		int iCount = 0;
		for (const auto& pMR : bucket)
		{
			if (pMR && pMR->IsInFrustum()) ++iCount;
		}

		// Nothing on screen from this bucket. Report it as handled — falling
		// through to the solo path would draw the whole bucket again.
		if (iCount == 0)
		{
			if (piDrawn) *piDrawn = 0;
			return true;
		}

		std::vector<char> data(static_cast<size_t>(iInstSize) * iCount, 0);
		int idx = 0;
		for (const auto& pMR : bucket)
		{
			if (!pMR || !pMR->IsInFrustum()) continue;
			// 카메라 상대 행렬은 그리는 쪽이 채운다. 그림자 인스턴스 경로에
			// 같은 줄이 없는 것이 요점이다 — 화면 밖 오브젝트는 이 계산을
			// 치르지 않는다 (Transform::EnsureCameraMatrices).
			pMR->EnsureDrawMatrices();
			pMR->GetInstData(&data[idx * iInstSize], iInstSize);
			++idx;
		}

		D3D11_BUFFER_DESC desc = {};
		desc.ByteWidth = static_cast<UINT>(iInstSize) * iCount;
		desc.Usage = D3D11_USAGE_IMMUTABLE;
		desc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
		D3D11_SUBRESOURCE_DATA initData = {};
		initData.pSysMem = data.data();

		Engine::CPtr<ID3D11Buffer> pInstBuffer;
		HRESULT hr = Engine::Graphics::GetInst()->GetDevice()->CreateBuffer(
			&desc, &initData, &pInstBuffer);
		if (FAILED(hr)) return false;

		// Bind shared GPU state from the first MR (consistent across the
		// bucket since GetInstanceKey hashes Mesh/VS/PS/Material/Anim).
		pInstIL->Bind();
		pInstVS->Bind();
		pInstPS->Bind();
		if (pFirst->GetMaterial())    pFirst->GetMaterial()->Bind();
		for (const auto& tex : pFirst->GetTextures()) if (tex) tex->Bind();
		for (const auto& b : pFirst->GetOtherBindables())
		{
			if (!b) continue;
			// Skip the per-MR InputLayout — every game-side MR registers
			// the non-instanced "Standard" IL via AddBindable, which would
			// IASetInputLayout AFTER pInstIL->Bind() and overwrite our
			// instanced layout with one that lacks per-instance fields.
			// The D3D11 draw then fails with "VS requires (Material, 3) /
			// (JointSocket, 0..3) / (Bone, 0)" linkage errors because the
			// bound IL is the non-inst variant. Topology is fine to
			// re-bind — it's bucket-uniform.
			if (b->GetBindableType() == Engine::BINDABLE_TYPE::INPUTLAYOUT)
				continue;

			if (b->GetObjectType() == Engine::OBJECT_TYPE::BIND ||
			    b->GetObjectType() == Engine::OBJECT_TYPE::COLLIDER)
				b->Bind();
		}

		pFirst->GetMesh()->DrawInst(iCount, iInstSize, pInstBuffer, pFirst->MakeMaterialResolver());

		pInstPS->PostBind();
		if (pFirst->GetMaterial()) pFirst->GetMaterial()->PostBind();
		pInstVS->PostBind();
		if (piDrawn) *piDrawn = iCount;
		return true;
	}

	// Instanced shadow fast path. Same sieve as TryRenderInstancedBucket
	// (homogeneous bucket, no Animation, no decorator sibling), but uses
	// VSInstShadow + the already-bound ShadowPS, depth-only output. The
	// per-instance buffer is identical to the colour pass — GetInstData's
	// first 192B = (WVP, WV, matLightWVP) and VSStandardInstIn's
	// matCameraViewToLightClip semantic maps to the third matrix, which
	// Transform::Bind() already filled with the per-MR light WVP. So no
	// new instance-data writer is needed: same bytes drive both passes.
	bool TryRenderShadowInstancedBucket(const std::vector<std::shared_ptr<Engine::MeshRendererComponent>>& bucket)
	{
		if (bucket.size() < 2) return false;

#ifdef _DEBUG
		if (GetAsyncKeyState(VK_SPACE) & 0x8000)
		{
			return false;
		}
#endif

		const auto& pFirst = bucket.front();
		if (!pFirst || !pFirst->GetMesh()) return false;

		// Skinned shadow instancing needs joint/socket per-instance data
		// that GetInstData doesn't write — defer to solo path.
		if (pFirst->GetAnimation()) return false;

		if (auto* pOwner = pFirst->GetGameObjectOwner())
		{
			for (const auto& pSibling : pOwner->GetComponentList())
			{
				if (pSibling.get() == pFirst.get()) continue;
				if (std::dynamic_pointer_cast<Engine::PaperBurn>(pSibling))
					return false;
			}
		}

		auto pInstVS = Engine::StaticFindBindable<Engine::VertexShader>(
			"anisotropic_microfacet VSInstShadow");
		if (!pInstVS) return false;
		auto pInstIL = pInstVS->GetInstInputLayout();
		if (!pInstIL) return false;
		const int iInstSize = pInstIL->GetInstSize();
		if (iInstSize <= 0) return false;

		const int iCount = static_cast<int>(bucket.size());
		std::vector<char> data(static_cast<size_t>(iInstSize) * iCount, 0);
		int idx = 0;
		for (const auto& pMR : bucket)
		{
			if (pMR) pMR->GetInstData(&data[idx * iInstSize], iInstSize);
			++idx;
		}

		D3D11_BUFFER_DESC desc = {};
		desc.ByteWidth = static_cast<UINT>(iInstSize) * iCount;
		desc.Usage = D3D11_USAGE_IMMUTABLE;
		desc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
		D3D11_SUBRESOURCE_DATA initData = {};
		initData.pSysMem = data.data();

		Engine::CPtr<ID3D11Buffer> pInstBuffer;
		HRESULT hr = Engine::Graphics::GetInst()->GetDevice()->CreateBuffer(
			&desc, &initData, &pInstBuffer);
		if (FAILED(hr)) return false;

		pInstIL->Bind();
		pInstVS->Bind();

		// Topology / rasterizer only. Skip the bucket's own InputLayout
		// (would overwrite our instanced IL) and skip PS/Material/Textures
		// /DSS — ShadowPS is bound by the caller and depth-only output
		// discards material data.
		for (const auto& b : pFirst->GetOtherBindables())
		{
			if (!b) continue;
			switch (b->GetBindableType())
			{
			case Engine::BINDABLE_TYPE::TOPOLOGY:
			case Engine::BINDABLE_TYPE::RASTERIZER_STATE:
				b->Bind();
				break;
			default:
				break;
			}
		}

		pFirst->GetMesh()->DrawInst(iCount, iInstSize, pInstBuffer, pFirst->MakeMaterialResolver());

		for (const auto& b : pFirst->GetOtherBindables())
		{
			if (!b) continue;
			switch (b->GetBindableType())
			{
			case Engine::BINDABLE_TYPE::TOPOLOGY:
			case Engine::BINDABLE_TYPE::RASTERIZER_STATE:
				b->PostBind();
				break;
			default:
				break;
			}
		}

		pInstVS->PostBind();
		return true;
	}
}

namespace Engine
{
	RenderManager* RenderManager::m_pInst = nullptr;

	RenderManager::RenderManager()
	{
	}

	RenderManager::~RenderManager()
	{
		// Phase E7 — RenderV2 retired; ShutdownDemo no longer needed.
	}

	void RenderManager::SetSkyBox(std::shared_ptr<SkyBox> pSkyBox)
	{
		m_pSkyBox = pSkyBox;
	}

	void RenderManager::SetHDRMidGray(float fMidGray)
	{
		m_tHDRCBuffer.fMiddleGray = fMidGray;

		m_pHDRCBuffer->UpdateBuffer(m_tHDRCBuffer);
	}

	void RenderManager::AddLight(const std::shared_ptr<LightComponent>& pLight)
	{
		m_LightList[static_cast<int>(pLight->GetLightType())].push_back(pLight);
	}

	void RenderManager::BeginCullFrame()
	{
		m_iCullTested  = 0;
		m_iCullSkipped = 0;

		// PostUpdate ran just before this, so what accumulated belongs to
		// this frame. Snapshot it and start the next count.
		m_iXformRebuildLast = m_iXformRebuildCur;
		m_iXformRebuildCur  = 0;

		// 카메라 행렬은 이 프레임의 Draw 에서 채워진다 — 지난 프레임 값을
		// 내어주고 새로 센다 (PostUpdate 쪽과 한 프레임 어긋난다).
		m_iCameraFillLast = m_iCameraFillCur;
		m_iCameraFillCur  = 0;

		m_CullFrustum.bValid = false;

		if (!m_bFrustumCull)
		{
			return;
		}

		// The world camera only. UI-space transforms have no frustum and are
		// never culled (MeshRendererComponent::PreDraw checks the type).
		const std::shared_ptr<Camera>& pCamera =
			Graphics::GetInst()->GetCamera(CAMERA_TYPE::NORMAL);

		if (!pCamera)
		{
			return;
		}

		// Camera::Update rebuilt m_matVP in the Update phase, which is two
		// phases before PreDraw, so this is the matrix the frame will draw
		// with.
		m_CullFrustum.FromViewProject(pCamera->GetViewProject());
	}

	bool RenderManager::IsSphereVisible(const Vector3& vCenter, float fRadius)
	{
		if (!m_bFrustumCull || !m_CullFrustum.bValid)
		{
			return true;
		}

		++m_iCullTested;

		if (m_CullFrustum.SphereVisible(vCenter, fRadius))
		{
			return true;
		}

		++m_iCullSkipped;
		return false;
	}

	void RenderManager::AddMeshRenderer(const std::shared_ptr<MeshRendererComponent>& pMR)
	{
		if (!pMR) return;
		int iLayer = static_cast<int>(pMR->GetRenderLayer());
		assert(iLayer >= 0 && iLayer < static_cast<int>(RENDER_LAYER::END));
		m_mapMeshInstance[iLayer][pMR->GetInstanceKey()].push_back(pMR);
	}

	void RenderManager::AddDecalComponent(const std::shared_ptr<Decal>& pDecal)
	{
		if (!pDecal) return;
		m_DecalList.push_back(pDecal);
	}

	void RenderManager::AddParticle(const std::shared_ptr<Particle>& pParticle)
	{
		if (!pParticle) return;
		int iLayer = static_cast<int>(pParticle->GetRenderLayer());
		assert(iLayer >= 0 && iLayer < static_cast<int>(RENDER_LAYER::END));
		m_ParticleList[iLayer].push_back(pParticle);
	}

	void RenderManager::AddCustomRender(RENDER_LAYER eLayer, std::function<void()> renderFn)
	{
		int iLayer = static_cast<int>(eLayer);
		assert(iLayer >= 0 && iLayer < static_cast<int>(RENDER_LAYER::END));
		m_CustomRenderList[iLayer].push_back(std::move(renderFn));
	}

	void RenderManager::AddUIRenderer(const std::shared_ptr<UIRenderer>& p)
	{
		if (p) m_UIList.push_back(p);
	}

	void RenderManager::SetHDRWhiteSqr(float fWhiteSqr)
	{
		m_tHDRCBuffer.fLumWhiteSqr = fWhiteSqr;

		m_pHDRCBuffer->UpdateBuffer(m_tHDRCBuffer);
	}

	// Phase E5 — RenderManager::AddDrawable removed. With all 25 Drawable
	// subclasses migrated to Component / GameObject, no live runtime path
	// creates a Drawable instance; Drawable::PreDraw no longer self-
	// registers here, so this function had no callers. The render passes
	// still iterate m_RenderList[layer] / m_ShadowList / m_mapInstance,
	// but those containers stay empty in a clean run — they'll be removed
	// outright in the final E7 cleanup along with the Drawable class
	// itself.

	float RenderManager::GetHDRMidGray() const
	{
		return m_tHDRCBuffer.fMiddleGray;
	}

	std::shared_ptr<class MRT> RenderManager::GetMRT() const
	{
		return pMRT;
	}

	float RenderManager::GetHDRWhiteSqr() const
	{
		return m_tHDRCBuffer.fLumWhiteSqr;
	}

	std::shared_ptr<MRT> RenderManager::GetDepthBuffer(LIGHT_TYPE eType) const
	{
		return pDepthBuffer[static_cast<int>(eType)];
	}

	std::shared_ptr<MRT> RenderManager::GetDecalMRT() const
	{
		return m_pDecalMRT;
	}

	std::shared_ptr<MRT> RenderManager::GetCustomDepth() const
	{
		return m_pCustomDepth;
	}

	bool RenderManager::Init()
	{
		// Phase E7 — RenderV2 init removed. Sort-by-state will be reintroduced
		// inside the V1 render path in a follow-up.

		if (!CreateScreenTargets())
		{
			return false;
		}

		{
			// Depth + Stencil REPLACE: 모든 픽셀에 대해 OMSetDepthStencilState
			// 의 StencilRef(= 각 MR의 CustomStencil 값)로 stencil 기록.
			D3D11_DEPTH_STENCIL_DESC dsDesc = {};
			dsDesc.DepthEnable = TRUE;
			dsDesc.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
			dsDesc.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
			dsDesc.StencilEnable = TRUE;
			dsDesc.StencilReadMask = 0xFF;
			dsDesc.StencilWriteMask = 0xFF;
			dsDesc.FrontFace.StencilFunc = D3D11_COMPARISON_ALWAYS;
			dsDesc.FrontFace.StencilFailOp = D3D11_STENCIL_OP_KEEP;
			dsDesc.FrontFace.StencilDepthFailOp = D3D11_STENCIL_OP_KEEP;
			dsDesc.FrontFace.StencilPassOp = D3D11_STENCIL_OP_REPLACE;
			dsDesc.BackFace = dsDesc.FrontFace;
			Graphics::GetInst()->GetDevice()->CreateDepthStencilState(
				&dsDesc, &m_pCustomDepthStencilDSS);
		}

#ifdef _DEBUG
		pNullVertexShader = StaticFindBindable<VertexShader>("NullVS");

		if (pNullVertexShader == nullptr)
		{
			return false;
		}

		pNullPixelShader = StaticFindBindable<PixelShader>("NullPS");

		if (pNullPixelShader == nullptr)
		{
			return false;
		}
#endif

		pMultiVertexShader = StaticFindBindable<VertexShader>("MultiVS");

		if (pMultiVertexShader == nullptr)
		{
			return false;
		}

		pMultiPixelShader = StaticFindBindable<PixelShader>("MultiPS");

		if (pMultiPixelShader == nullptr)
		{
			return false;
		}

		pPointVertexShader = StaticFindBindable<VertexShader>("PointLightVS");

		if (!pPointVertexShader)
		{
			return false;
		}

		pPointHullShader = StaticFindBindable<HullShader>("PointLightHS");

		if (pPointHullShader == nullptr)
		{
			return false;
		}

		pPointDomainShader = StaticFindBindable<DomainShader>("PointLightDS");

		if (pPointDomainShader == nullptr)
		{
			return false;
		}

		pShadowVertexShader = StaticFindBindable<VertexShader>("ShadowVS");

		if (!pShadowVertexShader)
		{
			return false;
		}

		pAnimShadowVertexShader = StaticFindBindable<VertexShader>("ShadowAnimVS");

		if (!pAnimShadowVertexShader)
		{
			return false;
		}

		pShadowPixelShader = StaticFindBindable<PixelShader>("ShadowPS");

		if (!pShadowPixelShader)
		{
			return false;
		}

		m_pNoDepthWrite = StaticFindBindable<DepthStencilState>("NoDepthWrite");

		if (m_pNoDepthWrite == nullptr)
		{
			return false;
		}

		m_pCullFront = StaticFindBindable<RasterizerState>("CullFront");

		if (!m_pCullFront)
		{
			return false;
		}

		m_pGreaterOrEqual = StaticFindBindable<DepthStencilState>("Greater");

		if (!m_pGreaterOrEqual)
		{
			return false;
		}

		m_pPerspecCBuffer = StaticFindBindable<ConstantBuffer<PERSPECTIVEBUFFER>>("Perspective");

		if (m_pPerspecCBuffer == nullptr)
		{
			return false;
		}

		m_pAccBlend = StaticFindBindable<BlendState>("AccBlend");

		if (!m_pAccBlend)
		{
			return false;
		}

		m_pTransformBuffer = StaticFindBindable<ConstantBuffer<TRANSFORMBUFFER>>("Transform");

		if (!m_pTransformBuffer)
		{
			return false;
		}

		m_pDecalBlend = StaticFindBindable<BlendState>("DecalBlend");

		if (!m_pDecalBlend) 
		{
			return false;
		}

		m_pNoDepthRead = StaticFindBindable<DepthStencilState>("NoDepth");

		if (!m_pNoDepthRead)
		{
			return false;
		}

		m_pAlphaBlend = StaticFindBindable<BlendState>("AlphaBlend");

		if (!m_pAlphaBlend)
		{
			return false;
		}

		m_pAverageLightBuffer = std::make_shared<StructuredBuffer>(1, 4);

		m_pPrevAverageLightBuffer = std::make_shared<StructuredBuffer>(1, 4);

		m_pDownScaleCBuffer = std::make_shared<ConstantBuffer<DOWNSCALECBUFFER>>();

		m_pHDRCBuffer = std::make_shared<ConstantBuffer<HDRCBUFFER>>();

		// Shockwave distortion buffer — bound at b13 during RenderHDR.
		m_pShockwaveCBuffer = std::make_shared<ConstantBuffer<SHOCKWAVECBUFFER>>(13);

		// iResX / iResY / iDomain / iGroupSize are filled by
		// UpdateScreenConstants at the end of Init - the same call a
		// resolution change re-runs.
		m_tDownScaleCBuffer.fBloomThreshold = 0.5f;

		m_fAdaptationSpeed = 1.f;

		m_tHDRCBuffer.fMiddleGray = 0.25f;
		m_tHDRCBuffer.fLumWhiteSqr = 1.f;
		m_tHDRCBuffer.fBloomScale = 0.12f;
		m_tHDRCBuffer.vDOFFarValues.x = 500.f;
		m_tHDRCBuffer.vDOFFarValues.y = 0.5f;

		m_pHDRCBuffer->UpdateBuffer(m_tHDRCBuffer);

		m_pDownScaleFirstCS = std::make_shared<ComputeShader>(TEXT("HDR.fx"), "DownScaleFirstPass");

		m_pDownScaleSecondCS = std::make_shared<ComputeShader>(TEXT("HDR.fx"), "DownScaleSecondPass");

		m_pBrightCS = std::make_shared<ComputeShader>(TEXT("HDR.fx"), "BrightPass");

		m_pBloomVerticalFilterCS = std::make_shared<ComputeShader>(TEXT("HDR.fx"), "VerticalFilter");

		m_pBloomHorizontalFilterCS = std::make_shared<ComputeShader>(TEXT("HDR.fx"), "HorizonFilter");

		m_pHDRPS = std::make_shared<PixelShader>(TEXT("HDR.fx"), "FinalPassPS");

		m_pBlurCS = std::make_shared<ComputeShader>(TEXT("Particle.fx"), "Blur");

		pBlurNullVertexShader = std::make_shared<VertexShader>(TEXT("Particle.fx"), "NullVS");

		pBlurNullPixelShader = std::make_shared<PixelShader>(TEXT("Particle.fx"), "NullPS");

		m_pDestAlpha = StaticFindBindable<BlendState>("DestAlpha");

		// Phase V8 — CustomDepth composite resources. PS samples scene depth
		// (t10) + custom depth (t19) and outputs a silhouette when the
		// flagged mesh is occluded. AlphaBlend already exists; reuse it.
		// CustomDepthWrite: depth=LESS_EQUAL + write ALL, stencil off. The
		// "Basic" state already matches; reuse without registering a new one.
		m_pCustomDepthCompositePS    = StaticFindBindable<PixelShader>("CustomDepthCompositePS");
		m_pCustomDepthCompositeBlend = StaticFindBindable<BlendState>("AlphaBlend");
		m_pCustomDepthWriteState     = StaticFindBindable<DepthStencilState>("Basic");

		// UE outline post-process material 대응. PS만 신규, 나머지(VS/Blend/DSS)는
		// 이미 등록된 풀스크린 패스 리소스를 그대로 재사용.
		m_pOutlinePS      = StaticFindBindable<PixelShader>("OutlinePS");
		m_pOutlineBlend   = StaticFindBindable<BlendState>("AlphaBlend");
		m_pOutlineDSS     = StaticFindBindable<DepthStencilState>("NoDepth");
		// b14는 D3D11 cbuffer 슬롯 범위(b0..b13) 밖. UI.fx UITint와 같은 b13 공유 —
		// Outline 패스가 RenderUI 직전이라 슬롯 충돌 없음.
		m_pOutlineCBuffer = std::make_shared<ConstantBuffer<OUTLINECBUFFER>>(13);
		UpdateScreenConstants();

		m_pFogCBuffer = std::make_shared<ConstantBuffer<FOGCBUFFER>>(12);

		if (!m_pFogCBuffer) 
		{
			return false;
		}

		m_tFogCBuffer.vFogColor = Vector3(0.f, 0.f, 1.f);
		m_tFogCBuffer.vFogHighlightColor = Vector3(1.f, 0.f, 0.f);
		m_tFogCBuffer.fFogStartDepth = 500.f;
		m_tFogCBuffer.fFogGlobalDensity = 1.f;
		m_tFogCBuffer.fFogHeightFallOff = 1.f;
		// 전역 앰비언트 기본값: 부드러운 푸른빛 fill, 세기 0.6. 직사광 없는 면이
		// 순흑이 되지 않게 하는 바닥 밝기.
		m_tFogCBuffer.vAmbient = Vector4(0.35f, 0.38f, 0.45f, 0.6f);

		m_pFogCBuffer->UpdateBuffer(m_tFogCBuffer);

#ifdef _DEBUG
		InitDebugLines();
#endif

		return true;
	}

	// Every render target here is sized to the window, so a resolution change
	// has to build them all again. Init and Resize share the one list - two
	// copies would drift apart the moment a target is added.
	bool RenderManager::CreateScreenTargets()
	{
		// MRT0~3: albedo/normal/specMap/specColor (RGBA8 each).
		// MRT4: per-pixel emissive (R11G11B10_FLOAT for HDR in 4B).
		// MRT4's SRV is rebound to t18 in RenderLight() because t15 is Shadow.
		const std::vector<DXGI_FORMAT>& format = {
			DXGI_FORMAT_R8G8B8A8_UNORM,
			DXGI_FORMAT_R8G8B8A8_UNORM,
			DXGI_FORMAT_R8G8B8A8_UNORM,
			DXGI_FORMAT_R8G8B8A8_UNORM,
			DXGI_FORMAT_R11G11B10_FLOAT,
		};

		pMRT = std::make_shared<MRT>(format, 11);

		if (pMRT == nullptr)
		{
			return false;
		}

		pMRT->SetTag("MRT");

		for (int i = 0; i < static_cast<int>(LIGHT_TYPE::END); ++i)
		{
			const std::vector<DXGI_FORMAT>& format = { DXGI_FORMAT_R8G8B8A8_UNORM };

			pDepthBuffer[i] = std::make_shared<MRT>(format, 0, DXGI_FORMAT_R32_TYPELESS, DXGI_FORMAT_D32_FLOAT, DXGI_FORMAT_R32_FLOAT);

			char name[TEXT_LEN];

			sprintf_s(name, "DepthBuffer %d", i);

			pDepthBuffer[i]->SetTag(name);

			pDepthBuffer[i]->Clear();
		}

		m_pDecalMRT = std::make_shared<MRT>(format, 25);

		m_pDecalMRT->SetTag("DecalMRT");

		// UE CustomDepth + CustomStencil target. R32 depth-only에서 D24S8로
		// 승격 — outline 패스가 stencil 채널로 라인 색을 분기하기 위함.
		// Sampled at t19(depth) + t29(stencil) in CompositeCustomDepth/RenderOutline.
		{
			const std::vector<DXGI_FORMAT> noColor = {};
			m_pCustomDepth = std::make_shared<MRT>(noColor, 0,
				DXGI_FORMAT_R24G8_TYPELESS,
				DXGI_FORMAT_D24_UNORM_S8_UINT,
				DXGI_FORMAT_R24_UNORM_X8_TYPELESS,
				DXGI_FORMAT_X24_TYPELESS_G8_UINT);
			if (m_pCustomDepth) m_pCustomDepth->SetTag("CustomDepth");

		}

		m_pLightBuffer = std::make_shared<StructuredBuffer>(Window::GetInst()->GetWidth() * Window::GetInst()->GetHeight() / (16 * 1024), 4);

		m_pHDRTexture = std::make_shared<MRT>(std::vector<DXGI_FORMAT>({DXGI_FORMAT_R16G16B16A16_FLOAT}), 7);

		m_pHDRDownScaleTexture = std::make_shared<Texture>(Window::GetInst()->GetWidth() / 4, Window::GetInst()->GetHeight() / 4, 2, DXGI_FORMAT_R32G32B32A32_FLOAT);

		m_pBloomTexture = std::make_shared<Texture>(Window::GetInst()->GetWidth() / 4, Window::GetInst()->GetHeight() / 4, 0, DXGI_FORMAT_R32G32B32A32_FLOAT);

		m_pBloomFinalTexture = std::make_shared<Texture>(Window::GetInst()->GetWidth() / 4, Window::GetInst()->GetHeight() / 4, 3, DXGI_FORMAT_R32G32B32A32_FLOAT);

		m_pBlurTarget = std::make_shared<MRT>(std::vector<DXGI_FORMAT>({DXGI_FORMAT_R8G8B8A8_UNORM}) , 0);

		m_pBlurTexture = std::make_shared<Texture>(Window::GetInst()->GetWidth(), Window::GetInst()->GetHeight(), 0, DXGI_FORMAT_R8G8B8A8_UNORM);

		return true;
	}

	// The resolution-derived shader constants. Split from the targets because
	// the cbuffers themselves survive a resize - only their contents change.
	void RenderManager::UpdateScreenConstants()
	{
		const int iWidth  = Window::GetInst()->GetWidth();
		const int iHeight = Window::GetInst()->GetHeight();

		m_tDownScaleCBuffer.iResX = iWidth / 4;
		m_tDownScaleCBuffer.iResY = iHeight / 4;
		m_tDownScaleCBuffer.iDomain = (iWidth * iHeight) / 16;
		// Must stay in step with m_pLightBuffer's element count above - the
		// first downscale pass writes one element per group.
		m_tDownScaleCBuffer.iGroupSize = (iWidth * iHeight) / (16 * 1024);

		if (m_pDownScaleCBuffer)
		{
			m_pDownScaleCBuffer->UpdateBuffer(m_tDownScaleCBuffer);
		}

		m_tOutlineCBuffer.vTexelSize.x = 1.f / iWidth;
		m_tOutlineCBuffer.vTexelSize.y = 1.f / iHeight;

		if (m_pOutlineCBuffer)
		{
			m_pOutlineCBuffer->UpdateBuffer(m_tOutlineCBuffer);
		}
	}

	// Resolution change. Window::SetDisplayMode calls this straight after
	// Graphics::Resize, with the window already at its new size. Old targets
	// are dropped first so their memory is back before the new ones ask for
	// theirs - at 4K the GBuffer set alone is a few hundred MB.
	bool RenderManager::Resize()
	{
		pMRT.reset();

		for (int i = 0; i < static_cast<int>(LIGHT_TYPE::END); ++i)
		{
			pDepthBuffer[i].reset();
		}

		m_pDecalMRT.reset();
		m_pCustomDepth.reset();
		m_pLightBuffer.reset();
		m_pHDRTexture.reset();
		m_pHDRDownScaleTexture.reset();
		m_pBloomTexture.reset();
		m_pBloomFinalTexture.reset();
		m_pBlurTarget.reset();
		m_pBlurTexture.reset();

		if (!CreateScreenTargets())
		{
			return false;
		}

		UpdateScreenConstants();

		return true;
	}

	void RenderManager::Update(float fDeltaTime)
	{
		// Phase E5 — Drawable instancing maps removed. No live RenderInstancing
		// instances exist anymore (RenderManager::AddDrawable was the only
		// populator and it has been deleted). Component-side rendering paths
		// (MeshRenderer / Decal / Particle / CustomRender) handle their own
		// per-frame state.

		m_tDownScaleCBuffer.fAdaptation = fDeltaTime * m_fAdaptationSpeed;

		m_pDownScaleCBuffer->UpdateBuffer(m_tDownScaleCBuffer);

		UpdateShockwaves(fDeltaTime);
	}

	void RenderManager::AddShockwave(const Vector3& vWorldPos, float fLife,
		float fMaxRadius, float fAmplitude)
	{
		auto pCamera = Graphics::GetInst()->GetCamera();
		if (!pCamera) return;

		// Project the world point to back-buffer pixels, then to UV. A point
		// behind the camera has no on-screen ring, so skip it.
		float px = 0.f, py = 0.f, w = 0.f;
		if (!pCamera->WorldToScreen(vWorldPos, px, py, w)) return;

		ShockwaveInst inst;
		inst.vCenterUV = Vector2(
			px / static_cast<float>(Window::GetInst()->GetWidth()),
			py / static_cast<float>(Window::GetInst()->GetHeight()));
		inst.fAge       = 0.f;
		inst.fLife      = fLife;
		inst.fMaxRadius = fMaxRadius;
		inst.fAmplitude = fAmplitude;
		m_Shockwaves.push_back(inst);
	}

	void RenderManager::AddDamageFlash(float fStrength)
	{
		if (fStrength > m_fDamageFlash) m_fDamageFlash = fStrength;   // max-merge
		if (m_fDamageFlash > 1.f) m_fDamageFlash = 1.f;
	}

	void RenderManager::SetChipRed(float fStrength)
	{
		// Keep the strongest request this frame; UpdateShockwaves eases to it.
		if (fStrength > m_fChipTarget) m_fChipTarget = fStrength;
		if (m_fChipTarget > 1.f) m_fChipTarget = 1.f;
	}

	void RenderManager::SetLowHp(float fStrength)
	{
		m_fLowHp = fStrength < 0.f ? 0.f : (fStrength > 1.f ? 1.f : fStrength);
	}

	void RenderManager::AddHealFlash(float fStrength)
	{
		if (fStrength > m_fHealFlash) m_fHealFlash = fStrength;   // max-merge
		if (m_fHealFlash > 1.f) m_fHealFlash = 1.f;
	}

	void RenderManager::UpdateShockwaves(float fDeltaTime)
	{
		// Age + expire active rings.
		for (auto it = m_Shockwaves.begin(); it != m_Shockwaves.end(); )
		{
			it->fAge += fDeltaTime;
			if (it->fAge >= it->fLife) it = m_Shockwaves.erase(it);
			else                       ++it;
		}

		// Pack up to 4 into the cbuffer. Ring radius expands 0→max while the
		// amplitude fades out, so the wavefront thins as it travels.
		int iCount = static_cast<int>(m_Shockwaves.size());
		if (iCount > 4) iCount = 4;
		for (int i = 0; i < iCount; ++i)
		{
			const ShockwaveInst& s = m_Shockwaves[i];
			const float t = s.fLife > 0.f ? (s.fAge / s.fLife) : 1.f;   // 0..1
			const float fRadius   = t * s.fMaxRadius;
			const float fStrength = s.fAmplitude * (1.f - t);
			m_tShockwaveCBuffer.vShockwaves[i] =
				Vector4(s.vCenterUV.x, s.vCenterUV.y, fRadius, fStrength);
		}

		m_tShockwaveCBuffer.iCount     = iCount;
		m_tShockwaveCBuffer.fThickness = 0.12f;
		m_tShockwaveCBuffer.fAspect    = Window::GetInst()->GetWidth()
			/ static_cast<float>(Window::GetInst()->GetHeight());

		// Player damage-feedback overlays. Flash decays fast (sharp single
		// hits); chip eases up to this frame's target then bleeds off once
		// contact stops (no per-tick strobe); low-HP is held by gameplay.
		constexpr float kFlashDecay = 6.f;
		constexpr float kChipRise   = 12.f;
		constexpr float kChipDecay  = 3.f;
		m_fDamageFlash -= kFlashDecay * fDeltaTime;
		if (m_fDamageFlash < 0.f) m_fDamageFlash = 0.f;
		// Heal flash decays a touch slower than the damage flash so the green
		// pop lingers just long enough to read in a crowded screen.
		m_fHealFlash -= 4.f * fDeltaTime;
		if (m_fHealFlash < 0.f) m_fHealFlash = 0.f;
		if (m_fChipTarget > m_fChipRed)
			m_fChipRed += (m_fChipTarget - m_fChipRed) * std::min(1.f, kChipRise * fDeltaTime);
		else
			m_fChipRed -= kChipDecay * fDeltaTime;
		if (m_fChipRed < 0.f) m_fChipRed = 0.f;
		m_fChipTarget = 0.f;   // consumed; gameplay re-sets it next frame
		m_fFxTime += fDeltaTime;

		m_tShockwaveCBuffer.fDamageFlash = m_fDamageFlash;
		m_tShockwaveCBuffer.fChipRed     = m_fChipRed;
		m_tShockwaveCBuffer.fLowHp       = m_fLowHp;
		m_tShockwaveCBuffer.fFxTime      = m_fFxTime;
		m_tShockwaveCBuffer.fHealFlash   = m_fHealFlash;

		m_pShockwaveCBuffer->UpdateBuffer(m_tShockwaveCBuffer);
	}

	void RenderManager::PreRender()
	{
		// Phase E5 — Drawable instancing PreRender removed (no live
		// instances).
	}

	void RenderManager::SetBloomScale(float fScale)
	{
		m_tHDRCBuffer.fBloomScale = fScale;

		m_pHDRCBuffer->UpdateBuffer(m_tHDRCBuffer);
	}

	void RenderManager::Render()
	{
		pMRT->Clear();

		m_pDecalMRT->Clear();

		m_pCustomDepthWriteState->Bind();

		RenderOpaque();

		// Phase V8 — Unreal-style CustomDepth. Flagged MRs draw to a
		// depth-only target right after the main opaque pass; the silhouette
		// is composited into m_pHDRTexture between RenderSkyBox and
		// RenderAlpha (below) so alpha layers blend over it correctly.
		RenderCustomDepth();

		RenderDecal();

		RenderShadow();

		m_pCustomDepthWriteState->PostBind();

		m_pNoDepthWrite->Bind();

		m_pHDRTexture->SetTargets();

		RenderLight();

		RenderSkyBox();

		CompositeCustomDepth();

		RenderAlpha();

		m_pHDRTexture->ResetTargets();

		RenderBlur();

		PostProcessing();

		// UE outline post-process material 대응. backbuffer가 활성인 시점
		// (PostProcessing → HDR 출력 이후)에 알파블렌드로 라인만 덧칠.
		RenderOutline();

		RenderUI();

		m_pNoDepthWrite->PostBind();

#ifdef _DEBUG
		//RenderDebug();

		// Collider wireframe overlay (ImGui-toggled). Drawn last so lines
		// appear on top of post-processed image and UI without being
		// tonemapped or blurred. Cleans m_DebugLineVertices internally.
		FlushDebugLines();
#endif

		// Phase E7 — RenderV2 flush block removed. The sort-by-state pass
		// will be re-added inside the V1 path (per RenderManager render-pass
		// orchestration) in a follow-up rather than as a separate queue.

		Clear();
	}

	void RenderManager::SetBloomThreshold(float fThreshold)
	{
		m_tDownScaleCBuffer.fBloomThreshold = fThreshold;

		m_pDownScaleCBuffer->UpdateBuffer(m_tDownScaleCBuffer);
	}

	void RenderManager::SetAdaptationSpeed(float fSpeed)
	{
		m_fAdaptationSpeed = fSpeed;
	}

	float RenderManager::GetAdaptationSpeed() const
	{
		return m_fAdaptationSpeed;
	}

	void RenderManager::RenderOpaque()
	{
		// Pass cost, for the cull A/B (see GetOpaqueMs).
		LARGE_INTEGER tFreq, tBeg, tEnd;
		QueryPerformanceFrequency(&tFreq);
		QueryPerformanceCounter(&tBeg);

		pMRT->SetTargets();

		// Invalidate the per-shader bound caches at pass entry — between
		// passes the actual GPU state is whatever the previous pass left,
		// which our trackers don't observe.
		Graphics::GetInst()->ResetBindCache();

		// Phase E7 — sort-by-state pass. m_mapMeshInstance is keyed by
		// MeshRendererComponent::GetInstanceKey() (a hash combining
		// Mesh/VS/PS/Material/Animation tags), so each bucket is
		// state-homogeneous. But unordered_map iteration is hash-bucket
		// order — adjacent buckets share little. Collect non-empty buckets
		// into a vector and sort by (VS ptr, PS ptr, Material ptr) so
		// buckets with the same shaders/material draw adjacently. The
		// VS/PS/Texture::Bind cache then skips the redundant SetShader /
		// SetTexture calls between adjacent same-state buckets.
		auto& mapBuckets = m_mapMeshInstance[static_cast<int>(RENDER_LAYER::OPACUE)];

		using BucketRef = std::vector<std::shared_ptr<MeshRendererComponent>>*;
		using SortEntry = std::tuple<void*, void*, void*, BucketRef>;
		std::vector<SortEntry> sortedBuckets;
		sortedBuckets.reserve(mapBuckets.size());

		for (auto& kv : mapBuckets)
		{
			if (kv.second.empty()) continue;
			const auto& pFirst = kv.second.front();
			if (!pFirst) continue;
			void* vsPtr  = pFirst->GetVertexShader().get();
			void* psPtr  = pFirst->GetPixelShader().get();
			void* matPtr = pFirst->GetMaterial().get();
			sortedBuckets.emplace_back(vsPtr, psPtr, matPtr, &kv.second);
		}

		std::sort(sortedBuckets.begin(), sortedBuckets.end(),
			[](const SortEntry& a, const SortEntry& b)
			{
				return std::tie(std::get<0>(a), std::get<1>(a), std::get<2>(a))
				     < std::tie(std::get<0>(b), std::get<1>(b), std::get<2>(b));
			});

		// For each instance-key bucket, try the DrawInstanced fast path;
		// fall back to per-MR solo rendering when the bucket has Animation /
		// decorator Components / no "Inst" shader variant. When the
		// instanced path succeeds, record bucket.size() into
		// m_InstancedBucketCounts so the debug HUD can surface each
		// bucket's draw size individually.
		for (auto& entry : sortedBuckets)
		{
			auto& bucket = *std::get<3>(entry);
			int iDrawn = 0;
			if (TryRenderInstancedBucket(bucket, &iDrawn))
			{
				if (iDrawn > 0)
				{
					m_InstancedBucketCounts.push_back(iDrawn);
				}
				continue;
			}
			// Off-screen members are skipped here too. The shadow pass walks
			// the same bucket without this filter, so their shadows stay.
			for (const auto& pMR : bucket)
			{
				if (pMR && !pMR->IsInFrustum()) continue;
				RenderSoloMR(pMR);
			}
		}

		pMRT->ResetTargets();

		QueryPerformanceCounter(&tEnd);
		m_fOpaqueMs = m_fOpaqueMs * 0.9
		            + (1000.0 * (tEnd.QuadPart - tBeg.QuadPart) / tFreq.QuadPart) * 0.1;
	}

	void RenderManager::SetFOVValueX(float fX)
	{
		m_tHDRCBuffer.vDOFFarValues.x = fX;

		m_pHDRCBuffer->UpdateBuffer(m_tHDRCBuffer);
	}

	void RenderManager::RenderOpaqueInst()
	{
		// Phase E5 — Drawable opaque instancing removed (m_mapInstance gone).
	}

	void RenderManager::RenderCustomDepth()
	{
		if (!m_pCustomDepth) return;

		// Iterate OPACUE buckets first to see if any flagged MR exists. If
		// none, skip the entire pass — no clear, no state churn.
		auto& mapBuckets = m_mapMeshInstance[static_cast<int>(RENDER_LAYER::OPACUE)];
		bool bAny = false;
		for (auto& kv : mapBuckets)
		{
			if (kv.second.empty()) continue;
			const auto& pFirst = kv.second.front();
			if (pFirst && pFirst->IsCustomDepthEnabled()) { bAny = true; break; }
		}
		if (!bAny) return;

		// D24S8 — depth + stencil 동시 클리어 (외곽선 패스에서 stencil 읽음).
		m_pCustomDepth->Clear((D3D11_CLEAR_FLAG)(D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL));

		// Depth-only render: 0 color RTs + CustomDepth's DSV. The MRT
		// helper handles the 0-RT case (OMSetRenderTargets(0, nullptr, DSV)).
		m_pCustomDepth->SetTargets();

		// UE CustomStencil 패턴: per-MR로 StencilRef를 바꿔야 하므로 Bindable
		// 래퍼(상수 ref)를 우회해 OMSetDepthStencilState 직접 호출. 패스 진입
		// 직전 상태 백업, 종료 후 복구.
		auto* pCtxCD = Graphics::GetInst()->GetDeviceContext();
		ID3D11DepthStencilState* pPrevDSS = nullptr;
		UINT iPrevStencilRef = 0;
		pCtxCD->OMGetDepthStencilState(&pPrevDSS, &iPrevStencilRef);

		Graphics::GetInst()->ResetBindCache();

		for (auto& kv : mapBuckets)
		{
			if (kv.second.empty()) continue;
			const auto& pFirst = kv.second.front();
			if (!pFirst || !pFirst->IsCustomDepthEnabled()) continue;

			for (const auto& pMR : kv.second)
			{
				if (!pMR || !pMR->IsCustomDepthEnabled()) continue;

				// 매 MR마다 stencil ref 갱신. CustomStencil이 0인 MR도
				// CustomDepth는 그리되 stencil은 0으로 기록 → outline 패스가
				// 자동 무시. (1 이상만 라인이 보임.)
				pCtxCD->OMSetDepthStencilState(
					m_pCustomDepthStencilDSS.Get(),
					(UINT)pMR->GetCustomStencil());

				GameObject* pOwner = pMR->GetGameObjectOwner();
				std::shared_ptr<Transform> pTr =
					pOwner ? pOwner->GetComponent<Transform>() : nullptr;
				if (pTr) pTr->Bind();

				// Bind VS + Animation (skinning bone palette) + IL/Topology
				// /Rasterizer only. Skip PS/Material/Textures/DSS — the
				// depth-only pass doesn't sample or shade.
				if (pMR->GetVertexShader()) pMR->GetVertexShader()->Bind();
				if (pMR->GetAnimation())    pMR->GetAnimation()->Bind();
				for (const auto& b : pMR->GetOtherBindables())
				{
					if (!b) continue;
					switch (b->GetBindableType())
					{
					case BINDABLE_TYPE::INPUTLAYOUT:
					case BINDABLE_TYPE::TOPOLOGY:
					case BINDABLE_TYPE::RASTERIZER_STATE:
						b->Bind();
						break;
					default:
						break;
					}
				}

				// Null PS → driver skips pixel work entirely; only depth
				// is written.
				Graphics::GetInst()->GetDeviceContext()->PSSetShader(nullptr, nullptr, 0);

				if (pMR->GetMesh()) pMR->GetMesh()->Draw(pMR->MakeMaterialResolver());

				for (const auto& b : pMR->GetOtherBindables())
				{
					if (!b) continue;
					switch (b->GetBindableType())
					{
					case BINDABLE_TYPE::INPUTLAYOUT:
					case BINDABLE_TYPE::TOPOLOGY:
					case BINDABLE_TYPE::RASTERIZER_STATE:
						b->PostBind();
						break;
					default:
						break;
					}
				}
				if (pMR->GetAnimation())    pMR->GetAnimation()->PostBind();
				if (pMR->GetVertexShader()) pMR->GetVertexShader()->PostBind();
				if (pTr) pTr->PostBind();
			}
		}

		// CustomDepth DSS 직전 상태 복구.
		pCtxCD->OMSetDepthStencilState(pPrevDSS, iPrevStencilRef);
		if (pPrevDSS) pPrevDSS->Release();

		m_pCustomDepth->ResetTargets();
	}

	void RenderManager::CompositeCustomDepth()
	{
		if (!m_pCustomDepth || !m_pCustomDepthCompositePS) return;

		// Check there's actually something to composite — skip when no
		// flagged MR drew this frame (mirrors RenderCustomDepth's early-out).
		auto& mapBuckets = m_mapMeshInstance[static_cast<int>(RENDER_LAYER::OPACUE)];
		bool bAny = false;
		for (auto& kv : mapBuckets)
		{
			if (kv.second.empty()) continue;
			const auto& pFirst = kv.second.front();
			if (pFirst && pFirst->IsCustomDepthEnabled()) { bAny = true; break; }
		}
		if (!bAny) return;

		// Fullscreen pass over m_pHDRTexture. Render() already binds it as
		// the active target (with pMRT's DSV) before RenderAlpha, so we
		// don't rebind RTs here — just sample depths and write color.
		pMRT->SetDepthSRV(10);                 // scene depth → t10
		m_pCustomDepth->SetDepthSRV(19);       // custom depth → t19

		if (m_pCustomDepthCompositeBlend) m_pCustomDepthCompositeBlend->Bind();

		auto* pCtx = Graphics::GetInst()->GetDeviceContext();
		// VS_Multi는 SV_VertexID만 사용 — IL/VB가 필요 없음. 직전 RenderCustomDepth
		// 가 남긴 stale IL이 그대로 있으면 D3D11이 "VB 너무 작음" 경고. 명시 해제.
		pCtx->IASetInputLayout(nullptr);
		pCtx->IASetVertexBuffers(0, 0, nullptr, nullptr, nullptr);
		pCtx->IASetIndexBuffer(nullptr, DXGI_FORMAT_UNKNOWN, 0);
		pCtx->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);

		if (pMultiVertexShader)             pMultiVertexShader->Bind();
		if (m_pCustomDepthCompositePS)      m_pCustomDepthCompositePS->Bind();

		pCtx->Draw(4, 0);

		if (m_pCustomDepthCompositePS)      m_pCustomDepthCompositePS->PostBind();
		if (pMultiVertexShader)             pMultiVertexShader->PostBind();
		if (m_pCustomDepthCompositeBlend)   m_pCustomDepthCompositeBlend->PostBind();

		pMRT->ResetSRV(10);
		m_pCustomDepth->ResetSRV(19);
	}

	float RenderManager::GetBloomScale() const
	{
		return m_tHDRCBuffer.fBloomScale;
	}

	void RenderManager::SetFOVValueY(float fY)
	{
		m_tHDRCBuffer.vDOFFarValues.y = fY;

		m_pHDRCBuffer->UpdateBuffer(m_tHDRCBuffer);
	}

	void RenderManager::RenderAlpha()
	{
		// Pass boundary — invalidate the VS/PS bound caches.
		Graphics::GetInst()->ResetBindCache();

		m_pHDRTexture->ResetTargets();

		// Bind the depth as a READ-ONLY DSV so it can be depth-tested against
		// AND sampled as an SRV (t10) at the same time — soft-particle effects
		// (laser beams) fade against scene depth. Existing alpha effects only
		// depth-test (they don't write depth), so read-only is equivalent for
		// them. Falls back to the read-write DSV if the read-only view is null.
		CPtr<ID3D11DepthStencilView> pAlphaDSV = pMRT->GetReadOnlyDSV();
		if (!pAlphaDSV) pAlphaDSV = pMRT->GetDSV();
		m_pHDRTexture->SetTargets(pAlphaDSV);

		pMRT->SetDepthSRV(10);
		m_pAlphaBlend->Bind();

		for (int i = 0; i < static_cast<int>(LIGHT_TYPE::END); ++i)
		{
			std::list<std::shared_ptr<LightComponent>>::iterator iterL = m_LightList[i].begin();
			std::list<std::shared_ptr<LightComponent>>::iterator iterLEnd = m_LightList[i].end();

			pDepthBuffer[i]->SetDepthSRV(15);

			for (; iterL != iterLEnd; ++iterL)
			{
				// true: the alpha shaders never read the light-independent flag,
				// so the light's cbuffer goes out unchanged.
				(*iterL)->Bind(true);

				// Phase E5 — Drawable iterate / instancing removed (no live
				// Drawable instances).

				// Component-side particle pass for ALPHA layer.
				for (const auto& pParticle : m_ParticleList[static_cast<int>(RENDER_LAYER::ALPHA)])
				{
					if (pParticle) pParticle->Bind();
				}

				// Generic Component render callbacks for ALPHA layer.
				for (const auto& fn : m_CustomRenderList[static_cast<int>(RENDER_LAYER::ALPHA)])
				{
					if (fn) fn();
				}
			}

			pDepthBuffer[i]->ResetSRV(15);
		}

		m_pAlphaBlend->PostBind();
		pMRT->ResetSRV(10);
	}

	void RenderManager::RenderLight()
	{
		const std::shared_ptr<Camera>& pCamera = Graphics::GetInst()->GetCamera();

		PERSPECTIVEBUFFER buffer = {};

		if (pCamera)
		{
			const Matrix& matProj = pCamera->GetProjectMatrix();

			buffer.vPerspective = { 1.f / matProj.ff[0][0],1.f / matProj.ff[1][1], matProj.ff[2][2], -matProj.ff[3][2] };

			const std::shared_ptr<Transform>& pTransform = pCamera->GetTransform();

			const std::shared_ptr<LightComponent>& pLight = Graphics::GetInst()->GetLight();

			if (pTransform && pLight)
			{
				buffer.matInvView = pTransform->GetRotationTranslationMatrix();

				buffer.matCameraViewToLightClip = buffer.matInvView * pLight->GetViewProject();

				buffer.matInvView.Transpose();

				buffer.matCameraViewToLightClip.Transpose();
			}
		}

		m_pFogCBuffer->Bind();

		m_pPerspecCBuffer->UpdateBuffer(buffer);

		m_pPerspecCBuffer->Bind();

		m_pDecalMRT->SetSRV();
		pMRT->SetSRV();
		// SetSRV() binds 5 SRVs contiguously at t11~t15. t15 collides with
		// Shadow but is overwritten below by pDepthBuffer[i]->SetDepthSRV(15).
		// Also rebind MRT4 to t18 — that's where the shader expects emissive.
		pMRT->SetSRV(4, 18);
		pMRT->SetDepthSRV(10);

		m_pAccBlend->Bind();

		Graphics::GetInst()->GetDeviceContext()->IASetVertexBuffers(0, 0, nullptr, nullptr, nullptr);

		Graphics::GetInst()->GetDeviceContext()->IASetIndexBuffer(nullptr, DXGI_FORMAT_UNKNOWN, 0);

		Graphics::GetInst()->GetDeviceContext()->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);

		pMultiVertexShader->Bind();

		pMultiPixelShader->Bind();

		// The light-independent terms (global ambient fill, env spec, emissive)
		// live inside this per-light additive pass, so only the first pass may
		// contribute them. Without this every extra light adds another full
		// ambient fill over the whole screen.
		bool bFirstLightPass = true;

		for (int i = 0; i < static_cast<int>(LIGHT_TYPE::END); ++i)
		{
			pDepthBuffer[i]->SetDepthSRV(15);

			std::list<std::shared_ptr<LightComponent>>::iterator iter = m_LightList[i].begin();
			std::list<std::shared_ptr<LightComponent>>::iterator iterEnd = m_LightList[i].end();

			for (; iter != iterEnd; ++iter)
			{
				(*iter)->Bind(bFirstLightPass);

				Graphics::GetInst()->GetDeviceContext()->Draw(4, 0);

				(*iter)->PostBind();

				bFirstLightPass = false;
			}

			pDepthBuffer[i]->ResetSRV(15);
		}

		m_pAccBlend->PostBind();

		m_pDecalMRT->ResetSRV();
		pMRT->ResetSRV(10);
		pMRT->ResetSRV(18);
		pMRT->ResetSRV();

	}

	float RenderManager::GetBloomThreshold() const
	{
		return m_tDownScaleCBuffer.fBloomThreshold;
	}

	void RenderManager::RenderShadow()
	{
		// Pass cost, for the cull A/B (see GetOpaqueMs).
		LARGE_INTEGER tFreq, tBeg, tEnd;
		QueryPerformanceFrequency(&tFreq);
		QueryPerformanceCounter(&tBeg);

		const std::shared_ptr<LightComponent>& pLight = Graphics::GetInst()->GetLight();

		if (!pLight)
		{
			return;
		}

		pDepthBuffer[2]->Clear(D3D11_CLEAR_DEPTH);

		pDepthBuffer[2]->SetTargets();

		pShadowPixelShader->Bind();

		// Force a known depth-write DSS — RenderDecal leaves whatever
		// state its PostBind restored (driver default isn't guaranteed
		// to be write-ALL), so without this the shadow depth target may
		// stay at its clear value (1.0) and every screen pixel reads as
		// "lit", producing fShadowAttr=1 OR (with reversed compare)
		// fShadowAttr=0 → blacked-out frame. Mirrors RenderCustomDepth's
		// rationale (RenderManager.cpp:783-786).
		if (m_pCustomDepthWriteState) m_pCustomDepthWriteState->Bind();

		// Component-side shadow iterate (re-introduction after Phase E5
		// removed the Drawable path). Walk every MeshRenderer bucket in
		// the OPACUE layer depth-only through the dedicated ShadowVS /
		// ShadowAnimVS. Transform::Bind() auto-populates g_matLightWVP
		// from the active PointLight, so per-MR Transform bind alone
		// wires the light-clip-space transform — no extra plumbing.
		Graphics::GetInst()->ResetBindCache();

		auto& mapBuckets = m_mapMeshInstance[static_cast<int>(RENDER_LAYER::OPACUE)]; 

		for (auto& kv : mapBuckets)
		{
			auto& bucket = kv.second;
			if (bucket.empty()) continue;

			// Try DrawInstanced shadow path first (homogeneous, no Anim,
			// no decorator). Returns false → fall through to solo iterate.
			if (TryRenderShadowInstancedBucket(bucket)) continue;

			for (const auto& pMR : bucket)
			{
				if (!pMR || !pMR->GetMesh()) continue;

				GameObject* pOwner = pMR->GetGameObjectOwner();
				std::shared_ptr<Transform> pTr =
					pOwner ? pOwner->GetComponent<Transform>() : nullptr;
				if (pTr) pTr->Bind();

				// Skinned variant when the MR has Animation — the static
				// VS transforms by g_matLightWVP directly, the anim VS
				// first applies the bone palette from Animation::Bind().
				const std::shared_ptr<Animation>& pAnim = pMR->GetAnimation();
				const std::shared_ptr<VertexShader>& pSelVS =
					pAnim ? pAnimShadowVertexShader : pShadowVertexShader;
				pSelVS->Bind();
				if (pAnim) pAnim->Bind();

				// VB/IB/IL/Topology only. PS/Material/Textures skipped —
				// ShadowPS already bound and depth-only output discards
				// material data.
				pMR->BindExceptShader();

				pMR->GetMesh()->Draw(pMR->MakeMaterialResolver());

				pMR->PostBindExceptShader();
				if (pAnim) pAnim->PostBind();
				pSelVS->PostBind();
				if (pTr) pTr->PostBind();
			}
		}

		if (m_pCustomDepthWriteState) m_pCustomDepthWriteState->PostBind();

		pShadowPixelShader->PostBind();

		pDepthBuffer[2]->ResetTargets();

		QueryPerformanceCounter(&tEnd);
		m_fShadowMs = m_fShadowMs * 0.9
		            + (1000.0 * (tEnd.QuadPart - tBeg.QuadPart) / tFreq.QuadPart) * 0.1;
	}

	std::shared_ptr<class Texture> RenderManager::GetHDRDownScaleTexture() const
	{
		return m_pHDRDownScaleTexture;
	}
	float RenderManager::GetFOVValueX() const
	{
		return m_tHDRCBuffer.vDOFFarValues.x;
	}
	float RenderManager::GetFOVValueY()	const
	{
		return m_tHDRCBuffer.vDOFFarValues.y;
	}
	std::shared_ptr<class Texture> RenderManager::GetBloomTexture()	const
	{
		return m_pBloomTexture;
	}
	std::shared_ptr<class Texture> RenderManager::GetBloomFinalTexture()	const
	{
		return m_pBloomFinalTexture;
	}

	void RenderManager::SetFogColor(const Vector3& vColor)
	{
		m_tFogCBuffer.vFogColor = vColor;

		m_pFogCBuffer->UpdateBuffer(m_tFogCBuffer);
	}

	void RenderManager::SetFogHighlightColor(const Vector3& vColor)
	{
		m_tFogCBuffer.vFogHighlightColor = vColor;

		m_pFogCBuffer->UpdateBuffer(m_tFogCBuffer);
	}

	void RenderManager::SetFogStartDepth(float fDepth)
	{
		m_tFogCBuffer.fFogStartDepth = fDepth;

		m_pFogCBuffer->UpdateBuffer(m_tFogCBuffer);
	}

	void RenderManager::SetFogDensity(float fDensity)
	{
		m_tFogCBuffer.fFogGlobalDensity = fDensity;

		m_pFogCBuffer->UpdateBuffer(m_tFogCBuffer);
	}

	void RenderManager::SetFogHeightFallOff(float fHeightFallOff)
	{
		m_tFogCBuffer.fFogHeightFallOff = fHeightFallOff;

		m_pFogCBuffer->UpdateBuffer(m_tFogCBuffer);
	}

	const Vector3& RenderManager::GetFogColor() const
	{
		return m_tFogCBuffer.vFogColor;
	}

	const Vector3& RenderManager::GetFogHighlightColor() const
	{
		return m_tFogCBuffer.vFogHighlightColor;
	}

	float RenderManager::GetFogStartDepth() const
	{
		return m_tFogCBuffer.fFogStartDepth;
	}

	float RenderManager::GetFogDensity() const
	{
		return m_tFogCBuffer.fFogGlobalDensity;
	}

	float RenderManager::GetFogHeightFallOff() const
	{
		return m_tFogCBuffer.fFogHeightFallOff;
	}

	void RenderManager::SetAmbientColor(const Vector3& vColor)
	{
		m_tFogCBuffer.vAmbient.x = vColor.x;
		m_tFogCBuffer.vAmbient.y = vColor.y;
		m_tFogCBuffer.vAmbient.z = vColor.z;

		m_pFogCBuffer->UpdateBuffer(m_tFogCBuffer);
	}

	void RenderManager::SetAmbientIntensity(float fIntensity)
	{
		m_tFogCBuffer.vAmbient.w = fIntensity;

		m_pFogCBuffer->UpdateBuffer(m_tFogCBuffer);
	}

	Vector3 RenderManager::GetAmbientColor() const
	{
		return Vector3(m_tFogCBuffer.vAmbient.x, m_tFogCBuffer.vAmbient.y, m_tFogCBuffer.vAmbient.z);
	}

	float RenderManager::GetAmbientIntensity() const
	{
		return m_tFogCBuffer.vAmbient.w;
	}

	void RenderManager::RenderDecal()
	{
		pMRT->SetDepthSRV(10);

		m_pDecalMRT->SetTargets();

		m_pDecalBlend->Bind();

		m_pNoDepthRead->Bind();

		// Phase E5 — Drawable iterate / instancing removed (no live
		// Drawable instances). Component-side decal pass:
		for (const auto& pDecal : m_DecalList)
		{
			if (pDecal) pDecal->Bind();
		}

		m_pNoDepthRead->PostBind();

		m_pDecalBlend->PostBind();

		m_pDecalMRT->ResetTargets();

		pMRT->ResetSRV(10);

		// Decals draw a real mesh via Mesh::Draw, leaving a vertex buffer +
		// STANDARD input layout bound. Clear them so a later non-indexed pass
		// doesn't validate its draw against the leftover (smaller) decal VB
		// (DEVICE_DRAW_VERTEX_BUFFER_TOO_SMALL) and so stale state can't break
		// subsequent draws. No-op when nothing was drawn.
		if (!m_DecalList.empty())
		{
			ID3D11Buffer* pNullVB = nullptr;
			UINT iZero = 0;
			Graphics::GetInst()->GetDeviceContext()->IASetVertexBuffers(0, 1, &pNullVB, &iZero, &iZero);
			Graphics::GetInst()->GetDeviceContext()->IASetInputLayout(nullptr);
			Graphics::GetInst()->ResetBindCache();
		}
	}

	void RenderManager::RenderSkyBox()
	{
		if (!m_pSkyBox)
		{
			return;
		}
		Graphics::GetInst()->ResetBindCache();

		pMRT->SetDepthSRV(10);

		m_pNoDepthRead->Bind();

		m_pCullFront->Bind();

		// Phase E5 — SkyBox is a Component now; bind owner Transform CB
		// (the WVP matrix the skybox shader expects) before SkyBox::Bind,
		// which mirrors the MeshRendererComponent render path.
		GameObject* pSkyBoxOwner = m_pSkyBox->GetGameObjectOwner();
		std::shared_ptr<Transform> pSkyBoxTr =
			pSkyBoxOwner ? pSkyBoxOwner->GetComponent<Transform>() : nullptr;
		if (pSkyBoxTr) pSkyBoxTr->Bind();

		m_pSkyBox->Bind();

		if (pSkyBoxTr) pSkyBoxTr->PostBind();

		m_pCullFront->PostBind();

		m_pNoDepthRead->PostBind();

		pMRT->ResetSRV(10);
	}

	void RenderManager::PostProcessing()
	{
		m_pDownScaleCBuffer->Bind();

		HDRDownScaleFirst();

		HDRDownScaleSecond();

		Bloom();

		RenderHDR();

		m_pPrevAverageLightBuffer.swap(m_pAverageLightBuffer);
	}

	void RenderManager::RenderOutline()
	{
		// 외곽선 셰이더가 아직 안 올라왔거나, CustomDepth/Stencil이 없으면 skip.
		if (!m_pOutlinePS || !m_pCustomDepth || !pMultiVertexShader) return;
		if (!m_pCustomDepth->GetStencilSRV()) return;

		// CustomDepth에 그릴 MR이 하나라도 있었는지 — 없으면 패스 전체 skip.
		auto& mapBuckets = m_mapMeshInstance[static_cast<int>(RENDER_LAYER::OPACUE)];
		bool bAny = false;
		for (auto& kv : mapBuckets)
		{
			if (kv.second.empty()) continue;
			const auto& pFirst = kv.second.front();
			if (pFirst && pFirst->IsCustomDepthEnabled() && pFirst->GetCustomStencil() > 0)
			{
				bAny = true; break;
			}
		}
		if (!bAny) return;

		// CBuffer 갱신 — 매 프레임 텍셀 사이즈/색/두께 반영.
		m_tOutlineCBuffer.vTexelSize.x = 1.f / Window::GetInst()->GetWidth();
		m_tOutlineCBuffer.vTexelSize.y = 1.f / Window::GetInst()->GetHeight();
		m_pOutlineCBuffer->UpdateBuffer(m_tOutlineCBuffer);
		m_pOutlineCBuffer->Bind();

		// CustomDepth는 GetDepthSRV()는 안 쓰지만 stencil SRV는 t29에 필요.
		m_pCustomDepth->SetStencilSRV(29);

		if (m_pOutlineDSS)   m_pOutlineDSS->Bind();
		if (m_pOutlineBlend) m_pOutlineBlend->Bind();

		auto* pCtx = Graphics::GetInst()->GetDeviceContext();
		// VS_Multi는 SV_VertexID만 사용 — IL/VB가 필요 없음. 직전 패스의 IL이
		// 남아 있으면 D3D11이 "VB 너무 작음" 경고. 명시적으로 nullptr 해제.
		pCtx->IASetInputLayout(nullptr);
		pCtx->IASetVertexBuffers(0, 0, nullptr, nullptr, nullptr);
		pCtx->IASetIndexBuffer(nullptr, DXGI_FORMAT_UNKNOWN, 0);
		pCtx->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);

		pMultiVertexShader->Bind();
		m_pOutlinePS->Bind();

		pCtx->Draw(4, 0);

		m_pOutlinePS->PostBind();
		pMultiVertexShader->PostBind();

		if (m_pOutlineBlend) m_pOutlineBlend->PostBind();
		if (m_pOutlineDSS)   m_pOutlineDSS->PostBind();

		// t29 슬롯 해제 — 다음 프레임의 다른 패스가 같은 슬롯을 GBuffer 등으로
		// 쓸 수 있으므로 명시적으로 unbind.
		ID3D11ShaderResourceView* pNull = nullptr;
		pCtx->PSSetShaderResources(29, 1, &pNull);
	}

	void RenderManager::Clear()
	{
		m_DecalList.clear();
		m_UIList.clear();

		for (int i = 0; i < static_cast<int>(RENDER_LAYER::END); ++i)
		{
			// Empty each bucket but keep the map's keys and each vector's
			// capacity — that is the point of the vector (see the member's
			// comment). Clearing the map instead would free every bucket
			// and hand next frame's registrations a fresh allocation each.
			//
			// Buckets left empty cost an iteration and are skipped by every
			// pass; their number is bounded by the distinct instance keys
			// the scene uses, not by the entity count.
			for (auto& kv : m_mapMeshInstance[i])
			{
				kv.second.clear();
			}

			m_ParticleList[i].clear();
			m_CustomRenderList[i].clear();
		}

		// Reset per-frame stats. The HUD samples this in the same frame's
		// UI render — Clear() runs after RenderUI, so the values the HUD
		// just read for THIS frame are what get wiped here. Next frame's
		// RenderOpaque accumulates fresh.
		m_InstancedBucketCounts.clear();

		for (int i = 0; i < static_cast<int>(LIGHT_TYPE::END); ++i)
		{
			m_LightList[i].clear();
		}

		// Phase E5 — m_RenderList<Drawable>, m_ShadowList, m_mapInstance,
		// m_mapShadowInstance removed; clearing them is no longer needed.

		m_pHDRTexture->Clear();

		m_pBlurTarget->Clear();
	}

	void RenderManager::HDRDownScaleFirst()
	{
		m_pHDRTexture->SetSRV();

		m_pDownScaleFirstCS->Bind();

		m_pLightBuffer->SetUAV(5);

		m_pHDRDownScaleTexture->SetUAV(6);

		int iPixelCount = Window::GetInst()->GetWidth() * Window::GetInst()->GetHeight();

		m_pDownScaleFirstCS->Dispatch(iPixelCount / 1024 + static_cast<bool>(iPixelCount % 1024));

		m_pHDRDownScaleTexture->ResetUAV(6);

		m_pLightBuffer->ResetUAV(5);

		m_pHDRTexture->ResetSRV();
	}

	void RenderManager::HDRDownScaleSecond()
	{
		m_pDownScaleSecondCS->Bind();

		m_pLightBuffer->SetSRV(41);

		m_pAverageLightBuffer->SetUAV(5);

		m_pPrevAverageLightBuffer->SetSRV(2);

		m_pDownScaleSecondCS->Dispatch();

		m_pPrevAverageLightBuffer->ResetSRV(2);

		m_pAverageLightBuffer->ResetUAV(5);

		m_pLightBuffer->ResetSRV(41);
	}

	void RenderManager::RenderHDR()
	{
		m_pHDRCBuffer->Bind();

		// Shockwave distortion params (b13). iCount==0 → shader no-ops.
		m_pShockwaveCBuffer->Bind();

		m_pHDRTexture->SetSRV(0, 0);

		m_pBloomFinalTexture->Bind();

		m_pHDRDownScaleTexture->Bind();

		pMultiVertexShader->Bind();

		pMRT->SetDepthSRV(10);

		m_pHDRPS->Bind();

		m_pAverageLightBuffer->SetSRV(1);

		Graphics::GetInst()->GetDeviceContext()->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);

		Graphics::GetInst()->GetDeviceContext()->IASetVertexBuffers(0, 0, nullptr, nullptr, nullptr);

		Graphics::GetInst()->GetDeviceContext()->IASetIndexBuffer(nullptr, DXGI_FORMAT_UNKNOWN, 0);

		Graphics::GetInst()->GetDeviceContext()->Draw(4, 0);

		m_pAverageLightBuffer->ResetSRV(1);

		pMRT->ResetSRV(10);

		m_pHDRDownScaleTexture->ResetSRV();

		m_pHDRTexture->ResetSRV(0);

		m_pBloomFinalTexture->ResetSRV();
	}

	void RenderManager::Bloom()
	{
		Bright();

		BloomFilter();
	}

	void RenderManager::Bright()
	{
		m_pBloomTexture->SetUAV(0);

		m_pHDRDownScaleTexture->Bind();

		m_pAverageLightBuffer->SetSRV(1);

		m_pBrightCS->Bind();

		m_pBrightCS->Dispatch(m_tDownScaleCBuffer.iGroupSize);

		m_pAverageLightBuffer->ResetSRV(1);

		m_pHDRDownScaleTexture->ResetSRV();

		m_pBloomTexture->ResetUAV(0);
	}
	void RenderManager::RenderBlur()
	{
		m_pBlurTarget->SetTargets(pMRT->GetDSV());

		m_pDestAlpha->Bind();

		pDepthBuffer[static_cast<int>(LIGHT_TYPE::DIRECTIONAL)]->SetDepthSRV(15);

		// Phase E5 — Drawable iterate removed (no live instances).
		// Component-side particle pass for BLUR layer.
		for (const auto& pParticle : m_ParticleList[static_cast<int>(RENDER_LAYER::BLUR)])
		{
			if (pParticle) pParticle->Bind();
		}

		// Phase E5 — generic Component render callbacks for BLUR layer
		// (used by Client::Trail and any future custom Component).
		for (const auto& fn : m_CustomRenderList[static_cast<int>(RENDER_LAYER::BLUR)])
		{
			if (fn) fn();
		}

		pDepthBuffer[static_cast<int>(LIGHT_TYPE::DIRECTIONAL)]->ResetSRV(15);

		m_pDestAlpha->PostBind();

		m_pBlurTarget->ResetTargets();

		m_pBlurTarget->SetSRV(0, 0);

		m_pBlurTexture->SetUAV(0);

		m_pDownScaleCBuffer->Bind();

		m_pBlurCS->Bind();

		m_pBlurCS->Dispatch(static_cast<int>(ceil((Window::GetInst()->GetWidth() * Window::GetInst()->GetHeight()) / 1024.f)));

		m_pBlurTexture->ResetUAV(0);

		m_pBlurTarget->ResetSRV(0);

		m_pAlphaBlend->Bind();

		m_pBlurTexture->Bind();

		pBlurNullVertexShader->Bind();

		pBlurNullPixelShader->Bind();

		m_pHDRTexture->SetTargets();

		Graphics::GetInst()->GetDeviceContext()->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
		Graphics::GetInst()->GetDeviceContext()->IASetVertexBuffers(0, 0, nullptr, nullptr, nullptr);
		Graphics::GetInst()->GetDeviceContext()->IASetIndexBuffer(nullptr, DXGI_FORMAT_UNKNOWN, 0);
		Graphics::GetInst()->GetDeviceContext()->Draw(4, 0);

		m_pBlurTexture->PostBind();

		m_pHDRTexture->ResetTargets();

		m_pAlphaBlend->PostBind();
	}
#ifdef _DEBUG
	void RenderManager::RenderDebug()
	{
		m_pNoDepthRead->Bind();

		pNullVertexShader->Bind();

		pNullPixelShader->Bind();

		Graphics::GetInst()->GetDeviceContext()->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);

		Graphics::GetInst()->GetDeviceContext()->IASetVertexBuffers(0, 0, nullptr, nullptr, nullptr);

		Graphics::GetInst()->GetDeviceContext()->IASetIndexBuffer(nullptr, DXGI_FORMAT_UNKNOWN, 0);

		Vector3 vPos = {100.f, 100.f, 0.f};

		TRANSFORMBUFFER tBuffer = {};

		for (int i = 0; i < 4; ++i)
		{
			pMRT->SetSRV(i, 0);

			tBuffer.matWorldViewProject = Matrix::Scaling(100.f, 100.f, 1.f) * Matrix::TranslateFromVector(vPos) *
				Matrix::OthorGraphicLH(0.f, static_cast<float>(Window::GetInst()->GetWidth()), static_cast<float>(Window::GetInst()->GetHeight()), 0.f, 0.f, 500.f);

			tBuffer.matWorldViewProject.Transpose();

			m_pTransformBuffer->UpdateBuffer(tBuffer);

			m_pTransformBuffer->Bind();

			Graphics::GetInst()->GetDeviceContext()->Draw(4, 0);

			vPos.y += 100.f;
		}

		vPos.x += 100.f;
		vPos.y = 100.f;

		pMRT->SetDepthSRV(0);

		tBuffer.matWorldViewProject = Matrix::Scaling(100.f, 100.f, 1.f) * Matrix::TranslateFromVector(vPos) *
			Matrix::OthorGraphicLH(0.f, static_cast<float>(Window::GetInst()->GetWidth()), static_cast<float>(Window::GetInst()->GetHeight()), 0.f, 0.f, 500.f);

		tBuffer.matWorldViewProject.Transpose();

		m_pTransformBuffer->UpdateBuffer(tBuffer);

		m_pTransformBuffer->Bind();

		Graphics::GetInst()->GetDeviceContext()->Draw(4, 0);

		vPos.y += 100.f;

		for (int i = 0; i < 3; ++i)
		{
			pDepthBuffer[i]->SetDepthSRV(0);

			tBuffer.matWorldViewProject = Matrix::Scaling(100.f, 100.f, 1.f) * Matrix::TranslateFromVector(vPos) *
				Matrix::OthorGraphicLH(0.f, static_cast<float>(Window::GetInst()->GetWidth()), static_cast<float>(Window::GetInst()->GetHeight()), 0.f, 0.f, 500.f);

			tBuffer.matWorldViewProject.Transpose();

			m_pTransformBuffer->UpdateBuffer(tBuffer);

			m_pTransformBuffer->Bind();

			Graphics::GetInst()->GetDeviceContext()->Draw(4, 0);

			vPos.y += 100.f;
		}

		vPos.x += 100.f;
		vPos.y = 100.f;

		for (int i = 0; i < 4; ++i)
		{
			m_pDecalMRT->SetSRV(i, 0);

			tBuffer.matWorldViewProject = Matrix::Scaling(100.f, 100.f, 1.f) * Matrix::TranslateFromVector(vPos) *
				Matrix::OthorGraphicLH(0.f, static_cast<float>(Window::GetInst()->GetWidth()), static_cast<float>(Window::GetInst()->GetHeight()), 0.f, 0.f, 500.f);

			tBuffer.matWorldViewProject.Transpose();

			m_pTransformBuffer->UpdateBuffer(tBuffer);

			m_pTransformBuffer->Bind();

			Graphics::GetInst()->GetDeviceContext()->Draw(4, 0);

			vPos.y += 100.f;
		}

		vPos.x += 100.f;
		vPos.y = 100.f;

		m_pHDRTexture->SetSRV(0, 0);

		tBuffer.matWorldViewProject = Matrix::Scaling(100.f, 100.f, 1.f) * Matrix::TranslateFromVector(vPos) *
			Matrix::OthorGraphicLH(0.f, static_cast<float>(Window::GetInst()->GetWidth()), static_cast<float>(Window::GetInst()->GetHeight()), 0.f, 0.f, 500.f);

		tBuffer.matWorldViewProject.Transpose();

		m_pTransformBuffer->UpdateBuffer(tBuffer);

		m_pTransformBuffer->Bind();

		Graphics::GetInst()->GetDeviceContext()->Draw(4, 0);

		vPos.y += 100.f;

		Graphics::GetInst()->GetDeviceContext()->PSSetShaderResources(0, 1, m_pBloomFinalTexture->GetSRV().GetAddressof());

		tBuffer.matWorldViewProject = Matrix::Scaling(100.f, 100.f, 1.f) * Matrix::TranslateFromVector(vPos) *
			Matrix::OthorGraphicLH(0.f, static_cast<float>(Window::GetInst()->GetWidth()), static_cast<float>(Window::GetInst()->GetHeight()), 0.f, 0.f, 500.f);

		tBuffer.matWorldViewProject.Transpose();

		m_pTransformBuffer->UpdateBuffer(tBuffer);

		m_pTransformBuffer->Bind();

		Graphics::GetInst()->GetDeviceContext()->Draw(4, 0);

		pMRT->ResetSRV(0);

		m_pNoDepthRead->PostBind();
	}
#endif
	void RenderManager::RenderUI()
	{
		Graphics::GetInst()->ResetBindCache();

		m_pAlphaBlend->Bind();

		// First-class UIRenderer pass — Components self-register here from
		// PreDraw (RenderManager::AddUIRenderer). Direct Bind() call, no
		// std::function indirection.
		for (const auto& w : m_UIList)
		{
			if (auto p = w.lock()) p->Bind();
		}

		// Generic Component render callbacks for UI layer (e.g., editor
		// selection-outline pass, EnemyCountHUD, DamageText — anything
		// that isn't a UIRenderer).
		for (const auto& fn : m_CustomRenderList[static_cast<int>(RENDER_LAYER::UI)])
		{
			if (fn) fn();
		}

		m_pAlphaBlend->PostBind();
	}

	void RenderManager::BloomFilter()
	{
		m_pBloomTexture->Bind();

		m_pBloomFinalTexture->SetUAV(0);

		m_pBloomVerticalFilterCS->Bind();

		m_pBloomVerticalFilterCS->Dispatch(m_tDownScaleCBuffer.iResX, static_cast<int>(ceil(m_tDownScaleCBuffer.iResY / (128.f - 12.f))));

		m_pBloomHorizontalFilterCS->Bind();

		m_pBloomHorizontalFilterCS->Dispatch(static_cast<int>(ceil(m_tDownScaleCBuffer.iResX / (128.f - 12.f))), m_tDownScaleCBuffer.iResY);

		m_pBloomFinalTexture->ResetUAV(0);

		m_pBloomTexture->ResetSRV();
	}

#ifdef _DEBUG
	void RenderManager::InitDebugLines()
	{
		m_pDebugLineVS       = StaticFindBindable<VertexShader>("DebugLineVS");
		m_pDebugLinePS       = StaticFindBindable<PixelShader>("DebugLinePS");
		m_pDebugLineIL       = StaticFindBindable<InputLayout>("DebugLineIL");
		m_pDebugLineTopology = StaticFindBindable<Topology>("LineList");

		// Bright yellow wireframe tint. Material owns the diffuse-colour
		// constant buffer slot (b2 / g_vDiffuseColor) that DebugLinePS reads.
		m_pDebugLineMaterial = std::make_shared<Material>();
		if (m_pDebugLineMaterial)
		{
			m_pDebugLineMaterial->SetDiffuseColor(1.f, 0.85f, 0.1f, 1.f);
		}
	}

	void RenderManager::AddDebugLine(const Vector3& p0, const Vector3& p1)
	{
		if (!m_bDebugDrawColliders) return;
		m_DebugLineVertices.push_back(p0);
		m_DebugLineVertices.push_back(p1);
	}

	void RenderManager::FlushDebugLines()
	{
		if (m_DebugLineVertices.empty()) return;

		auto* pDev = Graphics::GetInst()->GetDevice();
		auto* pCtx = Graphics::GetInst()->GetDeviceContext();

		const unsigned int iNeeded = static_cast<unsigned int>(m_DebugLineVertices.size());

		// Grow VB to next power of two when capacity is short.
		if (iNeeded > m_iDebugLineVBCapacity)
		{
			unsigned int iCap = m_iDebugLineVBCapacity ? m_iDebugLineVBCapacity : 256;
			while (iCap < iNeeded) iCap *= 2;

			D3D11_BUFFER_DESC desc = {};
			desc.ByteWidth           = static_cast<UINT>(sizeof(Vector3) * iCap);
			desc.Usage               = D3D11_USAGE_DYNAMIC;
			desc.BindFlags           = D3D11_BIND_VERTEX_BUFFER;
			desc.CPUAccessFlags      = D3D11_CPU_ACCESS_WRITE;
			desc.StructureByteStride = sizeof(Vector3);

			// CPtr::operator&() releases the existing buffer and hands the
			// raw slot to CreateBuffer, which fills it with refcount 1 — no
			// double-AddRef needed.
			if (FAILED(pDev->CreateBuffer(&desc, nullptr, &m_pDebugLineVB)))
			{
				m_DebugLineVertices.clear();
				return;
			}
			m_iDebugLineVBCapacity = iCap;
		}

		// Upload world-space line vertices.
		{
			D3D11_MAPPED_SUBRESOURCE mapped = {};
			if (SUCCEEDED(pCtx->Map(*m_pDebugLineVB, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)))
			{
				memcpy(mapped.pData, m_DebugLineVertices.data(),
					iNeeded * sizeof(Vector3));
				pCtx->Unmap(*m_pDebugLineVB, 0);
			}
		}

		// Bind shaders / input layout / topology.
		if (m_pDebugLineVS)       m_pDebugLineVS->Bind();
		if (m_pDebugLinePS)       m_pDebugLinePS->Bind();
		if (m_pDebugLineIL)       m_pDebugLineIL->Bind();
		if (m_pDebugLineTopology) m_pDebugLineTopology->Bind();

		// Disable depth so wireframes overlay everything — including geometry
		// drawn earlier in the frame and the post-processed back buffer.
		if (m_pNoDepthRead) m_pNoDepthRead->Bind();

		// Transform CB — vertices are pre-transformed to world space, so
		// matWorldViewProject = view * proj only.
		auto pCamera = Graphics::GetInst()->GetCamera();
		if (pCamera && m_pTransformBuffer)
		{
			TRANSFORMBUFFER tBuf = {};
			tBuf.matWorldViewProject = pCamera->GetViewProject();
			tBuf.matWorldViewProject.Transpose();
			m_pTransformBuffer->UpdateBuffer(tBuf);
			m_pTransformBuffer->Bind();
		}

		// Colour CB (b2 / g_vDiffuseColor).
		if (m_pDebugLineMaterial) m_pDebugLineMaterial->Bind();

		// Bind VB + draw.
		UINT stride = sizeof(Vector3);
		UINT offset = 0;
		ID3D11Buffer* pVB = *m_pDebugLineVB;
		pCtx->IASetVertexBuffers(0, 1, &pVB, &stride, &offset);
		pCtx->Draw(iNeeded, 0);

		m_DebugLineVertices.clear();
	}
#endif
}