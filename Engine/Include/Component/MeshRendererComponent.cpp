#include "MeshRendererComponent.h"
#include "../Bindable/BindableManager.h"
#include "../Bindable/InputLayout.h"
#include "../Bindable/Topology.h"
#include "../Bindable/Mesh.h"
#include "../Bindable/VertexShader.h"
#include "../Bindable/PixelShader.h"
#include "../Bindable/Material.h"
#include "../Bindable/Texture.h"
#include "../Bindable/Animation.h"
#include "../Bindable/Transform.h"
#include "../Render/RenderManager.h"
#include "../GameObject/GameObject.h"

namespace Engine
{
	MeshRendererComponent::MeshRendererComponent() :
		m_eRenderLayer(RENDER_LAYER::OPACUE)
		, m_iInstanceKey(0)
	{
	}

	MeshRendererComponent::MeshRendererComponent(const MeshRendererComponent& other) :
		Component(other)
		, m_pMesh(other.m_pMesh)
		, m_pVertexShader(other.m_pVertexShader)
		, m_pPixelShader(other.m_pPixelShader)
		, m_pMaterial(other.m_pMaterial)
		, m_vecTexture(other.m_vecTexture)
		, m_pAnimation(other.m_pAnimation)
		, m_OverrideMaterials(other.m_OverrideMaterials)
		, m_OtherBindables(other.m_OtherBindables)
		, m_eRenderLayer(other.m_eRenderLayer)
		, m_iInstanceKey(other.m_iInstanceKey)
	{
	}

	void MeshRendererComponent::SetMesh(const std::shared_ptr<Mesh>& p) { m_pMesh = p; UpdateInstanceKey(); }
	const std::shared_ptr<Mesh>& MeshRendererComponent::GetMesh() const { return m_pMesh; }

	void MeshRendererComponent::SetVertexShader(const std::shared_ptr<VertexShader>& p) { m_pVertexShader = p; UpdateInstanceKey(); }
	const std::shared_ptr<VertexShader>& MeshRendererComponent::GetVertexShader() const { return m_pVertexShader; }

	void MeshRendererComponent::SetPixelShader(const std::shared_ptr<PixelShader>& p) { m_pPixelShader = p; UpdateInstanceKey(); }
	const std::shared_ptr<PixelShader>& MeshRendererComponent::GetPixelShader() const { return m_pPixelShader; }

	void MeshRendererComponent::SetMaterial(const std::shared_ptr<Material>& p)
	{
		m_pMaterial = p;
		UpdateInstanceKey();
	}
	const std::shared_ptr<Material>& MeshRendererComponent::GetMaterial() const { return m_pMaterial; }

	void MeshRendererComponent::SetStandardPipeline(const std::string& strPixelShaderTag)
	{
		SetVertexShader(StaticFindBindable<VertexShader>(STANDARD_VS));
		SetPixelShader(StaticFindBindable<PixelShader>(strPixelShaderTag));
		AddBindable(StaticFindBindable<InputLayout>(STANDARD_INPUT_LAYOUT));
		AddBindable(StaticFindBindable<Topology>(STANDARD_TOPOLOGY));
	}

	void MeshRendererComponent::SetMaterialWithOverride(const std::shared_ptr<Material>& p)
	{
		SetMaterial(p);
		SetOverrideMaterial(0, 0, p);
	}

	void MeshRendererComponent::SetOverrideMaterial(int iContainerIdx, int iSubIdx, const std::shared_ptr<Material>& p)
	{
		if (iContainerIdx < 0 || iSubIdx < 0) return;
		if (static_cast<int>(m_OverrideMaterials.size()) <= iContainerIdx)
			m_OverrideMaterials.resize(iContainerIdx + 1);
		auto& row = m_OverrideMaterials[iContainerIdx];
		if (static_cast<int>(row.size()) <= iSubIdx)
			row.resize(iSubIdx + 1);
		row[iSubIdx] = p;
		UpdateInstanceKey();
	}

