#include "Animation.h"
#include "../Animation/Sequence.h"
#include "../Animation/Skeleton.h"
#include "../Animation/JointSocket.h"
#include "../GameObject/GameObject.h"
#include "BindableManager.h"
#include "../Bindable/ComputeShader.h"
#include "../Bindable/Transform.h"
#include "../Bindable/ConstantBuffer.h"
#include "../Resource/ResourceManager.h"
#include "../Animation/Notify.h"

namespace Engine
{
	void Animation::_tagSequenceInfo::ClearNotifies()
	{
		for (const auto& pNotify : NotifyList)
		{
			if (pNotify) pNotify->Clear();
		}
	}

	void Animation::_tagSequenceInfo::UpdateNotifies() const
	{
		if (!pSequence) return;
		const int   iFrame = pSequence->GetFrame();
		const float fT     = fTime;
		for (const auto& pNotify : NotifyList)
		{
			if (pNotify) pNotify->Update(fT, iFrame);
		}
	}

	Animation::Animation() :
		Component()
		, m_pCurrentSequence(nullptr)
		, m_pSkeleton(nullptr)
		, m_pComputeShader(StaticFindBindable<ComputeShader>("Sequence"))
		, m_pPostProcessShader(StaticFindBindable<ComputeShader>("PostProcess"))
		, m_pMidBuffer()
		, m_pIKCBuffer(StaticFindBindable<ConstantBuffer<IKCBUFFER>>("IK"))
		, m_fRate(1.f)
		, m_pAdditiveSequence(nullptr)
		, m_pBoneCBuffer(StaticFindBindable<ConstantBuffer<BONECBUFFER>>("Bone"))
		, m_bStop(false)
	{
		SetComponentType(COMPONENT_TYPE::ANIMATION);
	}

	Animation::Animation(const Animation& animation) :
		Component(animation)
		, m_mapSequence()
		, m_pCurrentSequence()
		, m_pSkeleton(animation.m_pSkeleton)
		, m_pComputeShader(animation.m_pComputeShader)
		, m_pPostProcessShader(animation.m_pPostProcessShader)
		, m_pMidBuffer(m_pSkeleton ? std::make_shared<StructuredBuffer>(m_pSkeleton->GetBoneCount(), static_cast<int>(sizeof(Matrix))) : nullptr)
		, m_pFinalBuffer(m_pSkeleton ? std::make_shared<StructuredBuffer>(m_pSkeleton->GetBoneCount(), static_cast<int>(sizeof(Matrix))) : nullptr)
		, m_pPoseBuffer(m_pSkeleton ? std::make_shared<StructuredBuffer>(m_pSkeleton->GetBoneCount(), static_cast<int>(sizeof(Matrix))) : nullptr)
		, m_pIKCBuffer(animation.m_pIKCBuffer)
		, m_fRate(animation.m_fRate)
		, m_pAdditiveSequence()
		, m_pBoneCBuffer(animation.m_pBoneCBuffer)
		, m_bStop(animation.m_bStop)
	{
		for (auto iter = animation.m_mapSequence.begin(), iterEnd = animation.m_mapSequence.end(); iter != iterEnd; ++iter)
		{
			PSEQUENCEINFO pInfo = dbg_new SEQUENCEINFO;

			pInfo->pSequence = iter->second->pSequence;
			pInfo->fTime = iter->second->fTime;

			m_mapSequence.insert(std::make_pair(iter->first, pInfo));

			if (iter->second == animation.m_pCurrentSequence)
			{
				m_pCurrentSequence = pInfo;
			}

			if (iter->second == animation.m_pAdditiveSequence)
			{
				m_pAdditiveSequence = pInfo;
			}
		}
	}

	Animation::~Animation()
	{
		Safe_Delete_Map(m_mapSequence);
	}

