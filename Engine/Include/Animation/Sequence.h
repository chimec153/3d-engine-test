#pragma once

#include "../Core/Ref.h"
#include "../Bindable/FbxLoader.h"
#include "../Shader/StructuredBuffer.h"

namespace Engine
{
    template <typename T>
    class ConstantBuffer;
    template <typename T>
    class ConstantBuffer;

    // 이동·회전(x, y, z, w - 길이가 1 이 아니어도 된다)·크기를 행 벡터 행렬로 - FbxAMatrix::SetTQS 와 같은 값이다(ElanciaSeamless/Tests/BoneMatrixTest).
    // 뼈마다 프레임마다 부르는데 SDK 것은 수십 배 느리다.
    inline void BoneMatrix(const double (&adT)[3], const double (&adQ)[4], const double (&adS)[3], float (&afOut)[4][4])
    {
        const double n = 1.0 / std::sqrt(adQ[0] * adQ[0] + adQ[1] * adQ[1] + adQ[2] * adQ[2] + adQ[3] * adQ[3]);
        const double x = adQ[0] * n, y = adQ[1] * n, z = adQ[2] * n, w = adQ[3] * n;
        const double aadR[3][3] = { { 1.0 - 2.0 * (y * y + z * z), 2.0 * (x * y + z * w), 2.0 * (x * z - y * w) },
                                    { 2.0 * (x * y - z * w), 1.0 - 2.0 * (x * x + z * z), 2.0 * (y * z + x * w) },
                                    { 2.0 * (x * z + y * w), 2.0 * (y * z - x * w), 1.0 - 2.0 * (x * x + y * y) } };

        for (int r = 0; r < 3; ++r)
        {
            for (int c = 0; c < 3; ++c)
            {
                afOut[r][c] = static_cast<float>(aadR[r][c] * adS[r]);
            }

            afOut[r][3] = 0.f;
            afOut[3][r] = static_cast<float>(adT[r]);
        }

        afOut[3][3] = 1.f;
    }

    class ENGINE_DLL Sequence :
        public CRef
    {
    public:
        typedef struct _tagSequenceInfo
        {
            std::vector<JOINT>   vecJoint;

            _tagSequenceInfo()
            {
            }

            _tagSequenceInfo(const _tagSequenceInfo& info)  :
                vecJoint(info.vecJoint)
            {
            }
        }SEQUENCEINFO, * PSEQUENCEINFO;

    public:
        Sequence();
        Sequence(const Sequence& seq);
        virtual ~Sequence() override;

    private:
        class std::shared_ptr<class ConstantBuffer<BONECBUFFER>>    m_pBoneConstantBuffer;
        std::vector<PSEQUENCEINFO>    m_vecInfo;
        bool m_bRootMotion;
        std::shared_ptr<class StructuredBuffer> m_pBuffer;
        int m_iMaxFrame;
        float               fTime;
        float               fMaxTime;
        BONEINFO m_tCBuffer;
        bool m_bLoop;
        std::string m_strNextSequence;
        std::vector<float> m_vecBlendPalette;

    public:
        bool SetSequance(const std::vector<FbxLoader::FBXBONEKEYFRAME>& vecPose);
        void AddSequenceInfo(PSEQUENCEINFO);
        void UseRootMotion();
        float GetMaxTime()  const;
        int GetMaxFrame()   const;
        // Upper bound for SetMaxFrame: min non-empty vecFrame.size() across
        // all joints/containers — i.e. how many frames of CPU data exist.
        // Returns 0 if the sequence has no joints loaded yet.
        int GetFrameDataLimit() const;
        // Editor-side setter. Clamped to [1, GetFrameDataLimit()]; fMaxTime
        // scales proportionally so playback rate (frames/sec) stays constant.
        // Rebuilds the GPU StructuredBuffer with the new stride; CPU vecFrame
        // data is preserved so the value can be raised again later.
        void SetMaxFrame(int iMaxFrame);
        PSEQUENCEINFO GetSequenceInfo(int iIndex = 0) const;
        bool IsRootMotion() const;
        int GetFrame()  const;
        void SetFramePosition(int iBone, int iFrame, const Vector3& vPos);
        void SetFrameRotation(int iBone, int iFrame, const Vector4& vQuternion);
        void SetFrameScale(int iBone, int iFrame, const Vector3& vScale);
        void CreateSequenceBuffer();
        void Loop();
        bool IsLoop()   const;
        void SetNextSequence(const std::string& strSeq);
        const std::string& GetNextSequence()    const;
        const std::vector<float>& GetBlendPalette() const;
        void SetBlendFactor(int iJoint, float fBlendFactor);
        const BONEINFO& GetBoneInfo()   const;
        // CPU 에서 fTime 초의 관절 전역 행렬(행벡터 S·R·T, 키와 같은 자리). 길이 = GetMaxTime(), 프레임 = fTime / 길이 x 프레임 수.
        // 반복이면 마지막 프레임 다음이 처음, 아니면 끝에서 멈춘다. 위치·크기는 곧게, 회전은 slerp. 공유 상태(GPU 상수)를 건드리지 않아
        // 여러 몸이 같은 Sequence 를 동시에 써도 된다. 키가 없는 관절은 단위 행렬.
        void SampleGlobal(float fTime, std::vector<Matrix>& vecOut) const;

    public:
        void Update(float fDeltaTime, int iSlot = 31, int iIndex = 0);
        void ResetResource();

    public:
        virtual void Save(FILE* pFile) override;
        virtual void Load(FILE* pFile) override;

    public:
        std::shared_ptr<Sequence> Clone();
    };

}