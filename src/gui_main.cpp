#include "common.hpp"
#include "config.hpp"
#include "discovery.hpp"
#include "logger.hpp"
#include "transfer.hpp"

#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>

#include <algorithm>
#include <cstring>
#include <iomanip>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

constexpr int kWinWidth = 680;
constexpr int kWinHeight = 610;

constexpr int ID_BTN_MODE_SEND = 101;
constexpr int ID_BTN_MODE_RECV = 102;
constexpr int ID_BTN_SCAN = 103;
constexpr int ID_LIST_DEVICES = 104;
constexpr int ID_EDIT_IP = 105;
constexpr int ID_EDIT_PORT = 106;
constexpr int ID_EDIT_SEND_CODE = 107;
constexpr int ID_BTN_ADD_FILES = 108;
constexpr int ID_BTN_ADD_FOLDER = 109;
constexpr int ID_BTN_CLEAR_FILES = 110;
constexpr int ID_LIST_FILES = 111;
constexpr int ID_CHK_ENCRYPT = 112;
constexpr int ID_BTN_SEND_NOW = 113;
constexpr int ID_BTN_CANCEL_SEND = 114;

constexpr int ID_LBL_CODE_VAL = 201;
constexpr int ID_BTN_NEW_CODE = 202;
constexpr int ID_EDIT_OUT_DIR = 203;
constexpr int ID_BTN_BROWSE_OUT = 204;
constexpr int ID_CHK_AUTO_ACCEPT = 205;
constexpr int ID_BTN_RECV_TOGGLE = 206;

constexpr int ID_PROGRESS = 301;
constexpr int ID_LBL_PROGRESS = 302;
constexpr int ID_EDIT_LOG = 303;

constexpr UINT WM_APP_LOG = WM_APP + 1;
constexpr UINT WM_APP_PROGRESS = WM_APP + 2;
constexpr UINT WM_APP_DEVICES = WM_APP + 3;
constexpr UINT WM_APP_CONFIRM = WM_APP + 4;
constexpr UINT WM_APP_SEND_DONE = WM_APP + 5;
constexpr UINT WM_APP_SERVER_STOPPED = WM_APP + 6;
constexpr UINT WM_APP_SCAN_DONE = WM_APP + 7;

enum class AppMode {
    Send,
    Receive
};

struct ProgressPayload {
    std::uint64_t transferred;
    std::uint64_t total;
    double speed;
    std::string label;
};

struct ConfirmPayload {
    std::string clientIp;
    std::uint32_t fileCount;
    bool accepted;
};

struct AppState {
    HWND hwnd = nullptr;
    HINSTANCE hInstance = nullptr;
    AppConfig config;
    std::unique_ptr<Logger> logger;

    HFONT titleFont = nullptr;
    HFONT boldFont = nullptr;
    HFONT bodyFont = nullptr;
    HFONT codeFont = nullptr;
    HBRUSH bgBrush = nullptr;

    AppMode mode = AppMode::Send;

    HWND btnModeSend = nullptr;
    HWND btnModeRecv = nullptr;
    HWND lblModeStatus = nullptr;

    std::vector<HWND> sendControls;
    HWND btnScan = nullptr;
    HWND listDevices = nullptr;
    HWND editIp = nullptr;
    HWND editPort = nullptr;
    HWND editSendCode = nullptr;
    HWND btnAddFiles = nullptr;
    HWND btnAddFolder = nullptr;
    HWND btnClearFiles = nullptr;
    HWND listFiles = nullptr;
    HWND chkEncrypt = nullptr;
    HWND btnSendNow = nullptr;
    HWND btnCancelSend = nullptr;

    std::vector<HWND> recvControls;
    HWND lblDeviceInfo = nullptr;
    HWND lblCodeVal = nullptr;
    HWND btnNewCode = nullptr;
    HWND editOutDir = nullptr;
    HWND btnBrowseOut = nullptr;
    HWND chkAutoAccept = nullptr;
    HWND btnRecvToggle = nullptr;

    HWND progressBar = nullptr;
    HWND lblProgress = nullptr;
    HWND editLog = nullptr;

    std::vector<DiscoveredDevice> devices;
    std::vector<std::string> selectedPaths;
    std::string serverPairingCode;

    HANDLE scanThread = nullptr;
    HANDLE sendThread = nullptr;
    HANDLE serverThread = nullptr;
    volatile long sendCancel = 0;
    volatile long serverStop = 0;
    bool closing = false;
};

struct ScanJob {
    HWND hwnd;
    unsigned short discoveryPort;
};

struct SendJob {
    HWND hwnd;
    ClientTransferOptions options;
    std::string logFile;
    volatile long* cancelFlag;
};

struct ServerJob {
    HWND hwnd;
    unsigned short port;
    unsigned short discoveryPort;
    ServerSessionOptions options;
    std::string logFile;
    volatile long* stopFlag;
};

