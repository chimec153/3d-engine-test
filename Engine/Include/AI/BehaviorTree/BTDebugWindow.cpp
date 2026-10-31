#include "BTDebugWindow.h"
#include "BehaviorTreeComponent.h"
#include "BehaviorTree.h"
#include "BehaviorTreeManager.h"
#include "BTPropertyDialog.h"

#include <cstdio>

#include <algorithm>
#include <windowsx.h>

#pragma comment(lib, "gdi32.lib")

// 포팅 6단계 — 디버그 뷰의 창.
//
// 실행에는 아무것도 보태지 않는다. DescribeTree 가 내놓은 줄을 상자와 선으로
// 눕혀 그리는 것이 전부다.
//
// 메시지는 따로 펌프하지 않는다. Window::Run 의 PeekMessage 가 스레드 전체를
// 훑으므로 이 창의 메시지도 그 루프에서 이 WndProc 으로 배달된다.

namespace Engine
{
    namespace BTDbgWin
    {
        const TCHAR* kClassName = TEXT("EngineBTDebugWindow");

        // 확대 전의 그래프 좌표계 치수.
        constexpr float kNodeW = 152.f;
        constexpr float kRowH  = 21.f;
        constexpr float kGapX  = 16.f;
        constexpr float kGapY  = 52.f;
        constexpr float kPad   = 40.f;

        constexpr float kZoomMin = 0.25f;
        constexpr float kZoomMax = 3.0f;

        // 우클릭 메뉴의 명령 번호. 타입을 고르는 갈래는 "밑번호 + 타입
        // 목록에서의 자리" 다 — 게임이 노드를 더 등록해도 여기는 그대로다.
        constexpr int kCmdProperties = 1;
        constexpr int kCmdDelete     = 2;
        constexpr int kCmdAddChild   = 1000;
        constexpr int kCmdAddBefore  = 2000;
        constexpr int kCmdAddAfter   = 3000;
        constexpr int kCmdAddDecor   = 4000;
        constexpr int kCmdAddService = 5000;

        // 언리얼 BT 에디터의 배색. 노드 종류가 색이고, 지금 무슨 일이
        // 벌어지는가는 테두리와 밝기다.
        const COLORREF kBack      = RGB( 18,  20,  26);
        const COLORREF kComposite = RGB( 57,  80, 110);
        const COLORREF kTask      = RGB( 88,  64, 120);
        const COLORREF kDecor     = RGB( 34,  58,  84);
        const COLORREF kDecorOn   = RGB( 55, 106, 156);
        const COLORREF kService   = RGB( 29,  78,  66);
        const COLORREF kServiceOn = RGB( 46, 138, 112);

        const COLORREF kEdge      = RGB( 58,  63,  74);
        const COLORREF kEdgePath  = RGB(180, 112,  26);
        const COLORREF kEdgeAct   = RGB(255, 155,  33);
        const COLORREF kWire      = RGB( 84,  90, 104);
        const COLORREF kWireOn    = RGB(255, 155,  33);

        const COLORREF kTxtOn     = RGB(242, 244, 248);
        const COLORREF kTxtDim    = RGB(150, 156, 168);
        const COLORREF kTxtHint   = RGB(110, 116, 128);

        std::wstring Widen(const std::string& str)
        {
            std::wstring strOut;
            strOut.reserve(str.size());
            for (char c : str)
                strOut += static_cast<wchar_t>(static_cast<unsigned char>(c));
            return strOut;
        }

        void FillBox(HDC hDC, const RECT& tRect, COLORREF uColor)
        {
            HBRUSH hBrush = ::CreateSolidBrush(uColor);
            ::FillRect(hDC, &tRect, hBrush);
            ::DeleteObject(hBrush);
        }
    }

    // ---- 수명 -------------------------------------------------------------

    BTDebugWindow& BTDebugWindow::Get()
    {
        static BTDebugWindow s_tWindow;
        return s_tWindow;
    }

    BTDebugWindow::~BTDebugWindow()
    {
        if (m_hFont)
            ::DeleteObject(m_hFont);
    }

