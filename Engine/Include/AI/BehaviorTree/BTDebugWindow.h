#pragma once

#include "BTDebug.h"
#include "BTTreeEdit.h"

#include <string>
#include <unordered_map>
#include <vector>

// 행동트리를 들여다보는 **별도 창**. 언리얼 BT 디버거가 따로 뜨는 것과 같은
// 자리다.
//
// 게임 화면에 겹쳐 그리지 않는 이유가 셋이다.
//   - 펼친 일꾼 트리는 잎이 쉰이라 1280 폭에 열여섯 칸밖에 안 들어간다.
//     창은 원하는 만큼 넓히면 된다.
//   - 끌어서 옮기고 휠로 확대·축소하려면 화면 좌표가 아니라 제 좌표계가
//     있어야 한다.
//   - 엔진 UI(Panel/Text)는 글꼴 크기가 고정이라 확대가 안 되고, 노드마다
//     위젯을 미리 잡아두어야 해서 트리가 커지면 그만큼 늘려야 한다.
//
// 그리기는 GDI 다. 디버그 창이라 성능이 문제되지 않고, DrawText 가 잘림
// 표시(...)와 세로 가운데 맞춤을 공짜로 해준다.
//
// 보기만 하는 창이 아니다 — 우클릭으로 노드를 더하고 지우고 속성을 고친다.
// 고친 결과는 곧바로 트리 파일에 적히고 트리가 다시 읽힌다. 화면에 보이는
// 것은 여전히 실행 중인 트리의 스냅샷이므로, 편집은 언제나 "스냅샷의 노드
// → 그 노드가 파일에서 차지한 구간" 을 거쳐 원문 위에서 일어난다
// (BTNode::GetSourceBegin, BTTreeSource).

namespace Engine
{
    class BehaviorTreeComponent;

    class ENGINE_DLL BTDebugWindow
    {
    public:
        static BTDebugWindow& Get();

        BTDebugWindow(const BTDebugWindow&) = delete;
        BTDebugWindow& operator=(const BTDebugWindow&) = delete;

        // 열고 닫기. 닫아도 창은 살아 있다 — 확대 배율과 민 자리를 지킨다.
        void Toggle();
        void Close();
        bool IsOpen() const;

        // 매 프레임 부른다. pComponent 가 nullptr 이면 "고른 것이 없다" 고
        // 적는다 — 창을 닫지는 않는다.
        void Update(BehaviorTreeComponent* pComponent, const std::string& strSubject);

    private:
        BTDebugWindow() = default;
        ~BTDebugWindow();

        bool EnsureWindow();
        void Layout();
        void Paint(HDC hDC, const RECT& tClient);
        void FitToWindow();
        // 활성 노드(없으면 뿌리)를 1:1 로 화면 가운데에 놓는다.
        void CenterOnActive();

        // 화면 좌표가 어느 노드 상자 안인가. 없으면 -1.
        int  HitTest(int iX, int iY) const;
        bool NodeScreenRect(int iNode, RECT& tOut) const;

        // 상자 안의 줄 차례 (데코레이터… 본체 … 서비스). 그리는 순서와
        // 같아야 집는 것이 눈에 보이는 것과 맞는다.
        void RowsOfNode(int iNode, std::vector<int>& vecOut) const;
        // 화면 좌표가 어느 노드의 어느 줄인가. m_vecRows 의 색인을 준다.
        int  HitTestRow(int iX, int iY, int& iNodeOut) const;

        // ---- 편집 -----------------------------------------------------------
        // 줄에 해당하는 엔진 노드. 서브트리(인스턴스 0 이 아닌 것)는 다른
        // 파일이라 여기서 고치지 않는다 — nullptr 을 준다.
        const BTNode* NodeOfRow(int iRow) const;

        void ShowContextMenu(int iX, int iY);
        // 트리 파일을 디스크에서 다시 읽어 붙든다.
        bool EnsureSource();
        void ReportError(const std::string& strWhat, const std::string& strError);

        // 새 노드 하나의 JSON 조각을 사람에게 물어 만든다. 취소하면 false.
        bool AskSnippet(const BehaviorTreeManager::NODE_TYPE& tType, std::string& strSnippet);
        // 있는 노드의 속성을 고쳐 원문에 반영한다 (저장은 부르는 쪽에서).
        bool EditNodeProperties(uint32_t uNodeBegin, const BTDebugRow& tRow,
                                const BTNode* pNode);
        // BB_KEY 칸의 고를 거리를 지금 트리의 블랙보드에서 채운다.
        void FillBlackboardKeys(std::vector<BTNodeProperty>& vecProps) const;

        // 손으로 옮긴 자리를 트리 파일 옆에 적어두고 다시 읽는다.
        //
        // 트리 파일(.bt.json)에 되쓰지 않는다. 그것은 사람이 손으로 쓰고
        // "왜 이 순서인가" 를 주석으로 적어둔 파일인데, 되쓰려면 JSON 을
        // 다시 써야 하고 그러면 주석이 통째로 날아간다. 언리얼이 자리를
        // 에셋에 넣을 수 있는 것은 그 에셋이 손으로 고치는 텍스트가 아니라서다.
        std::string LayoutPath() const;
        void        LoadLayout();
        void        SaveLayout() const;
        void ZoomAt(int iMouseX, int iMouseY, float fFactor);

        static LRESULT __stdcall WndProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam);

        // 레이아웃 한 번이 만들어내는 노드 하나. 좌표는 확대 전의 그래프
        // 좌표계이고, 그리는 순간에만 배율과 민 자리가 곱해진다.
        struct NODE
        {
            int   iRow    = -1;
            int   iParent = -1;
            int   iDepth  = 0;
            int   iDec    = 0;   // 본체 위에 쌓이는 데코레이터 줄
            int   iSvc    = 0;   // 본체 아래에 붙는 서비스 줄
            float fCol    = 0.f;
            float fX      = 0.f; // 상자 가운데
            float fTop    = 0.f;
        };

        HWND   m_hWnd  = nullptr;
        HFONT  m_hFont = nullptr;
        int    m_iFontPx = 0;

        std::vector<BTDebugRow> m_vecRows;
        std::vector<NODE>       m_vecNodes;
        std::string             m_strSubject;

        float m_fGraphW = 0.f;
        float m_fGraphH = 0.f;

        float m_fZoom = 1.f;
        float m_fPanX = 0.f;
        float m_fPanY = 0.f;

        bool  m_bDragging = false;
        int   m_iDragX    = 0;
        int   m_iDragY    = 0;
        // 끌고 있는 노드. -1 이면 화면을 미는 중이다 (빈 곳에서 시작한 드래그).
        int   m_iDragNode = -1;

        // 손으로 옮긴 자리. 키는 (인스턴스 << 16 | ExecutionIndex) 이고,
        // 여기 없는 노드는 자동 배치를 그대로 따른다.
        struct XY { float x = 0.f; float y = 0.f; };
        std::unordered_map<unsigned int, XY> m_mapMoved;

        // 지금 들여다보는 트리의 원본 파일. 바뀌면 배치를 다시 읽는다.
        std::string m_strTreePath;
        // 이번 프레임의 뿌리 트리. 편집이 노드를 되찾는 데 쓴다.
        const BehaviorTree* m_pTree = nullptr;
        // 편집 중인 트리 파일의 원문. 편집할 때만 채워진다.
        BTTreeSource m_tSource;
        // 처음 열렸을 때 한 번 화면에 맞춘다.
        bool  m_bFitPending = true;
    };
}
