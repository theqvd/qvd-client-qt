// qvdusbhelper_service.cpp
//
// Privileged USB/IP helper service for Windows (QVD Client).
//
// Purpose
// -------
// usbipd-win requires the *process* invoking `usbipd bind/unbind` to be
// elevated (it checks write access to HKLM\SOFTWARE\usbipd-win). For the
// banking/telco audience of this client, a per-operation UAC prompt is not
// acceptable. This tiny Win32 service runs as LocalSystem (always elevated,
// no interactive session, hence no UAC possible) and performs bind/unbind on
// behalf of a *non-elevated* QVD client, over a named pipe with a restrictive
// ACL. It is the Windows analogue of the Linux setuid `qvdusbiphelper`:
// minimal surface, strict whitelist, no generic "run this" command.
//
// Protocol (message-mode named pipe \\.\pipe\QvdUsbHelper)
// -------------------------------------------------------
//   Client -> Service :  "BIND <busid>"   or  "UNBIND <busid>"
//   Service -> Client :  "OK <exitcode>"  or  "ERR <reason>"
// <busid> MUST match ^[0-9]+-[0-9]+(\.[0-9]+)*$ (the usbipd BUSID format).
// Anything else is rejected without launching any process. There is no shell
// interpretation: usbipd.exe is launched via CreateProcessW with an argument
// vector we build ourselves.
//
// Security decisions (see report for rationale):
//  * LocalSystem: required so usbipd's elevation/registry-ACL check passes.
//    A least-privilege service account does NOT satisfy usbipd's admin check,
//    so LocalSystem is the correct, PoC-validated choice.
//  * Pipe DACL: SYSTEM + Administrators (full), plus the local group created
//    by the installer ("QvdUsbUsers") with connect/read/write only (NOT
//    FILE_CREATE_PIPE_INSTANCE). No Everyone, no ANONYMOUS LOGON. If the group
//    is absent (e.g. manual/dev install) we fall back to Authenticated Users
//    and log a loud warning.
//  * FILE_FLAG_FIRST_PIPE_INSTANCE: the service refuses to start if the pipe
//    name is already squatted, closing the pipe-squatting race.
//  * Every request is audited (caller SID + resolved name + op + busid +
//    result) to C:\ProgramData\QVD\qvdusbhelper.log.
//
// Build (standalone, no Qt):
//   cl /EHsc /W4 qvdusbhelper_service.cpp /link advapi32.lib
//
// Install (installer does this elevated; equivalent by hand):
//   sc create QvdUsbHelper binPath= "C:\...\qvdusbhelper.exe" start= auto obj= LocalSystem
//   sc start  QvdUsbHelper

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif

#include <windows.h>
#include <sddl.h>
#include <aclapi.h>

#include <string>
#include <regex>
#include <cstdio>

#pragma comment(lib, "advapi32.lib")

static const wchar_t *QVD_SERVICE_NAME = L"QvdUsbHelper";
static const wchar_t *QVD_PIPE_NAME     = L"\\\\.\\pipe\\QvdUsbHelper";
// No spaces on purpose: the installer registers this group by shelling out to
// net.exe, and a space-separated line -- reassembled by QtIFW's
// addElevatedOperation into a single Windows command line, then re-split by
// CommandLineToArgvW -- needs every space-containing token quoted just right
// or net.exe silently misparses it as extra positional arguments. That broke
// live installs in practice (verified: unquoted, "localgroup QVD USB Users
// Users /add" was read as four separate tokens instead of a group name plus
// a member; quoted, a different net.exe invocation in the same script still
// failed). Renaming instead of chasing quoting rules across two more layers.
static const wchar_t *QVD_GROUP_NAME    = L"QvdUsbUsers";
static const wchar_t *QVD_LOG_DIR       = L"C:\\ProgramData\\QVD";
static const wchar_t *QVD_LOG_PATH      = L"C:\\ProgramData\\QVD\\qvdusbhelper.log";