	std::shared_ptr<Material> MeshRendererComponent::GetOverrideMaterial(int iContainerIdx, int iSubIdx) const
	{
		if (iContainerIdx < 0 || iSubIdx < 0) return nullptr;
		if (static_cast<int>(m_OverrideMaterials.size()) <= iContainerIdx) return nullptr;
		const auto& row = m_OverrideMaterials[iContainerIdx];
		if (static_cast<int>(row.size()) <= iSubIdx) return nullptr;
		return row[iSubIdx];
	}

	std::shared_ptr<Material> MeshRendererComponent::GetEffectiveMaterial(int iContainerIdx, int iSubIdx) const
	{
		if (auto p = GetOverrideMaterial(iContainerIdx, iSubIdx)) return p;
		if (m_pMaterial) return m_pMaterial;
		if (m_pMesh) return m_pMesh->GetMaterial(iContainerIdx, iSubIdx);
		return nullptr;
	}

	const Material* MeshRendererComponent::EffectiveMaterialRaw(
		int iContainerIdx, int iSubIdx, std::shared_ptr<Material>& pKeepAlive) const
	{
		if (iContainerIdx >= 0 && iSubIdx >= 0
			&& static_cast<int>(m_OverrideMaterials.size()) > iContainerIdx)
		{
			const std::vector<std::shared_ptr<Material>>& row =
				m_OverrideMaterials[iContainerIdx];

			if (static_cast<int>(row.size()) > iSubIdx && row[iSubIdx])
			{
				return row[iSubIdx].get();
			}
		}

		if (m_pMaterial)
		{
			return m_pMaterial.get();
		}

		if (m_pMesh)
		{
			pKeepAlive = m_pMesh->GetMaterial(iContainerIdx, iSubIdx);
			return pKeepAlive.get();
		}

		return nullptr;
	}

	std::function<std::shared_ptr<Material>(int, int)> MeshRendererComponent::MakeMaterialResolver() const
	{
		// Skip the per-draw indirection if neither layer of override is set —
		// callers can just rely on Mesh's own slot materials.
		bool bHasPerSlot = false;
		for (const auto& row : m_OverrideMaterials)
		{
			for (const auto& p : row) { if (p) { bHasPerSlot = true; break; } }
			if (bHasPerSlot) break;
		}
		if (!bHasPerSlot && !m_pMaterial) return nullptr;

		// Capture self pointer (not this raw) only if the component is
		// alive — caller scope is the render frame so a weak capture is
		// fine. Using `this` is OK here: resolver is consumed within the
		// same Draw call.
		return [this](int c, int s) -> std::shared_ptr<Material>
		{
			if (auto p = GetOverrideMaterial(c, s)) return p;
			return m_pMaterial;
		};
	}

	void MeshRendererComponent::AddTexture(const std::shared_ptr<Texture>& p)
	{
		m_vecTexture.push_back(p);
		UpdateInstanceKey();
	}
	const std::vector<std::shared_ptr<Texture>>& MeshRendererComponent::GetTextures() const { return m_vecTexture; }

	void MeshRendererComponent::SetAnimation(const std::shared_ptr<Animation>& p) { m_pAnimation = p; UpdateInstanceKey(); }
	const std::shared_ptr<Animation>& MeshRendererComponent::GetAnimation() const { return m_pAnimation; }

	void MeshRendererComponent::AddBindable(const std::shared_ptr<Bindable>& p)
	{
		assert(p != nullptr);

		// Route known types into named slots; everything else goes into the
		// generic side-list. Mirrors Drawable::AddChild's switch dispatch.
		switch (p->GetBindableType())
		{
		case BINDABLE_TYPE::MESH:
			SetMesh(std::static_pointer_cast<Mesh>(p));
			return;
		case BINDABLE_TYPE::VERTEX_SHADER:
			SetVertexShader(std::static_pointer_cast<VertexShader>(p));
			return;
		case BINDABLE_TYPE::PIXEL_SHADER:
			SetPixelShader(std::static_pointer_cast<PixelShader>(p));
			return;
		case BINDABLE_TYPE::MATERIAL:
			SetMaterial(std::static_pointer_cast<Material>(p));
			return;
		case BINDABLE_TYPE::TEXTURE:
			AddTexture(std::static_pointer_cast<Texture>(p));
			return;
		// Phase E3 — Animation no longer routes through AddBindable
		// (it's a Component now). Use SetAnimation(std::shared_ptr<Animation>)
		// directly via the Component API.
		default:
			break;
		}

		m_OtherBindables.push_back(p);
	}

