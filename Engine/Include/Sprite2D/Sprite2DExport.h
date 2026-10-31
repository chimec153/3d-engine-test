#pragma once

// ENGINE_DLL 만 필요한 곳을 위한 최소 헤더.
//
// Core/Macro.h 는 FBX SDK 헤더까지 끌어온다. 2D 스프라이트 경로만 쓰는
// 쪽(예: 오프스크린 렌더 하네스)에 그 의존을 강요할 이유가 없어서 분리한다.
// 정의 조건은 Core/Macro.h 와 같다.

#ifndef ENGINE_DLL
#  ifdef EXPORT_ENGINE
#    define ENGINE_DLL __declspec(dllexport)
#  else
#    define ENGINE_DLL __declspec(dllimport)
#  endif
#endif
