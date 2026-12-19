#pragma once
#include "../Component/Component.h"
#include "FbxLoader.h"
#include "../Animation/Notify.h"

namespace Engine
{
    template <typename T>
    class ConstantBuffer;

    class Drawable;

    // Animation::EvaluatePose 의 동작 하나 - 무엇을(strSequence) 몇 초에(fTime) 얼마나(fWeight).
    // 덧붙이는 층이면 strReference 의 첫 프레임과의 차이를 더한다(그 동작이 바탕 자세에서 얼마나 움직였나).
    struct POSECLIP
    {
        std::string strSequence;
        float fTime = 0.f;
        float fWeight = 1.f;
        std::string strReference;
    };

    // Phase E3 — Animation migrated from Bindable to Component. Animation
    // is fundamentally a CPU sequencer that drives a compute-shader skinning
    // pass. Bind/PostBind are NOT virtual overrides anymore (Component has
    // no Bind interface) — they're regular methods invoked by the owning
    // Drawable's render path.
    class ENGINE_DLL Animation :
        public Component
    {
    public:
        typedef struct _tagSequenceInfo
        {
            std::shared_ptr<class Sequence> pSequence;
            float fTime;
            std::list<std::shared_ptr<class Notify>> NotifyList;

            std::shared_ptr<class Notify> FindNotify(const std::string& strNotify)  const
            {
                std::list<std::shared_ptr<Notify>>::const_iterator iter = NotifyList.begin();
                std::list<std::shared_ptr<Notify>>::const_iterator iterEnd = NotifyList.end();

                for (; iter != iterEnd; ++iter)
                {
                    if ((*iter)->GetTag() == strNotify)
                    {
                        return *iter;
                    }
                }

                return std::shared_ptr<class Notify>();
            }

            // Reset every notify on this sequence. Called when the sequence
            // wraps around (loop) or ends so notifies can re-fire next pass.
            void ClearNotifies();

            // Drive each notify with the sequence's current (time, frame).
            // No-op if pSequence is null so misconfigured slots don't crash.
            void UpdateNotifies() const;

            _tagSequenceInfo() :
                pSequence()
                , fTime()
            {
            }
        }SEQUENCEINFO, *PSEQUENCEINFO;
    public:
        Animation();
        Animation(const Animation& animation);
        virtual ~Animation() override;

    private:
        std::unordered_map<std::string, PSEQUENCEINFO> m_mapSequence;
        PSEQUENCEINFO    m_pCurrentSequence;
        std::list<std::shared_ptr<class JointSocket>> m_SocketList;
        class std::shared_ptr<class Skeleton> m_pSkeleton;
        std::shared_ptr<class ComputeShader> m_pComputeShader;
        std::shared_ptr<class ComputeShader> m_pPostProcessShader;
        std::shared_ptr<class StructuredBuffer> m_pMidBuffer;
        std::shared_ptr<class StructuredBuffer> m_pFinalBuffer;
        std::shared_ptr<class StructuredBuffer> m_pPoseBuffer;
        std::vector<IKINFO>  m_vecIKInfo;
        std::shared_ptr<class ConstantBuffer<IKCBUFFER>> m_pIKCBuffer;
        // Phase E5 — Animation::m_pOwner (Drawable*) removed. Animation
        // is a Component now and reaches its host Transform via the
        // Component-side GetGameObjectOwner() in Update(). Drawable
        // hosts no longer exist live.
        float   m_fRate;
        PSEQUENCEINFO m_pAdditiveSequence;
        std::shared_ptr<class ConstantBuffer<BONECBUFFER>> m_pBoneCBuffer;
        BONECBUFFER m_tBoneCBuffer;
        bool m_bStop;

    public:
        PSEQUENCEINFO AddSequance(const std::string& strTag, const std::shared_ptr<Sequence>& pSequence);
        void AddSequance(const std::string& strTag, const std::vector<FbxLoader::FBXBONEKEYFRAME>& vecPose);
        std::shared_ptr<Sequence> FindAndAddSequence(const std::string& strTag);
        void ChangeSequence(const std::string& strTag);
        // Phase E5 — Drawable overload removed (no more live Drawable
        // instances). GameObject is the only target type now; AddSocket
        // extracts its Transform Component into the JointSocket.
        std::shared_ptr<class JointSocket> AddSocket(int iJointIndex, const std::shared_ptr<class GameObject>& pGameObject);
        std::shared_ptr<class Sequence> GetCurrentSequence()    const;
        std::shared_ptr<class Sequence> GetAdditiveSequence()    const;
        const std::list<std::shared_ptr<class JointSocket>>& GetSocketList()  const;
        void AddSocket(const std::string& strJoint, const std::shared_ptr<JointSocket>& pSocket);
        void AddSocket(int iJoint, const std::shared_ptr<JointSocket>& pSocket);
        void DeleteSocket(std::shared_ptr<JointSocket> pSocket);
        void SetSkeleton(const std::string& strTag);
        void SetSkeleton(std::shared_ptr<Skeleton> pSkeleton);
        class std::shared_ptr<class Skeleton> GetSkeleton() const;
        void UpdateMatrix();
        void MatrixPostProcess();
        const std::unordered_map<std::string, PSEQUENCEINFO>& GetSequences()  const;
        float GetTime() const;
        int GetCurrentAnimID()  const;
        std::shared_ptr<StructuredBuffer> GetFinalBuffer()  const;
        void AddIkInfo(int iJointIndex, int iRootIndex);
        void SetIkPosition(int iIndex, const Vector3& vPos);
        // Phase E5 — SetOwner removed (Drawable hosts gone).
        void SetTime(float fTime);
        float GetRate() const;
        void SetRate(float fRate);
        void SetLoop(const std::string& strSeq);
        void SetNextSequence(const std::string& strSeq, const std::string& strNext);
        std::shared_ptr<class Notify> AddNotify(const std::string& strSeq, const std::string& strNotify, int iFrame);
        std::shared_ptr<class Notify> AddNotify(const std::string& strSeq, const std::string& strNotify, float fTime);
        void SetAdditiveSequence(const std::string& strSequence);
        const PSEQUENCEINFO FindSeuqence(const std::string& strSeq) const;
        // CPU 자세 - 최종 행렬(행벡터, 역바인드 x 자세 = 꼭짓점을 바인드 자리에서 지금 자리로)을 관절마다 vecOut 에.
        // tMain 을 고르고, pFrom 이 있으면 그 자세로 fWeight 만큼 섞고(아무 때에서나 넘어가기), pLayers 의 층마다 (그 동작 - 기준 첫 프레임) x fWeight 를 더한다.
        // 재생 시각·섞기는 부르는 쪽 것이라 이 Animation 의 지금 동작·시간·GPU 버퍼를 안 건드린다 - 한 Animation(같은 뼈대·동작)을 여러 몸이 같이 쓴다.
        // 없는 동작은 바인드 자세(Skeleton 의 matBone).
        void EvaluatePose(const POSECLIP& tMain, const POSECLIP* pFrom, const POSECLIP* pLayers, int iLayers, std::vector<Matrix>& vecOut) const;
        float GetSequenceSeconds(const std::string& strSeq) const; // 그 동작 길이(Sequence::GetMaxTime), 없으면 0
        void SetFinalBuffer();

    private:
        std::shared_ptr<class Notify> AddNotify(const std::string& strSeq, const std::string& strNotify);
        PSEQUENCEINFO FindSequence(const std::string& strTag);
        PIKINFO FindIkInfo(int iIndex);

    public:
        virtual void Update(float fDeltaTime) override;
        virtual std::shared_ptr<Component> Clone() override;

        // Bind/PostBind are NOT virtual overrides anymore — Drawable's
        // render path calls these directly via its m_pAnimation reference
        // (was previously called via Bindable child-list iteration).
        void Bind();
        void PostBind();

    public:
        virtual void Save(FILE* pFile) override;
        virtual void Load(FILE* pFile) override;
    };

}