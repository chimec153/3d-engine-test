#pragma once
#include "../Core/Ref.h"

namespace Engine
{
    class ENGINE_DLL JointSocket :
        public CRef
    {
    public:
        JointSocket();
        virtual ~JointSocket() override = default;

    private:
        int m_iParentIndex;
        Vector3 m_vScale;
        Vector3 m_vPosition;
        Vector3 m_vRotation;
        Matrix m_matJoint;
        // Phase E5 — Transform target. Lifetime is the responsibility of
        // the owning entity (typically a GameObject) which keeps the
        // Transform Component alive.
        std::shared_ptr<class Transform> m_pTargetTransform;


    public:
        void SetParentIndex(int iIndex);
        void UpdateJointMatrix();
        int GetParentIndex()    const;
        const Matrix& GetJoint()    const;
        // 관절 행렬(행벡터, 그 관절의 지금 변환)에 소켓의 크기·회전·위치를 건 행렬. GPU 되읽기·각도 풀기 없이 CPU 자세(Animation::EvaluatePose)에 붙일 때.
        Matrix GetSocketMatrix(const Matrix& matJoint) const;
        void SetTransformTarget(std::shared_ptr<class Transform> pTransform);
        void SetScale(const Vector3& vScale);
        void SetScale(float x, float y, float z);
        void SetPosition(const Vector3& vPos);
        void SetRotation(const Vector3& vQuter);
        void AddRX(float x);
        void AddRY(float y);
        void AddRZ(float z);
        void Update(std::shared_ptr<class StructuredBuffer> pBuffer, const Matrix& matParent);
        const Vector3& GetScale()  const;
        const Vector3& GetPosition()    const;
        const Vector3& GetRotation()   const;

    public:
        virtual void Save(FILE* pFile) override;
        virtual void Load(FILE* pFile) override;
    };

}