	std::shared_ptr<Bindable> MeshRendererComponent::FindBindable(BINDABLE_TYPE eType) const
	{
		switch (eType)
		{
		case BINDABLE_TYPE::MESH:          return m_pMesh;
		case BINDABLE_TYPE::VERTEX_SHADER: return m_pVertexShader;
		case BINDABLE_TYPE::PIXEL_SHADER:  return m_pPixelShader;
		case BINDABLE_TYPE::MATERIAL:      return m_pMaterial;
		// Phase E3 — Animation migrated to Component; no longer surfaced
		// via the Bindable lookup path. Use GetAnimation() directly.
		case BINDABLE_TYPE::TEXTURE:
			return m_vecTexture.empty() ? nullptr : m_vecTexture.front();
		default:
			break;
		}

		for (const auto& p : m_OtherBindables)
		{
			if (p->GetBindableType() == eType) return p;
		}
		return nullptr;
	}

	const std::list<std::shared_ptr<Bindable>>& MeshRendererComponent::GetOtherBindables() const
	{
		return m_OtherBindables;
	}

	void MeshRendererComponent::SetRenderLayer(RENDER_LAYER eLayer) { m_eRenderLayer = eLayer; }
	RENDER_LAYER MeshRendererComponent::GetRenderLayer() const { return m_eRenderLayer; }
	size_t MeshRendererComponent::GetInstanceKey() const { return m_iInstanceKey; }

	void MeshRendererComponent::GetInstData(char* pData, int iSize) const
	{
		// Mirrors Drawable::GetInstData layout so existing "_Inst" input
		// layouts (which expect 192-byte transform block + 44-byte
		// material block) continue to work without shader changes.
		GameObject* pOwner = GetGameObjectOwner();
		if (!pOwner) return;

		// PreDraw 가 이 프레임에 적어둔 포인터. 없으면(등록 전) 찾아본다.
		Transform* pTransform = m_pFrameTransform;
		std::shared_ptr<Transform> pKeepTransform;
		if (!pTransform)
		{
			pKeepTransform = ResolveTransform();
			pTransform = pKeepTransform.get();
		}
		if (!pTransform) return;

		const TRANSFORMBUFFER& tBuffer = pTransform->GetBuffer();

		memcpy_s(pData, iSize, &tBuffer, 192);
		pData += 192;
		iSize -= 192;
		if (iSize <= 0) return;

		// Instanced draws share state across every member of the bucket;
		// use slot (0,0)'s effective material as the representative — same
		// rationale as Drawable::GetInstData's single-material assumption.
		std::shared_ptr<Material> pKeepAlive;
		const Material* pMaterial = EffectiveMaterialRaw(0, 0, pKeepAlive);
		if (!pMaterial) return;

		const MATERIAL& material = pMaterial->GetMaterial();
		memcpy_s(pData, iSize, &material.diffuseColor, 16);
		pData += 16; iSize -= 16;
		memcpy_s(pData, iSize, &material.specularColor, 16);
		pData += 16; iSize -= 16;
		memcpy_s(pData, iSize, &material.vRoughness, 8);
		pData += 8; iSize -= 8;
		memcpy_s(pData, iSize, &material.fFraction, 4);
	}