std::string getWindowTextStr(HWND hwnd) {
    int len = GetWindowTextLengthA(hwnd);
    if (len <= 0) {
        return "";
    }
    std::string text(static_cast<std::size_t>(len), '\0');
    GetWindowTextA(hwnd, &text[0], len + 1);
    return text;
}

void appendLogText(AppState* state, const std::string& msg) {
    if (state == nullptr || state->editLog == nullptr) {
        return;
    }
    int len = GetWindowTextLengthA(state->editLog);
    if (len > 24000) {
        SetWindowTextA(state->editLog, "");
        len = 0;
    }
    std::string line = msg + "\r\n";
    SendMessageA(state->editLog, EM_SETSEL, static_cast<WPARAM>(len), static_cast<LPARAM>(len));
    SendMessageA(state->editLog, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(line.c_str()));
    SendMessageA(state->editLog, EM_SCROLLCARET, 0, 0);
}

void postLog(HWND hwnd, const std::string& msg) {
    auto* copy = new std::string(msg);
    if (!PostMessageA(hwnd, WM_APP_LOG, 0, reinterpret_cast<LPARAM>(copy))) {
        delete copy;
    }
}

void postProgress(HWND hwnd,
                  std::uint64_t transferred,
                  std::uint64_t total,
                  double speed,
                  const std::string& label) {
    auto* payload = new ProgressPayload{transferred, total, speed, label};
    if (!PostMessageA(hwnd, WM_APP_PROGRESS, 0, reinterpret_cast<LPARAM>(payload))) {
        delete payload;
    }
}

void addInputPath(AppState* state, const std::string& path) {
    if (path.empty()) {
        return;
    }
    auto it = std::find(state->selectedPaths.begin(), state->selectedPaths.end(), path);
    if (it != state->selectedPaths.end()) {
        return;
    }
    state->selectedPaths.push_back(path);
    std::string prefix = isDirectory(path) ? "[Folder] " : "[File]   ";
    std::string display = prefix + path;
    SendMessageA(state->listFiles, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(display.c_str()));
}

void openFilePicker(AppState* state) {
    std::vector<char> buffer(32768, '\0');
    OPENFILENAMEA ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = state->hwnd;
    ofn.lpstrFilter = "All Files (*.*)\0*.*\0";
    ofn.lpstrFile = buffer.data();
    ofn.nMaxFile = static_cast<DWORD>(buffer.size());
    ofn.lpstrTitle = "Select files to send";
    ofn.Flags = OFN_EXPLORER | OFN_ALLOWMULTISELECT | OFN_FILEMUSTEXIST |
                OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;

    if (GetOpenFileNameA(&ofn) == 0) {
        return;
    }

    const char* p = buffer.data();
    std::string first(p);
    p += first.size() + 1;

    if (*p == '\0') {
        addInputPath(state, first);
    } else {
        while (*p != '\0') {
            std::string fileName(p);
            addInputPath(state, joinWindowsPath(first, fileName));
            p += fileName.size() + 1;
        }
    }
}

bool pickFolderDialog(HWND owner, const std::string& title, std::string& pathOut) {
    BROWSEINFOA bi{};
    bi.hwndOwner = owner;
    bi.lpszTitle = title.c_str();
    bi.ulFlags = 0x0001 | 0x0040;

    LPITEMIDLIST pidl = SHBrowseForFolderA(&bi);
    if (pidl == nullptr) {
        return false;
    }

    char folderPath[MAX_PATH]{};
    BOOL ok = SHGetPathFromIDListA(pidl, folderPath);
    CoTaskMemFree(pidl);
    if (ok == 0) {
        return false;
    }

    pathOut = folderPath;
    return true;
}

DWORD WINAPI scanThreadProc(LPVOID param) {
    std::unique_ptr<ScanJob> job(static_cast<ScanJob*>(param));
    auto* found = new std::vector<DiscoveredDevice>(discoverDevices(job->discoveryPort, 1500));
    if (!PostMessageA(job->hwnd, WM_APP_DEVICES, 0, reinterpret_cast<LPARAM>(found))) {
        delete found;
    }
    PostMessageA(job->hwnd, WM_APP_SCAN_DONE, 0, 0);
    return 0;
}

DWORD WINAPI sendThreadProc(LPVOID param) {
    std::unique_ptr<SendJob> job(static_cast<SendJob*>(param));
    Logger logger(job->logFile);

    TransferCallbacks cb;
    cb.onLog = [hwnd = job->hwnd](const std::string& msg) {
        postLog(hwnd, msg);
    };
    cb.onProgress = [hwnd = job->hwnd](std::uint64_t transferred, std::uint64_t total,
                                       double speed, const std::string& label) {
        postProgress(hwnd, transferred, total, speed, label);
    };
    cb.isCancelled = [flag = job->cancelFlag]() {
        return InterlockedCompareExchange(const_cast<long*>(flag), 1, 1) == 1;
    };

    bool ok = runClientTransfer(job->options, logger, cb);
    PostMessageA(job->hwnd, WM_APP_SEND_DONE, ok ? 1 : 0, 0);
    return ok ? 0 : 1;
}

