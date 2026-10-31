#include "Sound.h"
#include "../Core/PathManager.h"

namespace Engine
{
	Sound::Sound(FMOD::System* pSystem, const std::string& strName, const char* pFilePath, const std::string& strPath, float fMin, float fMax, FMOD_MODE b3D, bool bLoop) :
		m_fMin(fMin)
		, m_fVolume(1.f)
		, m_fMax(fMax)
		, m_b3D(b3D)
		, m_bLoop(bLoop)
		, m_strTag(strName)
		, m_pChannel(nullptr)
		, m_pSystem(pSystem)
	{
		char strFullPath[MAX_PATH] = {};

		CPathManager::GetInst()->ResolveMB(pFilePath, strPath, strFullPath);

		pSystem->createSound(strFullPath, b3D, nullptr, &m_pSound);

		m_pSound->set3DMinMaxDistance(fMin, fMax);

		if (bLoop)
		{
			m_pSound->setMode(FMOD_LOOP_NORMAL);
		}
	}

	Sound::~Sound()
	{
		if(m_pSound)
		{
			m_pSound->release();
			m_pSound = nullptr;
		}
	}

	void Sound::Play()
	{
		m_pSystem->playSound(m_pSound, nullptr, m_bLoop, &m_pChannel);

		if (m_pChannel)
		{
			m_pChannel->setVolume(m_fVolume);
		}

		if (m_bLoop)
		{
			m_pChannel->setPaused(false);
		}
	}

	void Sound::PlayAt(const Vector3& vPos, const Vector3& vVel)
	{
		if (!m_pSound)
		{
			return;
		}

		FMOD::Channel* pChannel = nullptr;

		// Paused first, then placed, then released. playSound unpaused would
		// mix one block at (0,0,0) before set3DAttributes takes effect, which
		// on a distant sound is an audible click at full volume.
		if (FMOD_OK != m_pSystem->playSound(m_pSound, nullptr, true, &pChannel) || !pChannel)
		{
			return;
		}

		FMOD_VECTOR _vPos = { vPos.x, vPos.y, vPos.z };
		FMOD_VECTOR _vVel = { vVel.x, vVel.y, vVel.z };

		pChannel->set3DAttributes(&_vPos, &_vVel);
		pChannel->setVolume(m_fVolume);
		pChannel->setPaused(false);
	}

	void Sound::SetVolume(float fVolume)
	{
		m_fVolume = fVolume < 0.f ? 0.f : (fVolume > 1.f ? 1.f : fVolume);

		// A stored channel is only live for a looping sound; for a
		// finished one-shot the handle is stale and FMOD answers
		// FMOD_ERR_INVALID_HANDLE, which is the no-op we want.
		if (m_pChannel)
		{
			m_pChannel->setVolume(m_fVolume);
		}
	}

	void Sound::Stop()
	{
		m_pChannel->setPaused(true);
	}

	void Sound::Resume()
	{
		m_pChannel->setPaused(false);
	}

	void Sound::Toggle()
	{
		bool bPaused = false;

		m_pChannel->getPaused(&bPaused);
		m_pChannel->setPaused(!bPaused);
	}

	void Sound::SetPosition(const Vector3& vPos, const Vector3& vVel)
	{
		FMOD_VECTOR _vPos = {vPos.x,vPos.y, vPos.z };
		FMOD_VECTOR _vVel = { vVel.x, vVel.y, vVel.z};

		m_pChannel->set3DAttributes(&_vPos, &_vVel);
	}

}