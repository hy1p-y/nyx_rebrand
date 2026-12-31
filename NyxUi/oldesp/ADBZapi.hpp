#pragma once
#include <Windows.h>
#include <iostream>
#include <string>
#include <sstream>
#include <iomanip>
#include <Psapi.h>
#include "Process.hpp"

// --- adb invocation: reference parity (AotForms Adb.cs) ----------------------------
// The reference never passes -s and never calls `adb connect`: it runs
//   HD-Adb kill-server ; HD-Adb devices ; HD-Adb shell "getprop ro.secure ; bstk/su"
// and adb's own port scan (5555 -> emulator-5554) finds the one running emulator.
inline std::string AdbShellCmdZ(const std::string& tail) {
    return ".\\HD-Adb " + tail;
}


std::string GetExeDirectoryZ() {
    char path[MAX_PATH];
    GetModuleFileNameA(NULL, path, MAX_PATH);

    std::string fullPath(path);
    size_t lastSlashIndex = fullPath.find_last_of("\\/");
    if (lastSlashIndex != std::string::npos) {
        return fullPath.substr(0, lastSlashIndex);
    }
    return "";
}

std::string GetExeDirectoryPIDZ(DWORD processID) {
    char path[MAX_PATH];
    HANDLE hProcess = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE, processID);

    if (hProcess) {
        if (GetModuleFileNameExA(hProcess, NULL, path, MAX_PATH)) {
            std::string fullPath(path);
            size_t lastSlashIndex = fullPath.find_last_of("\\/");
            CloseHandle(hProcess);
            if (lastSlashIndex != std::string::npos) {
                return fullPath.substr(0, lastSlashIndex);
            }
        }
        CloseHandle(hProcess);
    }

    return "";
}

bool CambiarDirectoryZ(const std::string& path) {
    return SetCurrentDirectoryA(path.c_str());
}

void KillAdbZ() {
    DWORD ProcIdAdb = GetProcZ("adb.exe");
    DWORD ProcIdAdb2 = 0;
    KillProcZ(ProcIdAdb);
    if (IsProcRunZ("adb.exe", ProcIdAdb2)) {
        ForgeKillProcZ(ProcIdAdb2);
    }
    DWORD ProcIdAdbHD = GetProcZ("HD-Adb.exe");
    DWORD ProcIdAdbHD2 = 0;
    KillProcZ(ProcIdAdbHD);
    if (IsProcRunZ("HD-Adb.exe", ProcIdAdbHD2)) {
        ForgeKillProcZ(ProcIdAdbHD2);
    }
}

std::string ExtraerLibAddressZ(const std::string& input) {
    // BlueStacks maps ARM-translated libil2cpp.so twice with offset 0: first a whole-file
    // translator copy (not the ELF image; reading InitBase there returns 0), then the real
    // loaded ELF. The real base is the offset-0 map followed closely by the next libil2cpp
    // mapping (its second PT_LOAD segment).
    struct LibMapZ { uintptr_t start, end, offset; };
    std::vector<LibMapZ> maps;
    std::istringstream lines(input);
    std::string line;
    while (std::getline(lines, line)) {
        if (line.find("libil2cpp.so") == std::string::npos) continue;
        std::istringstream fields(line);
        std::string range, perms, offStr;
        if (!(fields >> range >> perms >> offStr)) continue;
        std::size_t dash = range.find('-');
        if (dash == std::string::npos) continue;
        std::string startStr = range.substr(0, dash), endStr = range.substr(dash + 1);
        char* e1 = nullptr; char* e2 = nullptr; char* e3 = nullptr;
        unsigned long long start = strtoull(startStr.c_str(), &e1, 16);
        unsigned long long end = strtoull(endStr.c_str(), &e2, 16);
        unsigned long long off = strtoull(offStr.c_str(), &e3, 16);
        if (e1 == startStr.c_str() || *e1 || e2 == endStr.c_str() || *e2 || e3 == offStr.c_str() || *e3) continue;
        maps.push_back({ (uintptr_t)start, (uintptr_t)end, (uintptr_t)off });
    }
    if (!maps.empty()) {
        uintptr_t pick = 0;
        uintptr_t firstZero = 0;
        for (std::size_t i = 0; i < maps.size(); ++i) {
            if (maps[i].offset != 0) continue;
            if (!firstZero) firstZero = maps[i].start;
            for (std::size_t j = 0; j < maps.size(); ++j) {
                if (i == j || maps[j].start <= maps[i].end) continue;
                if (maps[j].start - maps[i].end <= 0x10000) { pick = maps[i].start; break; }
            }
            if (pick) break;
        }
        if (!pick) pick = firstZero ? firstZero : maps.front().start;
        std::ostringstream hex;
        hex << std::hex << (unsigned long long)pick;
        return hex.str();
    }
    std::size_t pos = input.find('-');
    if (pos == std::string::npos) return "";
    std::size_t start = input.find_last_of(" \t\r\n", pos);  // full start token, 32- or 64-bit
    start = (start == std::string::npos) ? 0 : start + 1;
    if (pos <= start) return "";
    return input.substr(start, pos - start);
}