DWORD WINAPI serverThreadProc(LPVOID param) {
    std::unique_ptr<ServerJob> job(static_cast<ServerJob*>(param));
    Logger logger(job->logFile);

    DiscoveryResponder responder(job->port, job->discoveryPort);
    if (!responder.start()) {
        postLog(job->hwnd, "Warning: UDP discovery responder failed to start.");
        logger.error("UDP discovery responder failed to start");
    }

    postLog(job->hwnd, "Listening on TCP port " + std::to_string(job->port) +
                           " (Pairing code: " + job->options.pairingCode + ")");

    TransferCallbacks cb;
    cb.onLog = [hwnd = job->hwnd](const std::string& msg) {
        postLog(hwnd, msg);
    };
    cb.onProgress = [hwnd = job->hwnd](std::uint64_t transferred, std::uint64_t total,
                                       double speed, const std::string& label) {
        postProgress(hwnd, transferred, total, speed, label);
    };
    cb.onConfirmAccept = [hwnd = job->hwnd](const std::string& clientIp, std::uint32_t fileCount) {
        ConfirmPayload req{clientIp, fileCount, false};
        SendMessageA(hwnd, WM_APP_CONFIRM, 0, reinterpret_cast<LPARAM>(&req));
        return req.accepted;
    };
    cb.isCancelled = [flag = job->stopFlag]() {
        return InterlockedCompareExchange(const_cast<long*>(flag), 1, 1) == 1;
    };

    runServerListenLoop(job->port, job->options, logger, cb, false);
    responder.stop();

    PostMessageA(job->hwnd, WM_APP_SERVER_STOPPED, 0, 0);
    return 0;
}

void startScan(AppState* state) {
    if (state->scanThread != nullptr) {
        return;
    }
    EnableWindow(state->btnScan, FALSE);
    SetWindowTextA(state->btnScan, "Scanning...");
    appendLogText(state, "Scanning local WiFi for receivers...");

    auto* job = new ScanJob{state->hwnd, state->config.discoveryPort};
    HANDLE h = CreateThread(nullptr, 0, scanThreadProc, job, 0, nullptr);
    if (h == nullptr) {
        delete job;
        EnableWindow(state->btnScan, TRUE);
        SetWindowTextA(state->btnScan, "Scan WiFi");
        appendLogText(state, "Failed to start scan thread.");
        return;
    }
    state->scanThread = h;
}

void startSend(AppState* state) {
    if (state->sendThread != nullptr) {
        return;
    }

    std::string ip = getWindowTextStr(state->editIp);
    std::string portStr = getWindowTextStr(state->editPort);
    std::string code = getWindowTextStr(state->editSendCode);

    if (ip.empty()) {
        MessageBoxA(state->hwnd, "Enter a receiver IP or pick a laptop from Nearby Laptops.",
                    "wifi-share", MB_ICONWARNING);
        return;
    }

    unsigned short port = kDefaultPort;
    try {
        int p = std::stoi(portStr);
        if (p <= 0 || p > 65535) {
            throw std::out_of_range("port");
        }
        port = static_cast<unsigned short>(p);
    } catch (const std::exception&) {
        MessageBoxA(state->hwnd, "Port must be a number between 1 and 65535.",
                    "wifi-share", MB_ICONWARNING);
        return;
    }

    if (code.empty()) {
        MessageBoxA(state->hwnd, "Enter the 4-digit pairing code shown on the receiver.",
                    "wifi-share", MB_ICONWARNING);
        return;
    }

    if (state->selectedPaths.empty()) {
        MessageBoxA(state->hwnd, "Add at least one file or folder to send.",
                    "wifi-share", MB_ICONWARNING);
        return;
    }

    std::vector<FileEntry> files;
    for (const std::string& p : state->selectedPaths) {
        if (!collectFiles(p, files)) {
            MessageBoxA(state->hwnd, ("Could not read path:\n" + p).c_str(),
                        "wifi-share", MB_ICONERROR);
            return;
        }
    }

    if (files.empty()) {
        MessageBoxA(state->hwnd, "The selected folder(s) contain no files.",
                    "wifi-share", MB_ICONINFORMATION);
        return;
    }

    ClientTransferOptions opts;
    opts.serverIp = ip;
    opts.port = port;
    opts.pairingCode = code;
    opts.encrypt = (SendMessageA(state->chkEncrypt, BM_GETCHECK, 0, 0) == BST_CHECKED);
    opts.files = std::move(files);

    InterlockedExchange(&state->sendCancel, 0);
    EnableWindow(state->btnSendNow, FALSE);
    EnableWindow(state->btnCancelSend, TRUE);
    SendMessageA(state->progressBar, PBM_SETPOS, 0, 0);
    SetWindowTextA(state->lblProgress, "Starting transfer...");

    auto* job = new SendJob{state->hwnd, std::move(opts), state->config.logFile, &state->sendCancel};
    HANDLE h = CreateThread(nullptr, 0, sendThreadProc, job, 0, nullptr);
    if (h == nullptr) {
        delete job;
        EnableWindow(state->btnSendNow, TRUE);
        EnableWindow(state->btnCancelSend, FALSE);
        appendLogText(state, "Failed to start send thread.");
        return;
    }
    state->sendThread = h;
}