// usbipd BUSID: N-N or N-N.N.N...
static const std::regex BUSID_RE("^[0-9]+-[0-9]+(\\.[0-9]+)*$");

static SERVICE_STATUS        g_status = {};
static SERVICE_STATUS_HANDLE g_statusHandle = nullptr;
static HANDLE                g_stopEvent = nullptr;

// ---------------------------------------------------------------- logging ---

static void logLine(const std::wstring &msg)
{
    CreateDirectoryW(QVD_LOG_DIR, nullptr);
    HANDLE h = CreateFileW(QVD_LOG_PATH, FILE_APPEND_DATA, FILE_SHARE_READ, nullptr,
                           OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return;

    SYSTEMTIME st;
    GetLocalTime(&st);
    wchar_t line[1024];
    int n = _snwprintf_s(line, _countof(line), _TRUNCATE,
                         L"%04d-%02d-%02d %02d:%02d:%02d  %s\r\n",
                         st.wYear, st.wMonth, st.wDay,
                         st.wHour, st.wMinute, st.wSecond, msg.c_str());
    if (n > 0) {
        // Write as UTF-8 so the file is readable with normal tools.
        int bytes = WideCharToMultiByte(CP_UTF8, 0, line, n, nullptr, 0, nullptr, nullptr);
        if (bytes > 0) {
            std::string utf8(static_cast<size_t>(bytes), '\0');
            WideCharToMultiByte(CP_UTF8, 0, line, n, &utf8[0], bytes, nullptr, nullptr);
            DWORD written = 0;
            WriteFile(h, utf8.data(), static_cast<DWORD>(utf8.size()), &written, nullptr);
        }
    }
    CloseHandle(h);
}

// ------------------------------------------------------------ pipe security ---

// Build a SECURITY_ATTRIBUTES granting: SYSTEM + Administrators full control,
// and the authorized group connect/read/write (no create-instance right).
// Caller must free psd (LocalFree) and the returned SA points into it.
static bool buildPipeSecurity(SECURITY_ATTRIBUTES *sa, PSECURITY_DESCRIPTOR *outSd)
{
    // Resolve the authorized principal SID string.
    // Preferred: dedicated local group "QvdUsbUsers". Fallback: Authenticated
    // Users (S-1-5-11) with a warning.
    std::wstring authSidStr;

    BYTE sidBuf[SECURITY_MAX_SID_SIZE];
    DWORD sidLen = sizeof(sidBuf);
    wchar_t domain[256];
    DWORD domLen = _countof(domain);
    SID_NAME_USE use;
    if (LookupAccountNameW(nullptr, QVD_GROUP_NAME, sidBuf, &sidLen,
                           domain, &domLen, &use)) {
        LPWSTR s = nullptr;
        if (ConvertSidToStringSidW(sidBuf, &s)) {
            authSidStr = s;
            LocalFree(s);
        }
    }
    if (authSidStr.empty()) {
        logLine(L"WARN: local group '" + std::wstring(QVD_GROUP_NAME) +
                L"' not found; falling back to Authenticated Users (S-1-5-11)");
        authSidStr = L"S-1-5-11"; // Authenticated Users
    } else {
        logLine(L"Pipe ACL authorized principal SID: " + authSidStr);
    }

    // SDDL:
    //   O:SY G:SY               owner/group = SYSTEM
    //   D:P                     protected DACL (no inheritance)
    //   (A;;FA;;;SY)            SYSTEM       full
    //   (A;;FA;;;BA)            Administrators full
    //   (A;;GRGW;;;<auth>)      authorized group: generic read+write only
    //
    // GRGW maps to connect/read/write on a pipe but NOT create-instance, so an
    // authorized user cannot spawn a rogue server instance of this pipe.
    std::wstring sddl =
        L"O:SYG:SYD:P"
        L"(A;;FA;;;SY)"
        L"(A;;FA;;;BA)"
        L"(A;;GRGW;;;" + authSidStr + L")";

    PSECURITY_DESCRIPTOR sd = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
            sddl.c_str(), SDDL_REVISION_1, &sd, nullptr)) {
        logLine(L"ERROR: ConvertStringSecurityDescriptor failed, gle=" +
                std::to_wstring(GetLastError()));
        return false;
    }

    sa->nLength = sizeof(SECURITY_ATTRIBUTES);
    sa->lpSecurityDescriptor = sd;
    sa->bInheritHandle = FALSE;
    *outSd = sd;
    return true;
}

