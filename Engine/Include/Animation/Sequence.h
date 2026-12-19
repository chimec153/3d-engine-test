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
    template <typename T>
    class std::shared_ptr;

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