void startServer(AppState* state) {
    if (state->serverThread != nullptr) {
        return;
    }

    std::string outDir = getWindowTextStr(state->editOutDir);
    if (outDir.empty()) {
        outDir = "received";
        SetWindowTextA(state->editOutDir, outDir.c_str());
    }

    if (!ensureDirectoryExists(outDir)) {
        MessageBoxA(state->hwnd, ("Could not create output folder:\n" + outDir).c_str(),
                    "wifi-share", MB_ICONERROR);
        return;
    }

    ServerSessionOptions opts;
    opts.outputDir = outDir;
    opts.pairingCode = state->serverPairingCode;
    opts.autoAccept = (SendMessageA(state->chkAutoAccept, BM_GETCHECK, 0, 0) == BST_CHECKED);

    InterlockedExchange(&state->serverStop, 0);

    auto* job = new ServerJob{state->hwnd, state->config.port, state->config.discoveryPort,
                              std::move(opts), state->config.logFile, &state->serverStop};
    HANDLE h = CreateThread(nullptr, 0, serverThreadProc, job, 0, nullptr);
    if (h == nullptr) {
        delete job;
        appendLogText(state, "Failed to start receiver thread.");
        return;
    }

    state->serverThread = h;
    SetWindowTextA(state->btnRecvToggle, "Stop Receiving");
    EnableWindow(state->editOutDir, FALSE);
    EnableWindow(state->btnBrowseOut, FALSE);
    EnableWindow(state->btnNewCode, FALSE);
    EnableWindow(state->chkAutoAccept, FALSE);
    SetWindowTextA(state->lblModeStatus, "Mode: Receiving (Listening)");
}

void requestStopServer(AppState* state) {
    if (state->serverThread != nullptr) {
        InterlockedExchange(&state->serverStop, 1);
        SetWindowTextA(state->btnRecvToggle, "Stopping...");
        EnableWindow(state->btnRecvToggle, FALSE);
    }
}

void switchMode(AppState* state, AppMode mode) {
    state->mode = mode;
    bool showSend = (mode == AppMode::Send);

    for (HWND h : state->sendControls) {
        ShowWindow(h, showSend ? SW_SHOW : SW_HIDE);
    }
    for (HWND h : state->recvControls) {
        ShowWindow(h, showSend ? SW_HIDE : SW_SHOW);
    }

    if (showSend) {
        SetWindowTextA(state->lblModeStatus,
                       state->serverThread != nullptr ? "Mode: Send (Receiver also active)" : "Mode: Send Files");
        if (state->devices.empty()) {
            startScan(state);
        }
    } else {
        if (state->serverThread == nullptr) {
            startServer(state);
        } else {
            SetWindowTextA(state->lblModeStatus, "Mode: Receiving (Listening)");
        }
    }
}

