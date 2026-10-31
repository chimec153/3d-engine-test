#pragma once
#include "Bindable.h"
#include "Texture.h"
#include "Material.h"

namespace Engine
{
    ENGINE_DLL typedef struct _tagIndexBuffer
    {
        class CPtr<ID3D11Buffer> pBuffer;
        int iCount;
        DXGI_FORMAT eFormat;
#ifdef _DEBUG
        int iOffset;
#endif

        _tagIndexBuffer(const CPtr<ID3D11Buffer>& pBuffer, int iCount, DXGI_FORMAT eFormat) :
            pBuffer(pBuffer)
            , iCount(iCount)
            , eFormat(eFormat)
#ifdef _DEBUG
            , iOffset(0)
#endif
        {
        }
    }INDEXBUFFER, * PINDEXBUFFER;

    ENGINE_DLL typedef struct _tagMeshContainer
    {
        CPtr<ID3D11Buffer> m_pVertexBuffer;
        std::vector<INDEXBUFFER> m_vecIndexBuffer;
        int m_iSize;
        int m_iCount;
        // Textures previously lived here (per-container) but now belong to
        // each Material in `vecMaterial`. Material::Bind handles slot
        // binding (+ null-SRV wipe for empty slots). MeshContainer just
        // owns geometry and material references.
        std::vector<std::shared_ptr<Material>> vecMaterial;
        // CPU-side mirrors of the GPU vertex/index buffers — populated by
        // CreateMesh so Mesh::Save can serialize back to .mesh without a
        // staging-buffer readback. Raw bytes for vertices (size = m_iSize
        // * m_iCount); per-sub uint32 indices matching the .mesh format.
        std::vector<char> m_vecCPUVertex;
        std::vector<std::vector<unsigned int>> m_vecCPUIndex;
#ifdef _DEBUG
        bool bEnable;
#endif
        _tagMeshContainer() :
            m_iSize(0)
            , m_iCount(0)
#ifdef _DEBUG
            , bEnable(true)
#endif
        {
        }
    }MESHCONTAINER, * PMESHCONTAINER;
    class ENGINE_DLL Mesh :
        public Bindable
    {
    public:
        Mesh(int iCount);
        template <typename T, typename P>
        Mesh(const std::vector<T>& vecVertex, const std::vector<P>& vecIndex, D3D11_USAGE eUsage = D3D11_USAGE_IMMUTABLE) :
            Bindable()
        {
            SetBindableType(BINDABLE_TYPE::MESH);

            CreateMesh(vecVertex, vecIndex, eUsage);
        }
        template <typename T, typename P>
        Mesh(const std::vector<T>& vecVertex, const std::vector<std::vector<P>>& vecIndex, D3D11_USAGE eUsage = D3D11_USAGE_IMMUTABLE) :
            Bindable()
        {
            SetBindableType(BINDABLE_TYPE::MESH);

            CreateMesh(vecVertex, vecIndex, eUsage);
        }
        template <typename T, typename P>
        Mesh(const std::vector<std::vector<T>>& vecVertex, const std::vector<std::vector<std::vector<P>>>& vecIndex, D3D11_USAGE eUsage = D3D11_USAGE_IMMUTABLE) :
            Bindable()
        {
            SetBindableType(BINDABLE_TYPE::MESH);

            CreateMesh(vecVertex, vecIndex, eUsage);
        }
        Mesh(const char* pFileName, const std::string& strPathKey = MESH_PATH) :
            Bindable()
        {
            SetBindableType(BINDABLE_TYPE::MESH);

            LoadFromPath(pFileName, strPathKey);
        }
        Mesh(const Mesh& mesh);
        virtual ~Mesh() override = default;

    private:
        std::vector<MESHCONTAINER>  m_vecMeshContainer;
        Vector4 m_vBoundingSphereInfo;
        

    public:
        const Vector4& GetBoundingSphereInfo()  const;
        int GetMeshCount()  const;
        int GetMeshSubCount(int iIndex)   const;
#ifdef _DEBUG
        bool IsMeshEnabled(int iIndex)    const;
        void ToggleMesh(int iIndex);
        void SetMeshSubOffset(int iIndex, int iSubIndex, int iOffset);
        int GetMeshSubOffset(int iIndex, int iSubIndex) const;
#endif
        void SetVertexCount(int iIndex, int iCount);

    public:
        // Textures now belong to Material; pick the right Material via
        // GetMaterial(container, sub) and call Material::Set/GetTexture
        // directly. The previous Mesh-level texture API (SetTextures,
        // SetTexture, GetTexture, GetTextureCount) is gone.
        void AddMaterial(int iIndex, const std::shared_ptr<Material>& pMaterial);
        std::shared_ptr<Material> GetMaterial(int iIndex = 0, int iSubIndex = 0)   const;
        void SetMaterial(int iIndex, int iSubIndex, std::shared_ptr<Material> pMaterial);

        template <typename T, typename P>
        void CreateMesh(const std::vector<std::vector<T>>& vecVertex, const std::vector<std::vector<std::vector<P>>>& vecIndex, D3D11_USAGE eUsage = D3D11_USAGE_IMMUTABLE)
        {
            for (int i = 0; i < vecVertex.size(); ++i)
            {
                CreateMesh(vecVertex[i], vecIndex[i], eUsage);
            }
        }

        template <typename T, typename P>
        void CreateMesh(const std::vector<T>& vecVertex, const std::vector<P>& vecIndex, D3D11_USAGE eUsage = D3D11_USAGE_IMMUTABLE)
        {
            std::vector<std::vector<P>> _vecIndex;

            _vecIndex.push_back(vecIndex);

            CreateMesh(vecVertex, _vecIndex, eUsage);
        }

        template <typename T, typename P>
        void CreateMesh(const std::vector<T>& vecVertex, const std::vector<std::vector<P>>& vecIndex, D3D11_USAGE eUsage = D3D11_USAGE_IMMUTABLE)
        {
            m_vecMeshContainer.emplace_back();

            MESHCONTAINER& container = m_vecMeshContainer.back();

            D3D11_BUFFER_DESC tVertexDesc = {};

            tVertexDesc.ByteWidth = static_cast<unsigned int>(sizeof(T) * vecVertex.size());
            tVertexDesc.Usage = eUsage;
            tVertexDesc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
            tVertexDesc.StructureByteStride = sizeof(T);

            switch (eUsage)
            {
            case D3D11_USAGE_DYNAMIC:
                tVertexDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
                break;
            case D3D11_USAGE_STAGING:
                tVertexDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                break;
            }

            D3D11_SUBRESOURCE_DATA tVertexData = {};

            tVertexData.pSysMem = &vecVertex[0];

            if (FAILED(Graphics::GetInst()->GetDevice()->CreateBuffer(&tVertexDesc, &tVertexData, &container.m_pVertexBuffer)))
            {
                m_vecMeshContainer.pop_back();
                assert(false);
                return;
            }

            for (int i = 0; i < static_cast<int>(vecIndex.size()); ++i)
            {
                CPtr<ID3D11Buffer> pIndexBuffer = nullptr;

                if (vecIndex[i].size())
                {
                    D3D11_BUFFER_DESC tIndexDesc = {};

                    tIndexDesc.ByteWidth = static_cast<unsigned int>(4 * vecIndex[i].size());
                    tIndexDesc.BindFlags = D3D11_BIND_INDEX_BUFFER;
                    tIndexDesc.StructureByteStride = 4;
                    tIndexDesc.Usage = eUsage;

                    switch (eUsage)
                    {
                    case D3D11_USAGE_DYNAMIC:
                        tIndexDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
                        break;
                    case D3D11_USAGE_STAGING:
                        tIndexDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                        break;
                    }

                    D3D11_SUBRESOURCE_DATA tIndexData = {};

                    tIndexData.pSysMem = &vecIndex[i][0];

                    if (FAILED(Graphics::GetInst()->GetDevice()->CreateBuffer(&tIndexDesc, &tIndexData, &pIndexBuffer)))
                    {
                        m_vecMeshContainer.pop_back();
                        assert(false);
                        return;
                    }

                    container.m_vecIndexBuffer.emplace_back(pIndexBuffer, static_cast<int>(vecIndex[i].size()), DXGI_FORMAT_R32_UINT);
                }
                else
                {
                    container.m_vecIndexBuffer.emplace_back(pIndexBuffer, static_cast<int>(vecIndex[i].size()), DXGI_FORMAT_UNKNOWN);
                }
            }

            container.m_iCount = static_cast<int>(vecVertex.size());
            container.m_iSize = sizeof(T);

            container.m_vecCPUVertex.resize(sizeof(T) * vecVertex.size());
            if (!vecVertex.empty())
            {
                memcpy(container.m_vecCPUVertex.data(), &vecVertex[0], sizeof(T) * vecVertex.size());
            }
            container.m_vecCPUIndex.resize(vecIndex.size());
            for (size_t i = 0; i < vecIndex.size(); ++i)
            {
                container.m_vecCPUIndex[i].resize(vecIndex[i].size());
                for (size_t j = 0; j < vecIndex[i].size(); ++j)
                {
                    container.m_vecCPUIndex[i][j] = static_cast<unsigned int>(vecIndex[i][j]);
                }
            }

            // Bounding sphere, for view-frustum culling.
            //
            // The file-loading path fits its own (principal-axis) after all
            // containers exist; meshes built from vertices never got one, so
            // everything out of MeshPresets / VoxelMesher / MeshLoader kept a
            // (0,0,0,0) sphere and could not be culled at all.
            //
            // An axis-aligned fit is enough: a slightly larger sphere only
            // makes culling slightly conservative, and it costs one pass over
            // the vertices at load time. Guarded on the vertex type actually
            // carrying a position, because CreateMesh is instantiated with
            // vertex types that have no .pos.
            if constexpr (requires (const T& v) { v.pos.x; })
            {
                if (!vecVertex.empty())
                {
                    Vector3 vLo = vecVertex[0].pos;
                    Vector3 vHi = vecVertex[0].pos;

                    for (const T& vert : vecVertex)
                    {
                        if (vert.pos.x < vLo.x) vLo.x = vert.pos.x;
                        if (vert.pos.y < vLo.y) vLo.y = vert.pos.y;
                        if (vert.pos.z < vLo.z) vLo.z = vert.pos.z;
                        if (vert.pos.x > vHi.x) vHi.x = vert.pos.x;
                        if (vert.pos.y > vHi.y) vHi.y = vert.pos.y;
                        if (vert.pos.z > vHi.z) vHi.z = vert.pos.z;
                    }

                    const Vector3 vCenter((vLo.x + vHi.x) * 0.5f,
                                          (vLo.y + vHi.y) * 0.5f,
                                          (vLo.z + vHi.z) * 0.5f);
                    const Vector3 vHalf(vHi.x - vCenter.x,
                                        vHi.y - vCenter.y,
                                        vHi.z - vCenter.z);
                    const float fRadius = sqrtf(vHalf.x * vHalf.x
                                              + vHalf.y * vHalf.y
                                              + vHalf.z * vHalf.z);

                    m_vBoundingSphereInfo = MergeSphere(
                        m_vBoundingSphereInfo,
                        Vector4(vCenter.x, vCenter.y, vCenter.z, fRadius));
                }
            }
        }

        // Smallest sphere containing both, so a mesh built container by
        // container ends up with one sphere around all of them. A zero
        // radius means "not set yet".
        static Vector4 MergeSphere(const Vector4& a, const Vector4& b)
        {
            if (b.w <= 0.f) return a;
            if (a.w <= 0.f) return b;

            const float dx = b.x - a.x;
            const float dy = b.y - a.y;
            const float dz = b.z - a.z;
            const float fDist = sqrtf(dx * dx + dy * dy + dz * dz);

            if (fDist + b.w <= a.w) return a;   // b is inside a
            if (fDist + a.w <= b.w) return b;   // a is inside b

            const float fRadius = (fDist + a.w + b.w) * 0.5f;
            const float fMove   = (fRadius - a.w) / fDist;

            return Vector4(a.x + dx * fMove,
                           a.y + dy * fMove,
                           a.z + dz * fMove,
                           fRadius);
        }

    public:
        bool SetVertexBuffer(int iIndex, const void* pData, int iSize);
        bool SetIndexBuffer(int iIndex, int iSubIndex, const void* pData, int iSize);
        void UsePaperBurn();

    public:
        // (containerIdx, subIdx) → effective material for this draw. Returning
        // nullptr from the resolver means "use the mesh's own material at this
        // slot" — typical override behaviour. The resolver itself being null
        // means "no overrides at all, use mesh materials throughout".
        using MaterialResolver = std::function<std::shared_ptr<Material>(int, int)>;

        virtual void Bind() override;
        void Draw(const MaterialResolver& resolver = nullptr);
        // Draw only the given MeshContainer's VB/IB. Used by the editor
        // selection-outline mask pass which renders one container at a time.
        // Does not bind textures or materials — caller controls shader state.
        void DrawContainer(int iIndex);
        void DrawInst(int iCount, int iSize, const CPtr<ID3D11Buffer>& pInstBuffer, const MaterialResolver& resolver = nullptr);
        virtual std::shared_ptr<Bindable> Clone() override;

    public:
        virtual void Save(FILE* pFile) override;
        virtual void Load(FILE* pFile) override;

    };

}