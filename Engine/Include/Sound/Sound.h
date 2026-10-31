#pragma once

#include "../Types.h"

namespace Engine
{
	class ENGINE_DLL Sound
	{
	public:
		Sound(FMOD::System* pSystem, const std::string& strName, const char* pFilePath, const std::string& strPath = SOUND_PATH, float fMin = 0.5f, float fMax = 5000.f, FMOD_MODE b3D = FMOD_3D, bool bLoop = false);
		~Sound();

	private:
		float m_fMin;
		float m_fVolume;
		float m_fMax;
		FMOD_MODE m_b3D;
		bool m_bLoop;
		std::string m_strTag;
		FMOD::Sound* m_pSound;
		FMOD::Channel* m_pChannel;
		FMOD::System* m_pSystem;

	public:
		void Play();
		// One-shot at a world position. Unlike Play, the channel is not
		// stored: the caller fires and forgets, so several instances of
		// the same Sound can be alive at once, each at its own place.
		// Starts paused so the first mix block is not emitted at the
		// origin before the position lands.
		void PlayAt(const Vector3& vPos, const Vector3& vVel);
		// Playback volume in [0,1]. Applies to every channel this Sound
		// opens from now on, and to a looping channel already running --
		// the background music has to follow the slider while it plays.
		// One-shots already in flight keep the volume they started with.
		void SetVolume(float fVolume);
		float GetVolume() const { return m_fVolume; }
		void Stop();
		void Resume();
		void Toggle();
		void SetPosition(const Vector3& vPos, const Vector3& vVel);
	};

}