void waitThreadWithPump(HANDLE threadHandle) {
    if (threadHandle == nullptr) {
        return;
    }
    while (true) {
        DWORD res = MsgWaitForMultipleObjects(1, &threadHandle, FALSE, INFINITE, QS_ALLINPUT);
        if (res == WAIT_OBJECT_0) {
            break;
        }
        MSG msg{};
        while (PeekMessageA(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
    }
    CloseHandle(threadHandle);
}

void setControlFont(HWND h, HFONT font) {
    SendMessageA(h, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
}

HWND createLabel(AppState* state, const char* text, int x, int y, int w, int h,
                 HFONT font, int id = 0, DWORD extraStyle = 0) {
    HWND ctrl = CreateWindowExA(0, "STATIC", text, WS_CHILD | WS_VISIBLE | extraStyle,
                                x, y, w, h, state->hwnd,
                                reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                state->hInstance, nullptr);
    setControlFont(ctrl, font);
    return ctrl;
}

HWND createButton(AppState* state, const char* text, int x, int y, int w, int h,
                  int id, HFONT font, DWORD extraStyle = 0) {
    HWND ctrl = CreateWindowExA(0, "BUTTON", text, WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON | extraStyle,
                                x, y, w, h, state->hwnd,
                                reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                state->hInstance, nullptr);
    setControlFont(ctrl, font);
    return ctrl;
}

void buildUi(AppState* state) {
    state->titleFont = CreateFontA(24, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                                   DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                   CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, "Segoe UI");
    state->boldFont = CreateFontA(16, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                                  DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                  CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, "Segoe UI");
    state->bodyFont = CreateFontA(15, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                  DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                  CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, "Segoe UI");
    state->codeFont = CreateFontA(26, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                                  DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                  CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, "Segoe UI");
    state->bgBrush = CreateSolidBrush(RGB(245, 247, 250));

    createLabel(state, "wifi-share", 20, 14, 160, 30, state->titleFont);
    state->btnModeSend = createButton(state, "SEND FILES", 200, 14, 140, 34, ID_BTN_MODE_SEND, state->boldFont);
    state->btnModeRecv = createButton(state, "RECEIVE FILES", 350, 14, 140, 34, ID_BTN_MODE_RECV, state->boldFont);
    state->lblModeStatus = createLabel(state, "Mode: Send Files", 502, 22, 160, 22, state->bodyFont);

    HWND lbl1 = createLabel(state, "1. Choose Receiver Laptop", 20, 64, 240, 22, state->boldFont);
    state->btnScan = createButton(state, "Scan WiFi", 550, 60, 105, 26, ID_BTN_SCAN, state->bodyFont);
    state->listDevices = CreateWindowExA(WS_EX_CLIENTEDGE, "LISTBOX", "",
                                         WS_CHILD | WS_VISIBLE | WS_VSCROLL | LBS_NOTIFY,
                                         20, 90, 635, 74, state->hwnd,
                                         reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_LIST_DEVICES)),
                                         state->hInstance, nullptr);
    setControlFont(state->listDevices, state->bodyFont);

    HWND lblIp = createLabel(state, "Receiver IP:", 20, 174, 85, 22, state->bodyFont);
    state->editIp = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", "127.0.0.1",
                                    WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                                    108, 171, 150, 24, state->hwnd,
                                    reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_EDIT_IP)),
                                    state->hInstance, nullptr);
    setControlFont(state->editIp, state->bodyFont);

    HWND lblPort = createLabel(state, "Port:", 275, 174, 38, 22, state->bodyFont);
    std::string portStr = std::to_string(state->config.port);
    state->editPort = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", portStr.c_str(),
                                      WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL | ES_NUMBER,
                                      316, 171, 68, 24, state->hwnd,
                                      reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_EDIT_PORT)),
                                      state->hInstance, nullptr);
    setControlFont(state->editPort, state->bodyFont);

    HWND lblCode = createLabel(state, "Pairing Code:", 404, 174, 92, 22, state->bodyFont);
    state->editSendCode = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", "",
                                          WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL | ES_NUMBER,
                                          500, 171, 155, 24, state->hwnd,
                                          reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_EDIT_SEND_CODE)),
                                          state->hInstance, nullptr);
    setControlFont(state->editSendCode, state->bodyFont);

    HWND lbl2 = createLabel(state, "2. Files & Folders (or drag & drop here)", 20, 208, 300, 22, state->boldFont);
    state->btnAddFiles = createButton(state, "+ Add Files", 355, 204, 95, 26, ID_BTN_ADD_FILES, state->bodyFont);
    state->btnAddFolder = createButton(state, "+ Add Folder", 458, 204, 102, 26, ID_BTN_ADD_FOLDER, state->bodyFont);
    state->btnClearFiles = createButton(state, "Clear", 568, 204, 87, 26, ID_BTN_CLEAR_FILES, state->bodyFont);

    state->listFiles = CreateWindowExA(WS_EX_CLIENTEDGE, "LISTBOX", "",
                                       WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_HSCROLL,
                                       20, 234, 635, 90, state->hwnd,
                                       reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_LIST_FILES)),
                                       state->hInstance, nullptr);
    setControlFont(state->listFiles, state->bodyFont);

    state->chkEncrypt = CreateWindowExA(0, "BUTTON", "Encrypt transfer (ChaCha20)",
                                        WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
                                        20, 334, 240, 24, state->hwnd,
                                        reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_CHK_ENCRYPT)),
                                        state->hInstance, nullptr);
    setControlFont(state->chkEncrypt, state->bodyFont);
    SendMessageA(state->chkEncrypt, BM_SETCHECK, BST_CHECKED, 0);

    state->btnSendNow = createButton(state, "SEND NOW", 425, 330, 130, 32, ID_BTN_SEND_NOW, state->boldFont);
    state->btnCancelSend = createButton(state, "Cancel", 565, 330, 90, 32, ID_BTN_CANCEL_SEND, state->bodyFont);
    EnableWindow(state->btnCancelSend, FALSE);

    state->sendControls = {
        lbl1, state->btnScan, state->listDevices, lblIp, state->editIp,
        lblPort, state->editPort, lblCode, state->editSendCode, lbl2,
        state->btnAddFiles, state->btnAddFolder, state->btnClearFiles,
        state->listFiles, state->chkEncrypt, state->btnSendNow, state->btnCancelSend
    };

    std::string deviceInfo = "This Laptop: " + getLocalHostName() +
                             "    |    WiFi IP: " + getPrimaryLocalIp() +
                             "    |    TCP Port: " + std::to_string(state->config.port);
    state->lblDeviceInfo = createLabel(state, deviceInfo.c_str(), 20, 74, 635, 24, state->boldFont);

    HWND lblCodeTitle = createLabel(state, "Share this Pairing Code with the sender:", 20, 114, 300, 24, state->bodyFont);
    state->lblCodeVal = createLabel(state, state->serverPairingCode.c_str(), 20, 140, 160, 34, state->codeFont, ID_LBL_CODE_VAL);
    state->btnNewCode = createButton(state, "New Code", 190, 144, 100, 28, ID_BTN_NEW_CODE, state->bodyFont);

    HWND lblSaveTo = createLabel(state, "Save received files to:", 20, 196, 200, 22, state->boldFont);
    std::string initialOutDir = (state->config.outputDir == ".") ? "received" : state->config.outputDir;
    state->editOutDir = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", initialOutDir.c_str(),
                                        WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                                        20, 222, 520, 26, state->hwnd,
                                        reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_EDIT_OUT_DIR)),
                                        state->hInstance, nullptr);
    setControlFont(state->editOutDir, state->bodyFont);
    state->btnBrowseOut = createButton(state, "Browse...", 550, 221, 105, 28, ID_BTN_BROWSE_OUT, state->bodyFont);

    state->chkAutoAccept = CreateWindowExA(0, "BUTTON", "Auto-accept transfers with matching pairing code",
                                           WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
                                           20, 266, 380, 24, state->hwnd,
                                           reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_CHK_AUTO_ACCEPT)),
                                           state->hInstance, nullptr);
    setControlFont(state->chkAutoAccept, state->bodyFont);
    if (state->config.autoAccept) {
        SendMessageA(state->chkAutoAccept, BM_SETCHECK, BST_CHECKED, 0);
    }

    state->btnRecvToggle = createButton(state, "Start Receiving", 20, 310, 180, 36, ID_BTN_RECV_TOGGLE, state->boldFont);

    state->recvControls = {
        state->lblDeviceInfo, lblCodeTitle, state->lblCodeVal, state->btnNewCode,
        lblSaveTo, state->editOutDir, state->btnBrowseOut,
        state->chkAutoAccept, state->btnRecvToggle
    };

    state->progressBar = CreateWindowExA(0, PROGRESS_CLASSA, "", WS_CHILD | WS_VISIBLE,
                                         20, 378, 635, 20, state->hwnd,
                                         reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_PROGRESS)),
                                         state->hInstance, nullptr);
    SendMessageA(state->progressBar, PBM_SETRANGE, 0, MAKELPARAM(0, 1000));

    state->lblProgress = createLabel(state, "Ready.", 20, 404, 635, 22, state->bodyFont, ID_LBL_PROGRESS);

    state->editLog = CreateWindowExA(WS_EX_CLIENTEDGE, "EDIT", "",
                                     WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE |
                                         ES_READONLY | ES_AUTOVSCROLL,
                                     20, 430, 635, 130, state->hwnd,
                                     reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_EDIT_LOG)),
                                     state->hInstance, nullptr);
    setControlFont(state->editLog, state->bodyFont);

    DragAcceptFiles(state->hwnd, TRUE);
    switchMode(state, AppMode::Send);
}