	Animation::PSEQUENCEINFO Animation::AddSequance(const std::string& strTag, const std::shared_ptr<Sequence>& pSequence)
	{
		if (!pSequence)
		{
			return nullptr;
		}

		PSEQUENCEINFO pSequance = FindSequence(strTag);

		if (pSequance)
		{
#ifdef _DEBUG
			Sequence::PSEQUENCEINFO pPrevInfo = pSequance->pSequence->GetSequenceInfo();

			if (!pPrevInfo)
			{
				assert(false);
				return nullptr;
			}

			Sequence::PSEQUENCEINFO pNewInfo = pSequence->GetSequenceInfo();

			if (!pNewInfo)
			{
				assert(false);
				return nullptr;
			}

			for (int i = 0; i < pPrevInfo->vecJoint.size(); ++i)
			{
				for (int j = 0; j < pPrevInfo->vecJoint[i].vecFrame.size(); ++j)
				{
					if (pNewInfo->vecJoint[i].vecFrame.size() > j)
					{
						if (pPrevInfo->vecJoint[i].vecFrame[j].dTime == pNewInfo->vecJoint[i].vecFrame[j].dTime)
						{
							assert(pPrevInfo->vecJoint[i].vecFrame[j].vPos == pNewInfo->vecJoint[i].vecFrame[j].vPos);
							assert(pPrevInfo->vecJoint[i].vecFrame[j].vScale == pNewInfo->vecJoint[i].vecFrame[j].vScale);
							assert(pPrevInfo->vecJoint[i].vecFrame[j].vQueternion == pNewInfo->vecJoint[i].vecFrame[j].vQueternion);
						}
					}
				}
			}
#endif
			return nullptr;
		}

		PSEQUENCEINFO pInfo = dbg_new SEQUENCEINFO;

		pInfo->pSequence = pSequence;

		m_mapSequence.insert(std::make_pair(strTag, pInfo));

		if (!m_pCurrentSequence)
		{
			m_pCurrentSequence = pInfo;
		}

		return pInfo;
	}

	void Animation::AddSequance(const std::string& strTag, const std::vector<FbxLoader::FBXBONEKEYFRAME>& vecPose)
	{
		std::shared_ptr<Sequence> pSequence = std::make_shared<Sequence>();

		pSequence->SetTag(strTag);

		pSequence->SetSequance(vecPose);

		AddSequance(strTag, pSequence);
	}

	std::shared_ptr<Sequence> Animation::FindAndAddSequence(const std::string& strTag)
	{
		std::shared_ptr<Sequence> pSequence = ResourceManager::GetInst()->FindSequence(strTag);

		if (!pSequence)
		{
			assert(false);
			return nullptr;
		}

		AddSequance(strTag, pSequence);

		return pSequence;
	}

	void Animation::ChangeSequence(const std::string& strTag)
	{
		PSEQUENCEINFO pSequence = FindSequence(strTag);

		if (!pSequence)
		{
			return;
		}

		if (m_pCurrentSequence == pSequence)
		{
			return;
		}

		m_pCurrentSequence = pSequence;
		m_pCurrentSequence->fTime = 0.f;
		m_bStop = false;
	}

	std::shared_ptr<JointSocket> Animation::AddSocket(int iJointIndex, const std::shared_ptr<GameObject>& pGameObject)
	{
		// Phase E5 — pull the target Transform Component off the GameObject
		// and store it directly on the JointSocket. The GameObject's
		// own lifecycle (driven by Layer::m_GameObjectList) keeps the
		// Transform alive — we don't need a strong ref on the entity here.
		std::shared_ptr<JointSocket> pJointSocket = std::make_shared<JointSocket>();

		if (pGameObject)
		{
			std::shared_ptr<Transform> pTr = pGameObject->GetComponent<Transform>();
			pJointSocket->SetTransformTarget(pTr);
		}

		AddSocket(iJointIndex, pJointSocket);

		return pJointSocket;
	}

	std::shared_ptr<class Sequence> Animation::GetCurrentSequence() const
	{
		if (!m_pCurrentSequence) {
			return nullptr;
		}

		return m_pCurrentSequence->pSequence;
	}

	std::shared_ptr<class Sequence> Animation::GetAdditiveSequence() const
	{
		if (!m_pAdditiveSequence)
		{
			return nullptr;
		}

		return m_pAdditiveSequence->pSequence;
	}

	const std::list<std::shared_ptr<class JointSocket>>& Animation::GetSocketList() const
	{
		return m_SocketList;
	}

	void Animation::AddSocket(const std::string& strJoint, const std::shared_ptr<JointSocket>& pSocket)
	{
		AddSocket(m_pSkeleton->FindJointIndex(strJoint), pSocket);
	}

	void Animation::AddSocket(int iJoint, const std::shared_ptr<JointSocket>& pSocket)
	{
		if (iJoint == -1)
		{
			return;
		}

		pSocket->SetParentIndex(iJoint);

		m_SocketList.push_back(pSocket);
	}

	void Animation::DeleteSocket(std::shared_ptr<JointSocket> pSocket)
	{
		for (auto iter = m_SocketList.begin(), iterEnd = m_SocketList.end(); iter != iterEnd; ++iter)
		{
			if ((*iter) == pSocket)
			{
				m_SocketList.erase(iter);
				return;
			}
		}
	}

