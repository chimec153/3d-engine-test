#pragma once
#include "Component.h"
#include "../Types.h"

namespace Engine
{
	// Phase E2 — MeshRendererComponent extracts Drawable's rendering
	// responsibility into a Component. A GameObject with this Component
	// (plus a TransformComponent for placement) is a renderable entity
	// without inheriting from Drawable.
	//
	// E2 scope: data + Bind/Draw/PostBind API that mirrors Drawable's
	// existing render orchestration. Render-pipeline integration (RenderManager
	// registration, sort-by-state, instancing) lands in E4 when game-class
	// migrations actually create GameObjects with MeshRenderers.
	class ENGINE_DLL MeshRendererComponent : public Component
	{
	public:
		MeshRendererComponent();
		MeshRendererComponent(const MeshRendererComponent& other);
		virtual ~MeshRendererComponent() override = default;

	private:
		// The owner's Transform, resolved once and remembered.
		std::shared_ptr<class Transform> ResolveTransform() const;
		// World-space bounding sphere against the frame's camera frustum.
		bool ComputeInFrustum() const;

		// Same resolution order as GetEffectiveMaterial, without the two
		// shared_ptr copies. GetInstData runs once per instance per frame
		// and those copies measured 3.2% of the frame in the profiler
		// (GetOverrideMaterial's return plus GetEffectiveMaterial's).
		//
		// The mesh's own slot material is the one branch that hands back a
		// temporary, so that branch parks it in pKeepAlive for the caller.
		const class Material* EffectiveMaterialRaw(
			int iContainerIdx, int iSubIdx,
			std::shared_ptr<class Material>& pKeepAlive) const;

		std::shared_ptr<class Mesh>                  m_pMesh;
		std::shared_ptr<class VertexShader>          m_pVertexShader;
		std::shared_ptr<class PixelShader>           m_pPixelShader;
		std::shared_ptr<class Material>              m_pMaterial;
		std::vector<std::shared_ptr<class Texture>>  m_vecTexture;
		std::shared_ptr<class Animation>             m_pAnimation;

		// The owner's Transform, remembered. GetComponent<T> is a linear
		// search with a dynamic_pointer_cast per component and both
		// GetInstData and the frustum test need the Transform once per
		// frame, which is exactly the case GetComponent's own comment says
		// to cache.
		mutable std::weak_ptr<class Transform>       m_pInstTransform;

		// 이 프레임의 Transform. PreDraw 가 한 번 잠가 풀어 여기 적어두고
		// 프레임 내내 이것을 쓴다 — 잠그기(weak_ptr::lock)와 그때마다의
		// shared_ptr 소멸이 프레임의 1.5% 였다 (프로파일).
		//
		// 프레임 동안 살아 있음이 보장되는 까닭: 오브젝트가 사라지는 것은
		// Layer 의 단계 순회가 비활성 항목을 지울 때뿐이고, PreDraw 뒤에는
		// Draw 밖에 남지 않는다. 프레임이 끝나면 다시 PreDraw 가 채운다.
		mutable class Transform*                     m_pFrameTransform = nullptr;

		// Was this renderer inside the camera frustum when PreDraw ran?
		// Starts true: not knowing must never hide geometry.
		bool                                         m_bInFrustum = true;

		// Per-(container, sub) material overrides. Indexed as
		// m_OverrideMaterials[containerIdx][subIdx]; a nullptr cell (or out of
		// bounds) falls through to the mesh's own slot material. m_pMaterial
		// above is the legacy "single material applies to every slot"
		// override and stays as the lowest-priority override layer for
		// backwards compatibility.
		std::vector<std::vector<std::shared_ptr<class Material>>> m_OverrideMaterials;

		// Other Bindables a render needs (InputLayout, Topology,
		// RasterizerState, DepthStencilState, etc.). Separate list — direct
		// fields above are the "common" ones with named slots.
		std::list<std::shared_ptr<class Bindable>>   m_OtherBindables;

		RENDER_LAYER m_eRenderLayer;
		size_t       m_iInstanceKey;

		// Unreal-style CustomDepth opt-in. When true, RenderManager's
		// RenderCustomDepth() pass redraws this mesh to a depth-only target
		// so a downstream composite can detect occluded pixels (player visible
		// through voxel walls, outline targets, etc.).
		bool         m_bRenderCustomDepth = false;

		// UE CustomStencil 패턴: 1..255 사이의 값을 부여하면 RenderCustomDepth
		// 패스가 OMSetDepthStencilState의 StencilRef로 사용 → D24S8 타겟의
		// stencil 채널에 REPLACE 기록. 외곽선 PS가 stencil 값별로 색을 분기
		// (예: 1=적군 빨강, 2=상호작용 노랑). 0이면 외곽선 패스 무참여.
		// 이 값을 1 이상으로 지정하면 m_bRenderCustomDepth 도 자동으로 켜짐.
		uint8_t      m_iCustomStencil = 0;

	public:
		// Direct accessors / mutators (mirror Drawable's existing API).
		void SetMesh(const std::shared_ptr<class Mesh>& p);
		const std::shared_ptr<class Mesh>& GetMesh() const;

		void SetVertexShader(const std::shared_ptr<class VertexShader>& p);
		const std::shared_ptr<class VertexShader>& GetVertexShader() const;

		void SetPixelShader(const std::shared_ptr<class PixelShader>& p);
		const std::shared_ptr<class PixelShader>& GetPixelShader() const;