LRESULT CALLBACK windowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* state = reinterpret_cast<AppState*>(GetWindowLongPtrA(hwnd, GWLP_USERDATA));

    switch (msg) {
    case WM_CREATE: {
        auto* cs = reinterpret_cast<CREATESTRUCTA*>(lParam);
        state = static_cast<AppState*>(cs->lpCreateParams);
        state->hwnd = hwnd;
        SetWindowLongPtrA(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
        buildUi(state);
        return 0;
    }

    case WM_CTLCOLORSTATIC: {
        if (state != nullptr && state->bgBrush != nullptr) {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            SetBkColor(hdc, RGB(245, 247, 250));
            return reinterpret_cast<LRESULT>(state->bgBrush);
        }
        break;
    }

    case WM_DROPFILES: {
        if (state != nullptr) {
            HDROP hDrop = reinterpret_cast<HDROP>(wParam);
            UINT count = DragQueryFileA(hDrop, 0xFFFFFFFF, nullptr, 0);
            for (UINT i = 0; i < count; ++i) {
                char pathBuf[MAX_PATH]{};
                if (DragQueryFileA(hDrop, i, pathBuf, MAX_PATH) > 0) {
                    addInputPath(state, pathBuf);
                }
            }
            DragFinish(hDrop);
            if (state->mode != AppMode::Send) {
                switchMode(state, AppMode::Send);
            }
        }
        return 0;
    }

    case WM_COMMAND: {
        if (state == nullptr) {
            break;
        }
        int id = LOWORD(wParam);
        int notify = HIWORD(wParam);

        if (id == ID_BTN_MODE_SEND) {
            switchMode(state, AppMode::Send);
        } else if (id == ID_BTN_MODE_RECV) {
            switchMode(state, AppMode::Receive);
        } else if (id == ID_BTN_SCAN) {
            startScan(state);
        } else if (id == ID_LIST_DEVICES && notify == LBN_SELCHANGE) {
            LRESULT sel = SendMessageA(state->listDevices, LB_GETCURSEL, 0, 0);
            if (sel != LB_ERR && static_cast<std::size_t>(sel) < state->devices.size()) {
                const auto& dev = state->devices[static_cast<std::size_t>(sel)];
                SetWindowTextA(state->editIp, dev.ip.c_str());
                SetWindowTextA(state->editPort, std::to_string(dev.tcpPort).c_str());
            }
        } else if (id == ID_BTN_ADD_FILES) {
            openFilePicker(state);
        } else if (id == ID_BTN_ADD_FOLDER) {
            std::string folder;
            if (pickFolderDialog(state->hwnd, "Select folder to send", folder)) {
                addInputPath(state, folder);
            }
        } else if (id == ID_BTN_CLEAR_FILES) {
            state->selectedPaths.clear();
            SendMessageA(state->listFiles, LB_RESETCONTENT, 0, 0);
        } else if (id == ID_BTN_SEND_NOW) {
            startSend(state);
        } else if (id == ID_BTN_CANCEL_SEND) {
            InterlockedExchange(&state->sendCancel, 1);
            EnableWindow(state->btnCancelSend, FALSE);
        } else if (id == ID_BTN_NEW_CODE) {
            state->serverPairingCode = generateRandomPairingCode();
            SetWindowTextA(state->lblCodeVal, state->serverPairingCode.c_str());
        } else if (id == ID_BTN_BROWSE_OUT) {
            std::string folder;
            if (pickFolderDialog(state->hwnd, "Select folder to save incoming files", folder)) {
                SetWindowTextA(state->editOutDir, folder.c_str());
            }
        } else if (id == ID_BTN_RECV_TOGGLE) {
            if (state->serverThread == nullptr) {
                startServer(state);
            } else {
                requestStopServer(state);
            }
        }
        return 0;
    }

    case WM_APP_LOG: {
        std::unique_ptr<std::string> text(reinterpret_cast<std::string*>(lParam));
        if (state != nullptr && text) {
            appendLogText(state, *text);
        }
        return 0;
    }

    case WM_APP_PROGRESS: {
        std::unique_ptr<ProgressPayload> p(reinterpret_cast<ProgressPayload*>(lParam));
        if (state != nullptr && p) {
            int pos = (p->total == 0)
                          ? 1000
                          : static_cast<int>((p->transferred * 1000ULL) / p->total);
            pos = std::min(1000, std::max(0, pos));
            SendMessageA(state->progressBar, PBM_SETPOS, pos, 0);

            int percent = (p->total == 0)
                              ? 100
                              : static_cast<int>((p->transferred * 100ULL) / p->total);
            std::ostringstream oss;
            oss << p->label << ": " << percent << "% ("
                << formatBytes(p->transferred) << " / " << formatBytes(p->total) << ")";
            if (p->speed > 0.0) {
                oss << "  " << formatBytes(static_cast<std::uint64_t>(p->speed)) << "/s";
            }
            SetWindowTextA(state->lblProgress, oss.str().c_str());
        }
        return 0;
    }

    case WM_APP_DEVICES: {
        std::unique_ptr<std::vector<DiscoveredDevice>> found(
            reinterpret_cast<std::vector<DiscoveredDevice>*>(lParam));
        if (state != nullptr && found) {
            state->devices = std::move(*found);
            SendMessageA(state->listDevices, LB_RESETCONTENT, 0, 0);
            if (state->devices.empty()) {
                SendMessageA(state->listDevices, LB_ADDSTRING, 0,
                             reinterpret_cast<LPARAM>("(No nearby laptops found - enter IP manually or click Scan WiFi)"));
                appendLogText(state, "Scan complete: no nearby laptops found.");
            } else {
                for (const auto& d : state->devices) {
                    std::string item = d.hostName + " (" + d.ip + ":" + std::to_string(d.tcpPort) + ")";
                    SendMessageA(state->listDevices, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(item.c_str()));
                }
                SendMessageA(state->listDevices, LB_SETCURSEL, 0, 0);
                SetWindowTextA(state->editIp, state->devices[0].ip.c_str());
                SetWindowTextA(state->editPort, std::to_string(state->devices[0].tcpPort).c_str());
                appendLogText(state, "Found " + std::to_string(state->devices.size()) + " laptop(s).");
            }
        }
        return 0;
    }

    case WM_APP_SCAN_DONE: {
        if (state != nullptr) {
            if (state->scanThread != nullptr) {
                WaitForSingleObject(state->scanThread, 2000);
                CloseHandle(state->scanThread);
                state->scanThread = nullptr;
            }
            EnableWindow(state->btnScan, TRUE);
            SetWindowTextA(state->btnScan, "Scan WiFi");
        }
        return 0;
    }

    case WM_APP_CONFIRM: {
        auto* req = reinterpret_cast<ConfirmPayload*>(lParam);
        if (req != nullptr) {
            if (state == nullptr || state->closing ||
                InterlockedCompareExchange(&state->serverStop, 1, 1) == 1) {
                req->accepted = false;
            } else {
                std::string prompt = "Laptop " + req->clientIp + " wants to send " +
                                     std::to_string(req->fileCount) + " file(s).\n\nAccept transfer?";
                int ans = MessageBoxA(hwnd, prompt.c_str(), "Incoming Transfer - wifi-share",
                                      MB_YESNO | MB_ICONQUESTION | MB_SETFOREGROUND);
                req->accepted = (ans == IDYES);
            }
        }
        return 0;
    }

    case WM_APP_SEND_DONE: {
        if (state != nullptr) {
            if (state->sendThread != nullptr) {
                WaitForSingleObject(state->sendThread, 2000);
                CloseHandle(state->sendThread);
                state->sendThread = nullptr;
            }
            EnableWindow(state->btnSendNow, TRUE);
            EnableWindow(state->btnCancelSend, FALSE);
            SetWindowTextA(state->lblProgress, (wParam == 1) ? "Transfer complete!" : "Transfer stopped or failed.");
        }
        return 0;
    }

    case WM_APP_SERVER_STOPPED: {
        if (state != nullptr) {
            if (state->serverThread != nullptr) {
                WaitForSingleObject(state->serverThread, 2000);
                CloseHandle(state->serverThread);
                state->serverThread = nullptr;
            }
            SetWindowTextA(state->btnRecvToggle, "Start Receiving");
            EnableWindow(state->btnRecvToggle, TRUE);
            EnableWindow(state->editOutDir, TRUE);
            EnableWindow(state->btnBrowseOut, TRUE);
            EnableWindow(state->btnNewCode, TRUE);
            EnableWindow(state->chkAutoAccept, TRUE);
            if (state->mode == AppMode::Receive) {
                SetWindowTextA(state->lblModeStatus, "Mode: Receive (Stopped)");
            } else {
                SetWindowTextA(state->lblModeStatus, "Mode: Send Files");
            }
            appendLogText(state, "Receiver stopped.");
        }
        return 0;
    }

    case WM_CLOSE: {
        if (state != nullptr) {
            state->closing = true;
            InterlockedExchange(&state->sendCancel, 1);
            InterlockedExchange(&state->serverStop, 1);
            waitThreadWithPump(state->scanThread);
            state->scanThread = nullptr;
            waitThreadWithPump(state->sendThread);
            state->sendThread = nullptr;
            waitThreadWithPump(state->serverThread);
            state->serverThread = nullptr;
        }
        DestroyWindow(hwnd);
        return 0;
    }

    case WM_DESTROY: {
        if (state != nullptr) {
            if (state->titleFont != nullptr) DeleteObject(state->titleFont);
            if (state->boldFont != nullptr) DeleteObject(state->boldFont);
            if (state->bodyFont != nullptr) DeleteObject(state->bodyFont);
            if (state->codeFont != nullptr) DeleteObject(state->codeFont);
            if (state->bgBrush != nullptr) DeleteObject(state->bgBrush);
        }
        PostQuitMessage(0);
        return 0;
    }
    }

    return DefWindowProcA(hwnd, msg, wParam, lParam);
}

}

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE, LPSTR, int nCmdShow) {
    InitCommonControls();
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    try {
        WsaGuard wsa;

        AppState state;
        state.hInstance = hInstance;
        loadConfigFile("wifi-share.conf", state.config);
        state.logger.reset(new Logger(state.config.logFile));
        state.serverPairingCode = generateRandomPairingCode();

        const char* kClassName = "WifiShareGuiWindow";
        WNDCLASSEXA wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = windowProc;
        wc.hInstance = hInstance;
        wc.hCursor = LoadCursorA(nullptr, IDC_ARROW);
        wc.hIcon = LoadIconA(nullptr, IDI_APPLICATION);
        wc.hbrBackground = CreateSolidBrush(RGB(245, 247, 250));
        wc.lpszClassName = kClassName;

        if (RegisterClassExA(&wc) == 0) {
            MessageBoxA(nullptr, "Failed to register window class.", "wifi-share", MB_ICONERROR);
            CoUninitialize();
            return 1;
        }

        int screenW = GetSystemMetrics(SM_CXSCREEN);
        int screenH = GetSystemMetrics(SM_CYSCREEN);
        int x = std::max(0, (screenW - kWinWidth) / 2);
        int y = std::max(0, (screenH - kWinHeight) / 2);

        HWND hwnd = CreateWindowExA(0, kClassName, "wifi-share",
                                    WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
                                    x, y, kWinWidth, kWinHeight,
                                    nullptr, nullptr, hInstance, &state);
        if (hwnd == nullptr) {
            MessageBoxA(nullptr, "Failed to create application window.", "wifi-share", MB_ICONERROR);
            DeleteObject(wc.hbrBackground);
            CoUninitialize();
            return 1;
        }

        ShowWindow(hwnd, nCmdShow);
        UpdateWindow(hwnd);

        MSG msg{};
        while (GetMessageA(&msg, nullptr, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }

        UnregisterClassA(kClassName, hInstance);
        DeleteObject(wc.hbrBackground);
    } catch (const std::exception& ex) {
        MessageBoxA(nullptr, ex.what(), "wifi-share error", MB_ICONERROR);
        CoUninitialize();
        return 1;
    }

    CoUninitialize();
    return 0;
}
