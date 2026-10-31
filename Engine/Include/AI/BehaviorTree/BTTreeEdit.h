#pragma once

#include "BehaviorTreeManager.h"
#include "BTNodeProperty.h"

#include <memory>
#include <string>
#include <vector>

// 트리 파일을 **텍스트로** 고치는 자리. 트리 에디터(BTDebugWindow)가 쓴다.
//
// 왜 JSON 을 다시 쓰지 않는가. worker.bt.json 은 사람이 손으로 쓰고 "왜 이
// 순서인가" 를 주석으로 잔뜩 달아둔 파일이다. 되쓰려면 JSON 라이터가
// 필요하고, 그러면 그 주석이 통째로 날아간다. 언리얼이 노드 편집 결과를
// 에셋에 그냥 써넣을 수 있는 것은 그 에셋이 사람이 읽는 텍스트가 아니기
// 때문이다.
//
// 그래서 여기서 하는 일은 전부 "구간 갈아끼우기" 다. 노드 하나가 파일의
// 어디부터 어디까지였는지는 로더가 BTNode 에 적어두었고(SetSourceSpan),
// 그 구간만 지우거나 그 앞뒤에 끼워넣으면 나머지 주석은 그대로 산다.
// 지워지는 노드 바로 위에 붙어 있던 주석 줄은 노드와 함께 나간다 —
// 사람이 손으로 지울 때 하는 것과 같다.

namespace Engine
{
    class BTConfig;

    class ENGINE_DLL BTTreeSource
    {
    public:
        BTTreeSource() = default;
        ~BTTreeSource() = default;

        // shared_ptr 멤버가 있어 암묵 복사가 dllexport 와 어긋난다.
        BTTreeSource(const BTTreeSource&) = delete;
        BTTreeSource& operator=(const BTTreeSource&) = delete;

        // 트리 파일 원문을 읽는다. 경로는 BehaviorTree::GetSourcePath() 다.
        bool Load(const std::string& strPath, std::string& strError);

        // 고친 원문을 파일에 쓰고 트리를 다시 읽는다. 다시 읽기가 실패하면
        // 파일을 원래대로 되돌리고 false 를 낸다 — 반쯤 고쳐진 트리 파일을
        // 남기면 다음에 게임을 켰을 때 일꾼이 통째로 멍해진다.
        bool SaveAndReload(std::string& strError);

        const std::string& Text() const { return m_strText; }
        const std::string& Path() const { return m_strPath; }

        // ---- 편집 -----------------------------------------------------------
        // 노드를 가리키는 것은 언제나 "그 노드가 파일에서 시작한 자리" 다
        // (BTNode::GetSourceBegin). 성공하면 원문이 바뀌고 다시 파싱된다.

        // 노드와 그 아래 전부, 그리고 바로 위에 붙은 주석 줄까지 지운다.
        bool DeleteNode(uint32_t uNodeBegin, std::string& strError);

        // strArrayKey 는 "children" / "decorators" / "services".
        // 배열이 없으면 만든다.
        bool InsertIntoArray(uint32_t uNodeBegin, const std::string& strArrayKey,
                             const std::string& strSnippet, std::string& strError);

        // 이 노드의 앞이나 뒤에 형제로 끼워넣는다.
        bool InsertSibling(uint32_t uNodeBegin, const std::string& strSnippet,
                           bool bAfter, std::string& strError);

        bool SetProperty(uint32_t uNodeBegin, const std::string& strKey,
                         const std::string& strJsonValue, std::string& strError);
        bool RemoveProperty(uint32_t uNodeBegin, const std::string& strKey,
                            std::string& strError);

        // 지금 원문에 적혀 있는 값. 없으면 false (편집창이 기본값을 쓴다).
        // 문자열이면 따옴표를 벗겨서 준다.
        bool ReadProperty(uint32_t uNodeBegin, const std::string& strKey,
                          std::string& strOut) const;

        // ---- 조각 만들기 -----------------------------------------------------
        // 편집창은 값을 전부 문자열로 다룬다. 어떤 JSON 리터럴로 적을지는
        // 어디선가 한 번 정해야 하고, 그 한 곳이 여기다.
        static std::string EncodeValue(const BTNodeProperty& tProp,
                                       const std::string& strValue);

        // 새 노드 하나의 JSON 조각. 기본값과 같은 필드는 적지 않는다 —
        // 트리 파일은 사람이 읽는 것이라 안 적어도 되는 줄이 없는 편이 낫다.
        static std::string MakeSnippet(const std::string& strType,
                                       const std::vector<BTNodeProperty>& vecProps,
                                       const std::vector<std::string>& vecValues,
                                       BehaviorTreeManager::NODE_KIND eKind);

    private:
        bool Reparse(std::string& strError);
        const BTConfig* FindNode(uint32_t uNodeBegin) const;
        // 노드 객체가 시작한 줄의 들여쓰기.
        std::string IndentAt(size_t iPos) const;

        std::string m_strPath;
        std::string m_strText;
        // 마지막으로 파일과 일치했던 원문. 다시 읽기가 실패하면 이것으로
        // 되돌린다.
        std::string m_strLastGood;
        // 읽은 파일에 BOM 이 있었는가. 오프셋은 BOM 을 걷어낸 본문 기준이고
        // (파서와 같다), 쓸 때 다시 붙인다.
        bool        m_bBom = false;

        std::shared_ptr<BTConfig> m_pCfg;
    };
}