	void Animation::SetSkeleton(const std::string& strTag)
	{
		std::shared_ptr<Skeleton> pSkeleton = ResourceManager::GetInst()->FindSkeleton(strTag);

		if (!pSkeleton)
		{
			assert(false);
			return;
		}

		SetSkeleton(pSkeleton);
	}

	std::shared_ptr<class Notify> Animation::AddNotify(const std::string& strSeq, const std::string& strNotify)
	{
		PSEQUENCEINFO pInfo = FindSequence(strSeq);

		if (!pInfo)
		{
			return nullptr;
		}

		std::shared_ptr<Notify> pNotify = pInfo->FindNotify(strNotify);

		if (pNotify)
		{
			return nullptr;
		}

		pNotify = std::make_shared<Notify>();

		// Phase E5 — Animation::m_pOwner removed; Notify owner Bindable*
		// is now null. Most notify callbacks ignore that arg anyway.
		pNotify->SetOwner(nullptr);

		pNotify->SetTag(strNotify);

		pInfo->NotifyList.push_back(pNotify);

		return pNotify;
	}

	Animation::PSEQUENCEINFO Animation::FindSequence(const std::string& strTag)
	{
		std::unordered_map<std::string, PSEQUENCEINFO>::iterator iter = m_mapSequence.find(strTag);

		if (iter == m_mapSequence.end())
		{
			return nullptr;
		}

		return iter->second;
	}

	PIKINFO Animation::FindIkInfo(int iIndex)
	{
		for (int i = 0; i < static_cast<int>(m_vecIKInfo.size()); ++i)
		{
			if (m_vecIKInfo[i].iJointIndex == iIndex)
			{
				return &m_vecIKInfo[i];
			}
		}

		return nullptr;
	}

	void Animation::Update(float fDeltaTime)
	{
		__super::Update(fDeltaTime);

		if (!m_pCurrentSequence)
		{
			return;
		}

		float fNextTime = m_pCurrentSequence->fTime + fDeltaTime * m_fRate * static_cast<float>(!m_bStop);

		if (fNextTime >= m_pCurrentSequence->pSequence->GetMaxTime())
		{
			m_pCurrentSequence->ClearNotifies();

			if (m_pCurrentSequence->pSequence->IsLoop())
			{
				fNextTime -= static_cast<int>((fNextTime / m_pCurrentSequence->pSequence->GetMaxTime())) * m_pCurrentSequence->pSequence->GetMaxTime();

				m_pCurrentSequence->fTime = fNextTime;
			}
			else
			{
				const std::string& strSeq = m_pCurrentSequence->pSequence->GetNextSequence();

				if (!strSeq.empty())
				{
					ChangeSequence(strSeq);
				}
				else
				{
					m_bStop = true;
					m_pCurrentSequence->fTime = m_pCurrentSequence->pSequence->GetMaxTime() / static_cast<float>(m_pCurrentSequence->pSequence->GetMaxFrame()) * (m_pCurrentSequence->pSequence->GetMaxFrame() - 1);
				}
			}
		}
		else
		{
			m_pCurrentSequence->fTime = fNextTime;
		}

		m_pCurrentSequence->UpdateNotifies();

		if (m_pAdditiveSequence)
		{
			m_pAdditiveSequence->fTime += fDeltaTime * m_fRate * static_cast<float>(!m_bStop);

			if (m_pAdditiveSequence->fTime >= m_pAdditiveSequence->pSequence->GetMaxTime())
			{
				m_pAdditiveSequence->ClearNotifies();

				if (m_pAdditiveSequence->pSequence->IsLoop())
				{
					m_pAdditiveSequence->fTime -= static_cast<int>(m_pAdditiveSequence->fTime / m_pAdditiveSequence->pSequence->GetMaxTime()) * m_pAdditiveSequence->pSequence->GetMaxTime();

					m_pAdditiveSequence->UpdateNotifies();
				}
				else
				{
					m_pAdditiveSequence = nullptr;
				}
			}
			else
			{
				m_pAdditiveSequence->UpdateNotifies();
			}
		}

		// Phase E5 — host transform from the GameObject owner only.
		// Drawable hosts gone (m_pOwner field removed).
		std::shared_ptr<Transform> pHostTransform;
		if (auto* pGO = GetGameObjectOwner())
			pHostTransform = pGO->GetComponent<Transform>();

		if (pHostTransform)
		{
			for (auto iter = m_SocketList.begin(), iterEnd = m_SocketList.end(); iter != iterEnd; ++iter)
			{
				(*iter)->Update(m_pPoseBuffer, pHostTransform->GetTransformMatrix());
			}
		}
	}

