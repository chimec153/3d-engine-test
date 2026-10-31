#pragma once

#include "../Types.h"
#include "../Component/Component.h"

namespace Engine
{
    template <typename T>
    class ConstantBuffer;

    // Phase E7 — forward decl. Drawable.h used to include Camera.h
    // transitively; with that include path retired, Transform.h declares
    // Camera up front so consumers don't need to know to bring it in.
    class Camera;

    // Phase B.3 — Transform migrated from Bindable to Component. Transform
    // owns a constant buffer it uploads/binds, but it is fundamentally a
    // CPU scene-graph node (position/rotation/scale + parent/child links),
    // so it belongs on the Component side. Drawable now binds the
    // transform CB explicitly during its render path instead of relying on
    // child-list iteration finding a Bindable Transform.
    class ENGINE_DLL Transform :
        public Component
    {
        friend class Drawable;

    public:
        Transform();
        Transform(const Transform& buffer);
    public:
        virtual ~Transform() noexcept override = default;

    private:
        std::shared_ptr<ConstantBuffer<_tagTransformBuffer>> m_pConstantBuffer;

        Transform* m_pParentTrasnform;
        std::list<Transform*> m_ChildTransformList;
        _tagTransformBuffer m_tBuffer;
        std::shared_ptr<class StructuredBuffer> m_pJointSequenceBuffer;
        CAMERA_TYPE m_eCameraType;

    public:
        void SetParentTransform(Transform* pParent);
        void AddChildTransform(Transform* pChild);
        // When false, this child keeps its own world orientation instead of
        // adding the parent's rotation. Position still orbits the parent
        // (relative offset is rotated by parent rotation). Default true.
        void SetInheritParentRotation(bool bInherit);
        bool IsInheritParentRotation() const;
        const std::shared_ptr<class ConstantBuffer<_tagTransformBuffer>>& GetConstantBuffer()    const;
        const _tagTransformBuffer& GetBuffer()  const;
        // 카메라 상대 행렬(matView / matProj / matWorldView /
        // matWorldViewProject)을 지금 필요한 만큼만 채운다.
        //
        // PostUpdate 에서 미리 채우지 않는 이유: 그 값을 읽는 것은 색을
        // 칠하는 패스뿐인데(그림자 VS 는 matLightWVP 만 쓴다 —
        // Shadow.hlsl 의 VSInstShadow), PostUpdate 는 씬의 모든 트랜스폼을
        // 돈다. 카메라가 한 칸 움직이면 2,400 개의 WVP 를 다시 곱하고 그
        // 중 화면에 그려지는 것은 400 개 남짓이었다 (프로파일 3.4%).
        //
        // 부르는 곳은 둘이다: Bind() — 상수버퍼로 올리는 모든 경로가 여기를
        // 지난다 — 와 인스턴스 그리기(TryRenderInstancedBucket). 그리지
        // 않는 오브젝트는 이 계산을 아예 치르지 않는다.
        void EnsureCameraMatrices();

        void SetCameraType(CAMERA_TYPE eType);
        CAMERA_TYPE GetCameraType() const;

    private:
        Vector3 m_vPosition;
        Vector3 m_vVelocity;
        Vector3 m_vRotation;
        Vector3 m_vRotationVelocity;
        Vector3 m_vScale;
        Vector3 m_vScaleVelocity;
        Vector3 m_vRelativePosition;
        Vector3 m_vRelativeRotation;
        Vector3 m_vRelativeScale;
        Matrix m_matTransform;
        Matrix m_matRotation;
        Matrix m_matRotationTranslation;
        Matrix m_matWV;
        Matrix m_matParent;
        Vector3 m_vAxis[static_cast<int>(AXIS_TYPE::END)];
        bool m_bUpdateRotation;
        bool m_bUpdatePosition;
        bool m_bUpdateScale;
        bool m_bInheritParentRotation;
        // World matrix inputs changed (scale, joint, rotation-translation
        // override). PostUpdate rebuilds m_matTransform only then - static
        // objects such as terrain chunks or water strips never move, and
        // there are thousands of them on a large map.
        bool m_bUpdateWorld;
        // 카메라 상대 행렬이 다시 필요한가. 월드가 바뀌면 세워지고,
        // EnsureCameraMatrices 가 실제로 채울 때 내려간다.
        bool m_bCameraMatDirty = true;
        // The camera-relative and light-relative matrices depend on the
        // camera / light as well as on this transform, so remember the
        // view-projection each was last built with. A still camera over a
        // still object means there is nothing to multiply.
        Matrix m_matLastCameraVP;
        Matrix m_matLastLightVP;
        bool   m_bCameraVPValid;
        bool   m_bLightVPValid;

    public:
        void SetX(float x);
        void SetY(float y);
        void SetZ(float z);
        void AddX(float x);
        void AddY(float y);
        void AddZ(float z);
        float GetX() const;
        float GetY() const;
        float GetZ() const;
        void  SetDX(float x);
        void  SetDY(float y);
        void  SetDZ(float z);
        void  AddDX(float x);
        void  AddDY(float y);
        void  AddDZ(float z);
        float GetDX() const;
        float GetDY() const;
        float GetDZ() const;
        void  SetRX(float x);
        void  SetRY(float y);
        void  SetRZ(float z);
        void  AddRX(float x);
        void  AddRY(float y);
        void  AddRZ(float z);
        float GetRX() const;
        float GetRY() const;
        float GetRZ() const;
        void  SetDRX(float x);
        void  SetDRY(float y);
        void  SetDRZ(float z);
        void  AddDRX(float x);
        void  AddDRY(float y);
        void  AddDRZ(float z);
        float GetDRX() const;
        float GetDRY() const;
        float GetDRZ() const;
        float GetRelativeRY()   const;
        void SetRandomPosAndRotation();
        const Vector3& GetAxis(AXIS_TYPE type)    const;
        const Vector3& GetPosition()  const;
        void SetPosition(const Vector3& pos);
        void SetPosition(float x, float y, float z);
        void AddPosition(const Vector3& pos);
        void SetRelativePosition(const Vector3& pos);
        void SetRelativePosition(float x, float y, float z);
        void SetRelativeScale(float x, float y, float z);
        void SetRelativeRotation(float x, float y, float z);
        void SetRelativeRotation(const Vector3& vRotation);
        void AddRelativeRX(float fX);
        void AddRelativeRY(float fY);
        void AddRelativeRZ(float fZ);
        const Matrix& GetTransformMatrix()  const;
        void SetScale(const Vector3& scale);
        void SetScale(float x, float y, float z);
        void SetRotation(const Vector3& rot);
        void SetRotation(float x, float y, float z);
        const Vector3& GetRotation()    const;
        const Vector3& GetScale()   const;
        const Vector3& GetVelocity()   const;
        const Matrix& GetRotationMatrix()  const;
        const Matrix& GetRotationTranslationMatrix()  const;
        const Matrix& GetWV()  const;
        void SetVelocity(const Vector3& vVelocity);
        void SetAxis(AXIS_TYPE eType, const Vector3& vAxisZ, const Vector3& vUp = {0.f, 1.f, 0.f});
        void SetParentMatrix(const Matrix& matParent, int iJointIndex, std::shared_ptr<class StructuredBuffer> pBuffer);
        void SetRotationTranslationMatrix(const Matrix& mat);
        void UpdateCameraRelateMatrix(std::shared_ptr<Camera> pCamera);

    public:
        virtual void Update(float fDeltaTime) override;
        virtual void PostUpdate(float fDeltaTime) override;
        virtual std::shared_ptr<Component> Clone() override;

        // Bind/PostBind are NOT virtual overrides anymore (Component has
        // no Bind/PostBind interface). They're regular methods invoked
        // directly by Drawable's render path.
        void Bind();
        void PostBind();

    public:
        virtual void Save(FILE* pFile) override;
        virtual void Load(FILE* pFile) override;

    public:
        void UpdateRelativePosition();
        void UpdatePosition();
        void UpdateRelativeRotation();
        void UpdateRotation();
        void UpdateRelativeScale();
        void UpdateScale();
        void Reset();
    };

}