inline uintptr_t uIntExtrZ(std::string c, int base = 16) {
    static_assert(sizeof(uintptr_t) == sizeof(unsigned long)
        || sizeof(uintptr_t) == sizeof(unsigned long long),
        "Please add string to handle conversion for this architecture.");
    if (sizeof(uintptr_t) == sizeof(unsigned long)) {
        return strtoul(c.c_str(), nullptr, base);
    }
    return strtoull(c.c_str(), nullptr, base);
}

std::string ShellGetAddressZ(const std::string& firstCommand, const std::string& secondCommand) {
    HANDLE hStdOutRead, hStdOutWrite;
    HANDLE hStdInRead, hStdInWrite;

    SECURITY_ATTRIBUTES sa;
    sa.nLength = sizeof(SECURITY_ATTRIBUTES);
    sa.bInheritHandle = TRUE;
    sa.lpSecurityDescriptor = NULL;

    if (!CreatePipe(&hStdOutRead, &hStdOutWrite, &sa, 0)) {
        std::cerr << "CreatePipe failed: " << GetLastError() << std::endl;
        return 0;
    }
    if (!SetHandleInformation(hStdOutRead, HANDLE_FLAG_INHERIT, 0)) {
        std::cerr << "SetHandleInformation failed: " << GetLastError() << std::endl;
        return 0;
    }

    if (!CreatePipe(&hStdInRead, &hStdInWrite, &sa, 0)) {
        std::cerr << "CreatePipe failed: " << GetLastError() << std::endl;
        return 0;
    }
    if (!SetHandleInformation(hStdInWrite, HANDLE_FLAG_INHERIT, 0)) {
        std::cerr << "SetHandleInformation failed: " << GetLastError() << std::endl;
        return 0;
    }

    STARTUPINFOA si;
    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    si.hStdError = hStdOutWrite;
    si.hStdOutput = hStdOutWrite;
    si.hStdInput = hStdInRead;
    si.dwFlags |= STARTF_USESTDHANDLES;
    si.wShowWindow = SW_HIDE;

    PROCESS_INFORMATION pi;
    ZeroMemory(&pi, sizeof(pi));

    std::string shellCmd = AdbShellCmdZ("shell");
    if (!CreateProcessA(NULL, const_cast<LPSTR>(shellCmd.c_str()), NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
        std::cerr << "CreateProcess failed: " << GetLastError() << std::endl;
        return 0;
    }

    CloseHandle(hStdOutWrite);
    CloseHandle(hStdInRead);

    DWORD written;
    std::string commands = firstCommand + "\n" + secondCommand + "\n";
    if (!WriteFile(hStdInWrite, commands.c_str(), commands.length(), &written, NULL)) {
        std::cerr << "WriteFile failed: " << GetLastError() << std::endl;
        return 0;
    }
    CloseHandle(hStdInWrite);

    CHAR buffer[128];
    DWORD read;
    std::string output;
    while (ReadFile(hStdOutRead, buffer, sizeof(buffer) - 1, &read, NULL) && read > 0) {
        buffer[read] = '\0';
        output += buffer;
    }

    WaitForSingleObject(pi.hProcess, INFINITE);

    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    CloseHandle(hStdOutRead);

    return ExtraerLibAddressZ(output);
}

std::string ShellGetAddressNoSuZ(const std::string& comand) {
    HANDLE hStdOutRead, hStdOutWrite;
    HANDLE hStdInRead, hStdInWrite;

    SECURITY_ATTRIBUTES sa;
    sa.nLength = sizeof(SECURITY_ATTRIBUTES);
    sa.bInheritHandle = TRUE;
    sa.lpSecurityDescriptor = NULL;
    if (!CreatePipe(&hStdOutRead, &hStdOutWrite, &sa, 0)) {
        std::cerr << "CreatePipe failed: " << GetLastError() << std::endl;
        return 0;
    }
    if (!SetHandleInformation(hStdOutRead, HANDLE_FLAG_INHERIT, 0)) {
        std::cerr << "SetHandleInformation failed: " << GetLastError() << std::endl;
        return 0;
    }

    if (!CreatePipe(&hStdInRead, &hStdInWrite, &sa, 0)) {
        std::cerr << "CreatePipe failed: " << GetLastError() << std::endl;
        return 0;
    }
    if (!SetHandleInformation(hStdInWrite, HANDLE_FLAG_INHERIT, 0)) {
        std::cerr << "SetHandleInformation failed: " << GetLastError() << std::endl;
        return 0;
    }

    STARTUPINFOA si;
    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    si.hStdError = hStdOutWrite;
    si.hStdOutput = hStdOutWrite;
    si.hStdInput = hStdInRead;
    si.dwFlags |= STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;

    PROCESS_INFORMATION pi;
    ZeroMemory(&pi, sizeof(pi));

    std::string suCmd = AdbShellCmdZ("shell \"getprop ro.secure ; /boot/android/android/system/xbin/bstk/su\"");
    if (!CreateProcessA(NULL, const_cast<LPSTR>(suCmd.c_str()), NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
        std::cerr << "CreateProcess failed: " << GetLastError() << std::endl;
        return 0;
    }

    CloseHandle(hStdOutWrite);
    CloseHandle(hStdInRead);

    DWORD written;
    std::string commands = comand + "\n";
    if (!WriteFile(hStdInWrite, commands.c_str(), commands.length(), &written, NULL)) {
        std::cerr << "WriteFile failed: " << GetLastError() << std::endl;
        return 0;
    }
    CloseHandle(hStdInWrite);

    CHAR buffer[128];
    DWORD read;
    std::string output;
    while (ReadFile(hStdOutRead, buffer, sizeof(buffer) - 1, &read, NULL) && read > 0) {
        buffer[read] = '\0';
        output += buffer;
    }

    WaitForSingleObject(pi.hProcess, INFINITE);

    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    CloseHandle(hStdOutRead);

    return ExtraerLibAddressZ(output);
}

// First line of a captured adb reply, CR/LF stripped and length-capped, so it can go straight
// into FFLog (which writes one line per call).
inline std::string OneLineZ(const std::string& s, size_t cap = 120) {
    std::string out;
    for (char c : s) {
        if (c == '\r' || c == '\n') { if (!out.empty() && out.back() != ' ') out += ' '; continue; }
        out += c;
        if (out.size() >= cap) break;
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

// Runs `.\HD-Adb <args>` (the caller has already set CWD to the emulator directory) and returns
// its stdout. Diagnostic only: without it an attach failure is a wall of identical lines and there
// is no way to tell "adb bridge is broken" from "the game is not running yet".
inline std::string AdbRunCaptureZ(const std::string& args, DWORD timeoutMs = 4000) {
    HANDLE outR = NULL, outW = NULL, inR = NULL, inW = NULL;
    SECURITY_ATTRIBUTES sa;
    ZeroMemory(&sa, sizeof(sa));
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    if (!CreatePipe(&outR, &outW, &sa, 0)) return "CreatePipe failed";
    if (!SetHandleInformation(outR, HANDLE_FLAG_INHERIT, 0)) { CloseHandle(outR); CloseHandle(outW); return "SetHandleInformation failed"; }
    if (!CreatePipe(&inR, &inW, &sa, 0)) { CloseHandle(outR); CloseHandle(outW); return "CreatePipe failed"; }
    if (!SetHandleInformation(inW, HANDLE_FLAG_INHERIT, 0)) { CloseHandle(outR); CloseHandle(outW); CloseHandle(inR); CloseHandle(inW); return "SetHandleInformation failed"; }

    STARTUPINFOA si;
    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.hStdOutput = outW;
    si.hStdError = outW;
    si.hStdInput = inR;
    si.wShowWindow = SW_HIDE;

    PROCESS_INFORMATION pi;
    ZeroMemory(&pi, sizeof(pi));
    std::string cmd = ".\\HD-Adb " + args;
    if (!CreateProcessA(NULL, const_cast<LPSTR>(cmd.c_str()), NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
        DWORD e = GetLastError();
        CloseHandle(outR); CloseHandle(outW); CloseHandle(inR); CloseHandle(inW);
        return "CreateProcess failed err=" + std::to_string((int)e);
    }
    CloseHandle(outW); CloseHandle(inR); CloseHandle(inW);

    // Never let a wedged adb stall the setup thread: poll, and hard-stop after 4 s.
    std::string output;
    CHAR buf[512];
    DWORD t0 = GetTickCount();
    for (;;) {
        DWORD avail = 0;
        if (!PeekNamedPipe(outR, NULL, 0, NULL, &avail, NULL)) break;
        if (avail) {
            DWORD rd = 0;
            DWORD want = avail < sizeof(buf) - 1 ? avail : (DWORD)(sizeof(buf) - 1);
            if (!ReadFile(outR, buf, want, &rd, NULL) || rd == 0) break;
            buf[rd] = '\0';
            output += buf;
            continue;
        }
        if (WaitForSingleObject(pi.hProcess, 50) == WAIT_OBJECT_0) {
            while (PeekNamedPipe(outR, NULL, 0, NULL, &avail, NULL) && avail) {
                DWORD rd = 0;
                DWORD want = avail < sizeof(buf) - 1 ? avail : (DWORD)(sizeof(buf) - 1);
                if (!ReadFile(outR, buf, want, &rd, NULL) || rd == 0) break;
                buf[rd] = '\0';
                output += buf;
            }
            break;
        }
        if (GetTickCount() - t0 > timeoutMs) { TerminateProcess(pi.hProcess, 1); break; }
    }
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    CloseHandle(outR);
    return output;
}

// Reference parity: the device is whatever `HD-Adb devices` lists in the `device` state
// (adb scans 5555 -> emulator-5554). No serial, no `adb connect` sweep, no port list.
inline bool AdbEnsureDeviceZ(std::string* note = nullptr) {
    // 15 s: after kill-server the freshly spawned adb server needs ~5 s before `devices`
    // lists emulator-5554 (measured 5074 ms) - the old 4 s cap killed it and read "no device".
    std::string out = AdbRunCaptureZ("devices", 15000);
    std::istringstream ds(out);
    std::string line;
    while (std::getline(ds, line)) {
        size_t tab = line.find('\t');
        if (tab == std::string::npos) continue;
        if (line.compare(tab + 1, 6, "device") != 0) continue;
        if (note) *note = "device: " + line.substr(0, tab);
        return true;
    }
    if (note) *note = "no device: " + OneLineZ(out);
    return false;
}

void ComdADBZ(const std::string& command) {
    std::string fullCommand = AdbShellCmdZ("shell " + command);
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    si.wShowWindow = SW_HIDE;
    ZeroMemory(&pi, sizeof(pi));
    if (!CreateProcessA(NULL, const_cast<LPSTR>(fullCommand.c_str()), NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
        std::cerr << "Failed to start process. Error: " << GetLastError() << std::endl;
        return;
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
}