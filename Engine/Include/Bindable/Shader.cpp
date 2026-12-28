#include "Shader.h"
#include "../Core/Logger.h"
#include "../Core/PathManager.h"
#include "../Core/Window.h"
#include <filesystem>
#include <fstream>
#include <sstream>

namespace Engine
{
	// Disk cache of compiled bytecode, so a shader is compiled once per edit instead of once per run:
	//   <shader folder>\Cache\<file>.<entry>.<target>.<flags>.cso = source key + bytecode hash + bytecode
	// The key hashes the PREPROCESSED source, so editing an #included file (RainSplash -> TileBox -> shared) misses too.
	// Without its #line lines: they hold the absolute path, and a cache shipped with the game must hit in any folder.
	// One file per shader and flag set - an edit overwrites it instead of piling up, and Debug/Release running from the
	// same folder do not evict each other. Any failure in here only means "compile as before".
	namespace
	{
		using ShaderCacheKey = unsigned long long;

		// The bytecode hash is for a file the power went out on: the key alone would accept its zero-filled tail every run.
		struct ShaderCacheHeader
		{
			ShaderCacheKey uSource = 0;
			ShaderCacheKey uCode = 0;
		};

		ShaderCacheKey HashBlob(ID3DBlob* pData)
		{
			return std::hash<std::string_view>{}(std::string_view(static_cast<const char*>(pData->GetBufferPointer()), pData->GetBufferSize()));
		}

		// 0 = no key (unreadable, does not preprocess): the caller compiles and reports the error as usual.
		ShaderCacheKey MakeShaderCacheKey(const TCHAR* pPath, const std::string& strVariant)
		{
			char szName[MAX_PATH] = {};   // D3D_COMPILE_STANDARD_FILE_INCLUDE resolves includes relative to this path
			if (!WideCharToMultiByte(CP_ACP, 0, pPath, -1, szName, MAX_PATH, nullptr, nullptr))
				return 0;
			CPtr<ID3DBlob> pSource, pText, pError;
			if (FAILED(D3DReadFileToBlob(pPath, &pSource))
				|| FAILED(D3DPreprocess(pSource->GetBufferPointer(), pSource->GetBufferSize(), szName, nullptr,
				                        D3D_COMPILE_STANDARD_FILE_INCLUDE, &pText, &pError)))
				return 0;
			// The variant is hashed too: file names ignore case, so two entries could share one cache file.
			std::istringstream tText(std::string(static_cast<const char*>(pText->GetBufferPointer()), pText->GetBufferSize()));
			std::string strKey, strLine;
			while (std::getline(tText, strLine))
				if (strLine.compare(0, 5, "#line") != 0)
					strKey += strLine + '\n';
			return std::hash<std::string>{}(strKey + strVariant);
		}

		bool ReadShaderCache(const std::filesystem::path& path, ShaderCacheKey uKey, CPtr<ID3DBlob>& outBlob)
		{
			std::ifstream tFile(path, std::ios::binary | std::ios::ate);
			ShaderCacheHeader tHeader;
			const std::streamoff iCode = tFile ? static_cast<std::streamoff>(tFile.tellg()) - static_cast<std::streamoff>(sizeof(tHeader)) : 0;
			if (iCode <= 0 || !tFile.seekg(0) || !tFile.read(reinterpret_cast<char*>(&tHeader), sizeof(tHeader)) || tHeader.uSource != uKey)
				return false;
			CPtr<ID3DBlob> pCode;
			if (FAILED(D3DCreateBlob(static_cast<SIZE_T>(iCode), &pCode)) || !tFile.read(static_cast<char*>(pCode->GetBufferPointer()), iCode)
				|| HashBlob(*pCode) != tHeader.uCode)
				return false;
			outBlob = pCode;
			return true;
		}

