#include "BTPropertyDialog.h"

#include <windowsx.h>

// 속성 편집창. 리소스 스크립트(.rc)로 만들지 않고 손으로 짓는다 — 칸의
// 수와 종류가 노드 타입마다 달라서, 대화상자 틀을 미리 그려둘 수가 없다.
//
// 유니티 빌드라 익명 네임스페이스를 쓰지 않고 BTProp_ 접두사를 붙였다.

namespace Engine
{
    namespace BTPropDlg
    {
        const TCHAR* kClassName = TEXT("EngineBTPropertyDialog");

        constexpr int kLabelX  = 12;
        constexpr int kLabelW  = 132;
        constexpr int kFieldX  = 152;
        constexpr int kFieldW  = 300;
        constexpr int kRowH    = 28;
        constexpr int kCtrlH   = 22;
        constexpr int kPadY    = 14;
        constexpr int kButtonW = 84;
        constexpr int kButtonH = 26;
        constexpr int kClientW = kFieldX + kFieldW + 12;

        constexpr int kIdOk     = 1;
        constexpr int kIdCancel = 2;
        constexpr int kIdFirst  = 100;

        // 창이 사는 동안 들고 있는 것. 창 하나짜리라 굳이 클래스로 감싸지
        // 않는다.
        struct STATE
        {
            std::vector<BTPropertyDialog::FIELD>* pFields = nullptr;
            std::vector<HWND>                     vecCtrl;
            bool bDone   = false;
            bool bResult = false;
        };

        // 트리 파일은 UTF-8 이다. 그래프를 그리는 쪽(BTDebugWindow)은 바이트를
        // 그대로 넓히지만, 여기는 사람이 글자를 쳐 넣는 자리라 제대로 옮겨야
        // 한다 — 안 그러면 한글 이름이 저장하는 순간 깨진다.
        std::wstring Widen(const std::string& str)
        {
            if (str.empty())
                return std::wstring();

            const int iLen = ::MultiByteToWideChar(CP_UTF8, 0, str.c_str(),
                                                   static_cast<int>(str.size()), nullptr, 0);
            std::wstring strOut(static_cast<size_t>(iLen), L'\0');
            ::MultiByteToWideChar(CP_UTF8, 0, str.c_str(), static_cast<int>(str.size()),
                                  &strOut[0], iLen);
            return strOut;
        }

        std::string Narrow(const std::wstring& str)
        {
            if (str.empty())
                return std::string();

            const int iLen = ::WideCharToMultiByte(CP_UTF8, 0, str.c_str(),
                                                   static_cast<int>(str.size()),
                                                   nullptr, 0, nullptr, nullptr);
            std::string strOut(static_cast<size_t>(iLen), '\0');
            ::WideCharToMultiByte(CP_UTF8, 0, str.c_str(), static_cast<int>(str.size()),
                                  &strOut[0], iLen, nullptr, nullptr);
            return strOut;
        }

        std::string ReadControl(HWND hCtrl)
        {
            const int iLen = ::GetWindowTextLength(hCtrl);
            if (iLen <= 0)
                return std::string();

            std::wstring str(static_cast<size_t>(iLen) + 1, L'\0');
            ::GetWindowText(hCtrl, &str[0], iLen + 1);
            str.resize(static_cast<size_t>(iLen));
            return Narrow(str);
        }

        // 목록에서 고르는 칸인가. BB_KEY 는 트리가 키를 알려줬을 때만
        // 목록이 되고, 못 알려줬으면 그냥 쳐 넣는다.
        bool IsChoice(const BTNodeProperty& tProp)
        {
            return !tProp.vecChoices.empty();
        }
    }