	void Animation::Bind()
	{
		// Phase E3 — Component has no Bind to delegate to. Drawable's
		// render path invokes this directly via m_pAnimation.
		if (!m_pCurrentSequence)
		{
			return;
		}

		m_pMidBuffer->SetUAV(0);
		m_pPoseBuffer->SetUAV(1);

		UpdateMatrix();

		m_pMidBuffer->ResetUAV(0);
		m_pPoseBuffer->ResetUAV(1);

		MatrixPostProcess();

		SetFinalBuffer();
	}

	void Animation::PostBind()
	{
		// Phase E3 — Component has no PostBind to delegate to.
		m_pMidBuffer->ResetSRV(30);
	}

	std::shared_ptr<Component> Animation::Clone()
	{
		return std::make_shared<Animation>(*this);
	}

	void Animation::Save(FILE* pFile)
	{
		__super::Save(pFile);

		int iSequenceCount = static_cast<int>(m_mapSequence.size());

		fwrite(&iSequenceCount, 4, 1, pFile);

		std::unordered_map<std::string, PSEQUENCEINFO>::iterator iter = m_mapSequence.begin();
		std::unordered_map<std::string, PSEQUENCEINFO>::iterator iterEnd = m_mapSequence.end();

		for (; iter != iterEnd; ++iter)
		{
			int iLength = static_cast<int>(iter->second->pSequence->GetTag().length());

			fwrite(&iLength, 4, 1, pFile);

			assert(iLength);

			fwrite(iter->second->pSequence->GetTag().c_str(), 1, iLength, pFile);

			fwrite(&iter->second->fTime, 4, 1, pFile);
		}

		bool bCurrentSequence = m_pCurrentSequence;

		fwrite(&bCurrentSequence, 1, 1, pFile);

		if (bCurrentSequence)
		{
			int iLength = static_cast<int>(m_pCurrentSequence->pSequence->GetTag().length());

			fwrite(&iLength, 4, 1, pFile);

			fwrite(m_pCurrentSequence->pSequence->GetTag().c_str(), 1, iLength, pFile);
		}

		bool bAdditiveSequence = m_pAdditiveSequence;

		fwrite(&bAdditiveSequence, 1, 1, pFile);

		if (bAdditiveSequence)
		{
			int iLength = static_cast<int>(m_pAdditiveSequence->pSequence->GetTag().length());

			fwrite(&iLength, 4, 1, pFile);

			if (iLength)
			{
				fwrite(m_pAdditiveSequence->pSequence->GetTag().c_str(), 1, iLength, pFile);
			}
		}

		int iJointCount = static_cast<int>(m_SocketList.size());

		fwrite(&iJointCount, 4, 1, pFile);

		std::list<std::shared_ptr<JointSocket>>::iterator iterJ = m_SocketList.begin();
		std::list<std::shared_ptr<JointSocket>>::iterator iterJEnd = m_SocketList.end();

		for(;iterJ!=iterJEnd;++iterJ)
		{
			(*iterJ)->Save(pFile);
		}

		bool bSkeleton = static_cast<bool>(m_pSkeleton);

		fwrite(&bSkeleton, 1, 1, pFile);

		if (bSkeleton)
		{
			size_t iLength = m_pSkeleton->GetTag().length();

			fwrite(&iLength, 4, 1, pFile);

			assert(iLength);

			fwrite(m_pSkeleton->GetTag().c_str(), 1, iLength, pFile);
		}

		int iIkCount = static_cast<int>(m_vecIKInfo.size());

		fwrite(&iIkCount, 4, 1, pFile);

		if (iIkCount)
		{
			fwrite(&m_vecIKInfo[0], sizeof(IKINFO), iIkCount, pFile);
		}

		fwrite(&m_fRate, 4, 1, pFile);
	}