// ------------------------------------------------------------- caller info ---

// Impersonate the connected client just long enough to read its SID, then
// revert. We must revert BEFORE running usbipd so it runs as SYSTEM.
static std::wstring callerIdentity(HANDLE pipe)
{
    std::wstring result = L"<unknown>";
    if (!ImpersonateNamedPipeClient(pipe))
        return result + L" (impersonate gle=" + std::to_wstring(GetLastError()) + L")";

    HANDLE token = nullptr;
    if (OpenThreadToken(GetCurrentThread(), TOKEN_QUERY, TRUE, &token)) {
        DWORD len = 0;
        GetTokenInformation(token, TokenUser, nullptr, 0, &len);
        if (len) {
            std::string buf(len, '\0');
            if (GetTokenInformation(token, TokenUser, &buf[0], len, &len)) {
                PSID sid = reinterpret_cast<TOKEN_USER *>(&buf[0])->User.Sid;
                LPWSTR sidStr = nullptr;
                if (ConvertSidToStringSidW(sid, &sidStr)) {
                    result = sidStr;
                    LocalFree(sidStr);
                }
                wchar_t name[256], dom[256];
                DWORD nlen = _countof(name), dlen = _countof(dom);
                SID_NAME_USE use;
                if (LookupAccountSidW(nullptr, sid, name, &nlen, dom, &dlen, &use))
                    result += L" (" + std::wstring(dom) + L"\\" + name + L")";
            }
        }
        CloseHandle(token);
    }
    RevertToSelf();
    return result;
}

// ------------------------------------------------------------- usbipd exec ---

static std::wstring findUsbipd()
{
    const wchar_t *fixed = L"C:\\Program Files\\usbipd-win\\usbipd.exe";
    if (GetFileAttributesW(fixed) != INVALID_FILE_ATTRIBUTES)
        return fixed;
    wchar_t path[MAX_PATH];
    if (SearchPathW(nullptr, L"usbipd", L".exe", MAX_PATH, path, nullptr))
        return path;
    return L"";
}