	void MeshRendererComponent::UpdateInstanceKey()
	{
		std::hash<std::string> hs;

		m_iInstanceKey = 1;
		m_iInstanceKey *= m_pMesh         ? hs(m_pMesh->GetTag())         : 1;
		m_iInstanceKey *= m_pMaterial     ? hs(m_pMaterial->GetTag())     : 1;
		m_iInstanceKey *= m_pVertexShader ? hs(m_pVertexShader->GetTag()) : 1;
		m_iInstanceKey *= m_pPixelShader  ? hs(m_pPixelShader->GetTag())  : 1;
		m_iInstanceKey *= m_pAnimation    ? hs(m_pAnimation->GetTag())    : 1;

		for (const auto& tex : m_vecTexture)
			m_iInstanceKey *= hs(tex->GetTag());

		// Per-slot overrides participate in the key so two MRs sharing the
		// same Mesh/VS/PS/Material but differing in any (c, s) override
		// land in separate instance buckets — TryRenderInstancedBucket
		// binds only the first member's material set.
		for (const auto& row : m_OverrideMaterials)
			for (const auto& p : row)
				if (p) m_iInstanceKey *= hs(p->GetTag());
	}

	void MeshRendererComponent::Bind()
	{
		// Bind every named slot + the side-list bindables. Excludes Mesh
		// (it doesn't have GPU bind logic — Mesh::Draw handles VB/IB
		// itself during the draw call). Ordering mirrors Drawable's
		// historical iteration.
		if (m_pVertexShader) m_pVertexShader->Bind();
		if (m_pPixelShader)  m_pPixelShader->Bind();
		if (m_pMaterial)     m_pMaterial->Bind();
		if (m_pAnimation)    m_pAnimation->Bind();
		for (const auto& tex : m_vecTexture) tex->Bind();
		for (const auto& b   : m_OtherBindables)
		{
			switch (b->GetObjectType())
			{
			case OBJECT_TYPE::BIND:
			case OBJECT_TYPE::COLLIDER:
				b->Bind();
				break;
			default:
				break;
			}
		}

		// Phase E5 — invoke RenderBind on every sibling Component of the
		// owning GameObject (skipping ourselves). Lets "decorator"
		// Components like PaperBurn participate in the mesh draw without
		// the MeshRenderer needing to know their concrete types. Default
		// RenderBind on Component is no-op, so this loop is cheap.
		if (GameObject* pOwner = GetGameObjectOwner())
		{
			for (const auto& pSibling : pOwner->GetComponentList())
			{
				if (pSibling.get() != this)
					pSibling->RenderBind();
			}
		}
	}

	void MeshRendererComponent::BindExceptShader()
	{
		// Used by shadow pass: skip VS/PS (they're set externally to a
		// shadow-specific pair). Keep VB/IB/IL/Topology/Transform-CB.
		for (const auto& b : m_OtherBindables)
		{
			switch (b->GetBindableType())
			{
			case BINDABLE_TYPE::VERTEX_BUFFER:
			case BINDABLE_TYPE::INDEX_BUFFER:
			case BINDABLE_TYPE::INPUTLAYOUT:
			case BINDABLE_TYPE::TOPOLOGY:
				b->Bind();
				break;
			default:
				break;
			}
		}
	}

	void MeshRendererComponent::PostBind()
	{
		// Phase E5 — symmetric to Bind's sibling-RenderBind iteration:
		// invoke RenderUnbind on every sibling Component of the owning
		// GameObject so they can release SRVs / unbind the state they
		// installed in RenderBind.
		if (GameObject* pOwner = GetGameObjectOwner())
		{
			for (const auto& pSibling : pOwner->GetComponentList())
			{
				if (pSibling.get() != this)
					pSibling->RenderUnbind();
			}
		}

		if (m_pVertexShader) m_pVertexShader->PostBind();
		if (m_pPixelShader)  m_pPixelShader->PostBind();
		if (m_pMaterial)     m_pMaterial->PostBind();
		if (m_pAnimation)    m_pAnimation->PostBind();
		for (const auto& b : m_OtherBindables)
		{
			if (b->GetObjectType() == OBJECT_TYPE::BIND)
				b->PostBind();
		}
	}

	void MeshRendererComponent::PostBindExceptShader()
	{
		for (const auto& b : m_OtherBindables)
		{
			switch (b->GetBindableType())
			{
			case BINDABLE_TYPE::VERTEX_BUFFER:
			case BINDABLE_TYPE::INDEX_BUFFER:
			case BINDABLE_TYPE::INPUTLAYOUT:
			case BINDABLE_TYPE::TOPOLOGY:
				b->PostBind();
				break;
			default:
				break;
			}
		}
	}

