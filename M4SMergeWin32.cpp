#include <windows.h>
#include <commctrl.h>
#include <shlobj.h>
#include <shellapi.h>
#include <vector>
#include <string>
#include <sstream>
#include <filesystem>
#include <fstream>

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "kernel32.lib")

#define IDC_EDIT_INPUTDIR       1001
#define IDC_BTN_BROWSE_INPUT    1002
#define IDC_EDIT_OUTPUTDIR      1003
#define IDC_BTN_BROWSE_OUTPUT   1004
#define IDC_EDIT_FFMPEG_PATH    1005
#define IDC_BTN_BROWSE_FFMPEG   1006
#define IDC_COMBO_FORMAT        1007
#define IDC_EDIT_BITRATE        1008
#define IDC_EDIT_FILENAME_TPL   1009
#define IDC_BTN_START           1010
#define IDC_BTN_STOP            1011
#define IDC_PROGRESS_BAR        1012
#define IDC_STATIC_PROGRESSINFO 1013
#define IDC_EDIT_LOG            1014
#define IDC_CHECK_SKIP_EXIST    1015
#define IDC_BTN_SAVE_LOG        1016
#define IDC_BTN_CLEAR_LOG       1017

HWND g_hWnd = nullptr;
HWND g_hLogEdit = nullptr;
HWND g_hProgress = nullptr;

HANDLE g_hChildStdOutRd = nullptr;
HANDLE g_hChildStdOutWr = nullptr;
HANDLE g_hChildStdErrRd = nullptr;
HANDLE g_hChildStdErrWr = nullptr;
HANDLE g_hReadThread = nullptr;
HANDLE g_hEventStopRead = nullptr;

PROCESS_INFORMATION g_ffmpegProcInfo{};
bool g_isWorking = false;

std::vector<std::wstring> g_subFolderList;
int g_totalCount = 0;
int g_currentIndex = 0;

const wchar_t* INI_NAME = L"M4SMerge.ini";
const wchar_t* INI_SEC = L"Settings";

std::wstring Utf8ToW(const std::string& utf8)
{
    if (utf8.empty()) return L"";
    int sz = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, nullptr, 0);
    std::wstring wstr(sz, 0);
    MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, &wstr[0], sz);
    return wstr;
}