// Run: usbipd.exe <verb> --busid <busid>. Returns process exit code, or -1 on
// launch failure. Uses CreateProcessW with an argv we control (no shell).
static int runUsbipd(const std::wstring &verb, const std::wstring &busid)
{
    std::wstring exe = findUsbipd();
    if (exe.empty()) {
        logLine(L"ERROR: usbipd.exe not found");
        return -1;
    }
    // Command line. busid is already regex-validated to [0-9.-] only, so there
    // is nothing to quote-escape, but we build the vector explicitly anyway.
    std::wstring cmd = L"\"" + exe + L"\" " + verb + L" --busid " + busid;

    std::wstring mutableCmd = cmd; // CreateProcessW may modify the buffer.
    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi = {};

    if (!CreateProcessW(exe.c_str(), &mutableCmd[0], nullptr, nullptr, FALSE,
                        CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        logLine(L"ERROR: CreateProcess failed for usbipd, gle=" +
                std::to_wstring(GetLastError()));
        return -1;
    }
    WaitForSingleObject(pi.hProcess, 30000);
    DWORD code = static_cast<DWORD>(-1);
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return static_cast<int>(code);
}

// -------------------------------------------------------- request handling ---

static void handleClient(HANDLE pipe)
{
    // The pipe is created with FILE_FLAG_OVERLAPPED, so all I/O is overlapped.
    // We wait with a timeout so a client that connects but never sends cannot
    // wedge the (single-threaded) server.
    char buf[512] = {};
    DWORD read = 0;
    {
        OVERLAPPED rov = {};
        rov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        BOOL ok = ReadFile(pipe, buf, sizeof(buf) - 1, nullptr, &rov);
        if (!ok && GetLastError() == ERROR_IO_PENDING) {
            if (WaitForSingleObject(rov.hEvent, 5000) != WAIT_OBJECT_0) {
                CancelIo(pipe);
                CloseHandle(rov.hEvent);
                return;
            }
        }
        if (!GetOverlappedResult(pipe, &rov, &read, FALSE) || read == 0) {
            CloseHandle(rov.hEvent);
            return;
        }
        CloseHandle(rov.hEvent);
    }
    buf[read] = '\0';

    std::string req(buf);
    // Trim trailing CR/LF/space.
    while (!req.empty() && (req.back() == '\n' || req.back() == '\r' || req.back() == ' '))
        req.pop_back();

    std::wstring caller = callerIdentity(pipe);

    // Parse "<VERB> <busid>".
    std::string verb, busid;
    size_t sp = req.find(' ');
    if (sp != std::string::npos) {
        verb = req.substr(0, sp);
        busid = req.substr(sp + 1);
    } else {
        verb = req;
    }

    auto reply = [&](const std::string &s) {
        OVERLAPPED wov = {};
        wov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        DWORD written = 0;
        BOOL ok = WriteFile(pipe, s.data(), static_cast<DWORD>(s.size()), nullptr, &wov);
        if (!ok && GetLastError() == ERROR_IO_PENDING)
            WaitForSingleObject(wov.hEvent, 5000);
        GetOverlappedResult(pipe, &wov, &written, FALSE);
        CloseHandle(wov.hEvent);
    };

    std::wstring usbVerb;
    if (verb == "BIND")        usbVerb = L"bind";
    else if (verb == "UNBIND") usbVerb = L"unbind";
    else {
        logLine(L"REJECT unknown-verb caller=" + caller);
        reply("ERR unknown-command");
        return;
    }

    if (!std::regex_match(busid, BUSID_RE)) {
        // Log the raw (untrusted) busid escaped-ish for audit; do NOT run.
        std::wstring wbus(busid.begin(), busid.end());
        logLine(L"REJECT bad-busid verb=" + usbVerb + L" busid=<" + wbus +
                L"> caller=" + caller);
        reply("ERR invalid-busid");
        return;
    }

    std::wstring wbus(busid.begin(), busid.end());
    logLine(L"REQUEST verb=" + usbVerb + L" busid=" + wbus + L" caller=" + caller);

    int code = runUsbipd(usbVerb, wbus);
    logLine(L"RESULT  verb=" + usbVerb + L" busid=" + wbus +
            L" exit=" + std::to_wstring(code) + L" caller=" + caller);

    char out[64];
    _snprintf_s(out, sizeof(out), _TRUNCATE, "OK %d", code);
    if (code < 0)
        reply("ERR usbipd-launch-failed");
    else
        reply(out);
}

// ------------------------------------------------------------- server loop ---

static void serverLoop()
{
    SECURITY_ATTRIBUTES sa;
    PSECURITY_DESCRIPTOR sd = nullptr;
    if (!buildPipeSecurity(&sa, &sd)) {
        logLine(L"FATAL: could not build pipe security; service exiting");
        return;
    }

    bool firstInstance = true;
    while (WaitForSingleObject(g_stopEvent, 0) != WAIT_OBJECT_0) {
        // FILE_FLAG_OVERLAPPED is required so ConnectNamedPipe returns
        // ERROR_IO_PENDING and we can wait on the stop event concurrently;
        // without it ConnectNamedPipe blocks and the service cannot stop.
        DWORD openMode = PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED;
        if (firstInstance)
            openMode |= FILE_FLAG_FIRST_PIPE_INSTANCE; // refuse if squatted

        HANDLE pipe = CreateNamedPipeW(
            QVD_PIPE_NAME, openMode,
            PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
            PIPE_UNLIMITED_INSTANCES, 1024, 1024, 0, &sa);

        if (pipe == INVALID_HANDLE_VALUE) {
            DWORD gle = GetLastError();
            logLine(L"FATAL: CreateNamedPipe failed gle=" + std::to_wstring(gle) +
                    (firstInstance && gle == ERROR_ACCESS_DENIED
                         ? L" (pipe name already in use / squatted?)" : L""));
            break;
        }
        firstInstance = false;

        // Overlapped connect so we can wake on either a client connection or
        // the service stop event.
        OVERLAPPED ov = {};
        ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        BOOL connected = ConnectNamedPipe(pipe, &ov);
        DWORD gle = GetLastError();
        if (!connected && gle == ERROR_IO_PENDING) {
            HANDLE waits[2] = { ov.hEvent, g_stopEvent };
            DWORD w = WaitForMultipleObjects(2, waits, FALSE, INFINITE);
            if (w == WAIT_OBJECT_0 + 1) {
                CancelIo(pipe);
                CloseHandle(ov.hEvent);
                CloseHandle(pipe);
                break;
            }
        } else if (!connected && gle != ERROR_PIPE_CONNECTED) {
            CloseHandle(ov.hEvent);
            CloseHandle(pipe);
            continue;
        }
        CloseHandle(ov.hEvent);

        handleClient(pipe);
        FlushFileBuffers(pipe);
        DisconnectNamedPipe(pipe);
        CloseHandle(pipe);
    }

    if (sd) LocalFree(sd);
}

// ----------------------------------------------------------- service glue ---

static void setState(DWORD state, DWORD checkpoint = 0)
{
    g_status.dwCurrentState = state;
    g_status.dwControlsAccepted = (state == SERVICE_START_PENDING) ? 0 : SERVICE_ACCEPT_STOP;
    g_status.dwCheckPoint = checkpoint;
    g_status.dwWaitHint = 3000;
    SetServiceStatus(g_statusHandle, &g_status);
}

static void WINAPI serviceCtrl(DWORD ctrl)
{
    if (ctrl == SERVICE_CONTROL_STOP || ctrl == SERVICE_CONTROL_SHUTDOWN) {
        setState(SERVICE_STOP_PENDING);
        SetEvent(g_stopEvent);
    }
}

static void WINAPI serviceMain(DWORD, LPWSTR *)
{
    g_statusHandle = RegisterServiceCtrlHandlerW(QVD_SERVICE_NAME, serviceCtrl);
    if (!g_statusHandle)
        return;
    g_status.dwServiceType = SERVICE_WIN32_OWN_PROCESS;

    setState(SERVICE_START_PENDING, 1);
    g_stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);

    setState(SERVICE_RUNNING);
    logLine(L"Service started (LocalSystem).");
    serverLoop();
    logLine(L"Service stopping.");

    if (g_stopEvent) CloseHandle(g_stopEvent);
    setState(SERVICE_STOPPED);
}

int wmain(int argc, wchar_t **argv)
{
    // Allow "console mode" for manual testing: qvdusbhelper.exe --console
    if (argc >= 2 && (wcscmp(argv[1], L"--console") == 0)) {
        g_stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        wprintf(L"Running in console mode. Ctrl-C to stop.\n");
        serverLoop();
        return 0;
    }

    SERVICE_TABLE_ENTRYW table[] = {
        { const_cast<LPWSTR>(QVD_SERVICE_NAME), serviceMain },
        { nullptr, nullptr }
    };
    if (!StartServiceCtrlDispatcherW(table)) {
        // Not started by SCM.
        fwprintf(stderr, L"This is a Windows service. Use --console to run interactively.\n");
        return 1;
    }
    return 0;
}