	void Animation::Load(FILE* pFile)
	{
		__super::Load(pFile);

		int iSequenceCount = 0;

		fread(&iSequenceCount, 4, 1, pFile);

		for (int i = 0; i < iSequenceCount; ++i)
		{
			int iLength = 0;

			fread(&iLength, 4, 1, pFile);

			std::unique_ptr<char[]> strSequence = std::make_unique<char[]>(iLength + 1);

			strSequence[iLength] = 0;

			fread(strSequence.get(), 1, iLength, pFile);

			PSEQUENCEINFO pInfo = AddSequance(strSequence.get(), ResourceManager::GetInst()->FindSequence(strSequence.get()));

			fread(&pInfo->fTime, 4, 1, pFile);
		}

		bool bSequence = false;

		fread(&bSequence, 1, 1, pFile);

		if (bSequence)
		{
			int iLength = 0;

			fread(&iLength, 4, 1, pFile);

			std::unique_ptr<char[]> strSeq = std::make_unique<char[]>(iLength + 1);

			strSeq[iLength] = 0;

			fread(strSeq.get(), 1, iLength, pFile);

			m_pCurrentSequence = FindSequence(strSeq.get());
		}

		bool bAdditiveSequence = false;

		fread(&bAdditiveSequence, 1, 1, pFile);

		if (bAdditiveSequence)
		{
			int iLength;

			fread(&iLength, 4, 1, pFile);

			if (iLength)
			{
				std::unique_ptr<char[]> strSequence = std::make_unique<char[]>(iLength + 1);

				strSequence[iLength] = 0;

				m_pAdditiveSequence = FindSequence(strSequence.get());
			}
		}

		int iJointCount = 0;

		fread(&iJointCount, 4, 1, pFile);

		for (int i = 0; i < iJointCount; ++i)
		{
			std::shared_ptr<JointSocket> pSocket = std::make_shared<JointSocket>();

			pSocket->Load(pFile);

			AddSocket(pSocket->GetParentIndex(), pSocket);
		}

		bool bSkeleton = false;

		fread(&bSkeleton, 1, 1, pFile);

		if (bSkeleton)
		{
			int iLength = 0;

			fread(&iLength, 4, 1, pFile);

			if (iLength)
			{
				std::unique_ptr<char[]> strSkeleton = std::make_unique<char[]>(iLength + 1);

				strSkeleton[iLength] = 0;

				fread(strSkeleton.get(), 1, iLength, pFile);

				SetSkeleton(ResourceManager::GetInst()->FindSkeleton(strSkeleton.get()));
			}
		}

		int iIkCount = 0;

		fread(&iIkCount, 4, 1, pFile);

		if (iIkCount)
		{
			m_vecIKInfo.resize(iIkCount);

			fread(&m_vecIKInfo[0], sizeof(IKINFO), iIkCount, pFile);
		}

		fread(&m_fRate, 4, 1, pFile);
	}

	void Animation::SetSkeleton(std::shared_ptr<Skeleton> pSkeleton)
	{
		m_pSkeleton = pSkeleton;

		if (m_pSkeleton)
		{
			m_pMidBuffer = std::make_shared<StructuredBuffer>(m_pSkeleton->GetBoneCount(), static_cast<int>(sizeof(Matrix)));
			m_pPoseBuffer = std::make_shared<StructuredBuffer>(m_pSkeleton->GetBoneCount(), static_cast<int>(sizeof(Matrix)));
			m_pFinalBuffer = std::make_shared<StructuredBuffer>(m_pSkeleton->GetBoneCount(), static_cast<int>(sizeof(Matrix)));
		}
	}