std::string WToUtf8(const std::wstring& wstr)
{
    if (wstr.empty()) return "";
    int sz = WideCharToMultiByte(CP_UTF8, 0, wstr.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string s(sz, 0);
    WideCharToMultiByte(CP_UTF8, 0, wstr.c_str(), -1, &s[0], sz, nullptr, nullptr);
    return s;
}

std::wstring GetEditText(HWND hEdit)
{
    int len = GetWindowTextLengthW(hEdit);
    if (len <= 0) return L"";
    std::wstring buf(len + 1, 0);
    GetWindowTextW(hEdit, &buf[0], len + 1);
    return buf;
}

void SetEditText(HWND hEdit, const std::wstring& s)
{
    SetWindowTextW(hEdit, s.c_str());
}

void AppendLog(const std::wstring& msg)
{
    if (!g_hLogEdit) return;
    int totalLen = GetWindowTextLengthW(g_hLogEdit);
    SendMessageW(g_hLogEdit, EM_SETSEL, totalLen, totalLen);
    std::wstring line = msg + L"\r\n";
    SendMessageW(g_hLogEdit, EM_REPLACESEL, FALSE, (LPARAM)line.c_str());
    SendMessageW(g_hLogEdit, EM_SCROLLCARET, 0, 0);
}

void ClearLog()
{
    if (!g_hLogEdit) return;
    SetWindowTextW(g_hLogEdit, L"");
}

bool SelectFolder(HWND parent, std::wstring& outFolder)
{
    BROWSEINFOW bi{};
    bi.hwndOwner = parent;
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    LPITEMIDLIST pidl = SHBrowseForFolderW(&bi);
    if (!pidl) return false;
    wchar_t path[MAX_PATH]{};
    SHGetPathFromIDListW(pidl, path);
    CoTaskMemFree(pidl);
    outFolder = path;
    return true;
}

bool SelectFile(HWND parent, std::wstring& outFile)
{
    wchar_t szFile[MAX_PATH]{};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(OPENFILENAMEW);
    ofn.hwndOwner = parent;
    ofn.lpstrFilter = L"ffmpeg.exe\0ffmpeg.exe\0All Files\0*.*\0";
    ofn.nFilterIndex = 1;
    ofn.lpstrFile = szFile;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    if (GetOpenFileNameW(&ofn))
    {
        outFile = szFile;
        return true;
    }
    return false;
}

bool SaveLogToFile(HWND parent)
{
    wchar_t szFile[MAX_PATH] = L"merge_log.txt";
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(OPENFILENAMEW);
    ofn.hwndOwner = parent;
    ofn.lpstrFilter = L"Text Files (*.txt)\0*.txt\0All Files\0*.*\0";
    ofn.nFilterIndex = 1;
    ofn.lpstrFile = szFile;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_OVERWRITEPROMPT;
    if (!GetSaveFileNameW(&ofn))
        return false;

    std::wstring logText = GetEditText(g_hLogEdit);
    std::ofstream f(ofn.lpstrFile, std::ios::out | std::ios::binary);
    if (!f.is_open())
    {
        MessageBoxW(parent, L"无法写入文件！", L"保存失败", MB_ICONERROR);
        return false;
    }
    f.write("\xef\xbb\xbf", 3);
    f << WToUtf8(logText);
    f.close();
    MessageBoxW(parent, L"日志保存成功", L"完成", MB_OK);
    return true;
}

std::wstring ResolveFileNameTemplate(const std::wstring& tpl, int index)
{
    std::wostringstream oss;
    for (size_t i = 0; i < tpl.size(); ++i)
    {
        if (tpl[i] == L'$' && i + 7 < tpl.size())
        {
            if (tpl.substr(i, 8) == L"${index}")
            {
                oss << index;
                i += 7;
                continue;
            }
        }
        oss << tpl[i];
    }
    return oss.str();
}

void KillFFmpegProcess()
{
    if (g_hEventStopRead)
        SetEvent(g_hEventStopRead);

    if (g_ffmpegProcInfo.hProcess != nullptr)
    {
        TerminateProcess(g_ffmpegProcInfo.hProcess, 0);
        CloseHandle(g_ffmpegProcInfo.hThread);
        CloseHandle(g_ffmpegProcInfo.hProcess);
        ZeroMemory(&g_ffmpegProcInfo, sizeof(PROCESS_INFORMATION));
    }
    g_isWorking = false;
}

DWORD WINAPI ReadPipeThread(LPVOID)
{
    BYTE buf[1024];
    DWORD read;
    HANDLE handles[] = { g_hChildStdOutRd, g_hChildStdErrRd, g_hEventStopRead };
    while (true)
    {
        DWORD ret = WaitForMultipleObjects(3, handles, FALSE, 50);
        if (ret == WAIT_OBJECT_0 + 2) break;

        HANDLE hPipe = (ret == WAIT_OBJECT_0) ? g_hChildStdOutRd : g_hChildStdErrRd;
        if (!ReadFile(hPipe, buf, sizeof(buf) - 1, &read, nullptr) || read == 0)
            continue;
        buf[read] = 0;
        std::wstring text = Utf8ToW((char*)buf);
        AppendLog(text);
    }
    return 0;
}

void ClosePipeHandles()
{
    if (g_hChildStdOutRd) CloseHandle(g_hChildStdOutRd);
    if (g_hChildStdOutWr) CloseHandle(g_hChildStdOutWr);
    if (g_hChildStdErrRd) CloseHandle(g_hChildStdErrRd);
    if (g_hChildStdErrWr) CloseHandle(g_hChildStdErrWr);
    if (g_hReadThread) CloseHandle(g_hReadThread);
    g_hChildStdOutRd = g_hChildStdOutWr = nullptr;
    g_hChildStdErrRd = g_hChildStdErrWr = nullptr;
    g_hReadThread = nullptr;
}

std::vector<std::wstring> ScanSubDirectories(const std::wstring& rootDir)
{
    std::vector<std::wstring> list;
    namespace fs = std::filesystem;
    try
    {
        for (auto& entry : fs::directory_iterator(rootDir))
        {
            if (entry.is_directory())
                list.push_back(entry.path().wstring());
        }
    }
    catch (...) {}
    return list;
}

bool RunFFmpegTask(
    const std::wstring& ffmpegExe,
    const std::wstring& videoM4s,
    const std::wstring& audioM4s,
    const std::wstring& outputFile,
    const std::wstring& bitrate,
    const std::wstring& fmt)
{
    KillFFmpegProcess();
    ClosePipeHandles();

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    CreatePipe(&g_hChildStdOutRd, &g_hChildStdOutWr, &sa, 0);
    CreatePipe(&g_hChildStdErrRd, &g_hChildStdErrWr, &sa, 0);
    SetHandleInformation(g_hChildStdOutRd, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(g_hChildStdErrRd, HANDLE_FLAG_INHERIT, 0);

    std::wostringstream cmdLine;
    cmdLine << L"\"" << ffmpegExe << L"\" ";
    cmdLine << L"-i \"" << videoM4s << L"\" ";
    cmdLine << L"-i \"" << audioM4s << L"\" ";

    if (bitrate.empty())
        cmdLine << L"-c copy ";
    else
        cmdLine << L"-b:v " << bitrate << L" -c:a aac ";
    cmdLine << L"-y \"" << outputFile << L"\"";
    std::wstring cmd = cmdLine.str();
    AppendLog(L"CMD: " + cmd);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW | STARTF_USESTDHANDLES;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = g_hChildStdOutWr;
    si.hStdError = g_hChildStdErrWr;
    si.hStdInput = nullptr;

    ZeroMemory(&g_ffmpegProcInfo, sizeof(PROCESS_INFORMATION));
    BOOL ok = CreateProcessW(
        nullptr, &cmd[0], nullptr, nullptr, TRUE,
        CREATE_NEW_PROCESS_GROUP, nullptr, nullptr, &si, &g_ffmpegProcInfo);
    if (!ok)
    {
        AppendLog(L"CreateProcess failed, err: " + std::to_wstring(GetLastError()));
        MessageBoxW(g_hWnd, L"启动 ffmpeg 失败！", L"错误", MB_ICONERROR);
        ClosePipeHandles();
        return false;
    }
    CloseHandle(g_hChildStdOutWr);
    CloseHandle(g_hChildStdErrWr);

    g_hEventStopRead = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    g_hReadThread = CreateThread(nullptr, 0, ReadPipeThread, nullptr, 0, nullptr);

    WaitForSingleObject(g_ffmpegProcInfo.hProcess, INFINITE);
    DWORD exitCode = 0;
    GetExitCodeProcess(g_ffmpegProcInfo.hProcess, &exitCode);
    SetEvent(g_hEventStopRead);
    WaitForSingleObject(g_hReadThread, 3000);

    CloseHandle(g_ffmpegProcInfo.hThread);
    CloseHandle(g_ffmpegProcInfo.hProcess);
    CloseHandle(g_hEventStopRead);
    ZeroMemory(&g_ffmpegProcInfo, sizeof(PROCESS_INFORMATION));
    ClosePipeHandles();

    AppendLog(L"ffmpeg exit code: " + std::to_wstring(exitCode));
    return exitCode == 0;
}

void ProcessNextItem(HWND hDlg)
{
    if (!g_isWorking)
    {
        AppendLog(L"任务已停止");
        return;
    }
    if (g_currentIndex >= (int)g_subFolderList.size())
    {
        AppendLog(L"====全部任务处理完毕====");
        g_isWorking = false;
        EnableWindow(GetDlgItem(hDlg, IDC_BTN_START), TRUE);
        EnableWindow(GetDlgItem(hDlg, IDC_BTN_STOP), FALSE);
        return;
    }

    std::wstring subDir = g_subFolderList[g_currentIndex];
    AppendLog(L"\n处理目录：" + subDir);

    std::wstring videoPath = subDir + L"\\64\\video.m4s";
    std::wstring audioPath = subDir + L"\\64\\audio.m4s";
    namespace fs = std::filesystem;
    if (!fs::exists(videoPath) || !fs::exists(audioPath))
    {
        AppendLog(L"⚠ 缺少 video.m4s / audio.m4s，跳过");
        g_currentIndex++;
        SendMessage(g_hProgress, PBM_SETPOS, g_currentIndex, 0);
        SetDlgItemTextW(hDlg, IDC_STATIC_PROGRESSINFO,
            (std::to_wstring(g_currentIndex) + L"/" + std::to_wstring(g_totalCount)).c_str());
        PostMessageW(hDlg, WM_USER + 1, 0, 0);
        return;
    }

    std::wstring outDir = GetEditText(GetDlgItem(hDlg, IDC_EDIT_OUTPUTDIR));
    std::wstring ffmpegPath = GetEditText(GetDlgItem(hDlg, IDC_EDIT_FFMPEG_PATH));
    std::wstring bitrate = GetEditText(GetDlgItem(hDlg, IDC_EDIT_BITRATE));
    std::wstring tpl = GetEditText(GetDlgItem(hDlg, IDC_EDIT_FILENAME_TPL));

    int fmtIdx = ComboBox_GetCurSel(GetDlgItem(hDlg, IDC_COMBO_FORMAT));
    std::wstring fmt;
    if (fmtIdx >= 0)
    {
        wchar_t buf[64]{};
        ComboBox_GetText(GetDlgItem(hDlg, IDC_COMBO_FORMAT), buf, _countof(buf));
        fmt = buf;
    }

    std::wstring fileName = ResolveFileNameTemplate(tpl, g_currentIndex + 1);
    std::wstring outFullPath = outDir + L"\\" + fileName + L"." + fmt;

    bool skipIfExists = (BST_CHECKED == IsDlgButtonChecked(hDlg, IDC_CHECK_SKIP_EXIST));
    if (skipIfExists && fs::exists(outFullPath))
    {
        AppendLog(L"⏭ 文件已存在，跳过：" + outFullPath);
        g_currentIndex++;
        SendMessage(g_hProgress, PBM_SETPOS, g_currentIndex, 0);
        SetDlgItemTextW(hDlg, IDC_STATIC_PROGRESSINFO,
            (std::to_wstring(g_currentIndex) + L"/" + std::to_wstring(g_totalCount)).c_str());
        PostMessageW(hDlg, WM_USER + 1, 0, 0);
        return;
    }

    bool ret = RunFFmpegTask(ffmpegPath, videoPath, audioPath, outFullPath, bitrate, fmt);
    if (ret)
        AppendLog(L"✅ 成功输出：" + outFullPath);
    else
    {
        AppendLog(L"❌ 任务失败：" + outFullPath);
        MessageBoxW(hDlg, L"当前视频合并失败，请查看日志！", L"任务错误", MB_ICONWARNING);
    }

    g_currentIndex++;
    SendMessage(g_hProgress, PBM_SETPOS, g_currentIndex, 0);
    SetDlgItemTextW(hDlg, IDC_STATIC_PROGRESSINFO,
        (std::to_wstring(g_currentIndex) + L"/" + std::to_wstring(g_totalCount)).c_str());
    PostMessageW(hDlg, WM_USER + 1, 0, 0);
}

void LoadIniSettings(HWND hDlg)
{
    wchar_t buf[512];
    GetPrivateProfileStringW(INI_SEC, L"InputDir", L"", buf, _countof(buf), INI_NAME);
    SetEditText(GetDlgItem(hDlg, IDC_EDIT_INPUTDIR), buf);

    GetPrivateProfileStringW(INI_SEC, L"OutputDir", L"", buf, _countof(buf), INI_NAME);
    SetEditText(GetDlgItem(hDlg, IDC_EDIT_OUTPUTDIR), buf);

    GetPrivateProfileStringW(INI_SEC, L"FFmpegPath", L"", buf, _countof(buf), INI_NAME);
    SetEditText(GetDlgItem(hDlg, IDC_EDIT_FFMPEG_PATH), buf);

    GetPrivateProfileStringW(INI_SEC, L"Bitrate", L"", buf, _countof(buf), INI_NAME);
    SetEditText(GetDlgItem(hDlg, IDC_EDIT_BITRATE), buf);

    GetPrivateProfileStringW(INI_SEC, L"Template", L"file_${index}", buf, _countof(buf), INI_NAME);
    SetEditText(GetDlgItem(hDlg, IDC_EDIT_FILENAME_TPL), buf);

    GetPrivateProfileStringW(INI_SEC, L"Format", L"mp4", buf, _countof(buf), INI_NAME);
    HWND hCmb = GetDlgItem(hDlg, IDC_COMBO_FORMAT);
    for (int i = 0; i < ComboBox_GetCount(hCmb); ++i)
    {
        wchar_t item[64];
        ComboBox_GetText(hCmb, item, _countof(item));
        if (wcscmp(item, buf) == 0)
        {
            ComboBox_SetCurSel(hCmb, i);
            break;
        }
    }

    int skip = GetPrivateProfileIntW(INI_SEC, L"SkipExist", 0, INI_NAME);
    CheckDlgButton(hDlg, IDC_CHECK_SKIP_EXIST, skip ? BST_CHECKED : BST_UNCHECKED);
}

void SaveIniSettings(HWND hDlg)
{
    WritePrivateProfileStringW(INI_SEC, L"InputDir", GetEditText(GetDlgItem(hDlg, IDC_EDIT_INPUTDIR)).c_str(), INI_NAME);
    WritePrivateProfileStringW(INI_SEC, L"OutputDir", GetEditText(GetDlgItem(hDlg, IDC_EDIT_OUTPUTDIR)).c_str(), INI_NAME);
    WritePrivateProfileStringW(INI_SEC, L"FFmpegPath", GetEditText(GetDlgItem(hDlg, IDC_EDIT_FFMPEG_PATH)).c_str(), INI_NAME);
    WritePrivateProfileStringW(INI_SEC, L"Bitrate", GetEditText(GetDlgItem(hDlg, IDC_EDIT_BITRATE)).c_str(), INI_NAME);
    WritePrivateProfileStringW(INI_SEC, L"Template", GetEditText(GetDlgItem(hDlg, IDC_EDIT_FILENAME_TPL)).c_str(), INI_NAME);

    HWND hCmb = GetDlgItem(hDlg, IDC_COMBO_FORMAT);
    int sel = ComboBox_GetCurSel(hCmb);
    wchar_t fmt[64]{};
    if (sel >= 0) ComboBox_GetText(hCmb, fmt, _countof(fmt));
    WritePrivateProfileStringW(INI_SEC, L"Format", fmt, INI_NAME);

    int skip = (BST_CHECKED == IsDlgButtonChecked(hDlg, IDC_CHECK_SKIP_EXIST)) ? 1 : 0;
    wchar_t skipStr[16];
    swprintf(skipStr, _countof(skipStr), L"%d", skip);
    WritePrivateProfileStringW(INI_SEC, L"SkipExist", skipStr, INI_NAME);
}

INT_PTR CALLBACK DlgProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg)
    {
    case WM_INITDIALOG:
    {
        g_hWnd = hDlg;
        g_hLogEdit = GetDlgItem(hDlg, IDC_EDIT_LOG);
        g_hProgress = GetDlgItem(hDlg, IDC_PROGRESS_BAR);

        ComboBox_AddString(GetDlgItem(hDlg, IDC_COMBO_FORMAT), L"mp4");
        ComboBox_AddString(GetDlgItem(hDlg, IDC_COMBO_FORMAT), L"mkv");
        ComboBox_AddString(GetDlgItem(hDlg, IDC_COMBO_FORMAT), L"mov");
        ComboBox_SetCurSel(GetDlgItem(hDlg, IDC_COMBO_FORMAT), 0);

        EnableWindow(GetDlgItem(hDlg, IDC_BTN_STOP), FALSE);
        LoadIniSettings(hDlg);
        SendMessage(g_hProgress, PBM_SETRANGE, 0, MAKELPARAM(0, 100));
        return TRUE;
    }
    case WM_USER + 1:
    {
        ProcessNextItem(hDlg);
        return TRUE;
    }
    case WM_COMMAND:
    {
        int id = LOWORD(wParam);
        switch (id)
        {
        case IDC_BTN_BROWSE_INPUT:
        {
            std::wstring folder;
            if (SelectFolder(hDlg, folder))
                SetEditText(GetDlgItem(hDlg, IDC_EDIT_INPUTDIR), folder);
            break;
        }
        case IDC_BTN_BROWSE_OUTPUT:
        {
            std::wstring folder;
            if (SelectFolder(hDlg, folder))
                SetEditText(GetDlgItem(hDlg, IDC_EDIT_OUTPUTDIR), folder);
            break;
        }
        case IDC_BTN_BROWSE_FFMPEG:
        {
            std::wstring exeFile;
            if (SelectFile(hDlg, exeFile))
                SetEditText(GetDlgItem(hDlg, IDC_EDIT_FFMPEG_PATH), exeFile);
            break;
        }
        case IDC_BTN_SAVE_LOG:
        {
            SaveLogToFile(hDlg);
            break;
        }
        case IDC_BTN_CLEAR_LOG:
        {
            ClearLog();
            break;
        }
        case IDC_BTN_START:
        {
            if (g_isWorking) break;
            SaveIniSettings(hDlg);

            std::wstring inputDir = GetEditText(GetDlgItem(hDlg, IDC_EDIT_INPUTDIR));
            std::wstring outputDir = GetEditText(GetDlgItem(hDlg, IDC_EDIT_OUTPUTDIR));
            std::wstring ffmpegExe = GetEditText(GetDlgItem(hDlg, IDC_EDIT_FFMPEG_PATH));

            if (inputDir.empty() || outputDir.empty() || ffmpegExe.empty())
            {
                MessageBoxW(hDlg, L"请填写输入文件夹、输出文件夹、ffmpeg 路径！", L"提示", MB_ICONWARNING);
                break;
            }
            namespace fs = std::filesystem;
            if (!fs::is_directory(inputDir) || !fs::is_directory(outputDir))
            {
                MessageBoxW(hDlg, L"输入/输出文件夹不存在！", L"错误", MB_ICONERROR);
                break;
            }
            if (!fs::exists(ffmpegExe))
            {
                MessageBoxW(hDlg, L"ffmpeg.exe 不存在！", L"错误", MB_ICONERROR);
                break;
            }

            g_subFolderList = ScanSubDirectories(inputDir);
            g_totalCount = (int)g_subFolderList.size();
            g_currentIndex = 0;
            if (g_totalCount == 0)
            {
                AppendLog(L"警告：输入目录没有子文件夹");
                MessageBoxW(hDlg, L"输入目录没有子文件夹！", L"警告", MB_ICONWARNING);
                break;
            }

            AppendLog(L"扫描完成，共 " + std::to_wstring(g_totalCount) + L" 个子目录，开始任务");
            SendMessage(g_hProgress, PBM_SETRANGE, 0, MAKELPARAM(0, g_totalCount));
            SendMessage(g_hProgress, PBM_SETPOS, 0, 0);
            SetDlgItemTextW(hDlg, IDC_STATIC_PROGRESSINFO, (L"0/" + std::to_wstring(g_totalCount)).c_str());

            g_isWorking = true;
            EnableWindow(GetDlgItem(hDlg, IDC_BTN_START), FALSE);
            EnableWindow(GetDlgItem(hDlg, IDC_BTN_STOP), TRUE);
            PostMessageW(hDlg, WM_USER + 1, 0, 0);
            break;
        }
        case IDC_BTN_STOP:
        {
            AppendLog(L"用户点击停止，终止任务");
            KillFFmpegProcess();
            EnableWindow(GetDlgItem(hDlg, IDC_BTN_START), TRUE);
            EnableWindow(GetDlgItem(hDlg, IDC_BTN_STOP), FALSE);
            break;
        }
        }
        break;
    }
    case WM_CLOSE:
    {
        KillFFmpegProcess();
        SaveIniSettings(hDlg);
        EndDialog(hDlg, 0);
        return TRUE;
    }
    }
    return FALSE;
}

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE, LPSTR, int)
{
    INITCOMMONCONTROLSEX icex{};
    icex.dwSize = sizeof(INITCOMMONCONTROLSEX);
    icex.dwICC = ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES;
    InitCommonControlsEx(&icex);

    DialogBoxParamW(hInst, MAKEINTRESOURCE(1), nullptr, DlgProc, 0);
    return 0;
}
