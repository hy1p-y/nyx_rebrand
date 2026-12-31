#pragma once
// Paraxit-equivalent ADB bring-up: exactly the commands observed in AotForms/Adb.cs and the
// Client.dll UTF-16 strings (shell "getprop ro.secure ; bstk/su", ps, monkey launcher, maps grep).
// Pure helpers first (unit-tested without Windows); Windows session below.
#include <string>
#include <vector>

namespace pxadb {

inline const char* kRootShellArg = "shell \"getprop ro.secure ; /boot/android/android/system/xbin/bstk/su\"";
inline const char* kLaunchMonkey = "shell monkey -p com.dts.freefireth -c android.intent.category.LAUNCHER 1";
inline const char* kMapsCmd      = "cat /proc/$(pidof com.dts.freefireth)/maps | grep libil2cpp.so";

inline std::vector<std::string> BootstrapArgs() { return { "kill-server", "devices" }; }
inline bool PsHasGame(const std::string& out)  { return out.find("com.dts.freefireth") != std::string::npos; }
inline bool MapsHasLib(const std::string& out) { return out.find("libil2cpp.so") != std::string::npos; }

} // namespace pxadb

#if defined(_WIN32) && !defined(PXADB_PURE_ONLY)
// Needs ADBZapi.hpp (AdbShellCmdZ) included before this header.
#include <Windows.h>
#include <cstdio>

namespace pxadb {

// One long-lived `HD-Adb.exe shell "<su>"` process with stdin/stdout pipes. Paraxit keeps this
// shell open and feeds `ps` / maps queries into it instead of spawning a new su shell per command.
class Shell {
public:
    bool Open() {
        SECURITY_ATTRIBUTES sa{};
        sa.nLength = sizeof(sa);
        sa.bInheritHandle = TRUE;
        if (!CreatePipe(&outR, &outW, &sa, 0)) return false;
        if (!SetHandleInformation(outR, HANDLE_FLAG_INHERIT, 0)) { Close(); return false; }
        if (!CreatePipe(&inR, &inW, &sa, 0)) { Close(); return false; }
        if (!SetHandleInformation(inW, HANDLE_FLAG_INHERIT, 0)) { Close(); return false; }

        STARTUPINFOA si{};
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
        si.hStdError = outW;
        si.hStdOutput = outW;
        si.hStdInput = inR;
        si.wShowWindow = SW_HIDE;

        std::string cmd = AdbShellCmdZ(kRootShellArg);
        if (!CreateProcessA(NULL, const_cast<LPSTR>(cmd.c_str()), NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
            Close();
            return false;
        }
        CloseHandle(outW); outW = NULL;
        CloseHandle(inR);  inR  = NULL;

        // Wait for first output (the root shell prompt / error) like Paraxit's Thread.Sleep(1) spin.
        DWORD t0 = GetTickCount();
        while (GetTickCount() - t0 < 4000) {
            DWORD avail = 0;
            if (PeekNamedPipe(outR, NULL, 0, NULL, &avail, NULL) && avail) break;
            if (WaitForSingleObject(pi.hProcess, 5) == WAIT_OBJECT_0) break;
        }
        return true;
    }

    void Close() {
        if (inW) {   // ask the root shell to exit cleanly before terminating the adb client
            DWORD wr = 0; const char* bye = "exit\n";
            WriteFile(inW, bye, (DWORD)strlen(bye), &wr, NULL);
        }
        if (pi.hProcess) WaitForSingleObject(pi.hProcess, 200);
        if (inW)  { CloseHandle(inW);  inW  = NULL; }
        if (outR) { CloseHandle(outR); outR = NULL; }
        if (outW) { CloseHandle(outW); outW = NULL; }
        if (inR)  { CloseHandle(inR);  inR  = NULL; }
        if (pi.hProcess) {
            TerminateProcess(pi.hProcess, 0);
            CloseHandle(pi.hProcess); pi.hProcess = NULL;
        }
        if (pi.hThread) { CloseHandle(pi.hThread); pi.hThread = NULL; }
    }

    bool IsOpen() const { return pi.hProcess != NULL && inW != NULL && outR != NULL; }

    // Writes cmd + "\n" and drains output until 40 ms quiet or timeoutMs. CR stripped.
    std::string Run(const std::string& cmd, DWORD timeoutMs = 1500) {
        std::string out;
        if (!IsOpen()) return out;
        DWORD written = 0;
        std::string line = cmd + "\n";
        if (!WriteFile(inW, line.c_str(), (DWORD)line.size(), &written, NULL)) return out;

        CHAR buf[512];
        DWORD t0 = GetTickCount(), lastData = t0;
        for (;;) {
            DWORD avail = 0;
            if (!PeekNamedPipe(outR, NULL, 0, NULL, &avail, NULL)) break;
            if (avail) {
                DWORD rd = 0;
                DWORD want = avail < sizeof(buf) - 1 ? avail : (DWORD)(sizeof(buf) - 1);
                if (!ReadFile(outR, buf, want, &rd, NULL) || rd == 0) break;
                for (DWORD i = 0; i < rd; ++i) if (buf[i] != '\r') out += buf[i];
                lastData = GetTickCount();
                continue;
            }
            DWORD now = GetTickCount();
            if (now - t0 > timeoutMs) break;
            if (!out.empty() && now - lastData > 40) break;
            Sleep(5);
        }
        return out;
    }

private:
    PROCESS_INFORMATION pi{};
    HANDLE outR = NULL, outW = NULL, inR = NULL, inW = NULL;
};

} // namespace pxadb
#endif