	void MeshRendererComponent::DrawShadow()
	{
		BindExceptShader();
		// Shadow pass doesn't sample material textures, but pass the
		// resolver anyway for consistency — Material::Bind also pushes
		// per-material cbuffer state that some shadow shaders may read.
		if (m_pMesh) m_pMesh->Draw(MakeMaterialResolver());
		// Animation final-buffer cleanup, if present, mirrors Drawable's path.
		// Skipping for E2 minimal — full parity will be checked when
		// MeshRenderer is wired into the render pipeline in E4.
	}

	void MeshRendererComponent::PreDraw(float /*fDeltaTime*/)
	{
		// Phase E4 — self-register with RenderManager every frame so the
		// owning GameObject's mesh renders. Mirrors Drawable::PreDraw's
		// AddDrawable.
		//
		// View-frustum culling lands here as a flag rather than as a skipped
		// registration: the bucket this pushes into is also what
		// RenderShadow walks, and a caster that is off-screen (or behind the
		// camera) still throws its shadow into view. So the colour passes
		// read the flag, and the shadow pass ignores it.
		// 이 프레임 동안 쓸 Transform 을 한 번만 잠가 풀어 둔다.
		const std::shared_ptr<Transform> pTransform = ResolveTransform();
		m_pFrameTransform = pTransform.get();

		m_bInFrustum = ComputeInFrustum();

		auto pMR = std::dynamic_pointer_cast<MeshRendererComponent>(shared_from_this());
		if (pMR) RenderManager::GetInst()->AddMeshRenderer(pMR);
	}

	std::shared_ptr<Transform> MeshRendererComponent::ResolveTransform() const
	{
		std::shared_ptr<Transform> pTransform = m_pInstTransform.lock();
		if (pTransform)
		{
			return pTransform;
		}

		// Gone (component removed, owner rebuilt) or never looked up yet.
		if (GameObject* pOwner = GetGameObjectOwner())
		{
			pTransform = pOwner->GetComponent<Transform>();
			m_pInstTransform = pTransform;
		}

		return pTransform;
	}

	bool MeshRendererComponent::ComputeInFrustum() const
	{
		RenderManager* pRM = RenderManager::GetInst();

		if (!pRM->IsFrustumCull() || !m_pMesh)
		{
			return true;
		}

		// A mesh whose bounding sphere was never computed (radius 0) is one
		// we know nothing about — draw it rather than risk hiding it.
		const Vector4& vSphere = m_pMesh->GetBoundingSphereInfo();
		if (vSphere.w <= 0.f)
		{
			return true;
		}

		Transform* pTransform = m_pFrameTransform;
		if (!pTransform)
		{
			return true;
		}

		// UI-space transforms carry pixel coordinates and have no world
		// frustum to be tested against.
		if (pTransform->GetCameraType() != CAMERA_TYPE::NORMAL)
		{
			return true;
		}

		const Vector3 vCenter = pTransform->GetTransformMatrix().TransformCoord(
			Vector3(vSphere.x, vSphere.y, vSphere.z));

		// Non-uniform scale (the game's water strips are stretched along x)
		// grows the sphere by the largest axis. Conservative on purpose.
		//
		// Written out rather than via std::fabs: in a debug build that is a
		// real call per component and it measured 0.45% of the frame.
		const Vector3& vScale = pTransform->GetScale();
		float fScale = vScale.x < 0.f ? -vScale.x : vScale.x;
		const float fY = vScale.y < 0.f ? -vScale.y : vScale.y;
		const float fZ = vScale.z < 0.f ? -vScale.z : vScale.z;
		if (fY > fScale) fScale = fY;
		if (fZ > fScale) fScale = fZ;

		return pRM->IsSphereVisible(vCenter, vSphere.w * fScale);
	}

	void MeshRendererComponent::EnsureDrawMatrices() const
	{
		if (m_pFrameTransform)
		{
			m_pFrameTransform->EnsureCameraMatrices();
		}
	}

	std::shared_ptr<Component> MeshRendererComponent::Clone()
	{
		return std::make_shared<MeshRendererComponent>(*this);
	}
}
