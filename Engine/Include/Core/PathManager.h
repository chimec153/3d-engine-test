#pragma once

#include "Macro.h"

namespace Engine
{
	class ENGINE_DLL CPathManager
	{
	private:
		CPathManager();
		~CPathManager();

	private:
		static CPathManager* m_pInst;

	public:
		static CPathManager* GetInst()
		{
			if (!m_pInst)
			{
				m_pInst = dbg_new CPathManager;
			}

			return m_pInst;
		}
		static void DestoryInst()
		{
			if (m_pInst)
			{
				delete m_pInst;
				m_pInst = nullptr;
			}
		}

	private:
		std::unordered_map<std::string, const TCHAR*> m_mapPath;
		std::unordered_map<std::string, const char*> m_mapMultibytePath;

	public:
		bool Init();
		const TCHAR* FindPath(const std::string& strPath = ROOT_PATH)	const;
		const char* FindMultibytePath(const std::string& strPath = ROOT_PATH)	const;
		void AddPath(const std::string& strPath, const TCHAR* pPath);

		// Asset path resolution. Writes the full OS path into out (capacity
		// MAX_PATH). If pFilePath is a virtual path (starts with '/'),
		// resolves via MountPointRegistry and ignores strPathKey. Otherwise
		// concatenates FindPath(strPathKey) + pFilePath as legacy behavior.
		// bWarnIfMissing gates the debug "asset not found" probe. Pass false
		// for a path that is being written (a save slot, a dump) or probed
		// for existence - there, not existing is the normal case and the
		// warning is noise rather than a content gap.
		void Resolve(const TCHAR* pFilePath, const std::string& strPathKey, TCHAR out[MAX_PATH], bool bWarnIfMissing = true) const;
		void ResolveMB(const char* pFilePath, const std::string& strPathKey, char out[MAX_PATH]) const;

	};

}