    LRESULT __stdcall BTProp_WndProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam)
    {
        auto* pState = reinterpret_cast<BTPropDlg::STATE*>(
            ::GetWindowLongPtr(hWnd, GWLP_USERDATA));

        if (!pState)
            return ::DefWindowProc(hWnd, uMsg, wParam, lParam);

        switch (uMsg)
        {
        case WM_COMMAND:
            if (LOWORD(wParam) == BTPropDlg::kIdOk)
            {
                std::vector<BTPropertyDialog::FIELD>& vecFields = *pState->pFields;

                for (size_t i = 0; i < vecFields.size(); ++i)
                    vecFields[i].strValue = BTPropDlg::ReadControl(pState->vecCtrl[i]);

                // 필수 칸이 비면 트리가 통째로 거부된다. 저장한 뒤에
                // 되돌려 놓고 오류를 보여주는 것보다 여기서 막는 편이 낫다.
                for (const BTPropertyDialog::FIELD& tField : vecFields)
                {
                    if (!tField.tProp.bRequired || !tField.strValue.empty())
                        continue;

                    const std::wstring strWhy =
                        BTPropDlg::Widen(tField.tProp.Label()) + L" is required.";
                    ::MessageBox(hWnd, strWhy.c_str(), TEXT("Behavior Tree"),
                                 MB_OK | MB_ICONWARNING);
                    return 0;
                }

                pState->bResult = true;
                pState->bDone   = true;
                return 0;
            }

            if (LOWORD(wParam) == BTPropDlg::kIdCancel)
            {
                pState->bDone = true;
                return 0;
            }
            return 0;

        case WM_CLOSE:
            pState->bDone = true;
            return 0;

        default:
            break;
        }

        return ::DefWindowProc(hWnd, uMsg, wParam, lParam);
    }

    bool BTPropertyDialog::Run(HWND hParent, const std::string& strTitle,
                               std::vector<FIELD>& vecFields)
    {
        HINSTANCE hInst = ::GetModuleHandle(nullptr);

        static bool s_bRegistered = false;
        if (!s_bRegistered)
        {
            WNDCLASSEX tClass = {};
            tClass.cbSize        = sizeof(tClass);
            tClass.lpfnWndProc   = &BTProp_WndProc;
            tClass.hInstance     = hInst;
            tClass.hCursor       = ::LoadCursor(nullptr, IDC_ARROW);
            tClass.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
            tClass.lpszClassName = BTPropDlg::kClassName;
            if (!::RegisterClassEx(&tClass))
                return false;

            s_bRegistered = true;
        }

        const int iRows    = static_cast<int>(vecFields.size());
        const int iClientH = BTPropDlg::kPadY + iRows * BTPropDlg::kRowH
                           + 10 + BTPropDlg::kButtonH + BTPropDlg::kPadY;

        RECT tFrame = { 0, 0, BTPropDlg::kClientW, iClientH };
        const DWORD dwStyle = WS_POPUP | WS_CAPTION | WS_SYSMENU;
        ::AdjustWindowRect(&tFrame, dwStyle, FALSE);

        // 부모 가운데에 띄운다. 부모가 없으면 화면 가운데다.
        int iX = CW_USEDEFAULT;
        int iY = CW_USEDEFAULT;
        RECT tParent = {};
        if (hParent && ::GetWindowRect(hParent, &tParent))
        {
            iX = tParent.left + ((tParent.right - tParent.left) - (tFrame.right - tFrame.left)) / 2;
            iY = tParent.top  + ((tParent.bottom - tParent.top) - (tFrame.bottom - tFrame.top)) / 2;
        }

        HWND hDlg = ::CreateWindowEx(WS_EX_DLGMODALFRAME | WS_EX_CONTROLPARENT,
                                     BTPropDlg::kClassName,
                                     BTPropDlg::Widen(strTitle).c_str(), dwStyle,
                                     iX, iY,
                                     tFrame.right - tFrame.left, tFrame.bottom - tFrame.top,
                                     hParent, nullptr, hInst, nullptr);
        if (!hDlg)
            return false;

        BTPropDlg::STATE tState;
        tState.pFields = &vecFields;
        ::SetWindowLongPtr(hDlg, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&tState));

        HFONT hFont = ::CreateFont(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                   DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                                   CLEARTYPE_QUALITY, VARIABLE_PITCH | FF_SWISS,
                                   TEXT("Segoe UI"));

        const auto Style = [&](HWND hCtrl)
        {
            if (hCtrl)
                ::SendMessage(hCtrl, WM_SETFONT, reinterpret_cast<WPARAM>(hFont), TRUE);
        };

        for (int i = 0; i < iRows; ++i)
        {
            const BTNodeProperty& tProp = vecFields[i].tProp;
            const int iY2 = BTPropDlg::kPadY + i * BTPropDlg::kRowH;

            Style(::CreateWindowEx(0, TEXT("STATIC"), BTPropDlg::Widen(tProp.Label()).c_str(),
                                   WS_CHILD | WS_VISIBLE | SS_LEFT,
                                   BTPropDlg::kLabelX, iY2 + 4,
                                   BTPropDlg::kLabelW, BTPropDlg::kCtrlH,
                                   hDlg, nullptr, hInst, nullptr));

            HWND hCtrl = nullptr;

            if (BTPropDlg::IsChoice(tProp))
            {
                // 목록 높이를 크게 잡아야 펼쳐진다 — 콤보는 창 높이가 곧
                // 펼친 목록의 높이다.
                hCtrl = ::CreateWindowEx(0, TEXT("COMBOBOX"), nullptr,
                                         WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL
                                         | CBS_DROPDOWNLIST,
                                         BTPropDlg::kFieldX, iY2,
                                         BTPropDlg::kFieldW, 260,
                                         hDlg,
                                         reinterpret_cast<HMENU>(
                                             static_cast<INT_PTR>(BTPropDlg::kIdFirst + i)),
                                         hInst, nullptr);

                // 필수가 아니면 "적지 않는다" 도 고를 수 있어야 한다.
                if (!tProp.bRequired)
                    ::SendMessage(hCtrl, CB_ADDSTRING, 0,
                                  reinterpret_cast<LPARAM>(TEXT("")));

                bool bFound = false;
                for (const std::string& strChoice : tProp.vecChoices)
                {
                    ::SendMessage(hCtrl, CB_ADDSTRING, 0,
                                  reinterpret_cast<LPARAM>(
                                      BTPropDlg::Widen(strChoice).c_str()));
                    if (strChoice == vecFields[i].strValue)
                        bFound = true;
                }

                // 파일에 적혀 있던 값이 목록에 없으면 (게임이 아는 이름이
                // 바뀌었다) 그것도 넣어준다 — 조용히 다른 값으로 바꿔
                // 저장하면 트리의 뜻이 달라진다.
                if (!bFound && !vecFields[i].strValue.empty())
                    ::SendMessage(hCtrl, CB_ADDSTRING, 0,
                                  reinterpret_cast<LPARAM>(
                                      BTPropDlg::Widen(vecFields[i].strValue).c_str()));

                const LRESULT iSel = ::SendMessage(
                    hCtrl, CB_FINDSTRINGEXACT, static_cast<WPARAM>(-1),
                    reinterpret_cast<LPARAM>(BTPropDlg::Widen(vecFields[i].strValue).c_str()));
                ::SendMessage(hCtrl, CB_SETCURSEL,
                              static_cast<WPARAM>(iSel == CB_ERR ? 0 : iSel), 0);
            }
            else
            {
                hCtrl = ::CreateWindowEx(WS_EX_CLIENTEDGE, TEXT("EDIT"),
                                         BTPropDlg::Widen(vecFields[i].strValue).c_str(),
                                         WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                                         BTPropDlg::kFieldX, iY2,
                                         BTPropDlg::kFieldW, BTPropDlg::kCtrlH,
                                         hDlg,
                                         reinterpret_cast<HMENU>(
                                             static_cast<INT_PTR>(BTPropDlg::kIdFirst + i)),
                                         hInst, nullptr);
            }

            Style(hCtrl);
            tState.vecCtrl.push_back(hCtrl);
        }

        const int iButtonY = BTPropDlg::kPadY + iRows * BTPropDlg::kRowH + 10;

        Style(::CreateWindowEx(0, TEXT("BUTTON"), TEXT("OK"),
                               WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
                               BTPropDlg::kClientW - 2 * BTPropDlg::kButtonW - 20, iButtonY,
                               BTPropDlg::kButtonW, BTPropDlg::kButtonH,
                               hDlg, reinterpret_cast<HMENU>(
                                   static_cast<INT_PTR>(BTPropDlg::kIdOk)), hInst, nullptr));

        Style(::CreateWindowEx(0, TEXT("BUTTON"), TEXT("Cancel"),
                               WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                               BTPropDlg::kClientW - BTPropDlg::kButtonW - 12, iButtonY,
                               BTPropDlg::kButtonW, BTPropDlg::kButtonH,
                               hDlg, reinterpret_cast<HMENU>(
                                   static_cast<INT_PTR>(BTPropDlg::kIdCancel)), hInst, nullptr));

        ::ShowWindow(hDlg, SW_SHOW);
        if (!tState.vecCtrl.empty())
            ::SetFocus(tState.vecCtrl[0]);

        // 모달 루프. 부모를 잠그고 여기서 메시지를 직접 돈다 — 게임의
        // 주 루프는 이 아래에서 멈춰 있다.
        if (hParent)
            ::EnableWindow(hParent, FALSE);

        MSG tMsg = {};
        while (!tState.bDone && ::IsWindow(hDlg))
        {
            const BOOL bGot = ::GetMessage(&tMsg, nullptr, 0, 0);
            if (bGot == 0)
            {
                // 게임이 닫혔다. 종료 메시지를 삼키면 주 루프가 영영
                // 안 끝난다 — 도로 넣어주고 나간다.
                ::PostQuitMessage(static_cast<int>(tMsg.wParam));
                break;
            }
            if (bGot == -1)
                break;

            if (!::IsDialogMessage(hDlg, &tMsg))
            {
                ::TranslateMessage(&tMsg);
                ::DispatchMessage(&tMsg);
            }
        }

        if (hParent)
        {
            ::EnableWindow(hParent, TRUE);
            ::SetActiveWindow(hParent);
        }

        ::SetWindowLongPtr(hDlg, GWLP_USERDATA, 0);
        ::DestroyWindow(hDlg);
        ::DeleteObject(hFont);

        return tState.bResult;
    }
}