	std::shared_ptr<class Skeleton> Animation::GetSkeleton() const
	{
		return m_pSkeleton;
	}
	void Animation::UpdateMatrix()
	{
		m_tBoneCBuffer.iSequenceCount = 1;

		m_pCurrentSequence->pSequence->Update(m_pCurrentSequence->fTime, 31);

		m_tBoneCBuffer.pInfo[0] = m_pCurrentSequence->pSequence->GetBoneInfo();

		if (m_pAdditiveSequence)
		{
			m_pAdditiveSequence->pSequence->Update(m_pAdditiveSequence->fTime, 36, 1);

			const std::vector<float>& vecPalette = m_pAdditiveSequence->pSequence->GetBlendPalette();

			m_tBoneCBuffer.pInfo[m_tBoneCBuffer.iSequenceCount] = m_pAdditiveSequence->pSequence->GetBoneInfo();

			memcpy_s(m_tBoneCBuffer.pBlendPallete, 256 * 4, &vecPalette[0], 4 * vecPalette.size());

			++m_tBoneCBuffer.iSequenceCount;
		}

		m_pBoneCBuffer->UpdateBuffer(m_tBoneCBuffer);

		m_pBoneCBuffer->Bind();

		m_pSkeleton->SetSRV();

		m_pComputeShader->Bind();

		//m_pIKCBuffer->UpdateBuffer(m_tIKInfo);

		//m_pIKCBuffer->Bind();

		int iJointCount = m_pSkeleton->GetBoneCount();

		m_pComputeShader->Dispatch(iJointCount / 32 + static_cast<bool>((iJointCount) % 32));

		int iFrame = m_pCurrentSequence->pSequence->GetBoneInfo().iFrame;

		auto pSequenceInfo = m_pCurrentSequence->pSequence->GetSequenceInfo();

		//std::vector<Matrix> vecMatrix(pSequenceInfo->vecJoint.size());
		//std::vector<Vector3> vecPos;

		//for (size_t i = 0, iSize = pSequenceInfo->vecJoint.size(); i < iSize; ++i)
		//{
		//	Vector3 vPos = pSequenceInfo->vecJoint[i].vecFrame[0].vPos - pSequenceInfo->vecJoint[0].vecFrame[0].vPos;
		//	vecPos.push_back(vPos);
		//	Matrix matGlobalTransform = 
		//		//Matrix::Scaling(pSequenceInfo->vecJoint[i].vecFrame[iFrame].vScale) *
		//		//Matrix::Rotation(pSequenceInfo->vecJoint[i].vecFrame[iFrame].vQueternion) *
		//		//Matrix::TranslateFromVector();
		//		Matrix::TranslateFromVector(vPos);

		//	//vecMatrix[i] = m_pSkeleton->GetBones()[i]->matInvBindPose * matGlobalTransform;
		//	vecMatrix[i] = m_pSkeleton->GetBones()[i]->matInvBindPose * matGlobalTransform;

		//	//vecMatrix[i].Inverse();

		//	vecMatrix[i].Transpose();
		//}

		//m_pMidBuffer->WriteData(&vecMatrix[0], 0, sizeof(Matrix) * pSequenceInfo->vecJoint.size());

		m_pCurrentSequence->pSequence->ResetResource();

		m_pComputeShader->PostBind();

		m_pSkeleton->ResetSRV();
	}
	void Animation::MatrixPostProcess()
	{
		// IK가 등록된 경우에만 포즈 버퍼를 CPU로 readback해 IK를 푼다.
		// ReadBuffer는 CopyResource+Map(READ)이라 GPU 동기 stall이 발생하므로,
		// IK가 없으면 이 CPU 블록 전체를 건너뛴다. (결과를 다시 GPU로 올리는
		// WriteData가 비활성 상태라 IK가 없을 땐 순수 stall 비용만 들었음)
		if (!m_vecIKInfo.empty())
		{
		std::vector<Matrix> vecKeyFrame(m_pSkeleton->GetBoneCount());

		m_pPoseBuffer->ReadBuffer(&vecKeyFrame.front(), 0, sizeof(Matrix) * m_pSkeleton->GetBoneCount());

		Vector3 pPos[256];

		for (int i = 0; i < m_pSkeleton->GetBoneCount(); ++i)
		{
			pPos[i].x = vecKeyFrame[i][0].w;
			pPos[i].y = vecKeyFrame[i][1].w;
			pPos[i].z = vecKeyFrame[i][2].w;
		}

		for (int j = 0; j < static_cast<int>(m_vecIKInfo.size()); ++j)
		{
			Vector3 vRootPos = { vecKeyFrame[m_vecIKInfo[j].iRootIndex][0].w ,vecKeyFrame[m_vecIKInfo[j].iRootIndex][1].w ,vecKeyFrame[m_vecIKInfo[j].iRootIndex][2].w};

			int iCurrentIndex = m_vecIKInfo[j].iJointIndex;

			const std::vector<PBONE>& vecBones = m_pSkeleton->GetBones();

			int iParentIndex = vecBones[m_vecIKInfo[j].iJointIndex]->iParent;

			std::vector<int> vecIndex;
			std::vector<float> vecDistance;

			Vector3 vPrevPos = m_vecIKInfo[j].vPosition;

			while (iParentIndex != vecBones[m_vecIKInfo[j].iRootIndex]->iParent)
			{
				vecIndex.push_back(iCurrentIndex);

				Vector3 vPos = pPos[iParentIndex];

				float fDistance = (vPos - pPos[iCurrentIndex]).Length();

				vecDistance.push_back(fDistance);

				iCurrentIndex = iParentIndex;

				iParentIndex = vecBones[iParentIndex]->iParent;
			}

			vecIndex.push_back(iCurrentIndex);

			for (int i = 0; i < 5; ++i)
			{
				pPos[m_vecIKInfo[j].iJointIndex] = m_vecIKInfo[j].vPosition;

				for (int i = 0; i < static_cast<int>(vecIndex.size()) - 1; ++i)
				{
					int iParentIndex = vecIndex[i + 1];

					int iCurrentIndex = vecIndex[i];

					if (vecDistance[i])
					{
						pPos[iParentIndex] = (pPos[iParentIndex] - pPos[iCurrentIndex]).Normalize() * vecDistance[i] + pPos[iCurrentIndex];
					}
					else
					{
						pPos[iParentIndex] = pPos[iCurrentIndex];
					}
				}

				pPos[vecIndex.back()] = vRootPos;

				for (int i = static_cast<int>(vecIndex.size()) - 1; i > 0; --i)
				{
					int iChildIndex = vecIndex[i - 1];

					int iCurrentIndex = vecIndex[i];

					if (vecDistance[i - 1])
					{
						pPos[iChildIndex] = (pPos[iChildIndex] - pPos[iCurrentIndex]).Normalize() * vecDistance[i - 1] + pPos[iCurrentIndex];
					}
					else
					{
						pPos[iChildIndex] = pPos[iCurrentIndex];
					}
				}
			}
		}

		for (int i = 0; i < m_pSkeleton->GetBoneCount(); ++i)
		{
			vecKeyFrame[i][0].w = pPos[i].x;
			vecKeyFrame[i][1].w = pPos[i].y;
			vecKeyFrame[i][2].w = pPos[i].z;
		}

		//m_pPoseBuffer->WriteData(&vecKeyFrame.front(), 0, sizeof(Matrix)* m_pSkeleton->GetBoneCount());

		for (int i = 0; i < m_pSkeleton->GetBoneCount(); ++i)
		{
			vecKeyFrame[i].Transpose();

			vecKeyFrame[i] = m_pSkeleton->GetBone(i).matInvBindPose * vecKeyFrame[i];

			vecKeyFrame[i].Transpose();
		}

		//m_pMidBuffer->WriteData(&vecKeyFrame.front(), 0, sizeof(Matrix) * m_pSkeleton->GetBoneCount());
		}

		m_pFinalBuffer->SetUAV(0);

		m_pMidBuffer->SetSRV(30);

		m_pSkeleton->SetHierarchySRV();

		m_pPostProcessShader->Bind();

		int iJointCount = m_pSkeleton->GetBoneCount();

		m_pPostProcessShader->Dispatch(iJointCount / 32 + static_cast<bool>(iJointCount % 32));

		m_pSkeleton->ResetHierarchySRV();

		m_pMidBuffer->ResetSRV(30);

		m_pFinalBuffer->ResetUAV(0);
	}
	const std::unordered_map<std::string, Animation::PSEQUENCEINFO>& Animation::GetSequences() const
	{
		return m_mapSequence;
	}
	float Animation::GetTime() const
	{
		if (!m_pCurrentSequence)
		{
			return 0.f;
		}

		return m_pCurrentSequence->fTime;
	}
	int Animation::GetCurrentAnimID() const
	{
		std::unordered_map<std::string, PSEQUENCEINFO>::const_iterator iter = m_mapSequence.begin();
		std::unordered_map<std::string, PSEQUENCEINFO>::const_iterator iterEnd = m_mapSequence.end();

		for (int i = 0; iter != iterEnd; ++iter, ++i)
		{
			if (m_pCurrentSequence == iter->second)
			{
				return i;
			}
		}

		return 0;
	}
	std::shared_ptr<StructuredBuffer> Animation::GetFinalBuffer() const
	{
		return m_pMidBuffer;
	}
	void Animation::AddIkInfo(int iJointIndex, int iRootIndex)
	{
		PIKINFO pInfo = FindIkInfo(iJointIndex);

		if (pInfo)
		{
			return;
		}

		IKINFO tInfo = {};

		tInfo.iJointIndex = iJointIndex;
		tInfo.iRootIndex = iRootIndex;

		m_vecIKInfo.push_back(tInfo);
	}
	void Animation::SetIkPosition(int iIndex, const Vector3& vPos)
	{
		IKINFO* pInfo = FindIkInfo(iIndex);

		if (!pInfo)
		{
			return;
		}

		pInfo->vPosition = vPos;
	}
	// Phase E5 — Animation::SetOwner removed (no Drawable hosts).
	void Animation::SetTime(float fTime)
	{
		if (!m_pCurrentSequence)
		{
			return;
		}

		m_pCurrentSequence->fTime = fTime;
	}
	float Animation::GetRate() const
	{
		return m_fRate;
	}
	void Animation::SetRate(float fRate)
	{
		m_fRate = fRate;
	}
	void Animation::SetLoop(const std::string& strSeq)
	{
		PSEQUENCEINFO pSequence = FindSequence(strSeq);

		if (!pSequence)
		{
			return;
		}

		pSequence->pSequence->Loop();
	}
	void Animation::SetNextSequence(const std::string& strSeq, const std::string& strNext)
	{
		PSEQUENCEINFO pSequence = FindSequence(strSeq);

		if (!pSequence)
		{
			return;
		}

		pSequence->pSequence->SetNextSequence(strNext);
	}
	std::shared_ptr<class Notify> Animation::AddNotify(const std::string& strSeq, const std::string& strNotify, int iFrame)
	{
		std::shared_ptr<Notify> pNotify = AddNotify(strSeq, strNotify);

		if (!pNotify)
		{
			return nullptr;
		}
			
		pNotify->SetFrame(iFrame);

		return pNotify;
	}
	std::shared_ptr<class Notify> Animation::AddNotify(const std::string& strSeq, const std::string& strNotify, float fTime)
	{
		std::shared_ptr<Notify> pNotify = AddNotify(strSeq, strNotify);

		if (!pNotify)
		{
			return nullptr;
		}

		pNotify->SetTime(fTime);

		return pNotify;
	}
	void Animation::SetAdditiveSequence(const std::string& strSequence)
	{
		m_pAdditiveSequence = FindSequence(strSequence);

		if (m_pAdditiveSequence)
		{
			m_pAdditiveSequence->fTime = 0.f;
		}
	}
	void Animation::EvaluatePose(const POSECLIP& tMain, const POSECLIP* pFrom, const POSECLIP* pLayers, int iLayers, std::vector<Matrix>& vecOut) const
	{
		vecOut.clear();

		if (!m_pSkeleton)
		{
			return;
		}

		const std::vector<PBONE>& vecBone = m_pSkeleton->GetBones();
		std::vector<Matrix> vecPose;

		const auto fnFinal = [&](const std::string& strSeq, float fTime, std::vector<Matrix>& vecFinal)
		{
			vecPose.clear();
			const PSEQUENCEINFO pInfo = FindSeuqence(strSeq);

			if (pInfo && pInfo->pSequence)
			{
				pInfo->pSequence->SampleGlobal(fTime, vecPose);
			}

			vecFinal.resize(vecBone.size());

			for (size_t j = 0; j < vecBone.size(); ++j)
			{
				vecFinal[j] = vecBone[j]->matInvBindPose * (j < vecPose.size() ? vecPose[j] : vecBone[j]->matBone);
			}
		};

		fnFinal(tMain.strSequence, tMain.fTime, vecOut);

		std::vector<Matrix> vecOther, vecBase;

		if (pFrom && pFrom->fWeight > 0.f)
		{
			fnFinal(pFrom->strSequence, pFrom->fTime, vecOther);
			const float w = (std::min)(pFrom->fWeight, 1.f);

			for (size_t j = 0; j < vecOut.size(); ++j)
			{
				for (int i = 0; i < 16; ++i)
				{
					vecOut[j].f[i] += (vecOther[j].f[i] - vecOut[j].f[i]) * w;
				}
			}
		}

		for (int l = 0; pLayers && l < iLayers; ++l)
		{
			const POSECLIP& tLayer = pLayers[l];

			if (tLayer.fWeight <= 0.f || !FindSeuqence(tLayer.strSequence))
			{
				continue;
			}

			fnFinal(tLayer.strSequence, tLayer.fTime, vecOther);
			fnFinal(tLayer.strReference, 0.f, vecBase);

			for (size_t j = 0; j < vecOut.size(); ++j)
			{
				for (int i = 0; i < 16; ++i)
				{
					vecOut[j].f[i] += tLayer.fWeight * (vecOther[j].f[i] - vecBase[j].f[i]);
				}
			}
		}
	}

	float Animation::GetSequenceSeconds(const std::string& strSeq) const
	{
		const PSEQUENCEINFO pInfo = FindSeuqence(strSeq);
		return pInfo && pInfo->pSequence ? pInfo->pSequence->GetMaxTime() : 0.f;
	}

	const Animation::PSEQUENCEINFO Animation::FindSeuqence(const std::string& strSeq) const
	{
		std::unordered_map<std::string, PSEQUENCEINFO>::const_iterator iter = m_mapSequence.find(strSeq);

		if (iter == m_mapSequence.end())
		{
			return nullptr;
		}

		return iter->second;
	}
	void Animation::SetFinalBuffer()
	{
		m_pFinalBuffer->SetSRV(30);
	}
};;