		// Written under another name and renamed: the game, the editor and worker threads may compile the same shader at
		// once, and none of them may read a half-written file.
		void WriteShaderCache(const std::filesystem::path& path, ShaderCacheKey uKey, ID3DBlob* pCode)
		{
			std::error_code tError;
			std::filesystem::create_directory(path.parent_path(), tError);
			std::filesystem::path temp = path;
			temp += L"." + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetCurrentThreadId()) + L".tmp";
			const ShaderCacheHeader tHeader{ uKey, HashBlob(pCode) };
			std::ofstream tFile(temp, std::ios::binary);
			tFile.write(reinterpret_cast<const char*>(&tHeader), sizeof(tHeader));
			tFile.write(static_cast<const char*>(pCode->GetBufferPointer()), static_cast<std::streamsize>(pCode->GetBufferSize()));
			tFile.close();
			if (tFile)
				std::filesystem::rename(temp, path, tError);
			if (!tFile || tError)
				std::filesystem::remove(temp, tError);
		}
	}

	Shader::Shader(const TCHAR* pFilePath, const char* pEntry) :
		Bindable()
		, pBlob(nullptr)
	{
		int iLength = static_cast<int>(strlen(pEntry));

		m_pEntry = std::make_unique<char[]>(iLength + 1);

		strcpy_s(m_pEntry.get(), iLength + 1, pEntry);

		m_pFullPath = std::make_unique<TCHAR[]>(MAX_PATH);

		// Resolve through the /Game/ virtual mount rather than a
		// working-directory-relative "Resource\Shader\" path. The mount is an
		// absolute path to the running module's Resource folder, and in the
		// editor ProjectModule re-points /Game/ at the loaded game's Resource
		// — so game shaders (e.g. EnemyInst.hlsl) are found there instead of
		// the editor's own Resource\Shader (which doesn't ship them) or a
		// stale current directory. Callers pass a bare filename; a path that
		// is already virtual ('/'-prefixed) is resolved as-is.
		if (pFilePath && pFilePath[0] == TEXT('/'))
		{
			CPathManager::GetInst()->Resolve(pFilePath, "ShaderPath", m_pFullPath.get());
		}
		else
		{
			TCHAR szVirtual[MAX_PATH] = {};
			wcscpy_s(szVirtual, MAX_PATH, TEXT("/Game/Shader/"));
			wcscat_s(szVirtual, MAX_PATH, pFilePath);
			CPathManager::GetInst()->Resolve(szVirtual, "ShaderPath", m_pFullPath.get());
		}
	}

	ID3DBlob* Shader::GetBlob() const
	{
		return *pBlob;
	}

	bool Shader::LoadShaderFile(const char* pTarget, std::string* pOutError)
	{
		CPtr<ID3DBlob> pError = nullptr;

		UINT iFlag = 0;

#ifdef _DEBUG
		iFlag |= D3DCOMPILE_DEBUG;
#endif

		const std::string strVariant = "." + std::string(m_pEntry.get()) + "." + pTarget + "." + std::to_string(iFlag);
		const std::filesystem::path source(m_pFullPath.get());
		const std::filesystem::path cache = source.parent_path() / L"Cache"
			/ (source.filename().wstring() + std::wstring(strVariant.begin(), strVariant.end()) + L".cso");
		const ShaderCacheKey uKey = MakeShaderCacheKey(m_pFullPath.get(), strVariant);
		if (uKey && ReadShaderCache(cache, uKey, pBlob))
			return true;

		if (FAILED(D3DCompileFromFile(m_pFullPath.get(), nullptr, D3D_COMPILE_STANDARD_FILE_INCLUDE, m_pEntry.get(), pTarget, iFlag, 0, &pBlob, &pError)))
		{
			// D3DCompileFromFile may fail with no error blob (e.g. file missing),
			// so guard the dereference.
			const char* pMsg = pError ? static_cast<const char*>(pError->GetBufferPointer())
			                          : "shader compile failed (no error blob)";
			LOG_ERROR("SHADER", "compile failed: %s", pMsg);

			if (pOutError) { *pOutError = pMsg; return false; }   // hot-reload: report, don't halt

			assert(false);
			return false;
		}

		if (uKey)
			WriteShaderCache(cache, uKey, *pBlob);
		return true;
	}

	bool Shader::Recompile(std::string& outError)
	{
		const char* pTarget = GetTarget();
		if (!pTarget || pTarget[0] == 0)
		{
			outError = "not hot-reloadable";
			return false;
		}
		// Compile without asserting; on failure pBlob is empty but the existing
		// native shader object (held by the subclass) is untouched, so the old
		// shader keeps rendering.
		if (!LoadShaderFile(pTarget, &outError))
			return false;
		CreateFromBlob();
		return true;
	}

	const std::unique_ptr<char[]>& Shader::GetEntry() const
	{
		return m_pEntry;
	}
}