		void SetMaterial(const std::shared_ptr<class Material>& p);
		const std::shared_ptr<class Material>& GetMaterial() const;

		// Wires the four bindables every solid-colour renderer needs:
		// STANDARD_VS, the given pixel shader, STANDARD_INPUT_LAYOUT and
		// STANDARD_TOPOLOGY. Placeholder / debug-body geometry sets exactly
		// these and nothing else, so they belong in one call - the same
		// reason MeshPresets exists for the mesh side.
		void SetStandardPipeline(const std::string& strPixelShaderTag = STANDARD_SOLID_PS);

		// Blanket material + slot-0 override in one call. The draw path
		// resolves through GetEffectiveMaterial, so a caller that sets only
		// one of the two gets a half-applied material - and every call site
		// wanted both.
		void SetMaterialWithOverride(const std::shared_ptr<class Material>& p);

		// Per-slot override API. (containerIdx, subIdx) addresses the same
		// slot model as Mesh's vecMaterial. SetOverrideMaterial(... nullptr)
		// clears the override and falls back to the mesh's slot material.
		void SetOverrideMaterial(int iContainerIdx, int iSubIdx, const std::shared_ptr<class Material>& p);
		std::shared_ptr<class Material> GetOverrideMaterial(int iContainerIdx, int iSubIdx) const;
		// Resolve final material for a slot: override → m_pMaterial (legacy
		// blanket override) → mesh slot material. Mirrors the resolver
		// callback passed to Mesh::Draw.
		std::shared_ptr<class Material> GetEffectiveMaterial(int iContainerIdx, int iSubIdx) const;
		// Build a MaterialResolver bound to this MeshRenderer's overrides.
		// Returns nullptr if no overrides are active so callers can skip
		// the per-draw indirection in the common case.
		std::function<std::shared_ptr<class Material>(int, int)> MakeMaterialResolver() const;

		void AddTexture(const std::shared_ptr<class Texture>& p);
		const std::vector<std::shared_ptr<class Texture>>& GetTextures() const;

		void SetAnimation(const std::shared_ptr<class Animation>& p);
		const std::shared_ptr<class Animation>& GetAnimation() const;

		// Generic Bindable child (IL, Topology, RS, DSS, ConstantBuffer, ...).
		// Routed by BINDABLE_TYPE: known kinds populate the named fields,
		// others land in m_OtherBindables.
		void AddBindable(const std::shared_ptr<class Bindable>& p);
		std::shared_ptr<class Bindable> FindBindable(BINDABLE_TYPE eType) const;
		const std::list<std::shared_ptr<class Bindable>>& GetOtherBindables() const;

		void SetRenderLayer(RENDER_LAYER eLayer);
		RENDER_LAYER GetRenderLayer() const;

		void EnableCustomDepth(bool b) { m_bRenderCustomDepth = b; }
		bool IsCustomDepthEnabled() const { return m_bRenderCustomDepth; }

		// 1..255: 외곽선 패스 참여 + 스텐실 값으로 색 분기. 0: 미참여.
		// 1 이상 값을 주면 자동으로 CustomDepth 도 enable.
		void SetCustomStencil(uint8_t iVal)
		{
			m_iCustomStencil = iVal;
			if (iVal > 0) m_bRenderCustomDepth = true;
		}
		uint8_t GetCustomStencil() const { return m_iCustomStencil; }

		size_t GetInstanceKey() const;
		void   UpdateInstanceKey();

		// Phase E5 — per-instance data writer used by RenderManager's
		// MeshRenderer instancing path. Writes the host GameObject's
		// TRANSFORMBUFFER (matWorld / matWorldView / matWorldViewProject
		// = 192 bytes) followed by material data (diffuse / specular /
		// roughness / fraction = 44 bytes). Layout mirrors the legacy
		// Drawable::GetInstData so the same "_Inst" input-layout convention
		// continues to work.
		//
		// virtual so a game-side subclass (e.g. Client::EnemyMeshRenderer)
		// can append extra per-instance attributes (hit-flash colour,
		// dissolve time) after the base 236-byte block. RenderManager's
		// colour + shadow instancing paths both call this through the base
		// pointer, so the override is picked up in both.
		virtual void GetInstData(char* pData, int iSize) const;

	public:
		// Render orchestration (mirrors Drawable's Bind / DrawShadow / etc.).
		// Call sites: RenderManager render passes (post-E4 integration).
		void Bind();
		void BindExceptShader();
		void PostBind();
		void PostBindExceptShader();
		void DrawShadow();

	public:
		// Inside the camera frustum as of this frame's PreDraw. The colour
		// passes skip renderers that are not; the shadow pass ignores this
		// because off-screen geometry still casts into view.
		bool IsInFrustum() const { return m_bInFrustum; }

		// 그리기 직전에 카메라 상대 행렬을 채운다. 인스턴스 그리기는
		// Transform::Bind 를 거치지 않으므로(인스턴스 버퍼로 바로 넣는다)
		// 그쪽에서 이것을 불러야 한다 — 그림자 인스턴스 경로는 부르지
		// 않는다. 그것이 화면 밖 오브젝트가 카메라 행렬을 치르지 않는
		// 이유다 (Transform::EnsureCameraMatrices).
		void EnsureDrawMatrices() const;

		virtual void PreDraw(float fDeltaTime) override;
		virtual std::shared_ptr<Component> Clone() override;
	};
}