    bool BTDebugWindow::EnsureWindow()
    {
        if (m_hWnd)
            return true;

        HINSTANCE hInst = ::GetModuleHandle(nullptr);

        static bool s_bRegistered = false;
        if (!s_bRegistered)
        {
            WNDCLASSEX tClass = {};
            tClass.cbSize        = sizeof(tClass);
            tClass.style         = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
            tClass.lpfnWndProc   = &BTDebugWindow::WndProc;
            tClass.hInstance     = hInst;
            tClass.hCursor       = ::LoadCursor(nullptr, IDC_ARROW);
            // 배경 브러시를 두지 않는다 — WM_ERASEBKGND 를 우리가 먹고
            // 뒷그림까지 한 번에 그리므로 깜빡이지 않는다.
            tClass.hbrBackground = nullptr;
            tClass.lpszClassName = BTDbgWin::kClassName;
            if (!::RegisterClassEx(&tClass))
                return false;

            s_bRegistered = true;
        }

        m_hWnd = ::CreateWindowEx(0, BTDbgWin::kClassName, TEXT("Behavior Tree"),
                                  WS_OVERLAPPEDWINDOW,
                                  CW_USEDEFAULT, CW_USEDEFAULT, 1180, 640,
                                  nullptr, nullptr, hInst, nullptr);
        if (!m_hWnd)
            return false;

        ::SetWindowLongPtr(m_hWnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
        return true;
    }

    void BTDebugWindow::Toggle()
    {
        if (IsOpen())
        {
            Close();
            return;
        }

        if (!EnsureWindow())
            return;

        ::ShowWindow(m_hWnd, SW_SHOW);
        // 게임 창을 계속 보고 있어야 하므로 앞으로 끌어내지는 않는다.
        m_bFitPending = true;
    }

    void BTDebugWindow::Close()
    {
        if (m_hWnd)
            ::ShowWindow(m_hWnd, SW_HIDE);
    }

    bool BTDebugWindow::IsOpen() const
    {
        return m_hWnd && ::IsWindowVisible(m_hWnd) != FALSE;
    }

    // ---- 매 프레임 --------------------------------------------------------

    void BTDebugWindow::Update(BehaviorTreeComponent* pComponent, const std::string& strSubject)
    {
        if (!IsOpen())
            return;

        m_strSubject = strSubject;

        if (pComponent)
            pComponent->DescribeTree(m_vecRows);
        else
            m_vecRows.clear();

        // 다른 트리를 보게 되면 그 트리의 배치를 읽어온다.
        const BehaviorTree* pTree = pComponent ? pComponent->GetRootTree() : nullptr;
        m_pTree = pTree;
        const std::string strPath = pTree ? pTree->GetSourcePath() : std::string();
        if (strPath != m_strTreePath)
        {
            m_strTreePath = strPath;
            m_mapMoved.clear();
            LoadLayout();
        }

        Layout();

        if (m_bFitPending && m_fGraphW > 0.f)
        {
            CenterOnActive();
            m_bFitPending = false;
        }

        // 제목에 지금 무엇을 하고 있는지 적는다 — 창 목록에서도 읽힌다.
        std::string strTitle = "Behavior Tree - " + strSubject;
        if (pComponent && !pComponent->GetActiveTaskName().empty())
            strTitle += "  [" + pComponent->GetActiveTaskName() + "]";
        ::SetWindowText(m_hWnd, BTDbgWin::Widen(strTitle).c_str());

        ::InvalidateRect(m_hWnd, nullptr, FALSE);
    }

    // ---- 자리 잡기 --------------------------------------------------------
    // GameHud 에 있던 것과 같은 셈이다: 잎을 왼쪽부터 한 칸씩, 부모는 제
    // 자식들의 가운데, 층마다 가장 높은 상자에 맞춤. 노드가 DFS 전위 순서로
    // 들어오므로 잎이 나온 차례가 곧 왼쪽부터의 차례이고, 그 순서가 곧
    // 우선순위다.

    void BTDebugWindow::Layout()
    {
        m_vecNodes.clear();
        m_fGraphW = 0.f;
        m_fGraphH = 0.f;

        const int iTotal = static_cast<int>(m_vecRows.size());
        if (iTotal == 0)
            return;

        std::vector<int> vecRowToNode(iTotal, -1);

        for (int i = 0; i < iTotal; ++i)
        {
            // 노드 줄은 자기 자신을 가리킨다.
            if (m_vecRows[i].iNode != static_cast<uint16_t>(i))
                continue;

            vecRowToNode[i] = static_cast<int>(m_vecNodes.size());

            NODE tNode;
            tNode.iRow   = i;
            tNode.iDepth = m_vecRows[i].iDepth;
            m_vecNodes.push_back(tNode);
        }

        const int iNodeCount = static_cast<int>(m_vecNodes.size());
        if (iNodeCount == 0)
            return;

        for (int i = 0; i < iNodeCount; ++i)
        {
            const uint16_t iParentRow = m_vecRows[m_vecNodes[i].iRow].iParent;
            m_vecNodes[i].iParent = (iParentRow < iTotal) ? vecRowToNode[iParentRow] : -1;
        }

        for (int i = 0; i < iTotal; ++i)
        {
            const BTDebugRow& tRow = m_vecRows[i];
            if (tRow.iNode >= iTotal || tRow.iNode == static_cast<uint16_t>(i))
                continue;

            const int iOwner = vecRowToNode[tRow.iNode];
            if (iOwner < 0)
                continue;

            if (tRow.eKind == BTDebugRow::KIND::DECORATOR)    ++m_vecNodes[iOwner].iDec;
            else if (tRow.eKind == BTDebugRow::KIND::SERVICE) ++m_vecNodes[iOwner].iSvc;
        }

        // ---- 가로 ---------------------------------------------------------
        std::vector<bool> vecLeaf(iNodeCount, true);
        for (int i = 0; i < iNodeCount; ++i)
        {
            if (m_vecNodes[i].iParent >= 0)
                vecLeaf[m_vecNodes[i].iParent] = false;
        }

        int iLeafCount = 0;
        for (int i = 0; i < iNodeCount; ++i)
        {
            if (vecLeaf[i])
                m_vecNodes[i].fCol = static_cast<float>(iLeafCount++);
        }

        // 뒤에서부터 오면 자식이 이미 정해져 있다 (전위 순회의 역순).
        for (int i = iNodeCount - 1; i >= 0; --i)
        {
            if (vecLeaf[i])
                continue;

            float fSum  = 0.f;
            int   iKids = 0;
            for (int j = 0; j < iNodeCount; ++j)
            {
                if (m_vecNodes[j].iParent != i)
                    continue;
                fSum += m_vecNodes[j].fCol;
                ++iKids;
            }
            m_vecNodes[i].fCol = iKids > 0 ? fSum / iKids : 0.f;
        }

        const float fPitch = BTDbgWin::kNodeW + BTDbgWin::kGapX;
        for (int i = 0; i < iNodeCount; ++i)
            m_vecNodes[i].fX = BTDbgWin::kPad + m_vecNodes[i].fCol * fPitch + BTDbgWin::kNodeW * 0.5f;

        m_fGraphW = BTDbgWin::kPad * 2.f + (iLeafCount > 0
                  ? iLeafCount * fPitch - BTDbgWin::kGapX : BTDbgWin::kNodeW);

        // ---- 세로 ---------------------------------------------------------
        int iMaxDepth = 0;
        for (int i = 0; i < iNodeCount; ++i)
            iMaxDepth = (std::max)(iMaxDepth, m_vecNodes[i].iDepth);

        std::vector<float> vecLevelH(iMaxDepth + 1, 0.f);
        for (int i = 0; i < iNodeCount; ++i)
        {
            const float fH = (m_vecNodes[i].iDec + 1 + m_vecNodes[i].iSvc) * BTDbgWin::kRowH;
            vecLevelH[m_vecNodes[i].iDepth] = (std::max)(vecLevelH[m_vecNodes[i].iDepth], fH);
        }

        std::vector<float> vecLevelTop(iMaxDepth + 1, 0.f);
        float fY = BTDbgWin::kPad;
        for (int d = 0; d <= iMaxDepth; ++d)
        {
            vecLevelTop[d] = fY;
            fY += vecLevelH[d] + BTDbgWin::kGapY;
        }
        m_fGraphH = fY - BTDbgWin::kGapY + BTDbgWin::kPad;

        for (int i = 0; i < iNodeCount; ++i)
            m_vecNodes[i].fTop = vecLevelTop[m_vecNodes[i].iDepth];

        // 손으로 옮긴 노드는 자동 배치를 덮어쓴다. 자식은 따라가지 않는다 —
        // 언리얼과 같이 상자만 움직이고 선이 늘어난다.
        if (!m_mapMoved.empty())
        {
            for (int i = 0; i < iNodeCount; ++i)
            {
                const BTDebugRow& tRow = m_vecRows[m_vecNodes[i].iRow];
                const unsigned int uKey =
                    (static_cast<unsigned int>(tRow.iInstance) << 16) | tRow.iExecution;

                auto it = m_mapMoved.find(uKey);
                if (it == m_mapMoved.end())
                    continue;

                m_vecNodes[i].fX   = it->second.x;
                m_vecNodes[i].fTop = it->second.y;
            }

            // 옮긴 노드가 밖으로 나갔을 수 있다 — 전체 보기(F)가 그것까지
            // 담도록 넓이를 다시 잰다.
            for (int i = 0; i < iNodeCount; ++i)
            {
                const float fRight = m_vecNodes[i].fX + BTDbgWin::kNodeW * 0.5f + BTDbgWin::kPad;
                const float fBottom = m_vecNodes[i].fTop
                    + (m_vecNodes[i].iDec + 1 + m_vecNodes[i].iSvc) * BTDbgWin::kRowH
                    + BTDbgWin::kPad;
                if (fRight > m_fGraphW)  m_fGraphW = fRight;
                if (fBottom > m_fGraphH) m_fGraphH = fBottom;
            }
        }
    }

    // ---- 노드 집기 --------------------------------------------------------

    bool BTDebugWindow::NodeScreenRect(int iNode, RECT& tOut) const
    {
        if (iNode < 0 || iNode >= static_cast<int>(m_vecNodes.size()))
            return false;

        const NODE& tNode = m_vecNodes[iNode];
        const float fLeft = tNode.fX - BTDbgWin::kNodeW * 0.5f;
        const float fH    = (tNode.iDec + 1 + tNode.iSvc) * BTDbgWin::kRowH;

        tOut.left   = static_cast<int>(fLeft * m_fZoom + m_fPanX);
        tOut.top    = static_cast<int>(tNode.fTop * m_fZoom + m_fPanY);
        tOut.right  = static_cast<int>((fLeft + BTDbgWin::kNodeW) * m_fZoom + m_fPanX);
        tOut.bottom = static_cast<int>((tNode.fTop + fH) * m_fZoom + m_fPanY);
        return true;
    }

    int BTDebugWindow::HitTest(int iX, int iY) const
    {
        // 뒤에서부터 본다 — 겹쳤으면 나중에 그려진(위에 있는) 것을 집는다.
        for (int i = static_cast<int>(m_vecNodes.size()); i-- > 0; )
        {
            RECT tBox = {};
            if (!NodeScreenRect(i, tBox))
                continue;

            if (iX >= tBox.left && iX <= tBox.right && iY >= tBox.top && iY <= tBox.bottom)
                return i;
        }
        return -1;
    }

    // 상자 안의 줄 차례. Paint 가 그리는 차례와 **같아야** 한다 —
    // 데코레이터가 위, 본체, 서비스가 아래다.
    void BTDebugWindow::RowsOfNode(int iNode, std::vector<int>& vecOut) const
    {
        vecOut.clear();

        if (iNode < 0 || iNode >= static_cast<int>(m_vecNodes.size()))
            return;

        const int iTotal = static_cast<int>(m_vecRows.size());
        const int iSelf  = m_vecNodes[iNode].iRow;

        for (int r = 0; r < iTotal; ++r)
        {
            if (m_vecRows[r].eKind == BTDebugRow::KIND::DECORATOR
                && m_vecRows[r].iNode == static_cast<uint16_t>(iSelf))
                vecOut.push_back(r);
        }

        vecOut.push_back(iSelf);

        for (int r = 0; r < iTotal; ++r)
        {
            if (m_vecRows[r].eKind == BTDebugRow::KIND::SERVICE
                && m_vecRows[r].iNode == static_cast<uint16_t>(iSelf))
                vecOut.push_back(r);
        }
    }

    int BTDebugWindow::HitTestRow(int iX, int iY, int& iNodeOut) const
    {
        iNodeOut = HitTest(iX, iY);
        if (iNodeOut < 0)
            return -1;

        RECT tBox = {};
        if (!NodeScreenRect(iNodeOut, tBox))
            return -1;

        std::vector<int> vecRows;
        RowsOfNode(iNodeOut, vecRows);
        if (vecRows.empty())
            return -1;

        const float fRowH = BTDbgWin::kRowH * m_fZoom;
        int iSlot = (fRowH > 0.f)
            ? static_cast<int>(static_cast<float>(iY - tBox.top) / fRowH) : 0;

        iSlot = (std::max)(0, (std::min)(static_cast<int>(vecRows.size()) - 1, iSlot));
        return vecRows[iSlot];
    }

    // ---- 편집 ---------------------------------------------------------------
    // 화면에 있는 것은 실행 중인 트리의 스냅샷이고, 고치는 것은 트리 파일의
    // 텍스트다. 둘을 잇는 것은 노드가 들고 있는 원문 구간 하나뿐이다.

    const BTNode* BTDebugWindow::NodeOfRow(int iRow) const
    {
        if (!m_pTree || iRow < 0 || iRow >= static_cast<int>(m_vecRows.size()))
            return nullptr;

        // 서브트리는 제 파일에서 고쳐야 한다. 여기서 손대면 부모 트리
        // 파일의 엉뚱한 자리를 자른다 — 구간은 파일마다 따로 세므로.
        if (m_vecRows[iRow].iInstance != 0)
            return nullptr;

        return m_pTree->NodeByExecutionIndex(m_vecRows[iRow].iExecution);
    }

    bool BTDebugWindow::EnsureSource()
    {
        if (!m_pTree || m_pTree->GetSourcePath().empty())
            return false;

        // 늘 디스크에서 다시 읽는다. 노드가 들고 있는 구간은 이 파일을
        // 읽었을 때의 것이라, 그 사이에 파일이 밖에서 바뀌었으면 엉뚱한
        // 자리를 자르게 된다 — 다시 읽어두면 그때는 노드를 못 찾아 거절한다.
        std::string strError;
        if (!m_tSource.Load(m_pTree->GetSourcePath(), strError))
        {
            ReportError("cannot read the tree file", strError);
            return false;
        }
        return true;
    }

    void BTDebugWindow::ReportError(const std::string& strWhat, const std::string& strError)
    {
        const std::wstring str = BTDbgWin::Widen(strWhat + "\n\n" + strError);
        ::MessageBox(m_hWnd, str.c_str(), TEXT("Behavior Tree"), MB_OK | MB_ICONERROR);
    }

    void BTDebugWindow::FillBlackboardKeys(std::vector<BTNodeProperty>& vecProps) const
    {
        if (!m_pTree)
            return;

        const BlackboardData& tData = m_pTree->BBData();

        std::vector<std::string> vecKeys;
        for (size_t i = 0; i < tData.KeyCount(); ++i)
            vecKeys.push_back(tData.GetKeyName(static_cast<BBKey>(i)));

        for (BTNodeProperty& tProp : vecProps)
        {
            if (tProp.eType == BTNodeProperty::TYPE::BB_KEY)
                tProp.vecChoices = vecKeys;
        }
    }

    bool BTDebugWindow::AskSnippet(const BehaviorTreeManager::NODE_TYPE& tType,
                                   std::string& strSnippet)
    {
        BehaviorTreeManager::NODE_KIND eKind = tType.eKind;
        std::vector<BTNodeProperty>    vecProps;
        if (!BehaviorTreeManager::DescribeNodeType(tType.strName, eKind, vecProps))
            return false;

        FillBlackboardKeys(vecProps);

        std::vector<BTPropertyDialog::FIELD> vecFields;
        for (const BTNodeProperty& tProp : vecProps)
        {
            BTPropertyDialog::FIELD tField;
            tField.tProp    = tProp;
            tField.strValue = tProp.strDefault;
            vecFields.push_back(std::move(tField));
        }

        if (!BTPropertyDialog::Run(m_hWnd, "New " + tType.strName, vecFields))
            return false;

        std::vector<std::string> vecValues;
        for (const BTPropertyDialog::FIELD& tField : vecFields)
            vecValues.push_back(tField.strValue);

        strSnippet = BTTreeSource::MakeSnippet(tType.strName, vecProps, vecValues, eKind);
        return true;
    }

    bool BTDebugWindow::EditNodeProperties(uint32_t uNodeBegin, const BTDebugRow& tRow,
                                           const BTNode* pNode)
    {
        std::vector<BTNodeProperty> vecProps;
        pNode->DescribeProperties(vecProps);
        FillBlackboardKeys(vecProps);

        std::vector<BTPropertyDialog::FIELD> vecFields;
        for (const BTNodeProperty& tProp : vecProps)
        {
            BTPropertyDialog::FIELD tField;
            tField.tProp = tProp;
            // 파일에 적혀 있는 그대로를 보여준다. 노드가 들고 있는 값은
            // Configure 가 손본 뒤라(이름이 대표적이다 — Blackboard 는
            // "키 op" 로 갈아치운다) 그것을 되쓰면 파일이 달라진다.
            if (!m_tSource.ReadProperty(uNodeBegin, tProp.strKey, tField.strValue))
                tField.strValue.clear();

            vecFields.push_back(std::move(tField));
        }

        if (!BTPropertyDialog::Run(m_hWnd, tRow.strName + " - properties", vecFields))
            return false;

        std::string strError;
        for (const BTPropertyDialog::FIELD& tField : vecFields)
        {
            // 빈 칸은 "적지 않는다" 는 뜻이다 — 지워야 기본값으로 돌아간다.
            const bool bOk = tField.strValue.empty()
                ? m_tSource.RemoveProperty(uNodeBegin, tField.tProp.strKey, strError)
                : m_tSource.SetProperty(uNodeBegin, tField.tProp.strKey,
                                        BTTreeSource::EncodeValue(tField.tProp,
                                                                  tField.strValue),
                                        strError);
            if (!bOk)
            {
                ReportError("could not change that property", strError);
                return false;
            }
        }

        return true;
    }

    void BTDebugWindow::ShowContextMenu(int iX, int iY)
    {
        int       iNode = -1;
        const int iRow  = HitTestRow(iX, iY, iNode);
        if (iRow < 0)
            return;

        const BTDebugRow& tRow = m_vecRows[iRow];

        if (tRow.iInstance != 0)
        {
            ::MessageBox(m_hWnd,
                         TEXT("This node lives in a subtree file. Select a unit that runs ")
                         TEXT("that tree to edit it."),
                         TEXT("Behavior Tree"), MB_OK | MB_ICONINFORMATION);
            return;
        }

        const BTNode* pNode = NodeOfRow(iRow);
        if (!pNode)
            return;

        const bool bAux = (tRow.eKind == BTDebugRow::KIND::DECORATOR
                        || tRow.eKind == BTDebugRow::KIND::SERVICE);
        // 뿌리는 지울 수도, 형제를 둘 수도 없다. 데코레이터도 못 단다 —
        // 데코레이터는 부모가 자식으로 들어가는 문에 거는 것이라 로더가
        // 뿌리의 "decorators" 는 아예 읽지 않는다.
        const bool bRoot = !bAux && (pNode->GetParentNode() == nullptr);

        const std::vector<BehaviorTreeManager::NODE_TYPE> vecTypes =
            BehaviorTreeManager::ListNodeTypesByKind();

        HMENU hMenu = ::CreatePopupMenu();
        if (!hMenu)
            return;

        const auto AddTypes = [&](const TCHAR* szLabel, int iBase,
                                  BehaviorTreeManager::NODE_KIND eFirst,
                                  BehaviorTreeManager::NODE_KIND eSecond)
        {
            HMENU hSub = ::CreatePopupMenu();
            bool  bAny = false;

            for (int iPass = 0; iPass < 2; ++iPass)
            {
                const BehaviorTreeManager::NODE_KIND eWant = (iPass == 0) ? eFirst : eSecond;
                if (iPass == 1 && eSecond == eFirst)
                    break;

                bool bGroup = false;
                for (size_t i = 0; i < vecTypes.size(); ++i)
                {
                    if (vecTypes[i].eKind != eWant)
                        continue;

                    // 복합과 태스크를 줄 하나로 가른다 — 목록만으로는
                    // 어느 것이 자식을 가질 수 있는지 알 수 없다.
                    if (!bGroup && bAny)
                        ::AppendMenu(hSub, MF_SEPARATOR, 0, nullptr);

                    bGroup = true;
                    bAny   = true;
                    ::AppendMenu(hSub, MF_STRING,
                                 static_cast<UINT_PTR>(iBase + static_cast<int>(i)),
                                 BTDbgWin::Widen(vecTypes[i].strName).c_str());
                }
            }

            if (!bAny)
            {
                ::DestroyMenu(hSub);
                return;
            }

            ::AppendMenu(hMenu, MF_POPUP, reinterpret_cast<UINT_PTR>(hSub), szLabel);
        };

        using KIND = BehaviorTreeManager::NODE_KIND;

        if (bAux)
        {
            ::AppendMenu(hMenu, MF_STRING, BTDbgWin::kCmdProperties, TEXT("Properties..."));
            ::AppendMenu(hMenu, MF_SEPARATOR, 0, nullptr);
            ::AppendMenu(hMenu, MF_STRING, BTDbgWin::kCmdDelete,
                         tRow.eKind == BTDebugRow::KIND::DECORATOR
                             ? TEXT("Delete decorator") : TEXT("Delete service"));
        }
        else
        {
            if (tRow.eKind == BTDebugRow::KIND::COMPOSITE)
                AddTypes(TEXT("Add child"), BTDbgWin::kCmdAddChild, KIND::COMPOSITE, KIND::TASK);

            if (!bRoot)
            {
                AddTypes(TEXT("Add sibling before"), BTDbgWin::kCmdAddBefore, KIND::COMPOSITE, KIND::TASK);
                AddTypes(TEXT("Add sibling after"),  BTDbgWin::kCmdAddAfter,  KIND::COMPOSITE, KIND::TASK);
                AddTypes(TEXT("Add decorator"),      BTDbgWin::kCmdAddDecor,  KIND::DECORATOR, KIND::DECORATOR);
            }

            AddTypes(TEXT("Add service"), BTDbgWin::kCmdAddService, KIND::SERVICE, KIND::SERVICE);

            ::AppendMenu(hMenu, MF_SEPARATOR, 0, nullptr);
            ::AppendMenu(hMenu, MF_STRING, BTDbgWin::kCmdProperties, TEXT("Properties..."));
            if (!bRoot)
                ::AppendMenu(hMenu, MF_STRING, BTDbgWin::kCmdDelete, TEXT("Delete node and its branch"));
        }

        POINT tPoint = { iX, iY };
        ::ClientToScreen(m_hWnd, &tPoint);

        const int iCmd = static_cast<int>(::TrackPopupMenu(
            hMenu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_RIGHTBUTTON,
            tPoint.x, tPoint.y, 0, m_hWnd, nullptr));

        ::DestroyMenu(hMenu);
        if (iCmd <= 0)
            return;

        // 저장하고 나면 pNode 는 낡은 트리를 가리키게 된다. 그 뒤로 필요한
        // 것은 이 구간 하나뿐이라 지금 떠둔다 (편집창은 저장 전에 뜬다).
        const uint32_t uNodeBegin = pNode->GetSourceBegin();

        if (!EnsureSource())
            return;

        const std::string strBefore = m_tSource.Text();
        std::string       strError;
        bool              bOk = false;

        if (iCmd == BTDbgWin::kCmdProperties)
        {
            if (!EditNodeProperties(uNodeBegin, tRow, pNode))
                return;

            bOk = true;
        }
        else if (iCmd == BTDbgWin::kCmdDelete)
        {
            const std::wstring strAsk =
                BTDbgWin::Widen("Delete \"" + tRow.strName + "\" and everything under it?");
            if (::MessageBox(m_hWnd, strAsk.c_str(), TEXT("Behavior Tree"),
                             MB_YESNO | MB_ICONQUESTION) != IDYES)
                return;

            bOk = m_tSource.DeleteNode(uNodeBegin, strError);
        }
        else
        {
            int iBase = 0;
            if      (iCmd >= BTDbgWin::kCmdAddService) iBase = BTDbgWin::kCmdAddService;
            else if (iCmd >= BTDbgWin::kCmdAddDecor)   iBase = BTDbgWin::kCmdAddDecor;
            else if (iCmd >= BTDbgWin::kCmdAddAfter)   iBase = BTDbgWin::kCmdAddAfter;
            else if (iCmd >= BTDbgWin::kCmdAddBefore)  iBase = BTDbgWin::kCmdAddBefore;
            else if (iCmd >= BTDbgWin::kCmdAddChild)   iBase = BTDbgWin::kCmdAddChild;
            else                             return;

            const size_t iIndex = static_cast<size_t>(iCmd - iBase);
            if (iIndex >= vecTypes.size())
                return;

            std::string strSnippet;
            if (!AskSnippet(vecTypes[iIndex], strSnippet))
                return;

            if (iBase == BTDbgWin::kCmdAddChild)
                bOk = m_tSource.InsertIntoArray(uNodeBegin, "children", strSnippet, strError);
            else if (iBase == BTDbgWin::kCmdAddDecor)
                bOk = m_tSource.InsertIntoArray(uNodeBegin, "decorators", strSnippet, strError);
            else if (iBase == BTDbgWin::kCmdAddService)
                bOk = m_tSource.InsertIntoArray(uNodeBegin, "services", strSnippet, strError);
            else
                bOk = m_tSource.InsertSibling(uNodeBegin, strSnippet,
                                              iBase == BTDbgWin::kCmdAddAfter, strError);
        }

        if (!bOk)
        {
            ReportError("could not edit the tree file", strError);
            return;
        }

        // 아무것도 안 바뀌었으면 저장하지 않는다 — 저장은 트리를 다시
        // 읽는 일이고, 그러면 이 트리로 도는 유닛이 전부 하던 일을 놓는다.
        if (m_tSource.Text() == strBefore)
            return;

        if (!m_tSource.SaveAndReload(strError))
        {
            // 파일은 이미 되돌려졌다. 무엇이 잘못됐는지만 보여준다.
            ReportError("the edited tree did not load, so the file was put back",
                        strError);
            return;
        }

        // 손으로 옮겨둔 자리는 ExecutionIndex 를 키로 하는데, 노드를 더하거나
        // 지우면 그 번호가 통째로 밀린다. 자동 배치로 돌려두는 것이
        // 엉뚱한 노드가 남의 자리에 앉는 것보다 낫다.
        m_mapMoved.clear();
        SaveLayout();

        ::InvalidateRect(m_hWnd, nullptr, FALSE);
    }

    // ---- 배치 저장 · 불러오기 ----------------------------------------------

    std::string BTDebugWindow::LayoutPath() const
    {
        if (m_strTreePath.empty())
            return {};

        return m_strTreePath + ".layout.txt";
    }

    void BTDebugWindow::LoadLayout()
    {
        const std::string strPath = LayoutPath();
        if (strPath.empty())
            return;

        FILE* pFile = nullptr;
        if (::fopen_s(&pFile, strPath.c_str(), "rt") != 0 || !pFile)
            return;

        char szLine[512];
        while (::fgets(szLine, sizeof(szLine), pFile))
        {
            if (szLine[0] == '#' || szLine[0] == '\n')
                continue;

            unsigned int uInstance = 0, uExec = 0;
            float fX = 0.f, fY = 0.f;
            if (::sscanf_s(szLine, "%u %u %f %f", &uInstance, &uExec, &fX, &fY) != 4)
                continue;

            XY tPos;
            tPos.x = fX;
            tPos.y = fY;
            m_mapMoved[(uInstance << 16) | uExec] = tPos;
        }

        ::fclose(pFile);
    }

    void BTDebugWindow::SaveLayout() const
    {
        const std::string strPath = LayoutPath();
        if (strPath.empty())
            return;

        FILE* pFile = nullptr;
        if (::fopen_s(&pFile, strPath.c_str(), "wt") != 0 || !pFile)
            return;

        std::fprintf(pFile,
            "# behaviour tree node layout\n"
            "# %s\n"
            "# instance execIndex x y  (name is a comment - the index is the key)\n",
            m_strTreePath.c_str());

        for (const NODE& tNode : m_vecNodes)
        {
            const BTDebugRow& tRow = m_vecRows[tNode.iRow];
            const unsigned int uKey =
                (static_cast<unsigned int>(tRow.iInstance) << 16) | tRow.iExecution;

            if (m_mapMoved.find(uKey) == m_mapMoved.end())
                continue;

            std::fprintf(pFile, "%u %u %.1f %.1f  # %s\n",
                         static_cast<unsigned int>(tRow.iInstance),
                         static_cast<unsigned int>(tRow.iExecution),
                         tNode.fX, tNode.fTop, tRow.strName.c_str());
        }

        ::fclose(pFile);
    }

    // ---- 보기 -------------------------------------------------------------

    void BTDebugWindow::FitToWindow()
    {
        if (!m_hWnd || m_fGraphW <= 0.f || m_fGraphH <= 0.f)
            return;

        RECT tClient = {};
        ::GetClientRect(m_hWnd, &tClient);

        const float fW = static_cast<float>(tClient.right - tClient.left);
        const float fH = static_cast<float>(tClient.bottom - tClient.top);
        if (fW <= 0.f || fH <= 0.f)
            return;

        m_fZoom = (std::min)(fW / m_fGraphW, fH / m_fGraphH);
        m_fZoom = (std::max)(BTDbgWin::kZoomMin, (std::min)(BTDbgWin::kZoomMax, m_fZoom));

        m_fPanX = (fW - m_fGraphW * m_fZoom) * 0.5f;
        m_fPanY = (fH - m_fGraphH * m_fZoom) * 0.5f;
    }

    // 창을 열면 여기로 온다. 전체를 맞추면(FitToWindow) 잎이 쉰이라 글자가
    // 뭉개져 아무것도 못 읽는다 — 디버거를 열 때 보고 싶은 것은 지금 돌고
    // 있는 자리이지 트리의 전경이 아니다. 전경은 F 로 본다.
    void BTDebugWindow::CenterOnActive()
    {
        if (!m_hWnd || m_vecNodes.empty())
            return;

        RECT tClient = {};
        ::GetClientRect(m_hWnd, &tClient);

        const float fW = static_cast<float>(tClient.right - tClient.left);
        const float fH = static_cast<float>(tClient.bottom - tClient.top);
        if (fW <= 0.f || fH <= 0.f)
            return;

        const NODE* pTarget = &m_vecNodes[0];
        for (const NODE& tNode : m_vecNodes)
        {
            if (m_vecRows[tNode.iRow].eState == BTDebugRow::STATE::ACTIVE)
            {
                pTarget = &tNode;
                break;
            }
        }

        m_fZoom = 1.f;
        m_fPanX = fW * 0.5f - pTarget->fX * m_fZoom;
        m_fPanY = fH * 0.5f - (pTarget->fTop + BTDbgWin::kRowH) * m_fZoom;
    }

    void BTDebugWindow::ZoomAt(int iMouseX, int iMouseY, float fFactor)
    {
        const float fOld = m_fZoom;
        m_fZoom = (std::max)(BTDbgWin::kZoomMin,
                             (std::min)(BTDbgWin::kZoomMax, m_fZoom * fFactor));
        if (m_fZoom == fOld)
            return;

        // 커서 밑의 그래프 좌표가 제자리에 있도록 민 자리를 고친다 —
        // 그래야 확대가 "들여다보는" 동작이 된다.
        const float fGraphX = (static_cast<float>(iMouseX) - m_fPanX) / fOld;
        const float fGraphY = (static_cast<float>(iMouseY) - m_fPanY) / fOld;

        m_fPanX = static_cast<float>(iMouseX) - fGraphX * m_fZoom;
        m_fPanY = static_cast<float>(iMouseY) - fGraphY * m_fZoom;
    }

    // ---- 그리기 -----------------------------------------------------------

    void BTDebugWindow::Paint(HDC hDC, const RECT& tClient)
    {
        BTDbgWin::FillBox(hDC, tClient, BTDbgWin::kBack);

        const int iFontPx = (std::max)(7, static_cast<int>(13.f * m_fZoom));
        if (!m_hFont || m_iFontPx != iFontPx)
        {
            if (m_hFont)
                ::DeleteObject(m_hFont);
            m_hFont = ::CreateFont(-iFontPx, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                   DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                                   CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN,
                                   TEXT("Consolas"));
            m_iFontPx = iFontPx;
        }

        HFONT hOldFont = static_cast<HFONT>(::SelectObject(hDC, m_hFont));
        ::SetBkMode(hDC, TRANSPARENT);

        if (m_vecNodes.empty())
        {
            ::SetTextColor(hDC, BTDbgWin::kTxtDim);
            RECT tText = tClient;
            const std::wstring str = m_strSubject.empty()
                ? std::wstring(L"no behaviour tree selected")
                : BTDbgWin::Widen(m_strSubject);
            ::DrawText(hDC, str.c_str(), -1, &tText,
                       DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            ::SelectObject(hDC, hOldFont);
            return;
        }

        const auto ToX = [&](float fGraphX) { return static_cast<int>(fGraphX * m_fZoom + m_fPanX); };
        const auto ToY = [&](float fGraphY) { return static_cast<int>(fGraphY * m_fZoom + m_fPanY); };

        const int iNodeCount = static_cast<int>(m_vecNodes.size());
        const int iWireW = (std::max)(1, static_cast<int>(2.f * m_fZoom));

        // ---- 연결선 --------------------------------------------------------
        // 어두운 선을 먼저, 활성 경로를 나중에. 자식마다 부모 아래의 같은
        // 자리를 지나므로 그리는 차례가 곧 위아래다.
        for (int iPass = 0; iPass < 2; ++iPass)
        {
            HPEN hPen = ::CreatePen(PS_SOLID, iWireW,
                                    iPass == 0 ? BTDbgWin::kWire : BTDbgWin::kWireOn);
            HPEN hOldPen = static_cast<HPEN>(::SelectObject(hDC, hPen));

            for (int i = 0; i < iNodeCount; ++i)
            {
                const int iParent = m_vecNodes[i].iParent;
                if (iParent < 0)
                    continue;

                const BTDebugRow::STATE eState = m_vecRows[m_vecNodes[i].iRow].eState;
                const bool bLit = (eState == BTDebugRow::STATE::ACTIVE
                                || eState == BTDebugRow::STATE::ON_PATH);
                if (bLit != (iPass == 1))
                    continue;

                const NODE& tUp = m_vecNodes[iParent];
                const float fParentBottom =
                    tUp.fTop + (tUp.iDec + 1 + tUp.iSvc) * BTDbgWin::kRowH;
                const float fChildTop = m_vecNodes[i].fTop;
                const float fBus      = (fParentBottom + fChildTop) * 0.5f;

                ::MoveToEx(hDC, ToX(tUp.fX), ToY(fParentBottom), nullptr);
                ::LineTo(hDC, ToX(tUp.fX), ToY(fBus));
                ::LineTo(hDC, ToX(m_vecNodes[i].fX), ToY(fBus));
                ::LineTo(hDC, ToX(m_vecNodes[i].fX), ToY(fChildTop));
            }

            ::SelectObject(hDC, hOldPen);
            ::DeleteObject(hPen);
        }

        // ---- 상자와 그 안의 줄 ---------------------------------------------
        const int iTotal = static_cast<int>(m_vecRows.size());

        for (int i = 0; i < iNodeCount; ++i)
        {
            const NODE&       tNode = m_vecNodes[i];
            const BTDebugRow& tMain = m_vecRows[tNode.iRow];

            const float fLeft = tNode.fX - BTDbgWin::kNodeW * 0.5f;
            const float fH    = (tNode.iDec + 1 + tNode.iSvc) * BTDbgWin::kRowH;

            RECT tBox = { ToX(fLeft), ToY(tNode.fTop),
                          ToX(fLeft + BTDbgWin::kNodeW), ToY(tNode.fTop + fH) };

            // 화면 밖은 건너뛴다. 잎이 쉰이면 크게 확대했을 때 대부분이 밖이다.
            if (tBox.right < tClient.left || tBox.left > tClient.right
                || tBox.bottom < tClient.top || tBox.top > tClient.bottom)
                continue;

            // 테두리가 곧 디버그 하이라이트다.
            COLORREF uEdge = BTDbgWin::kEdge;
            if (tMain.eState == BTDebugRow::STATE::ACTIVE)       uEdge = BTDbgWin::kEdgeAct;
            else if (tMain.eState == BTDebugRow::STATE::ON_PATH) uEdge = BTDbgWin::kEdgePath;

            RECT tFrame = { tBox.left - 2, tBox.top - 2, tBox.right + 2, tBox.bottom + 2 };
            BTDbgWin::FillBox(hDC, tFrame, uEdge);

            // 한 줄을 그리는 손. 잘리는 것은 DrawText 가 ... 로 표시한다.
            float fRowY = tNode.fTop;
            const auto PutRow = [&](const BTDebugRow& tRow, COLORREF uBg, COLORREF uText)
            {
                RECT tRow2 = { tBox.left, ToY(fRowY),
                               tBox.right, ToY(fRowY + BTDbgWin::kRowH) };
                BTDbgWin::FillBox(hDC, tRow2, uBg);

                RECT tText = { tRow2.left + 5, tRow2.top, tRow2.right - 4, tRow2.bottom };
                std::string strLabel = tRow.strName;
                if (!tRow.strDetail.empty())
                    strLabel += "  " + tRow.strDetail;

                ::SetTextColor(hDC, uText);
                const std::wstring str = BTDbgWin::Widen(strLabel);
                ::DrawText(hDC, str.c_str(), -1, &tText,
                           DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);

                fRowY += BTDbgWin::kRowH;
            };

            // 데코레이터는 본체 위. 문이 그 노드 위에 걸려 있다는 언리얼의
            // 그림 그대로다.
            for (int r = 0; r < iTotal; ++r)
            {
                const BTDebugRow& tRow = m_vecRows[r];
                if (tRow.eKind != BTDebugRow::KIND::DECORATOR
                    || tRow.iNode >= iTotal || tRow.iNode != static_cast<uint16_t>(tNode.iRow))
                    continue;

                // 배경 = 지금 통과하는가, 글자 = 관찰 중인가.
                const bool bPass  = (tRow.strDetail.compare(0, 4, "pass") == 0);
                const bool bWatch = (tRow.eState == BTDebugRow::STATE::OBSERVING);
                PutRow(tRow, bPass ? BTDbgWin::kDecorOn : BTDbgWin::kDecor,
                       bWatch ? BTDbgWin::kTxtOn : BTDbgWin::kTxtDim);
            }

            PutRow(tMain,
                   tMain.eKind == BTDebugRow::KIND::COMPOSITE ? BTDbgWin::kComposite
                                                              : BTDbgWin::kTask,
                   tMain.eState != BTDebugRow::STATE::IDLE ? BTDbgWin::kTxtOn
                                                           : BTDbgWin::kTxtDim);

            // 서비스는 본체 아래.
            for (int r = 0; r < iTotal; ++r)
            {
                const BTDebugRow& tRow = m_vecRows[r];
                if (tRow.eKind != BTDebugRow::KIND::SERVICE
                    || tRow.iNode >= iTotal || tRow.iNode != static_cast<uint16_t>(tNode.iRow))
                    continue;

                const bool bWatch = (tRow.eState == BTDebugRow::STATE::OBSERVING);
                PutRow(tRow, bWatch ? BTDbgWin::kServiceOn : BTDbgWin::kService,
                       bWatch ? BTDbgWin::kTxtOn : BTDbgWin::kTxtDim);
            }
        }

        // ---- 안내 ----------------------------------------------------------
        ::SetTextColor(hDC, BTDbgWin::kTxtHint);
        RECT tHint = { tClient.left + 8, tClient.bottom - 22,
                       tClient.right - 8, tClient.bottom - 4 };
        ::DrawText(hDC, TEXT("right-click = add / delete / properties    drag node = move (saved)    drag canvas = pan    wheel = zoom    A = active    F = fit    R = reset layout"),
                   -1, &tHint, DT_LEFT | DT_SINGLELINE | DT_NOPREFIX);

        ::SelectObject(hDC, hOldFont);
    }

    // ---- 창 절차 ----------------------------------------------------------

    LRESULT __stdcall BTDebugWindow::WndProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam)
    {
        auto* pThis = reinterpret_cast<BTDebugWindow*>(
            ::GetWindowLongPtr(hWnd, GWLP_USERDATA));

        if (!pThis)
            return ::DefWindowProc(hWnd, uMsg, wParam, lParam);

        switch (uMsg)
        {
        case WM_ERASEBKGND:
            // 뒷그림까지 WM_PAINT 가 한 번에 그린다.
            return 1;

        case WM_PAINT:
        {
            PAINTSTRUCT tPaint = {};
            HDC hDC = ::BeginPaint(hWnd, &tPaint);

            RECT tClient = {};
            ::GetClientRect(hWnd, &tClient);

            // 이중 버퍼. 바로 그리면 상자마다 지웠다 그려서 심하게 떤다.
            HDC     hMem  = ::CreateCompatibleDC(hDC);
            HBITMAP hBmp  = ::CreateCompatibleBitmap(hDC, tClient.right, tClient.bottom);
            HBITMAP hOld  = static_cast<HBITMAP>(::SelectObject(hMem, hBmp));

            pThis->Paint(hMem, tClient);

            ::BitBlt(hDC, 0, 0, tClient.right, tClient.bottom, hMem, 0, 0, SRCCOPY);

            ::SelectObject(hMem, hOld);
            ::DeleteObject(hBmp);
            ::DeleteDC(hMem);
            ::EndPaint(hWnd, &tPaint);
            return 0;
        }

        case WM_MOUSEWHEEL:
        {
            // 커서는 화면 좌표로 온다.
            POINT tPoint = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
            ::ScreenToClient(hWnd, &tPoint);

            const int iDelta = GET_WHEEL_DELTA_WPARAM(wParam);
            pThis->ZoomAt(tPoint.x, tPoint.y, iDelta > 0 ? 1.15f : (1.f / 1.15f));
            ::InvalidateRect(hWnd, nullptr, FALSE);
            return 0;
        }

        case WM_LBUTTONDOWN:
            pThis->m_bDragging = true;
            pThis->m_iDragX = GET_X_LPARAM(lParam);
            pThis->m_iDragY = GET_Y_LPARAM(lParam);
            // 노드 위에서 시작하면 그 노드를, 빈 곳이면 화면을 민다.
            pThis->m_iDragNode = pThis->HitTest(pThis->m_iDragX, pThis->m_iDragY);
            ::SetCapture(hWnd);
            return 0;

        case WM_MOUSEMOVE:
            if (pThis->m_bDragging)
            {
                const int iX = GET_X_LPARAM(lParam);
                const int iY = GET_Y_LPARAM(lParam);
                const float fDX = static_cast<float>(iX - pThis->m_iDragX);
                const float fDY = static_cast<float>(iY - pThis->m_iDragY);

                if (pThis->m_iDragNode >= 0
                    && pThis->m_iDragNode < static_cast<int>(pThis->m_vecNodes.size()))
                {
                    // 화면에서 민 거리를 그래프 좌표로 되돌린다 — 확대해도
                    // 커서를 그대로 따라오게 하려면 배율로 나눠야 한다.
                    NODE& tNode = pThis->m_vecNodes[pThis->m_iDragNode];
                    tNode.fX   += fDX / pThis->m_fZoom;
                    tNode.fTop += fDY / pThis->m_fZoom;

                    const BTDebugRow& tRow = pThis->m_vecRows[tNode.iRow];
                    XY tPos;
                    tPos.x = tNode.fX;
                    tPos.y = tNode.fTop;
                    pThis->m_mapMoved[
                        (static_cast<unsigned int>(tRow.iInstance) << 16) | tRow.iExecution] = tPos;
                }
                else
                {
                    pThis->m_fPanX += fDX;
                    pThis->m_fPanY += fDY;
                }

                pThis->m_iDragX = iX;
                pThis->m_iDragY = iY;
                ::InvalidateRect(hWnd, nullptr, FALSE);
            }
            return 0;

        case WM_LBUTTONUP:
            // 놓는 순간 적어둔다. 따로 저장을 누르게 하면 옮겨놓고 잊는다.
            if (pThis->m_iDragNode >= 0)
                pThis->SaveLayout();

            pThis->m_bDragging = false;
            pThis->m_iDragNode = -1;
            ::ReleaseCapture();
            return 0;

        case WM_LBUTTONDBLCLK:
            pThis->FitToWindow();
            ::InvalidateRect(hWnd, nullptr, FALSE);
            return 0;

        case WM_RBUTTONUP:
            // 메뉴는 여기서 끝까지 돈다 (TPM_RETURNCMD). 고른 것을 실행하고
            // 저장하는 것까지 그 안에서 끝난다.
            pThis->ShowContextMenu(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            return 0;

        case WM_KEYDOWN:
            if (wParam == 'F')
            {
                pThis->FitToWindow();
                ::InvalidateRect(hWnd, nullptr, FALSE);
            }
            else if (wParam == 'R')
            {
                // 손으로 옮긴 것을 전부 버리고 자동 배치로 돌아간다.
                pThis->m_mapMoved.clear();
                pThis->SaveLayout();
                ::InvalidateRect(hWnd, nullptr, FALSE);
            }
            else if (wParam == 'A')
            {
                // 다시 활성 노드로. 멀리 밀어놓고 길을 잃었을 때 돌아오는 길이다.
                pThis->CenterOnActive();
                ::InvalidateRect(hWnd, nullptr, FALSE);
            }
            else if (wParam == VK_ESCAPE)
            {
                pThis->Close();
            }
            return 0;

        case WM_SIZE:
            ::InvalidateRect(hWnd, nullptr, FALSE);
            return 0;

        case WM_CLOSE:
            // 창을 부수지 않는다 — 배율과 민 자리를 다음에도 쓴다.
            pThis->Close();
            return 0;

        default:
            break;
        }

        return ::DefWindowProc(hWnd, uMsg, wParam, lParam);
    }
}
